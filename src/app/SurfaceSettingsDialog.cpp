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

const char* const kMackieNote =
    "Connect the surface to TotalMix Access, not to TotalMix FX: in TotalMix FX, Options > Settings > MIDI, "
    "untick In Use for any remote that uses these ports. Put the surface in Mackie Control mode.\n\n"
    "Its faders follow the Mixer tab's bank. Touch a fader to hear its channel. Turn the jog wheel to choose "
    "the submix. Press Name/Value to hear the submix, the row and the channels. Press Shift twice for help mode, "
    "where every control says what it does. Help > Control Surfaces lists every button.";
const char* const kBeatStepNote =
    "Choose the port its knobs and step buttons send Mackie Control on, and the port its pads send on. It sends "
    "Mackie Control only over USB, not from its MIDI out socket. Plugged into the computer, its ports are MIDIIN2 "
    "(Arturia BeatStep Pro) and Arturia BeatStep Pro; on a MIDI interface's USB host port they may have other "
    "names. If both arrive on one port, choose it for both. Nothing is sent to the BeatStep Pro.\n\n"
    "To mix, go to Control Mode and press KNOBS. The bottom knobs set the volume, the top knobs pan, odd step "
    "buttons solo and even ones mute. The first turn of a knob says its channel. The pads move around and more; the top row needs setting up in MIDI Control Center, as Help > Control Surfaces says. Tap pad 8 to hear where you are, "
    "or press it twice for help mode, where every control says what it does. In the sequencer modes the "
    "BeatStep Pro works as normal. Help > Control Surfaces lists every control.";

}  // namespace

