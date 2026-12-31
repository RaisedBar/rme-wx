#include "ParamControls.h"

#include "ClipCheck.h"

#include <algorithm>
#include <cmath>

#include "Accessibility.h"
#include "ContextHelp.h"
#include "Scale.h"
#include "ValueList.h"

#ifdef __WXMSW__
#include <windows.h>
#include <commctrl.h>
#endif

using rme::Kind;
using rme::Readout;

namespace {
// A value received within this time after our own change is treated as its echo.
constexpr int64_t kEchoMs = 1000;
// Level meters arrive many times a second; the visible text is updated at most this often.
constexpr int64_t kLevelRefreshMs = 200;

#ifdef __WXOSX__
// wxWidgets 3.3 on macOS: wxSlider is a composite window whose SetFocus() only focuses its
// label children. A slider without wxSL_LABELS has none, so it never took the focus, and Tab
// could not reach the faders. Focus the slider itself instead.
class Slider : public wxSlider {
public:
    using wxSlider::wxSlider;
    void SetFocus() override {
        if (GetChildren().empty())
            wxWindow::SetFocus();
        else
            wxSlider::SetFocus();
    }
};
#else
using Slider = wxSlider;
#endif

int64_t nowMs() { return wxGetLocalTimeMillis().GetValue(); }

bool hasLetters(const wxString& s) {
    for (auto c : s)
        if (wxIsalpha(c)) return true;
    return false;
}
}  // namespace

