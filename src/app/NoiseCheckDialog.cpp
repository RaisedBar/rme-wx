#include "NoiseCheckDialog.h"

#include <wx/button.h>
#include <wx/clipbrd.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include "Accessibility.h"

NoiseCheckDialog::NoiseCheckDialog(wxWindow* parent, int thresholdDb, int listenSeconds)
    : wxDialog(parent, wxID_ANY, "Check for Noise") {
    auto* intro = new wxStaticText(
        this, wxID_ANY,
        "Stop all playback and wait a few seconds before you start.\n"
        "The check shows every bank of the Inputs, Playbacks and Outputs rows in TotalMix FX in turn,\n"
        "listens to the level meters, and then lists the channels that are louder than the level below.\n"
        "Only the row and bank change while it runs; they are put back at the end.\n"
        "Switching to another page in TotalMix Access cancels the check.");

    auto* grid = new wxFlexGridSizer(2, FromDIP(6), FromDIP(8));
    wxWindow* prev = intro;
    auto add = [&](const wxString& label, wxSpinCtrl* ctrl, const wxString& help) {
        auto* st = new wxStaticText(this, wxID_ANY, label);
        grid->Add(st, 0, wxALIGN_CENTER_VERTICAL);
        grid->Add(ctrl, 0);
        st->MoveAfterInTabOrder(prev);
        ctrl->MoveAfterInTabOrder(st);
        prev = ctrl;
        a11y::setName(ctrl, wxControl::RemoveMnemonics(label).BeforeLast(':'));
        a11y::setDescription(ctrl, help);
    };
    threshold_ = new wxSpinCtrl(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS,
                                kMinThresholdDb, 0, thresholdDb);
    add("&Report channels louder than (dB):", threshold_,
        "For example -80. Channels whose level meter goes above this while nothing plays are listed as noisy.");
    listen_ = new wxSpinCtrl(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 1,
                             kMaxListenSeconds, listenSeconds);
    add("&Listen to each bank for (seconds):", listen_,
        "Longer catches noise that comes and goes, such as clicks or hum that varies. The whole check takes about "
        "this long for each bank of each row.");

    auto* buttons = CreateStdDialogButtonSizer(wxOK | wxCANCEL);
    if (auto* ok = FindWindow(wxID_OK)) ok->SetLabel("&Start");

    auto* main = new wxBoxSizer(wxVERTICAL);
    main->Add(intro, 0, wxALL, FromDIP(10));
    main->Add(grid, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    main->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(10));
    SetSizerAndFit(main);
    CentreOnParent();
    threshold_->SetFocus();
}

NoiseReportDialog::NoiseReportDialog(wxWindow* parent, const wxString& report, const wxString& title)
    : wxDialog(parent, wxID_ANY, title, wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER) {
    auto* label = new wxStaticText(this, wxID_ANY, "&Report:");
    text_ = new wxTextCtrl(this, wxID_ANY, report, wxDefaultPosition, FromDIP(wxSize(560, 360)),
                           wxTE_MULTILINE | wxTE_READONLY | wxTE_RICH2);
    a11y::setName(text_, "Report");

    auto* copy = new wxButton(this, wxID_ANY, "&Copy to Clipboard");
    copy->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (wxTheClipboard->Open()) {
            wxTheClipboard->SetData(new wxTextDataObject(text_->GetValue()));
            wxTheClipboard->Close();
            a11y::announce(this, "Report copied");
        } else {
            a11y::announce(this, "Could not open the clipboard. Select the report text and press Ctrl+C instead.");
        }
    });
    auto* close = new wxButton(this, wxID_CLOSE, "Close");
    close->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CLOSE); });
    SetEscapeId(wxID_CLOSE);
    SetAffirmativeId(wxID_CLOSE);

    auto* row = new wxBoxSizer(wxHORIZONTAL);
    row->Add(copy, 0, wxRIGHT, FromDIP(8));
    row->AddStretchSpacer();
    row->Add(close, 0);

    auto* main = new wxBoxSizer(wxVERTICAL);
    main->Add(label, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
    main->Add(text_, 1, wxEXPAND | wxALL, FromDIP(10));
    main->Add(row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    SetSizerAndFit(main);
    CentreOnParent();
    text_->SetFocus();
    text_->SetInsertionPoint(0);
}
