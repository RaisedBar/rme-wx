#pragma once

#include <wx/notebook.h>
#include <wx/splitter.h>
#include <wx/timer.h>
#include <wx/weakref.h>
#include <wx/wx.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "AppContext.h"
#include "RenameChannelDialog.h"
#include "ChangeAnnouncer.h"
#include "CommandSequencer.h"
#include "Link.h"
#include "Mackie.h"
#include "MidiPort.h"
#include "SettingsStore.h"
#include "UdpSocket.h"
#include "VoiceInput.h"

class MixerPanel;
class PagePanel;

class MainFrame : public wxFrame {
public:
    MainFrame();
    ~MainFrame() override;

private:
    void buildMenu();
    void openConnection();
    void onTimer(wxTimerEvent&);
    void dispatch(const rme::OscMessage& m);
    void send(const rme::OscMessage& m);
    void appendLog(const wxString& line);
    void flushLog();
    void announceStatus(const wxString& text, bool problem);
    void updateStatus();
    void showSettings();
    void checkConnection();
    // Why TotalMix FX did not answer, with what to do (inspects the ports on this computer).
    wxString noReplyMessage() const;
    void refreshPage();
    void onPageChanged();
    // Notebook tab 1..6; moves the focus into the page. sayTab: the screen reader says the tab's
    // name before the control the focus moves to.
    // channel: the Channel Settings channel when the page does not know it yet.
    void showPage(int tab, bool sayTab = false, const wxString& channel = {});
    // Shows the Mixer tab if another is shown, saying "Mixer" unless sayTab is false; true if it did.
    bool ensureMixer(bool sayTab = true);
    void speakLevels();
    void loadQuickWorkspace();
    // Mixer > Rename Channel (F2): the channel of the focused strip, or the one on Channel Settings.
    void renameChannel();
    void checkRename(int64_t now);
    void showShortcuts();
    int tab() const;          // notebook tab, 1..6
    int currentPage() const;  // TotalMix FX OSC page, 1..4, of the tab shown

    // Voice control.
    void startVoice();
    void stopVoice();
    void setVoiceEnabled(bool on);
    void onVoicePhrase(const wxString& text, double confidence);
    void showVoiceSettings();
    void showVoiceCommands();
    void learnChannelNames();
    void learnSubmixNames();
    void learnSubmixNamesOnce();
    void copySubmix();
    void undoCopySubmix();
    void changeMirror(bool remove);
    // Text to add to a question if 'send' is an effect send in Feedback Pairs; empty otherwise.
    wxString feedbackWarning(const std::string& send) const;
    // For the commands that work through a Quick Workspace. Each shows its own error message.
    bool findQuickWorkspaces(const wxString& title, const wxString& action, wxString& folder,
                             std::vector<RenameChannelDialog::Slot>& slots);
    bool workspaceIsCurrent(const std::string& doc, int slot, const wxString& title, const wxString& again);
    bool replaceWorkspace(const wxString& path, const std::string& doc, const wxString& title, const wxString& failed);
    bool readyForCopy();
    void saveLayout();  // what the submix scan learned, into settings.xml
    void checkNoise();
    void checkClipping();
    void findDistortion();
    void toggleClipWarnings();
    // Channel names for the parser: learned ones (with numbers) and the bank shown.
    std::vector<rme::voice::NamedChannel> voiceNames() const;
    void updateVoiceNames();
    std::optional<rme::voice::ChannelTarget> resolveChannel(const rme::voice::ChannelRef& ch, wxString& error) const;
    void updateVoiceStatus();

    // Control surfaces (TotalMix > Control Surfaces): Mackie Control surfaces and BeatStep Pros,
    // all following the Mixer tab's bank.
    struct SurfaceLink {
        SurfaceSettings config;
        MidiPort midi;              // its input, and its output if it has one
        MidiPort pads;              // a BeatStep Pro's pads, when they come on another port
        bool padsOnMain = false;    // ... or on the same port as midi
        std::unique_ptr<rme::mackie::Surface> surface;
        int64_t retryAt = 0;        // try the ports again (the surface may be plugged in later)
        std::string error;          // the last problem said, so that retries do not repeat it
    };
    // Brings surfaces_ in line with settings_.surfaces: surfaces whose settings did not change stay
    // connected.
    void updateSurfaces();
    void openSurface(SurfaceLink& link, bool retrying);
    void showSurfaceSettings();
    void showSurfaceHelp();
    bool surfaceBeginChange();
    void surfaceNavigate(rme::mackie::Nav where);
    void surfaceRun(const rme::voice::Command& c);