ParamControl::ParamControl(wxWindow* parent, AppContext& ctx, rme::ParamDef def, std::string address, bool vertical)
    : ctx_(ctx), def_(std::move(def)), address_(address.empty() ? def_.address() : std::move(address)) {
    const wxString label = wxString::FromUTF8(def_.label);
    auto valueText = [&](int widthDip) {
        readout_ = new wxStaticText(parent, wxID_ANY, "", wxDefaultPosition, parent->FromDIP(wxSize(widthDip, -1)),
                                    wxST_NO_AUTORESIZE | (vertical ? wxALIGN_CENTRE_HORIZONTAL : 0));
    };
    switch (def_.kind) {
        case Kind::Trigger: {
            spacer_ = new wxStaticText(parent, wxID_ANY, "");
            auto* b = new wxButton(parent, wxID_ANY, label);
            b->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                if (refused()) return;
                localMs_ = nowMs();
                if (ctx_.beginQuiet) ctx_.beginQuiet();
                send(1.0f);
            });
            ctrl_ = b;
            break;
        }
        case Kind::Toggle:
        case Kind::OnOff: {
            spacer_ = new wxStaticText(parent, wxID_ANY, "");
            check_ = new wxCheckBox(parent, wxID_ANY, label);
            check_->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
                if (refused()) return;
                localMs_ = nowMs();
                // A toggle is switched by sending 1.0; TotalMix FX answers with the new state.
                send(def_.kind == Kind::Toggle ? 1.0f : (check_->GetValue() ? 1.0f : 0.0f));
            });
            ctrl_ = check_;
            break;
        }
        case Kind::ToggleButton: {
            spacer_ = new wxStaticText(parent, wxID_ANY, "");
            toggle_ = new wxToggleButton(parent, wxID_ANY, label);
            toggle_->Bind(wxEVT_TOGGLEBUTTON, [this](wxCommandEvent&) {
                if (refused()) return;
                localMs_ = nowMs();
                if (ctx_.beginQuiet) ctx_.beginQuiet();  // e.g. a snapshot changes many values
                send(1.0f);
            });
            ctrl_ = toggle_;
            break;
        }
        case Kind::Fader:
        case Kind::Lin:
        case Kind::Freq: {
            label_ = new wxStaticText(parent, wxID_ANY, label);
#ifdef __WXMSW__
            if (def_.kind == Kind::Fader || def_.readout == Readout::Pan) {
                const bool fader = def_.kind == Kind::Fader;
                ValueList::Range range;
                range.max = def_.sliderSteps();
                range.step = fader ? rme::scale::kFaderLineSteps : 1;
                range.page = fader ? rme::scale::kFaderPageSteps : std::max(1, range.max / 10);
                range.reset = defaultPosition();
                range.highFirst = fader;
                // A neutral position until TotalMix FX reports the value.
                const int start = fader ? rme::scale::kFaderDefault : range.max / 2;
                list_ = new ValueList(parent, range, [this](int pos) { return positionText(pos); }, start,
                                      [this] { onLocalSlider(); });
                ctrl_ = list_;
                break;
            }
#endif
            const int steps = def_.sliderSteps();
            long style = vertical ? (wxSL_VERTICAL | wxSL_INVERSE) : wxSL_HORIZONTAL;
            wxSize size = vertical ? parent->FromDIP(wxSize(-1, 160)) : parent->FromDIP(wxSize(160, -1));
            slider_ = new Slider(parent, wxID_ANY, 0, 0, steps, wxDefaultPosition, size, style);
            slider_->SetLineSize(def_.kind == Kind::Fader ? rme::scale::kFaderLineSteps : 1);
            if (def_.kind == Kind::Fader)
                slider_->SetPageSize(rme::scale::kFaderPageSteps);
            else
                slider_->SetPageSize(std::max(1, steps / 10));
            // Start at a neutral position until TotalMix FX reports the value.
            if (def_.readout == Readout::Pan) slider_->SetValue(steps / 2);
            if (def_.kind == Kind::Fader) slider_->SetValue(positionFromValue(static_cast<float>(rme::scale::dbToFader(0.0))));
            slider_->Bind(wxEVT_SLIDER, [this](wxCommandEvent&) { onLocalSlider(); });
            slider_->Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& e) {
                if (!onSliderKey(e)) e.Skip();
            });
            a11y::setValueSource(slider_, [this, alive = std::weak_ptr<int>(alive_)]() {
                return alive.expired() ? wxString() : displayText();
            });
            ctrl_ = slider_;
            valueText(vertical ? 70 : 90);
            break;
        }
        case Kind::Direct: {
            label_ = new wxStaticText(parent, wxID_ANY, label);
            spin_ = new wxSpinCtrl(parent, wxID_ANY, "", wxDefaultPosition, parent->FromDIP(wxSize(80, -1)),
                                   wxSP_ARROW_KEYS, def_.minValue, def_.maxValue, def_.minValue);
            spin_->Bind(wxEVT_SPINCTRL, [this](wxSpinEvent&) {
                if (refused()) return;
                localMs_ = nowMs();
                valFresh_ = false;
                value_ = static_cast<float>(spin_->GetValue());
                send(value_);
                updateReadout();
            });
            ctrl_ = spin_;
            valueText(90);
            break;
        }
        case Kind::Text: {
            label_ = new wxStaticText(parent, wxID_ANY, label);
            text_ = new wxTextCtrl(parent, wxID_ANY, "", wxDefaultPosition, parent->FromDIP(wxSize(150, -1)),
                                   wxTE_READONLY);
            ctrl_ = text_;
            break;
        }
        case Kind::Level: {
            valueText(vertical ? 90 : 150);
            ctrl_ = readout_;
            break;
        }
    }
    if (def_.kind != Kind::Level && def_.kind != Kind::Direct && def_.kind != Kind::Fader && def_.kind != Kind::Lin &&
        def_.kind != Kind::Freq)
        spacer2_ = new wxStaticText(parent, wxID_ANY, "");

    // Never repeats the name of the group box around it, which screen readers say first: in a
    // mixer strip that is the channel name, elsewhere the group (see rme::accessibleLabel).
    a11y::setName(ctrl_, wxString::FromUTF8(rme::accessibleLabel(def_)));
    if (!def_.help.empty() && def_.kind != Kind::Level) a11y::setDescription(ctrl_, wxString::FromUTF8(def_.help));
    updateReadout();
    // F1: what the control does, its current value and how to change it.
    help::set(
        ctrl_,
        [this, alive = std::weak_ptr<int>(alive_)]() { return alive.expired() ? wxString() : announcedName(); },
        [this, alive = std::weak_ptr<int>(alive_)]() {
            return alive.expired() ? wxString() : help::paramText(def_, displayText(), address_);
        });

    ControlRegistry::Target t;
    t.value = [this](float v) { onValue(v); };
    t.text = [this](const std::string& s) { onText(s); };
    ctx_.registry.add(address_, std::move(t));
}

