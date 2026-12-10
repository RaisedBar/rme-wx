#include "Mackie.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "Params.h"
#include "Scale.h"

namespace rme::mackie {

namespace {

// After the surface moved a fader (and after it is let go), TotalMix FX's echoes are not sent back
// to the motor for this long, so the fader does not fight the hand on surfaces without touch.
constexpr int64_t kHoldMs = 400;
// A submix chosen with the jog wheel counts as the current one until TotalMix FX has said so.
constexpr int64_t kSubmixPendingMs = 1500;
constexpr float kPanStep = 0.01f;
// TotalMix FX's answers to a change from the surface are said for this long.
constexpr int64_t kAwaitMs = 1500;  // per V-Pot step: L100 to R100 in 100 steps
// Two presses of shift at most this far apart are a double tap.
constexpr int64_t kDoubleTapMs = 400;

// Index: pad - 1. Pad 8 (index 7) is the shift pad.
const char* const kPadJobs[bsp::kPads] = {
    "previous bank", "next bank", "previous submix", "next submix", "dim", "mono", "global mute", "",
    "Inputs row", "Playbacks row", "Outputs row", "move the bank back one channel", "move the bank on one channel",
    "TotalMix FX undo", "Main out volume down", "Main out volume up"};
const char* const kShiftPadJobs[bsp::kPads] = {
    "previous row", "next row", "say the submix", "say the row and the channels", "talkback", "speaker B",
    "global solo", "", "load snapshot 1", "load snapshot 2", "load snapshot 3", "load snapshot 4",
    "load snapshot 5", "load snapshot 6", "load snapshot 7", "load snapshot 8"};

const char* const kRowNames[3] = {"Inputs", "Playbacks", "Outputs"};

// "/1/volume3" with prefix "/1/volume" -> 3; 0 if the rest is not a strip number 1..8.
int stripNumber(const std::string& address, const std::string& prefix) {
    if (address.size() <= prefix.size() || address.compare(0, prefix.size(), prefix) != 0) return 0;
    int n = 0;
    for (size_t i = prefix.size(); i < address.size(); ++i) {
        const char c = address[i];
        if (c < '0' || c > '9') return 0;
        n = n * 10 + (c - '0');
        if (n > kStrips) return 0;
    }
    return n;
}

int faderPosition(double v) { return static_cast<int>(std::lround(std::clamp(v, 0.0, 1.0) * kFaderMax)); }

std::string shortDb(float volume) {
    const double db = scale::faderToDb(volume);
    if (db <= scale::kFaderMinDb + 0.01) return "-inf";
    char buf[16];
    const double r = std::round(db * 10.0) / 10.0;
    std::snprintf(buf, sizeof buf, "%+.1f", r == 0.0 ? 0.0 : r);
    return buf;
}

}  // namespace

std::string buttonName(int n) {
    auto numbered = [](const char* what, int i) { return std::string(what) + " " + std::to_string(i + 1); };
    if (n >= note::kRec && n < note::kRec + 8) return numbered("Rec", n - note::kRec);
    if (n >= note::kSolo && n < note::kSolo + 8) return numbered("Solo", n - note::kSolo);
    if (n >= note::kMute && n < note::kMute + 8) return numbered("Mute", n - note::kMute);
    if (n >= note::kSelect && n < note::kSelect + 8) return numbered("Select", n - note::kSelect);
    if (n >= note::kVPotPush && n < note::kVPotPush + 8) return numbered("V-Pot push", n - note::kVPotPush);
    if (n >= note::kF1 && n < note::kF1 + 8) return "F" + std::to_string(n - note::kF1 + 1);
    if (n >= note::kFaderTouch && n < note::kFaderTouch + 8) return numbered("Fader touch", n - note::kFaderTouch);
    static const std::pair<int, const char*> names[] = {
        {0x28, "Track"},         {0x29, "Send"},          {0x2A, "Pan"},           {0x2B, "Plug-in"},
        {0x2C, "EQ"},            {0x2D, "Instrument"},    {0x2E, "Bank left"},     {0x2F, "Bank right"},
        {0x30, "Channel left"},  {0x31, "Channel right"}, {0x32, "Flip"},          {0x33, "Global view"},
        {0x34, "Name/Value"},    {0x35, "SMPTE/Beats"},   {0x3E, "MIDI tracks"},   {0x3F, "Inputs"},
        {0x40, "Audio tracks"},  {0x41, "Audio instruments"}, {0x42, "Aux"},       {0x43, "Busses"},
        {0x44, "Outputs"},       {0x45, "User"},          {0x46, "Shift"},         {0x47, "Option"},
        {0x48, "Control"},       {0x49, "Alt"},           {0x4A, "Read"},          {0x4B, "Write"},
        {0x4C, "Trim"},          {0x4D, "Touch"},         {0x4E, "Latch"},         {0x4F, "Group"},
        {0x50, "Save"},          {0x51, "Undo"},          {0x52, "Cancel"},        {0x53, "Enter"},
        {0x54, "Marker"},        {0x55, "Nudge"},         {0x56, "Cycle"},         {0x57, "Drop"},
        {0x58, "Replace"},       {0x59, "Click"},         {0x5A, "Solo"},          {0x5B, "Rewind"},
        {0x5C, "Fast forward"},  {0x5D, "Stop"},          {0x5E, "Play"},          {0x5F, "Record"},
        {0x60, "Cursor up"},     {0x61, "Cursor down"},   {0x62, "Cursor left"},   {0x63, "Cursor right"},
        {0x64, "Zoom"},          {0x65, "Scrub"},         {0x66, "User switch A"}, {0x67, "User switch B"},
        {0x70, "Master fader touch"},
    };
    for (const auto& [num, name] : names)
        if (num == n) return name;
    return {};
}

std::optional<Event> parse(const uint8_t* d, size_t size) {
    if (!d || size < 3) return std::nullopt;
    const int status = d[0] & 0xF0, channel = d[0] & 0x0F;
    Event e;
    switch (status) {
        case 0x80:
        case 0x90: {
            const int n = d[1] & 0x7F;
            const bool down = status == 0x90 && (d[2] & 0x7F) > 0;
            if (n >= note::kFaderTouch && n <= note::kMasterTouch) {
                e.type = Event::Type::Touch;
                e.index = n == note::kMasterTouch ? kMasterFader : n - note::kFaderTouch;
            } else {
                e.type = Event::Type::Button;
                e.index = n;
            }
            e.down = down;
            return e;
        }
        case 0xB0: {
            const int cc = d[1] & 0x7F, v = d[2] & 0x7F;
            const int steps = (v & 0x40) ? -(v & 0x3F) : (v & 0x3F);
            if (cc >= kCcVPot && cc < kCcVPot + kStrips) {
                e.type = Event::Type::VPot;
                e.index = cc - kCcVPot;
            } else if (cc == kCcJog) {
                e.type = Event::Type::Jog;
            } else {
                return std::nullopt;
            }
            e.value = steps;
            return e;
        }
        case 0xE0:
            if (channel > kMasterFader) return std::nullopt;
            e.type = Event::Type::Fader;
            e.index = channel;
            e.value = (d[1] & 0x7F) | ((d[2] & 0x7F) << 7);
            return e;
        default: return std::nullopt;
    }
}

Bytes faderMessage(int fader, double position01) {
    const int v = faderPosition(position01);
    return {static_cast<uint8_t>(0xE0 | (fader & 0x0F)), static_cast<uint8_t>(v & 0x7F),
            static_cast<uint8_t>((v >> 7) & 0x7F)};
}

Bytes ledMessage(int noteNumber, bool on) {
    return {0x90, static_cast<uint8_t>(noteNumber & 0x7F), static_cast<uint8_t>(on ? 0x7F : 0x00)};
}

Bytes ringMessage(int strip, double pan01) {
    // Mode 0 (a single LED), positions 1..11 from left to right.
    const int pos = 1 + static_cast<int>(std::lround(std::clamp(pan01, 0.0, 1.0) * 10.0));
    return {0xB0, static_cast<uint8_t>(kCcVPotRing + (strip & 7)), static_cast<uint8_t>(pos)};
}

Bytes lcdMessage(int offset, const std::string& text) {
    Bytes b = {0xF0, 0x00, 0x00, 0x66, 0x14, 0x12, static_cast<uint8_t>(std::clamp(offset, 0, 111))};
    for (char c : text) b.push_back(static_cast<uint8_t>(c) & 0x7F);
    b.push_back(0xF7);
    return b;
}

std::string lcdCell(const std::string& text) {
    std::string out;
    for (size_t i = 0; i < text.size() && out.size() < kLcdCell - 1; ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c >= 0x80) {
            while (i + 1 < text.size() && (static_cast<unsigned char>(text[i + 1]) & 0xC0) == 0x80) ++i;  // one '?' per character
            out += '?';
        } else {
            out += c < 0x20 ? ' ' : static_cast<char>(c);
        }
    }
    out.resize(kLcdCell, ' ');
    return out;
}

