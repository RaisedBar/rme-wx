// Accessibility helpers: give native controls explicit accessible names, descriptions and
// values via Microsoft Active Accessibility "Dynamic Annotation" (IAccPropServices).
// Screen readers (JAWS, NVDA, Narrator) read these through MSAA and UI Automation.
#pragma once

#include <wx/window.h>

#include <functional>

namespace a11y {

// Accessible name, e.g. "Oscillator 2, Frequency". Use for every control without its own text.
void setName(wxWindow* w, const wxString& name);
// Longer help text (e.g. range / NRPN number).
void setDescription(wxWindow* w, const wxString& description);
// Text reported as the control's value (e.g. "+12" for a bipolar slider at 139).
void setValue(wxWindow* w, const wxString& value);
// Windows: work the value out each time a screen reader asks, instead of using the last setValue.
// A trackbar tells screen readers its value changed before it tells the program it moved, so a
// stored value would still be the old one when JAWS reads it. Elsewhere setValue is used.
void setValueSource(wxWindow* w, std::function<wxString()> source);
// Windows and macOS: the next control to get the focus, within 'ms', says 'prefix' before its
// name ("Control Room, Main out volume"), for as long as it keeps the focus within that time
// (macOS: until it loses the focus). The screen reader's own focus speech then says it, in order;
// a separate announcement made at the same time is cut off by the focus speech. Returns false
// where this is not supported.
bool prefixNextFocus(const wxString& prefix, int ms = 1500);
// Windows: call once the focus has moved, with the window that had it before. JAWS says the label
// of a group box the focus goes into before the control's name (only of the box the control is
// directly in), so the prefix goes into that label until it runs out ("Mixer, AN 1").
void prefixGroupEntered(wxWindow* before);
// The focus has just moved into a group box named 'name' (a Mixer strip) from outside it.
// Windows screen readers say the group box's label themselves, so this does nothing there.
// VoiceOver does not, so on macOS the focused control says the name before its own until it
// loses the focus ("AN 1, Volume").
void groupEntered(wxWindow* focus, const wxString& name);
// Sets a group box's label without disturbing a prefix it carries at the moment, and only if it
// changes: changing a label makes screen readers hear of a name change.
void setGroupLabel(wxWindow* group, const wxString& label);
// What a screen reader would say for a control on focus: its name, type and value or state,
// e.g. "Volume slider -6.0 dB", "Mono check box not checked". Used to announce a control together
// with something the screen reader does not say itself, such as the tab it is on.
wxString spokenText(wxWindow* w);
// Mark a custom-drawn window as a graphic with a name and a textual value.
void setGraphic(wxWindow* w, const wxString& name, const wxString& value);

// Ask the screen reader to speak 'text' now, without moving focus.
// Windows: UI Automation notification event (Windows 10 1709+; Narrator, NVDA, recent JAWS).
// macOS: NSAccessibilityAnnouncementRequestedNotification (VoiceOver).
void announce(wxWindow* source, const wxString& text);
// While no window of this program is in the foreground, announce() speaks through the screen
// reader's own API, because screen readers ignore announcements from background windows: NVDA or
// JAWS on Windows, VoiceOver (through AppleScript) on macOS. On by default.
void setBackgroundSpeech(bool on);

}  // namespace a11y
