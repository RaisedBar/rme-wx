// Accessibility helpers for platforms without a specific implementation (e.g. GTK).
// Not yet implemented beyond tooltips: a GTK version would set ATK accessible names on the
// native widgets. Only Windows and macOS are supported targets.
#include "Accessibility.h"

#include <wx/tooltip.h>

namespace a11y {

void setName(wxWindow* w, const wxString& name) {
    if (w && w->GetToolTipText().empty()) w->SetToolTip(name);
}

void setDescription(wxWindow*, const wxString&) {}

void setValue(wxWindow*, const wxString&) {}

void setValueSource(wxWindow*, std::function<wxString()>) {}

bool prefixNextFocus(const wxString&, int) { return false; }
void prefixGroupEntered(wxWindow*) {}
void groupEntered(wxWindow*, const wxString&) {}
void setGroupLabel(wxWindow* group, const wxString& label) {
    if (group && group->GetLabel() != label) group->SetLabel(label);
}

wxString spokenText(wxWindow* w) { return w ? wxControl::RemoveMnemonics(w->GetLabel()) : wxString(); }

void setGraphic(wxWindow* w, const wxString& name, const wxString& value) {
    if (w) w->SetToolTip(name + ": " + value);
}

void announce(wxWindow*, const wxString&) {}
void setBackgroundSpeech(bool) {}

}  // namespace a11y
