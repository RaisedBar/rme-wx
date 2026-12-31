#include "MainFrame.h"

#include <wx/aboutdlg.h>
#include <wx/datetime.h>
#include <wx/display.h>
#include <wx/filefn.h>
#include <wx/filename.h>
#include <wx/msgdlg.h>
#include <wx/numdlg.h>
#include <wx/radiobut.h>
#include <wx/utils.h>

#include <fstream>
#include <sstream>

#include "Accessibility.h"
#include "ContextHelp.h"
#include "MixerPanel.h"
#include "ClipCheckDialog.h"
#include "FeedbackPairsDialog.h"
#include "NoiseCheckDialog.h"
#include "OscSettingsDialog.h"
#include "PagePanel.h"
#include "Params.h"
#include "PortCheck.h"
#include "RenameChannelDialog.h"
#include "CopySubmixDialog.h"
#include "LicencesDialog.h"
#include "MirrorSubmixDialog.h"
#include "SurfaceSettingsDialog.h"
#include "VoiceCommand.h"
#include "VoiceSettingsDialog.h"
#include "Workspace.h"

namespace {

// The controls Tab stops at inside `w`, in tab order. A radio button group is one stop: the
// selected button.
void collectTabStops(wxWindow* w, std::vector<wxWindow*>& out) {
    for (wxWindow* c : w->GetChildren()) {
        if (!c->IsShown() || !c->IsEnabled() || c->IsTopLevel()) continue;
        if (!c->GetChildren().empty()) {
            collectTabStops(c, out);
            continue;
        }
        if (!c->CanAcceptFocusFromKeyboard()) continue;
        if (auto* radio = dynamic_cast<wxRadioButton*>(c); radio && !radio->GetValue()) continue;
        out.push_back(c);
    }
}

// Tab from a page's last control goes to its first, and Shift+Tab from its first to its last,
// instead of leaving the page. Ctrl+Tab still changes the page.
void keepTabInPage(wxWindow* page) {
    page->Bind(wxEVT_CHAR_HOOK, [page](wxKeyEvent& e) {
        e.Skip();
        if (e.GetKeyCode() != WXK_TAB || e.ControlDown() || e.AltDown() || e.MetaDown()) return;
        std::vector<wxWindow*> stops;
        collectTabStops(page, stops);
        if (stops.size() < 2) return;
        wxWindow* focus = wxWindow::FindFocus();
        const bool back = e.ShiftDown();
        wxWindow* edge = back ? stops.front() : stops.back();
        for (wxWindow* w = focus; w && w != page; w = w->GetParent()) {
            if (w != edge) continue;
            wxWindow* target = back ? stops.back() : stops.front();
            target->SetFocus();
            e.Skip(false);
            return;
        }
    });
}

enum {
    ID_Settings = wxID_HIGHEST + 1,
    ID_Check,
    ID_Refresh,
    ID_QuickWorkspace,
    ID_RowInputs,
    ID_RowPlaybacks,
    ID_RowOutputs,
    ID_RowPrev,
    ID_RowNext,
    ID_BankPrev,
    ID_BankNext,
    ID_TrackPrev,
    ID_TrackNext,
    ID_SpeakLevels,
    ID_LearnSubmixes,
    ID_CheckNoise,
    ID_CheckClipping,
    ID_FindDistortion,
    ID_ClipWarnings,
    ID_BackgroundSpeech,
    ID_CheckFeedback,
    ID_FeedbackPairs,
    ID_RenameChannel,
    ID_CopySubmix,
    ID_UndoCopySubmix,
    ID_Licences,
    ID_MirrorSubmix,
    ID_RemoveMirror,
    ID_GoSubmix,
    ID_Strip1,
    ID_Strip8 = ID_Strip1 + 7,
    ID_Page1,
    ID_Page6 = ID_Page1 + 5,
    ID_ShowLog,
    ID_ClearLog,
    ID_Shortcuts,
    ID_ContextHelp,
    ID_VoiceToggle,
    ID_VoiceLearn,
    ID_VoiceSettings,
    ID_VoiceCommands,
    ID_SurfaceSettings,
    ID_SurfaceHelp,
};
constexpr int64_t kVoiceQuietMs = 1000;  // after a voice command, while TotalMix re-sends the page
const char* kAppTitle = "TotalMix Access";
constexpr int64_t kQuietMs = 1500;
constexpr int64_t kLevelsSettleMs = 400;  // page 1's faders unchanged this long: check for feedback
// Notebook tabs. The first four are TotalMix FX's OSC pages 1 to 4; Control Room and Global
// are parts of OSC page 1 with tabs of their own.
constexpr int kTabCount = 6;
const char* const kTabNames[kTabCount] = {"Mixer", "Channel Settings", "FX and Snapshots", "Room EQ", "Control Room", "Global"};
constexpr int kTabControlRoom = 5;
constexpr int kTabGlobal = 6;

int64_t nowMs() { return wxGetLocalTimeMillis().GetValue(); }

// After /loadQuickWorkspace: when to ask TotalMix FX for the page again, and when to look at it.
constexpr int64_t kRenameLoadMs = 2000;
constexpr int64_t kRenameCheckMs = 1500;
constexpr int64_t kRenameStepMs = 300;  // between putting back the row, the bank and the page

bool readBytes(const wxString& path, std::string& out) {
    std::ifstream in(path.fn_str(), std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return !in.bad();
}

bool writeBytes(const wxString& path, const std::string& data) {
    std::ofstream out(path.fn_str(), std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.close();
    return !out.fail();
}

// TotalMix FX's settings folder, where the Quick Workspaces are (empty if not known).
wxString totalMixFolder() {
#ifdef __WXMSW__
    wxString local;
    if (wxGetEnv("LOCALAPPDATA", &local) && !local.empty()) return wxFileName(local, "").GetPath() + "\\TotalMixFX";
#endif
    return {};
}
}  // namespace

MainFrame::MainFrame()
    : wxFrame(nullptr, wxID_ANY, kAppTitle, wxDefaultPosition, wxSize(1280, 860)), announcer_(this), appAnnouncer_(this),
      timer_(this),
      seq_([this](const rme::OscMessage& m) { send(m); }) {
    {
        const int d = wxDisplay::GetFromWindow(this);
        const wxRect area = wxDisplay(d == wxNOT_FOUND ? 0u : static_cast<unsigned>(d)).GetClientArea();
        wxSize size = FromDIP(wxSize(1280, 860));
        size.DecTo(area.GetSize());
        SetSize(size);
        Centre();
    }
    wxString error;
    firstRun_ = !SettingsStore::load(settings_, error);
    announcer_.setDelayMs(static_cast<int>(settings_.announceDebounceSeconds * 1000.0 + 0.5));
    appAnnouncer_.setDelayMs(kAppAnnounceMs);

    ctx_.refuseChange = [this]() {
        if (!seq_.busy()) return false;
        announceStatus("Not changed: the app is still working through TotalMix FX, for example learning "
                       "submix names. Try again when it says it has finished.",
                       true);
        return true;
    };
    ctx_.send = [this](const rme::OscMessage& m) {
        if (ctx_.refuseChange()) return;
        send(m);
    };
    ctx_.log = [this](const wxString& s) { appendLog(s); };
    ctx_.announceChange = [this](const wxString& key, const wxString& text) {
        // A voice command walks TotalMix FX through pages and channels; only its result is spoken.
        if (seq_.busy() || nowMs() < voiceQuietUntil_) return;
        // Changes from TotalMix FX are keyed by OSC address ("/1/mastervolume") and wait until a
        // knob has settled; the app's own news (bank, row, submix) only until its names have arrived.
        (key.StartsWith("/") ? announcer_ : appAnnouncer_).post(key, text);
    };
    ctx_.announceStatus = [this](const wxString& text, bool problem) { announceStatus(text, problem); };
    ctx_.beginQuiet = [this]() { quietUntil_ = nowMs() + kQuietMs; };
    ctx_.quiet = [this]() { return seq_.busy() || nowMs() < quietUntil_; };

    splitter_ = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE | wxSP_3DSASH);
    splitter_->SetMinimumPaneSize(FromDIP(60));
    splitter_->SetSashGravity(1.0);

    book_ = new wxNotebook(splitter_, wxID_ANY);
    a11y::setName(book_, "Pages");
    mixer_ = new MixerPanel(book_, ctx_, settings_.bankSize);
    book_->AddPage(mixer_, kTabNames[0], true);
    for (int p = 2; p <= 4; ++p) {
        pages_[p - 2] = new PagePanel(book_, ctx_, p);
        book_->AddPage(pages_[p - 2], kTabNames[p - 1]);
    }
    controlRoom_ = new PagePanel(book_, ctx_, 1, "Control Room");
    book_->AddPage(controlRoom_, kTabNames[kTabControlRoom - 1]);
    global_ = new PagePanel(book_, ctx_, 1, "Global");
    book_->AddPage(global_, kTabNames[kTabGlobal - 1]);
    for (size_t i = 0; i < book_->GetPageCount(); ++i) keepTabInPage(book_->GetPage(i));
    mixer_->onOpenSettings = [this](int strip, const wxString& name) {
        // setOffsetInBank selects the page 2 channel relative to the page 1 bank start.
        ctx_.sendFloat(rme::kSetOffsetInBank, static_cast<float>(strip));
        showPage(2, true, name);
    };
    // Ctrl+Tab, Ctrl+Shift+Tab, Ctrl+Page Down and Ctrl+Page Up change the tab through showPage,
    // so the tab's name is said first, as with Alt+1 to Alt+6.
    Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& e) {
        const int key = e.GetKeyCode();
        const bool tabKey = key == WXK_TAB && !e.AltDown();
        const bool pageKey = (key == WXK_PAGEDOWN || key == WXK_PAGEUP) && !e.ShiftDown() && !e.AltDown();
        if (!e.ControlDown() || e.MetaDown() || !(tabKey || pageKey)) {
            e.Skip();
            return;
        }
        const bool back = tabKey ? e.ShiftDown() : key == WXK_PAGEUP;
        showPage((tab() - 1 + (back ? kTabCount - 1 : 1)) % kTabCount + 1, true);
    });
    book_->Bind(wxEVT_NOTEBOOK_PAGE_CHANGED, [this](wxBookCtrlEvent& e) {
        onPageChanged();
        e.Skip();
    });

    log_ = new wxTextCtrl(splitter_, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
                          wxTE_MULTILINE | wxTE_READONLY | wxTE_DONTWRAP | wxTE_RICH2);
    log_->SetFont(wxFontInfo(9).Family(wxFONTFAMILY_TELETYPE));
    a11y::setName(log_, "OSC log");
    splitter_->SplitHorizontally(book_, log_, -FromDIP(130));
    help::set(book_, "Tabs",
              "The app's six tabs, in the order of TotalMix FX's own layout: Mixer, Channel Settings, FX and "
              "Snapshots, Room EQ, Control Room and Global. Left and Right Arrow choose a tab here; Alt+1 to Alt+6 "
              "go to a tab from anywhere, and Ctrl+Tab and Ctrl+Shift+Tab move to the next and previous tab. Tab "
              "moves through the controls of the tab shown and wraps round at the end.");
    help::set(log_, "OSC log",
              "What the app sends to TotalMix FX (lines starting with >) and receives from it (<), and other events, "
              "newest last. The View menu chooses what is logged. It helps when something does not work: check that "
              "messages arrive from TotalMix FX.");

    CreateStatusBar(4);
    int widths[] = {-3, -2, -1, -2};
    SetStatusWidths(4, widths);
    buildMenu();

    if (!error.empty()) appendLog(error);


    Bind(wxEVT_TIMER, &MainFrame::onTimer, this, timer_.GetId());
    timer_.Start(20);
    appendLog("TotalMix Access ready. TotalMix > OSC Settings (Ctrl+M) sets the connection; F1 gives help on "
              "the control with the focus, and Shift+F1 lists the keyboard shortcuts.");
    openConnection();
    updateVoiceStatus();
    if (settings_.voiceEnabled) CallAfter([this]() { startVoice(); });
    if (firstRun_) CallAfter([this]() { showSettings(); });
    if (!settings_.surfaces.empty()) CallAfter([this]() { updateSurfaces(); });
}

MainFrame::~MainFrame() {
    timer_.Stop();
    voice_.reset();
    surfaces_.clear();  // closes their ports
    // The panels unregister their controls from ctx_ when destroyed, so destroy them while
    // ctx_ still exists.
    splitter_->Destroy();
    sock_.close();
}

