// Control surface settings: on / off and the surface's MIDI input and output. Each label (with an
// Alt mnemonic) directly precedes its control in the tab order.
#pragma once

#include <wx/wx.h>

#include <vector>

#include "SettingsStore.h"

class SurfaceSettingsDialog : public wxDialog {
public:
    SurfaceSettingsDialog(wxWindow* parent, const Settings& s);
    Settings result() const;

private:
    Settings base_;
    wxCheckBox* enabled_ = nullptr;
    wxChoice* input_ = nullptr;
    wxChoice* output_ = nullptr;
    std::vector<wxString> inputNames_, outputNames_;  // per choice item; empty = none
};