ParamControl::~ParamControl() { ctx_.registry.remove(address_); }

void ParamControl::addToGrid(wxSizer* grid) {
    const int pad = ctrl_->FromDIP(2);
    if (label_)
        grid->Add(label_, 0, wxALIGN_CENTER_VERTICAL | wxALL, pad);
    else if (spacer_)
        grid->Add(spacer_, 0, wxALL, pad);
    else
        grid->Add(new wxStaticText(ctrl_->GetParent(), wxID_ANY, ""), 0, wxALL, pad);  // levels
    grid->Add(ctrl_, 0, wxALIGN_CENTER_VERTICAL | wxEXPAND | wxALL, pad);
    if (readout_ && readout_ != ctrl_)
        grid->Add(readout_, 0, wxALIGN_CENTER_VERTICAL | wxALL, pad);
    else if (spacer2_)
        grid->Add(spacer2_, 0, wxALL, pad);
    else
        grid->Add(new wxStaticText(ctrl_->GetParent(), wxID_ANY, ""), 0, wxALL, pad);
}

void ParamControl::addToColumn(wxSizer* column) {
    const int pad = ctrl_->FromDIP(2);
    if (label_) column->Add(label_, 0, wxALIGN_CENTER_HORIZONTAL | wxLEFT | wxRIGHT | wxTOP, pad);
    column->Add(ctrl_, 0, wxALIGN_CENTER_HORIZONTAL | wxALL, pad);
    if (readout_ && readout_ != ctrl_) column->Add(readout_, 0, wxALIGN_CENTER_HORIZONTAL | wxLEFT | wxRIGHT | wxBOTTOM, pad);
}

bool ParamControl::owns(const wxWindow* w) const {
    for (; w; w = w->GetParent())
        if (w == ctrl_) return true;
    return false;
}

void ParamControl::setNamePrefix(const wxString& prefix) { prefix_ = prefix; }

void ParamControl::setAccessiblePrefix(const wxString& prefix) {
    if (prefix == a11yPrefix_) return;
    a11yPrefix_ = prefix;
    const wxString label = wxString::FromUTF8(rme::accessibleLabel(def_));
    a11y::setName(ctrl_, prefix.empty() ? label : prefix + " " + label);
}

wxString ParamControl::announcedName() const {
    const wxString label = wxString::FromUTF8(def_.label);
    return prefix_.empty() ? label : prefix_ + " " + label;
}

void ParamControl::show(bool show) {
    for (wxWindow* w : {static_cast<wxWindow*>(label_), spacer_, ctrl_, static_cast<wxWindow*>(readout_), spacer2_})
        if (w) w->Show(show);
}

void ParamControl::clear() {
    haveValue_ = false;
    valText_.clear();
    valFresh_ = false;
    updateReadout();
}

bool ParamControl::isSlider() const { return slider_ != nullptr; }

int ParamControl::position() const { return list_ ? list_->position() : slider_->GetValue(); }

void ParamControl::setPositionQuietly(int pos) {
    if (list_)
        list_->setPosition(pos);
    else
        setSliderQuietly(pos);
}

