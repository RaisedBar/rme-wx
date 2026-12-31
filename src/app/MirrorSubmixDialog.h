// Mixer > Mirror Submix and Remove Mirror: asks for the outputs and the Quick Workspace that holds
// the current mix.
#pragma once

#include "RenameChannelDialog.h"  // first: wxWidgets has to come before the standard headers

#include <vector>

class MirrorSubmixDialog : public wxDialog {
public:
    // 'names' are the submixes; 'shown' is the one to offer first (-1: the first). 'remove': only
    // asks which output is to stop mirroring.
    MirrorSubmixDialog(wxWindow* parent, bool remove, const wxArrayString& names, int shown,
                       const std::vector<RenameChannelDialog::Slot>& slots, int slot);
    int from() const { return from_ ? from_->GetSelection() : -1; }
    int to() const { return to_->GetSelection(); }
    int slot() const;

private:
    wxChoice* from_ = nullptr;
    wxChoice* to_ = nullptr;
    wxChoice* slots_ = nullptr;
    std::vector<int> numbers_;
};
