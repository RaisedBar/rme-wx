// TotalMix > Control Surfaces: SurfacesDialog lists the surfaces, with Add, Edit and Remove.
// SurfaceSettingsDialog edits one: its name, on / off, the kind of surface, and its MIDI ports (a
// BeatStep Pro has a pads input and no output). Each label (with an Alt mnemonic) directly precedes
// its control in the tab order.
#pragma once

#include <wx/wx.h>

#include <vector>

#include "SettingsStore.h"

class SurfaceSettingsDialog : public wxDialog {
public:
    // otherNames: the other surfaces' names, which this one must not repeat.
    SurfaceSettingsDialog(wxWindow* parent, const wxString& title, const SurfaceSettings& s,
                          std::vector<wxString> otherNames);
    SurfaceSettings result() const;

private:
    bool beatStepPro() const;
    void onModel();  // enables the ports the surface uses and says how to set it up
    void onOk(wxCommandEvent& e);

    std::vector<wxString> otherNames_;
    wxTextCtrl* name_ = nullptr;
    wxCheckBox* enabled_ = nullptr;
    wxChoice* model_ = nullptr;
    wxChoice* input_ = nullptr;
    wxChoice* output_ = nullptr;
    wxChoice* pads_ = nullptr;
    wxStaticText* note_ = nullptr;
    std::vector<wxString> inputNames_, outputNames_, padNames_;  // per choice item; empty = none
};

class SurfacesDialog : public wxDialog {
public:
    SurfacesDialog(wxWindow* parent, std::vector<SurfaceSettings> surfaces);
    const std::vector<SurfaceSettings>& result() const { return surfaces_; }

    // "Desk: Mackie Control, input MCU2DAW, output DAW2MCU" (", off" when not used).
    static wxString describe(const SurfaceSettings& s);

private:
    void fill(int select);
    void add();
    void editSelected();
    void removeSelected();
    std::vector<wxString> namesExcept(int index) const;

    std::vector<SurfaceSettings> surfaces_;
    wxListBox* list_ = nullptr;
    wxButton* edit_ = nullptr;
    wxButton* remove_ = nullptr;
};