// ---- Surface ----------------------------------------------------------------------------

Surface::Surface(SurfaceHost host) : host_(std::move(host)) { refresh(); }

void Surface::setModel(Model model) {
    model_ = model;
    refresh();
}

void Surface::setBankSize(int strips) { bankSize_ = std::clamp(strips, 1, kStrips); }

void Surface::setSubmixes(std::vector<std::pair<int, std::string>> submixes) { submixes_ = std::move(submixes); }

void Surface::refresh() {
    faderSent_.fill(-1);
    ringSent_.fill(-1);
    ledSent_.fill(-1);
    lcdSent_[0] = lcdSent_[1] = "\x01";  // differs from any text
    knobLast_.fill(-1);  // a knob's first reading after (re)connecting only says its channel
    mid_.fill(-1000000);
    knobsWrong_ = false;
    prefix_.clear();
    topTurned_.fill(false);
    shiftDown_ = shiftUsed_ = tapPending_ = false;
}

void Surface::toggleHelp() {
    help_ = !help_;
    const std::string shift = model_ == Model::BeatStepPro ? "pad 8" : "Shift";
    say(help_ ? "Help mode on: controls say what they do and change nothing. Press " + shift +
                    " twice to leave."
              : std::string("Help mode off"));
}

std::string Surface::stripName(int strip) const {
    if (strip == kMasterFader) return "Main out";
    if (strip < 0 || strip >= kStrips) return {};
    const Strip& s = strips_[static_cast<size_t>(strip)];
    return s.name.empty() ? "Channel " + std::to_string(strip + 1) : s.name;  // as the Mixer tab says it
}

