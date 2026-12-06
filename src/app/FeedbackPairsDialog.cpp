#include "FeedbackPairsDialog.h"

#include <algorithm>

#include "Accessibility.h"

namespace {
wxString pairText(const rme::feedback::FxPair& p) {
    return wxString::FromUTF8(p.send) + " submix, " + wxString::FromUTF8(p.ret) + " return";
}
}  // namespace

FeedbackPairsDialog::FeedbackPairsDialog(wxWindow* parent, const std::vector<rme::feedback::FxPair>& pairs,
                                         bool suggested, const std::vector<std::string>& submixes,
                                         const std::vector<std::string>& inputs)
    : wxDialog(parent, wxID_ANY, "Feedback Pairs", wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
      pairs_(pairs),
      submixes_(submixes),
      inputs_(inputs) {
    auto* top = new wxBoxSizer(wxVERTICAL);
    const int pad = FromDIP(6);
    wxString intro =
        "Each pair is an external effect: the submix that feeds it, and the Inputs channel it comes back on. "
        "TotalMix Access warns when a return is sent back into its own submix, or round a chain of effects.";
    if (suggested)
        intro += " The pairs below have the same name on both rows. Remove any that are not effects, add any that "
                 "are missing, then press OK.";
    auto* text = new wxStaticText(this, wxID_ANY, intro);
    text->Wrap(FromDIP(480));
    top->Add(text, 0, wxALL, pad);

    top->Add(new wxStaticText(this, wxID_ANY, "&Effect pairs:"), 0, wxLEFT | wxRIGHT | wxTOP, pad);
    list_ = new wxListBox(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(480, 160)));
    a11y::setName(list_, "Effect pairs");
    top->Add(list_, 1, wxEXPAND | wxALL, pad);
    remove_ = new wxButton(this, wxID_ANY, "&Remove Pair");
    top->Add(remove_, 0, wxLEFT | wxRIGHT | wxBOTTOM, pad);

    auto* add = new wxFlexGridSizer(2, pad, pad);
    add->AddGrowableCol(1);
    add->Add(new wxStaticText(this, wxID_ANY, "Send &submix:"), 0, wxALIGN_CENTER_VERTICAL);
    send_ = new wxChoice(this, wxID_ANY);
    for (const auto& s : submixes_) send_->Append(wxString::FromUTF8(s));
    a11y::setName(send_, "Send submix");
    add->Add(send_, 1, wxEXPAND);
    add->Add(new wxStaticText(this, wxID_ANY, "Re&turn input:"), 0, wxALIGN_CENTER_VERTICAL);
    ret_ = new wxChoice(this, wxID_ANY);
    for (const auto& i : inputs_) ret_->Append(wxString::FromUTF8(i));
    a11y::setName(ret_, "Return input");
    add->Add(ret_, 1, wxEXPAND);
    top->Add(add, 0, wxEXPAND | wxALL, pad);
    auto* addButton = new wxButton(this, wxID_ANY, "&Add Pair");
    top->Add(addButton, 0, wxLEFT | wxRIGHT | wxBOTTOM, pad);
    if (!submixes_.empty()) send_->SetSelection(0);
    if (!inputs_.empty()) ret_->SetSelection(0);

    top->Add(CreateSeparatedButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, pad);
    SetSizerAndFit(top);

    remove_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onRemove(); });
    addButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onAdd(); });
    list_->Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& e) {
        if (e.GetKeyCode() == WXK_DELETE && !e.HasAnyModifiers())
            onRemove();
        else
            e.Skip();
    });
    refreshList(pairs_.empty() ? -1 : 0);
    (pairs_.empty() ? static_cast<wxWindow*>(send_) : list_)->SetFocus();
}

void FeedbackPairsDialog::refreshList(int select) {
    list_->Clear();
    for (const auto& p : pairs_) list_->Append(pairText(p));
    if (pairs_.empty()) {
        list_->Append("No pairs");
        list_->SetSelection(0);
        list_->Enable(true);
        remove_->Enable(false);
        return;
    }
    remove_->Enable(true);
    if (select >= 0) list_->SetSelection(std::min(select, static_cast<int>(pairs_.size()) - 1));
}

void FeedbackPairsDialog::onAdd() {
    const int s = send_->GetSelection(), r = ret_->GetSelection();
    if (s == wxNOT_FOUND || r == wxNOT_FOUND) {
        wxMessageBox("Choose a send submix and a return input first. If the lists are empty, choose Mixer > Learn "
                     "Submix Names, then open this dialog again.",
                     "Feedback Pairs", wxOK | wxICON_INFORMATION, this);
        return;
    }
    const rme::feedback::FxPair p{submixes_[s], inputs_[r]};
    if (std::find(pairs_.begin(), pairs_.end(), p) != pairs_.end()) {
        wxMessageBox("That pair is already in the list.", "Feedback Pairs", wxOK | wxICON_INFORMATION, this);
        return;
    }
    pairs_.push_back(p);
    refreshList(static_cast<int>(pairs_.size()) - 1);
    a11y::announce(this, "Added " + pairText(p));
}

void FeedbackPairsDialog::onRemove() {
    const int i = list_->GetSelection();
    if (pairs_.empty() || i == wxNOT_FOUND || i >= static_cast<int>(pairs_.size())) return;
    const wxString gone = pairText(pairs_[i]);
    pairs_.erase(pairs_.begin() + i);
    refreshList(i);
    list_->SetFocus();
    a11y::announce(this, "Removed " + gone + (pairs_.empty() ? ". No pairs left" : ""));
}
