// Context-sensitive help (F1), as in the 3rd Wave Editor (..\3wx).
//
// Windows register a title and a text (or functions producing them, for help that depends on the
// current value or channel). F1 shows the help for the focused window and for the groups and
// pages that contain it, as an HTML page in a web view (so screen readers can use browse mode), or
// in a read-only text box when no web view is available. A window without its own help falls back
// to its tool tip or label.
//
// Help texts are plain text: blank lines separate paragraphs, and lines starting with "- " are
// list items.
#pragma once

#include <wx/window.h>

#include <functional>
#include <string>

#include "Params.h"

namespace help {

using Provider = std::function<wxString()>;

void set(wxWindow* w, Provider title, Provider text);
void set(wxWindow* w, const wxString& title, Provider text);
void set(wxWindow* w, const wxString& title, const wxString& text);

// The help text for 'focus' and its enclosing groups and pages ('title' receives the first title).
wxString compose(wxWindow* focus, wxString* title = nullptr);
// Shows the help for 'focus' in a dialog owned by 'parent'. 'shortcuts' (optional) opens the
// keyboard shortcut list.
void show(wxWindow* focus, wxWindow* parent, std::function<void()> shortcuts = {});
// F1 in a dialog shows help for its focused control.
void enableF1(wxWindow* dialog);

// ---- TotalMix Access texts (HelpTexts.cpp) --------------------------------------------------
// A notebook tab, 1 to 6 (Mixer ... Global).
wxString tabText(int tab);
// A group of controls on an OSC page (rme::ParamDef::group), or "" if none.
wxString groupText(int page, const std::string& group);
// The text of a Mixer channel strip.
wxString stripText();
// Help for one control with its current value ('value', as shown): what it does in TotalMix FX,
// how to change it, and its OSC address ('address': a strip's own, e.g. "/1/volume3").
wxString paramText(const rme::ParamDef& d, const wxString& value, const std::string& address);

}  // namespace help
