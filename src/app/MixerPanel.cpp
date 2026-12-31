#include "MixerPanel.h"

#include <algorithm>

#include "Accessibility.h"
#include "ContextHelp.h"
#include "Scale.h"

using rme::Kind;

namespace {

rme::ParamDef stripDef(const rme::StripParamDef& sp) {
    rme::ParamDef d;
    d.page = 1;
    d.name = sp.base;
    d.label = sp.label;
    d.group = "Strip";
    d.kind = sp.kind;
    d.readout = sp.readout;
    d.help = sp.help;
    if (sp.readout == rme::Readout::Pan) d.steps = 200;
    if (sp.kind == Kind::Level) d.announce = rme::Announce::Never;
    return d;
}

int rowMask(int row) {
    switch (row) {
        case BusSelector::Inputs: return rme::kBusInput;
        case BusSelector::Playbacks: return rme::kBusPlayback;
        default: return rme::kBusOutput;
    }
}

}  // namespace

MixerPanel::MixerPanel(wxWindow* parent, AppContext& ctx, int bankSize) : wxPanel(parent, wxID_ANY), ctx_(ctx) {
    const int pad = FromDIP(4);
    auto* top = new wxBoxSizer(wxHORIZONTAL);

    // Row selector
    bus_ = std::make_unique<BusSelector>(this, ctx_, 1);
    bus_->onChanged = [this](int) { applyRow(); };
    top->Add(bus_->sizer(), 0, wxEXPAND | wxALL, pad);

    // Navigation
    auto* nav = new wxStaticBoxSizer(wxVERTICAL, this, "Navigation");
    wxWindow* navBox = nav->GetStaticBox();
    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    for (const char* name : {"bank-", "bank+", "track-", "track+"}) {
        fixed_.push_back(std::make_unique<ParamControl>(navBox, ctx_, *rme::findParam(1, name)));
        buttons->Add(fixed_.back()->control(), 0, wxALL, FromDIP(2));
    }
    nav->Add(buttons, 0, wxALL, FromDIP(2));
    auto* navGrid = new wxFlexGridSizer(3, 0, 0);

    // Submix: TotalMix FX sends only the name of the submix shown ("/1/labelSubmix"), so the
    // list shows numbers until setSubmixes() supplies the names.
    {
        auto* st = new wxStaticText(navBox, wxID_ANY, "Su&bmix");
        submix_ = new wxChoice(navBox, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(160, -1)));
        a11y::setName(submix_, "Submix");
        a11y::setDescription(submix_, "The submix (output) whose sends the Inputs and Playbacks rows show");
        navGrid->Add(st, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(2));
        navGrid->Add(submix_, 0, wxALL, FromDIP(2));
        navGrid->Add(new wxStaticText(navBox, wxID_ANY, ""), 0, wxALL, FromDIP(2));
        fillSubmixList();
        submix_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
            const int item = submix_->GetSelection();
            if (item < 0 || item >= static_cast<int>(submixValues_.size())) return;
            pendingSubmix_ = item;
            if (ctx_.beginQuiet) ctx_.beginQuiet();
            ctx_.sendFloat(rme::kSetSubmix, static_cast<float>(submixValues_[item]));
        });
        ctx_.registry.add("/1/labelSubmix", {nullptr, [this](const std::string& t) { onSubmixName(t); }});
    }

    auto addSpin = [&](const wxString& label, const wxString& help, int max) {
        auto* st = new wxStaticText(navBox, wxID_ANY, label);
        auto* sp = new wxSpinCtrl(navBox, wxID_ANY, "", wxDefaultPosition, FromDIP(wxSize(80, -1)), wxSP_ARROW_KEYS, 1,
                                  max, 1);
        a11y::setName(sp, wxControl::RemoveMnemonics(label));
        a11y::setDescription(sp, help);
        navGrid->Add(st, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(2));
        navGrid->Add(sp, 0, wxALL, FromDIP(2));
        navGrid->Add(new wxStaticText(navBox, wxID_ANY, ""), 0, wxALL, FromDIP(2));
        return sp;
    };
    bankStart_ = addSpin("Bank &start", "First channel of the bank, counted in channels; stereo channels by their left channel", 1);
    bankStart_->Bind(wxEVT_SPINCTRL, [this](wxSpinEvent&) {
        const int limit = channelLimits_[std::clamp(bus_->row(), 0, 2)];
        if (bankStart_->GetValue() > limit) return;  // never past the known channels
        if (ctx_.beginQuiet) ctx_.beginQuiet();
        ctx_.sendFloat(rme::kSetBankStart, static_cast<float>(bankStart_->GetValue() - 1));
    });
    nav->Add(navGrid, 0, wxALL, FromDIP(2));
    help::set(navBox, "Navigation", help::groupText(1, "Navigation"));
    help::set(submix_, "Submix",
              "The submix you are changing: each output has its own mix of the inputs and playbacks, and the Inputs "
              "and Playbacks rows show the faders of the output chosen here. On the Outputs row, the output chosen "
              "here is the one shown first.\n\n"
              "The names come from TotalMix FX the first time the app connects, and are checked each time it "
              "starts. Mixer > Learn Submix Names learns them again, for example after renaming outputs in TotalMix "
              "FX. Ctrl+Shift+S comes here from anywhere.");
    help::set(bankStart_, "Bank start",
              "The first channel of the bank shown, counted in channels: a stereo channel counts as two and is "
              "numbered by its left channel. It goes up to the last channel known on the row. Type a number or use "
              "Up and Down Arrow.");
    help::set(this, "Mixer tab", help::tabText(1));
    top->Add(nav, 0, wxEXPAND | wxALL, pad);

    // Channel strips
    stripsWin_ = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxHSCROLL | wxTAB_TRAVERSAL);
    stripsWin_->SetScrollRate(FromDIP(12), 0);
    stripsSizer_ = new wxBoxSizer(wxHORIZONTAL);
    stripsWin_->SetSizer(stripsSizer_);
    buildStrips(bankSize);

    auto* middle = new wxBoxSizer(wxHORIZONTAL);
    middle->Add(stripsWin_, 1, wxEXPAND | wxALL, pad);

    auto* main = new wxBoxSizer(wxVERTICAL);
    main->Add(top, 0, wxEXPAND);
    main->Add(middle, 1, wxEXPAND);
    SetSizer(main);
    applyRow();
    Bind(wxEVT_CHILD_FOCUS, &MixerPanel::onChildFocus, this);
}