void MainFrame::buildMenu() {
    auto* file = new wxMenu;
    file->Append(wxID_EXIT, "E&xit");

    auto* tm = new wxMenu;
    tm->Append(ID_Settings, "OSC &Settings...\tCtrl+M");
    tm->Append(ID_Check, "Check &Connection\tCtrl+K");
    tm->Append(ID_Refresh, "&Refresh Page\tF5");
    tm->AppendSeparator();
    tm->Append(ID_QuickWorkspace, "Load &Quick Workspace...\tCtrl+Shift+W");
    tm->AppendSeparator();
    tm->Append(ID_SurfaceSettings, "Control S&urfaces...\tCtrl+Shift+M");

    auto* mix = new wxMenu;
    mix->Append(ID_RowInputs, "&Inputs Row\tCtrl+Shift+I");
    mix->Append(ID_RowPlaybacks, "&Playbacks Row\tCtrl+Shift+P");
    mix->Append(ID_RowOutputs, "&Outputs Row\tCtrl+Shift+O");
    mix->Append(ID_RowPrev, "Previous &Row\tAlt+Up");
    mix->Append(ID_RowNext, "Next Ro&w\tAlt+Down");
    mix->AppendSeparator();
    mix->Append(ID_BankPrev, "Previous &Bank\tCtrl+Left");
    mix->Append(ID_BankNext, "&Next Bank\tCtrl+Right");
    mix->Append(ID_TrackPrev, "Previous &Channel\tAlt+Shift+Left");
    mix->Append(ID_TrackNext, "Next C&hannel\tAlt+Shift+Right");
    mix->AppendSeparator();
    mix->Append(ID_GoSubmix, "Go to S&ubmix List\tCtrl+Shift+S");
    auto* strips = new wxMenu;
    for (int n = 1; n <= rme::kMaxBankSize; ++n)
        strips->Append(ID_Strip1 + n - 1, wxString::Format("Strip &%d\tCtrl+%d", n, n));
    mix->AppendSubMenu(strips, "&Go to Strip");
    mix->AppendSeparator();
    mix->Append(ID_SpeakLevels, "Speak &Levels\tCtrl+Shift+L");
    mix->Append(ID_LearnSubmixes, "Learn &Submix Names");
    mix->Append(ID_CopySubmix, "Cop&y Submix...");
    mix->Append(ID_UndoCopySubmix, "Und&o Copy Submix");
    mix->Append(ID_MirrorSubmix, "M&irror Submix...");
    mix->Append(ID_RemoveMirror, "Remo&ve Mirror...");
    mix->Append(ID_CheckNoise, "Check for Nois&e...");
    mix->Append(ID_CheckClipping, "Chec&k for Clipping...");
    mix->Append(ID_FindDistortion, "Find &Distortion...");
    clipWarnItem_ = mix->AppendCheckItem(ID_ClipWarnings, "Warn Abou&t Clipping");
    clipWarnItem_->Check(settings_.clipWarnings);
    mix->Append(ID_CheckFeedback, "Check for &Feedback");
    mix->Append(ID_FeedbackPairs, "Feedback P&airs...");
    mix->AppendSeparator();
    mix->Append(ID_RenameChannel, "Rena&me Channel...	F2");

    auto* voice = new wxMenu;
    voiceItem_ = voice->AppendCheckItem(ID_VoiceToggle, "&Voice Control\tCtrl+Shift+V");
    voice->Append(ID_VoiceLearn, "&Learn Channel Names");
    voice->Append(ID_VoiceSettings, "Voice &Settings...");

    auto* view = new wxMenu;
    for (int p = 1; p <= kTabCount; ++p)
        view->Append(ID_Page1 + p - 1, wxString::Format("&%d %s\tAlt+%d", p, kTabNames[p - 1], p));
    view->AppendSeparator();
    view->AppendCheckItem(ID_ShowLog, "OSC &Log")->Check(true);
    view->Append(ID_ClearLog, "&Clear Log");
    view->AppendSeparator();
    backgroundItem_ = view->AppendCheckItem(ID_BackgroundSpeech, "Speak in the &Background");
    backgroundItem_->Check(settings_.backgroundSpeech);
    a11y::setBackgroundSpeech(settings_.backgroundSpeech);

    auto* help = new wxMenu;
    help->Append(ID_ContextHelp, "&Help for the Current Item\tF1");
    help->Append(ID_Shortcuts, "&Keyboard Shortcuts\tShift+F1");
    help->Append(ID_VoiceCommands, "&Voice Commands");
    help->Append(ID_SurfaceHelp, "Control &Surfaces");
#ifdef __WXMSW__
    help->Append(ID_Licences, "&Licences...");  // on macOS they are a file in the zip
#endif
    help->Append(wxID_ABOUT, "&About");

    auto* bar = new wxMenuBar;
    bar->Append(file, "&File");
    bar->Append(tm, "&TotalMix");
    bar->Append(mix, "&Mixer");
    bar->Append(voice, "V&oice");
    bar->Append(view, "&View");
    bar->Append(help, "&Help");
    SetMenuBar(bar);

    Bind(wxEVT_MENU, [this](wxCommandEvent&) { Close(); }, wxID_EXIT);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showSettings(); }, ID_Settings);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { checkConnection(); }, ID_Check);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        refreshPage();
        announceStatus("Refreshing " + wxString(kTabNames[tab() - 1]), false);
    }, ID_Refresh);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { loadQuickWorkspace(); }, ID_QuickWorkspace);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) {
        // The row is said after the tab's name, as one announcement: a focus speech for the tab
        // would be cut off by it.
        const bool changed = ensureMixer(false);
        const int row = e.GetId() - ID_RowInputs;
        mixer_->selectRow(row);
        appAnnouncer_.post("row", (changed ? "Mixer, " : "") + BusSelector::rowName(row) + " row");
    }, ID_RowInputs, ID_RowOutputs);
    // Alt+Up / Alt+Down: Inputs <-> Playbacks <-> Outputs, only while the Mixer tab is shown.
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) {
        if (tab() != 1) {
            appAnnouncer_.post("row", "Alt+Up and Alt+Down change the row on the Mixer tab");
            return;
        }
        const int row = std::clamp(mixer_->row() + (e.GetId() == ID_RowNext ? 1 : -1), 0, 2);
        if (row == mixer_->row()) {
            appAnnouncer_.post("row", BusSelector::rowName(row) + (row == 0 ? " row, first" : " row, last"));
            return;
        }
        mixer_->selectRow(row);
        appAnnouncer_.post("row", BusSelector::rowName(row) + " row");
    }, ID_RowPrev, ID_RowNext);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) {
        ensureMixer();
        static const char* const names[] = {"bank-", "bank+", "track-", "track+"};
        quietUntil_ = nowMs() + kQuietMs;
        ctx_.sendFloat(std::string("/1/") + names[e.GetId() - ID_BankPrev], 1.0f);
        // The new channel names are announced when TotalMix FX sends them.
    }, ID_BankPrev, ID_TrackNext);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { speakLevels(); }, ID_SpeakLevels);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { learnSubmixNames(); }, ID_LearnSubmixes);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { copySubmix(); }, ID_CopySubmix);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { undoCopySubmix(); }, ID_UndoCopySubmix);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { changeMirror(false); }, ID_MirrorSubmix);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { changeMirror(true); }, ID_RemoveMirror);
    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& e) {
        // Closing now would leave a mix half copied.
        if (e.CanVeto() && seq_.copyChangingMix()) {
            e.Veto();
            announceStatus("Not closed: a submix is being changed. Try again when it says it has finished.", true);
            return;
        }
        e.Skip();
    });
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { checkNoise(); }, ID_CheckNoise);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { checkClipping(); }, ID_CheckClipping);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { findDistortion(); }, ID_FindDistortion);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { toggleClipWarnings(); }, ID_ClipWarnings);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        settings_.backgroundSpeech = !settings_.backgroundSpeech;
        backgroundItem_->Check(settings_.backgroundSpeech);
        a11y::setBackgroundSpeech(settings_.backgroundSpeech);
        wxString saveErr;
        if (!SettingsStore::save(settings_, saveErr)) appendLog(saveErr);
        announceStatus(settings_.backgroundSpeech ? "Speaking in the background on"
                                                  : "Speaking in the background off",
                       false);
    }, ID_BackgroundSpeech);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { checkFeedback(); }, ID_CheckFeedback);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { editFeedbackPairs(); }, ID_FeedbackPairs);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { renameChannel(); }, ID_RenameChannel);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        // Tell the Mixer where the focus goes before showing it, so it moves only once.
        mixer_->rememberFocus(mixer_->submixControl());
        if (!ensureMixer()) mixer_->focusSubmix();
    }, ID_GoSubmix);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) {
        const int n = e.GetId() - ID_Strip1 + 1;
        wxWindow* target = mixer_->stripControl(n);
        if (!target) {
            announceStatus(wxString::Format("There is no strip %d: the bank has %d. TotalMix > OSC Settings (Ctrl+M) "
                                            "sets the faders per bank.", n, mixer_->bankSize()), false);
            return;
        }
        // The strip's name is said first. Going into another strip, the screen reader says it
        // (Windows) or the Mixer does (MixerPanel::onChildFocus); within the same strip the
        // screen reader does not, so the control's name carries it.
        wxWindow* before = wxWindow::FindFocus();
        const wxString name = mixer_->stripDisplayName(n);
        mixer_->rememberFocus(target);
        if (ensureMixer()) return;  // the tab change focuses it, saying "Mixer" and the strip
        if (before == target) {
            a11y::announce(target, name);  // no focus change for the screen reader to speak
            return;
        }
        if (mixer_->stripHolds(n, before)) a11y::prefixNextFocus(name, 700);
        target->SetFocus();
    }, ID_Strip1, ID_Strip8);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) {
        const int t = e.GetId() - ID_Page1 + 1;
        // Alt+2 on a Mixer strip opens that channel's settings; Alt+1 then comes back to it.
        if (t == 2 && tab() == 1 && mixer_->openFocusedSettings()) return;
        showPage(t, true);
    }, ID_Page1, ID_Page6);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) {
        if (e.IsChecked() && !splitter_->IsSplit())
            splitter_->SplitHorizontally(book_, log_, -FromDIP(130));
        else if (!e.IsChecked() && splitter_->IsSplit())
            splitter_->Unsplit(log_);
    }, ID_ShowLog);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { log_->Clear(); }, ID_ClearLog);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showShortcuts(); }, ID_Shortcuts);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        wxWindow* focus = wxWindow::FindFocus();
        help::show(focus ? focus : this, this, [this] { showShortcuts(); });
    }, ID_ContextHelp);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { setVoiceEnabled(!(voice_ && voice_->running())); }, ID_VoiceToggle);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { learnChannelNames(); }, ID_VoiceLearn);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showVoiceSettings(); }, ID_VoiceSettings);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showVoiceCommands(); }, ID_VoiceCommands);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showSurfaceSettings(); }, ID_SurfaceSettings);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showSurfaceHelp(); }, ID_SurfaceHelp);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showLicences(this); }, ID_Licences);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        wxAboutDialogInfo info;
        info.SetName(kAppTitle);
        info.SetVersion("0.4.0");
        info.SetDescription("An accessible remote control for RME TotalMix FX, using its OSC interface.\n"
                            "Built with wxWidgets. Based on RME's OSC table for TotalMix FX 1.96.");
        info.SetCopyright("(c) 2026 Raised Bar. MIT License.");
        wxAboutBox(info, this);
    }, wxID_ABOUT);
}

