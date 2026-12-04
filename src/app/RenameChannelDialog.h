// Mixer > Rename Channel (F2): asks for the channel's new name and the Quick Workspace that
// holds the current mix. The name is checked (length, characters) before the dialog closes.
#pragma once

#include <wx/choice.h>
#include <wx/dialog.h>
#include <wx/textctrl.h>

#include <vector>

class RenameChannelDialog : public wxDialog {
public:
    struct Slot {
        int number = 0;  // 1..30
        wxString label;  // "1: FeelTheNoize, saved 4 December 2026 at 13:34"
    };
    // 'channel' describes the channel ("Playbacks row, MA 41/42, channel 71"); 'slots' are the
    // Quick Workspaces that exist (at least one), 'slot' the one to select.
    RenameChannelDialog(wxWindow* parent, const wxString& channel, const wxString& currentName,
                        const std::vector<Slot>& slots, int slot);

    wxString newName() const { return name_->GetValue(); }
    int slot() const;

private:
    wxTextCtrl* name_ = nullptr;
    wxChoice* slots_ = nullptr;
    std::vector<int> numbers_;
};