void MixerPanel::onChildFocus(wxChildFocusEvent& e) {
    e.Skip();
    wxWindow* focus = wxWindow::FindFocus();
    int strip = 0;
    for (const auto& s : strips_)
        if (focus && s->box->GetStaticBox()->IsDescendant(focus)) strip = s->n;
    if (strip == focusedStrip_) return;
    focusedStrip_ = strip;
    if (strip) a11y::groupEntered(focus, displayName(*strips_[strip - 1]));
}

wxString MixerPanel::stripDisplayName(int n) const {
    if (n < 1 || n > static_cast<int>(strips_.size())) return {};
    return displayName(*strips_[n - 1]);
}

bool MixerPanel::stripHolds(int n, const wxWindow* w) const {
    if (!w || n < 1 || n > static_cast<int>(strips_.size())) return false;
    return strips_[n - 1]->box->GetStaticBox()->IsDescendant(const_cast<wxWindow*>(w));
}

MixerPanel::~MixerPanel() {
    ctx_.registry.remove("/1/labelSubmix");
    strips_.clear();
}

void MixerPanel::fillSubmixList() {
    // Until the submixes are known, the list holds only the submix shown: a /setSubmix value
    // past the last output crashes TotalMix FX, so no numbers are offered blind.
    wxArrayString items;
    if (submixValues_.empty()) {
        if (!submixName_.empty()) items.Add(submixName_);
    } else {
        for (size_t i = 0; i < submixValues_.size(); ++i) items.Add(wxString::Format("%zu: ", i + 1) + submixNames_[i]);
    }
    submix_->Set(items);
    int sel = submixValues_.empty() && !items.empty() ? 0 : wxNOT_FOUND;
    for (size_t i = 0; i < submixNames_.size(); ++i)
        if (submixNames_[i] == submixName_) sel = static_cast<int>(i);
    submix_->SetSelection(sel);
}