void MainFrame::showShortcuts() {
    wxMessageBox(
        "Help:\n"
        "  F1  help for the control with the focus\n"
        "  Shift+F1  this list\n"
        "\n"
        "Pages:\n"
        "  Alt+1  Mixer (back to the control you were on)\n"
        "  Alt+2  Channel Settings (on a Mixer strip: that channel)\n"
        "  Alt+3  FX and Snapshots\n"
        "  Alt+4  Room EQ\n"
        "  Alt+5  Control Room\n"
        "  Alt+6  Global\n"
        "  Ctrl+Tab / Ctrl+Shift+Tab  next / previous page\n"
        "\n"
        "Mixer:\n"
        "  Ctrl+1 to Ctrl+8  go to the first control of strip 1 to 8 in the bank\n"
        "  Ctrl+Shift+S  go to the Submix list\n"
        "  Ctrl+Shift+I / P / O  Inputs / Playbacks / Outputs row\n"
        "  Alt+Up / Alt+Down  previous / next row\n"
        "  Ctrl+Left / Right  previous / next bank\n"
        "  Alt+Shift+Left / Right  previous / next channel\n"
        "  Ctrl+Shift+L  speak the level of the channel strip with the focus\n"
        "  Mixer > Learn Submix Names  names the entries of the Submix list (also done on connecting)\n"
        "  Settings button in a strip: open that channel in Channel Settings\n"
        "  F2  rename the channel of the strip with the focus, or the one on Channel Settings\n"
        "\n"
        "Faders: Up / Down 0.5 dB, Page Up / Page Down 3 dB, Home / End maximum / minimum.\n"
        "Ctrl+Delete: volume to 0 dB (not Main out), pan to the centre.\n"
        "\n"
        "TotalMix FX:\n"
        "  Ctrl+M  OSC settings      Ctrl+K  check connection\n"
        "  F5  refresh the page      Ctrl+Shift+W  load a Quick Workspace\n"
        "  Ctrl+Shift+M  control surfaces (Help > Control Surfaces lists their buttons)\n"
        "\n"
        "Voice:\n"
        "  Ctrl+Shift+V  voice control on / off (Help > Voice Commands lists the commands)\n",
        "Keyboard Shortcuts", wxOK | wxICON_INFORMATION, this);
}

int MainFrame::tab() const {
    const int sel = book_->GetSelection();
    return sel == wxNOT_FOUND ? 1 : sel + 1;
}

int MainFrame::currentPage() const {
    const int t = tab();
    return t <= 4 ? t : 1;  // Control Room and Global are on OSC page 1
}

void MainFrame::showPage(int t, bool sayTab, const wxString& channel) {
    if (t < 1 || t > kTabCount) return;
    wxWindow* before = wxWindow::FindFocus();
    if (tab() == 1 && t != 1) mixer_->rememberFocus();  // Alt+1 comes back to it
    // The screen reader says only the control the focus moves to. Put the tab's name in front of
    // that control's name while it takes the focus, so the focus speech says the tab first. Set
    // before SetSelection, which already moves the focus into the page.
    // Channel Settings and Room EQ are about one channel: say which ("Channel Settings, AN 1").
    wxString label = kTabNames[t - 1];
    if (t == 2 || t == 4) {
        const wxString name = channel.empty() ? pages_[t - 2]->channelName() : channel;
        if (!name.empty()) label += ", " + name;
    }
    const bool prefixed = sayTab && a11y::prefixNextFocus(label, 700);
    if (tab() != t) book_->SetSelection(static_cast<size_t>(t - 1));  // sends the page change
    if (t == 1)
        mixer_->takeFocus();
    else if (t == kTabControlRoom)
        controlRoom_->takeFocus();
    else if (t == kTabGlobal)
        global_->takeFocus();
    else
        pages_[t - 2]->takeFocus();
    wxWindow* after = wxWindow::FindFocus();
    // When the focus goes into a group box (a Mixer strip), JAWS says the box's label first, so the
    // tab's name goes into that label ("Mixer, AN 1").
    if (prefixed && after != before) a11y::prefixGroupEntered(before);
    // No focus change (it was already there), or no prefix on this platform: announce it instead.
    if (sayTab && (!prefixed || after == before)) {
        if (prefixed) a11y::prefixNextFocus({}, 0);
        appAnnouncer_.post("page", label + ", " + a11y::spokenText(after));
    }
}

bool MainFrame::ensureMixer(bool sayTab) {
    if (tab() == 1) return false;
    showPage(1, sayTab);
    return true;
}

void MainFrame::onPageChanged() {
    if (seq_.distortionTestRunning()) {
        seq_.cancel(currentPage());
        announceStatus("Stopping the distortion test and putting the faders back", false);
    } else if (seq_.copyChangingMix()) {
        seq_.cancel(currentPage());  // it says that the old mix is being put back
    } else if (seq_.busy()) {
        seq_.cancel();
        announceStatus("Cancelled: changing the page stops the command or check in progress", false);
    }
    // TotalMix FX sends one page at a time; selecting a page makes it re-send that page.
    quietUntil_ = nowMs() + kQuietMs;
    send(rme::OscMessage(rme::pageAddress(currentPage())));
    updateStatus();
}

void MainFrame::refreshPage() {
    // Selecting the page TotalMix FX is already on may not re-send it, so go via another page.
    const int page = currentPage();
    quietUntil_ = nowMs() + kQuietMs;
    send(rme::OscMessage(rme::pageAddress(page == 1 ? 2 : 1)));
    send(rme::OscMessage(rme::pageAddress(page)));
}

void MainFrame::openConnection() {
    sock_.close();
    link_.reset();
    sendErrorShown_ = false;
    std::string err;
    if (!sock_.open(static_cast<uint16_t>(settings_.receivePort), err)) {
        announceStatus(wxString::FromUTF8(err) + ". Choose another Receive port in TotalMix > OSC Settings (and the "
                                                 "same 'Port outgoing' in TotalMix FX).",
                       true);
        updateStatus();
        return;
    }
    if (!sock_.setDestination(settings_.host.ToStdString(wxConvUTF8), static_cast<uint16_t>(settings_.sendPort), err)) {
        announceStatus(wxString::FromUTF8(err), true);
        updateStatus();
        return;
    }
    appendLog(wxString::Format("Listening on UDP port %d, sending to %s:%d", settings_.receivePort, settings_.host,
                               settings_.sendPort));
    updateStatus();
    checkConnection();
}

void MainFrame::checkConnection() {
    if (!sock_.isOpen() || !sock_.hasDestination()) {
        announceStatus("Not connected: check TotalMix > OSC Settings", true);
        return;
    }
    SetStatusText("Checking connection...", 0);
    link_.beginCheck(nowMs());
    refreshPage();
}

void MainFrame::send(const rme::OscMessage& m) {
    std::string err;
    if (!sock_.send(rme::encode(m), err)) {
        if (!sendErrorShown_) announceStatus("Could not send to TotalMix FX: " + wxString::FromUTF8(err), true);
        sendErrorShown_ = true;
        return;
    }
    sendErrorShown_ = false;
    appendLog("> " + wxString::FromUTF8(rme::toString(m)));
}

void MainFrame::dispatch(const rme::OscMessage& m) {
    const bool level = m.address.find("/level") != std::string::npos;
    if (settings_.logIncoming && (!level || settings_.logLevels)) appendLog("< " + wxString::FromUTF8(rme::toString(m)));
    seq_.onReceive(m);
    for (auto& l : surfaces_) l->surface->onOsc(m);
    liveLevels_.onReceive(m);
    if (liveLevels_.takeChanged()) levelsChangedAt_ = nowMs();
    clipWatch_.onReceive(m, nowMs());

    std::string base;
    const bool isVal = rme::splitValSuffix(m.address, base);
    const ControlRegistry::Target* t = ctx_.registry.find(base);
    if (!t && isVal) t = ctx_.registry.find(m.address);  // a name that really ends in "Val"
    if (!t) return;
    if (isVal || m.hasString()) {
        if (t->text) t->text(m.text());
    } else if (m.hasNumber()) {
        if (t->value) t->value(m.number());
    }
}

void MainFrame::onTimer(wxTimerEvent&) {
    int messages = 0, replies = 0;
    std::vector<rme::OscMessage> batch;
    sock_.receive([&](const uint8_t* data, size_t size) {
        batch.clear();
        rme::decodePacket(data, size, batch);
        for (const auto& m : batch) {
            dispatch(m);
            ++messages;
            // Level meters and the recorder clock arrive unasked; anything else answers us.
            if (m.address.find("/level") == std::string::npos && m.address.find("recordTime") == std::string::npos)
                ++replies;
        }
    });
    const int64_t now = nowMs();
    link_.onReceive(now, messages, replies);
    for (auto& lp : surfaces_) {
        SurfaceLink& l = *lp;
        if (l.midi.isOpen()) {
            for (const auto& m : l.midi.take()) {
                l.surface->onMidi(m, now);
                if (l.padsOnMain) l.surface->onPadMidi(m, now);
            }
            if (l.pads.isOpen())
                for (const auto& m : l.pads.take()) l.surface->onPadMidi(m, now);
            l.surface->tick(now);
        } else if (l.retryAt > 0 && now >= l.retryAt) {
            openSurface(l, true);
        }
    }
    const wxString where = wxString::Format("%s:%d", settings_.host, settings_.sendPort);
    switch (link_.tick(now)) {
        case rme::Link::Event::Started:
            announceStatus("Receiving data from TotalMix FX", false);
            learnSubmixNamesOnce();
            break;
        case rme::Link::Event::Stopped:
            announceStatus("TotalMix FX stopped sending. Check that it is running and OSC control is enabled.", true);
            break;
        case rme::Link::Event::CheckOk:
            announceStatus("TotalMix FX is responding at " + where, false);
            learnSubmixNamesOnce();
            break;
        case rme::Link::Event::CheckFailed: announceStatus(noReplyMessage(), true); break;
        case rme::Link::Event::None: break;
    }
    checkRename(now);
    const auto done = seq_.tick(now);
    if (const std::string notice = seq_.takeNotice(); !notice.empty()) announceStatus(wxString::FromUTF8(notice), false);
    // Not while a check or command moves through the banks: the names and meters change under it.
    if (const std::string clipping = clipWatch_.take(); !clipping.empty() && settings_.clipWarnings && !seq_.busy())
        announceStatus(wxString::FromUTF8(clipping), true);
    if (done) {
        voiceQuietUntil_ = now + kVoiceQuietMs;
        quietUntil_ = now + kQuietMs;
        if (done->ok && seq_.noiseVersion() != noiseShown_) {
            noiseShown_ = seq_.noiseVersion();
            const auto& readings = seq_.noiseReadings();
            announceStatus("Noise check finished. " +
                               wxString::FromUTF8(rme::voice::noiseSummary(readings, settings_.noiseThresholdDb)),
                           false);
            const wxString report = wxString::FromUTF8(rme::voice::noiseReport(readings, settings_.noiseThresholdDb));
            CallAfter([this, report]() {
                NoiseReportDialog dlg(this, report);
                dlg.ShowModal();
            });
        } else if (done->ok && seq_.clipVersion() != clipShown_) {
            clipShown_ = seq_.clipVersion();
            const auto& readings = seq_.clipReadings();
            const bool clipped = std::any_of(readings.begin(), readings.end(), [](const auto& r) { return r.clips > 0; });
            announceStatus("Clipping check finished. " + wxString::FromUTF8(rme::clip::summary(readings)), clipped);
            const wxString report =
                wxString::FromUTF8(rme::clip::report(readings, seq_.clipSources(), feedbackPairs()));
            CallAfter([this, report]() {
                NoiseReportDialog dlg(this, report, "Clipping Check Report");
                dlg.ShowModal();
            });
        } else if (done->ok && seq_.distortionVersion() != distortionShown_) {
            distortionShown_ = seq_.distortionVersion();
            announceStatus(wxString::FromUTF8(done->text), false);
            const auto plan = seq_.distortionPlan();
            const auto returns = seq_.distortionReturns();
            CallAfter([this, plan, returns]() {
                DistortionResultDialog ask(this, plan.size());
                if (ask.ShowModal() != wxID_OK) return;
                const auto clean = ask.clean();
                announceStatus(wxString::FromUTF8(rme::clip::diagnosisSummary(returns, plan, clean)), false);
                NoiseReportDialog dlg(this, wxString::FromUTF8(rme::clip::diagnose(returns, plan, clean)),
                                      "Find Distortion Result");
                dlg.ShowModal();
            });
        } else if (done->ok && seq_.feedbackVersion() != feedbackShown_) {
            feedbackShown_ = seq_.feedbackVersion();
            for (const auto& [key, db] : seq_.feedbackLevels()) levels_[key] = db;
            const auto pairs = feedbackPairs();
            announceStatus("Feedback check finished. " + wxString::FromUTF8(rme::feedback::summary(pairs, levels_)),
                           !rme::feedback::findLoops(pairs, levels_).empty());
            warnedLoops_.clear();  // the report says it all; warn again only about new loops
            for (const auto& l : rme::feedback::findLoops(pairs, levels_))
                warnedLoops_.insert(rme::feedback::loopKey(l, pairs));
            const wxString report =
                wxString::FromUTF8(rme::feedback::report(pairs, levels_, seq_.feedbackSkipped()));
            CallAfter([this, report]() {
                NoiseReportDialog dlg(this, report, "Feedback Check Report");
                dlg.ShowModal();
            });
        } else {
            announceStatus(wxString::FromUTF8(done->text), !done->ok);
        }
        updateVoiceNames();
        const int limits[3] = {seq_.channelLimit(rme::voice::Bus::Input), seq_.channelLimit(rme::voice::Bus::Playback),
                               seq_.channelLimit(rme::voice::Bus::Output)};
        mixer_->setChannelLimits(limits);
    }
    if (seq_.submixesVersion() != submixesShown_) {  // after a scan, or a rename in the app
        submixesShown_ = seq_.submixesVersion();
        std::vector<std::pair<int, wxString>> list;
        for (const auto& s : seq_.submixes()) list.emplace_back(s.index, wxString::FromUTF8(s.name));
        mixer_->setSubmixes(list);
        std::vector<std::pair<int, std::string>> forSurface;
        for (const auto& sm : seq_.submixes()) forSurface.emplace_back(sm.index, sm.name);
        for (auto& l : surfaces_) l->surface->setSubmixes(forSurface);
        saveLayout();
        // Once: say that effects may have been found, until the user has confirmed the pairs.
        if (!settings_.feedbackPairsConfirmed && !pairsHintGiven_) {
            std::vector<std::string> names;
            for (const auto& s : seq_.submixes()) names.push_back(s.name);
            const auto l = seq_.layout();
            const auto found = rme::feedback::suggestPairs(names, l.rowStrips[0]);
            if (!found.empty()) {
                pairsHintGiven_ = true;
                announceStatus(wxString::Format("%d submixes have an input of the same name, such as %s: perhaps "
                                                "external effects. To be warned of feedback loops, confirm them in "
                                                "Mixer > Feedback Pairs.",
                                                static_cast<int>(found.size()), wxString::FromUTF8(found.front().send)),
                               false);
            }
        }
    }
    // While mixing: check the faders page 1 shows once they have settled (a bank or submix change
    // sends names and faders one by one), and not while a scan walks through the submixes.
    if (levelsChangedAt_ > 0 && now - levelsChangedAt_ >= kLevelsSettleMs && !seq_.busy()) {
        levelsChangedAt_ = 0;
        if (liveLevels_.commit(levels_)) warnFeedbackLoops();
    }
    if (voice_ && voice_->running() && ++voiceNamesTick_ >= 50) {  // about once a second
        voiceNamesTick_ = 0;
        updateVoiceNames();
    }
    if (messages > 0 || !link_.receiving()) updateStatus();
    flushLog();
}

