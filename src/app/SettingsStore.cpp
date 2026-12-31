#include "SettingsStore.h"

#include <wx/filefn.h>
#include <wx/filename.h>
#include <wx/log.h>
#include <wx/stdpaths.h>
#include <wx/utils.h>
#include <wx/xml/xml.h>

#include <algorithm>

#include "Params.h"

// File format (version 1):
//
// <?xml version="1.0" encoding="UTF-8"?>
// <TotalMixAccess version="1">
//   <Osc host="127.0.0.1" sendPort="7001" receivePort="9001"/>
//   <Mixer bankSize="8"/>                         <!-- 1 to 8 -->
//   <Log incoming="1" levels="0"/>
//   <Announcements debounceSeconds="0.5" background="1"/>  <!-- 0 to 5 seconds; speak in the background -->
//   <Voice enabled="0" wakeWord="TotalMix" minConfidence="0.5" device=""/>
//   <Surfaces>                                   <!-- TotalMix > Control Surfaces -->
//     <Surface name="Desk" enabled="1" model="MackieControl" input="..." output="..." padInput=""/>...
//   </Surfaces>                                  <!-- (earlier versions: one <Surface> here) -->
//   <NoiseCheck thresholdDb="-80" listenSeconds="2"/>
//   <ClipCheck listenSeconds="5" warnings="1" distortionStepSeconds="15"/>
//   <Rename quickWorkspace="1"/>                 <!-- 1 to 30 -->
//   <Layout>                                     <!-- written by the app after a submix scan -->
//     <Row row="0" last="AN 8"><Strip name="AN 1"/>...</Row>   <!-- 0 Inputs, 1 Playbacks, 2 Outputs -->
//     <Submix index="0" name="AN 1/2"/>...
//   </Layout>
//   <FeedbackPairs confirmed="1">                <!-- Mixer > Feedback Pairs -->
//     <Pair send="Sea Legs" return="Sea Legs"/>...
//   </FeedbackPairs>
// </TotalMixAccess>

namespace {

constexpr int kVersion = 1;
const char* const kRoot = "TotalMixAccess";

wxXmlNode* findChild(const wxXmlNode* parent, const wxString& name) {
    for (wxXmlNode* n = parent ? parent->GetChildren() : nullptr; n; n = n->GetNext())
        if (n->GetType() == wxXML_ELEMENT_NODE && n->GetName() == name) return n;
    return nullptr;
}

bool attrLong(const wxXmlNode* n, const wxString& name, long lo, long hi, int& out) {
    long v = 0;
    if (!n || !n->GetAttribute(name).Trim().Trim(false).ToLong(&v) || v < lo || v > hi) return false;
    out = static_cast<int>(v);
    return true;
}

bool attrBool(const wxXmlNode* n, const wxString& name, bool& out) {
    int v = 0;
    if (!attrLong(n, name, 0, 1, v)) return false;
    out = v != 0;
    return true;
}

wxXmlNode* addElement(wxXmlNode* parent, const wxString& name) {
    auto* n = new wxXmlNode(wxXML_ELEMENT_NODE, name);
    parent->AddChild(n);
    return n;
}

void addComment(wxXmlNode* parent, const wxString& text) {
    parent->AddChild(new wxXmlNode(wxXML_COMMENT_NODE, wxString(), text));
}

}  // namespace

wxString SettingsStore::filePath() {
    // Testing aid: another settings file, so that a test leaves the user's settings and mix alone.
    wxString other;
    if (wxGetEnv("TOTALMIX_SETTINGS", &other) && !other.empty()) return other;
    wxFileName fn(wxStandardPaths::Get().GetUserDataDir(), "settings.xml");
    return fn.GetFullPath();
}

