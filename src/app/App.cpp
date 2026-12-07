#include "App.h"

#include "MainFrame.h"

#include <wx/choice.h>
#include <wx/timer.h>

#include <cstdio>

wxIMPLEMENT_APP(App);

namespace {

// Testing aid: TOTALMIX_TAB_WALK=<steps> starts at the Mixer tab's Submix list, moves the focus
// forward that many times as Tab does, prints each focused control to stderr and closes the app.
// It shows the tab order without a screen reader or screen access. On macOS, start the app with
// `open -W -n --env TOTALMIX_TAB_WALK=40 --stderr walk.txt TotalMixAccess.app` so it is active.
wxString describe(wxWindow* w) {
    if (!w) return "(nothing focused)";
    wxString s = w->GetClassInfo()->GetClassName();
    const wxString label = w->GetLabel();
    if (!label.empty()) s += " \"" + label + "\"";
    wxString path;
    for (wxWindow* p = w->GetParent(); p && !p->IsTopLevel(); p = p->GetParent()) {
        const wxString pl = p->GetLabel();
        if (!pl.empty()) path = path.empty() ? pl : pl + " > " + path;
    }
    if (!path.empty()) s += "  in " + path;
    return s;
}

wxWindow* firstChoice(wxWindow* w) {
    for (wxWindow* c : w->GetChildren()) {
        if (!c->IsShown()) continue;
        if (c->IsKindOf(wxCLASSINFO(wxChoice))) return c;
        if (wxWindow* d = firstChoice(c)) return d;
    }
    return nullptr;
}

void tabWalk(wxFrame* frame, long steps) {
    frame->Raise();
    if (wxWindow* first = firstChoice(frame)) first->SetFocus();
    for (long i = 0; i < steps; ++i) {
        wxWindow* f = wxWindow::FindFocus();
        std::fprintf(stderr, "%3ld %s\n", i, describe(f).utf8_str().data());
        if (!f) break;
        f->Navigate(wxNavigationKeyEvent::IsForward);
        wxTheApp->Yield(true);
        if (wxWindow::FindFocus() == f) {
            std::fprintf(stderr, "    focus did not move\n");
            break;
        }
    }
    std::fflush(stderr);
    frame->Close(true);
}

}  // namespace

bool App::OnInit() {
    if (!wxApp::OnInit()) return false;
    SetAppName("TotalMixAccess");
    SetVendorName("TotalMixAccess");
#if defined(__WXMSW__) && wxCHECK_VERSION(3, 3, 0)
    MSWEnableDarkMode();  // macOS / GTK follow the system appearance automatically
#endif
    auto* frame = new MainFrame();
    frame->Show();

    wxString walk;
    long steps = 0;
    if (wxGetEnv("TOTALMIX_TAB_WALK", &walk) && walk.ToLong(&steps) && steps > 0) {
        auto* timer = new wxTimer();  // lives until the app closes
        timer->Bind(wxEVT_TIMER, [frame, steps](wxTimerEvent&) { tabWalk(frame, steps); });
        timer->StartOnce(1500);
    }
    return true;
}