// ---- Voice control ---------------------------------------------------------------------------

void MainFrame::startVoice() {
    if (!VoiceInput::available()) {
        announceStatus("Voice control is only available on Windows so far", true);
        if (voiceItem_) voiceItem_->Check(false);
        return;
    }
    if (!voice_) {
        voice_ = std::make_unique<VoiceInput>(this);
        voice_->onPhrase = [this](const wxString& text, double confidence) { onVoicePhrase(text, confidence); };
        voice_->onStatus = [this](const wxString& text, bool problem) {
            announceStatus(text, problem);
            updateVoiceStatus();
        };
    }
    updateVoiceNames();
    VoiceInput::Options o;
    o.wakeWord = settings_.wakeWord;
    o.deviceName = settings_.voiceDevice;
    voice_->start(o);
    updateVoiceStatus();
}

void MainFrame::stopVoice() {
    if (voice_) voice_->stop();
    updateVoiceStatus();
}

void MainFrame::setVoiceEnabled(bool on) {
    settings_.voiceEnabled = on;
    wxString err;
    if (!SettingsStore::save(settings_, err)) appendLog(err);
    if (on) {
        startVoice();
    } else {
        stopVoice();
        announceStatus("Voice control off", false);
    }
}

void MainFrame::updateVoiceStatus() {
    const bool running = voice_ && voice_->running();
    if (voiceItem_) voiceItem_->Check(running);
    if (!GetStatusBar()) return;
    wxString text = "Voice: off";
    if (running) text = voice_->listening() ? "Voice: " + voice_->deviceName() : wxString("Voice: no headset");
    SetStatusText(text, 3);
}

std::vector<rme::voice::NamedChannel> MainFrame::voiceNames() const {
    std::vector<rme::voice::NamedChannel> out = seq_.learnedNames();
    const auto bus = static_cast<rme::voice::Bus>(mixer_->row());
    for (const wxString& n : mixer_->stripNames()) {
        if (n.empty()) continue;
        const std::string name = n.ToStdString(wxConvUTF8);
        bool known = false;
        for (const auto& o : out) known = known || (o.bus == bus && o.name == name);
        if (!known) out.push_back({bus, 0, name});
    }
    return out;
}

void MainFrame::updateVoiceNames() {
    if (!voice_) return;
    std::vector<std::string> spoken;
    for (const auto& n : voiceNames()) spoken.push_back(rme::voice::spokenName(n.name));
    voice_->setChannelNames(spoken);  // rebuilds the grammar only when the list changed
}

std::optional<rme::voice::ChannelTarget> MainFrame::resolveChannel(const rme::voice::ChannelRef& ch,
                                                                   wxString& error) const {
    // A name in the bank shown: select it there, so the mixer bank stays where it is.
    if (!ch.name.empty() && mixer_->row() == static_cast<int>(ch.bus)) {
        const wxString name = wxString::FromUTF8(ch.name).Trim().Trim(false);
        const auto names = mixer_->stripNames();
        for (size_t k = 0; k < names.size(); ++k)
            if (names[k] == name) return rme::voice::ChannelTarget{ch.bus, true, static_cast<int>(k)};
    }
    if (ch.number > 0) return rme::voice::ChannelTarget{ch.bus, false, ch.number - 1};
    error = wxString::FromUTF8(ch.name) +
            " is not in the mixer bank shown. Say its number, or use Voice, Learn Channel Names first.";
    return std::nullopt;
}

void MainFrame::onVoicePhrase(const wxString& text, double confidence) {
    appendLog(wxString::Format("Voice: heard \"%s\" (confidence %.0f%%)", text, confidence * 100.0));
    const bool sure = confidence >= settings_.voiceMinConfidence;
    // The grammar's catch-all after the wake word comes back as "...". Ordinary talk lands there
    // too, so say so only when the recogniser is reasonably sure it heard the wake word.
    if (text.Contains("...")) {
        if (sure)
            announceStatus("Command not recognised", true);
        else
            appendLog("Voice: ignored, not a command");
        return;
    }
    if (rme::voice::isWakeWordOnly(text.ToStdString(wxConvUTF8), settings_.wakeWord.ToStdString(wxConvUTF8))) {
        if (sure)
            announceStatus("Say a command after " + settings_.wakeWord + ", for example " + settings_.wakeWord +
                               " snapshot 2",
                           false);
        else
            appendLog("Voice: ignored, wake word alone with low confidence");
        return;
    }
    // A command shape heard without enough confidence: do nothing, but say so, so the user
    // knows to repeat it rather than waiting.
    if (!sure) {
        announceStatus("Command not recognised, please repeat", true);
        return;
    }
    const auto cmd = rme::voice::parseVoiceCommand(text.ToStdString(wxConvUTF8), voiceNames(),
                                                   settings_.wakeWord.ToStdString(wxConvUTF8));
    if (!cmd) {
        announceStatus("Command not recognised: " + text, true);
        return;
    }
    if (cmd->action == rme::voice::Action::StopListening) {
        // Not from inside the recogniser's callback.
        CallAfter([this]() { setVoiceEnabled(false); });
        return;
    }
    std::optional<rme::voice::ChannelTarget> target;
    if (cmd->isChannelAction()) {
        wxString error;
        target = resolveChannel(cmd->channel, error);
        if (!target) {
            announceStatus(error, true);
            return;
        }
    }
    // Recognising a test WAV (TOTALMIX_VOICE_TEST_WAV) only logs the command, unless
    // TOTALMIX_VOICE_TEST_RUN=1: a misrecognised test phrase must not change the mix.
    wxString testWav, testRun;
    if (wxGetEnv("TOTALMIX_VOICE_TEST_WAV", &testWav) && !testWav.empty() &&
        !(wxGetEnv("TOTALMIX_VOICE_TEST_RUN", &testRun) && testRun == "1")) {
        announceStatus("Test, would run: " + wxString::FromUTF8(rme::voice::describe(*cmd)), false);
        return;
    }
    std::string err;
    if (!seq_.start(*cmd, target, currentPage(), nowMs(), err)) {
        announceStatus(wxString::FromUTF8(err), true);
        return;
    }
    // Acknowledge at once: a channel outside the bank takes a second or two to reach. The result
    // is announced when the sequence finishes (onTimer) and replaces this if it is still speaking.
    announceStatus(wxString::FromUTF8(rme::voice::describe(*cmd)), false);
}

void MainFrame::learnChannelNames() {
    if (!sock_.isOpen() || !sock_.hasDestination()) {
        announceStatus("Not connected: check TotalMix > OSC Settings", true);
        return;
    }
    std::string err;
    if (!seq_.startNameScan(currentPage(), nowMs(), err)) {
        announceStatus(wxString::FromUTF8(err), true);
        return;
    }
    announceStatus("Learning channel names from TotalMix FX. This can take a minute.", false);
}

void MainFrame::learnSubmixNames() {
    if (!sock_.isOpen() || !sock_.hasDestination()) {
        announceStatus("Not connected: check TotalMix > OSC Settings", true);
        return;
    }
    std::string err;
    if (!seq_.startSubmixScan(currentPage(), nowMs(), err)) {
        announceStatus(wxString::FromUTF8(err), true);
        return;
    }
    // Said on connecting too: the mixer refuses changes until the scan has finished.
    announceStatus("Learning submix names from TotalMix FX. Changes are paused until it finishes.", false);
}

void MainFrame::checkNoise() {
    if (!sock_.isOpen() || !sock_.hasDestination()) {
        announceStatus("Not connected: check TotalMix > OSC Settings", true);
        return;
    }
    if (seq_.busy()) {
        announceStatus("Still working on the last command. Try again when it has finished.", true);
        return;
    }
    NoiseCheckDialog dlg(this, settings_.noiseThresholdDb, settings_.noiseListenSeconds);
    if (dlg.ShowModal() != wxID_OK) return;
    settings_.noiseThresholdDb = dlg.thresholdDb();
    settings_.noiseListenSeconds = dlg.listenSeconds();
    wxString saveErr;
    if (!SettingsStore::save(settings_, saveErr)) appendLog(saveErr);
    std::string err;
    if (!seq_.startNoiseScan(currentPage(), settings_.noiseListenSeconds * 1000LL, nowMs(), err)) {
        announceStatus(wxString::FromUTF8(err), true);
        return;
    }
    announceStatus(wxString::Format("Checking for noise, %d seconds for each bank. Keep everything quiet until the "
                                    "report opens.",
                                    settings_.noiseListenSeconds),
                   false);
}

// ---- Clipping check and distortion test --------------------------------------------------------

void MainFrame::checkClipping() {
    if (!sock_.isOpen() || !sock_.hasDestination()) {
        announceStatus("Not connected: check TotalMix > OSC Settings", true);
        return;
    }
    if (seq_.busy()) {
        announceStatus("Still working on the last command. Try again when it has finished.", true);
        return;
    }
    ClipCheckDialog dlg(this, settings_.clipListenSeconds);
    if (dlg.ShowModal() != wxID_OK) return;
    settings_.clipListenSeconds = dlg.listenSeconds();
    wxString saveErr;
    if (!SettingsStore::save(settings_, saveErr)) appendLog(saveErr);
    std::string err;
    if (!seq_.startClipScan(currentPage(), settings_.clipListenSeconds * 1000LL, nowMs(), err)) {
        announceStatus(wxString::FromUTF8(err), true);
        return;
    }
    announceStatus(wxString::Format("Checking for clipping, %d seconds for each bank. Keep playing until the report "
                                    "opens.",
                                    settings_.clipListenSeconds),
                   false);
}

