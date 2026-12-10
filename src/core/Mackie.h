// A Mackie Control surface (Mackie Control Universal, Behringer X-Touch and others in Mackie
// Control mode) as a remote for TotalMix Access.
//
// The surface is connected to TotalMix Access, not to TotalMix FX: TotalMix FX never says where
// its own Mackie Control remote is, so the app could not say which channel a fader belongs to.
// Its eight faders follow the bank the Mixer tab shows (OSC page 1), and every move is sent to
// TotalMix FX over OSC.
//
// Surface handles the protocol and the mapping without any GUI or MIDI port, so it can be tested:
// the app feeds it MIDI from the surface (onMidi) and OSC from TotalMix FX (onOsc), and calls
// tick() regularly. It answers through SurfaceHost: OSC to send, MIDI to send back to the surface
// (motor faders, LEDs, display), things to say, and the navigation the app does itself.
//
// Mapping (after RME's own Mackie Control mapping, where it has one):
//   Faders 1-8: volume of the bank's strips (on Inputs and Playbacks: the sends to the submix).
//   Master fader: Main Out volume.
//   Touching a fader: says the channel and its level ("AN 3, -6.0 dB").
//   V-Pots: pan; pressing one: pan centre.
//   MUTE, SELECT: mute, select. SOLO: solo, or cue on the Outputs row.
//   REC: on the Outputs row, makes that output the submix shown.
//   Jog wheel: previous / next submix, on any row.
//   Cursor Up / Down: previous / next row. INPUTS, AUDIO TRACKS, OUTPUTS: that row.
//   Cursor Left / Right, BANK Left / Right: previous / next bank.
//   CHANNEL Left / Right, Rewind / Fast Forward: previous / next channel.
//   NAME/VALUE: says the submix, the row and the channels of the bank.
//   F1-F8: snapshots 1-8. UNDO: TotalMix FX undo.
//   EQ: global mute. PLUG-IN: global solo. STOP: dim. PLAY: talkback. PAN: mono. FLIP: speaker B.
//   Any other button says its name and that it is not used.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Osc.h"
#include "VoiceCommand.h"

namespace rme::mackie {

// ---- Protocol (Mackie Control Universal MIDI implementation) -----------------------------
// Buttons send Note On (90 nn 7F pressed, 90 nn 00 released); LEDs are set the same way.
namespace note {
constexpr int kRec = 0x00, kSolo = 0x08, kMute = 0x10, kSelect = 0x18, kVPotPush = 0x20;  // + strip 0..7
constexpr int kAssignTrack = 0x28, kAssignSend = 0x29, kAssignPan = 0x2A, kAssignPlugin = 0x2B, kAssignEq = 0x2C,
              kAssignInstrument = 0x2D;
constexpr int kBankLeft = 0x2E, kBankRight = 0x2F, kChannelLeft = 0x30, kChannelRight = 0x31;
constexpr int kFlip = 0x32, kGlobalView = 0x33, kNameValue = 0x34, kSmpteBeats = 0x35;
constexpr int kF1 = 0x36;  // .. F8 = 0x3D
constexpr int kViewMidiTracks = 0x3E, kViewInputs = 0x3F, kViewAudioTracks = 0x40, kViewAudioInstruments = 0x41,
              kViewAux = 0x42, kViewBusses = 0x43, kViewOutputs = 0x44, kViewUser = 0x45;
constexpr int kShift = 0x46, kOption = 0x47, kControl = 0x48, kAlt = 0x49;
constexpr int kUndo = 0x51;
constexpr int kRewind = 0x5B, kFastForward = 0x5C, kStop = 0x5D, kPlay = 0x5E, kRecord = 0x5F;
constexpr int kCursorUp = 0x60, kCursorDown = 0x61, kCursorLeft = 0x62, kCursorRight = 0x63;
constexpr int kFaderTouch = 0x68;  // + strip 0..7; the master fader is 0x70
constexpr int kMasterTouch = 0x70;
}  // namespace note
// Control changes from the surface: V-Pots 0x10..0x17 and the jog wheel 0x3C, relative (bit 6 set:
// anticlockwise; bits 0-5: how many steps). To the surface: V-Pot LED rings 0x30..0x37.
constexpr int kCcVPot = 0x10, kCcJog = 0x3C, kCcVPotRing = 0x30;
// Faders send and receive pitch bend, 14 bits, on MIDI channels 1-8 (strips) and 9 (master).
constexpr int kMasterFader = 8;
constexpr int kFaderMax = 16383;
constexpr int kStrips = 8;
constexpr int kLcdCell = 7;  // characters per strip on each of the two display lines

// The button's name as printed on a Mackie Control Universal ("Name/Value", "F3", "Mute 2").
// Empty for notes that are not buttons.
std::string buttonName(int noteNumber);

// What the surface sent.
struct Event {
    enum class Type { Button, Fader, Touch, VPot, Jog } type = Type::Button;
    int index = 0;      // Button: note; Fader, Touch: strip 0..7 or kMasterFader; VPot: strip 0..7
    int value = 0;      // Fader: 0..kFaderMax; VPot, Jog: steps, + clockwise, - anticlockwise
    bool down = false;  // Button, Touch: pressed / touched
};
// One complete MIDI message. Nothing for messages that are not Mackie Control input.
std::optional<Event> parse(const uint8_t* data, size_t size);
inline std::optional<Event> parse(const Bytes& b) { return parse(b.data(), b.size()); }

// Messages to the surface.
Bytes faderMessage(int fader, double position01);     // 0..7, or kMasterFader
Bytes ledMessage(int noteNumber, bool on);
Bytes ringMessage(int strip, double pan01);            // V-Pot ring, one LED at the pan position
Bytes lcdMessage(int offset, const std::string& text);  // 0..55 top line, 56..111 bottom line
// A display cell: at most kLcdCell - 1 characters (non-ASCII as '?'), padded with spaces so that
// the strips' texts stay apart.
std::string lcdCell(const std::string& text);

// ---- The surface ------------------------------------------------------------------------
enum class Nav { RowPrev, RowNext, RowInputs, RowPlaybacks, RowOutputs, BankPrev, BankNext, ChannelPrev, ChannelNext };

struct SurfaceHost {
    // Before a change is sent to TotalMix FX. False: refused (the app has said why); nothing is
    // sent, and the surface goes back to what TotalMix FX shows.
    std::function<bool()> beginChange;
    std::function<void(const OscMessage&)> sendOsc;
    std::function<void(const Bytes&)> sendMidi;
    std::function<void(const std::string&)> say;
    // TotalMix FX's answer to a change made on the surface, as "AN 3 Mute on". 'key' is the OSC
    // address: the app says the same change, under the same key, when it is not busy with a page
    // refresh, so this replaces that rather than repeating it.
    std::function<void(const std::string& key, const std::string& text)> sayChange;
    std::function<void(Nav)> navigate;
    // Snapshots and undo, which the app runs through TotalMix FX's page 3.
    std::function<void(const voice::Command&)> run;
};

class Surface {
public:
    explicit Surface(SurfaceHost host);

