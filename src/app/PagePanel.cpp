#include "PagePanel.h"

#include <wx/wrapsizer.h>

#include "Accessibility.h"

PagePanel::PagePanel(wxWindow* parent, AppContext& ctx, int page, const std::string& onlyGroup)
    : wxScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxTAB_TRAVERSAL),
      ctx_(ctx),
      page_(page) {
    SetScrollRate(0, FromDIP(12));
    auto* wrap = new wxWrapSizer(wxHORIZONTAL);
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

    // Channel Settings and Room EQ are about one channel: their controls' names start with the
    // channel name ("AN 1 Volume"), except in the Channel box, whose name field shows it.
    if (page == 2 || page == 4) {
        ParamControl* nameField = nullptr;
        for (const auto& c : controls_)
            if (c->def().name == "trackname") nameField = c.get();
        if (nameField)
            nameField->onTextChanged = [this](const wxString& name) {
                for (const auto& c : controls_)
                    if (c->def().group != "Channel") c->setAccessiblePrefix(name);
            };
    }
}

PagePanel::~PagePanel() = default;

void PagePanel::takeFocus() {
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