SurfaceSettingsDialog::SurfaceSettingsDialog(wxWindow* parent, const wxString& title, const SurfaceSettings& s,
                                             std::vector<wxString> otherNames)
    : wxDialog(parent, wxID_ANY, title), otherNames_(std::move(otherNames)) {
    auto* grid = new wxFlexGridSizer(2, FromDIP(6), FromDIP(8));
    grid->AddGrowableCol(1);
    wxWindow* prev = nullptr;
    auto add = [&](const wxString& label, wxWindow* ctrl, const wxString& help) {
        auto* st = new wxStaticText(this, wxID_ANY, label);
        grid->Add(st, 0, wxALIGN_CENTER_VERTICAL);
        grid->Add(ctrl, 1, wxEXPAND);
        if (prev) st->MoveAfterInTabOrder(prev);
        ctrl->MoveAfterInTabOrder(st);
        prev = ctrl;
        a11y::setName(ctrl, wxControl::RemoveMnemonics(label).BeforeLast(':'));
        a11y::setDescription(ctrl, help);
        help::set(ctrl, wxControl::RemoveMnemonics(label).BeforeLast(':'), help);
    };

    name_ = new wxTextCtrl(this, wxID_ANY, s.name);
    add("&Name:", name_, "What you call this surface, for example Desk or Drum booth. TotalMix Access uses it when "
                          "it says the surface is connected or has a problem.");

    model_ = new wxChoice(this, wxID_ANY);
    model_->Append("Mackie Control (Mackie Control Universal, Behringer X-Touch and others)");
    model_->Append("Arturia BeatStep Pro");
    model_->SetSelection(s.beatStepPro ? 1 : 0);
    add("Surface &type:", model_, "The kind of surface. The BeatStep Pro has its own mapping and a second port.");

    input_ = new wxChoice(this, wxID_ANY);
    fillPorts(input_, inputNames_, MidiPort::inputs(), s.input, {});
    add("MIDI &input:", input_, "The port the surface sends on: its faders, knobs and buttons.");

    output_ = new wxChoice(this, wxID_ANY);
    fillPorts(output_, outputNames_, MidiPort::outputs(), s.output, "None");
    add("MIDI &output:", output_,
        "The port to the surface: it moves the motor faders and lights the buttons to match TotalMix FX, and shows "
        "the channel names on the display. None: the surface only sends. Not used for a BeatStep Pro.");

    pads_ = new wxChoice(this, wxID_ANY);
    fillPorts(pads_, padNames_, MidiPort::inputs(), s.padInput, "None");
    add("&Pads MIDI input:", pads_,
        "BeatStep Pro only: the port its pads send on. Over USB, its first port (Arturia BeatStep Pro). It may be "
        "the same as the MIDI input. None: the pads are not used.");

    enabled_ = new wxCheckBox(this, wxID_ANY, "&Use this surface");
    enabled_->SetValue(s.enabled);
    enabled_->MoveAfterInTabOrder(prev);
    a11y::setDescription(enabled_, "Untick to keep the surface in the list without using it");

    note_ = new wxStaticText(this, wxID_ANY, wxString());

    auto* main = new wxBoxSizer(wxVERTICAL);
    main->Add(grid, 0, wxEXPAND | wxALL, FromDIP(10));
    main->Add(enabled_, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    main->Add(note_, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    main->Add(CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, FromDIP(10));
    SetSizer(main);
    // The ports are only ever chosen here: names can be anything (a MIDI interface with a USB host
    // port can rename them), and there may be more than one BeatStep Pro.
    model_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { onModel(); });
    Bind(wxEVT_BUTTON, &SurfaceSettingsDialog::onOk, this, wxID_OK);
    onModel();
    CentreOnParent();
    name_->SetFocus();
    name_->SelectAll();
}

void SurfaceSettingsDialog::onOk(wxCommandEvent& e) {
    const wxString name = name_->GetValue().Strip(wxString::both);
    wxString problem;
    if (name.empty()) problem = "Give the surface a name, so that you can tell it from the others.";
    for (const wxString& other : otherNames_)
        if (other.CmpNoCase(name) == 0) problem = "Another surface is already called " + name + ". Choose another name.";
    if (!problem.empty()) {
        wxMessageBox(problem, "Control Surface", wxOK | wxICON_WARNING, this);
        name_->SetFocus();
        name_->SelectAll();
        return;
    }
    e.Skip();
}

bool SurfaceSettingsDialog::beatStepPro() const { return model_->GetSelection() == 1; }

void SurfaceSettingsDialog::onModel() {
    // The output and the pads input stay enabled, so that Tab reaches both: Windows skips disabled controls.
    // result() ignores the one the surface does not use.
    const bool bsp = beatStepPro();
    note_->SetLabel(bsp ? kBeatStepNote : kMackieNote);
    note_->Wrap(FromDIP(460));
    a11y::setDescription(model_, bsp ? kBeatStepNote : kMackieNote);
    GetSizer()->SetSizeHints(this);
    Layout();
}

SurfaceSettings SurfaceSettingsDialog::result() const {
    SurfaceSettings s;
    s.name = name_->GetValue().Strip(wxString::both);
    s.enabled = enabled_->GetValue();
    s.beatStepPro = beatStepPro();
    auto chosen = [](const wxChoice* c, const std::vector<wxString>& names) {
        const int i = c->GetSelection();
        return i >= 0 && i < static_cast<int>(names.size()) ? names[static_cast<size_t>(i)] : wxString();
    };
    s.input = chosen(input_, inputNames_);
    s.output = s.beatStepPro ? wxString() : chosen(output_, outputNames_);
    s.padInput = s.beatStepPro ? chosen(pads_, padNames_) : wxString();
    return s;
}

// ---- The list of surfaces ---------------------------------------------------------------------

SurfacesDialog::SurfacesDialog(wxWindow* parent, std::vector<SurfaceSettings> surfaces)
    : wxDialog(parent, wxID_ANY, "Control Surfaces"), surfaces_(std::move(surfaces)) {
    auto* label = new wxStaticText(this, wxID_ANY, "&Surfaces:");
    list_ = new wxListBox(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(520, 160)), 0, nullptr, wxLB_SINGLE);
    const wxString listHelp =
        "Every surface here controls the Mixer tab's bank, so you can mix from whichever is nearest. Enter edits the "
        "selected surface, Delete removes it.";
    a11y::setName(list_, "Surfaces");
    a11y::setDescription(list_, listHelp);
    help::set(list_, "Surfaces", listHelp);

    auto* addButton = new wxButton(this, wxID_ANY, "&Add...");
    edit_ = new wxButton(this, wxID_ANY, "&Edit...");
    remove_ = new wxButton(this, wxID_ANY, "&Remove");
    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    buttons->Add(addButton, 0, wxRIGHT, FromDIP(6));
    buttons->Add(edit_, 0, wxRIGHT, FromDIP(6));
    buttons->Add(remove_);

    auto* note = new wxStaticText(
        this, wxID_ANY,
        "All the surfaces control the same bank, row and submix as the Mixer tab: moving them from one surface moves "
        "them for all. Changes take effect when you press OK.");
    note->Wrap(FromDIP(520));

    auto* main = new wxBoxSizer(wxVERTICAL);
    main->Add(label, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
    main->Add(list_, 1, wxEXPAND | wxALL, FromDIP(10));
    main->Add(buttons, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    main->Add(note, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    main->Add(CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, FromDIP(10));
    SetSizerAndFit(main);

    addButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { add(); });
    edit_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { editSelected(); });
    remove_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { removeSelected(); });
    list_->Bind(wxEVT_LISTBOX_DCLICK, [this](wxCommandEvent&) { editSelected(); });
    list_->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) { fill(list_->GetSelection()); });
    // Enter edits the selected surface instead of closing the dialog, and Delete removes it. This is done
    // here rather than with wxWANTS_CHARS on the list, which would also keep Tab in the list.
    Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& e) {
        const int key = e.GetKeyCode();
        const bool plain = !e.HasAnyModifiers();
        if (FindFocus() == list_ && plain && (key == WXK_RETURN || key == WXK_NUMPAD_ENTER))
            editSelected();
        else if (FindFocus() == list_ && plain && (key == WXK_DELETE || key == WXK_NUMPAD_DELETE))
            removeSelected();
        else
            e.Skip();
    });
    fill(surfaces_.empty() ? -1 : 0);
    CentreOnParent();
    if (surfaces_.empty())
        addButton->SetFocus();
    else
        list_->SetFocus();
}