    void setBankSize(int strips);  // 1..8
    // The submixes the app has learned: (the /setSubmix value, the name), in TotalMix FX's order.
    void setSubmixes(std::vector<std::pair<int, std::string>> submixes);

    void onMidi(const uint8_t* data, size_t size, int64_t nowMs);
    void onMidi(const Bytes& b, int64_t nowMs) { onMidi(b.data(), b.size(), nowMs); }
    // Every message received from TotalMix FX. Only page 1 is used.
    void onOsc(const OscMessage& m);
    // Sends fader and pan moves (at most one per strip each time) and brings the surface's faders,
    // LEDs and display up to date. Call about every 20 ms.
    void tick(int64_t nowMs);
    // Sends the whole state at the next tick (the surface has just been connected).
    void refresh();

    // "Submix Phones 1/2, Inputs row, channels AN 1 to AN 8".
    std::string position() const;
    int row() const { return row_; }  // 0 Inputs, 1 Playbacks, 2 Outputs; -1 not known yet
    const std::string& submix() const { return submix_; }
    std::string stripName(int strip) const;  // as said: the name, or "Channel 3"

private:
    struct Strip {
        std::string name;
        bool haveName = false;
        float volume = 0.0f;
        bool haveVolume = false;
        float pan = 0.5f;
        bool mute = false, solo = false, cue = false, select = false;
        bool touched = false;
        int64_t movedMs = -1000000;  // the fader was last moved on the surface
        std::optional<float> sendVolume, sendPan;
    };

    void onButton(int n);
    void onTouch(int fader, bool down, int64_t nowMs);
    void onFader(int fader, int value, int64_t nowMs);
    void onVPot(int strip, int steps);
    void onJog(int steps);
    void stepSubmix(int steps);
    void chooseSubmix(int index);  // index into submixes_
    void toggle(const std::string& address, bool current);  // OnOff strip buttons
    void trigger(const std::string& address);                // Toggle parameters: 1.0 toggles
    bool begin();
    void send(const OscMessage& m);
    void say(const std::string& text);
    void sendLed(int noteNumber, bool on);
    void render(int64_t nowMs);
    void confirm(const std::string& address, const std::string& text);
    bool active(int strip) const { return strip >= 0 && strip < bankSize_; }
    int submixIndex() const;  // of submix_ in submixes_, or -1

    SurfaceHost host_;
    int bankSize_ = kStrips;
    std::array<Strip, kStrips> strips_{};
    Strip master_;
    int row_ = -1;
    std::string submix_;
    std::vector<std::pair<int, std::string>> submixes_;
    bool globalMute_ = false, globalSolo_ = false, dim_ = false, talkback_ = false, mono_ = false, speakerB_ = false;
    int64_t nowMs_ = 0;
    // Jog wheel steps not acted on yet: a fast turn becomes one submix change per tick.
    int pendingJog_ = 0;
    // The submix last chosen here (index into submixes_), until TotalMix FX shows it.
    int chosenIndex_ = -1;
    int64_t chosenMs_ = 0;
    // Addresses changed from the surface, and until when TotalMix FX's answers are said.
    std::map<std::string, int64_t> awaiting_;

    // What the surface shows, to send only changes. -1: not sent yet.
    std::array<int, kStrips + 1> faderSent_{};
    std::array<int, kStrips> ringSent_{};
    std::array<int, 128> ledSent_{};
    std::string lcdSent_[2];
};

}  // namespace rme::mackie