void MixerPanel::setChannelLimits(const int (&limits)[3]) {
    for (int i = 0; i < 3; ++i) channelLimits_[i] = limits[i];
    applyChannelLimit();
}

void MixerPanel::applyChannelLimit() {
    const int limit = channelLimits_[std::clamp(bus_->row(), 0, 2)];
    bankStart_->SetRange(1, std::max(1, limit));
    bankStart_->Enable(limit > 0);
    a11y::setDescription(bankStart_, limit > 0
        ? wxString::Format("First channel of the bank, 1 to %d, counted in channels; stereo channels by their left channel", limit)
        : wxString("Not available until the number of channels on this row is known (Mixer, Learn Submix Names)"));
}

void MixerPanel::setSubmixes(const std::vector<std::pair<int, wxString>>& submixes) {
    if (submixes.empty()) return;
    submixValues_.clear();
    submixNames_.clear();
    for (const auto& [value, name] : submixes) {
        submixValues_.push_back(value);
        submixNames_.push_back(name);
    }
    pendingSubmix_ = -1;
    fillSubmixList();
}

void MixerPanel::onSubmixName(const std::string& text) {
    const wxString name = wxString::FromUTF8(rme::scale::tidyDisplayText(text)).Trim().Trim(false);
    if (name.empty()) return;
    const bool changed = name != submixName_;
    submixName_ = name;
    // Our own choice if it was made just now.
    const bool ownChoice = pendingSubmix_ >= 0 && ctx_.quiet && ctx_.quiet();
    pendingSubmix_ = -1;
    if (submixValues_.empty()) {
        fillSubmixList();
    } else {
        int item = wxNOT_FOUND;
        for (size_t i = 0; i < submixNames_.size(); ++i)
            if (submixNames_[i] == name) item = static_cast<int>(i);
        submix_->SetSelection(item);
    }
    // The list already says what was chosen here; changes from elsewhere are spoken.
    if (changed && !ownChoice && ctx_.announceChange) ctx_.announceChange("submix", "Submix " + name);
}

