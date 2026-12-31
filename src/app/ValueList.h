// A value as a list of texts, used on Windows instead of a slider for volumes ("+6.0 dB" ... "-64.5 dB", "-∞ dB", loudest
// first, so that Up is louder) and pan ("L100" ... "Center" ... "R100", so that Left moves left). JAWS reads a Windows
// slider as a percentage of its range unless it is given a settings file; it reads a list as the text in it. Positions are
// those of the slider this replaces.
//
// The list has every 'step'th position. One between those, set in TotalMix FX, is added for as long as it is needed.
// Keys: the list's own (the arrows, Home, End, F4), Page Up / Page Down for larger steps, and Ctrl+Delete for the default.
// Typing does not choose a value: in a live mix, the first character of "-20" would jump to another, perhaps much louder,
// level.
#pragma once

#include <wx/choice.h>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <utility>
#include <vector>

#include "Accessibility.h"

class ValueList : public wxChoice {
public:
    struct Range {
        int max = 0;          // positions are 0 to max
        int step = 1;         // between list items
        int page = 1;         // Page Up / Page Down
        int reset = -1;       // the default, for Ctrl+Delete; -1 if not known
        bool highFirst = false;
    };
    using Text = std::function<wxString(int)>;

    // 'changed' is called when the user chooses a value, not by setPosition().
    ValueList(wxWindow* parent, const Range& range, Text text, int position, std::function<void()> changed)
        : wxChoice(parent, wxID_ANY, wxDefaultPosition, parent->FromDIP(wxSize(90, -1))), range_(range),
          text_(std::move(text)), changed_(std::move(changed)) {
        wxArrayString items;
        for (int p = 0; p <= range_.max; p += range_.step) positions_.push_back(p);
        if (range_.highFirst) std::reverse(positions_.begin(), positions_.end());
        for (int p : positions_) items.Add(text_(p));
        Set(items);
        setPosition(position);
        Bind(wxEVT_CHOICE, [this](wxCommandEvent& e) {
            if (e.GetSelection() != wxNOT_FOUND) choose(e.GetSelection());
        });
        Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& e) {
            const int key = e.GetKeyCode();
            if ((key == WXK_DELETE || key == WXK_NUMPAD_DELETE) && e.GetModifiers() == wxMOD_CONTROL) {
                if (range_.reset >= 0)
                    jump(range_.reset);
                else
                    a11y::announce(this, "No default is known for this setting");
                return;
            }
            const bool up = key == WXK_PAGEUP || key == WXK_NUMPAD_PAGEUP;
            const bool down = key == WXK_PAGEDOWN || key == WXK_NUMPAD_PAGEDOWN;
            if ((up || down) && !e.HasAnyModifiers())
                jump(position_ + (up == range_.highFirst ? range_.page : -range_.page));
            else
                e.Skip();
        });
        Bind(wxEVT_CHAR, [](wxKeyEvent& e) {
            const wxChar c = e.GetUnicodeKey();
            if (c == WXK_NONE || c < WXK_SPACE || e.HasAnyModifiers()) e.Skip();
        });
    }

    int position() const { return position_; }

    void setPosition(int position) {
        position = std::clamp(position, 0, range_.max);
        if (position == position_) return;
        position_ = position;
        const int old = extra_;
        extra_ = wxNOT_FOUND;
        int item = find(position);
        if (positions_[static_cast<size_t>(item)] != position) {
            positions_.insert(positions_.begin() + item, position);
            Insert(text_(position), static_cast<unsigned>(item));
            extra_ = item;
        }
        SetSelection(item);
        // After the new value is chosen, so that the list is never without one.
        if (old != wxNOT_FOUND) {
            const int at = extra_ != wxNOT_FOUND && extra_ <= old ? old + 1 : old;
            positions_.erase(positions_.begin() + at);
            Delete(static_cast<unsigned>(at));
            if (extra_ > at) --extra_;
            SetSelection(find(position));
        }
    }

private:
    // The item with this position, or the first one after its place.
    int find(int position) const {
        const auto it = std::lower_bound(positions_.begin(), positions_.end(), position,
                                         [this](int a, int b) { return range_.highFirst ? a > b : a < b; });
        return static_cast<int>(std::min<std::ptrdiff_t>(it - positions_.begin(), std::ssize(positions_) - 1));
    }
    void choose(int item) {
        position_ = positions_[static_cast<size_t>(item)];
        changed_();
    }
    void jump(int position) {
        const int before = position_;
        setPosition(position);
        const int wanted = position_;
        if (wanted != before) changed_();
        // Screen readers read the new value after the arrow keys, but not after a change made by the program. If the
        // change was refused, the reason is said instead.
        if (position_ == wanted) a11y::announce(this, GetStringSelection());
    }

    Range range_;
    Text text_;
    std::function<void()> changed_;
    std::vector<int> positions_;  // of each item
    int position_ = -1;
    int extra_ = wxNOT_FOUND;  // the item for a position between the steps
};
