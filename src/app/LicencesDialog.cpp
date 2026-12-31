#include "LicencesDialog.h"

#include <wx/button.h>
#include <wx/dialog.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>

#ifdef __WXMSW__
#include <windows.h>
#endif

#include "Accessibility.h"
#include "ContextHelp.h"

namespace {
// third_party/LICENCES.txt, a resource of the program (TotalMixAccess.rc).
wxString licences() {
#ifdef __WXMSW__
    HRSRC found = FindResourceW(nullptr, L"LICENCES", RT_RCDATA);
    HGLOBAL data = found ? LoadResource(nullptr, found) : nullptr;
    if (const void* bytes = data ? LockResource(data) : nullptr)
        return wxString::FromUTF8(static_cast<const char*>(bytes), SizeofResource(nullptr, found));
#endif
    return {};
}
}  // namespace

void showLicences(wxWindow* parent) {
    const wxString text = licences();
    if (text.empty()) {
        wxMessageBox("The licences could not be read from the program file. They are also in LICENCES.txt, in the zip that "
                     "TotalMix Access came in.",
                     "Licences", wxOK | wxICON_ERROR, parent);
        return;
    }
    wxDialog dlg(parent, wxID_ANY, "Licences", wxDefaultPosition, wxDefaultSize,
                 wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    auto* box = new wxTextCtrl(&dlg, wxID_ANY, text, wxDefaultPosition, dlg.FromDIP(wxSize(640, 420)),
                               wxTE_MULTILINE | wxTE_READONLY);
    a11y::setName(box, "Licences");
    help::set(box, "Licences",
              "The licences of TotalMix Access and of the programs by others that are inside it. The list of them comes first. "
              "Read it with the arrow keys; Escape closes it.");
    help::enableF1(&dlg);
    auto* main = new wxBoxSizer(wxVERTICAL);
    main->Add(box, 1, wxEXPAND | wxALL, dlg.FromDIP(10));
    auto* close = new wxButton(&dlg, wxID_CANCEL, "Close");
    main->Add(close, 0, wxALIGN_RIGHT | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(10));
    dlg.SetSizerAndFit(main);
    dlg.CentreOnParent();
    box->SetInsertionPoint(0);
    box->SetFocus();
    dlg.ShowModal();
}