std::string Surface::position() const {
    const std::string rest = rowAndChannels();
    return (submix_.empty() ? std::string("Submix not known yet") : "Submix " + submix_) + (rest.empty() ? "" : ", " + rest);
}

std::string Surface::rowAndChannels() const {
    std::string text;
    auto add = [&text](const std::string& part) {
        if (part.empty()) return;
        if (!text.empty()) text += ", ";
        text += part;
    };
    add(row_ >= 0 ? std::string(kRowNames[row_]) + " row" : std::string());
    std::string first, last;
    for (int i = 0; i < bankSize_; ++i) {
        const std::string& n = strips_[static_cast<size_t>(i)].name;
        if (n.empty()) continue;
        if (first.empty()) first = n;
        last = n;
    }
    if (!first.empty()) add(first == last ? "channel " + first : "channels " + first + " to " + last);
    return text;
}

bool Surface::begin() { return !host_.beginChange || host_.beginChange(); }

void Surface::send(const OscMessage& m) {
    if (m.address != kSetSubmix) awaiting_[m.address] = nowMs_ + kAwaitMs;  // the app says the new submix itself
    if (host_.sendOsc) host_.sendOsc(m);
}

void Surface::confirm(const std::string& address, const std::string& text) {
    const auto it = awaiting_.find(address);
    if (it == awaiting_.end()) return;
    if (nowMs_ > it->second) {
        awaiting_.erase(it);
        return;
    }
    if (host_.sayChange) host_.sayChange(address, text);
}

void Surface::say(const std::string& text) {
    if (text.empty()) return;
    const std::string full = prefix_ + text;
    prefix_.clear();
    if (host_.say) host_.say(full);
}

int Surface::submixIndex() const {
    for (size_t i = 0; i < submixes_.size(); ++i)
        if (submixes_[i].second == submix_) return static_cast<int>(i);
    return -1;
}

// ---- From TotalMix FX ---------------------------------------------------------------------

void Surface::onOsc(const OscMessage& m) {
    const std::string& a = m.address;
    if (a.size() < 4 || a.compare(0, 3, "/1/") != 0) return;
    auto number = [&m]() { return m.hasNumber() ? m.number() : 0.0f; };
    if (int n = stripNumber(a, "/1/volume")) {
        if (!m.hasNumber()) return;
        Strip& s = strips_[static_cast<size_t>(n - 1)];
        // A BeatStep Pro knob changes the volume step by step from what the app has: an echo of an
        // earlier step, arriving after a later one was sent, would undo that step.
        const bool turning = model_ == Model::BeatStepPro && s.haveVolume && nowMs_ - s.movedMs < kHoldMs;
        if (!turning) s.volume = number();
        s.haveVolume = true;
        confirm(a, stripName(n - 1) + " Volume " + scale::formatDb(scale::faderToDb(s.volume)));
        return;
    }
    if (int n = stripNumber(a, "/1/pan")) {
        if (!m.hasNumber()) return;
        strips_[static_cast<size_t>(n - 1)].pan = number();
        confirm(a, stripName(n - 1) + " Pan " + scale::formatPan(number()));
        return;
    }
    if (int n = stripNumber(a, "/1/trackname")) {
        Strip& s = strips_[static_cast<size_t>(n - 1)];
        std::string name = m.hasString() ? m.text() : std::string();
        while (!name.empty() && name.back() == ' ') name.pop_back();
        while (!name.empty() && name.front() == ' ') name.erase(0, 1);
        // Another channel now: answers about the one before must not be said under its name.
        if (s.haveName && name != s.name) awaiting_.clear();
        s.name = name;
        s.haveName = true;
        return;
    }
    struct StripToggle {
        const char* prefix;
        const char* label;
        bool Strip::*member;
    };
    static const StripToggle toggles[] = {{"/1/mute/1/", "Mute", &Strip::mute},
                                          {"/1/solo/1/", "Solo", &Strip::solo},
                                          {"/1/cue/1/", "Cue", &Strip::cue},
                                          {"/1/select/1/", "Select", &Strip::select}};
    for (const auto& t : toggles)
        if (int n = stripNumber(a, t.prefix)) {
            if (!m.hasNumber()) return;
            const bool on = number() >= 0.5f;
            strips_[static_cast<size_t>(n - 1)].*t.member = on;
            confirm(a, stripName(n - 1) + " " + t.label + (on ? " on" : " off"));
            return;
        }
    if (a == "/1/mastervolume") {
        if (!m.hasNumber()) return;
        master_.volume = number();
        master_.haveVolume = true;
        confirm(a, "Main out volume " + scale::formatDb(scale::faderToDb(master_.volume)));
        return;
    }
    if (a == "/1/labelSubmix") {
        std::string name = m.hasString() ? scale::tidyDisplayText(m.text()) : std::string();
        while (!name.empty() && name.back() == ' ') name.pop_back();
        if (!name.empty()) submix_ = name;
        return;
    }
    static const char* const rows[3] = {"/1/busInput", "/1/busPlayback", "/1/busOutput"};
    for (int r = 0; r < 3; ++r)
        if (a == rows[r]) {
            if (number() >= 0.5f) row_ = r;
            return;
        }
    struct Flag {
        const char* address;
        const char* label;  // as on the Control Room and Global tabs
        bool Surface::*member;
    };
    static const Flag flags[] = {{"/1/globalMute", "Global mute", &Surface::globalMute_},
                                 {"/1/globalSolo", "Global solo", &Surface::globalSolo_},
                                 {"/1/mainDim", "Dim", &Surface::dim_},
                                 {"/1/mainTalkback", "Talkback", &Surface::talkback_},
                                 {"/1/mainMono", "Mono", &Surface::mono_},
                                 {"/1/mainSpeakerB", "Speaker B", &Surface::speakerB_}};
    for (const auto& f : flags)
        if (a == f.address) {
            if (!m.hasNumber()) return;
            const bool on = number() >= 0.5f;
            this->*f.member = on;
            confirm(a, std::string(f.label) + (on ? " on" : " off"));
            return;
        }
}

