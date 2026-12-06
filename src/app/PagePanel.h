// A TotalMix FX OSC page built from the parameter table: page 2 (channel settings), page 3
// (reverb, echo, snapshots, groups, recorder) or page 4 (Room EQ). Each group of the table
// is a static box (announced by screen readers as a grouping) with a 3-column grid:
// label, control, value.
//
// With a group given, the page holds only that group of the OSC page's table, without a group
// box: the notebook tab names it. Control Room and Global are built this way from page 1.
#pragma once

#include <wx/scrolwin.h>

#include <memory>
#include <string>
#include <vector>

#include "AppContext.h"
#include "BusSelector.h"
#include "ParamControls.h"

class PagePanel : public wxScrolledWindow {
public:
    PagePanel(wxWindow* parent, AppContext& ctx, int page, const std::string& onlyGroup = {});
    ~PagePanel() override;

    int page() const { return page_; }
    void takeFocus();
    // When the notebook shows this tab it focuses the page: go straight to the control takeFocus
    // picks, so the screen reader hears one focus change, not the first control's and then that.
    void SetFocus() override { takeFocus(); }
    // "AN 1: level left -12.0 dB, right -14.5 dB", or empty if the page has no levels.
    wxString levelSummary() const;
    // The channel shown on Channel Settings (empty until TotalMix FX has sent its name).
    wxString channelName() const;
    BusSelector* busSelector() const { return bus_.get(); }

private:
    AppContext& ctx_;
    int page_;
    std::unique_ptr<BusSelector> bus_;
    std::vector<std::unique_ptr<ParamControl>> controls_;
};