wxString SurfacesDialog::describe(const SurfaceSettings& s) {
    wxString text = s.name + ": " + (s.beatStepPro ? "BeatStep Pro" : "Mackie Control");
    if (!s.enabled) text += ", off";
    text += ", input " + (s.input.empty() ? wxString("none") : s.input);
    if (s.beatStepPro)
        text += ", pads " + (s.padInput.empty() ? wxString("none") : s.padInput == s.input ? wxString("same port") : s.padInput);
    else
        text += ", output " + (s.output.empty() ? wxString("none") : s.output);
    return text;
}

void SurfacesDialog::fill(int select) {
    if (static_cast<int>(list_->GetCount()) != static_cast<int>(surfaces_.size()) || select == -2) {
        list_->Clear();
        for (const auto& s : surfaces_) list_->Append(describe(s));
    } else {
        for (size_t i = 0; i < surfaces_.size(); ++i)
            if (list_->GetString(static_cast<unsigned>(i)) != describe(surfaces_[i]))
                list_->SetString(static_cast<unsigned>(i), describe(surfaces_[i]));
    }
    if (select >= static_cast<int>(surfaces_.size())) select = static_cast<int>(surfaces_.size()) - 1;
    if (select >= 0) list_->SetSelection(select);
    const bool any = list_->GetSelection() != wxNOT_FOUND;
    edit_->Enable(any);
    remove_->Enable(any);
}

std::vector<wxString> SurfacesDialog::namesExcept(int index) const {
    std::vector<wxString> names;
    for (size_t i = 0; i < surfaces_.size(); ++i)
        if (static_cast<int>(i) != index) names.push_back(surfaces_[i].name);
    return names;
}

void SurfacesDialog::add() {
    SurfaceSettings s;
    for (int n = static_cast<int>(surfaces_.size()) + 1;; ++n) {  // a name no other surface has
        s.name = wxString::Format("Surface %d", n);
        bool taken = false;
        for (const auto& o : surfaces_) taken = taken || o.name.CmpNoCase(s.name) == 0;
        if (!taken) break;
    }
    SurfaceSettingsDialog dlg(this, "Add Control Surface", s, namesExcept(-1));
    if (dlg.ShowModal() != wxID_OK) return;
    surfaces_.push_back(dlg.result());
    fill(static_cast<int>(surfaces_.size()) - 1);
    list_->SetFocus();
}

void SurfacesDialog::editSelected() {
    const int i = list_->GetSelection();
    if (i == wxNOT_FOUND) return;
    SurfaceSettingsDialog dlg(this, "Edit Control Surface", surfaces_[static_cast<size_t>(i)], namesExcept(i));
    if (dlg.ShowModal() != wxID_OK) return;
    surfaces_[static_cast<size_t>(i)] = dlg.result();
    fill(i);
    list_->SetFocus();
}

void SurfacesDialog::removeSelected() {
    const int i = list_->GetSelection();
    if (i == wxNOT_FOUND) return;
    surfaces_.erase(surfaces_.begin() + i);
    fill(-2);
    fill(i);
    if (surfaces_.empty()) FindWindow(wxID_OK)->SetFocus();
    else list_->SetFocus();
}