int ParamControl::positionFromValue(float v) const {
    const int steps = def_.sliderSteps();
    if (def_.kind == Kind::Fader) {
        const double db = rme::scale::faderToDb(v);
        return std::clamp(static_cast<int>(std::lround((db - rme::scale::kFaderMinDb) / rme::scale::kFaderStepDb)), 0, steps);
    }
    return std::clamp(static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * steps)), 0, steps);
}

float ParamControl::valueFromPosition(int pos) const {
    if (def_.kind == Kind::Fader) return static_cast<float>(rme::scale::dbToFader(rme::scale::kFaderMinDb + pos * rme::scale::kFaderStepDb));
    return static_cast<float>(pos) / static_cast<float>(def_.sliderSteps());
}

wxString ParamControl::localText(int pos) const {
    if (ranged()) {
        return positionText(pos < 0 ? position() : pos);
    }
    if (spin_) return wxString::Format("%d", spin_->GetValue());
    return {};
}

wxString ParamControl::positionText(int pos) const {
    const double norm = static_cast<double>(pos) / def_.sliderSteps();
    std::string s;
    if (def_.kind == Kind::Fader)
        s = rme::scale::formatDb(rme::scale::kFaderMinDb + pos * rme::scale::kFaderStepDb);
    else if (def_.kind == Kind::Freq)
        s = rme::scale::formatFreq(rme::scale::normToFreq(norm));
    else if (def_.readout == Readout::Pan)
        s = rme::scale::formatPan(norm);
    else if (def_.readout == Readout::Selection && pos < static_cast<int>(def_.choices.size()))
        s = def_.choices[static_cast<size_t>(pos)];
    else
        s = rme::scale::formatPercent(norm);
    return wxString::FromUTF8(s);
}

wxString ParamControl::valDisplay() const {
    if (valText_.empty() || hasLetters(valText_)) return valText_;
    if (def_.readout == Readout::Db) return valText_ + " dB";
    if (def_.kind == Kind::Freq) return valText_ + " Hz";
    return valText_;
}

wxString ParamControl::displayText() const {
    if (check_) return check_->GetValue() ? "on" : "off";
    if (toggle_) return toggle_->GetValue() ? "on" : "off";
    if (text_) return text_->GetValue();
    if (def_.kind == Kind::Level) {
        if (!valText_.empty()) return valDisplay();
        // TotalMix FX may send meters only as numbers from 0 to 1, whose dB scale is not known.
        if (!haveValue_) return "no data";
        return value_ <= 0.0f ? wxString("silent") : wxString::FromUTF8(rme::clip::percent(value_) + " of the meter");
    }
    if (ranged() || spin_) {
        // When a key moves the slider, a screen reader asks for the value before wxEVT_SLIDER
        // arrives, so TotalMix's text can belong to the old position. Where the local scale is
        // exact, use it until TotalMix's text for the new position comes.
        const bool moved = ranged() && position() != valPos_ && localScaleExact();
        if (valFresh_ && !valText_.empty() && def_.readout != Readout::None && !moved) return valDisplay();
        return localText();
    }
    return {};
}

void ParamControl::updateReadout() {
    const wxString t = displayText();
    if (def_.kind == Kind::Level) {
        const wxString s = wxString::FromUTF8(def_.label) + " " + t;
        if (readout_->GetLabel() != s) readout_->SetLabel(s);
        return;
    }
    if (readout_ && readout_->GetLabel() != t) {
        readout_->SetLabel(t);
    }
    if (slider_) a11y::setValue(slider_, t);
}

bool ParamControl::echoing() const { return nowMs() - localMs_ < kEchoMs; }

bool ParamControl::localScaleExact() const {
    if (check_ || toggle_) return true;
    if (def_.kind == Kind::Fader || def_.kind == Kind::Freq) return true;
    return def_.readout == Readout::Pan || def_.readout == Readout::Selection || def_.readout == Readout::None;
}