// ---- From the surface ---------------------------------------------------------------------

void Surface::onMidi(const uint8_t* data, size_t size, int64_t nowMs) {
    // A BeatStep Pro sends its buttons and top knobs on channel 1. If an interface merges ports, its
    // sequencers may share the port: notes on other channels must not solo or mute.
    if (model_ == Model::BeatStepPro && size > 0 && (data[0] & 0xF0) != 0xE0 && (data[0] & 0x0F) != 0) return;
    if (model_ == Model::BeatStepPro && size >= 3 && data[0] == 0xB0) {
        // A Control Mode knob (KNOBS off) on a port shared with the pads: 64, then 63 or 65.
        const int cc = data[1] & 0x7F;
        if ((data[2] & 0x7F) == 64) {
            nowMs_ = nowMs;
            mid_[static_cast<size_t>(cc)] = nowMs;
            knobsNotMackie();
            return;
        }
        if (nowMs - mid_[static_cast<size_t>(cc)] < 50) return;
    }
    const auto e = parse(data, size);
    if (!e) return;
    nowMs_ = nowMs;
    // A Mackie Control knob message after the knobs were seen outside Mackie mode: KNOBS is on now.
    if (model_ == Model::BeatStepPro && knobsWrong_ && (e->type == Event::Type::Fader || e->type == Event::Type::VPot)) {
        knobsWrong_ = false;
        prefix_ = "Mackie mode on. ";
    }
    switch (e->type) {
        case Event::Type::Button:
            if (e->down) onButton(e->index);
            break;
        case Event::Type::Touch: onTouch(e->index, e->down, nowMs); break;
        case Event::Type::Fader:
            if (model_ == Model::BeatStepPro && e->index < kStrips)
                onKnob(e->index, e->value);
            else
                onFader(e->index, e->value, nowMs);
            break;
        case Event::Type::VPot: onVPot(e->index, e->value); break;
        case Event::Type::Jog: onJog(e->value); break;
    }
    if (!prefix_.empty()) {  // nothing else was said
        prefix_.clear();
        say("Mackie mode on");
    }
}

void Surface::knobsNotMackie() {
    knobsWrong_ = true;
    if (nowMs_ - knobsWrongSaidMs_ < 5000) return;  // a turn sends many: say it now and then
    knobsWrongSaidMs_ = nowMs_;
    say((name_.empty() ? std::string() : name_ + ": ") +
        "the knobs are not in Mackie mode. In Control Mode, press KNOBS.");
}

void Surface::onTouch(int fader, bool down, int64_t nowMs) {
    const bool master = fader == kMasterFader;
    Strip& s = master ? master_ : strips_[static_cast<size_t>(std::clamp(fader, 0, kStrips - 1))];
    s.touched = down;
    if (!down) {
        s.movedMs = nowMs;  // back to TotalMix FX's value once the last echoes are in
        return;
    }
    if (!master && !active(fader)) {
        say("No channel: the bank has " + std::to_string(bankSize_) + " strips");
        return;
    }
    std::string text = stripName(fader);
    if (s.haveVolume) text += ", " + scale::formatDb(scale::faderToDb(s.volume));
    say(text);
}