void MainFrame::findDistortion() {
    if (!sock_.isOpen() || !sock_.hasDestination()) {
        announceStatus("Not connected: check TotalMix > OSC Settings", true);
        return;
    }
    if (seq_.busy()) {
        announceStatus("Still working on the last command. Try again when it has finished.", true);
        return;
    }
    if (!settings_.feedbackPairsConfirmed && !editFeedbackPairs()) return;
    std::vector<wxString> returns;
    for (const auto& p : feedbackPairs()) {
        const wxString r = wxString::FromUTF8(p.ret);
        if (std::find(returns.begin(), returns.end(), r) == returns.end()) returns.push_back(r);
    }
    if (returns.empty()) {
        announceStatus("No effects to test. Add each effect's send and return in Mixer > Feedback Pairs.", true);
        return;
    }
    DistortionTestDialog dlg(this, returns, settings_.distortionStepSeconds);
    if (dlg.ShowModal() != wxID_OK) return;
    settings_.distortionStepSeconds = dlg.stepSeconds();
    wxString saveErr;
    if (!SettingsStore::save(settings_, saveErr)) appendLog(saveErr);
    std::vector<std::string> chosen;
    for (const auto& r : dlg.chosen()) chosen.push_back(r.ToStdString(wxConvUTF8));
    std::string err;
    if (!seq_.startDistortionTest(chosen, settings_.distortionStepSeconds * 1000LL, currentPage(), nowMs(), err)) {
        announceStatus(wxString::FromUTF8(err), true);
        return;
    }
    announceStatus(wxString::Format("Distortion test: %d steps of %d seconds. Start playing now and keep playing "
                                    "until it says Test finished.",
                                    static_cast<int>(rme::clip::distortionPlan(chosen).size()),
                                    settings_.distortionStepSeconds),
                   false);
}

void MainFrame::toggleClipWarnings() {
    settings_.clipWarnings = !settings_.clipWarnings;
    if (clipWarnItem_) clipWarnItem_->Check(settings_.clipWarnings);
    wxString saveErr;
    if (!SettingsStore::save(settings_, saveErr)) appendLog(saveErr);
    announceStatus(settings_.clipWarnings ? "Clipping warnings on" : "Clipping warnings off", false);
}

// ---- Feedback check ----------------------------------------------------------------------------

std::vector<rme::feedback::FxPair> MainFrame::feedbackPairs() const {
    std::vector<rme::feedback::FxPair> out;
    for (const auto& [send, ret] : settings_.feedbackPairs) out.push_back({send, ret});
    return out;
}

void MainFrame::warnFeedbackLoops() {
    const auto pairs = feedbackPairs();
    std::set<std::string> now;
    for (const auto& l : rme::feedback::findLoops(pairs, levels_)) {
        const std::string key = rme::feedback::loopKey(l, pairs);
        now.insert(key);
        if (!warnedLoops_.count(key)) announceStatus("Warning. " + wxString::FromUTF8(rme::feedback::describe(l, pairs)), true);
    }
    warnedLoops_ = now;  // a loop that has gone is warned about again if it comes back
}

bool MainFrame::readyForCopy() {
    if (!sock_.isOpen() || !sock_.hasDestination()) {
        announceStatus("Not connected: check TotalMix > OSC Settings", true);
        return false;
    }
    if (seq_.busy()) {
        announceStatus("Still working on the last command. Try again when it has finished.", true);
        return false;
    }
    return true;
}

wxString MainFrame::feedbackWarning(const std::string& send) const {
    for (const auto& p : feedbackPairs())
        if (p.send == send)
            return "\n\nWarning: " + wxString::FromUTF8(send) +
                   " is an effect send in Feedback Pairs. If the mix has the effect's return in it, this can cause loud "
                   "feedback.";
    return {};
}

void MainFrame::copySubmix() {
    if (!readyForCopy()) return;
    const auto submixes = seq_.submixes();
    if (submixes.size() < 2) {
        wxMessageBox("TotalMix Access does not know the submix names yet. Wait until it has learned them after "
                     "connecting, or choose Mixer > Learn Submix Names, then try again.",
                     "Copy Submix", wxOK | wxICON_INFORMATION, this);
        return;
    }
    wxArrayString names;
    int shown = -1;
    for (const auto& s : submixes) {
        const wxString name = wxString::FromUTF8(s.name);
        if (name == mixer_->submixShown()) shown = static_cast<int>(names.size());
        names.Add(name);
    }
    CopySubmixDialog dlg(this, names, shown);
    if (dlg.ShowModal() != wxID_OK) return;
    const auto& from = submixes[static_cast<size_t>(dlg.from())];
    const auto& to = submixes[static_cast<size_t>(dlg.to())];
    const wxString fromName = names[static_cast<size_t>(dlg.from())], toName = names[static_cast<size_t>(dlg.to())];
    wxString question = "Replace the whole mix of " + toName + " with a copy of the mix of " + fromName + "?\n\n" +
                        "The volume and pan of every input and playback in " + toName +
                        " change. Until TotalMix Access is closed, Mixer > Undo Copy Submix can put the old mix back.";
    question += feedbackWarning(to.name);
    wxMessageDialog ask(this, question, "Copy Submix", wxYES_NO | wxNO_DEFAULT | wxICON_WARNING);
    if (ask.ShowModal() != wxID_YES || !readyForCopy()) return;
    std::string err;
    if (!seq_.startSubmixCopy(from, to, currentPage(), nowMs(), err)) {
        announceStatus(wxString::FromUTF8(err), true);
        return;
    }
    announceStatus("Copying the mix of " + fromName + " to " + toName + ". Changes are paused until it says it has finished.",
                   false);
}

void MainFrame::undoCopySubmix() {
    if (!readyForCopy()) return;
    std::string err;
    if (!seq_.startSubmixUndo(currentPage(), nowMs(), err)) {
        announceStatus(wxString::FromUTF8(err), true);
        return;
    }
    announceStatus("Putting back the old mix of " + wxString::FromUTF8(seq_.undoCopyName()) +
                       ". Changes are paused until it says it has finished.",
                   false);
}

bool MainFrame::editFeedbackPairs() {
    std::vector<std::string> submixes;
    for (const auto& s : seq_.submixes()) submixes.push_back(s.name);
    const auto l = seq_.layout();
    const std::vector<std::string>& inputs = l.rowStrips[0];
    if (submixes.empty() || inputs.empty()) {
        wxMessageBox("TotalMix Access does not know the submix and input names yet. Wait until it has learned them "
                     "after connecting, or choose Mixer > Learn Submix Names, then try again.",
                     "Feedback Pairs", wxOK | wxICON_INFORMATION, this);
        return false;
    }
    const bool suggested = !settings_.feedbackPairsConfirmed;
    const auto start = suggested ? rme::feedback::suggestPairs(submixes, inputs) : feedbackPairs();
    FeedbackPairsDialog dlg(this, start, suggested, submixes, inputs);
    if (dlg.ShowModal() != wxID_OK) return false;
    settings_.feedbackPairs.clear();
    for (const auto& p : dlg.pairs()) settings_.feedbackPairs.emplace_back(p.send, p.ret);
    settings_.feedbackPairsConfirmed = true;
    wxString saveErr;
    if (!SettingsStore::save(settings_, saveErr)) appendLog(saveErr);
    warnFeedbackLoops();
    return true;
}

void MainFrame::checkFeedback() {
    if (!sock_.isOpen() || !sock_.hasDestination()) {
        announceStatus("Not connected: check TotalMix > OSC Settings", true);
        return;
    }
    if (seq_.busy()) {
        announceStatus("Still working on the last command. Try again when it has finished.", true);
        return;
    }
    if (!settings_.feedbackPairsConfirmed && !editFeedbackPairs()) return;
    const auto pairs = feedbackPairs();
    if (pairs.empty()) {
        announceStatus("No effect pairs to check. Add them in Mixer > Feedback Pairs.", true);
        return;
    }
    // Each send once, with its /setSubmix value; a name TotalMix FX does not have is reported.
    std::vector<rme::voice::CommandSequencer::Submix> sends;
    for (const auto& p : pairs) {
        if (std::any_of(sends.begin(), sends.end(), [&](const auto& s) { return s.name == p.send; })) continue;
        rme::voice::CommandSequencer::Submix s{-1, p.send};
        for (const auto& k : seq_.submixes())
            if (k.name == p.send) s.index = k.index;
        sends.push_back(s);
    }
    std::string err;
    if (!seq_.startFeedbackScan(sends, currentPage(), nowMs(), err)) {
        announceStatus(wxString::FromUTF8(err), true);
        return;
    }
    announceStatus(wxString::Format("Checking for feedback in %d submixes. Changes are paused until the report opens.",
                                    static_cast<int>(sends.size())),
                   false);
}

void MainFrame::learnSubmixNamesOnce() {
    // Names the entries of the Submix list when TotalMix FX first answers; Mixer > Learn
    // Submix Names repeats it. What the last scan learned is used instead if it still fits.
    if (!seq_.submixes().empty() || seq_.busy()) return;
    if (settings_.layout.empty()) {
        learnSubmixNames();
        return;
    }
    rme::voice::CommandSequencer::Layout saved;
    for (const auto& [index, name] : settings_.layout.submixes) saved.submixes.push_back({index, name});
    for (int b = 0; b < 3; ++b) {
        saved.rowStrips[b] = settings_.layout.rowStrips[b];
        saved.rowLast[b] = settings_.layout.rowLast[b];
    }
    std::string err;
    if (!seq_.startLayoutCheck(saved, currentPage(), nowMs(), err)) announceStatus(wxString::FromUTF8(err), true);
}

void MainFrame::saveLayout() {
    const auto l = seq_.layout();
    Settings::Layout out;
    for (const auto& s : l.submixes) out.submixes.emplace_back(s.index, s.name);
    for (int b = 0; b < 3; ++b) {
        out.rowStrips[b] = l.rowStrips[b];
        out.rowLast[b] = l.rowLast[b];
    }
    settings_.layout = std::move(out);
    wxString err;
    if (!SettingsStore::save(settings_, err)) appendLog(err);
}

void MainFrame::showVoiceSettings() {
    VoiceSettingsDialog dlg(this, settings_);
    if (dlg.ShowModal() != wxID_OK) return;
    settings_ = dlg.result();
    wxString err;
    if (!SettingsStore::save(settings_, err)) announceStatus(err, true);
    if (settings_.voiceEnabled)
        startVoice();  // restarts with the new wake word and microphone
    else if (voice_ && voice_->running())
        setVoiceEnabled(false);
}

void MainFrame::showVoiceCommands() {
    const wxString w = settings_.wakeWord;
    wxMessageBox(
        "Voice control listens on a headset microphone. Start every command with the wake word, \"" + w +
            "\".\n"
            "\n"
            "  " + w + " snapshot 1 to 8\n"
            "  " + w + " reverb on / off,  " + w + " echo on / off\n"
            "  " + w + " undo,  " + w + " redo,  " + w + " stop listening\n"
            "\n"
            "Channels: input, playback or output and a number (input 5), or a channel name (vocal).\n"
            "Names in the bank shown always work; Voice > Learn Channel Names learns the rest.\n"
            "For a stereo channel, use the number of its left channel.\n"
            "\n"
            "  " + w + " input 5 volume minus 10\n"
            "  " + w + " input 5 volume plus 3   (up to plus 6)\n"
            "  " + w + " input 5 volume zero / volume off\n"
            "  " + w + " input 5 volume up 3 / volume down 6   (raising stops at 0 dB)\n"
            "  " + w + " input 5 mute / unmute\n"
            "  " + w + " input 5 pan left 30 / pan right 100 / pan center\n"
            "  " + w + " input 5 effects send minus 12 / effects send off\n"
            "\n"
            "Add \"point five\" for half decibels (minus 3 point 5). Each command is confirmed when it is done.",
        "Voice Commands", wxOK | wxICON_INFORMATION, this);
}

