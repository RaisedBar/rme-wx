// TotalMix Access help texts for F1 (see ContextHelp.h). They describe what each control does in
// TotalMix FX and how to change it from the keyboard; the RME OSC table's remark (ParamDef::help)
// is added where it says something more.
#include "ContextHelp.h"

#include <cmath>

#include "ValueScale.h"

#include <map>

namespace help {

namespace {

wxString U8(const std::string& s) { return wxString::FromUTF8(s); }

// What a control does, by OSC name (the same name means the same thing on every page).
const std::map<std::string, const char*>& descriptions() {
    static const std::map<std::string, const char*> d = {
        // Rows and navigation
        {"busInput", "Shows the Inputs row: the interface's hardware inputs, such as microphones and line inputs."},
        {"busPlayback", "Shows the Playbacks row: the audio the computer plays to the interface, for example from a "
                        "DAW or media player."},
        {"busOutput", "Shows the Outputs row: the interface's hardware outputs. Each output has its own submix."},
        {"bank-", "Shows the previous bank of channels on this row, if there is one."},
        {"bank+", "Shows the next bank of channels on this row, if there is one."},
        {"track-", "Moves the bank back by one channel."},
        {"track+", "Moves the bank on by one channel."},
        {"labelSubmix", "The submix shown: the output whose mix the Inputs and Playbacks rows are showing."},
        {"trackname", "The name of the channel these settings are for. Rename Channel (F2) changes it."},
        // Strip and fader
        {"volume", "On the Inputs and Playbacks rows, how loud this channel is in the submix shown, that is, in the "
                   "output selected in the Submix list. On the Outputs row, the output's own level."},
        {"pan", "On the Inputs and Playbacks rows, where the channel sits between left and right in the submix shown. "
                "On the Outputs row, the balance of a stereo output."},
        {"mute", "Silences the channel in TotalMix FX. A muted input is still recorded by the computer: mute only "
                 "affects what you hear through the interface's outputs."},
        {"solo", "Plays only the soloed channels on the Main Out (or on the Cue output in PFL mode), so you can hear "
                 "one channel on its own. Global solo must be on for solo to work."},
        {"cue", "Outputs row: lets you listen to this output's submix on the Main Out (or the output chosen as \"Cue "
                "to\" in TotalMix FX), for example to check a headphone mix."},
        {"select", "Selects the channel. Changes to one selected channel then apply to all selected channels, as a "
                   "quick group."},
        {"micgain", "The input's preamp gain. Turn it up until the loudest parts come close to, but stay below, the "
                    "top of the level meter."},
        {"phantom", "48 volt phantom power for condenser microphones. Switch it on only for microphones that need "
                    "it, and turn the monitors down first: switching it makes a loud click."},
        {"levelLeft", "The level meter: how loud the signal is right now (left channel, or mono)."},
        {"levelRight", "The level meter of the right channel."},
        // Control Room
        {"mastervolume", "The volume of the Main Out, usually your monitor speakers, as set in TotalMix FX's Control "
                         "Room section. The interface's volume knob changes it too."},
        {"mainDim", "Lowers the Main Out by the Dim amount set in TotalMix FX, for example to talk without "
                    "changing the volume."},
        {"mainRecall", "Sets the Main Out to the stored Recall volume."},
        {"mainMono", "Mixes the Main Out down to mono, to check how a mix sounds on a single speaker."},
        {"mainSpeakerB", "Switches the Main Out signal to the outputs set up as Speaker B, for example a second pair "
                         "of monitors."},
        {"speakerBLinked", "Lets the Main Out volume control Speaker B as well."},
        {"mainMuteFx", "Mutes the reverb and echo on the Main Out."},
        {"mainExtIn", "Plays the External Input (set up in TotalMix FX) on the Main Out, for example a CD player."},
        {"mainTalkback", "Switches on talkback: the talkback microphone is heard on the outputs chosen for talkback, "
                         "and those outputs are dimmed."},
        // Global
        {"globalMute", "Turns all mutes on or off at once. The channels' Mute settings are kept, so turning it on "
                       "again brings them back."},
        {"globalSolo", "Turns all solos on or off at once, keeping the channels' Solo settings."},
        {"trim", "Trim mode: a channel's fader then changes its level in every submix at once, like a trim control, "
                 "instead of only in the submix shown."},
        {"undo", "Undoes the last change in TotalMix FX."},
        {"redo", "Redoes the change that was undone."},
        // Channel Settings
        {"gain", "The input's gain: preamp gain for microphone inputs, a digital gain for others. The range depends on "
                 "the channel and the interface."},
        {"gainRight", "The right channel's gain of a stereo input, when it should differ from the left."},
        {"instrument", "Sets the input for an instrument such as an electric guitar or bass (high impedance)."},
        {"pad", "Lowers the input's sensitivity, for very loud sources."},
        {"autoset", "Lowers the gain automatically when the signal would clip, to protect a recording."},
        {"refLevel", "The analog reference level: how hot a signal the input or output expects or sends, for "
                     "example +4 dBu or -10 dBV. The choices depend on the interface and channel."},
        {"phase", "Inverts the polarity of the channel (the left channel of a stereo pair), for example to fix two "
                  "microphones cancelling each other."},
        {"phaseRight", "Inverts the polarity of the right channel of a stereo pair."},
        {"stereo", "Joins this channel and the next into a stereo pair, or splits a pair into two mono channels."},
        {"msProc", "Mid/side processing: decodes a mid/side microphone pair into left and right."},
        {"width", "The stereo width: 1.00 is normal, 0 is mono, and negative values swap left and right."},
        {"reverbSend", "How much of the channel goes to the reverb and echo effects (FX and Snapshots tab)."},
        {"reverbReturn", "Outputs: how much of the reverb and echo is heard on this output."},
        {"loopback", "Outputs: sends what this output plays back to the computer as a recording input, for example to "
                     "record or stream a mix."},
        {"talkbackSel", "Outputs: includes this output among those that hear talkback."},
        {"noTrim", "Outputs: keeps this output's submix out of Trim mode."},
        {"recordEnable", "Arms the channel for recording with DURec, the interface's direct recording to a USB drive."},
        {"playChannel", "DURec: the track of the file that plays on this channel. 0 is off."},
        {"lowcutEnable", "Switches on the low cut, a filter that removes rumble and other low frequencies."},
        {"lowcutGrade", "How steeply the low cut removes frequencies below its frequency."},
        {"lowcutFreq", "The frequency below which the low cut removes sound."},
        {"eqEnable", "Switches on the channel's three-band equaliser."},
        {"eqType1", "The shape of band 1: a bell around its frequency, a low shelf below it, or a filter."},
        {"eqType3", "The shape of band 3: a bell around its frequency, a high shelf above it, or a filter."},
        {"compexpEnable", "Switches on the dynamics: a compressor and an expander."},
        {"compTrsh", "The level above which the compressor reduces the volume."},
        {"compRatio", "How strongly the compressor reduces the volume above the threshold: 2.0 halves the amount by "
                      "which the level goes over it."},
        {"expTrsh", "The level below which the expander makes quiet sounds quieter, for example to reduce background "
                    "noise."},
        {"expRatio", "How strongly the expander reduces the volume below its threshold."},
        {"compexpAttack", "How quickly the dynamics react when the level rises."},
        {"compexpRelease", "How quickly the dynamics let go when the level falls."},
        {"compexpGain", "Make-up gain: raises the level again after compression."},
        {"alevEnable", "Switches on auto level, which keeps the channel's level steady by turning it down when it gets "
                       "loud and up when it gets quiet."},
        {"alevMaxgain", "The most auto level may raise the level."},
        {"alevHeadroom", "How far below full scale auto level keeps the loudest parts."},
        {"alevRisetime", "How quickly auto level raises the level again after a loud passage."},
        // FX and Snapshots
        {"reverbEnable", "Switches on the reverb."},
        {"reverbType", "The kind of reverb: rooms of various sizes, special effects, envelope types and Space."},
        {"reverbPredelay", "The delay before the reverb starts."},
        {"reverbLowcut", "Removes low frequencies from the reverb."},
        {"reverbHighcut", "Removes high frequencies from the reverb."},
        {"reverbRoomscale", "The size of the room."},
        {"reverbAttack", "Envelope types: how quickly the reverb builds up."},
        {"reverbHold", "Envelope types: how long the reverb holds before it fades."},
        {"reverbRelease", "Envelope types: how long the reverb takes to fade."},
        {"reverbTime", "Space type: how long the reverb lasts."},
        {"reverbHighdamp", "Space type: how quickly high frequencies die away."},
        {"reverbSmooth", "Smooths the reverb's sound."},
        {"reverbWidth", "The stereo width of the reverb."},
        {"reverbVolume", "The level of the reverb."},
        {"echoEnable", "Switches on the echo."},
        {"echoType", "The kind of echo: Stereo Echo, Stereo Cross or Pong Echo."},
        {"echoDelaytime", "The time between echoes."},
        {"echoFeedback", "How many echoes there are: higher values repeat for longer."},
        {"echoWidth", "The stereo width of the echo."},
        {"echoVolume", "The level of the echo."},
        {"recordRecordStart", "DURec: starts recording to the USB drive."},
        {"recordPlayPause", "DURec: plays or pauses."},
        {"recordStop", "DURec: stops playing or recording."},
        {"recordState", "DURec: what the recorder is doing."},
        {"recordTime", "DURec: the recording or playing time."},
        // Room EQ
        {"leftChannel", "Applies the Room EQ settings to the left channel of the output."},
        {"rightChannel", "Applies the Room EQ settings to the right channel of the output."},
        {"reqEnable", "Switches on the Room EQ, which corrects speakers for the room: delay, volume and nine bands of "
                      "equaliser."},
        {"reqDelay", "Delays the output, to line up speakers at different distances."},
        {"reqVolumeCorr", "Corrects the output's level, to match speakers."},
    };
    return d;
}

wxString describe(const rme::ParamDef& d) {
    const auto& m = descriptions();
    if (auto it = m.find(d.name); it != m.end()) return it->second;
    // Snapshot and group buttons, and the bands of the equalisers.
    const std::string& n = d.name;
    if (n.rfind("snapshots/", 0) == 0)
        return "Loads this snapshot: a stored state of the whole mix. Every fader, mute and setting changes to what "
               "the snapshot holds.";
    if (n.rfind("muteGroups/", 0) == 0) return "Switches this mute group on or off.";
    if (n.rfind("soloGroups/", 0) == 0) return "Switches this solo group on or off.";
    if (n.rfind("faderGroups/", 0) == 0) return "Switches this fader group on or off.";
    const bool room = n.rfind("req", 0) == 0;
    const std::string eq = room ? "Room EQ" : "EQ";
    if (n.find("Type") != std::string::npos) return U8("The shape of this " + eq + " band.");
    if (n.find("Gain") != std::string::npos) return U8("How much this " + eq + " band boosts or cuts.");
    if (n.find("Freq") != std::string::npos) return U8("The frequency this " + eq + " band works around.");
    if (n.find("Q") != std::string::npos)
        return U8("How narrow this " + eq + " band is: higher values affect fewer frequencies.");
    return {};
}

wxString keys(const rme::ParamDef& d) {
    using rme::Kind;
    switch (d.kind) {
        case Kind::Fader:
            return "Up and Down Arrow change it by 0.5 dB, Page Up and Page Down by 3 dB. Home goes to the maximum, +6 "
                   "dB, and End to off." +
                   wxString(d.name == "mastervolume" ? "" : " Ctrl+Delete sets it to 0 dB.");
        case Kind::Lin:
        case Kind::Freq:
            if (d.readout == rme::Readout::Selection) return "Up and Down Arrow choose the previous or next setting.";
            if (d.readout == rme::Readout::Pan)
                return "Left and Right Arrow move it, Page Up and Page Down in bigger steps, Home and End to the ends. "
                       "Ctrl+Delete centres it.";
            {
                const bool reset = d.kind == Kind::Freq ? !std::isnan(rme::scale::freqRangeOf(d).reset)
                                                        : !std::isnan(rme::scale::rangeOf(d).reset);
                return "The arrow keys change it a step at a time, Page Up and Page Down in bigger steps, Home and End go "
                       "to the ends." +
                       wxString(reset ? " Ctrl+Delete sets it to TotalMix FX's default." : "");
            }
        case Kind::Toggle:
        case Kind::OnOff: return "Space switches it on or off.";
        case Kind::ToggleButton:
        case Kind::Trigger: return "Space or Enter presses it.";
        case Kind::Direct: return "Up and Down Arrow change the number, or type one.";
        case Kind::Text: return "It shows what TotalMix FX sends; it cannot be changed here.";
        case Kind::Level: return "Ctrl+Shift+L speaks the level of the Mixer strip with the focus.";
    }
    return {};
}

}  // namespace

wxString tabText(int tab) {
    switch (tab) {
        case 1:
            return "The mixer, as on TotalMix FX's main screen. Choose a row (Inputs, Playbacks or Outputs) and the "
                   "submix (the output whose mix you are changing), then change the channels of the bank shown, eight "
                   "at a time.\n\n"
                   "- Ctrl+1 to Ctrl+8: the first control of strip 1 to 8\n"
                   "- Ctrl+Left and Ctrl+Right: previous and next bank\n"
                   "- Alt+Up and Alt+Down: previous and next row\n"
                   "- Ctrl+Shift+S: the Submix list\n"
                   "- F2: rename the channel of the strip with the focus";
        case 2:
            return "All the settings of one channel, as in TotalMix FX's Channel Settings: gain, phantom power, "
                   "equaliser, dynamics, auto level and more. The Settings button of a Mixer strip opens its channel "
                   "here. Previous channel and Next channel move to the neighbouring channels.";
        case 3:
            return "The reverb and echo that the FX send of each channel feeds, the eight mix snapshots, the mute, "
                   "solo and fader groups, and the DURec recorder of interfaces that have one.";
        case 4:
            return "The Room EQ of the output shown: delay, volume correction and nine equaliser bands, to correct "
                   "speakers for the room. Showing this tab switches TotalMix FX to the Outputs row.";
        case 5:
            return "TotalMix FX's Control Room section: the Main Out volume and the switches for Dim, Recall, Mono, "
                   "Speaker B, Mute FX, External In and Talkback.";
        case 6:
            return "Settings that apply to the whole mixer: Global mute, Global solo and Trim gains.";
    }
    return {};
}

wxString groupText(int page, const std::string& group) {
    if (group == "Row") return "Which row of channels is shown: Inputs, Playbacks or Outputs.";
    if (group == "Navigation")
        return "Moves through the row a bank or a channel at a time, chooses the submix, and sets the first channel "
               "of the bank.";
    if (group == "Channel")
        return page == 4 ? "The output whose Room EQ is shown, and which of its channels the settings apply to."
                         : "The channel whose settings are shown, and its level meters.";
    if (group == "Fader") return "The channel's volume, pan, mute and solo, as on its Mixer strip.";
    if (group == "Settings")
        return "The channel's input and output settings. Which ones TotalMix FX offers depends on the interface and "
               "on the row.";
    if (group == "Recorder") return "DURec, the interface's direct recording to a USB drive, on interfaces that have it.";
    if (group == "Low Cut") return "A filter that removes low frequencies, such as rumble and wind noise.";
    if (group == "EQ") return "A three-band parametric equaliser for the channel.";
    if (group == "Dynamics") return "A compressor, which evens out loud peaks, and an expander, which quietens noise.";
    if (group == "Auto Level") return "Keeps the channel's level steady automatically.";
    if (group == "Reverb") return "The reverb effect, fed by each channel's FX send.";
    if (group == "Echo") return "The echo effect, fed by each channel's FX send.";
    if (group == "Snapshots")
        return "Eight stored states of the whole mix. Loading one changes every fader, mute and setting.";
    if (group == "Mute Groups" || group == "Solo Groups" || group == "Fader Groups")
        return "Groups of channels set up in TotalMix FX that mute, solo or move together. These switch each group "
               "on or off.";
    if (group == "Control Room") return tabText(5);
    if (group == "Global") return page == 1 ? tabText(6) : wxString("Global mute and solo, and undo and redo.");
    if (group.rfind("Band ", 0) == 0) return "One band of the Room EQ.";
    return {};
}

wxString stripText() {
    return "One channel of the bank shown. Its group box has the channel's name. On the Inputs and Playbacks rows "
           "the volume and pan are the channel's level and position in the submix shown; on the Outputs row they "
           "are the output's own.\n\n"
           "- Ctrl+1 to Ctrl+8: go to strip 1 to 8\n"
           "- Ctrl+Shift+L: speak its level\n"
           "- Settings button: open the channel on the Channel Settings tab\n"
           "- F2: rename the channel";
}

wxString paramText(const rme::ParamDef& d, const wxString& value, const std::string& address) {
    wxString out = describe(d);
    const wxString remark = U8(d.help);
    if (!remark.empty() && out.Find(remark) == wxNOT_FOUND) {
        if (!out.empty()) out += "\n\n";
        out += "RME's note: " + remark + ".";
    }
    if (!value.empty() && d.kind != rme::Kind::Trigger) {
        if (!out.empty()) out += "\n\n";
        out += "Now: " + value + ".";
    }
    if (d.readout == rme::Readout::Selection && !d.choices.empty()) {
        out += "\n\nChoices:";
        for (const auto& c : d.choices) out += "\n- " + U8(c);
    }
    const wxString k = keys(d);
    if (!k.empty()) out += (out.empty() ? "" : "\n\n") + k;
    out += "\n\nOSC address: " + U8(address);
    return out;
}

}  // namespace help
