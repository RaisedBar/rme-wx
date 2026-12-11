// Settings kept in an XML file that users may also edit by hand.
//
// Location: <user data dir>/settings.xml
//   Windows: %APPDATA%\TotalMixAccess\settings.xml
//   macOS:   ~/Library/Application Support/TotalMixAccess/settings.xml
#pragma once

#include <wx/string.h>

#include <string>
#include <utility>
#include <vector>

// One control surface: a Mackie Control surface on these MIDI ports (names as Windows lists them,
// chosen only by the user). Its output may be empty (no faders, lights or display). An Arturia
// BeatStep Pro also has a pads input (may be the same port as the input) and never an output.
struct SurfaceSettings {
    wxString name;  // as the user calls it, for example "Desk" or "Drum booth"
    bool enabled = true;
    bool beatStepPro = false;
    wxString input;
    wxString output;
    wxString padInput;
    bool operator==(const SurfaceSettings&) const = default;
};

struct Settings {
    // TotalMix FX: Options > Settings > OSC. "Remote Controller Address" must be this
    // computer; TotalMix's "Port incoming" is sendPort and "Port outgoing" is receivePort.
    wxString host = "127.0.0.1";
    int sendPort = 7001;
    int receivePort = 9001;
    // Must match "Number of faders per bank" in TotalMix FX's OSC settings.
    int bankSize = 8;
    bool logIncoming = true;
    bool logLevels = false;  // level meters arrive many times a second
    // Seconds to wait after the last change of a control from TotalMix FX before announcing it, so
    // that turning a knob on the interface (e.g. the main volume) is said once it settles. Bank,
    // row and page changes have their own short wait.
    double announceDebounceSeconds = 0.5;
    // View > Speak in the Background: announcements reach JAWS while another program is in front.
    bool backgroundSpeech = true;
    // Saved by earlier versions (and test builds) without being chosen: read as the default.
    static bool oldDefaultDebounce(double v) { return v == 0.05 || v == 0.1; }
    static constexpr double kMaxDebounceSeconds = 5.0;

    // Voice control (Windows): listens on a headset microphone for "<wake word> <command>".
    bool voiceEnabled = false;
    wxString wakeWord = "TotalMix";
    // Recognitions with a lower engine confidence (0..1) are ignored.
    double voiceMinConfidence = 0.5;
    // A specific microphone by name; empty = any headset.
    wxString voiceDevice;

    // Control surfaces (TotalMix > Control Surfaces, Windows). They all control the Mixer tab's bank.
    std::vector<SurfaceSettings> surfaces;

    // Mixer > Check for Noise: channels louder than this (dB) are reported, after listening
    // to each bank for this many seconds.
    int noiseThresholdDb = -80;
    int noiseListenSeconds = 2;

    // Mixer > Check for Clipping: how long to listen to each bank. Mixer > Warn About Clipping: say
    // when a channel shown clips. Mixer > Find Distortion: how long each step lasts.
    int clipListenSeconds = 5;
    bool clipWarnings = true;
    int distortionStepSeconds = 15;

    // Mixer > Rename Channel: the TotalMix FX Quick Workspace (1 to 30) the new name is written to
    // and loaded from.
    int renameQuickWorkspace = 1;

    // What the last submix scan learned, so that it need not run at every start. The app checks
    // it against TotalMix FX before using it. Empty until a scan has finished.
    struct Layout {
        std::vector<std::pair<int, std::string>> submixes;  // /setSubmix value and name (UTF-8)
        std::vector<std::string> rowStrips[3];              // Inputs, Playbacks, Outputs
        std::string rowLast[3];                             // each row's last strip
        bool empty() const { return submixes.empty(); }
    } layout;

    // Mixer > Feedback Pairs: each external effect's send submix and its return on the Inputs row
    // (UTF-8 names). 'feedbackPairsConfirmed': the user has confirmed the list, even if empty.
    std::vector<std::pair<std::string, std::string>> feedbackPairs;
    bool feedbackPairsConfirmed = false;

    bool sameConnection(const Settings& o) const {
        return host == o.host && sendPort == o.sendPort && receivePort == o.receivePort;
    }
};

class SettingsStore {
public:
    static wxString filePath();
    // Returns false (with 'error' empty) if the file does not exist yet. Missing or invalid
    // entries keep their defaults.
    static bool load(Settings& out, wxString& error);
    static bool save(const Settings& in, wxString& error);
};