bool ParamControl::mayAnnounce() const {
    switch (def_.announce) {
        case rme::Announce::Never: return false;
        case rme::Announce::Always: return true;
        case rme::Announce::Remote: return !(ctx_.quiet && ctx_.quiet());
    }
    return false;
}

void ParamControl::send(float v) { ctx_.sendFloat(address_, v); }

bool ParamControl::refused() {
    if (!ctx_.refuseChange || !ctx_.refuseChange()) return false;
    // Put the control back to what TotalMix FX shows.
    if (check_) check_->SetValue(value_ >= 0.5f);
    if (toggle_) toggle_->SetValue(value_ >= 0.5f);
    if (ranged()) setPositionQuietly(positionFromValue(value_));
    if (spin_) spin_->SetValue(static_cast<int>(std::lround(value_)));
    updateReadout();
    return true;
}

void ParamControl::onLocalSlider() {
    if (refused()) return;
    localMs_ = nowMs();
    valFresh_ = false;
    value_ = valueFromPosition(position());
    send(value_);
    updateReadout();
}

int ParamControl::defaultPosition() const {
    // TotalMix FX has no OSC message for defaults. These are what a double click sets there. Main out is
    // left out, as 0 dB there could be very loud. Other settings' defaults are not documented.
    if (def_.kind == Kind::Fader && def_.name != "mastervolume") return rme::scale::kFaderDefault;
    if (def_.readout == Readout::Pan) return def_.sliderSteps() / 2;
    return -1;
}

bool ParamControl::onSliderKey(const wxKeyEvent& e) {
    if ((e.GetKeyCode() == WXK_DELETE || e.GetKeyCode() == WXK_NUMPAD_DELETE) && e.GetModifiers() == wxMOD_CONTROL) {
        const int pos = defaultPosition();
        if (pos < 0) {
            a11y::announce(slider_, "No default is known for this setting");
            return true;
        }
        if (refused()) return true;
        if (pos != slider_->GetValue()) {
            setSliderQuietly(pos);
            onLocalSlider();
        }
        a11y::announce(slider_, displayText());
        return true;
    }
#ifdef __WXMSW__
    // JAWS spoke the previous value when the trackbar moved, though the value it was given was
    // the new one (and drawing the text beside it first did not help). So the keys the trackbar
    // would handle are handled here: the slider moves silently and the app says the new value.
    if (e.GetModifiers() != wxMOD_NONE) return false;
    const int lo = slider_->GetMin(), hi = slider_->GetMax();
    const int native = static_cast<int>(::SendMessageW(static_cast<HWND>(slider_->GetHWND()), TBM_GETPOS, 0, 0));
    int target = native;  // in the trackbar's own numbering: Up, Left and Page Up lower it
    switch (e.GetKeyCode()) {
        case WXK_UP: case WXK_LEFT: case WXK_NUMPAD_UP: case WXK_NUMPAD_LEFT: target -= slider_->GetLineSize(); break;
        case WXK_DOWN: case WXK_RIGHT: case WXK_NUMPAD_DOWN: case WXK_NUMPAD_RIGHT: target += slider_->GetLineSize(); break;
        case WXK_PAGEUP: case WXK_NUMPAD_PAGEUP: target -= slider_->GetPageSize(); break;
        case WXK_PAGEDOWN: case WXK_NUMPAD_PAGEDOWN: target += slider_->GetPageSize(); break;
        case WXK_HOME: case WXK_NUMPAD_HOME: target = lo; break;
        case WXK_END: case WXK_NUMPAD_END: target = hi; break;
        default: return false;
    }
    target = std::clamp(target, lo, hi);
    if (target == native) return true;  // at the end already: nothing changes, nothing is said
    if (refused()) return true;
    const int pos = slider_->HasFlag(wxSL_INVERSE) ? hi + lo - target : target;
    setSliderQuietly(pos);
    onLocalSlider();
    a11y::announce(slider_, displayText());
    return true;
#else
    (void)e;
    return false;
#endif
}