wxString MainFrame::noReplyMessage() const {
    using R = rme::SendPortCheck::Result;
    const int port = settings_.sendPort;
    const rme::SendPortCheck c = rme::checkSendPort(settings_.host.ToStdString(wxConvUTF8), static_cast<uint16_t>(port));

    wxString text = "No reply from TotalMix FX.";
    // Level meters arrive unasked, so TotalMix FX can be sending to us while not receiving.
    if (link_.lastCheckGotData()) text += " It is sending level meters to this program, but did not react to its request.";

    // Where TotalMix FX really listens (only known when it runs on this computer).
    wxString listenHint;
    if (c.result == R::Other || c.result == R::Free) {
        const std::vector<uint16_t> tm = rme::totalMixListenPorts();
        if (tm.size() == 1) {
            listenHint = wxString::Format(" TotalMix FX is listening on port %d: set the Send port to %d in TotalMix > "
                                          "OSC Settings (Ctrl+M).",
                                          tm[0], tm[0]);
        } else if (tm.size() > 1) {
            wxString list;
            for (uint16_t p : tm) list += (list.empty() ? "" : ", ") + wxString::Format("%d", p);
            listenHint = " TotalMix FX is listening on ports " + list +
                         ": set the Send port to the 'Port incoming' of the remote controller you use, in TotalMix > "
                         "OSC Settings (Ctrl+M).";
        }
    }

    switch (c.result) {
        case R::Other: {
            text += wxString::Format(" UDP port %d on this computer is in use by %s, not by TotalMix FX, so TotalMix FX "
                                     "cannot receive OSC on it.",
                                     port, wxString::FromUTF8(c.process));
            if (!listenHint.empty()) return text + listenHint;
            // Suggest a free port for TotalMix FX's "Port incoming".
            int freePort = 0;
            for (int p = port + 1; p < port + 100 && p <= 65535 && !freePort; ++p) {
                bool supported = false;
                if (p != settings_.receivePort && rme::udpPortOwners(static_cast<uint16_t>(p), supported).empty() &&
                    supported)
                    freePort = p;
            }
            return text + wxString::Format(
                              " In TotalMix FX, Options > Settings > OSC, set 'Port incoming' to a free port%s, turn "
                              "Options > Enable OSC Control off and on, then set the same Send port here in TotalMix > "
                              "OSC Settings (Ctrl+M).",
                              freePort ? wxString::Format(" such as %d", freePort) : wxString());
        }
        case R::Free:
            text += wxString::Format(" Nothing on this computer is listening on UDP port %d.", port);
            if (!listenHint.empty()) return text + listenHint;
            return text + " TotalMix FX's OSC control is not active or uses another 'Port incoming'. In TotalMix FX "
                          "check Options > Enable OSC Control and Options > Settings > OSC.";
        case R::TotalMix:
            return text + wxString::Format(
                              " TotalMix FX is listening on port %d. In TotalMix FX, Options > Settings > OSC, check "
                              "that 'Remote Controller Address' is this computer and 'Port outgoing' is %d.",
                              port, settings_.receivePort);
        case R::Self:
            return text + wxString::Format(" The Send port and Receive port are both %d; they must be different. "
                                           "Change them in TotalMix > OSC Settings (Ctrl+M).",
                                           port);
        case R::NotChecked: break;
    }
    return text + wxString::Format(" Sending to %s:%d. In TotalMix FX check Options > Enable OSC Control and the OSC "
                                   "settings (TotalMix > OSC Settings here shows what to set).",
                                   settings_.host, port);
}

void MainFrame::appendLog(const wxString& line) {
    pendingLog_ += wxDateTime::UNow().Format("%H:%M:%S.%l ") + line + "\n";
}

void MainFrame::flushLog() {
    if (pendingLog_.empty()) return;
    // Keep the log to a reasonable size.
    constexpr long kMaxChars = 400000;
    if (log_->GetLastPosition() > kMaxChars) log_->Remove(0, log_->GetLastPosition() - kMaxChars / 2);
    log_->AppendText(pendingLog_);
    pendingLog_.clear();
}

void MainFrame::announceStatus(const wxString& text, bool problem) {
    appendLog((problem ? "Problem: " : "") + text);
    SetStatusText(text, 0);
    a11y::announce(this, text);
}

void MainFrame::updateStatus() {
    if (!GetStatusBar()) return;
    SetStatusText(sock_.isOpen() ? wxString::Format("To %s:%d, from port %d", settings_.host, settings_.sendPort,
                                                    settings_.receivePort)
                                 : wxString("Not connected"),
                  1);
    SetStatusText(link_.receiving() ? "TotalMix FX: receiving" : "TotalMix FX: no data", 2);
}

void MainFrame::showSettings() {
    OscSettingsDialog dlg(this, settings_);
    if (dlg.ShowModal() != wxID_OK) {
        if (firstRun_) appendLog("Using the default settings. TotalMix > OSC Settings (Ctrl+M) changes them.");
        firstRun_ = false;
        return;
    }
    firstRun_ = false;
    const Settings old = settings_;
    settings_ = dlg.result();
    wxString err;
    if (!SettingsStore::save(settings_, err)) announceStatus(err, true);
    if (settings_.bankSize != old.bankSize) {
        mixer_->setBankSize(settings_.bankSize);
        for (auto& l : surfaces_) l->surface->setBankSize(settings_.bankSize);
        if (currentPage() == 1) refreshPage();
    }
    if (!settings_.sameConnection(old) || !sock_.isOpen())
        openConnection();
    else
        announceStatus("Settings saved", false);
}

void MainFrame::speakLevels() {
    wxString text;
    switch (tab()) {
        case 1:
            text = mixer_->levelSummary(wxWindow::FindFocus());
            if (text.empty()) text = "Move to a channel strip to hear its level";
            break;
        case 2: text = pages_[0]->levelSummary(); break;
        default: text = "This page has no level meters"; break;
    }
    if (text.empty()) text = "No level data";
    SetStatusText(text, 0);
    a11y::announce(this, text);
}

void MainFrame::loadQuickWorkspace() {
    const long n = wxGetNumberFromUser("Number of the Quick Workspace to load (1 to 30):", "Quick Workspace:",
                                       "Load Quick Workspace", 1, 1, 30, this);
    if (n < 1) return;
    quietUntil_ = nowMs() + kQuietMs;
    ctx_.sendFloat(rme::kLoadQuickWorkspace, static_cast<float>(n));
    announceStatus(wxString::Format("Quick Workspace %ld requested", n), false);
}

bool MainFrame::findQuickWorkspaces(const wxString& title, const wxString& action, wxString& folder,
                                    std::vector<RenameChannelDialog::Slot>& slots) {
    folder = totalMixFolder();
    if (folder.empty()) {
        wxMessageBox("TotalMix Access can only find TotalMix FX's Quick Workspaces on Windows so far, so this "
                     "command does not work here. Use TotalMix FX itself instead.",
                     title, wxOK | wxICON_ERROR, this);
        return false;
    }
    std::string prefs;
    readBytes(folder + "\\rme.totalmix.preferences.xml", prefs);  // only for the slot names
    const auto slotNames = rme::workspace::quickWorkspaceNames(prefs);
    for (int s = 1; s <= rme::workspace::kMaxQuickWorkspace; ++s) {
        const wxFileName file(folder, rme::workspace::quickWorkspaceFile(s));
        if (!file.FileExists()) continue;
        const wxString slotName = wxString::FromUTF8(slotNames[static_cast<size_t>(s - 1)]);
        wxString label = wxString::Format("%d: ", s) + (slotName.empty() ? wxString("no name") : slotName);
        const wxDateTime saved = file.GetModificationTime();
        if (saved.IsValid()) label += ", saved " + saved.Format("%d %B %Y at %H:%M");
        slots.push_back({s, label});
    }
    if (slots.empty()) {
        wxMessageBox("No Quick Workspace was found in " + folder +
                         ".\n\nIn TotalMix FX, save your current setup as a Quick Workspace, then " + action + ".",
                     title, wxOK | wxICON_ERROR, this);
        return false;
    }
    return true;
}

bool MainFrame::workspaceIsCurrent(const std::string& doc, int slot, const wxString& title, const wxString& again) {
    for (const auto& n : seq_.learnedNames()) {
        std::string inFile, e;
        if (!rme::workspace::readChannelName(doc, static_cast<int>(n.bus), n.number - 1, inFile, e) || inFile.empty())
            continue;  // TotalMix's default name: not stored, so it cannot be compared
        if (wxString::FromUTF8(inFile) == wxString::FromUTF8(n.name).Trim().Trim(false)) continue;
        wxMessageBox(wxString::Format("Quick Workspace %d does not hold your current mix. In it, %s channel %d is "
                                      "called %s, but TotalMix FX calls it %s. Loading it would bring back that "
                                      "older mix, so nothing was changed.\n\nIn TotalMix FX, save your current "
                                      "setup to Quick Workspace %d, then %s.",
                                      slot, BusSelector::rowName(static_cast<int>(n.bus)), n.number,
                                      wxString::FromUTF8(inFile), wxString::FromUTF8(n.name), slot, again),
                     title, wxOK | wxICON_ERROR, this);
        return false;
    }
    return true;
}

bool MainFrame::replaceWorkspace(const wxString& path, const std::string& doc, const wxString& title,
                                 const wxString& failed) {
    // Keep the file as it was, then replace it in one step so TotalMix FX never sees half a file.
    const wxString backup = path + ".bak";
    const wxString tmp = path + ".tmp";
    if (!wxCopyFile(path, backup, true) || !writeBytes(tmp, doc) || !wxRenameFile(tmp, path, true)) {
        wxRemoveFile(tmp);
        wxMessageBox(failed + "TotalMix Access could not write " + path +
                         ". Check that the folder is not read-only and that there is free disk space, then try "
                         "again. The file was not changed.",
                     title, wxOK | wxICON_ERROR, this);
        return false;
    }
    return true;
}

// TotalMix FX ignores names sent over OSC, so a rename goes through a Quick Workspace: the user
// saves the current mix there, this writes the new name into the file, and /loadQuickWorkspace
// makes TotalMix FX load it. The file is found by the channel's number, which comes from Learn
// Channel Names.
void MainFrame::renameChannel() {
    const wxString title = "Rename Channel";
    if (seq_.busy() || rename_) {
        announceStatus("Still working on the last command. Rename the channel when it has finished.", true);
        return;
    }
    if (!sock_.isOpen() || !sock_.hasDestination()) {
        announceStatus("Not connected: check TotalMix > OSC Settings", true);
        return;
    }
    const int row = mixer_->row();
    const int page = tab();
    wxWindow* const focus = wxWindow::FindFocus();
    const wxString rowName = BusSelector::rowName(row);
    wxString name;
    switch (page) {
        case 1: {
            bool inStrip = false;
            name = mixer_->stripNameAt(wxWindow::FindFocus(), inStrip);
            if (!inStrip) {
                announceStatus("Move to a channel strip on the Mixer tab, then press F2 to rename that channel", true);
                return;
            }
            break;
        }
        case 2: name = pages_[0]->channelName(); break;
        default:
            announceStatus("Rename Channel works on the Mixer and Channel Settings tabs", true);
            return;
    }
    name.Trim().Trim(false);
    if (name.empty()) {
        announceStatus("TotalMix FX has not sent this channel's name yet. Press F5 to refresh the page, then try again.",
                       true);
        return;
    }

    // The channel number, from the names learned on this row.
    const auto bus = static_cast<rme::voice::Bus>(row);
    const auto learned = seq_.learnedNames();
    std::vector<int> numbers;
    for (const auto& n : learned)
        if (n.bus == bus && wxString::FromUTF8(n.name).Trim().Trim(false) == name) numbers.push_back(n.number);
    if (numbers.empty()) {
        const int answer = wxMessageBox(
            "TotalMix Access does not know the channel number of " + name + " on the " + rowName +
                " row yet. It needs the number to find the channel in the workspace file.\n\n"
                "Learn the channel names now? This takes about two minutes. When it has finished, press F2 again.",
            title, wxYES_NO | wxICON_QUESTION, this);
        if (answer == wxYES) learnChannelNames();
        return;
    }
    if (numbers.size() > 1) {
        wxString list;
        for (size_t i = 0; i < numbers.size(); ++i)
            list += (i == 0 ? "" : i + 1 == numbers.size() ? " and " : ", ") + wxString::Format("%d", numbers[i]);
        wxMessageBox("More than one channel on the " + rowName + " row is called " + name + " (channels " + list +
                         "), so TotalMix Access cannot tell which one to rename. Give one of them another name in "
                         "TotalMix FX, run Voice, Learn Channel Names, then try again.",
                     title, wxOK | wxICON_ERROR, this);
        return;
    }
    const int number = numbers.front();

    // Where TotalMix FX is now, to go back there after loading the workspace: the bank by the
    // number of its first strip, and the channel by its offset in the bank.
    auto trimmed = [](wxString s) { return s.Trim().Trim(false); };
    const auto bank = mixer_->stripNames();
    int bankStart = 0, offset = -1;
    if (!bank.empty())
        for (const auto& n : learned)
            if (n.bus == bus && trimmed(wxString::FromUTF8(n.name)) == trimmed(bank.front())) {
                bankStart = n.number;
                break;
            }
    for (size_t k = 0; k < bank.size(); ++k)
        if (trimmed(bank[k]) == name) offset = static_cast<int>(k);
    if (bankStart == 0 || offset < 0) {
        bankStart = number;  // the first strip is not known: show the renamed channel first
        offset = 0;
    }

    // The Quick Workspaces that exist.
    wxString folder;
    std::vector<RenameChannelDialog::Slot> slots;
    if (!findQuickWorkspaces(title, "press F2 again", folder, slots)) return;

    RenameChannelDialog dlg(this, wxString::Format("%s row, %s, channel %d", rowName, name, number), name, slots,
                            settings_.renameQuickWorkspace);
    if (dlg.ShowModal() != wxID_OK) return;
    const wxString newName = dlg.newName();
    const int slot = dlg.slot();
    if (slot < 1) return;
    if (slot != settings_.renameQuickWorkspace) {
        settings_.renameQuickWorkspace = slot;
        wxString err;
        if (!SettingsStore::save(settings_, err)) appendLog(err);
    }
    if (newName == name) {
        announceStatus("The name is unchanged", false);
        return;
    }

    // Read the workspace, and make sure it holds the mix TotalMix FX shows: every name it has for
    // a learned channel must match. Otherwise loading it would bring back an older mix.
    const wxString path = wxFileName(folder, rme::workspace::quickWorkspaceFile(slot)).GetFullPath();
    const wxString failed = "Could not rename " + name + ". ";
    std::string doc, err;
    if (!readBytes(path, doc)) {
        wxMessageBox(failed + "TotalMix Access could not read " + path +
                         ". Check that the file exists and is not open in another program, then try again.",
                     title, wxOK | wxICON_ERROR, this);
        return;
    }
    std::string stored;
    if (!rme::workspace::readChannelName(doc, row, number - 1, stored, err)) {
        wxMessageBox(failed + wxString::FromUTF8(err) + ".\n\nFile: " + path, title, wxOK | wxICON_ERROR, this);
        return;
    }
    if (!workspaceIsCurrent(doc, slot, title, "press F2 again")) return;

    const std::string utf8 = newName.ToStdString(wxConvUTF8);
    if (!rme::workspace::setChannelName(doc, row, number - 1, utf8, err)) {
        wxMessageBox(failed + wxString::FromUTF8(err) + ".\n\nFile: " + path, title, wxOK | wxICON_ERROR, this);
        return;
    }
    if (!replaceWorkspace(path, doc, title, failed)) return;
    const wxString backup = path + ".bak";
    appendLog("Rename: " + path + " now names " + rowName + wxString::Format(" channel %d ", number) +
              (newName.empty() ? wxString("with TotalMix FX's default name") : "\"" + newName + "\"") +
              "; the previous file is " + backup);

    quietUntil_ = nowMs() + kRenameLoadMs + kQuietMs;
    voiceQuietUntil_ = quietUntil_;  // no "Inputs row" while the workspace loads
    ctx_.sendFloat(rme::kLoadQuickWorkspace, static_cast<float>(slot));
    seq_.renameLearned(bus, number, utf8);
    if (!seq_.submixes().empty()) {
        if (utf8.empty()) {
            // TotalMix FX's default name is not known here: learn the names again at the next start.
            settings_.layout = {};
            wxString saveErr;
            if (!SettingsStore::save(settings_, saveErr)) appendLog(saveErr);
        } else {
            seq_.renameInLayout(bus, name.ToStdString(wxConvUTF8), utf8);
            saveLayout();
        }
    }
    if (!utf8.empty() && bus != rme::voice::Bus::Playback) {  // keep the feedback pairs
        const std::string old = name.ToStdString(wxConvUTF8);
        bool changed = false;
        for (auto& [send, ret] : settings_.feedbackPairs) {
            std::string& n = bus == rme::voice::Bus::Output ? send : ret;
            if (n == old) {
                n = utf8;
                changed = true;
            }
        }
        if (changed) {
            wxString saveErr;
            if (!SettingsStore::save(settings_, saveErr)) appendLog(saveErr);
        }
    }
    updateVoiceNames();
    PendingRename r;
    r.at = nowMs() + kRenameLoadMs;
    r.page = page;
    r.row = row;
    r.bankStart = bankStart;
    r.offset = offset;
    r.slot = slot;
    r.oldName = name;
    r.newName = newName;
    r.backup = backup;
    r.focus = focus;
    rename_ = r;
    announceStatus(wxString::Format("Renaming %s. Loading Quick Workspace %d.", name, slot), false);
}

