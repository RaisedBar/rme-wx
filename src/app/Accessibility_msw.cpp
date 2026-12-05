#include "Accessibility.h"

#include <wx/access.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/radiobut.h>
#include <wx/slider.h>
#include <wx/spinctrl.h>
#include <wx/tglbtn.h>
#include <wx/time.h>

#include <windows.h>
#include <initguid.h>  // define the PROPID_ACC_* GUIDs in this translation unit
#include <oleacc.h>
#include <commctrl.h>  // UDM_GETBUDDY

#include <unordered_set>

// Two mechanisms are used together:
//
// 1. wxAccessible: the window answers WM_GETOBJECT with its own IAccessible, which overrides
//    name / description / value / role and forwards everything else to the standard Windows
//    implementation. Because the window then "natively" implements MSAA, UI Automation
//    clients (Narrator, newer screen reader code paths) see the same name as MSAA clients.
//    Without this, UIA's built-in proxies for trackbars, edits, list views and check boxes
//    ignore MSAA names entirely.
// 2. Dynamic annotation (IAccPropServices) as a fallback for MSAA clients, e.g. if a control
//    class bypasses wxWidgets' WM_GETOBJECT handling.

namespace a11y {

namespace {

// ---- Focus prefix (prefixNextFocus) ---------------------------------------------------
struct FocusPrefix {
    wxString text;
    wxLongLong until = 0;
    wxWindow* window = nullptr;  // the control that took it; null until one asks for its name
};
FocusPrefix& focusPrefix() {
    static FocusPrefix p;
    return p;
}

// The prefix for 'w', if it is the control that has (or takes) the pending prefix.
wxString prefixFor(wxWindow* w) {
    FocusPrefix& p = focusPrefix();
    if (p.text.empty()) return {};
    if (wxGetLocalTimeMillis() > p.until) {
        p = FocusPrefix();
        return {};
    }
    if (w != wxWindow::FindFocus()) return {};
    if (!p.window) p.window = w;
    return p.window == w ? p.text : wxString();
}

// ---- wxAccessible override ------------------------------------------------------------
class NamedAccessible : public wxAccessible {
public:
    explicit NamedAccessible(wxWindow* w) : wxAccessible(w) {}

    wxString name, description, value;
    std::function<wxString()> valueSource;
    bool graphic = false;

    wxAccStatus GetName(int childId, wxString* out) override {
        if (childId != wxACC_SELF) return wxACC_NOT_IMPLEMENTED;
        const wxString prefix = prefixFor(GetWindow());
        if (!prefix.empty()) {
            const wxString own = name.empty() ? wxControl::RemoveMnemonics(GetWindow()->GetLabel()) : name;
            *out = own.empty() ? prefix : prefix + ", " + own;
            return wxACC_OK;
        }
        if (name.empty()) return wxACC_NOT_IMPLEMENTED;
        *out = name;
        return wxACC_OK;
    }
    wxAccStatus GetDescription(int childId, wxString* out) override {
        if (childId != wxACC_SELF || description.empty()) return wxACC_NOT_IMPLEMENTED;
        *out = description;
        return wxACC_OK;
    }
    // Also exposed as help text, which UI Automation reports as HelpText.
    wxAccStatus GetHelpText(int childId, wxString* out) override {
        if (childId != wxACC_SELF || description.empty()) return wxACC_NOT_IMPLEMENTED;
        *out = description;
        return wxACC_OK;
    }
    wxAccStatus GetValue(int childId, wxString* out) override {
        if (childId != wxACC_SELF) return wxACC_NOT_IMPLEMENTED;
        if (valueSource) {
            const wxString live = valueSource();
            if (!live.empty()) {
                *out = live;
                return wxACC_OK;
            }
        }
        if (value.empty()) return wxACC_NOT_IMPLEMENTED;
        *out = value;
        return wxACC_OK;
    }
    wxAccStatus GetRole(int childId, wxAccRole* role) override {
        if (childId != wxACC_SELF || !graphic) return wxACC_NOT_IMPLEMENTED;
        *role = wxROLE_SYSTEM_GRAPHIC;
        return wxACC_OK;
    }
};

NamedAccessible* accessibleFor(wxWindow* w) {
    if (auto* existing = dynamic_cast<NamedAccessible*>(w->GetAccessible())) return existing;
    auto* acc = new NamedAccessible(w);
    w->SetAccessible(acc);  // the window takes ownership
    return acc;
}

// ---- Dynamic annotation fallback ------------------------------------------------------
// OBJID_CLIENT is a negative LONG; the annotation API takes it as a DWORD.
constexpr DWORD kClient = static_cast<DWORD>(OBJID_CLIENT);

IAccPropServices* services() {
    static IAccPropServices* svc = [] {
        IAccPropServices* p = nullptr;
        if (FAILED(CoCreateInstance(__uuidof(CAccPropServices), nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&p))))
            p = nullptr;
        return p;
    }();
    return svc;
}

// Windows we have annotated; their annotations are cleared when they are destroyed.
std::unordered_set<HWND>& annotated() {
    static std::unordered_set<HWND> s;
    return s;
}

void track(wxWindow* w, HWND hwnd) {
    if (!annotated().insert(hwnd).second) return;
    w->Bind(wxEVT_DESTROY, [hwnd](wxWindowDestroyEvent& e) {
        if (annotated().erase(hwnd)) {
            if (IAccPropServices* svc = services()) {
                MSAAPROPID props[] = {PROPID_ACC_NAME, PROPID_ACC_DESCRIPTION, PROPID_ACC_HELP, PROPID_ACC_VALUE,
                                      PROPID_ACC_ROLE};
                svc->ClearHwndProps(hwnd, kClient, CHILDID_SELF, props, ARRAYSIZE(props));
            }
        }
        e.Skip();
    });
}

// On Windows a wxSpinCtrl is an up-down control (its HWND) plus a separate "buddy" edit, and
// screen readers read the edit. wxWidgets keeps the buddy private; the up-down control names it.
HWND spinBuddy(wxWindow* w, HWND hwnd) {
    if (!dynamic_cast<wxSpinCtrl*>(w)) return nullptr;
    return reinterpret_cast<HWND>(::SendMessageW(hwnd, UDM_GETBUDDY, 0, 0));
}

// onWindow: annotate the window itself as well as a spin control's edit. Not for the name and the
// value: oleacc applies annotations to the IAccessible a client gets, over the window's own
// NamedAccessible, so they would hide a live value (setValueSource) or a focus prefix
// (prefixNextFocus), and NamedAccessible already gives them.
void annotate(wxWindow* w, const MSAAPROPID& prop, const wxString& text, bool onWindow) {
    HWND hwnd = static_cast<HWND>(w->GetHWND());
    IAccPropServices* svc = services();
    if (!hwnd || !svc) return;
    if (onWindow) {
        svc->SetHwndPropStr(hwnd, kClient, CHILDID_SELF, prop, text.wc_str());
        track(w, hwnd);
    }
    if (HWND buddy = spinBuddy(w, hwnd)) {
        svc->SetHwndPropStr(buddy, kClient, CHILDID_SELF, prop, text.wc_str());
        // UI Automation's edit proxy reports MSAA help as HelpText; JAWS and NVDA read the
        // description.
        if (prop == PROPID_ACC_DESCRIPTION) svc->SetHwndPropStr(buddy, kClient, CHILDID_SELF, PROPID_ACC_HELP, text.wc_str());
        track(w, buddy);
    }
}

}  // namespace