void Surface::onFader(int fader, int value, int64_t nowMs) {
    const bool master = fader == kMasterFader;
    if (!master && !active(fader)) return;
    Strip& s = master ? master_ : strips_[static_cast<size_t>(fader)];
    if (help_) {
        // Said when it starts to move, not for every step; the motor puts it back afterwards.
        if (nowMs - s.movedMs >= kHoldMs)
            say((master ? std::string("Master fader: Main out volume")
                        : "Fader " + std::to_string(fader + 1) + ": volume of " + stripName(fader)) +
                (s.haveVolume ? ", now " + scale::formatDb(scale::faderToDb(s.volume)) : std::string()));
        s.movedMs = nowMs;
        faderSent_[static_cast<size_t>(fader)] = -1;
        return;
    }
    if (!begin()) {
        // Refused: the motor goes back to where TotalMix FX has the fader.
        faderSent_[static_cast<size_t>(fader)] = -1;
        s.movedMs = -1000000;
        return;
    }
    s.volume = static_cast<float>(value) / kFaderMax;
    s.sendVolume = s.volume;
    s.movedMs = nowMs;
}

void Surface::onVPot(int strip, int steps) {
    if (help_) {
        const std::string name = (model_ == Model::BeatStepPro ? "Top knob " : "V-Pot ") + std::to_string(strip + 1);
        say(active(strip) ? name + ": pan of " + stripName(strip) + ", now " +
                                scale::formatPan(strips_[static_cast<size_t>(strip)].pan)
                          : name + ": no channel");
        return;
    }
    if (model_ == Model::BeatStepPro && !topTurned_[static_cast<size_t>(strip)]) {
        // No touch to say which channel it is on: the first turn says that and changes nothing.
        topTurned_[static_cast<size_t>(strip)] = true;
        say(active(strip) ? stripName(strip) + ", pan " + scale::formatPan(strips_[static_cast<size_t>(strip)].pan)
                          : "No channel: the bank has " + std::to_string(bankSize_) + " strips");
        return;
    }
    if (!active(strip) || steps == 0 || !begin()) return;
    Strip& s = strips_[static_cast<size_t>(strip)];
    s.pan = std::clamp(s.pan + static_cast<float>(steps) * kPanStep, 0.0f, 1.0f);
    s.sendPan = s.pan;
}

void Surface::onKnob(int strip, int value) {
    int& last = knobLast_[static_cast<size_t>(strip)];
    const int before = last;
    last = value;
    if (!active(strip)) {
        if (before < 0) say("No channel: the bank has " + std::to_string(bankSize_) + " strips");
        return;
    }
    Strip& s = strips_[static_cast<size_t>(strip)];
    if (help_) {
        say("Bottom knob " + std::to_string(strip + 1) + ": volume of " + stripName(strip) +
            (s.haveVolume ? ", now " + scale::formatDb(scale::faderToDb(s.volume)) : std::string()));
        return;
    }
    if (before < 0 || !s.haveVolume) {
        // Which way it was turned is not known yet: say where it is, as touching a fader does.
        say(stripName(strip) + ", " +
            (s.haveVolume ? scale::formatDb(scale::faderToDb(s.volume)) : std::string("level not known yet")));
        return;
    }
    int delta = value - before;
    // At either end the knob repeats its end value for each further click.
    if (delta == 0) delta = value < (kFaderMax + 1) / 2 ? -bsp::kKnobClick : bsp::kKnobClick;
    if (!begin()) return;
    const float v = std::clamp(s.volume + static_cast<float>(delta) / kFaderMax, 0.0f, 1.0f);
    if (v == s.volume) return;  // already at the end of the fader
    s.volume = v;
    s.sendVolume = v;
    s.movedMs = nowMs_;
}

void Surface::onPadMidi(const uint8_t* d, size_t size, int64_t nowMs) {
    if (model_ != Model::BeatStepPro || !d || size < 3 || d[0] != 0xB0) return;  // control change, channel 1
    const int cc = d[1] & 0x7F, value = d[2] & 0x7F;
    nowMs_ = nowMs;
    int pad = -1;
    if (cc >= bsp::kPadCc && cc < bsp::kPadCc + 8) pad = cc - bsp::kPadCc;
    if (cc >= bsp::kTopPadCc && cc < bsp::kTopPadCc + 8) pad = 8 + cc - bsp::kTopPadCc;
    if (pad >= 0) {
        onPad(pad, value > 0);
        return;
    }
    // A knob in Control Mode without KNOBS sends 64 and then 63 or 65. (Pads and the transport
    // buttons send 127 and 0.)
    if (value == 64) knobsNotMackie();
}