bool SettingsStore::load(Settings& out, wxString& error) {
    error.clear();
    const wxString path = filePath();
    if (!wxFileName::FileExists(path)) return false;
    wxLogNull quiet;
    wxXmlDocument doc;
    if (!doc.Load(path)) {
        error = "Could not read " + path + " (not valid XML).";
        return false;
    }
    wxXmlNode* root = doc.GetRoot();
    if (!root || root->GetName() != kRoot) {
        error = path + " is not a TotalMix Access settings file.";
        return false;
    }
    long version = 0;
    root->GetAttribute("version", "0").ToLong(&version);
    if (version > kVersion) {
        error = path + " was written by a newer version of TotalMix Access.";
        return false;
    }
    Settings s;
    if (wxXmlNode* osc = findChild(root, "Osc")) {
        const wxString host = osc->GetAttribute("host").Trim().Trim(false);
        if (!host.empty()) s.host = host;
        attrLong(osc, "sendPort", 1, 65535, s.sendPort);
        attrLong(osc, "receivePort", 1, 65535, s.receivePort);
    }
    attrLong(findChild(root, "Mixer"), "bankSize", 1, rme::kMaxBankSize, s.bankSize);
    if (wxXmlNode* log = findChild(root, "Log")) {
        attrBool(log, "incoming", s.logIncoming);
        attrBool(log, "levels", s.logLevels);
    }
    double v = 0;
    if (wxXmlNode* a = findChild(root, "Announcements")) attrBool(a, "background", s.backgroundSpeech);
    if (wxXmlNode* a = findChild(root, "Announcements"))
        if (a->GetAttribute("debounceSeconds").Trim().Trim(false).ToCDouble(&v) && v >= 0 &&
            v <= Settings::kMaxDebounceSeconds && !Settings::oldDefaultDebounce(v))
            s.announceDebounceSeconds = v;  // the old default, saved without being chosen, gives the new one
    if (wxXmlNode* voice = findChild(root, "Voice")) {
        attrBool(voice, "enabled", s.voiceEnabled);
        const wxString wake = voice->GetAttribute("wakeWord").Trim().Trim(false);
        if (!wake.empty()) s.wakeWord = wake;
        if (voice->GetAttribute("minConfidence").Trim().Trim(false).ToCDouble(&v) && v >= 0 && v <= 1)
            s.voiceMinConfidence = v;
        s.voiceDevice = voice->GetAttribute("device").Trim().Trim(false);
    }
    auto readSurface = [](const wxXmlNode* n, int number) {
        SurfaceSettings c;
        c.name = n->GetAttribute("name").Trim().Trim(false);
        if (c.name.empty()) c.name = wxString::Format("Surface %d", number);
        attrBool(n, "enabled", c.enabled);
        c.beatStepPro = n->GetAttribute("model").Trim().Trim(false) == "BeatStepPro";
        c.input = n->GetAttribute("input").Trim().Trim(false);
        c.output = n->GetAttribute("output").Trim().Trim(false);
        c.padInput = n->GetAttribute("padInput").Trim().Trim(false);
        return c;
    };
    if (wxXmlNode* list = findChild(root, "Surfaces")) {
        for (wxXmlNode* n = list->GetChildren(); n; n = n->GetNext())
            if (n->GetType() == wxXML_ELEMENT_NODE && n->GetName() == "Surface")
                s.surfaces.push_back(readSurface(n, static_cast<int>(s.surfaces.size()) + 1));
    } else if (wxXmlNode* surface = findChild(root, "Surface")) {
        // Earlier versions had one surface, off unless enabled="1".
        SurfaceSettings c = readSurface(surface, 1);
        c.enabled = false;
        attrBool(surface, "enabled", c.enabled);
        if (!c.input.empty() || c.enabled) s.surfaces.push_back(c);
    }
    if (wxXmlNode* noise = findChild(root, "NoiseCheck")) {
        attrLong(noise, "thresholdDb", -140, 0, s.noiseThresholdDb);
        attrLong(noise, "listenSeconds", 1, 10, s.noiseListenSeconds);
    }
    if (wxXmlNode* clip = findChild(root, "ClipCheck")) {
        attrLong(clip, "listenSeconds", 1, 30, s.clipListenSeconds);
        attrBool(clip, "warnings", s.clipWarnings);
        attrLong(clip, "distortionStepSeconds", 5, 60, s.distortionStepSeconds);
    }
    if (wxXmlNode* rename = findChild(root, "Rename")) attrLong(rename, "quickWorkspace", 1, 30, s.renameQuickWorkspace);
    if (wxXmlNode* lay = findChild(root, "Layout")) {
        Settings::Layout l;
        bool ok = true;
        for (wxXmlNode* n = lay->GetChildren(); n; n = n->GetNext()) {
            if (n->GetType() != wxXML_ELEMENT_NODE) continue;
            if (n->GetName() == "Row") {
                int row = 0;
                if (!attrLong(n, "row", 0, 2, row)) {
                    ok = false;
                    continue;
                }
                l.rowLast[row] = n->GetAttribute("last").utf8_string();
                for (wxXmlNode* st = n->GetChildren(); st; st = st->GetNext())
                    if (st->GetType() == wxXML_ELEMENT_NODE && st->GetName() == "Strip")
                        l.rowStrips[row].push_back(st->GetAttribute("name").utf8_string());
            } else if (n->GetName() == "Submix") {
                int index = 0;
                if (!attrLong(n, "index", 0, 1023, index)) {
                    ok = false;
                    continue;
                }
                l.submixes.emplace_back(index, n->GetAttribute("name").utf8_string());
            }
        }
        if (ok) s.layout = std::move(l);  // checked again, against TotalMix FX, before use
    }
    if (wxXmlNode* fb = findChild(root, "FeedbackPairs")) {
        s.feedbackPairsConfirmed = fb->GetAttribute("confirmed") == "1";
        for (wxXmlNode* n = fb->GetChildren(); n; n = n->GetNext())
            if (n->GetType() == wxXML_ELEMENT_NODE && n->GetName() == "Pair") {
                const std::string send = n->GetAttribute("send").utf8_string();
                const std::string ret = n->GetAttribute("return").utf8_string();
                if (!send.empty() && !ret.empty()) s.feedbackPairs.emplace_back(send, ret);
            }
    }
    out = s;
    return true;
}

