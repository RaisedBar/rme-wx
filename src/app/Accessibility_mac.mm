// macOS implementation of the accessibility helpers: sets AppKit NSAccessibility properties
// on the control's native NSView so VoiceOver announces the right label, help and value.
#include "Accessibility.h"

#include <wx/control.h>
#include <wx/eventfilter.h>
#include <wx/time.h>
#include <wx/weakref.h>

#include <vector>

#import <AppKit/AppKit.h>

namespace a11y {

namespace {

NSString* toNS(const wxString& s) {
    NSString* r = [NSString stringWithUTF8String:s.utf8_str().data()];
    return r ? r : @"";
}

// Apply to the control's view and, for scroll views (lists, multi-line text), to the
// document view that actually receives focus.
template <class F>
void apply(wxWindow* w, F f) {
    if (!w) return;
    NSView* v = (NSView*)w->GetHandle();
    if (!v) return;
    f(v);
    // Cell-based controls such as NSSlider expose their cell to VoiceOver, not the view: the view
    // reports no role. Without this a fader was read as its raw position ("650") with a label
    // VoiceOver guessed from nearby text, spoken after the number.
    if ([v isKindOfClass:[NSControl class]]) {
        NSCell* cell = [(NSControl*)v cell];
        if (cell && [cell isAccessibilityElement]) f(cell);
    }
    if ([v isKindOfClass:[NSScrollView class]]) {
        NSView* doc = [(NSScrollView*)v documentView];
        if (doc) f(doc);
    }
}

void setLabel(wxWindow* w, const wxString& label) {
    apply(w, [&](id v) { [v setAccessibilityLabel:toNS(label)]; });
}

// ---- Focus prefixes -----------------------------------------------------------------------
// VoiceOver reads a control's label when it gets the focus. To have it say something first (the
// tab, the Mixer strip), the label of the control that has the focus carries prefixes until the
// focus leaves it: "Mixer, AN 1, Volume". The label is set while the control takes the focus,
// before VoiceOver asks for it.

// The control whose label carries prefixes, the label it had before, and the prefixes.
struct Prefixed {
    wxWeakRef<wxWindow> win;
    wxString label;
    std::vector<wxString> prefixes;
};
Prefixed& prefixed() {
    static Prefixed p;
    return p;
}

// prefixNextFocus: what the next control to get the focus says first, and until when.
struct Pending {
    wxString text;
    wxLongLong until = 0;
};
Pending& pending() {
    static Pending p;
    return p;
}

wxString shownLabel(const Prefixed& p) {
    wxString s;
    for (const wxString& prefix : p.prefixes) s += prefix + ", ";
    return s + p.label;
}

void restorePrefixed() {
    Prefixed& p = prefixed();
    if (p.win) setLabel(p.win, p.label);
    p = Prefixed();
}

// 'first' puts the prefix before any the control already has: the tab's name comes before the
// Mixer strip's, whichever of them is given first ("Mixer, AN 1, Volume").
void addPrefix(wxWindow* w, const wxString& prefix, bool first = false) {
    if (!w || prefix.empty()) return;
    Prefixed& p = prefixed();
    if (p.win != w) {
        restorePrefixed();
        NSView* v = (NSView*)w->GetHandle();
        NSString* own = v ? [v accessibilityLabel] : nil;
        p.win = w;
        p.label = own.length ? wxString::FromUTF8([own UTF8String]) : wxControl::RemoveMnemonics(w->GetLabel());
    }
    for (const wxString& had : p.prefixes)
        if (had == prefix) return;  // the tab change and the strip both gave it
    if (first)
        p.prefixes.insert(p.prefixes.begin(), prefix);
    else
        p.prefixes.push_back(prefix);
    setLabel(w, shownLabel(p));
}

// Sees every focus change in the app: takes the prefixes off the control that had the focus and
// gives the pending prefix to the one that gets it.
class FocusFilter : public wxEventFilter {
public:
    int FilterEvent(wxEvent& event) override {
        if (event.GetEventType() != wxEVT_SET_FOCUS) return Event_Skip;
        auto* w = wxDynamicCast(event.GetEventObject(), wxWindow);
        if (prefixed().win && prefixed().win != w) restorePrefixed();
        Pending& p = pending();
        if (!p.text.empty()) {
            if (wxGetLocalTimeMillis() > p.until)
                p = Pending();
            else
                addPrefix(w, p.text, true);
        }
        return Event_Skip;
    }
};

void installFocusFilter() {
    static FocusFilter* filter = [] {
        auto* f = new FocusFilter();
        wxEvtHandler::AddFilter(f);
        return f;
    }();
    (void)filter;
}

}  // namespace

void setName(wxWindow* w, const wxString& name) {
    Prefixed& p = prefixed();
    if (w && p.win == w) {  // keep the prefixes until the focus leaves
        p.label = name;
        setLabel(w, shownLabel(p));
        return;
    }
    setLabel(w, name);
}

void setDescription(wxWindow* w, const wxString& description) {
    apply(w, [&](id v) { [v setAccessibilityHelp:toNS(description)]; });
}

void setValue(wxWindow* w, const wxString& value) {
    // For sliders this replaces the raw number VoiceOver would otherwise read ("139")
    // with the displayed text ("+12").
    apply(w, [&](id v) { [v setAccessibilityValueDescription:toNS(value)]; });
}

// VoiceOver reads the value description, which setValue keeps up to date.
void setValueSource(wxWindow*, std::function<wxString()>) {}

bool prefixNextFocus(const wxString& prefix, int ms) {
    installFocusFilter();
    Pending& p = pending();
    p.text = prefix;
    p.until = wxGetLocalTimeMillis() + ms;
    return true;
}

// The focused control's label carries the prefix, so VoiceOver says it even in a group box.
void prefixGroupEntered(wxWindow*) {}

void groupEntered(wxWindow* focus, const wxString& name) {
    installFocusFilter();
    addPrefix(focus, name);
}
void setGroupLabel(wxWindow* group, const wxString& label) {
    if (group && group->GetLabel() != label) group->SetLabel(label);
}

// The label and value text VoiceOver is given (on the cell, for cell-based controls).
wxString spokenText(wxWindow* w) {
    if (!w) return {};
    NSView* v = (NSView*)w->GetHandle();
    id element = v;
    if ([v isKindOfClass:[NSControl class]] && [[(NSControl*)v cell] isAccessibilityElement])
        element = [(NSControl*)v cell];
    NSString* label = [element accessibilityLabel];
    wxString s = label.length ? wxString::FromUTF8([label UTF8String]) : wxControl::RemoveMnemonics(w->GetLabel());
    NSString* value = [element accessibilityValueDescription];
    if (value.length) s += " " + wxString::FromUTF8([value UTF8String]);
    return s;
}

void setGraphic(wxWindow* w, const wxString& name, const wxString& value) {
    apply(w, [&](id v) {
        [v setAccessibilityElement:YES];
        [v setAccessibilityRole:NSAccessibilityImageRole];
        [v setAccessibilityLabel:toNS(name)];
        [v setAccessibilityValue:toNS(value)];
        [v setAccessibilityValueDescription:toNS(value)];
    });
}

namespace {

bool g_backgroundSpeech = true;

// VoiceOver does not reliably speak announcements from an app in the background, so then it is asked
// to speak through AppleScript. That needs "Allow VoiceOver to be controlled with AppleScript" in
// VoiceOver Utility, and the user's permission for this app to control VoiceOver (macOS asks once).
// After a failure it is tried again at most every 10 seconds, so a refusal costs little.
bool voiceOverSay(const wxString& text) {
    static double nextTry = 0;
    const double now = [NSDate timeIntervalSinceReferenceDate];
    if (now < nextTry || ![[NSWorkspace sharedWorkspace] isVoiceOverEnabled]) return false;
    NSString* t = toNS(text);
    t = [t stringByReplacingOccurrencesOfString:@"\\" withString:@"\\\\"];
    t = [t stringByReplacingOccurrencesOfString:@"\"" withString:@"\\\""];
    t = [t stringByReplacingOccurrencesOfString:@"\n" withString:@" "];
    NSString* source = [NSString stringWithFormat:@"tell application \"VoiceOver\" to output \"%@\"", t];
    NSAppleScript* script = [[NSAppleScript alloc] initWithSource:source];
    NSDictionary* error = nil;
    NSAppleEventDescriptor* result = [script executeAndReturnError:&error];
    [script release];
    if (!result) nextTry = now + 10;
    return result != nil;
}

}  // namespace

void setBackgroundSpeech(bool on) { g_backgroundSpeech = on; }

void announce(wxWindow*, const wxString& text) {
    if (text.empty()) return;
    if (g_backgroundSpeech && ![NSApp isActive] && voiceOverSay(text)) return;
    NSDictionary* info = @{
        NSAccessibilityAnnouncementKey : toNS(text),
        NSAccessibilityPriorityKey : @(NSAccessibilityPriorityHigh),
    };
    NSAccessibilityPostNotificationWithUserInfo(NSApp, NSAccessibilityAnnouncementRequestedNotification, info);
}

}  // namespace a11y
