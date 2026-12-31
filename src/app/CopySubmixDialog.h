// Mixer > Copy Submix: asks which submix to copy and which one to replace.
#pragma once

#include <wx/choice.h>
#include <wx/dialog.h>

class CopySubmixDialog : public wxDialog {
public:
    // 'names' are the submixes; 'shown' is the one to offer as the source (-1: the first).
    CopySubmixDialog(wxWindow* parent, const wxArrayString& names, int shown);
    int from() const { return from_->GetSelection(); }
    int to() const { return to_->GetSelection(); }

private:
    wxChoice* from_ = nullptr;
    wxChoice* to_ = nullptr;
};
