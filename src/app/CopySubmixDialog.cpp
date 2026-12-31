#include "CopySubmixDialog.h"

#include <wx/button.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include <algorithm>

#include "Accessibility.h"
#include "ContextHelp.h"

CopySubmixDialog::CopySubmixDialog(wxWindow* parent, const wxArrayString& names, int shown)
    : wxDialog(parent, wxID_ANY, "Copy Submix") {
    auto* intro = new wxStaticText(this, wxID_ANY,
                                   "Gives every input and playback the same volume and pan in the second submix as in the "
                                   "first. The output's own volume stays as it is.");
    intro->Wrap(FromDIP(480));
    auto* grid = new wxFlexGridSizer(2, FromDIP(6), FromDIP(8));
    auto add = [&](const wxString& label, const wxString& name, const wxString& helpText) {
        grid->Add(new wxStaticText(this, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL);
        auto* c = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, names);
        a11y::setName(c, name);
        help::set(c, name, helpText);
        grid->Add(c, 0);
        return c;
    };
    from_ = add("Copy the mix &of:", "Copy the mix of",
                "The submix to copy, named after its output. It is only read, not changed.");
    to_ = add("&To:", "To",
              "The submix to replace. Its whole mix, the volume and pan of every input and playback, becomes the same as "
              "the first one's. Mixer > Undo Copy Submix puts the old mix back, until TotalMix Access is closed or another "
              "submix is copied.");
    const int source = shown >= 0 && shown < static_cast<int>(names.size()) ? shown : 0;
    from_->SetSelection(source);
    to_->SetSelection(source == 0 && names.size() > 1 ? 1 : 0);

    auto* buttons = CreateStdDialogButtonSizer(wxOK | wxCANCEL);
    if (auto* ok = FindWindow(wxID_OK)) {
        ok->SetLabel("&Copy...");
        ok->Bind(wxEVT_BUTTON, [this](wxCommandEvent& e) {
            if (from() == to()) {
                wxMessageBox("Both lists have the same submix. Choose a different one in the To list.", "Copy Submix",
                             wxOK | wxICON_INFORMATION, this);
                to_->SetFocus();
                return;
            }
            e.Skip();
        });
    }
    help::set(this, "Copy Submix",
              "Copies the mix of one output to another, such as from your speakers to your headphones. It copies the volume "
              "and pan of every input and playback. Mute and solo are the same in every submix, so they are not copied, and "
              "the output's own volume is left alone.\n\nIt is a one-off copy: later changes to the first mix are not made "
              "in the second. You are asked to confirm before anything changes.");
    help::enableF1(this);

    auto* main = new wxBoxSizer(wxVERTICAL);
    main->Add(intro, 0, wxALL, FromDIP(10));
    main->Add(grid, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    main->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(10));
    SetSizerAndFit(main);
    CentreOnParent();
    from_->SetFocus();
}
