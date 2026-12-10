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

void Surface::setBankSize(int strips) { bankSize_ = std::clamp(strips, 1, kStrips); }

void Surface::setSubmixes(std::vector<std::pair<int, std::string>> submixes) { submixes_ = std::move(submixes); }

void Surface::refresh() {
    faderSent_.fill(-1);
    ringSent_.fill(-1);
    ledSent_.fill(-1);
    lcdSent_[0] = lcdSent_[1] = "\x01";  // differs from any text
}

std::string Surface::stripName(int strip) const {
    if (strip == kMasterFader) return "Main out";
    if (strip < 0 || strip >= kStrips) return {};
    const Strip& s = strips_[static_cast<size_t>(strip)];
    return s.name.empty() ? "Channel " + std::to_string(strip + 1) : s.name;  // as the Mixer tab says it
}

std::string Surface::position() const {
    std::string text;
    auto add = [&text](const std::string& part) {
        if (part.empty()) return;
        if (!text.empty()) text += ", ";
        text += part;
    };
    add(submix_.empty() ? std::string("Submix not known yet") : "Submix " + submix_);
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
    if (host_.say && !text.empty()) host_.say(text);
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
        s.volume = number();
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
    const auto e = parse(data, size);
    if (!e) return;
    nowMs_ = nowMs;
    switch (e->type) {
        case Event::Type::Button:
            if (e->down) onButton(e->index);
            break;
        case Event::Type::Touch: onTouch(e->index, e->down, nowMs); break;
        case Event::Type::Fader: onFader(e->index, e->value, nowMs); break;
        case Event::Type::VPot: onVPot(e->index, e->value); break;
        case Event::Type::Jog: onJog(e->value); break;
    }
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
    if (!active(strip) || steps == 0 || !begin()) return;
    Strip& s = strips_[static_cast<size_t>(strip)];
    s.pan = std::clamp(s.pan + static_cast<float>(steps) * kPanStep, 0.0f, 1.0f);
    s.sendPan = s.pan;
}

void Surface::onJog(int steps) { pendingJog_ += steps; }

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

// ---- To TotalMix FX and back to the surface -------------------------------------------------

void Surface::tick(int64_t nowMs) {
    nowMs_ = nowMs;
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
    if (!host_.sendMidi) return;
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
