// Windows implementation of a11y::announce() using UI Automation notification events.
// Kept separate from Accessibility_msw.cpp, which defines the MSAA property GUIDs with
// <initguid.h>; including <uiautomation.h> there would also define the UIA GUIDs.
#include "Accessibility.h"

#include <wx/ffile.h>
#include <wx/utils.h>

#include <windows.h>
#include <uiautomation.h>

namespace a11y {

void announce(wxWindow* source, const wxString& text) {
    if (!source || text.empty()) return;
    // For tests: TOTALMIX_SPEECH_LOG names a file that gets every announcement, one per line.
    static const wxString logPath = [] {
        wxString p;
        return wxGetEnv("TOTALMIX_SPEECH_LOG", &p) ? p : wxString();
    }();
    if (!logPath.empty()) {
        wxFFile f(logPath, "a");
        if (f.IsOpened()) f.Write(text + "\n", wxConvUTF8);
    }
    wxWindow* top = wxGetTopLevelParent(source);
    HWND hwnd = static_cast<HWND>((top ? top : source)->GetHWND());
    IRawElementProviderSimple* provider = nullptr;
    if (FAILED(UiaHostProviderFromHwnd(hwnd, &provider)) || !provider) return;
    BSTR display = SysAllocString(text.wc_str());
    BSTR activity = SysAllocString(L"TotalMixAccess.Announcement");
    UiaRaiseNotificationEvent(provider, NotificationKind_Other, NotificationProcessing_ImportantMostRecent,
                              display, activity);
    SysFreeString(display);
    SysFreeString(activity);
    provider->Release();
}

}  // namespace a11y