// TotalMix FX has no OSC command for mirrors either: as for a rename, the change goes into the Quick
// Workspace that holds the current mix, and TotalMix FX loads it.
void MainFrame::changeMirror(bool remove) {
    const wxString title = remove ? "Remove Mirror" : "Mirror Submix";
    if (rename_) {
        announceStatus("Still working on the last command. Try again when it has finished.", true);
        return;
    }
    if (!readyForCopy()) return;
    const auto submixes = seq_.submixes();
    if (submixes.size() < 2) {
        wxMessageBox("TotalMix Access does not know the submix names yet, so it cannot find the outputs in the workspace "
                     "file. Wait until it has learned them after connecting, or choose Mixer > Learn Submix Names, then try "
                     "again.",
                     title, wxOK | wxICON_INFORMATION, this);
        return;
    }
    const wxString again = "try again";
    wxString folder;
    std::vector<RenameChannelDialog::Slot> slots;
    if (!findQuickWorkspaces(title, again, folder, slots)) return;
    wxArrayString names;
    int shown = -1;
    for (const auto& s : submixes) {
        const wxString name = wxString::FromUTF8(s.name);
        if (name == mixer_->submixShown()) shown = static_cast<int>(names.size());
        names.Add(name);
    }
    wxWeakRef<wxWindow> focus(wxWindow::FindFocus());
    MirrorSubmixDialog dlg(this, remove, names, shown, slots, settings_.renameQuickWorkspace);
    if (dlg.ShowModal() != wxID_OK || dlg.slot() < 1) return;
    const int slot = dlg.slot();
    const auto& to = submixes[static_cast<size_t>(dlg.to())];
    const wxString toName = names[static_cast<size_t>(dlg.to())];
    const wxString path = wxFileName(folder, rme::workspace::quickWorkspaceFile(slot)).GetFullPath();
    const wxString failed = remove ? "Could not remove the mirror. " : "Could not set the mirror. ";
    std::string doc, err;
    if (!readBytes(path, doc)) {
        wxMessageBox(failed + "TotalMix Access could not read " + path +
                         ". Check that the file exists and is not open in another program, then try again.",
                     title, wxOK | wxICON_ERROR, this);
        return;
    }
    if (!workspaceIsCurrent(doc, slot, title, again)) return;
    // The outputs too, by the numbers and names of the submixes.
    for (const auto& s : submixes) {
        std::string inFile;
        if (rme::workspace::readChannelName(doc, 2, s.index, inFile, err) &&
            (inFile.empty() || wxString::FromUTF8(inFile) == wxString::FromUTF8(s.name).Trim().Trim(false)))
            continue;  // empty: TotalMix FX's default name, which cannot be compared
        wxMessageBox(failed + wxString::Format("Quick Workspace %d does not match TotalMix FX: ", slot) +
                         (inFile.empty() ? wxString::FromUTF8(err)
                                         : "it calls an output " + wxString::FromUTF8(inFile) + " that TotalMix FX calls " +
                                               wxString::FromUTF8(s.name)) +
                         ".\n\nIn TotalMix FX, save your current setup to that Quick Workspace. If the names changed, choose "
                         "Mixer > Learn Submix Names. Then try again. Nothing was changed.",
                     title, wxOK | wxICON_ERROR, this);
        return;
    }
    auto nameOf = [&](int index) {
        for (size_t i = 0; i < submixes.size(); ++i)
            if (submixes[i].index == index) return names[i];
        return wxString::Format("output %d", index + 1);
    };
    wxString question, done;
    bool changed = false;
    if (remove) {
        int source = -1;
        if (rme::workspace::readMirror(doc, to.index, source, err) && source < 0) {
            wxString list;
            for (const auto& s : submixes)
                if (int of = -1; rme::workspace::readMirror(doc, s.index, of, err) && of >= 0)
                    list += "\n" + wxString::FromUTF8(s.name) + " follows " + nameOf(of);
            wxMessageBox(toName + wxString::Format(" is not a mirror in Quick Workspace %d, so nothing was changed. ", slot) +
                             (list.empty() ? wxString("No output is a mirror in it.") : "The mirrors in it are:" + list),
                         title, wxOK | wxICON_INFORMATION, this);
            return;
        }
        changed = rme::workspace::removeMirror(doc, to.index, err);
        question = "Stop " + toName + " from following " + nameOf(source) + "? It keeps the mix it has.";
        done = toName + " no longer follows " + nameOf(source);
    } else {
        const auto& from = submixes[static_cast<size_t>(dlg.from())];
        const wxString fromName = names[static_cast<size_t>(dlg.from())];
        changed = rme::workspace::setMirror(doc, from.index, to.index, err);
        question = "Make " + toName + " follow the mix of " + fromName + "? The mix " + toName +
                   " has now is replaced. Its own volume stays as it is." + feedbackWarning(to.name);
        done = toName + " follows the mix of " + fromName;
    }
    if (!changed) {
        wxMessageBox(failed + wxString::FromUTF8(err) + ".\n\nNothing was changed. File: " + path, title,
                     wxOK | wxICON_ERROR, this);
        return;
    }
    const wxDateTime saved = wxFileName(path).GetModificationTime();
    question += wxString::Format("\n\nTotalMix FX will load Quick Workspace %d", slot);
    if (saved.IsValid()) question += ", saved " + saved.Format("%d %B %Y at %H:%M");
    question += ". Anything you changed in TotalMix FX after that is lost, including volumes.";
    if (!saved.IsValid() || wxDateTime::Now() - saved > wxTimeSpan::Minutes(10))
        question += "\n\nWarning: it was not saved in the last ten minutes. Unless you are sure it is your current setup, "
                    "choose No and save it again in TotalMix FX first.";
    wxMessageDialog ask(this, question, title, wxYES_NO | wxNO_DEFAULT | wxICON_WARNING);
    if (ask.ShowModal() != wxID_YES || !readyForCopy()) return;
    std::string now;
    if (!readBytes(path, now) || wxFileName(path).GetModificationTime() != saved) {
        announceStatus("The Quick Workspace was saved again in the meantime. Nothing was changed; try again.", true);
        return;
    }
    if (!replaceWorkspace(path, doc, title, failed)) return;
    if (slot != settings_.renameQuickWorkspace) {
        settings_.renameQuickWorkspace = slot;
        wxString saveErr;
        if (!SettingsStore::save(settings_, saveErr)) appendLog(saveErr);
    }
    appendLog(title + ": changed " + path + "; the previous file is " + path + ".bak");
    quietUntil_ = nowMs() + kRenameLoadMs + kQuietMs;
    voiceQuietUntil_ = quietUntil_;
    ctx_.sendFloat(rme::kLoadQuickWorkspace, static_cast<float>(slot));
    PendingRename r;
    r.at = nowMs() + kRenameLoadMs;
    r.page = tab();
    r.row = mixer_->row();
    const auto bank = mixer_->stripNames();  // go back to the bank shown now
    if (!bank.empty())
        for (const auto& n : seq_.learnedNames())
            if (static_cast<int>(n.bus) == r.row &&
                wxString::FromUTF8(n.name).Trim().Trim(false) == wxString(bank.front()).Trim().Trim(false)) {
                r.bankStart = n.number;
                break;
            }
    r.slot = slot;
    r.done = done;
    r.focus = focus.get();
    rename_ = r;
    announceStatus(wxString::Format("Loading Quick Workspace %d", slot), false);
}

void MainFrame::checkRename(int64_t now) {
    if (!rename_ || now < rename_->at) return;
    PendingRename& p = *rename_;
    quietUntil_ = now + kQuietMs;
    voiceQuietUntil_ = quietUntil_;
    switch (p.step++) {
        case 0:  // the workspace has loaded: back to the row
            send(rme::OscMessage(rme::pageAddress(1)));
            mixer_->selectRow(p.row);
            p.at = now + kRenameStepMs;
            return;
        case 1:  // the bank, and the channel on Channel Settings
            if (p.bankStart > 0) ctx_.sendFloat(rme::kSetBankStart, static_cast<float>(p.bankStart - 1));
            if (p.page == 2 && p.offset >= 0) ctx_.sendFloat(rme::kSetOffsetInBank, static_cast<float>(p.offset));
            p.at = now + kRenameStepMs;
            return;
        case 2:  // ask for the page again
            refreshPage();
            p.at = now + kRenameCheckMs;
            return;
        default: break;
    }
    const PendingRename r = p;
    rename_.reset();
    std::vector<wxString> shown;
    if (tab() == 2)
        shown.push_back(pages_[0]->channelName());
    else
        shown = mixer_->stripNames();
    auto has = [&](const wxString& n) {
        for (const auto& s : shown)
            if (wxString(s).Trim().Trim(false) == n) return true;
        return false;
    };
    if (r.focus && r.focus->IsShownOnScreen())
        r.focus->SetFocus();
    else if (tab() == 1)
        mixer_->takeFocus();
    if (!r.done.empty()) {
        // TotalMix FX does not report mirrors, so this can only say what the workspace has.
        announceStatus(wxString::Format("Asked TotalMix FX to load Quick Workspace %d. In it, ", r.slot) + r.done, false);
        return;
    }
    const bool sameRow = mixer_->row() == r.row;
    if (!r.newName.empty() && has(r.newName)) {
        announceStatus(r.oldName + " is now called " + r.newName, false);
    } else if (r.newName.empty() && sameRow && !has(r.oldName)) {
        announceStatus(r.oldName + " has TotalMix FX's default name again", false);
    } else {
        announceStatus(wxString::Format("TotalMix Access asked TotalMix FX to load Quick Workspace %d, but cannot see "
                                        "the new name in the channels shown. Check the channel in TotalMix FX. If "
                                        "the workspace did not load, load Quick Workspace %d there yourself.",
                                        r.slot, r.slot),
                       true);
    }
}