void MixerPanel::buildStrips(int count) {
    count = std::clamp(count, 1, rme::kMaxBankSize);
    const int pad = FromDIP(2);
    for (int n = 1; n <= count; ++n) {
        auto s = std::make_unique<Strip>();
        s->n = n;
        s->panel = new wxPanel(stripsWin_, wxID_ANY);
        s->box = new wxStaticBoxSizer(wxVERTICAL, s->panel, wxString::Format("Channel %d", n));
        s->panel->SetSizer(s->box);
        wxWindow* sb = s->box->GetStaticBox();
        for (const rme::StripParamDef& sp : rme::stripParams()) {
            if (sp.base == "trackname") continue;  // the strip's title
            const bool fader = sp.kind == Kind::Fader;
            s->controls.push_back(
                std::make_unique<ParamControl>(sb, ctx_, stripDef(sp), rme::stripAddress(sp.base, n), true));
            s->masks.push_back(sp.busMask);
            ParamControl& c = *s->controls.back();
            if (fader || c.def().kind == Kind::Lin || c.def().kind == Kind::Level)
                c.addToColumn(s->box);
            else
                s->box->Add(c.control(), 0, wxALL, pad);
            // Narrow horizontal sliders (pan, gain) so the strip stays narrow.
            if (c.def().kind == Kind::Lin) c.control()->SetMinSize(FromDIP(wxSize(90, -1)));
        }
        s->settings = new wxButton(sb, wxID_ANY, "Settings");
        Strip* raw = s.get();
        s->settings->Bind(wxEVT_BUTTON, [this, raw](wxCommandEvent&) {
            rememberFocus();
            if (onOpenSettings) onOpenSettings(raw->n - 1, displayName(*raw));
        });
        s->box->Add(s->settings, 0, wxALIGN_CENTER_HORIZONTAL | wxALL, pad);
        help::set(sb, [this, raw]() { return displayName(*raw); }, [] { return help::stripText(); });
        help::set(s->settings, [this, raw]() { return displayName(*raw) + " Settings"; }, [this, raw]() {
            return "Opens " + displayName(*raw) +
                   " on the Channel Settings tab (Alt+2), with all of its settings: gain, equaliser, dynamics and "
                   "more.";
        });

        // Volume and pan are used most, so they come first in the tab order; the layout is unchanged.
        wxWindow* volume = nullptr;
        wxWindow* pan = nullptr;
        for (const auto& c : s->controls) {
            if (c->def().name == "volume") volume = c->control();
            if (c->def().name == "pan") pan = c->control();
        }
        const wxWindowList& kids = sb->GetChildren();
        if (volume && pan && !kids.empty()) {
            wxWindow* first = kids.GetFirst()->GetData();
            if (first != volume) volume->MoveBeforeInTabOrder(first);
            pan->MoveAfterInTabOrder(volume);
        }

        s->nameAddress = rme::stripAddress("trackname", n);
        ControlRegistry::Target t;
        t.text = [this, raw](const std::string& text) { setStripName(*raw, text); };
        ctx_.registry.add(s->nameAddress, std::move(t));

        stripsSizer_->Add(s->panel, 0, wxEXPAND | wxALL, pad);
        strips_.push_back(std::move(s));
        setStripName(*strips_.back(), "");
    }
}

void MixerPanel::destroyStrips() {
    for (auto& s : strips_) {
        ctx_.registry.remove(s->nameAddress);
        s->controls.clear();
        s->panel->Destroy();  // also removes it from stripsSizer_
    }
    strips_.clear();
    focusedStrip_ = 0;
}

void MixerPanel::setBankSize(int bankSize) {
    if (bankSize == this->bankSize()) return;
    destroyStrips();
    buildStrips(bankSize);
    applyRow();
}

std::vector<wxString> MixerPanel::stripNames() const {
    std::vector<wxString> out;
    for (const auto& s : strips_) out.push_back(s->name);
    return out;
}

wxString MixerPanel::displayName(const Strip& s) const {
    return s.name.empty() ? wxString::Format("Channel %d", s.n) : s.name;
}

void MixerPanel::setStripName(Strip& s, const std::string& text) {
    const wxString name = wxString::FromUTF8(text).Trim().Trim(false);
    const bool changed = name != s.name;
    s.name = name;
    const wxString shown = displayName(s);
    a11y::setGroupLabel(s.box->GetStaticBox(), shown);
    for (auto& c : s.controls) c->setNamePrefix(shown);
    // The group box gives the channel name; the button needs no copy of it.
    a11y::setDescription(s.settings, "Opens " + shown + " in the Channel Settings tab");
    if (changed && !text.empty()) announceBank();
}

void MixerPanel::announceBank() {
    // Said once the names have settled (the announcer is debounced): "Channels AN 1 to AN 8".
    wxString first, last;
    for (const auto& s : strips_) {
        if (s->name.empty()) continue;
        if (first.empty()) first = s->name;
        last = s->name;
    }
    if (first.empty() || !ctx_.announceChange) return;
    const wxString range = first == last ? "Channel " + first : "Channels " + first + " to " + last;
    // Then the control with the focus, which now belongs to another channel: its strip, name and
    // value ("Channels AN 1 to AN 8, AN 3, Volume slider -6.0 dB"). The faders move without telling
    // the screen reader (ParamControl::setSliderQuietly), so this is the only place it is said.
    // CallAfter: the rest of the bank's values arrive in the same batch as the names.
    CallAfter([this, range]() {
        wxString text = range;
        wxWindow* focus = wxWindow::FindFocus();
        bool inStrip = false;
        const wxString strip = stripNameAt(focus, inStrip);
        if (inStrip) text += ", " + (strip.empty() ? wxString() : strip + ", ") + a11y::spokenText(focus);
        ctx_.announceChange("bank", text);
    });
}

