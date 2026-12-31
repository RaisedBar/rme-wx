// macOS implementation of the accessibility helpers: sets AppKit NSAccessibility properties
// on the control's native NSView so VoiceOver announces the right label, help and value.
#include "Accessibility.h"

#include <wx/control.h>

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

}  // namespace

void setName(wxWindow* w, const wxString& name) {
    apply(w, [&](id v) { [v setAccessibilityLabel:toNS(name)]; });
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

bool prefixNextFocus(const wxString&, int) { return false; }
void prefixGroupEntered(wxWindow*) {}
void setGroupLabel(wxWindow* group, const wxString& label) {
    if (group && group->GetLabel() != label) group->SetLabel(label);
}

wxString spokenText(wxWindow* w) { return w ? wxControl::RemoveMnemonics(w->GetLabel()) : wxString(); }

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
