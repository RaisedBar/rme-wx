// Mixer > Check for Clipping: the dialog that starts the check. Mixer > Find Distortion: the dialog
// that starts the test (which effect returns, how long each step) and the one where the user marks
// the steps in which the distortion stopped. Reports are shown in a NoiseReportDialog.
#pragma once

#include <wx/checkbox.h>
#include <wx/dialog.h>
#include <wx/spinctrl.h>

#include <vector>

class ClipCheckDialog : public wxDialog {
public:
    ClipCheckDialog(wxWindow* parent, int listenSeconds);
    int listenSeconds() const { return listen_->GetValue(); }

    static constexpr int kMaxListenSeconds = 30;

private:
    wxSpinCtrl* listen_ = nullptr;
};

class DistortionTestDialog : public wxDialog {
public:
    // 'returns': the effect returns (Inputs strips) from Feedback Pairs, all ticked to start with.
    DistortionTestDialog(wxWindow* parent, const std::vector<wxString>& returns, int stepSeconds);
    std::vector<wxString> chosen() const;
    int stepSeconds() const { return step_->GetValue(); }

    static constexpr int kMinStepSeconds = 5;
    static constexpr int kMaxStepSeconds = 60;

private:
    void onOk();
    std::vector<wxCheckBox*> boxes_;
    std::vector<wxString> names_;  // the returns, as the boxes' labels escape '&'
    wxSpinCtrl* step_ = nullptr;
};

class DistortionResultDialog : public wxDialog {
public:
    DistortionResultDialog(wxWindow* parent, size_t steps);
    // One entry per step: true if the user ticked it (the distortion stopped or was much less).
    std::vector<bool> clean() const;

private:
    std::vector<wxCheckBox*> boxes_;
};