void Surface::onPad(int pad, bool down) {
    if (pad == bsp::kShiftPad) {
        if (down) {
            shiftDown_ = true;
            shiftUsed_ = false;
            if (tapPending_ && nowMs_ - tapMs_ <= kDoubleTapMs) {
                tapPending_ = false;
                shiftUsed_ = true;  // its release is not another tap
                toggleHelp();
            }
        } else {
            if (shiftDown_ && !shiftUsed_) {
                // Tapped on its own: said at tick() unless a second tap follows.
                tapPending_ = true;
                tapMs_ = nowMs_;
            }
            shiftDown_ = false;
        }
        return;
    }
    if (!down) return;
    const bool shift = shiftDown_;
    if (shift) shiftUsed_ = true;
    if (help_) {
        const std::string name = "Pad " + std::to_string(pad + 1);
        if (shift)
            say("Pad 8 and " + name + ": " + kShiftPadJobs[pad]);
        else
            say(name + ": " + kPadJobs[pad] + ". With pad 8 held: " + kShiftPadJobs[pad]);
        return;
    }
    auto nav = [this](Nav where) {
        if (host_.navigate) host_.navigate(where);
    };
    switch (pad) {
        case 0: nav(shift ? Nav::RowPrev : Nav::BankPrev); return;
        case 1: nav(shift ? Nav::RowNext : Nav::BankNext); return;
        case 2:
            if (shift)
                say(submix_.empty() ? std::string("Submix not known yet") : "Submix " + submix_);
            else
                pendingJog_ -= 1;
            return;
        case 3:
            if (shift) {
                const std::string where = rowAndChannels();
                say(where.empty() ? std::string("Row not known yet") : where);
            } else {
                pendingJog_ += 1;
            }
            return;
        case 4: trigger(shift ? "/1/mainTalkback" : "/1/mainDim"); return;
        case 5: trigger(shift ? "/1/mainSpeakerB" : "/1/mainMono"); return;
        case 6: trigger(shift ? "/1/globalSolo" : "/1/globalMute"); return;
        default: break;
    }
    if (shift) {  // top row with pad 8: snapshots 1-8
        voice::Command c;
        c.action = voice::Action::Snapshot;
        c.snapshot = pad - 7;
        if (host_.run) host_.run(c);
        return;
    }
    switch (pad) {
        case 8: nav(Nav::RowInputs); return;
        case 9: nav(Nav::RowPlaybacks); return;
        case 10: nav(Nav::RowOutputs); return;
        case 11: nav(Nav::ChannelPrev); return;
        case 12: nav(Nav::ChannelNext); return;
        case 13: {
            voice::Command c;
            c.action = voice::Action::Undo;
            if (host_.run) host_.run(c);
            return;
        }
        case 14: stepMainVolume(-bsp::kMainStepDb); return;
        case 15: stepMainVolume(bsp::kMainStepDb); return;
        default: return;
    }
}

void Surface::stepMainVolume(double db) {
    if (!master_.haveVolume) {
        say("Main out level not known yet");
        return;
    }
    const double now = scale::faderToDb(master_.volume);
    const float v = static_cast<float>(scale::dbToFader(std::clamp(now + db, scale::kFaderMinDb, scale::kFaderMaxDb)));
    if (v == master_.volume) {
        say("Main out volume " + scale::formatDb(now) + (db > 0 ? ", highest" : ", lowest"));
        return;
    }
    if (!begin()) return;
    master_.volume = v;
    master_.sendVolume = v;
    master_.movedMs = nowMs_;
}

void Surface::onJog(int steps) {
    if (help_)
        say("Jog wheel: previous or next submix");
    else
        pendingJog_ += steps;
}

void Surface::stepSubmix(int steps) {
    if (submixes_.empty()) {
        say("The submix names are not known yet. Wait until TotalMix Access has learned them.");
        return;
    }
    const int last = static_cast<int>(submixes_.size()) - 1;
    const int current = chosenIndex_ >= 0 ? chosenIndex_ : submixIndex();
    const int target = current < 0 ? (steps > 0 ? 0 : last) : std::clamp(current + steps, 0, last);
    if (target == current) {
        say("Submix " + submixes_[static_cast<size_t>(target)].second + (steps > 0 ? ", last" : ", first"));
        return;
    }
    chooseSubmix(target);
}

void Surface::chooseSubmix(int index) {
    if (index < 0 || index >= static_cast<int>(submixes_.size())) return;
    const auto& [value, name] = submixes_[static_cast<size_t>(index)];
    if (name == submix_ && chosenIndex_ < 0) {
        say("Submix " + name);  // TotalMix FX will not say it again
        return;
    }
    if (!begin()) return;
    chosenIndex_ = index;
    chosenMs_ = nowMs_;
    // TotalMix FX answers with the new /1/labelSubmix, and the app says the name.
    send(OscMessage::withFloat(kSetSubmix, static_cast<float>(value)));
}

void Surface::toggle(const std::string& address, bool current) {
    if (!begin()) return;
    send(OscMessage::withFloat(address, current ? 0.0f : 1.0f));
}

void Surface::trigger(const std::string& address) {
    if (!begin()) return;
    send(OscMessage::withFloat(address, 1.0f));
}