void setName(wxWindow* w, const wxString& name) {
    if (!w) return;
    accessibleFor(w)->name = name;
    annotate(w, PROPID_ACC_NAME, name, false);
}

void setDescription(wxWindow* w, const wxString& description) {
    if (!w) return;
    accessibleFor(w)->description = description;
    annotate(w, PROPID_ACC_DESCRIPTION, description, true);
}

void setValue(wxWindow* w, const wxString& value) {
    if (!w) return;
    NamedAccessible* acc = accessibleFor(w);
    acc->value = value;
    annotate(w, PROPID_ACC_VALUE, value, false);
}

bool prefixNextFocus(const wxString& prefix, int ms) {
    FocusPrefix& p = focusPrefix();
    p = FocusPrefix();
    p.text = prefix;
    p.until = wxGetLocalTimeMillis() + ms;
    return true;
}

wxString spokenText(wxWindow* w) {
    if (!w) return {};
    auto* acc = dynamic_cast<NamedAccessible*>(w->GetAccessible());
    const wxString name = acc && !acc->name.empty() ? acc->name : wxControl::RemoveMnemonics(w->GetLabel());
    wxString value;
    if (acc) {
        if (acc->valueSource) value = acc->valueSource();
        if (value.empty()) value = acc->value;
    }
    auto state = [](bool on, const char* yes, const char* no) { return wxString(on ? yes : no); };
    if (auto* c = dynamic_cast<wxCheckBox*>(w)) return name + " check box " + state(c->GetValue(), "checked", "not checked");
    if (auto* r = dynamic_cast<wxRadioButton*>(w)) return name + " radio button " + state(r->GetValue(), "checked", "not checked");
    if (auto* t = dynamic_cast<wxToggleButton*>(w)) return name + " toggle button " + state(t->GetValue(), "pressed", "not pressed");
    if (dynamic_cast<wxSlider*>(w)) return name + " slider " + value;
    if (dynamic_cast<wxSpinCtrl*>(w)) return name + " spin box " + value;
    if (auto* ch = dynamic_cast<wxChoice*>(w)) return name + " combo box " + ch->GetStringSelection();
    if (dynamic_cast<wxButton*>(w)) return name + " button";
    return value.empty() ? name : name + " " + value;
}

void setValueSource(wxWindow* w, std::function<wxString()> source) {
    if (!w) return;
    accessibleFor(w)->valueSource = std::move(source);
    // oleacc applies annotations to the IAccessible a client gets, whoever implements it. A value
    // annotated by an earlier setValue is only brought up to date after wxEVT_SLIDER, which comes
    // after the trackbar's value change event, so JAWS would read the previous value.
    HWND hwnd = static_cast<HWND>(w->GetHWND());
    if (IAccPropServices* svc = services(); hwnd && svc) {
        MSAAPROPID props[] = {PROPID_ACC_VALUE};
        svc->ClearHwndProps(hwnd, kClient, CHILDID_SELF, props, ARRAYSIZE(props));
    }
}

void setGraphic(wxWindow* w, const wxString& name, const wxString& value) {
    if (!w) return;
    accessibleFor(w)->graphic = true;
    setName(w, name);
    setValue(w, value);
    HWND hwnd = static_cast<HWND>(w->GetHWND());
    if (IAccPropServices* svc = services()) {
        VARIANT v;
        v.vt = VT_I4;
        v.lVal = ROLE_SYSTEM_GRAPHIC;
        svc->SetHwndProp(hwnd, kClient, CHILDID_SELF, PROPID_ACC_ROLE, v);
    }
}

}  // namespace a11y
