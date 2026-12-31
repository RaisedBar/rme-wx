// Windows implementation of a11y::announce() using UI Automation notification events. While the
// program is in the background, screen readers ignore those, so it speaks through NVDA's controller
// client (nvdaControllerClient.dll, shipped next to the exe) or JAWS's API (FreedomSci.JawsApi,
// installed with JAWS) instead.
// Kept separate from Accessibility_msw.cpp, which defines the MSAA property GUIDs with
// <initguid.h>; including <uiautomation.h> there would also define the UIA GUIDs.
#include "Accessibility.h"

#include <wx/ffile.h>
#include <wx/utils.h>

#include <windows.h>
#include <oleauto.h>
#include <uiautomation.h>

namespace a11y {
namespace {

bool g_backgroundSpeech = true;

// False while Windows is locked or shows a secure screen (such as a UAC prompt): screen readers run
// there too, and nothing from the mixer should be spoken on them.
bool onUserDesktop() {
    HDESK desk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desk) return false;
    wchar_t name[64] = {};
    const bool ok = GetUserObjectInformationW(desk, UOI_NAME, name, sizeof(name), nullptr) &&
                    lstrcmpiW(name, L"Default") == 0;
    CloseDesktop(desk);
    return ok;
}

bool inForeground() {
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

// NVDA's controller client, loaded only from the program's own folder. Returns false if the DLL is
// missing or NVDA is not running.
bool nvdaSay(const wxString& text) {
    using TestFn = unsigned long(__stdcall*)();
    using SpeakFn = unsigned long(__stdcall*)(const wchar_t*);
    static TestFn testIfRunning = nullptr;
    static TestFn cancelSpeech = nullptr;
    static SpeakFn speakText = nullptr;
    static bool loaded = false;
    if (!loaded) {
        loaded = true;
        HMODULE dll = LoadLibraryExW(L"nvdaControllerClient.dll", nullptr, LOAD_LIBRARY_SEARCH_APPLICATION_DIR);
        if (dll) {
            testIfRunning = reinterpret_cast<TestFn>(GetProcAddress(dll, "nvdaController_testIfRunning"));
            cancelSpeech = reinterpret_cast<TestFn>(GetProcAddress(dll, "nvdaController_cancelSpeech"));
            speakText = reinterpret_cast<SpeakFn>(GetProcAddress(dll, "nvdaController_speakText"));
        }
    }
    if (!testIfRunning || !cancelSpeech || !speakText || testIfRunning() != 0) return false;
    cancelSpeech();  // like the UI Automation route: the newest news replaces older
    return speakText(text.wc_str()) == 0;
}

// JAWS's SayString(text, flush), called late-bound so no type library is needed. Returns false if
// JAWS is not installed or not running; then it is tried again at most every 10 seconds.
bool jawsSay(const wxString& text) {
    static IDispatch* jaws = nullptr;
    static DISPID say = DISPID_UNKNOWN;
    static ULONGLONG nextTry = 0;
    const ULONGLONG now = GetTickCount64();
    if (!jaws) {
        if (now < nextTry) return false;
        nextTry = now + 10000;
        CLSID clsid;
        if (FAILED(CLSIDFromProgID(L"FreedomSci.JawsApi", &clsid))) return false;
        IDispatch* d = nullptr;
        if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER | CLSCTX_LOCAL_SERVER, IID_IDispatch,
                                    reinterpret_cast<void**>(&d))) ||
            !d)
            return false;
        LPOLESTR name = const_cast<LPOLESTR>(L"SayString");
        if (FAILED(d->GetIDsOfNames(IID_NULL, &name, 1, LOCALE_USER_DEFAULT, &say))) {
            d->Release();
            return false;
        }
        jaws = d;
    }
    VARIANTARG args[2];  // in reverse order: flush, then text
    VariantInit(&args[0]);
    VariantInit(&args[1]);
    args[0].vt = VT_BOOL;
    args[0].boolVal = VARIANT_TRUE;  // like the UI Automation route: the newest news replaces older
    args[1].vt = VT_BSTR;
    args[1].bstrVal = SysAllocString(text.wc_str());
    DISPPARAMS params = {args, nullptr, 2, 0};
    VARIANT result;
    VariantInit(&result);
    const HRESULT hr = jaws->Invoke(say, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &params, &result, nullptr,
                                    nullptr);
    VariantClear(&args[1]);
    const bool spoken = SUCCEEDED(hr) && !(result.vt == VT_BOOL && result.boolVal == VARIANT_FALSE);
    VariantClear(&result);
    if (FAILED(hr)) {  // JAWS was closed: start again next time
        jaws->Release();
        jaws = nullptr;
    }
    return spoken;
}

}  // namespace

void setBackgroundSpeech(bool on) { g_backgroundSpeech = on; }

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
    if (g_backgroundSpeech && !inForeground()) {
        if (!onUserDesktop()) return;
        if (nvdaSay(text) || jawsSay(text)) return;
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
