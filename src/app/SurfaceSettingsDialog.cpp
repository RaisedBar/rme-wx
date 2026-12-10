#include "SurfaceSettingsDialog.h"

#include "Accessibility.h"
#include "ContextHelp.h"
#include "MidiPort.h"

namespace {

// Fills 'choice' with the ports, after 'noneItem' if it is not empty, and selects 'current'. A
// port chosen before that is not connected now stays in the list, marked as such.
void fillPorts(wxChoice* choice, std::vector<wxString>& names, const std::vector<std::string>& ports,
               const wxString& current, const wxString& noneItem) {
    int sel = 0;
    if (!noneItem.empty()) {
        choice->Append(noneItem);
        names.push_back(wxString());
    }
    for (const auto& p : ports) {
        const wxString name = wxString::FromUTF8(p);
        choice->Append(name);
        names.push_back(name);
        if (name == current) sel = static_cast<int>(choice->GetCount()) - 1;
    }
    if (!current.empty() && (names.empty() || names[static_cast<size_t>(sel)] != current)) {
        choice->Append(current + " (not connected)");
        names.push_back(current);
        sel = static_cast<int>(choice->GetCount()) - 1;
    }
    if (choice->GetCount() == 0) {
        choice->Append("No MIDI ports found");
        names.push_back(wxString());
    }
    choice->SetSelection(sel);
}

}  // namespace

SurfaceSettingsDialog::SurfaceSettingsDialog(wxWindow* parent, const Settings& s)
    : wxDialog(parent, wxID_ANY, "Control Surface"), base_(s) {
    enabled_ = new wxCheckBox(this, wxID_ANY, "&Use a Mackie Control surface");
    enabled_->SetValue(s.surfaceEnabled);
    a11y::setDescription(enabled_, "Mix with a Mackie Control Universal, a Behringer X-Touch or another surface in "
                                   "Mackie Control mode");

    auto* grid = new wxFlexGridSizer(2, FromDIP(6), FromDIP(8));
    grid->AddGrowableCol(1);
    wxWindow* prev = enabled_;
    auto add = [&](const wxString& label, wxWindow* ctrl, const wxString& help) {
        auto* st = new wxStaticText(this, wxID_ANY, label);
        grid->Add(st, 0, wxALIGN_CENTER_VERTICAL);
        grid->Add(ctrl, 1, wxEXPAND);
        st->MoveAfterInTabOrder(prev);
        ctrl->MoveAfterInTabOrder(st);
        prev = ctrl;
        a11y::setName(ctrl, wxControl::RemoveMnemonics(label).BeforeLast(':'));
        a11y::setDescription(ctrl, help);
        help::set(ctrl, wxControl::RemoveMnemonics(label).BeforeLast(':'), help);
    };

    input_ = new wxChoice(this, wxID_ANY);
    fillPorts(input_, inputNames_, MidiPort::inputs(), s.surfaceInput, {});
    add("MIDI &input:", input_, "The port the surface sends on: its faders, knobs and buttons.");

    output_ = new wxChoice(this, wxID_ANY);
    fillPorts(output_, outputNames_, MidiPort::outputs(), s.surfaceOutput, "None");
    add("MIDI &output:", output_,
        "The port to the surface: it moves the motor faders and lights the buttons to match TotalMix FX, and shows "
        "the channel names on the display. None: the surface only sends.");

    auto* note = new wxStaticText(
        this, wxID_ANY,
        "Connect the surface to TotalMix Access, not to TotalMix FX: in TotalMix FX, Options > Settings > MIDI, "
        "untick In Use for any remote that uses these ports. Put the surface in Mackie Control mode.\n\n"
        "Its faders follow the Mixer tab's bank. Touch a fader to hear its channel. Turn the jog wheel to choose "
        "the submix. Press Name/Value to hear the submix, the row and the channels. Help > Control Surface lists "
        "every button.");
    note->Wrap(FromDIP(460));

    auto* main = new wxBoxSizer(wxVERTICAL);
    main->Add(enabled_, 0, wxALL, FromDIP(10));
    main->Add(grid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    main->Add(note, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    main->Add(CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, FromDIP(10));
    SetSizerAndFit(main);
    CentreOnParent();
    enabled_->SetFocus();
}

Settings SurfaceSettingsDialog::result() const {
    Settings s = base_;
    s.surfaceEnabled = enabled_->GetValue();
    const int in = input_->GetSelection(), out = output_->GetSelection();
    s.surfaceInput = in >= 0 && in < static_cast<int>(inputNames_.size()) ? inputNames_[static_cast<size_t>(in)] : wxString();
    s.surfaceOutput = out >= 0 && out < static_cast<int>(outputNames_.size()) ? outputNames_[static_cast<size_t>(out)] : wxString();
    return s;
}