void Surface::onButton(int n) {
    if (n == note::kShift) {
        if (nowMs_ - shiftPressMs_ <= kDoubleTapMs) {
            shiftPressMs_ = -1000000;
            toggleHelp();
        } else {
            shiftPressMs_ = nowMs_;
        }
        return;
    }
    if (help_) {
        say(buttonHelp(n));
        return;
    }
    auto strip = [n](int base) { return n >= base && n < base + kStrips ? n - base : -1; };
    auto nav = [this](Nav where) {
        if (host_.navigate) host_.navigate(where);
    };
    if (int i = strip(note::kRec); i >= 0) {
        if (!active(i)) return;
        if (row_ != 2) {
            say("Rec chooses the submix on the Outputs row. Turn the jog wheel to choose one on any row.");
            return;
        }
        const std::string& name = strips_[static_cast<size_t>(i)].name;
        for (size_t k = 0; k < submixes_.size(); ++k)
            if (!name.empty() && submixes_[k].second == name) {
                chooseSubmix(static_cast<int>(k));
                return;
            }
        say(submixes_.empty() ? "The submix names are not known yet. Wait until TotalMix Access has learned them."
                              : stripName(i) + " is not a submix");
        return;
    }
    auto address = [](const char* what, int i) { return std::string("/1/") + what + "/1/" + std::to_string(i + 1); };
    if (int i = strip(note::kSolo); i >= 0) {
        if (!active(i)) return;
        const Strip& s = strips_[static_cast<size_t>(i)];
        if (row_ == 2)
            toggle(address("cue", i), s.cue);  // outputs have cue instead of solo
        else
            toggle(address("solo", i), s.solo);
        return;
    }
    if (int i = strip(note::kMute); i >= 0) {
        if (active(i)) toggle(address("mute", i), strips_[static_cast<size_t>(i)].mute);
        return;
    }
    if (int i = strip(note::kSelect); i >= 0) {
        if (active(i)) toggle(address("select", i), strips_[static_cast<size_t>(i)].select);
        return;
    }
    if (int i = strip(note::kVPotPush); i >= 0) {
        if (!active(i) || !begin()) return;
        Strip& s = strips_[static_cast<size_t>(i)];
        s.pan = 0.5f;
        s.sendPan = s.pan;
        return;
    }
    if (n >= note::kF1 && n < note::kF1 + 8) {
        voice::Command c;
        c.action = voice::Action::Snapshot;
        c.snapshot = n - note::kF1 + 1;
        if (host_.run) host_.run(c);
        return;
    }
    switch (n) {
        case note::kUndo: {
            voice::Command c;
            c.action = voice::Action::Undo;
            if (host_.run) host_.run(c);
            return;
        }
        case note::kCursorUp: nav(Nav::RowPrev); return;
        case note::kCursorDown: nav(Nav::RowNext); return;
        case note::kViewInputs: nav(Nav::RowInputs); return;
        case note::kViewAudioTracks: nav(Nav::RowPlaybacks); return;
        case note::kViewOutputs: nav(Nav::RowOutputs); return;
        case note::kBankLeft:
        case note::kCursorLeft: nav(Nav::BankPrev); return;
        case note::kBankRight:
        case note::kCursorRight: nav(Nav::BankNext); return;
        case note::kChannelLeft:
        case note::kRewind: nav(Nav::ChannelPrev); return;
        case note::kChannelRight:
        case note::kFastForward: nav(Nav::ChannelNext); return;
        case note::kNameValue: say(position()); return;
        case note::kAssignEq: trigger("/1/globalMute"); return;
        case note::kAssignPlugin: trigger("/1/globalSolo"); return;
        case note::kStop: trigger("/1/mainDim"); return;
        case note::kPlay: trigger("/1/mainTalkback"); return;
        case note::kAssignPan: trigger("/1/mainMono"); return;
        case note::kFlip: trigger("/1/mainSpeakerB"); return;
        default: break;
    }
    const std::string name = buttonName(n);
    if (!name.empty()) say(name + ", not used");
}

std::string Surface::buttonHelp(int n) const {
    std::string name = buttonName(n);
    if (name.empty()) name = "Note " + std::to_string(n);
    auto strip = [n](int base) { return n >= base && n < base + kStrips ? n - base : -1; };
    // The BeatStep Pro's step buttons: odd ones are Solo 1-8, even ones Mute 1-8.
    if (model_ == Model::BeatStepPro) {
        if (int i = strip(note::kSolo); i >= 0) name = "Step " + std::to_string(2 * i + 1);
        if (int i = strip(note::kMute); i >= 0) name = "Step " + std::to_string(2 * i + 2);
    }
    auto onStrip = [&](int i, const std::string& what) {
        return name + ": " + (active(i) ? what + " " + stripName(i) : std::string("no channel"));
    };
    if (int i = strip(note::kRec); i >= 0) return onStrip(i, "on the Outputs row, make the submix");
    if (int i = strip(note::kSolo); i >= 0) return onStrip(i, row_ == 2 ? "cue" : "solo");
    if (int i = strip(note::kMute); i >= 0) return onStrip(i, "mute");
    if (int i = strip(note::kSelect); i >= 0) return onStrip(i, "select");
    if (int i = strip(note::kVPotPush); i >= 0) return onStrip(i, "centre the pan of");
    if (n >= note::kF1 && n < note::kF1 + 8) return name + ": load snapshot " + std::to_string(n - note::kF1 + 1);
    const char* job = nullptr;
    switch (n) {
        case note::kUndo: job = "TotalMix FX undo"; break;
        case note::kCursorUp: job = "previous row"; break;
        case note::kCursorDown: job = "next row"; break;
        case note::kViewInputs: job = "Inputs row"; break;
        case note::kViewAudioTracks: job = "Playbacks row"; break;
        case note::kViewOutputs: job = "Outputs row"; break;
        case note::kBankLeft:
        case note::kCursorLeft: job = "previous bank"; break;
        case note::kBankRight:
        case note::kCursorRight: job = "next bank"; break;
        case note::kChannelLeft:
        case note::kRewind: job = "move the bank back one channel"; break;
        case note::kChannelRight:
        case note::kFastForward: job = "move the bank on one channel"; break;
        case note::kNameValue: job = "say the submix, the row and the channels"; break;
        case note::kAssignEq: job = "global mute"; break;
        case note::kAssignPlugin: job = "global solo"; break;
        case note::kStop: job = "dim"; break;
        case note::kPlay: job = "talkback"; break;
        case note::kAssignPan: job = "mono"; break;
        case note::kFlip: job = "speaker B"; break;
        default: job = "not used"; break;
    }
    return name + ": " + job;
}

