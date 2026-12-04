#include "RenameChannelDialog.h"

#include <wx/button.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include "Accessibility.h"
#include "Workspace.h"

RenameChannelDialog::RenameChannelDialog(wxWindow* parent, const wxString& channel, const wxString& currentName,
                                         const std::vector<Slot>& slots, int slot)
    : wxDialog(parent, wxID_ANY, "Rename Channel") {
    const wxString note =
        "TotalMix Access writes the new name into the Quick Workspace and then makes TotalMix FX load it. "
        "Loading brings back the whole mix saved in it, so first save your current setup to that Quick "
        "Workspace in TotalMix FX.";
    auto* intro = new wxStaticText(this, wxID_ANY, "Channel: " + channel + ".\n" + note);
    intro->Wrap(FromDIP(480));

    auto* grid = new wxFlexGridSizer(2, FromDIP(6), FromDIP(8));
    auto* nameLabel = new wxStaticText(this, wxID_ANY, "&New name:");
    name_ = new wxTextCtrl(this, wxID_ANY, currentName, wxDefaultPosition, FromDIP(wxSize(200, -1)));
    name_->SetMaxLength(rme::workspace::kMaxNameLength);
    a11y::setName(name_, "New name");
    a11y::setDescription(name_, wxString::Format("At most %d characters. Leave it empty to give the channel "
                                                 "TotalMix FX's default name back.",
                                                 static_cast<int>(rme::workspace::kMaxNameLength)));
    grid->Add(nameLabel, 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(name_, 0);

    auto* slotLabel = new wxStaticText(this, wxID_ANY, "&Quick Workspace:");
    slots_ = new wxChoice(this, wxID_ANY);
    for (const auto& s : slots) {
        slots_->Append(s.label);
        numbers_.push_back(s.number);
        if (s.number == slot) slots_->SetSelection(slots_->GetCount() - 1);
    }
    if (slots_->GetSelection() == wxNOT_FOUND && !numbers_.empty()) slots_->SetSelection(0);
    a11y::setName(slots_, "Quick Workspace");
    a11y::setDescription(slots_, note);
    grid->Add(slotLabel, 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(slots_, 0);

    auto* buttons = CreateStdDialogButtonSizer(wxOK | wxCANCEL);
    if (auto* ok = FindWindow(wxID_OK)) {
        ok->SetLabel("&Rename");
        ok->Bind(wxEVT_BUTTON, [this](wxCommandEvent& e) {
            const std::string problem = rme::workspace::checkName(newName().ToStdString(wxConvUTF8));
            if (!problem.empty()) {
                wxMessageBox(wxString::FromUTF8(problem), "Rename Channel", wxOK | wxICON_ERROR, this);
                name_->SetFocus();
                name_->SelectAll();
                return;
            }
            e.Skip();  // closes the dialog with wxID_OK
        });
    }

    auto* main = new wxBoxSizer(wxVERTICAL);
    main->Add(intro, 0, wxALL, FromDIP(10));
    main->Add(grid, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    main->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(10));
    SetSizerAndFit(main);
    CentreOnParent();
    name_->SetFocus();
    name_->SelectAll();
}

int RenameChannelDialog::slot() const {
    const int i = slots_->GetSelection();
    return i == wxNOT_FOUND ? 0 : numbers_[static_cast<size_t>(i)];
}