void MixerPanel::applyRow() {
    if (bankStart_) applyChannelLimit();
    const int mask = rowMask(bus_->row());
    wxWindow* focus = wxWindow::FindFocus();
    bool focusHidden = false;
    for (auto& s : strips_) {
        for (size_t i = 0; i < s->controls.size(); ++i) {
            const bool show = (s->masks[i] & mask) != 0;
            if (!show && s->controls[i]->owns(focus)) focusHidden = true;
            s->controls[i]->show(show);
        }
        if (focusHidden) {
            for (auto& c : s->controls)
                if (c->def().kind == Kind::Fader) c->control()->SetFocus();
            focusHidden = false;
        }
    }
    stripsWin_->Layout();
    stripsWin_->FitInside();
    Layout();
}

void MixerPanel::selectRow(int row) { bus_->select(row); }

void MixerPanel::rememberFocus(wxWindow* w) {
    focusedStrip_ = 0;  // coming back into a strip says its name again
    if (!w) w = wxWindow::FindFocus();
    if (w && IsDescendant(w)) lastFocus_ = w;
}

wxWindow* MixerPanel::submixControl() const { return submix_; }

wxWindow* MixerPanel::stripControl(int n) const {
    if (n < 1 || n > static_cast<int>(strips_.size())) return nullptr;
    // The first control in tab order that the current row shows (normally Volume).
    for (wxWindow* w : strips_[n - 1]->box->GetStaticBox()->GetChildren())
        if (w->IsShown() && w->IsEnabled() && w->CanAcceptFocus()) return w;
    return nullptr;
}

bool MixerPanel::openFocusedSettings() {
    wxWindow* focus = wxWindow::FindFocus();
    for (const auto& s : strips_) {
        if (!focus || !s->box->GetStaticBox()->IsDescendant(focus)) continue;
        rememberFocus();
        if (onOpenSettings) onOpenSettings(s->n - 1, displayName(*s));
        return true;
    }
    return false;
}

void MixerPanel::takeFocus() {
    if (wxWindow* w = lastFocus_.get(); w && IsDescendant(w) && w->IsShown() && w->IsEnabled()) {
        w->SetFocus();
        return;
    }
    // The first channel's Volume, else the first fader shown.
    if (!strips_.empty())
        for (const auto& c : strips_.front()->controls)
            if (c->def().name == "volume" && c->control()->IsShown() && c->control()->IsEnabled()) {
                c->control()->SetFocus();
                return;
            }
    for (const auto& s : strips_)
        for (const auto& c : s->controls)
            if (c->def().kind == Kind::Fader) {
                c->control()->SetFocus();
                return;
            }
}

void MixerPanel::focusSubmix() { submix_->SetFocus(); }

bool MixerPanel::focusStrip(int n) {
    wxWindow* w = stripControl(n);
    if (w) w->SetFocus();  // the scrolled window brings the strip into view
    return w != nullptr;
}

wxString MixerPanel::stripNameAt(const wxWindow* focus, bool& inStrip) const {
    inStrip = false;
    for (const auto& s : strips_) {
        if (!focus || !s->box->GetStaticBox()->IsDescendant(const_cast<wxWindow*>(focus))) continue;
        inStrip = true;
        return s->name;
    }
    return {};
}

wxString MixerPanel::levelSummary(const wxWindow* focus) const {
    for (const auto& s : strips_) {
        if (!focus || !s->box->GetStaticBox()->IsDescendant(const_cast<wxWindow*>(focus))) continue;
        wxString left, right;
        for (const auto& c : s->controls) {
            if (c->def().name == "levelLeft") left = c->displayText();
            if (c->def().name == "levelRight") right = c->displayText();
        }
        return displayName(*s) + ": level left " + left + ", right " + right;
    }
    return {};
}
