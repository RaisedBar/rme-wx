#include "ClipCheckDialog.h"

#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include "Accessibility.h"

namespace {

// A labelled spin control on one row; the label comes before it in the tab order.
void addSpin(wxWindow* parent, wxSizer* grid, wxWindow*& prev, const wxString& label, wxSpinCtrl* ctrl,
             const wxString& help) {
    auto* st = new wxStaticText(parent, wxID_ANY, label);
    grid->Add(st, 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(ctrl, 0);
    st->MoveAfterInTabOrder(prev);
    ctrl->MoveAfterInTabOrder(st);
    prev = ctrl;
    a11y::setName(ctrl, wxControl::RemoveMnemonics(label).BeforeLast(':'));
    a11y::setDescription(ctrl, help);
}

}  // namespace

ClipCheckDialog::ClipCheckDialog(wxWindow* parent, int listenSeconds)
    : wxDialog(parent, wxID_ANY, "Check for Clipping") {
    auto* intro = new wxStaticText(
        this, wxID_ANY,
        "Play the music that clips, and keep playing until the report opens. A loop or a held chord works best.\n"
        "TotalMix FX sends the level meters of one bank at a time, so the check shows every bank of the Inputs,\n"
        "Playbacks and Outputs rows in turn and notes every meter that reaches the top. Then, for each output\n"
        "that clipped, it reads that output's submix to see which channels feed it, and how loud.\n"
        "Nothing in the mix changes. The row, bank and submix shown are put back at the end.\n"
        "Switching to another page in TotalMix Access cancels the check.");
    auto* grid = new wxFlexGridSizer(2, FromDIP(6), FromDIP(8));
    wxWindow* prev = intro;
    listen_ = new wxSpinCtrl(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 1,
                             kMaxListenSeconds, listenSeconds);
    addSpin(this, grid, prev, "&Listen to each bank for (seconds):", listen_,
            "Longer catches clipping that happens now and then. The whole check takes about this long for each "
            "bank of each row.");

    auto* buttons = CreateStdDialogButtonSizer(wxOK | wxCANCEL);
    if (auto* ok = FindWindow(wxID_OK)) ok->SetLabel("&Start");
    auto* main = new wxBoxSizer(wxVERTICAL);
    main->Add(intro, 0, wxALL, FromDIP(10));
    main->Add(grid, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    main->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(10));
    SetSizerAndFit(main);
    CentreOnParent();
    listen_->SetFocus();
}

DistortionTestDialog::DistortionTestDialog(wxWindow* parent, const std::vector<wxString>& returns, int stepSeconds)
    : wxDialog(parent, wxID_ANY, "Find Distortion") {
    auto* intro = new wxStaticText(
        this, wxID_ANY,
        "Finds which external effect distorts. Play continuously, the same way throughout, while the test turns\n"
        "effect returns down in the submix TotalMix FX shows (the one you are listening to), one step at a time.\n"
        "Each step is announced by number only, such as \"Step 3\", so that you judge by ear. Note the steps where\n"
        "the distortion stops. Afterwards you tick those steps, and the test says which effect it points to.\n"
        "Every fader is put back as it was at the end, and also if you switch to another page to stop the test.");
    auto* heading = new wxStaticText(this, wxID_ANY, "Effect returns to test:");
    auto* main = new wxBoxSizer(wxVERTICAL);
    main->Add(intro, 0, wxALL, FromDIP(10));
    main->Add(heading, 0, wxLEFT | wxRIGHT, FromDIP(10));
    wxWindow* prev = heading;
    for (const auto& r : returns) {
        auto* box = new wxCheckBox(this, wxID_ANY, wxControl::EscapeMnemonics(r));
        names_.push_back(r);
        box->SetValue(true);
        box->MoveAfterInTabOrder(prev);
        prev = box;
        boxes_.push_back(box);
        main->Add(box, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
    }
    auto* grid = new wxFlexGridSizer(2, FromDIP(6), FromDIP(8));
    step_ = new wxSpinCtrl(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, kMinStepSeconds,
                           kMaxStepSeconds, stepSeconds);
    addSpin(this, grid, prev, "&Seconds for each step:", step_,
            "How long each step lasts. Long enough to hear the distortion come and go, such as 15.");
    main->Add(grid, 0, wxALL, FromDIP(10));

    auto* buttons = CreateStdDialogButtonSizer(wxOK | wxCANCEL);
    if (auto* ok = FindWindow(wxID_OK)) {
        ok->SetLabel("&Start");
        ok->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onOk(); });
    }
    main->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(10));
    SetSizerAndFit(main);
    CentreOnParent();
    if (!boxes_.empty())
        boxes_.front()->SetFocus();
    else
        step_->SetFocus();
}

void DistortionTestDialog::onOk() {
    if (chosen().empty()) {
        wxMessageBox("Tick at least one effect return to test.", "Find Distortion", wxOK | wxICON_INFORMATION, this);
        if (!boxes_.empty()) boxes_.front()->SetFocus();
        return;
    }
    EndModal(wxID_OK);
}

std::vector<wxString> DistortionTestDialog::chosen() const {
    std::vector<wxString> out;
    for (size_t i = 0; i < boxes_.size(); ++i)
        if (boxes_[i]->GetValue()) out.push_back(names_[i]);
    return out;
}

DistortionResultDialog::DistortionResultDialog(wxWindow* parent, size_t steps)
    : wxDialog(parent, wxID_ANY, "Find Distortion: What You Heard") {
    auto* intro = new wxStaticText(
        this, wxID_ANY,
        "Tick each step in which the distortion stopped or was much less. Leave the others unticked.\n"
        "Then choose Show Result to hear what each step was and which effect it points to.");
    auto* main = new wxBoxSizer(wxVERTICAL);
    main->Add(intro, 0, wxALL, FromDIP(10));
    wxWindow* prev = intro;
    for (size_t k = 0; k < steps; ++k) {
        auto* box = new wxCheckBox(this, wxID_ANY, wxString::Format("Step &%d: distortion stopped", static_cast<int>(k + 1)));
        if (k >= 9) box->SetLabel(wxString::Format("Step %d: distortion stopped", static_cast<int>(k + 1)));
        box->MoveAfterInTabOrder(prev);
        prev = box;
        boxes_.push_back(box);
        main->Add(box, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
    }
    auto* buttons = CreateStdDialogButtonSizer(wxOK | wxCANCEL);
    if (auto* ok = FindWindow(wxID_OK)) ok->SetLabel("Show &Result");
    main->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(10));
    SetSizerAndFit(main);
    CentreOnParent();
    if (!boxes_.empty()) boxes_.front()->SetFocus();
}

std::vector<bool> DistortionResultDialog::clean() const {
    std::vector<bool> out;
    for (auto* b : boxes_) out.push_back(b->GetValue());
    return out;
}