// ---- To TotalMix FX and back to the surface -------------------------------------------------

void Surface::tick(int64_t nowMs) {
    nowMs_ = nowMs;
    if (tapPending_ && nowMs - tapMs_ > kDoubleTapMs) {
        tapPending_ = false;
        say(help_ ? std::string("Pad 8: tap to hear where you are, press twice to leave help mode, hold for the "
                                "second job of pads 1 to 7")
                  : position());
    }
    if (chosenIndex_ >= 0 && (nowMs - chosenMs_ >= kSubmixPendingMs || submixIndex() == chosenIndex_)) chosenIndex_ = -1;
    if (pendingJog_ != 0) {
        const int steps = pendingJog_;
        pendingJog_ = 0;
        stepSubmix(steps);
    }
    for (int i = 0; i < kStrips; ++i) {
        Strip& s = strips_[static_cast<size_t>(i)];
        const std::string n = std::to_string(i + 1);
        if (s.sendVolume) send(OscMessage::withFloat("/1/volume" + n, *s.sendVolume));
        if (s.sendPan) send(OscMessage::withFloat("/1/pan" + n, *s.sendPan));
        s.sendVolume.reset();
        s.sendPan.reset();
    }
    if (master_.sendVolume) send(OscMessage::withFloat("/1/mastervolume", *master_.sendVolume));
    master_.sendVolume.reset();
    render(nowMs);
}

void Surface::sendLed(int noteNumber, bool on) {
    int& sent = ledSent_[static_cast<size_t>(noteNumber & 0x7F)];
    if (sent == (on ? 1 : 0)) return;
    sent = on ? 1 : 0;
    if (host_.sendMidi) host_.sendMidi(ledMessage(noteNumber, on));
}

void Surface::render(int64_t nowMs) {
    if (!host_.sendMidi || model_ == Model::BeatStepPro) return;  // nothing goes back to a BeatStep Pro
    auto fader = [&](int index, const Strip& s, bool show) {
        if (show && (s.touched || nowMs - s.movedMs < kHoldMs)) return;  // the hand has it
        const int pos = show && s.haveVolume ? faderPosition(s.volume) : 0;
        int& sent = faderSent_[static_cast<size_t>(index)];
        if (pos == sent) return;
        sent = pos;
        host_.sendMidi(faderMessage(index, static_cast<double>(pos) / kFaderMax));
    };
    std::string line[2];
    for (int i = 0; i < kStrips; ++i) {
        const Strip& s = strips_[static_cast<size_t>(i)];
        const bool on = active(i);
        fader(i, s, on);
        const int ring = on ? 1 + static_cast<int>(std::lround(std::clamp(s.pan, 0.0f, 1.0f) * 10.0f)) : 0;
        if (ring != ringSent_[static_cast<size_t>(i)]) {
            ringSent_[static_cast<size_t>(i)] = ring;
            host_.sendMidi(on ? ringMessage(i, s.pan)
                              : Bytes{0xB0, static_cast<uint8_t>(kCcVPotRing + i), 0x00});
        }
        sendLed(note::kRec + i, on && row_ == 2 && !s.name.empty() && s.name == submix_);
        sendLed(note::kSolo + i, on && (row_ == 2 ? s.cue : s.solo));
        sendLed(note::kMute + i, on && s.mute);
        sendLed(note::kSelect + i, on && s.select);
        line[0] += lcdCell(on ? s.name : std::string());
        line[1] += lcdCell(on && s.haveVolume ? shortDb(s.volume) : std::string());
    }
    fader(kMasterFader, master_, true);
    sendLed(note::kViewInputs, row_ == 0);
    sendLed(note::kViewAudioTracks, row_ == 1);
    sendLed(note::kViewOutputs, row_ == 2);
    sendLed(note::kAssignEq, globalMute_);
    sendLed(note::kAssignPlugin, globalSolo_);
    sendLed(note::kStop, dim_);
    sendLed(note::kPlay, talkback_);
    sendLed(note::kAssignPan, mono_);
    sendLed(note::kFlip, speakerB_);
    for (int l = 0; l < 2; ++l) {
        if (line[l] == lcdSent_[l]) continue;
        lcdSent_[l] = line[l];
        host_.sendMidi(lcdMessage(l * kStrips * kLcdCell, line[l]));
    }
}

}  // namespace rme::mackie