bool SettingsStore::save(const Settings& in, wxString& error) {
    error.clear();
    const wxString path = filePath();
    wxFileName fn(path);
    if (!fn.DirExists() && !fn.Mkdir(wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL)) {
        error = "Could not create the folder " + fn.GetPath();
        return false;
    }
    auto* root = new wxXmlNode(wxXML_ELEMENT_NODE, kRoot);
    root->AddAttribute("version", wxString::Format("%d", kVersion));
    wxXmlDocument doc;
    doc.SetRoot(root);

    addComment(root, " TotalMix FX address; sendPort = TotalMix 'Port incoming', receivePort = TotalMix 'Port outgoing'. ");
    wxXmlNode* osc = addElement(root, "Osc");
    osc->AddAttribute("host", in.host);
    osc->AddAttribute("sendPort", wxString::Format("%d", in.sendPort));
    osc->AddAttribute("receivePort", wxString::Format("%d", in.receivePort));
    addComment(root, " Faders per bank (1 to 24); must match 'Number of faders per bank' in TotalMix FX. ");
    addElement(root, "Mixer")->AddAttribute("bankSize", wxString::Format("%d", in.bankSize));
    wxXmlNode* log = addElement(root, "Log");
    log->AddAttribute("incoming", in.logIncoming ? "1" : "0");
    log->AddAttribute("levels", in.logLevels ? "1" : "0");
    addComment(root, " Seconds to wait after the last change of a control from TotalMix FX, e.g. turning the volume "
                     "knob, before announcing it (0 to 5). ");
    wxXmlNode* announcements = addElement(root, "Announcements");
    announcements->AddAttribute("debounceSeconds", wxString::FromCDouble(in.announceDebounceSeconds));
    announcements->AddAttribute("background", in.backgroundSpeech ? "1" : "0");
    addComment(root, " Voice control: wake word, minimum recognition confidence (0 to 1), microphone name (empty = "
                     "any headset). ");
    wxXmlNode* voice = addElement(root, "Voice");
    voice->AddAttribute("enabled", in.voiceEnabled ? "1" : "0");
    voice->AddAttribute("wakeWord", in.wakeWord);
    voice->AddAttribute("minConfidence", wxString::FromCDouble(in.voiceMinConfidence));
    voice->AddAttribute("device", in.voiceDevice);
    addComment(root, " Control surfaces (TotalMix > Control Surfaces), all on the Mixer tab's bank. model: "
                     "MackieControl or BeatStepPro (Arturia BeatStep Pro: padInput is the port its pads send on). ");
    wxXmlNode* surfaces = addElement(root, "Surfaces");
    for (const SurfaceSettings& c : in.surfaces) {
        wxXmlNode* surface = addElement(surfaces, "Surface");
        surface->AddAttribute("name", c.name);
        surface->AddAttribute("enabled", c.enabled ? "1" : "0");
        surface->AddAttribute("model", c.beatStepPro ? "BeatStepPro" : "MackieControl");
        surface->AddAttribute("input", c.input);
        surface->AddAttribute("output", c.output);
        surface->AddAttribute("padInput", c.padInput);
    }
    addComment(root, " Mixer > Check for Noise: report channels louder than thresholdDb (-140 to 0), listening to each "
                     "bank for listenSeconds (1 to 10). ");
    wxXmlNode* noise = addElement(root, "NoiseCheck");
    noise->AddAttribute("thresholdDb", wxString::Format("%d", in.noiseThresholdDb));
    noise->AddAttribute("listenSeconds", wxString::Format("%d", in.noiseListenSeconds));
    addComment(root, " Mixer > Check for Clipping listens to each bank for listenSeconds (1 to 30); warnings=\"1\": say "
                     "when a channel shown clips (Mixer > Warn About Clipping); Mixer > Find Distortion: seconds per "
                     "step (5 to 60). ");
    wxXmlNode* clip = addElement(root, "ClipCheck");
    clip->AddAttribute("listenSeconds", wxString::Format("%d", in.clipListenSeconds));
    clip->AddAttribute("warnings", in.clipWarnings ? "1" : "0");
    clip->AddAttribute("distortionStepSeconds", wxString::Format("%d", in.distortionStepSeconds));
    addComment(root, " Mixer > Rename Channel: the TotalMix FX Quick Workspace (1 to 30) that holds the current mix. ");
    addElement(root, "Rename")->AddAttribute("quickWorkspace", wxString::Format("%d", in.renameQuickWorkspace));
    if (!in.layout.empty()) {
        addComment(root, " Submix and channel names learned from TotalMix FX (Mixer > Learn Submix Names). At the start "
                         "the app checks them against TotalMix FX and learns them again if they differ. Delete this "
                         "element to make it learn them again. ");
        wxXmlNode* lay = addElement(root, "Layout");
        for (int b = 0; b < 3; ++b) {
            wxXmlNode* row = addElement(lay, "Row");
            row->AddAttribute("row", wxString::Format("%d", b));
            row->AddAttribute("last", wxString::FromUTF8(in.layout.rowLast[b]));
            for (const auto& name : in.layout.rowStrips[b])
                addElement(row, "Strip")->AddAttribute("name", wxString::FromUTF8(name));
        }
        for (const auto& [index, name] : in.layout.submixes) {
            wxXmlNode* sub = addElement(lay, "Submix");
            sub->AddAttribute("index", wxString::Format("%d", index));
            sub->AddAttribute("name", wxString::FromUTF8(name));
        }
    }
    if (in.feedbackPairsConfirmed || !in.feedbackPairs.empty()) {
        addComment(root, " Mixer > Feedback Pairs: each external effect's send submix and its return on the Inputs row. "
                         "The app warns when a return is sent back into its own send, or round a chain of effects. ");
        wxXmlNode* fb = addElement(root, "FeedbackPairs");
        fb->AddAttribute("confirmed", in.feedbackPairsConfirmed ? "1" : "0");
        for (const auto& [send, ret] : in.feedbackPairs) {
            wxXmlNode* pair = addElement(fb, "Pair");
            pair->AddAttribute("send", wxString::FromUTF8(send));
            pair->AddAttribute("return", wxString::FromUTF8(ret));
        }
    }

    // Write to a temporary file and rename, so an interrupted save cannot corrupt the file.
    wxLogNull quiet;
    const wxString tmp = path + ".tmp";
    if (!doc.Save(tmp, 2)) {
        error = "Could not write " + tmp;
        return false;
    }
    if (!wxRenameFile(tmp, path, true)) {
        wxRemoveFile(tmp);
        error = "Could not replace " + path;
        return false;
    }
    return true;
}
