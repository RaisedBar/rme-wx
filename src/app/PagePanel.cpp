#include "PagePanel.h"
#include "ContextHelp.h"

#include <wx/wrapsizer.h>

#include "Accessibility.h"

#include <algorithm>

namespace {

// wxWrapSizer reports a minimum height for one row only, and a scrolled window asks for it without
// saying the width. So the page's scrolled height was too small, the last row of groups was
// squeezed to nothing, and its group boxes no longer surrounded their controls: JAWS then could not
// say which group a control was in (Dynamics and Auto Level on Channel Settings). This sizer wraps
// the items into rows for the window's current width, the way wxWrapSizer does, and adds up the rows.
class FittingWrapSizer : public wxWrapSizer {
public:
    using wxWrapSizer::wxWrapSizer;
    wxSize CalcMin() override {
        wxSize min = wxWrapSizer::CalcMin();
        const int width = m_containingWindow ? m_containingWindow->GetClientSize().x : 0;
        if (width > 0) min.y = std::max(min.y, wrappedHeight(width));
        return min;
    }

private:
    int wrappedHeight(int width) const {
        int total = 0, rowWidth = 0, rowHeight = 0;
        for (wxSizerItem* item : m_children) {
            if (!item->IsShown()) continue;
            const wxSize m = item->GetMinSizeWithBorder();
            if (rowWidth > 0 && rowWidth + m.x > width) {
                total += rowHeight;
                rowWidth = rowHeight = 0;
            }
            rowWidth += m.x;
            rowHeight = std::max(rowHeight, m.y);
        }
        return total + rowHeight;
    }
};

}  // namespace

PagePanel::PagePanel(wxWindow* parent, AppContext& ctx, int page, const std::string& onlyGroup)
    : wxScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxTAB_TRAVERSAL),
      ctx_(ctx),
      page_(page) {
    SetScrollRate(0, FromDIP(12));
    auto* wrap = new FittingWrapSizer(wxHORIZONTAL);
    const auto params = rme::paramsForPage(page);
    for (const std::string& group : rme::groupsForPage(page)) {
        if (!onlyGroup.empty() && group != onlyGroup) continue;
        if (group == "Row") {
            bus_ = std::make_unique<BusSelector>(this, ctx_, page);
            wrap->Add(bus_->sizer(), 0, wxALL, FromDIP(4));
            continue;
        }
        // Channel Settings' Fader and Settings groups have no group box: their names say nothing
        // useful, and screen readers would say them before every control moved into. A plain
        // heading shows the group on screen instead.
        const bool unboxed = page == 2 && (group == "Fader" || group == "Settings");
        wxSizer* box = nullptr;
        wxWindow* sb = this;
        if (!onlyGroup.empty()) {
            box = new wxBoxSizer(wxVERTICAL);
        } else if (unboxed) {
            box = new wxBoxSizer(wxVERTICAL);
            auto* heading = new wxStaticText(this, wxID_ANY, wxString::FromUTF8(group));
            heading->SetFont(heading->GetFont().Bold());
            box->Add(heading, 0, wxLEFT | wxTOP, FromDIP(4));
        } else {
            auto* boxed = new wxStaticBoxSizer(wxVERTICAL, this, wxString::FromUTF8(group));
            sb = boxed->GetStaticBox();
            box = boxed;
            if (const wxString text = help::groupText(page, group); !text.empty())
                help::set(sb, wxString::FromUTF8(group), text);
        }
        auto* grid = new wxFlexGridSizer(3, 0, 0);
        grid->AddGrowableCol(1);
        for (const rme::ParamDef* d : params) {
            if (d->group != group) continue;
            controls_.push_back(std::make_unique<ParamControl>(sb, ctx_, *d));
            controls_.back()->addToGrid(grid);
        }
        box->Add(grid, 1, wxEXPAND | wxALL, FromDIP(2));
        wrap->Add(box, 0, wxALL, FromDIP(4));
    }
    SetSizer(wrap);
    FitInside();
    // F1 on any control of the tab ends with a description of the tab.
    const int tab = onlyGroup == "Control Room" ? 5 : onlyGroup == "Global" ? 6 : page;
    static const char* const tabNames[] = {"", "Mixer", "Channel Settings", "FX and Snapshots", "Room EQ",
                                           "Control Room", "Global"};
    if (tab >= 1 && tab <= 6) help::set(this, wxString(tabNames[tab]) + " tab", help::tabText(tab));

    // Channel Settings and Room EQ are about one channel. Its name is said with the tab's name when
    // the tab is shown (MainFrame::showPage) and when it changes, not with every control.
}

PagePanel::~PagePanel() = default;

void PagePanel::takeFocus() {
    // Channel Settings starts on the channel's Volume.
    if (page_ == 2)
        for (const auto& c : controls_)
            if (c->def().name == "volume" && c->control()->IsShown() && c->control()->IsEnabled()) {
                c->control()->SetFocus();
                return;
            }
    if (bus_) {
        bus_->focusWindow()->SetFocus();
        return;
    }
    for (const auto& c : controls_)
        if (c->control()->AcceptsFocus()) {
            c->control()->SetFocus();
            return;
        }
}

wxString PagePanel::channelName() const {
    for (const auto& c : controls_)
        if (c->def().name == "trackname") return c->displayText();
    return {};
}

wxString PagePanel::levelSummary() const {
    wxString name, left, right;
    for (const auto& c : controls_) {
        if (c->def().name == "trackname") name = c->displayText();
        if (c->def().name == "levelLeft") left = c->displayText();
        if (c->def().name == "levelRight") right = c->displayText();
    }
    if (left.empty()) return {};
    wxString s = (name.empty() ? wxString("Channel") : name) + ": level left " + left;
    if (!right.empty()) s += ", right " + right;
    return s;
}
