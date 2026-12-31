#include "MirrorSubmixDialog.h"

#include <wx/button.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include "Accessibility.h"
#include "ContextHelp.h"

MirrorSubmixDialog::MirrorSubmixDialog(wxWindow* parent, bool remove, const wxArrayString& names, int shown,
                                       const std::vector<RenameChannelDialog::Slot>& slots, int slot)
    : wxDialog(parent, wxID_ANY, remove ? "Remove Mirror" : "Mirror Submix") {
    const wxString title = GetTitle();
    const wxString what = remove ? "Stops an output from following another output's mix. It keeps the mix it has now."
                                 : "Makes one output follow another output's mix, until you remove the mirror. Each "
                                   "output keeps its own volume.";
    const wxString saveFirst = "This works through a Quick Workspace, which TotalMix FX then loads. Loading brings back "
                               "the whole mix saved in it, so first save your current setup to that Quick Workspace in "
                               "TotalMix FX.";
    auto* intro = new wxStaticText(this, wxID_ANY, what + "\n" + saveFirst);
    intro->Wrap(FromDIP(480));
    auto* grid = new wxFlexGridSizer(2, FromDIP(6), FromDIP(8));
    auto add = [&](const wxString& label, const wxString& name, const wxString& helpText) {
        grid->Add(new wxStaticText(this, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL);
        auto* c = new wxChoice(this, wxID_ANY);
        a11y::setName(c, name);
        help::set(c, name, helpText);
        grid->Add(c, 0);
        return c;
    };
    const int first = shown >= 0 && shown < static_cast<int>(names.size()) ? shown : 0;
    if (!remove) {
        from_ = add("Follow the mix &of:", "Follow the mix of", "The output whose mix is to be followed. It is not changed.");
        from_->Append(names);
        from_->SetSelection(first);
    }
    to_ = add(remove ? "&Output:" : "&On:", remove ? "Output" : "On",
              remove ? "The output that is to stop following another one."
                     : "The output that is to follow the first one. Its own mix is replaced.");
    to_->Append(names);
    to_->SetSelection(remove ? first : first == 0 && names.size() > 1 ? 1 : 0);
    slots_ = add("&Quick Workspace:", "Quick Workspace", saveFirst);
    for (const auto& s : slots) {
        slots_->Append(s.label);
        numbers_.push_back(s.number);
        if (s.number == slot) slots_->SetSelection(static_cast<int>(slots_->GetCount()) - 1);
    }
    if (slots_->GetSelection() == wxNOT_FOUND && !numbers_.empty()) slots_->SetSelection(0);
    a11y::setDescription(slots_, saveFirst);

    auto* buttons = CreateStdDialogButtonSizer(wxOK | wxCANCEL);
    if (auto* ok = FindWindow(wxID_OK)) {
        ok->SetLabel(remove ? "&Remove..." : "&Mirror...");
        ok->Bind(wxEVT_BUTTON, [this, title](wxCommandEvent& e) {
            if (from() == to()) {
                wxMessageBox("Both lists have the same output. Choose a different one in the On list.", title,
                             wxOK | wxICON_INFORMATION, this);
                to_->SetFocus();
                return;
            }
            e.Skip();
        });
    }
    help::set(this, title,
              what + "\n\n" + saveFirst + "\n\nTotalMix FX has no remote command for mirrors, so TotalMix Access changes the "
                                          "workspace file instead. You are asked to confirm before anything changes. To copy "
                                          "a mix once, without linking the outputs, use Mixer > Copy Submix.");
    help::enableF1(this);

    auto* main = new wxBoxSizer(wxVERTICAL);
    main->Add(intro, 0, wxALL, FromDIP(10));
    main->Add(grid, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    main->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(10));
    SetSizerAndFit(main);
    CentreOnParent();
    (from_ ? from_ : to_)->SetFocus();
}

int MirrorSubmixDialog::slot() const {
    const int i = slots_->GetSelection();
    return i == wxNOT_FOUND ? 0 : numbers_[static_cast<size_t>(i)];
}
