// OSC page 1, laid out like the TotalMix FX mixer window: the row selector and bank
// navigation at the top, a bank of channel strips from left to right, and the Control Room
// section on the right.
//
// Each strip is a static box named after the channel. Top to bottom: gain and 48V (Inputs
// row only), pan, mute, solo (Inputs and Playbacks), cue (Outputs), select, the fader, the
// level and a Settings button (TotalMix's wrench), which opens the channel in the Channel
// Settings tab. Controls TotalMix FX does not support on the current row are hidden.
// Because every strip has the same controls, their accessible names start with the channel
// name ("AN 1 Volume").
#pragma once

#include <wx/scrolwin.h>
#include <wx/spinctrl.h>
#include <wx/weakref.h>
#include <wx/wx.h>

#include <functional>
#include <memory>
#include <vector>

#include "AppContext.h"
#include "BusSelector.h"
#include "ParamControls.h"

class MixerPanel : public wxPanel {
public:
    MixerPanel(wxWindow* parent, AppContext& ctx, int bankSize);
    ~MixerPanel() override;

    void setBankSize(int bankSize);
    int bankSize() const { return static_cast<int>(strips_.size()); }
    void selectRow(int row);
    int row() const { return bus_->row(); }
    // The control that had the focus when the tab was left (rememberFocus), else the first
    // channel's Volume.
    void takeFocus();
    // Call before another tab is shown, so that coming back returns to the same control; or with
    // the control the focus should go to when the tab is next shown.
    void rememberFocus(wxWindow* w = nullptr);
    wxWindow* submixControl() const;
    // The first control of strip 'n' (1-based) in tab order, or nullptr if the bank has no such strip.
    wxWindow* stripControl(int n) const;
    // Opens the strip that has the focus in Channel Settings (onOpenSettings). False if the focus
    // is not in a strip.
    bool openFocusedSettings();
    // When the notebook shows this tab it focuses the page: go straight to the control takeFocus
    // picks, so the screen reader hears one focus change, not the first control's and then that.
    void SetFocus() override { takeFocus(); }
    // Focus the Submix list.
    const wxString& submixShown() const { return submixName_; }
    void focusSubmix();
    // Focus the first control of strip 'n' (1-based) in tab order. False if the bank has no such strip.
    bool focusStrip(int n);
    // The name strip 'n' (1-based) is shown with: the channel name, else "Channel n".
    wxString stripDisplayName(int n) const;
    // Whether 'w' is in strip 'n' (1-based).
    bool stripHolds(int n, const wxWindow* w) const;
    // Channel names of the strips in the bank shown (empty where TotalMix sent none).
    std::vector<wxString> stripNames() const;
    // Level of the strip that contains 'focus' (empty if the focus is not in a strip).
    wxString levelSummary(const wxWindow* focus) const;
    // The channel name of the strip that contains 'focus'. 'inStrip' is false if the focus is not
    // in a strip; the name is empty if TotalMix FX sent none for it.
    wxString stripNameAt(const wxWindow* focus, bool& inStrip) const;
    // The submixes TotalMix FX has: (the /setSubmix value, the name), in TotalMix's order.
    // Until this is called, the Submix list offers bare numbers.
    void setSubmixes(const std::vector<std::pair<int, wxString>>& submixes);
    // The highest channel number known to exist on each row (Inputs, Playbacks, Outputs); 0 if
    // not known. Bank start offers only these: a higher one can crash TotalMix FX.
    void setChannelLimits(const int (&limits)[3]);

    // The Settings button of strip 'strip' (0-based offset in the bank) was pressed.
    std::function<void(int strip, const wxString& name)> onOpenSettings;

private:
    wxWeakRef<wxWindow> lastFocus_;
    struct Strip {
        int n = 0;  // 1-based
        wxPanel* panel = nullptr;  // holds the strip; destroying it removes everything
        wxStaticBoxSizer* box = nullptr;
        wxString name;
        std::vector<std::unique_ptr<ParamControl>> controls;
        std::vector<int> masks;
        wxButton* settings = nullptr;
        std::string nameAddress;
    };

    void buildStrips(int count);
    void destroyStrips();
    void applyRow();
    void setStripName(Strip& s, const std::string& text);
    wxString displayName(const Strip& s) const;
    void announceBank();
    void fillSubmixList();
    void applyChannelLimit();
    void onSubmixName(const std::string& text);
    // Says the strip's name when the focus moves into a different strip (a11y::groupEntered).
    void onChildFocus(wxChildFocusEvent& e);
    int focusedStrip_ = 0;  // 1-based strip the focus was last in, 0 if none

    AppContext& ctx_;
    std::unique_ptr<BusSelector> bus_;
    std::vector<std::unique_ptr<ParamControl>> fixed_;  // navigation, Control Room, Global
    wxScrolledWindow* stripsWin_ = nullptr;
    wxBoxSizer* stripsSizer_ = nullptr;
    std::vector<std::unique_ptr<Strip>> strips_;
    // Submix list: item i selects /setSubmix submixValues_[i].
    wxChoice* submix_ = nullptr;
    std::vector<int> submixValues_;
    std::vector<wxString> submixNames_;  // empty where not known yet
    wxString submixName_;                // the name TotalMix FX last sent
    int pendingSubmix_ = -1;             // item chosen here, until TotalMix FX answers
    wxSpinCtrl* bankStart_ = nullptr;
    int channelLimits_[3] = {};
};
