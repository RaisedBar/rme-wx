// Mixer > Check for Noise: the dialog that starts the check (threshold and listening time) and
// the dialog that shows its report as plain read-only text.
#pragma once

#include <wx/dialog.h>
#include <wx/spinctrl.h>
#include <wx/textctrl.h>

class NoiseCheckDialog : public wxDialog {
public:
    NoiseCheckDialog(wxWindow* parent, int thresholdDb, int listenSeconds);
    int thresholdDb() const { return threshold_->GetValue(); }
    int listenSeconds() const { return listen_->GetValue(); }

    static constexpr int kMinThresholdDb = -140;
    static constexpr int kMaxListenSeconds = 10;

private:
    wxSpinCtrl* threshold_ = nullptr;
    wxSpinCtrl* listen_ = nullptr;
};

class NoiseReportDialog : public wxDialog {
public:
    NoiseReportDialog(wxWindow* parent, const wxString& report, const wxString& title = "Noise Check Report");

private:
    wxTextCtrl* text_ = nullptr;
};