    AppContext ctx_;
    Settings settings_;
    rme::UdpSocket sock_;
    rme::Link link_;
    ChangeAnnouncer announcer_;     // changes from TotalMix FX: settings_.announceDebounceSeconds
    ChangeAnnouncer appAnnouncer_;  // the app's own news (bank, row, page, submix)
    static constexpr int kAppAnnounceMs = 50;
    static constexpr int kSurfaceSettleMs = 1000;  // changes made from a control surface
    wxTimer timer_;
    rme::voice::CommandSequencer seq_;
    std::unique_ptr<VoiceInput> voice_;
    wxMenuItem* voiceItem_ = nullptr;
    int64_t voiceQuietUntil_ = 0;  // no change announcements while a voice command runs
    int voiceNamesTick_ = 0;

    std::vector<std::unique_ptr<SurfaceLink>> surfaces_;  // the ones in use
    int64_t surfaceRefusedAt_ = 0;   // last time a surface change was refused (said at most every few seconds)

    wxSplitterWindow* splitter_ = nullptr;
    wxNotebook* book_ = nullptr;
    MixerPanel* mixer_ = nullptr;
    uint64_t noiseShown_ = 0;     // seq_.noiseVersion() last reported
    uint64_t clipShown_ = 0;      // seq_.clipVersion() last reported
    uint64_t distortionShown_ = 0;  // seq_.distortionVersion() last asked about
    rme::clip::LiveWatch clipWatch_;  // Mixer > Warn About Clipping
    wxMenuItem* clipWarnItem_ = nullptr;
    wxMenuItem* backgroundItem_ = nullptr;  // View > Speak in the Background
    // Feedback check: Mixer > Check for Feedback, and while mixing from the faders page 1 shows.
    void checkFeedback();
    bool editFeedbackPairs();  // false if cancelled
    void warnFeedbackLoops();
    std::vector<rme::feedback::FxPair> feedbackPairs() const;
    rme::feedback::LiveLevels liveLevels_;
    rme::feedback::Levels levels_;        // (submix, Inputs strip) -> dB, as last seen
    int64_t levelsChangedAt_ = 0;         // page 1 sent something that can change them
    std::set<std::string> warnedLoops_;   // rme::feedback::loopKey of loops already warned about
    uint64_t feedbackShown_ = 0;          // seq_.feedbackVersion() last reported
    bool pairsHintGiven_ = false;
    uint64_t submixesShown_ = 0;  // seq_.submixesVersion() last given to mixer_
    PagePanel* pages_[3] = {};  // pages 2, 3, 4
    PagePanel* controlRoom_ = nullptr;  // tab 5, part of OSC page 1
    PagePanel* global_ = nullptr;       // tab 6, part of OSC page 1
    wxTextCtrl* log_ = nullptr;

    wxString pendingLog_;
    int64_t quietUntil_ = 0;
    bool sendErrorShown_ = false;
    bool firstRun_ = false;

    // A rename waiting for TotalMix FX to load the Quick Workspace. Loading it moves TotalMix FX
    // to the Inputs row, so afterwards the row, bank, Channel Settings channel and focus are put
    // back, and then the new name is checked.
    struct PendingRename {
        int64_t at = 0;
        int step = 0;
        int page = 1;
        int row = 0;
        int bankStart = 0;  // channel number of the bank's first strip
        int offset = -1;    // Channel Settings: the channel's strip offset in that bank
        int slot = 0;
        wxString oldName, newName, backup;
        wxString done;  // another command than Rename Channel: what to say at the end
        wxWeakRef<wxWindow> focus;
    };
    std::optional<PendingRename> rename_;
};