void ParamControl::setSliderQuietly(int pos) {
#ifdef __WXMSW__
    // wxSlider::SetValue sends TBM_SETPOS with redraw, and the trackbar then tells screen readers
    // its value changed, so JAWS spoke a bare value ("-6.0 dB") whenever TotalMix FX moved a
    // focused fader, e.g. on a bank change. Without redraw it says nothing (checked with a
    // WinEvent hook); this app announces changes from TotalMix FX itself, with the name.
    const int native = slider_->HasFlag(wxSL_INVERSE) ? slider_->GetMax() + slider_->GetMin() - pos : pos;
    ::SendMessageW(static_cast<HWND>(slider_->GetHWND()), TBM_SETPOS, FALSE, native);
    slider_->Refresh();
#else
    slider_->SetValue(pos);
#endif
}

void ParamControl::onValue(float v) {
    if (def_.kind == Kind::Level) {
        value_ = v;
        haveValue_ = true;
        return;
    }
    if (def_.kind == Kind::Text || def_.kind == Kind::Trigger) return;

    const bool echo = echoing();
    const bool first = !haveValue_;
    bool changed = false;
    if (check_) {
        const bool on = v >= 0.5f;
        changed = check_->GetValue() != on;
        check_->SetValue(on);
    } else if (toggle_) {
        const bool on = v >= 0.5f;
        changed = toggle_->GetValue() != on;
        toggle_->SetValue(on);
    } else if (ranged()) {
        // While the user is moving the slider, the echoes would make it jump back.
        if (!echo) {
            const int p = positionFromValue(v);
            changed = p != position();
            if (changed) setPositionQuietly(p);
        }
    } else if (spin_) {
        if (!echo) {
            const int n = static_cast<int>(std::lround(v));
            changed = n != spin_->GetValue();
            spin_->SetValue(n);
        }
    }
    value_ = v;
    haveValue_ = true;
    if (changed && def_.readout != Readout::None) valFresh_ = false;
    updateReadout();

    remoteAnnounced_ = false;
    if (!changed || first) return;
    const wxString key = wxString::FromUTF8(address_);
    if (!echo && mayAnnounce()) {
        ctx_.announceChange(key, announcedName() + " " + displayText());
        remoteAnnounced_ = true;
    } else if (echo && (check_ || toggle_)) {
        // TotalMix FX did not accept our change (e.g. 48V on a channel without phantom power).
        ctx_.announceChange(key, announcedName() + " " + displayText());
    }
}

void ParamControl::onText(const std::string& t) {
    const wxString s = wxString::FromUTF8(rme::scale::tidyDisplayText(t));
    const wxString key = wxString::FromUTF8(address_);
    if (text_) {
        if (s == text_->GetValue()) return;
        text_->ChangeValue(s);
        if (onTextChanged) onTextChanged(s);
        if (mayAnnounce() && !s.empty())
            ctx_.announceChange(key, def_.name == "trackname" ? s : announcedName() + " " + s);
        return;
    }
    if (def_.kind == Kind::Level) {
        valText_ = s;
        valFresh_ = true;
        const int64_t now = nowMs();
        if (now - readoutMs_ >= kLevelRefreshMs) {
            readoutMs_ = now;
            updateReadout();
        }
        return;
    }
    if (s == valText_ && valFresh_ && (!ranged() || position() == valPos_)) return;
    valText_ = s;
    valFresh_ = true;
    if (ranged()) valPos_ = position();
    updateReadout();
    if (s.empty()) return;
    if (echoing()) {
        // After our own change: speak the value when only TotalMix FX knows its scale.
        if (!localScaleExact() ||
            (def_.readout == Readout::Selection && valDisplay().CmpNoCase(localText()) != 0))
            ctx_.announceChange(key, valDisplay());
    } else if (remoteAnnounced_) {
        ctx_.announceChange(key, announcedName() + " " + valDisplay());  // replaces the waiting one
    }
}