// ---- Control surface ---------------------------------------------------------------------------

void MainFrame::updateSurfaces() {
    std::vector<std::unique_ptr<SurfaceLink>> keep;
    bool added = false;
    for (const SurfaceSettings& c : settings_.surfaces) {
        if (!c.enabled) continue;
        auto same = std::find_if(surfaces_.begin(), surfaces_.end(), [&c](const auto& l) { return l && l->config == c; });
        if (same != surfaces_.end()) {
            keep.push_back(std::move(*same));
            continue;
        }
        auto link = std::make_unique<SurfaceLink>();
        link->config = c;
        SurfaceLink* l = link.get();
        rme::mackie::SurfaceHost host;
        host.beginChange = [this]() { return surfaceBeginChange(); };
        host.sendOsc = [this](const rme::OscMessage& m) { send(m); };
        host.sendMidi = [l](const rme::Bytes& b) { l->midi.send(b); };
        host.say = [this](const std::string& text) {
            // Not while a voice command or scan walks TotalMix FX through its pages: what it shows
            // then is not what the surfaces control.
            if (!seq_.busy()) appAnnouncer_.post("surface", wxString::FromUTF8(text));
        };
        host.sayChange = [this](const std::string& key, const std::string& text) {
            // As ctx_.announceChange, but said only once the control has been still for a second:
            // knobs are often turned a click at a time. The Mixer tab's announcement of the same
            // change has the same key, so only one is said.
            if (seq_.busy() || nowMs() < voiceQuietUntil_) return;
            announcer_.post(wxString::FromUTF8(key), wxString::FromUTF8(text), kSurfaceSettleMs);
        };
        host.navigate = [this](rme::mackie::Nav where) { surfaceNavigate(where); };
        host.run = [this](const rme::voice::Command& c) { surfaceRun(c); };
        l->surface = std::make_unique<rme::mackie::Surface>(std::move(host));
        l->surface->setModel(c.beatStepPro ? rme::mackie::Model::BeatStepPro : rme::mackie::Model::MackieControl);
        l->surface->setName(c.name.ToStdString(wxConvUTF8));
        l->surface->setBankSize(settings_.bankSize);
        std::vector<std::pair<int, std::string>> submixes;
        for (const auto& sm : seq_.submixes()) submixes.emplace_back(sm.index, sm.name);
        l->surface->setSubmixes(std::move(submixes));
        keep.push_back(std::move(link));
        added = true;
        openSurface(*l, false);
    }
    // The rest were removed, turned off or changed: closing them frees their ports.
    for (auto& old : surfaces_)
        if (old && old->midi.isOpen()) announceStatus(old->config.name + " off", false);
    surfaces_ = std::move(keep);
    // A new surface knows nothing of the mixer yet: have TotalMix FX send the mixer page again. (On
    // another tab, it does so when a surface first goes to the Mixer tab.)
    if (added && currentPage() == 1 && sock_.isOpen()) refreshPage();
}

void MainFrame::openSurface(SurfaceLink& l, bool retrying) {
    l.midi.close();
    l.pads.close();
    l.retryAt = 0;
    const wxString& name = l.config.name;
    if (!MidiPort::available()) {
        announceStatus("Control surfaces are only available on Windows so far", true);
        return;
    }
    const bool bsp = l.config.beatStepPro;
    // An interface may put the pads on the same port as the rest: then it is opened once.
    l.padsOnMain = bsp && l.config.padInput == l.config.input;
    std::string err;
    // Nothing is sent to a BeatStep Pro: notes there could play its sequencers.
    bool ok = l.midi.open(l.config.input.ToStdString(wxConvUTF8),
                          bsp ? std::string() : l.config.output.ToStdString(wxConvUTF8), err);
    if (ok && bsp && !l.config.padInput.empty() && !l.padsOnMain) {
        ok = l.pads.open(l.config.padInput.ToStdString(wxConvUTF8), std::string(), err);
        if (!ok) l.midi.close();  // the error names the pads' port
    }
    if (!ok) {
        // Try again every few seconds: the surface may be switched on or plugged in later. The
        // same problem is said only once.
        l.retryAt = nowMs() + 5000;
        if (!retrying || err != l.error) announceStatus(name + ": " + wxString::FromUTF8(err), true);
        l.error = err;
        return;
    }
    l.error.clear();
    l.surface->refresh();
    announceStatus(bsp ? (l.config.padInput.empty()
                              ? name + " connected, without its pads: choose their port in TotalMix > Control Surfaces"
                              : name + " connected")
                   : l.config.output.empty()
                       ? name + " connected, without a MIDI output: its faders, lights and display will not follow "
                                "TotalMix FX"
                       : name + " connected",
                   false);
}

void MainFrame::showSurfaceSettings() {
    SurfacesDialog dlg(this, settings_.surfaces);
    if (dlg.ShowModal() != wxID_OK) return;
    settings_.surfaces = dlg.result();
    wxString err;
    if (!SettingsStore::save(settings_, err)) announceStatus(err, true);
    updateSurfaces();
}

bool MainFrame::surfaceBeginChange() {
    if (seq_.busy()) {
        // A fader sends many moves a second: say why nothing happens only now and then.
        const int64_t now = nowMs();
        if (now - surfaceRefusedAt_ >= 3000) {
            surfaceRefusedAt_ = now;
            ctx_.refuseChange();
        }
        return false;
    }
    // The surface works on OSC page 1. On Channel Settings, FX and Snapshots and Room EQ, TotalMix FX
    // shows another page, so go to the Mixer tab first, as the bank keys do.
    if (currentPage() != 1) ensureMixer();
    return true;
}

void MainFrame::surfaceNavigate(rme::mackie::Nav where) {
    using rme::mackie::Nav;
    if (!surfaceBeginChange()) return;
    int row = -1;
    switch (where) {
        case Nav::RowPrev:
        case Nav::RowNext:
            row = std::clamp(mixer_->row() + (where == Nav::RowNext ? 1 : -1), 0, 2);
            if (row == mixer_->row()) {
                appAnnouncer_.post("row", BusSelector::rowName(row) + (row == 0 ? " row, first" : " row, last"));
                return;
            }
            break;
        case Nav::RowInputs: row = BusSelector::Inputs; break;
        case Nav::RowPlaybacks: row = BusSelector::Playbacks; break;
        case Nav::RowOutputs: row = BusSelector::Outputs; break;
        default: break;
    }
    if (row >= 0) {
        mixer_->selectRow(row);
        appAnnouncer_.post("row", BusSelector::rowName(row) + " row");
        return;
    }
    const char* button = where == Nav::BankPrev      ? "bank-"
                         : where == Nav::BankNext    ? "bank+"
                         : where == Nav::ChannelPrev ? "track-"
                                                     : "track+";
    quietUntil_ = nowMs() + kQuietMs;
    send(rme::OscMessage::withFloat(std::string("/1/") + button, 1.0f));
    // The new channel names are announced when TotalMix FX sends them.
}

void MainFrame::surfaceRun(const rme::voice::Command& c) {
    if (!sock_.isOpen() || !sock_.hasDestination()) {
        announceStatus("Not connected: check TotalMix > OSC Settings", true);
        return;
    }
    std::string err;
    if (!seq_.start(c, std::nullopt, currentPage(), nowMs(), err)) {
        announceStatus(wxString::FromUTF8(err), true);
        return;
    }
    announceStatus(wxString::FromUTF8(rme::voice::describe(c)), false);
}

void MainFrame::showSurfaceHelp() {
    wxMessageBox(
        "Mackie Control surfaces, such as a Mackie Control Universal or a Behringer X-Touch in Mackie Control "
        "mode, and Arturia BeatStep Pros connect to TotalMix Access. Add them, with their MIDI ports, in TotalMix > "
        "Control Surfaces (Ctrl+Shift+M). You can use as many as you like, for example one at the desk and one in "
        "the live room. They all control the Mixer tab's bank, row and submix: moving them from one surface moves "
        "them for all. A surface's eight faders are the strips of that bank. Using a surface shows the Mixer tab.\n"
        "\n"
        "Hearing where you are:\n"
        "  Touch a fader: its channel and level, for example AN 3, -6.0 dB.\n"
        "  Name/Value: the submix, the row and the channels of the bank.\n"
        "  Changes of submix, row and bank are spoken, and so are the values you change, once they settle.\n"
        "\n"
        "Submix, row and bank:\n"
        "  Jog wheel: previous or next submix, on any row.\n"
        "  Rec 1 to 8, on the Outputs row: make that output the submix.\n"
        "  Cursor Up and Down: previous or next row.\n"
        "  Inputs, Audio Tracks and Outputs (global view): that row.\n"
        "  Cursor Left and Right, Bank Left and Right: previous or next bank.\n"
        "  Channel Left and Right, Rewind and Fast Forward: move the bank by one channel.\n"
        "\n"
        "Strips:\n"
        "  Faders 1 to 8: volume. On the Inputs and Playbacks rows, how much goes to the submix.\n"
        "  V-Pots: pan. Press a V-Pot to centre it.\n"
        "  Mute, Select: mute and select. Solo: solo, or cue on the Outputs row.\n"
        "  Master fader: Main Out volume.\n"
        "\n"
        "Other buttons:\n"
        "  F1 to F8: load snapshot 1 to 8. Undo: TotalMix FX undo.\n"
        "  EQ: global mute. Plug-in: global solo. Stop: dim. Play: talkback. Pan: mono. Flip: speaker B.\n"
        "  Shift, pressed twice quickly: help mode on or off. In help mode every control says what it does, and "
        "the channel and value it would change, and changes nothing.\n"
        "  Any other button says its name and that it is not used.\n"
        "\n"
        "With a MIDI output, the motor faders, the button lights and the display follow TotalMix FX.\n"
        "\n"
        "Arturia BeatStep Pro (Surface type in TotalMix > Control Surfaces, Add or Edit):\n"
        "  Use it in Control Mode with KNOBS pressed. In the sequencer modes it works as normal and changes "
        "nothing in TotalMix FX. Its transport buttons are not used.\n"
        "  Bottom knobs 1 to 8: volume. Each click changes it a little, more when turned fast, so it never jumps. "
        "The first turn of a knob only says its channel and level.\n"
        "  Top knobs: pan. The first turn of a knob only says its channel and pan.\n"
        "  Step buttons: odd ones solo (or cue on the Outputs row), even ones mute. Steps 1 and 2 are channel 1, "
        "steps 3 and 4 channel 2, and so on.\n"
        "  Bottom row of pads, from the left (with pad 8 held, in brackets):\n"
        "    Pads 1 and 2: previous and next bank (previous and next row).\n"
        "    Pads 3 and 4: previous and next submix (say the submix; say the row and the channels).\n"
        "    Pad 5: dim (talkback). Pad 6: mono (speaker B). Pad 7: global mute (global solo).\n"
        "    Pad 8 on its own: the submix, the row and the channels. Pressed twice quickly: help mode on or off.\n"
        "  Top row of pads, once given control changes 102 to 109 in MIDI Control Center (the README says how); "
        "with pad 8 held, load snapshot 1 to 8:\n"
        "    Pads 9, 10 and 11: Inputs, Playbacks and Outputs row.\n"
        "    Pads 12 and 13: move the bank back or on by one channel. Pad 14: TotalMix FX undo.\n"
        "    Pads 15 and 16: Main out volume down or up by 1 dB.\n"
        "  Turning a knob in Control Mode without KNOBS says that the knobs are not in Mackie mode; the next turn "
        "with KNOBS says Mackie mode on. This needs the Pads MIDI input.",
        "Control Surface", wxOK | wxICON_INFORMATION, this);
}
