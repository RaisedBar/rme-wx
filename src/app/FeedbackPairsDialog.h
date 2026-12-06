// Mixer > Feedback Pairs: which submix feeds each external effect and which Inputs channel it
// comes back on. The feedback check (FeedbackCheck.h) warns about returns sent back into a send.
#pragma once

#include <wx/wx.h>

#include <string>
#include <vector>

#include "FeedbackCheck.h"

class FeedbackPairsDialog : public wxDialog {
public:
    // 'pairs' to start with; 'suggested' says they were matched by name and not yet confirmed.
    // 'submixes' and 'inputs' are the names to choose from when adding a pair.
    FeedbackPairsDialog(wxWindow* parent, const std::vector<rme::feedback::FxPair>& pairs, bool suggested,
                        const std::vector<std::string>& submixes, const std::vector<std::string>& inputs);

    const std::vector<rme::feedback::FxPair>& pairs() const { return pairs_; }

private:
    void refreshList(int select);
    void onAdd();
    void onRemove();

    std::vector<rme::feedback::FxPair> pairs_;
    std::vector<std::string> submixes_, inputs_;
    wxListBox* list_ = nullptr;
    wxButton* remove_ = nullptr;
    wxChoice* send_ = nullptr;
    wxChoice* ret_ = nullptr;
};
