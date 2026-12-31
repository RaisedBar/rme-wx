// One TotalMix FX parameter shown as a native control: check box (toggles), push button
// (triggers), toggle button (snapshots), slider (faders, linear and frequency values), spin
// control (direct values), read-only text (names, states) or static text (level meters).
//
// Accessibility:
// - The accessible name is the parameter label (on Channel Settings, after the channel name). In mixer strips the channel name is not part
//   of it: the strip's group box gives it, and screen readers already say that, so it would be
//   said twice. Announced changes do start with the channel name (setNamePrefix), because
//   they can come from any strip.
// - A slider's accessible value is the displayed text ("-5.5 dB", "L20", "Bell"), not the
//   slider position. The text is computed locally where the scale is known and replaced by
//   TotalMix FX's own display string ("Val") when it arrives.
// - On Windows, volumes and pan are lists of values instead (ValueList).
// - Changes received from TotalMix FX are announced (debounced), unless they are the echo of
//   our own change or part of a page refresh. After our own change of a value whose scale is
//   only known to TotalMix FX (e.g. compressor ratio), its display string is announced.
#pragma once

#include <wx/wx.h>
#include <wx/spinctrl.h>
#include <wx/tglbtn.h>
#include <wx/timer.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "AppContext.h"
#include "Params.h"
#include "ValueScale.h"

class ValueList;

class ParamControl {
public:
    // 'address' defaults to def.address(). 'vertical' makes sliders vertical (faders).
    ParamControl(wxWindow* parent, AppContext& ctx, rme::ParamDef def, std::string address = {}, bool vertical = false);
    ~ParamControl();
    ParamControl(const ParamControl&) = delete;
    ParamControl& operator=(const ParamControl&) = delete;

    // Three cells (label, control, value) for a 3-column wxFlexGridSizer.
    void addToGrid(wxSizer* grid);
    // Label, control and value stacked vertically (mixer strips).
    void addToColumn(wxSizer* column);

    const rme::ParamDef& def() const { return def_; }
    const std::string& address() const { return address_; }
    wxWindow* control() const { return ctrl_; }
    bool owns(const wxWindow* w) const;

    // Put in front of the name in announced changes ("AN 1 Mute on"), not in the accessible name.
    void setNamePrefix(const wxString& prefix);
    // Put in front of the accessible name: the channel name on Channel Settings ("AN 1 Volume"),
    // where every control is about the one channel shown.
    void setAccessiblePrefix(const wxString& prefix);
    // Called when a text control shows new text from TotalMix FX (e.g. the channel name).
    std::function<void(const wxString&)> onTextChanged;
    wxString announcedName() const;
    wxString displayText() const;
    void show(bool show);
    // Forget values received so far (e.g. the bank moved on to other channels).
    void clear();

private:
    void onValue(float v);
    void onText(const std::string& t);
    void onLocalSlider();
    void send(float v);
    // True, after putting the control back, if the app refuses changes now (AppContext::refuseChange).
    bool refused();
    int positionFromValue(float v) const;
    int position() const;  // of the slider or the list
    void setPositionQuietly(int pos);
    bool ranged() const { return slider_ || list_; }
    void configureList();
    // Compares the list with what TotalMix FX sent, once it has stopped sending, and corrects the list.
    void settle();
    void setSliderQuietly(int pos);  // a move from TotalMix FX: no value change event
    int defaultPosition() const;  // for Ctrl+Delete; -1 if not known
    bool onSliderKey(const wxKeyEvent& e);  // true if it handled the key
    float valueFromPosition(int pos) const;
    wxString positionText(int pos) const;
    wxString localText(int pos = -1) const;  // for the slider position given, or the current one
    wxString valDisplay() const;
    void updateReadout();
    bool echoing() const;
    bool localScaleExact() const;
    bool mayAnnounce() const;
    bool isSlider() const;

    AppContext& ctx_;
    rme::ParamDef def_;
    std::string address_;
    wxString prefix_;
    wxString a11yPrefix_;

    wxStaticText* label_ = nullptr;   // may be null (check boxes, buttons)
    wxWindow* spacer_ = nullptr;      // empty first grid cell for check boxes / buttons
    wxWindow* ctrl_ = nullptr;
    wxStaticText* readout_ = nullptr; // visible value text (sliders, spin controls, levels)
    wxWindow* spacer2_ = nullptr;     // empty third grid cell
    wxSlider* slider_ = nullptr;
    ValueList* list_ = nullptr;       // Windows: instead of a slider
    wxCheckBox* check_ = nullptr;
    wxToggleButton* toggle_ = nullptr;
    wxSpinCtrl* spin_ = nullptr;
    wxTextCtrl* text_ = nullptr;

    int steps_ = 1;                 // positions of the slider or list: 0 to steps_
    rme::scale::ValueRange range_;  // Lin values; not known() if the scale is unknown
    rme::scale::FreqRange freq_;
    rme::scale::GainLearner gain_;
    bool verified_ = false;         // range_ has agreed with TotalMix FX
    bool received_ = false;         // value_ is from TotalMix FX, not our own change
    bool localPending_ = false;     // our own change, not compared with TotalMix FX's answer yet
    wxTimer settleTimer_;

    float value_ = 0.0f;
    bool haveValue_ = false;
    wxString valText_;        // TotalMix display string
    bool valFresh_ = false;   // valText_ belongs to the current value
    int valPos_ = -1;         // slider position when valText_ arrived
    // Lets the slider's accessible value callback tell whether this object still exists: the
    // slider window can outlive it.
    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
    bool remoteAnnounced_ = false;  // a remote change was announced; its Val should replace it
    int64_t localMs_ = -100000;
    int64_t readoutMs_ = 0;
};
