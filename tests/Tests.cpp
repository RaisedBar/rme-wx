// Minimal self-contained tests for TotalMixCore (no TotalMix FX needed).
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include "ClipCheck.h"
#include "CommandSequencer.h"
#include "FeedbackCheck.h"
#include "Link.h"
#include "Mackie.h"
#include "Osc.h"
#include "Params.h"
#include "PortCheck.h"
#include "Scale.h"
#include "UdpSocket.h"
#include "VoiceCommand.h"
#include "ValueScale.h"
#include "Workspace.h"

using namespace rme;

static int g_failures = 0, g_checks = 0;
#define CHECK(cond)                                                       \
    do {                                                                  \
        ++g_checks;                                                       \
        if (!(cond)) {                                                    \
            ++g_failures;                                                 \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                 \
    } while (0)

static int strncasecmpPortable(const std::string& a, const std::string& b) {  // compares b.size() chars
    for (size_t i = 0; i < b.size(); ++i) {
        const int x = std::tolower(static_cast<unsigned char>(i < a.size() ? a[i] : 0));
        const int y = std::tolower(static_cast<unsigned char>(b[i]));
        if (x != y) return x - y;
    }
    return 0;
}
static bool near(double a, double b, double eps = 1e-3) { return std::fabs(a - b) <= eps; }

static void testOscRoundTrip() {
    OscMessage m("/1/volume1");
    m.args.push_back(OscArg::makeFloat(0.5f));
    m.args.push_back(OscArg::makeInt(-3));
    m.args.push_back(OscArg::makeString("AN 1"));
    const Bytes b = encode(m);
    CHECK(b.size() % 4 == 0);
    // "/1/volume1\0\0" (12) + ",fis\0\0\0\0" (8) + 4 + 4 + "AN 1\0\0\0\0" (8)
    CHECK(b.size() == 36);
    std::vector<OscMessage> out;
    CHECK(decodePacket(b, out));
    CHECK(out.size() == 1);
    if (out.size() == 1) {
        CHECK(out[0].address == "/1/volume1");
        CHECK(out[0].args.size() == 3);
        CHECK(out[0].number() == 0.5f);
        CHECK(out[0].text() == "AN 1");
        CHECK(out[0].args[1].i == -3);
    }
    // No arguments (page selection): still has a type tag string ",".
    const Bytes p = encode(OscMessage(pageAddress(2)));
    CHECK(p.size() == 8);
    out.clear();
    CHECK(decodePacket(p, out) && out.size() == 1 && out[0].address == "/2" && out[0].args.empty());
    // Old-style message without a type tag string.
    const uint8_t old[] = {'/', '1', 0, 0};
    out.clear();
    CHECK(decodePacket(old, sizeof old, out) && out.size() == 1 && out[0].address == "/1");
    CHECK(toString(OscMessage::withFloat("/1/mute/1/2", 1.0f)) == "/1/mute/1/2 1");
}

static Bytes bundleOf(const std::vector<Bytes>& elements) {
    Bytes b = {'#', 'b', 'u', 'n', 'd', 'l', 'e', 0, 0, 0, 0, 0, 0, 0, 0, 1};
    for (const auto& e : elements) {
        const uint32_t n = static_cast<uint32_t>(e.size());
        b.push_back(static_cast<uint8_t>(n >> 24));
        b.push_back(static_cast<uint8_t>(n >> 16));
        b.push_back(static_cast<uint8_t>(n >> 8));
        b.push_back(static_cast<uint8_t>(n));
        b.insert(b.end(), e.begin(), e.end());
    }
    return b;
}

static void testOscBundles() {
    OscMessage a = OscMessage::withFloat("/1/volume1", 0.25f);
    OscMessage v("/1/volume1Val");
    v.args.push_back(OscArg::makeString("-12.3"));
    const Bytes inner = bundleOf({encode(v)});
    const Bytes b = bundleOf({encode(a), inner});
    std::vector<OscMessage> out;
    CHECK(decodePacket(b, out));
    CHECK(out.size() == 2);
    if (out.size() == 2) {
        CHECK(out[0].address == "/1/volume1" && out[0].number() == 0.25f);
        CHECK(out[1].address == "/1/volume1Val" && out[1].text() == "-12.3");
    }
    // Malformed: element longer than the packet, unterminated address, bad type.
    Bytes bad = b;
    bad[19] = 0xFF;
    out.clear();
    CHECK(!decodePacket(bad, out));
    const uint8_t unterminated[] = {'/', 'a', 'b', 'c'};
    out.clear();
    CHECK(!decodePacket(unterminated, sizeof unterminated, out));
    Bytes badType = encode(OscMessage::withFloat("/x", 1.0f));
    badType[5] = 'Q';  // ",f" -> ",Q"
    out.clear();
    CHECK(!decodePacket(badType, out));
    out.clear();
    CHECK(!decodePacket(nullptr, 0, out));
}

static void testValueScale() {
    namespace sc = rme::scale;
    auto def = [](int page, const char* name) { return *rme::findParam(page, name); };
    // Every value that goes from 0 to 1 has a range, except the input gains; its default is on a step.
    for (const auto& d : rme::allParams()) {
        if (d.kind != Kind::Lin || d.readout == Readout::Pan || d.readout == Readout::Selection) continue;
        const sc::ValueRange r = sc::rangeOf(d);
        CHECK(r.known() != sc::isInputGain(d));
        if (!r.known()) continue;
        CHECK(std::fabs(r.at(r.steps()) - r.max) < 1e-6);
        const double at = (r.reset - r.min) / r.step;
        CHECK(r.reset >= r.min && r.reset <= r.max && std::fabs(at - std::round(at)) < 1e-6);
        CHECK(r.line >= 1 && r.page > r.line);
    }
    auto text = [&](int page, const char* name, double v) { return sc::formatValue(sc::rangeOf(def(page, name)), v); };
    CHECK(text(2, "eqGain1", 3) == "+3.0 dB");
    CHECK(text(2, "eqGain1", -0.04) == "0.0 dB" || text(2, "eqGain1", -0.04) == "+0.0 dB");
    CHECK(text(2, "compexpRelease", 300) == "300 ms");
    CHECK(text(2, "compRatio", 4) == "4.0 to 1");
    CHECK(text(2, "alevHeadroom", 6) == "6.0 dB");
    CHECK(text(2, "reverbSend", -65) == "-\xE2\x88\x9E dB");
    CHECK(text(3, "reverbWidth", 0.8) == "0.80");
    // Frequencies.
    CHECK(sc::freqRangeOf(def(2, "lowcutFreq")).max == 500);
    CHECK(sc::freqRangeOf(def(4, "reqFreq9")).reset == 800);
    // TotalMix FX's texts.
    double v = 0;
    int dec = 0;
    CHECK(sc::parseShown("-5.2", v, dec) && v == -5.2 && dec == 1);
    CHECK(sc::parseShown("+12 dB", v, dec) && v == 12 && dec == 0);
    CHECK(sc::parseShown("1.25 kHz", v, dec) && v == 1250 && dec == 0);
    CHECK(sc::parseShown("-oo", v, dec) && std::isinf(v) && v < 0);
    CHECK(!sc::parseShown("Bell", v, dec) && !sc::parseShown("", v, dec));
    // Whether a text fits the range: rounding is allowed, another scale is not.
    const sc::ValueRange gain = sc::rangeOf(def(2, "eqGain1"));
    CHECK(sc::agrees(gain, 0.5, 0, 1) && sc::agrees(gain, 0.75, 10, 0) && !sc::agrees(gain, 0.75, 6, 1));
    const sc::ValueRange send = sc::rangeOf(def(2, "reverbSend"));
    const double inf = std::numeric_limits<double>::infinity();
    CHECK(sc::agrees(send, 0, -inf, 0) && !sc::agrees(send, 0.5, -inf, 0) && !sc::agrees(gain, 0, -inf, 0));
    // The input gain's range is known once only one fits, and again after changing to another input.
    sc::GainLearner g;
    CHECK(!g.add(0, 0, 0) && !g.range().known() && g.range().unit == " dB");
    CHECK(g.add(50.0 / 75, 50, 0) && g.range().max == 75);
    CHECK(!g.add(10.0 / 75, 10, 0) && g.range().max == 75);
    CHECK(g.add(0.5, 6, 1) && g.range().known() && g.range().max == 12);
    CHECK(!g.add(0, 0, 1) && g.range().max == 12);
    CHECK(g.add(1, 65, 0) && g.range().max == 65);
    CHECK(g.add(0.5, 99, 0) && !g.range().known());  // no range fits
}

static void testScale() {
    using namespace rme::scale;
    CHECK(near(faderToDb(0.0), -65.0));
    CHECK(near(faderToDb(1.0), 6.0, 0.01));
    // 0 dB is at fader position 836 (RME: TotalMix's unity gain).
    CHECK(near(dbToFader(0.0) * 1023.0, 836.0, 0.5));
    for (double db = -65.0; db <= 6.0; db += 0.5) CHECK(near(faderToDb(dbToFader(db)), db, 0.01));
    CHECK(dbToFader(-100.0) == 0.0 && dbToFader(100.0) == 1.0);
    // Fader slider positions cover the range in kFaderStepDb, and keys move whole 0.5 / 3 dB.
    CHECK(near(kFaderMinDb + kFaderSteps * kFaderStepDb, kFaderMaxDb, 1e-9));
    CHECK(near(kFaderLineSteps * kFaderStepDb, 0.5, 1e-9) && near(kFaderPageSteps * kFaderStepDb, 3.0, 1e-9));
    CHECK(near(normToFreq(0.0), 20.0) && near(normToFreq(1.0), 20000.0, 0.01));
    CHECK(near(normToFreq(freqToNorm(1000.0)), 1000.0, 0.01));
    CHECK(formatDb(-65.0) == "-\xE2\x88\x9E dB");
    CHECK(formatDb(0.0) == "+0.0 dB");
    CHECK(formatDb(-5.55) == "-5.6 dB" || formatDb(-5.55) == "-5.5 dB");
    CHECK(formatFreq(120.0) == "120 Hz");
    CHECK(formatFreq(1250.0) == "1.25 kHz");
    CHECK(formatPan(0.5) == "Center");
    CHECK(formatPan(0.0) == "L100");
    CHECK(formatPan(1.0) == "R100");
    CHECK(formatPan(0.525) == "R5");
    CHECK(formatPercent(0.37) == "37%");
    CHECK(tidyDisplayText("  -oo ") == "-\xE2\x88\x9E");
    CHECK(tidyDisplayText("") == "");
}

static void testParams() {
    std::set<std::string> addresses;
    for (const auto& d : allParams()) {
        CHECK(d.page >= 1 && d.page <= 4);
        CHECK(addresses.insert(d.address()).second);  // unique
        CHECK(!d.label.empty() && !d.group.empty());
        CHECK(pageOf(d.address()) == d.page);
        if (d.readout == Readout::Selection) {
            CHECK(d.kind == Kind::Lin);
            CHECK(d.choices.size() >= 2);
            CHECK(d.sliderSteps() == static_cast<int>(d.choices.size()) - 1);
        }
        if (d.kind == Kind::Direct) CHECK(d.minValue < d.maxValue);
        std::string base;
        CHECK(!splitValSuffix(d.address(), base));  // no name ends in "Val"
    }
    // Spot checks against the RME table.
    CHECK(findParam(1, "mastervolume") && findParam(1, "mastervolume")->kind == Kind::Fader);
    // Accessible names never repeat the group box's name.
    for (const ParamDef& d : allParams()) {
        const std::string a = accessibleLabel(d);
        CHECK(!a.empty());
        const std::string g = d.group + " ";
        CHECK(a.size() < g.size() || strncasecmpPortable(a, g) != 0);
        CHECK(!(a.size() == d.group.size() && strncasecmpPortable(a + " ", g) == 0));
    }
    CHECK(accessibleLabel(*findParam(3, "reverbEnable")) == "On");
    CHECK(accessibleLabel(*findParam(3, "reverbTime")) == "Time");
    CHECK(accessibleLabel(*findParam(2, "eqEnable")) == "On");
    CHECK(accessibleLabel(*findParam(2, "trackname")) == "Name");
    CHECK(accessibleLabel(*findParam(1, "globalMute")) == "Mute");
    CHECK(accessibleLabel(*findParam(4, "reqGain3")) == "Gain");
    CHECK(accessibleLabel(*findParam(2, "volume")) == "Volume");
    CHECK(findParam(2, "eqFreq3") && findParam(2, "eqFreq3")->kind == Kind::Freq);
    CHECK(findParam(2, "refLevel") && findParam(2, "refLevel")->maxValue == 3);
    CHECK(findParam(3, "snapshots/8/1") && findParam(3, "snapshots/8/1")->label == "Snapshot 1");
    CHECK(findParam(3, "snapshots/1/1") && findParam(3, "snapshots/1/1")->label == "Snapshot 8");
    CHECK(findParam(3, "muteGroups/4/1") && findParam(3, "muteGroups/4/1")->label == "Mute group 1");
    CHECK(findParam(3, "faderGroups/1/1") && findParam(3, "faderGroups/1/1")->label == "Fader group 4");
    CHECK(findParam(4, "reqQ9") && findParam(4, "reqType8") && !findParam(4, "reqType2"));
    CHECK(paramsForPage(4).size() == 8 + 3 + 9 * 3);
    CHECK(groupsForPage(2).front() == "Row");

    CHECK(stripAddress("volume", 3) == "/1/volume3");
    CHECK(stripAddress("mute", 3) == "/1/mute/1/3");
    CHECK(stripAddress("phantom", 12) == "/1/phantom/1/12");
    CHECK(stripAddress("levelLeft", 2) == "/1/level2Left");
    CHECK(stripAddress("levelRight", 2) == "/1/level2Right");
    CHECK(stripAddress("trackname", 8) == "/1/trackname8");
    CHECK(stripAddress("micgain", 1) == "/1/micgain1");

    std::string base;
    CHECK(splitValSuffix("/1/volume1Val", base) && base == "/1/volume1");
    CHECK(splitValSuffix("/1/level2LeftVal", base) && base == "/1/level2Left");
    CHECK(!splitValSuffix("/1/volume1", base) && base == "/1/volume1");
    CHECK(pageOf("/3/reverbType") == 3 && pageOf("/setSubmix") == 0 && pageOf("/2") == 0);
}

static void testLink() {
    Link l;
    CHECK(l.tick(0) == Link::Event::None);
    l.onReceive(100, 5, 5);
    CHECK(l.receiving());
    CHECK(l.tick(120) == Link::Event::Started);
    CHECK(l.tick(140) == Link::Event::None);
    // Occasional traffic only: silence is not reported.
    CHECK(l.tick(100000) == Link::Event::None);

    Link s;  // steady traffic (levels) then silence
    for (int64_t t = 0; t <= 3000; t += 100) s.onReceive(t, 10, 0);
    CHECK(s.tick(3000) == Link::Event::Started);
    CHECK(s.tick(5000) == Link::Event::None);
    CHECK(s.tick(6100) == Link::Event::Stopped);
    CHECK(!s.receiving());
    s.onReceive(7000, 1, 1);
    CHECK(s.tick(7000) == Link::Event::Started);

    Link c;
    c.beginCheck(0);
    CHECK(c.tick(1000) == Link::Event::None);
    CHECK(c.tick(1600) == Link::Event::CheckFailed);
    c.beginCheck(2000);
    c.onReceive(2100, 3, 3);
    CHECK(c.tick(2120) == Link::Event::CheckOk);
    CHECK(c.tick(2140) == Link::Event::None);  // "started" is covered by the check result

    // Only level meters during a check: TotalMix sends to us but did not get our request.
    Link m;
    m.beginCheck(0);
    for (int64_t t = 0; t <= 1600; t += 100) m.onReceive(t, 16, 0);
    Link::Event e = Link::Event::None;
    for (int64_t t = 0; t <= 1600 && e != Link::Event::CheckFailed; t += 20) e = m.tick(t);
    CHECK(e == Link::Event::CheckFailed);
    CHECK(m.lastCheckGotData());
    CHECK(m.receiving());
}

static void testUdpLoopback() {
    // Send to ourselves on the loopback interface.
    UdpSocket a;
    std::string err;
    uint16_t port = 0;
    for (uint16_t p = 47901; p < 47950 && !a.isOpen(); ++p)
        if (a.open(p, err)) port = p;
    CHECK(a.isOpen());
    if (!a.isOpen()) return;
    CHECK(a.setDestination("127.0.0.1", port, err));
    CHECK(a.send(encode(OscMessage::withFloat("/1/bank+", 1.0f)), err));
    std::vector<OscMessage> got;
    // The packet can take a moment to arrive on a busy machine: wait up to 2 seconds.
    for (int i = 0; i < 2000 && got.empty(); ++i) {
        a.receive([&](const uint8_t* d, size_t n) { decodePacket(d, n, got); });
        if (got.empty()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(got.size() == 1 && got[0].address == "/1/bank+");
    UdpSocket b;
    CHECK(!b.open(port, err));  // already in use
    CHECK(!err.empty());
}

static void testPortCheck() {
    using R = SendPortCheck::Result;
    const std::vector<PortOwner> none;
    const std::vector<PortOwner> sentinel = {{5632, "sntlkeyssrvr.exe"}};
    const std::vector<PortOwner> totalmix = {{18460, "TotalMixFX_x64.exe"}};
    const std::vector<PortOwner> both = {{5632, "sntlkeyssrvr.exe"}, {18460, "TotalMixFX_x64.exe"}};
    const std::vector<PortOwner> self = {{42, "TotalMixAccess.exe"}};
    const std::vector<PortOwner> unnamed = {{77, ""}};
    CHECK(classifySendPort(false, true, sentinel, 42).result == R::NotChecked);  // TotalMix on another computer
    CHECK(classifySendPort(true, false, sentinel, 42).result == R::NotChecked);  // cannot inspect ports
    CHECK(classifySendPort(true, true, none, 42).result == R::Free);
    const auto s = classifySendPort(true, true, sentinel, 42);
    CHECK(s.result == R::Other && s.process == "sntlkeyssrvr.exe");
    CHECK(classifySendPort(true, true, totalmix, 42).result == R::TotalMix);
    CHECK(classifySendPort(true, true, both, 42).result == R::TotalMix);
    CHECK(classifySendPort(true, true, self, 42).result == R::Self);
    CHECK(classifySendPort(true, true, unnamed, 42).process == "process 77");

    CHECK(isLocalHost("127.0.0.1"));
    CHECK(isLocalHost("localhost"));
    CHECK(!isLocalHost("192.0.2.1"));  // TEST-NET-1: never assigned to this computer

    // A port we hold ourselves is reported with our process id.
    UdpSocket u;
    std::string err;
    uint16_t port = 0;
    for (uint16_t p = 47951; p < 48000 && !u.isOpen(); ++p)
        if (u.open(p, err)) port = p;
    if (u.isOpen()) {
        bool supported = false;
        const auto owners = udpPortOwners(port, supported);
#ifdef _WIN32
        CHECK(supported);
        CHECK(owners.size() == 1 && owners[0].pid == currentProcessId());
        CHECK(checkSendPort("127.0.0.1", port).result == R::Self);
#endif
    }
}

static void testVoiceParse() {
    using namespace rme::voice;
    const std::vector<NamedChannel> names = {{Bus::Input, 0, "Vocal"}, {Bus::Playback, 3, "Kick Drum"},
                                             {Bus::Input, 2, "AN 1/2"}};
    auto p = [&](const char* t) { return parseVoiceCommand(t, names); };

    auto c = p("TotalMix snapshot three");
    CHECK(c && c->action == Action::Snapshot && c->snapshot == 3);
    CHECK(p("snapshot 8") && p("snapshot 8")->snapshot == 8);
    CHECK(!p("totalmix snapshot nine"));
    CHECK(!p("totalmix snapshot"));

    c = p("totalmix input five volume minus ten dB");
    CHECK(c && c->action == Action::Volume && c->channel.bus == Bus::Input && c->channel.number == 5 &&
          near(c->value, -10));
    c = p("totalmix playback twenty one volume minus 3 point five");
    CHECK(c && c->channel.bus == Bus::Playback && c->channel.number == 21 && near(c->value, -3.5));
    c = p("TotalMix output 2 volume -12.5 dB");
    CHECK(c && c->channel.bus == Bus::Output && near(c->value, -12.5));
    c = p("totalmix input 1 volume plus three");
    CHECK(c && near(c->value, 3));
    CHECK(!p("totalmix input 1 volume plus ten"));  // above +6 dB
    CHECK(!p("totalmix input 1 volume ten"));       // no sign: never raises by mistake
    c = p("totalmix input 1 volume zero");
    CHECK(c && c->action == Action::Volume && near(c->value, 0));
    c = p("totalmix input 1 volume off");
    CHECK(c && c->value <= scale::kFaderMinDb);
    c = p("totalmix input 1 volume minus seventy");
    CHECK(c && c->value <= scale::kFaderMinDb);
    c = p("totalmix input 4 volume up 3 dB");
    CHECK(c && c->action == Action::VolumeRelative && near(c->value, 3));
    c = p("totalmix input 4 volume down twenty");
    CHECK(c && near(c->value, -kMaxRelativeDb));
    CHECK(!p("totalmix input 0 volume zero"));
    CHECK(!p("totalmix input 97 volume zero"));

    c = p("totalmix input 3 mute");
    CHECK(c && c->action == Action::Mute && c->channel.number == 3);
    CHECK(p("totalmix input 3 unmute") && p("totalmix input 3 unmute")->action == Action::Unmute);
    c = p("totalmix input 3 pan left fifty");
    CHECK(c && c->action == Action::Pan && near(c->value, -50));
    c = p("totalmix input 3 pan right one hundred");
    CHECK(c && near(c->value, 100));
    c = p("totalmix input 3 pan centre");
    CHECK(c && near(c->value, 0));
    CHECK(!p("totalmix input 3 pan left 101"));

    c = p("totalmix input 6 effects send minus twelve");
    CHECK(c && c->action == Action::FxSend && near(c->value, -12));
    c = p("totalmix input 6 FX send off");
    CHECK(c && c->action == Action::FxSend && c->value <= scale::kFaderMinDb);
    c = p("totalmix input 6 send minus 6");
    CHECK(c && c->action == Action::FxSend);

    c = p("totalmix reverb off");
    CHECK(c && c->action == Action::Reverb && !c->on);
    c = p("totalmix echo on");
    CHECK(c && c->action == Action::Echo && c->on);
    CHECK(p("totalmix undo") && p("totalmix undo")->action == Action::Undo);
    CHECK(p("totalmix redo") && p("totalmix redo")->action == Action::Redo);
    CHECK(p("totalmix stop listening") && p("totalmix stop listening")->action == Action::StopListening);

    // Names.
    c = p("totalmix vocal volume minus six");
    CHECK(c && c->channel.byName() && c->channel.name == "Vocal" && c->channel.bus == Bus::Input);
    c = p("totalmix kick drum mute");
    CHECK(c && c->channel.number == 3 && c->channel.bus == Bus::Playback && c->channel.name == "Kick Drum");
    c = p("totalmix an one two pan center");
    CHECK(c && c->channel.name == "AN 1/2");
    c = p("totalmix playback kick drum unmute");
    CHECK(c && c->channel.name == "Kick Drum");
    CHECK(!p("totalmix output vocal mute"));  // Vocal is an input
    CHECK(!p("totalmix bass mute"));

    // Junk.
    CHECK(!p(""));
    CHECK(!p("mixer"));
    CHECK(!p("totalmix input 3 volume minus ten banana"));
    CHECK(!p("hello world"));

    // Wake word: "TotalMix" may be heard as one word or two.
    CHECK(p("total mix snapshot 2") && p("total mix snapshot 2")->snapshot == 2);
    CHECK(p("TotalMix, input 3 mute") && p("TotalMix, input 3 mute")->channel.number == 3);
    CHECK(!p("mixer snapshot 2"));  // the old wake word is no longer stripped
    {
        const auto forms = wakeWordForms("TotalMix");
        CHECK(forms.size() == 2 && forms[0] == "total mix" && forms[1] == "totalmix");
        CHECK(wakeWordForms("Mixer").size() == 1 && wakeWordForms("Mixer")[0] == "mixer");
        CHECK(wakeWordForms("Hey Desk").size() == 1);
        const auto c2 = parseVoiceCommand("hey desk reverb on", names, "Hey Desk");
        CHECK(c2 && c2->action == Action::Reverb && c2->on);
        CHECK(isWakeWordOnly("Total Mix", "TotalMix"));
        CHECK(isWakeWordOnly("totalmix.", "TotalMix"));
        CHECK(!isWakeWordOnly("Total Mix snapshot 2", "TotalMix"));
        CHECK(!isWakeWordOnly("", "TotalMix"));
        CHECK(!parseVoiceCommand("Total Mix", names, "TotalMix"));
    }

    CHECK(numberWords(0) == "zero" && numberWords(21) == "twenty one" && numberWords(40) == "forty" &&
          numberWords(100) == "one hundred");
    CHECK(spokenName("AN 1/2") == "an one two");
    CHECK(spokenName("Vox-L") == "vox l");
    CHECK(spokenName("ADAT12") == "adat twelve");
    CHECK(spokenName("--").empty());

    CHECK(describe(*p("totalmix input 5 volume minus 10")) == "Input 5 volume -10.0 dB");
    CHECK(describe(*p("totalmix snapshot 2")) == "Snapshot 2");
    CHECK(describe(*p("totalmix input 5 pan left 30")) == "Input 5 pan left 30");
    CHECK(describe(*p("totalmix vocal mute")) == "Vocal mute");

    CHECK(parseDisplayDb("-12.3") && near(*parseDisplayDb("-12.3"), -12.3));
    CHECK(parseDisplayDb("+0.0 dB") && near(*parseDisplayDb("+0.0 dB"), 0.0));
    CHECK(parseDisplayDb("-oo") && *parseDisplayDb("-oo") <= scale::kFaderMinDb);
    CHECK(!parseDisplayDb("off"));
}

// A fake TotalMix FX for the sequencer: it tracks page, row and selected channel, and answers
// page requests with that page's messages.
namespace {
struct FakeTotalMix {
    int page = 1, bus = 0, bankStart = 0, offset = 0;
    std::vector<std::string> names[3];  // per row; "" = no channel (right half of a stereo pair)
    float volume[3][16] = {}, pan[3][16] = {}, mute[3][16] = {}, send[3][16] = {};
    float reverb = 0, echo = 1;
    int snapshotLoaded = 0, undos = 0;
    // Submix names by /setSubmix value; "" = ignored (e.g. the right half of a stereo pair).
    std::vector<std::string> submixNames;
    int submix = 0;
    bool silent = false;
    bool crashed = false;  // a /setSubmix (seen on TotalMix FX) or /setBankStart value past the end
    // Level meter display strings per row and channel; a channel not listed sends no meter.
    std::map<int, std::string> meter[3];
    // Level meters as numbers 0..1, as TotalMix FX really sends them; 1.0 is full scale.
    std::map<int, float> level[3];
    // Inputs faders on page 1, per submix: (submix, input channel) -> fader position 0..1.
    std::map<std::pair<int, int>, float> mix;
    std::map<std::pair<int, int>, float> pmix;  // the same for the Playbacks row
    std::map<std::pair<int, int>, float> panMix[2];  // pans on page 1, per row; 0.5 if not listed
    bool trim = false;
    std::vector<OscMessage> outbox;
    std::vector<std::string> log;

    int channel() const { return bankStart + offset; }
    // Page 1 shows strips: a stereo channel is one strip. The bank start is shared by the rows.
    std::vector<int> strips() const {
        std::vector<int> out;
        for (int c = 0; c < static_cast<int>(names[bus].size()); ++c)
            if (!names[bus][c].empty()) out.push_back(c);
        return out;
    }
    int stripPos() const {
        const auto s = strips();
        for (int i = 0; i < static_cast<int>(s.size()); ++i)
            if (s[i] >= bankStart) return i;
        return s.empty() ? 0 : static_cast<int>(s.size()) - 1;
    }
    void moveBank(int delta) {  // the bank and channel buttons: they stop at the ends
        const auto s = strips();
        if (s.empty()) return;
        const int maxPos = std::max(0, static_cast<int>(s.size()) - 8);
        const int pos = std::min(stripPos(), maxPos), to = std::clamp(pos + delta, 0, maxPos);
        if (s[to] == bankStart) {
            if (page == 1) sendPage(1);  // like TotalMix FX: the same page again, names and all
            return;
        }
        bankStart = s[to];
        offset = 0;
        if (page == 1) sendPage(1);
    }
    void say(const std::string& a, float v) { outbox.push_back(OscMessage::withFloat(a, v)); }
    void sayText(const std::string& a, const std::string& t) {
        OscMessage m(a);
        m.args.push_back(OscArg::makeString(t));
        outbox.push_back(m);
    }
    static std::string sendText(float v) {  // made-up FX send curve: -65 .. 0 dB, linear
        if (v <= 0.0f) return "-oo";
        char b[16];
        std::snprintf(b, sizeof b, "%.1f", -65.0 + 65.0 * v);
        return b;
    }
    void sendPage(int p) {
        if (silent) return;
        page = p;
        if (p == 1) {
            if (submix < static_cast<int>(submixNames.size())) sayText("/1/labelSubmix", submixNames[submix]);
            say("/1/trim", trim ? 1.0f : 0.0f);
            say("/1/busInput", bus == 0 ? 1.0f : 0.0f);
            say("/1/busPlayback", bus == 1 ? 1.0f : 0.0f);
            say("/1/busOutput", bus == 2 ? 1.0f : 0.0f);
            const auto s = strips();
            for (int k = 0; k < 8; ++k) {
                const int i = stripPos() + k;
                sayText("/1/trackname" + std::to_string(k + 1), i < static_cast<int>(s.size()) ? names[bus][s[i]] : "");
            }
            sendFaders();
        } else if (p == 2) {
            // The bank start is shared by the rows, so it can be past the end of a shorter row.
            const int c = channel();
            const bool ok = c >= 0 && c < static_cast<int>(names[bus].size()) && c < 16;
            sayText("/2/trackname", ok ? names[bus][c] : "");
            say("/2/volume", ok ? volume[bus][c] : 0.0f);
            say("/2/pan", ok ? pan[bus][c] : 0.0f);
            say("/2/mute", ok ? mute[bus][c] : 0.0f);
            say("/2/levelLeft", 0.1f);
        } else if (p == 3) {
            say("/3/reverbEnable", reverb);
            say("/3/echoEnable", echo);
        }
    }
    // Page 1's faders for the bank shown: on the Inputs and Playbacks rows, each channel's level in
    // the submix; on the Outputs row, the output's own fader.
    void sendFaders() {
        const auto s = strips();
        for (int k = 0; k < 8; ++k) {
            const int i = stripPos() + k;
            if (i >= static_cast<int>(s.size())) break;
            float v = 0.0f;
            if (bus == 2) {
                v = s[i] < 16 ? volume[2][s[i]] : 0.0f;
            } else {
                const auto& m = bus == 0 ? mix : pmix;
                const auto it = m.find({submix, s[i]});
                if (it != m.end()) v = it->second;
            }
            say("/1/volume" + std::to_string(k + 1), v);
            if (bus < 2) {
                const auto p = panMix[bus].find({submix, s[i]});
                say("/1/pan" + std::to_string(k + 1), p != panMix[bus].end() ? p->second : 0.5f);
            }
        }
    }
    // Page 1's level meters for the bank shown, as TotalMix FX sends them many times a second.
    void sendMeters() {
        if (silent || crashed || page != 1) return;
        const auto s = strips();
        for (int k = 0; k < 8; ++k) {
            const int i = stripPos() + k;
            if (i >= static_cast<int>(s.size())) break;
            const std::string n = "/1/level" + std::to_string(k + 1);
            if (const auto lv = level[bus].find(s[i]); lv != level[bus].end()) {
                say(n + "Left", lv->second);
                say(n + "Right", 0.0f);
            }
            const auto it = meter[bus].find(s[i]);
            if (it == meter[bus].end()) continue;
            sayText(n + "LeftVal", it->second);
            sayText(n + "RightVal", "-oo");
        }
    }
    bool valid(int c) const { return c >= 0 && c < static_cast<int>(names[bus].size()) && !names[bus][c].empty(); }
    void receive(const OscMessage& m) {
        log.push_back(toString(m));
        if (crashed) return;
        const std::string& a = m.address;
        const float v = m.number();
        const int c = channel();
        if (a == "/1" || a == "/2" || a == "/3") {
            sendPage(a[1] - '0');
        } else if (a == "/1/bank+" || a == "/1/bank-" || a == "/1/track+" || a == "/1/track-") {
            moveBank(a == "/1/bank+" ? 8 : a == "/1/bank-" ? -8 : a == "/1/track+" ? 1 : -1);
        } else if (a.rfind("/1/bus", 0) == 0) {
            bus = a == "/1/busInput" ? 0 : a == "/1/busPlayback" ? 1 : 2;
            offset = 0;
            sendPage(1);
        } else if (a == "/setBankStart") {
            if (static_cast<int>(v) >= static_cast<int>(names[bus].size())) {  // assume the worst
                crashed = silent = true;
                return;
            }
            if (valid(static_cast<int>(v))) {
                bankStart = static_cast<int>(v);
                offset = 0;
                if (page == 1) sendPage(1);
            }
        } else if (a == "/setSubmix") {
            const int i = static_cast<int>(v);
            if (i >= static_cast<int>(submixNames.size())) {
                crashed = silent = true;
                return;
            }
            // Like TotalMix FX: right halves are ignored, and the submix shown gets no answer.
            if (i >= 0 && i < static_cast<int>(submixNames.size()) && !submixNames[i].empty() && i != submix) {
                submix = i;
                if (page == 1 || page == 2) sayText("/" + std::to_string(page) + "/labelSubmix", submixNames[i]);
                if (page == 1) sendFaders();
            }
        } else if (a.rfind("/1/volume", 0) == 0 && page == 1) {
            const int k = std::atoi(a.c_str() + 9);
            const auto s = strips();
            const int i = stripPos() + k - 1;
            if (k >= 1 && i < static_cast<int>(s.size())) {
                if (bus == 0) mix[{submix, s[i]}] = v;
                if (bus == 1) pmix[{submix, s[i]}] = v;
                if (bus == 2 && s[i] < 16) volume[2][s[i]] = v;
            }
        } else if (a.rfind("/1/pan", 0) == 0 && page == 1 && bus < 2) {
            const auto s = strips();
            const int i = stripPos() + std::atoi(a.c_str() + 6) - 1;
            if (i < static_cast<int>(s.size())) panMix[bus][{submix, s[i]}] = v;
        } else if (a == "/setOffsetInBank") {
            offset = static_cast<int>(v);
        } else if (a == "/2/volume") {
            volume[bus][c] = v;
        } else if (a == "/2/pan") {
            pan[bus][c] = v;
        } else if (a == "/2/mute") {
            mute[bus][c] = mute[bus][c] > 0.5f ? 0.0f : 1.0f;
        } else if (a == "/2/reverbSend") {
            send[bus][c] = v;
            sayText("/2/reverbSendVal", sendText(v));
        } else if (a == "/3/reverbEnable") {
            reverb = reverb > 0.5f ? 0.0f : 1.0f;
        } else if (a == "/3/echoEnable") {
            echo = echo > 0.5f ? 0.0f : 1.0f;
        } else if (a.rfind("/3/snapshots/", 0) == 0) {
            snapshotLoaded = 9 - (a[13] - '0');
        } else if (a == "/3/undo") {
            ++undos;
        }
    }
};

struct SeqHarness {
    FakeTotalMix tm;
    voice::CommandSequencer seq{[this](const OscMessage& m) { tm.receive(m); }};
    int64_t now = 0;
    // Runs until the command finishes (or 'limitMs'), delivering TotalMix's replies.
    std::optional<voice::CommandSequencer::Finished> run(int64_t limitMs = 30000) {
        for (const int64_t end = now + limitMs; now < end; now += 20) {
            std::vector<OscMessage> in;
            in.swap(tm.outbox);
            for (const auto& m : in) seq.onReceive(m);
            if (now % 100 == 0) tm.sendMeters();
            if (auto f = seq.tick(now)) return f;
        }
        return std::nullopt;
    }
};
}  // namespace

static void testSequencer() {
    using namespace rme::voice;
    // 'layout': first learn the rows, as the app does on connecting. Channel numbers are
    // refused until then.
    auto setup = [](SeqHarness& h, bool layout = true) {
        h.tm.names[0] = {"AN 1/2", "", "AN 3", "Vocal", "AN 5", "AN 6", "AN 7", "AN 8", "ADAT 1", "ADAT 2"};
        h.tm.names[1] = {"PB 1", "PB 2", "PB 3"};
        h.tm.names[2] = {"Main", "", "Phones"};
        h.tm.submixNames = h.tm.names[2];
        if (!layout) return;
        std::string e;
        CHECK(h.seq.startSubmixScan(1, h.now, e));
        const auto f = h.run(120000);
        CHECK(f && f->ok && !h.tm.crashed);
        h.tm.log.clear();
    };
    auto cmd = [](const char* text, const std::vector<NamedChannel>& names = {}) {
        return *parseVoiceCommand(text, names);
    };
    std::string err;

    {  // Snapshot from page 1: goes to page 3, loads, returns to page 1.
        SeqHarness h;
        setup(h);
        CHECK(h.seq.start(cmd("totalmix snapshot 4"), std::nullopt, 1, h.now, err));
        CHECK(h.seq.busy());
        const auto f = h.run();
        CHECK(f && f->ok && f->text == "Snapshot 4 loaded");
        CHECK(h.tm.snapshotLoaded == 4);
        CHECK(h.tm.page == 1);
        CHECK(!h.seq.busy());
    }
    {  // Snapshot while the user is on page 3 (TotalMix must still re-send page 3).
        SeqHarness h;
        setup(h);
        h.tm.page = 3;
        CHECK(h.seq.start(cmd("totalmix snapshot 1"), std::nullopt, 3, h.now, err));
        const auto f = h.run();
        CHECK(f && f->ok && h.tm.snapshotLoaded == 1 && h.tm.page == 3);
    }
    {  // Volume of input 9 by number (outside the first bank).
        SeqHarness h;
        setup(h);
        CHECK(h.seq.start(cmd("totalmix input 9 volume minus 10"), ChannelTarget{Bus::Input, false, 8}, 1, h.now, err));
        const auto f = h.run();
        CHECK(f && f->ok && f->text == "ADAT 1 volume -10.0 dB");
        CHECK(near(scale::faderToDb(h.tm.volume[0][8]), -10.0, 0.05));
        CHECK(h.tm.page == 1);
        // Learned on the way: channel 1 and channel 9.
        bool sawAdat = false, sawAn = false;
        for (const auto& n : h.seq.learnedNames()) {
            if (n.bus == Bus::Input && n.number == 9 && n.name == "ADAT 1") sawAdat = true;
            if (n.bus == Bus::Input && n.number == 1 && n.name == "AN 1/2") sawAn = true;
        }
        CHECK(sawAdat && sawAn);
    }
    {  // The right half of a stereo channel is refused, nothing changes.
        SeqHarness h;
        setup(h);
        CHECK(h.seq.start(cmd("totalmix input 2 volume minus 10"), ChannelTarget{Bus::Input, false, 1}, 1, h.now, err));
        const auto f = h.run();
        CHECK(f && !f->ok && f->text.find("not a channel") != std::string::npos);
        CHECK(h.tm.volume[0][0] == 0.0f && h.tm.volume[0][1] == 0.0f);
        CHECK(h.tm.page == 1);
    }
    {  // By name, in the bank shown on page 1: uses the bank offset; relative volume.
        SeqHarness h;
        setup(h);
        h.tm.volume[0][3] = static_cast<float>(scale::dbToFader(-20.0));
        CHECK(h.seq.start(cmd("totalmix vocal volume up 6", {{Bus::Input, 0, "Vocal"}}), ChannelTarget{Bus::Input, true, 3},
                          1, h.now, err));
        const auto f = h.run();
        CHECK(f && f->ok && f->text == "Vocal volume -14.0 dB");
        CHECK(near(scale::faderToDb(h.tm.volume[0][3]), -14.0, 0.05));
    }
    {  // A relative raise stops at 0 dB.
        SeqHarness h;
        setup(h);
        h.tm.volume[0][3] = static_cast<float>(scale::dbToFader(-2.0));
        CHECK(h.seq.start(cmd("totalmix vocal volume up 6", {{Bus::Input, 0, "Vocal"}}), ChannelTarget{Bus::Input, true, 3},
                          1, h.now, err));
        const auto f = h.run();
        CHECK(f && f->ok && near(scale::faderToDb(h.tm.volume[0][3]), 0.0, 0.05));
    }
    {  // Mute only toggles when needed; pan; a user on page 2 stays on page 2.
        SeqHarness h;
        setup(h);
        h.tm.page = 2;
        const ChannelTarget pb2{Bus::Playback, false, 1};
        CHECK(h.seq.start(cmd("totalmix playback 2 mute"), pb2, 2, h.now, err));
        auto f = h.run();
        CHECK(f && f->ok && f->text == "PB 2 muted" && h.tm.mute[1][1] > 0.5f);
        CHECK(h.seq.start(cmd("totalmix playback 2 mute"), pb2, 2, h.now, err));
        f = h.run();
        CHECK(f && f->ok && f->text == "PB 2 already muted" && h.tm.mute[1][1] > 0.5f);
        CHECK(h.seq.start(cmd("totalmix playback 2 pan left 40"), pb2, 2, h.now, err));
        f = h.run();
        CHECK(f && f->ok && f->text == "PB 2 pan left 40" && near(h.tm.pan[1][1], 0.3));
        CHECK(h.tm.page == 2);
    }
    {  // FX send: found through the display string.
        SeqHarness h;
        setup(h);
        CHECK(h.seq.start(cmd("totalmix input 3 effects send minus 13"), ChannelTarget{Bus::Input, false, 2}, 1, h.now, err));
        const auto f = h.run();
        CHECK(f && f->ok);
        CHECK(near(-65.0 + 65.0 * h.tm.send[0][2], -13.0, 0.3));
        CHECK(f && f->text.rfind("AN 3 effects send ", 0) == 0);
        CHECK(h.tm.page == 1);
        // Outputs have no FX send.
        CHECK(!h.seq.start(cmd("totalmix output 1 effects send minus 3"), ChannelTarget{Bus::Output, false, 0}, 1, h.now,
                           err));
    }
    {  // Reverb on; echo already on.
        SeqHarness h;
        setup(h);
        CHECK(h.seq.start(cmd("totalmix reverb on"), std::nullopt, 1, h.now, err));
        auto f = h.run();
        CHECK(f && f->ok && f->text == "Reverb on" && h.tm.reverb > 0.5f);
        CHECK(h.seq.start(cmd("totalmix echo on"), std::nullopt, 1, h.now, err));
        f = h.run();
        CHECK(f && f->ok && f->text == "Echo already on" && h.tm.echo > 0.5f);
    }
    {  // No reply: fails within the timeout and asks for the user's page again.
        SeqHarness h;
        setup(h);
        h.tm.silent = true;
        CHECK(h.seq.start(cmd("totalmix undo"), std::nullopt, 1, h.now, err));
        CHECK(!h.seq.start(cmd("totalmix undo"), std::nullopt, 1, h.now, err));  // busy
        const auto f = h.run(5000);
        CHECK(f && !f->ok && f->text == "No reply from TotalMix FX");
        CHECK(!h.tm.log.empty() && h.tm.log.back() == "/1");
        CHECK(h.tm.undos == 0);
    }
    {  // Name scan: stereo gaps are skipped; it stops after the last channel.
        SeqHarness h;
        setup(h);
        CHECK(h.seq.startNameScan(1, h.now, err));
        const auto f = h.run(120000);
        CHECK(f && f->ok && f->text == "Learned 9 input, 3 playback and 2 output channel names");
        CHECK(h.seq.learnedNames().size() == 14);
        CHECK(h.tm.page == 1);
        CHECK(h.tm.bus == 0 && h.tm.bankStart == 0);  // row and bank put back
        CHECK(!h.tm.crashed);
        bool exact = false;
        CHECK(h.seq.channelLimit(Bus::Input, &exact) == 10 && exact);  // "ADAT 2" is input 10
        CHECK(h.seq.channelLimit(Bus::Output, &exact) == 3 && exact);   // "Phones"
        err.clear();
        CHECK(!h.seq.start(cmd("totalmix input 11 mute"), ChannelTarget{Bus::Input, false, 10}, 1, h.now, err));
        CHECK(err == "Input 11 does not exist. The last input is number 10");
        CHECK(h.seq.start(cmd("totalmix input 10 mute"), ChannelTarget{Bus::Input, false, 9}, 1, h.now, err));
        const auto g = h.run();
        CHECK(g && g->ok && h.tm.mute[0][9] > 0.5f);
    }
    {  // Channel numbers: refused until the rows are known, then limited to the strip count.
        SeqHarness h;
        setup(h, false);
        CHECK(!h.seq.start(cmd("totalmix input 3 mute"), ChannelTarget{Bus::Input, false, 2}, 1, h.now, err));
        CHECK(err == "The number of inputs is not known yet. Use Mixer, Learn Submix Names, then try again");
        CHECK(h.tm.log.empty());  // nothing was sent
        setup(h);
        bool exact = true;
        CHECK(h.seq.channelLimit(Bus::Input, &exact) == 9 && !exact);  // 9 strips
        CHECK(!h.seq.start(cmd("totalmix input 10 mute"), ChannelTarget{Bus::Input, false, 9}, 1, h.now, err));
        CHECK(err == "Input 10 is past the inputs known so far, up to number 9. Use Voice, Learn Channel Names to "
                     "reach every input");
        CHECK(h.seq.start(cmd("totalmix input 3 mute"), ChannelTarget{Bus::Input, false, 2}, 1, h.now, err));
        const auto f = h.run();
        CHECK(f && f->ok && h.tm.mute[0][2] > 0.5f);
    }
    // Submix scans. As on the real TotalMix FX: /setSubmix counts mono output channels, right
    // halves and the submix shown get no answer, submix names are cut to 11 characters, and a
    // value past the last output crashes it.
    auto outputs = [](SeqHarness& h) {
        h.tm.names[2] = {"Speakers (Main)", "", "K2600", "", "Phones 1", "Phones 2", "AN 7/8", "",
                         "Out 9", "Out 10", "Out 11", "Out 12", "Analog Out 13/14", ""};
        h.tm.submixNames.clear();
        for (const auto& n : h.tm.names[2]) h.tm.submixNames.push_back(n.substr(0, 11));
    };
    {  // Learns every output, including the one shown (which never answers), and puts back the
       // submix, row, bank and page.
        SeqHarness h;
        setup(h, false);
        outputs(h);
        h.tm.bankStart = 2;  // Inputs row, bank starting at "AN 3"
        CHECK(h.seq.startSubmixScan(3, h.now, err));
        const auto f = h.run(120000);
        CHECK(!h.tm.crashed);
        CHECK(f && f->ok && f->text == "Learned 10 submix names");
        const auto& s = h.seq.submixes();
        CHECK(s.size() == 10 && s[0].index == 0 && s[0].name == "Speakers (M" && s[1].index == 2 &&
              s[1].name == "K2600" && s[9].index == 12 && s[9].name == "Analog Out ");
        CHECK(h.tm.submix == 0);
        CHECK(h.tm.bus == 0 && h.tm.bankStart == 2);
        CHECK(h.tm.page == 3);
        CHECK(h.seq.submixesVersion() == 1);
        // It never sent a /setSubmix value past the last output.
        bool past = false;
        for (const auto& l : h.tm.log) past = past || l == "/setSubmix 14" || l == "/setSubmix 13";
        CHECK(!past);
    }
    {  // Started on the Outputs row with another submix shown.
        SeqHarness h;
        setup(h, false);
        outputs(h);
        h.tm.bus = 2;
        h.tm.bankStart = 4;  // bank starting at "Phones 1"
        h.tm.submix = 4;
        CHECK(h.seq.startSubmixScan(1, h.now, err));
        const auto f = h.run(120000);
        CHECK(!h.tm.crashed);
        CHECK(f && f->ok && f->text == "Learned 10 submix names");
        CHECK(h.tm.submix == 4 && h.tm.bus == 2 && h.tm.bankStart == 4 && h.tm.page == 1);
    }
    {  // Noise scan: every strip of every row, the highest level of each, nothing else changed.
        SeqHarness h;
        setup(h);
        for (int c = 0; c < 10; ++c) h.tm.meter[0][c] = "-oo";
        h.tm.meter[0][2] = "-61.5";   // AN 3
        h.tm.meter[0][9] = "-75.0";   // ADAT 2, in the last bank, which overlaps the first
        h.tm.meter[1][1] = "-100.0";  // PB 2
        h.tm.meter[1][0] = h.tm.meter[1][2] = "-oo";
        h.tm.meter[2][0] = "-oo";     // Main; Phones sends no meter
        h.tm.bankStart = 2;
        h.tm.page = 2;
        CHECK(h.seq.startNoiseScan(2, 1000, h.now, err));
        const auto f = h.run(120000);
        CHECK(f && f->ok && f->text == "Noise check finished, 14 channels checked");
        CHECK(h.seq.noiseVersion() == 1);
        const auto& r = h.seq.noiseReadings();
        CHECK(r.size() == 14);
        auto find = [&](Bus b, const std::string& n) -> const CommandSequencer::NoiseReading* {
            for (const auto& x : r)
                if (x.bus == b && x.name == n) return &x;
            return nullptr;
        };
        const auto* an3 = find(Bus::Input, "AN 3");
        CHECK(an3 && an3->heard && near(an3->peakDb, -61.5));
        const auto* adat2 = find(Bus::Input, "ADAT 2");
        CHECK(adat2 && adat2->heard && near(adat2->peakDb, -75.0));
        const auto* an12 = find(Bus::Input, "AN 1/2");
        CHECK(an12 && an12->heard && an12->peakDb == CommandSequencer::kSilentDb);
        const auto* pb2 = find(Bus::Playback, "PB 2");
        CHECK(pb2 && pb2->heard && near(pb2->peakDb, -100.0));
        const auto* phones = find(Bus::Output, "Phones");
        CHECK(phones && !phones->heard);
        CHECK(!r.empty() && r.front().name == "AN 1/2" && r.back().name == "Phones");  // row and strip order
        CHECK(!h.tm.crashed);
        CHECK(h.tm.bus == 0 && h.tm.bankStart == 2 && h.tm.page == 2);  // row, bank and page put back
        bool numbers = false;
        for (const auto& l : h.tm.log) numbers = numbers || l.rfind("/setBankStart", 0) == 0 || l.rfind("/setSubmix", 0) == 0;
        CHECK(!numbers);  // only the row and bank buttons
        CHECK(parseLevelDb("-oo") == CommandSequencer::kSilentDb);
        CHECK(parseLevelDb("-42.5") && near(*parseLevelDb("-42.5"), -42.5));
        CHECK(!parseLevelDb("OVR"));
        CHECK(noiseSummary(r, -80) == "2 channels louder than -80 dB. Loudest: Input AN 3, -61.5 dB");
        CHECK(noiseSummary(r, -50) == "No channel is louder than -50 dB");
        const std::string rep = noiseReport(r, -80);
        CHECK(rep.find("2 channels are louder than -80 dB, loudest first:\nInput AN 3: -61.5 dB\nInput ADAT 2: -75.0 dB\n") !=
              std::string::npos);
        CHECK(rep.find("1 channel sent no level meter data, so it could not be checked:\nOutput Phones\n") != std::string::npos);
        CHECK(rep.find("All 13 channels with level data, loudest first:\nInput AN 3: -61.5 dB\n") != std::string::npos);
        CHECK(rep.find("Playback PB 2: -100.0 dB\nInput AN 1/2: silent\n") != std::string::npos);
    }
    {  // Noise scan with meters only as numbers, as a Fireface UFX+ sends them: any movement is noise.
        SeqHarness h;
        setup(h);
        for (int c = 0; c < 10; ++c) h.tm.level[0][c] = 0.0f;
        h.tm.level[0][2] = 0.07f;  // AN 3
        h.tm.level[1][1] = 0.3f;   // PB 2
        h.tm.level[1][0] = h.tm.level[1][2] = 0.0f;
        h.tm.level[2][0] = 0.0f;   // Main; Phones sends no meter
        CHECK(h.seq.startNoiseScan(1, 1000, h.now, err));
        const auto f = h.run(120000);
        CHECK(f && f->ok);
        const auto& r = h.seq.noiseReadings();
        const CommandSequencer::NoiseReading* an3 = nullptr;
        for (const auto& x : r)
            if (x.bus == Bus::Input && x.name == "AN 3") an3 = &x;
        CHECK(an3 && an3->heard && !an3->hasDb && near(an3->meterPeak, 0.07));
        CHECK(noiseSummary(r, -80) == "2 channels noisy. Loudest: Playback PB 2, 30% of the meter");
        const std::string rep = noiseReport(r, -80);
        CHECK(rep.find("with no dB values") != std::string::npos);
        CHECK(rep.find("2 channels are noisy, loudest first:\nPlayback PB 2: 30% of the meter\nInput AN 3: 7% of the meter\n") !=
              std::string::npos);
        CHECK(rep.find("Input AN 1/2: silent\n") != std::string::npos);
        CHECK(rep.find("could not be checked:\nOutput Phones\n") != std::string::npos);
    }
    {  // Submix scan with no reply: fails and keeps the old list.
        SeqHarness h;
        setup(h, false);
        h.tm.silent = true;
        CHECK(h.seq.startSubmixScan(1, h.now, err));
        const auto f = h.run(10000);
        CHECK(f && !f->ok && f->text == "No reply from TotalMix FX");
        CHECK(h.seq.submixes().empty());
    }
    // A saved layout, as the app keeps it in settings.xml after a scan.
    CommandSequencer::Layout saved;
    {
        SeqHarness h;
        setup(h, false);
        outputs(h);
        CHECK(h.seq.startSubmixScan(1, h.now, err));
        const auto f = h.run(120000);
        CHECK(f && f->ok);
        saved = h.seq.layout();
        CHECK(saved.submixes.size() == 10 && !saved.rowLast[2].empty() && saved.rowStrips[0].size() == 9);
    }
    {  // The saved layout fits: used at once, without selecting any submix.
        SeqHarness h;
        setup(h, false);
        outputs(h);
        h.tm.bankStart = 2;
        CHECK(h.seq.startLayoutCheck(saved, 1, h.now, err));
        const auto f = h.run(120000);
        CHECK(f && f->ok && f->text == "Using the submix names learned before");
        CHECK(h.seq.takeNotice().empty());
        CHECK(h.now < 3000);
        CHECK(h.seq.submixes().size() == 10 && h.seq.submixes()[1].name == "K2600");
        CHECK(h.seq.channelLimit(Bus::Input) == 9 && h.seq.channelLimit(Bus::Output) > 0);
        bool selected = false;
        for (const auto& l : h.tm.log) selected = selected || l.rfind("/setSubmix", 0) == 0;
        CHECK(!selected && !h.tm.crashed);
        CHECK(h.tm.bankStart == 2 && h.tm.page == 1);
    }
    {  // The submix shown was renamed in TotalMix FX: says so and learns the names again.
        SeqHarness h;
        setup(h, false);
        outputs(h);
        h.tm.names[2][0] = "Monitors";
        h.tm.submixNames[0] = "Monitors";
        CHECK(h.seq.startLayoutCheck(saved, 1, h.now, err));
        const auto f = h.run(120000);
        CHECK(!h.seq.takeNotice().empty());
        CHECK(f && f->ok && f->text == "Learned 10 submix names");
        CHECK(h.seq.submixes()[0].name == "Monitors" && !h.tm.crashed);
    }
    {  // A channel of the bank shown is not in the saved layout: learns again.
        SeqHarness h;
        setup(h, false);
        outputs(h);
        h.tm.names[0][3] = "Guitar";
        CHECK(h.seq.startLayoutCheck(saved, 1, h.now, err));
        const auto f = h.run(120000);
        CHECK(!h.seq.takeNotice().empty() && f && f->ok && f->text == "Learned 10 submix names");
    }
    {  // A submix number past the outputs (e.g. a hand-edited file) is never trusted.
        SeqHarness h;
        setup(h, false);
        outputs(h);
        auto bad = saved;
        bad.submixes.push_back({99, "Nowhere"});
        CHECK(h.seq.startLayoutCheck(bad, 1, h.now, err));
        const auto f = h.run(120000);
        CHECK(f && f->ok && f->text == "Learned 10 submix names" && !h.tm.crashed);
    }
    {  // A rename in the app changes the layout's names.
        SeqHarness h;
        setup(h, false);
        outputs(h);
        CHECK(h.seq.startLayoutCheck(saved, 1, h.now, err));
        CHECK(h.run(120000));
        const uint64_t v = h.seq.submixesVersion();
        h.seq.renameInLayout(Bus::Output, "K2600", "Kurzweil");
        CHECK(h.seq.submixesVersion() > v && h.seq.submixes()[1].name == "Kurzweil");
        const auto l = h.seq.layout();
        CHECK(std::find(l.rowStrips[2].begin(), l.rowStrips[2].end(), "Kurzweil") != l.rowStrips[2].end());
        CHECK(std::find(l.rowStrips[2].begin(), l.rowStrips[2].end(), "K2600") == l.rowStrips[2].end());
        h.seq.renameInLayout(Bus::Output, "Kurzweil", "");  // TotalMix's default name: unknown, kept
        CHECK(h.seq.submixes()[1].name == "Kurzweil");
    }
}

static void testFeedback() {
    using namespace rme::feedback;
    CHECK(sameName("Sea Legs", " sea legs "));
    CHECK(sameName("Long Name 1", "Long Name 12"));  // a submix label is cut to 11 characters
    CHECK(!sameName("Main", "Main 2"));
    CHECK(!sameName("", "Main"));

    // Same name on both rows; a name that matches two inputs is left out.
    const auto suggested = suggestPairs({"Main", "Sea Legs", "Cosmic", "Echo"}, {"AN 1", "Sea Legs", "Cosmic", "Echo", "ECHO"});
    CHECK(suggested.size() == 2);
    CHECK(suggested.size() == 2 && suggested[0] == (FxPair{"Sea Legs", "Sea Legs"}) &&
          suggested[1] == (FxPair{"Cosmic", "Cosmic"}));
    // TotalMix FX's default names are on both rows without being effects.
    CHECK(defaultName("AN 3") && defaultName("ADAT 13/14") && defaultName("MA 37/38") && defaultName("ma 1"));
    CHECK(!defaultName("K2600") && !defaultName("Sea Legs") && !defaultName("AN 3/") && !defaultName("AN") &&
          !defaultName("3 AN") && !defaultName("Synth 1 B"));
    const auto noDefaults = suggestPairs({"MA 37/38", "ADAT 9", "K2600"}, {"MA 37/38", "ADAT 9", "K2600"});
    CHECK(noDefaults.size() == 1 && noDefaults[0] == (FxPair{"K2600", "K2600"}));

    const std::vector<FxPair> pairs = {{"Sea Legs", "Sea Legs"}, {"Cosmic", "Cosmic"}};
    Levels levels;
    levels[{"Sea Legs", "Sea Legs"}] = 6.0;   // the Sea Legs return into its own send
    levels[{"Sea Legs", "Cosmic"}] = 2.5;     // Cosmic into Sea Legs ...
    levels[{"Cosmic", "Sea Legs"}] = 0.0;     // ... and Sea Legs into Cosmic
    levels[{"Cosmic", "Cosmic"}] = scale::kFaderMinDb;  // down: no loop
    levels[{"Main", "Sea Legs"}] = 0.0;       // not an effect send
    const auto loops = findLoops(pairs, levels);
    CHECK(loops.size() == 2);
    if (loops.size() == 2) {
        CHECK(describe(loops[0], pairs) ==
              "Feedback loop: the Sea Legs return is at +6.0 dB in its own send, the Sea Legs submix.");
        CHECK(describe(loops[1], pairs) ==
              "Feedback loop through 2 effects: the Sea Legs return is at +0.0 dB in the Cosmic submix, and the Cosmic "
              "return is at +2.5 dB in the Sea Legs submix.");
        CHECK(loopKey(loops[0], pairs) != loopKey(loops[1], pairs));
    }
    CHECK(summary(pairs, levels) == "2 feedback loops found");
    levels[{"Sea Legs", "Sea Legs"}] = scale::kFaderMinDb;
    levels[{"Cosmic", "Sea Legs"}] = scale::kFaderMinDb;
    CHECK(findLoops(pairs, levels).empty());
    CHECK(summary(pairs, levels) == "No feedback loops found");
    const std::string rep = report(pairs, levels, {"Reverb"});
    CHECK(rep.find("No feedback loops found.\n") == 0);
    CHECK(rep.find("Sea Legs submix, Sea Legs return\nCosmic submix, Cosmic return\n") != std::string::npos);
    CHECK(rep.find("Not checked, because TotalMix FX has no submix of that name now:\nReverb\n") != std::string::npos);
    CHECK(rep.find("Returns sent to these submixes:\nThe Cosmic return is at +2.5 dB in the Sea Legs submix\n") !=
          std::string::npos);

    // Levels seen on page 1: only on the Inputs row, once the submix is known.
    LiveLevels live;
    auto text = [](const char* a, const char* t) {
        OscMessage m(a);
        m.args.push_back(OscArg::makeString(t));
        return m;
    };
    live.onReceive(OscMessage::withFloat("/1/busInput", 1.0f));
    live.onReceive(text("/1/trackname1", "Sea Legs"));
    live.onReceive(OscMessage::withFloat("/1/volume1", static_cast<float>(scale::dbToFader(6.0))));
    Levels seen;
    CHECK(!live.commit(seen));  // no submix yet
    live.onReceive(text("/1/labelSubmix", "Sea Legs"));
    CHECK(live.takeChanged() && !live.takeChanged());
    CHECK(live.commit(seen) && seen.count({"Sea Legs", "Sea Legs"}) == 1 && near(seen[{"Sea Legs", "Sea Legs"}], 6.0, 0.1));
    CHECK(!live.commit(seen));  // nothing new
    live.onReceive(OscMessage::withFloat("/1/busPlayback", 1.0f));
    live.onReceive(OscMessage::withFloat("/1/volume1", 0.0f));
    CHECK(!live.commit(seen));  // the Playbacks row is not the returns

    {  // The scan: each send submix, every bank of the Inputs row; everything put back.
        SeqHarness h;
        h.tm.names[0] = {"AN 1/2", "", "AN 3", "AN 4", "AN 5", "AN 6", "AN 7", "AN 8", "ADAT 1", "Sea Legs", "Cosmic"};
        h.tm.names[1] = {"PB 1", "PB 2"};
        h.tm.names[2] = {"Main", "", "Phones", "Sea Legs", "Cosmic"};
        h.tm.submixNames = h.tm.names[2];
        std::string err;
        CHECK(h.seq.startSubmixScan(1, h.now, err));
        auto f = h.run(120000);
        CHECK(f && f->ok && !h.tm.crashed);
        h.tm.mix[{3, 9}] = static_cast<float>(scale::dbToFader(6.0));    // Sea Legs into the Sea Legs send
        h.tm.mix[{3, 10}] = static_cast<float>(scale::dbToFader(-3.0));  // Cosmic into Sea Legs
        h.tm.mix[{4, 2}] = static_cast<float>(scale::dbToFader(0.0));    // AN 3 into Cosmic: not a return
        h.tm.bus = 1;
        h.tm.submix = 2;  // Phones
        h.tm.page = 2;
        h.tm.log.clear();
        std::vector<voice::CommandSequencer::Submix> sends;
        for (const auto& s : h.seq.submixes())
            if (s.name == "Sea Legs" || s.name == "Cosmic") sends.push_back(s);
        sends.push_back({7, "Reverb"});  // not a submix TotalMix FX has: never selected
        CHECK(sends.size() == 3);
        CHECK(h.seq.startFeedbackScan(sends, 2, h.now, err));
        f = h.run(120000);
        CHECK(f && f->ok && f->text == "Feedback check finished, 2 sends checked");
        CHECK(!h.tm.crashed);
        CHECK(h.seq.feedbackVersion() == 1);
        CHECK(h.seq.feedbackSkipped() == std::vector<std::string>{"Reverb"});
        const auto& lv = h.seq.feedbackLevels();
        auto at = [&](const char* s, const char* r) {
            const auto it = lv.find({s, r});
            return it == lv.end() ? -999.0 : it->second;
        };
        CHECK(near(at("Sea Legs", "Sea Legs"), 6.0, 0.1));
        CHECK(near(at("Sea Legs", "Cosmic"), -3.0, 0.1));
        CHECK(near(at("Cosmic", "AN 3"), 0.0, 0.1));
        CHECK(at("Cosmic", "Sea Legs") <= scale::kFaderMinDb);  // read, and down
        CHECK(h.tm.submix == 2 && h.tm.bus == 1 && h.tm.page == 2);  // submix, row and page put back
        bool changes = false, badSubmix = false;
        for (const auto& l : h.tm.log) {
            changes = changes || l.find("/volume") != std::string::npos || l.rfind("/setBankStart", 0) == 0;
            badSubmix = badSubmix || l.rfind("/setSubmix 7", 0) == 0;
        }
        CHECK(!changes && !badSubmix);
        // Two sends, two banks each: a few presses to reach each end, not the safety limit.
        int presses = 0;
        for (const auto& l : h.tm.log) presses += l.rfind("/1/bank", 0) == 0 ? 1 : 0;
        CHECK(presses > 0 && presses <= 12);
        const auto found = findLoops(pairs, lv);
        CHECK(found.size() == 1 && describe(found[0], pairs) ==
                                       "Feedback loop: the Sea Legs return is at +6.0 dB in its own send, the Sea Legs submix.");
        // Nothing to select: refused before anything is sent.
        CHECK(!h.seq.startFeedbackScan({{7, "Reverb"}}, 2, h.now, err));
        CHECK(err.find("Mixer > Learn Submix Names") != std::string::npos);
    }
}

static void testRenameLearned() {
    voice::CommandSequencer seq([](const OscMessage&) {});
    seq.setLearnedNames({{voice::Bus::Playback, 71, "MA 41/42"}, {voice::Bus::Input, 5, "Voyager"}});
    const uint64_t v = seq.namesVersion();
    seq.renameLearned(voice::Bus::Playback, 71, "Rename Test");
    CHECK(seq.namesVersion() > v);
    bool found = false;
    for (const auto& n : seq.learnedNames())
        if (n.bus == voice::Bus::Playback && n.number == 71) found = n.name == "Rename Test";
    CHECK(found);
    seq.renameLearned(voice::Bus::Playback, 71, "");
    CHECK(seq.learnedNames().size() == 1);
    CHECK(seq.learnedNames()[0].name == "Voyager");
}

static void testMirror() {
    namespace ws = rme::workspace;
    // Two inputs, two playbacks and four outputs in two stereo pairs; output 0 is 02 in Mixer.
    auto val = [](const std::string& e, const std::string& v) { return "\t\t\t<val e=\"" + e + "\" v=\"" + v + ",\"/>\n"; };
    std::string head = "<Inputs>\n", mix = "<Mixer>\n";
    for (int i = 0; i < 2; ++i) head += "\t<val e=\"Name 0" + std::to_string(i) + "\" v=\"\"/>\n";
    head += "</Inputs>\n<Playbacks>\n";
    for (int i = 0; i < 2; ++i) head += "\t<val e=\"Name 0" + std::to_string(i) + "\" v=\"\"/>\n";
    head += "</Playbacks>\n<Outputs>\n";
    auto outputs = [&](const std::string& m2, const std::string& stereo2) {
        std::string s;
        for (int i = 0; i < 4; ++i) {
            const std::string n = " 0" + std::to_string(i);
            s += val("Stereo" + n, i < 2 ? "1.00,1.00" : stereo2 + ",1.00") + "\t<val e=\"Name" + n + "\" v=\"\"/>\n" +
                 val("Mirror To" + n, i < 2 ? "0.00,0.00" : m2 + ",0.00");
        }
        return s + "</Outputs>\n";
    };
    // A level and a pan ("" = no entry), each the current value and one snapshot.
    auto block = [&](int d, const std::string& level, const std::string& pan, const std::string& own) {
        const std::string n = " 0" + std::to_string(d) + " ";
        return val("Slider" + n + "00", level) + (pan.empty() ? "" : val("Pan" + n + "00", pan)) + val("Slider" + n + "03", level) +
               val("Slider" + n + "04", own);
    };
    mix += val("Pan 00 00", "0.00");
    const std::string first = mix + block(2, "-3.00,-5.00", "-0.50,0.10", "-34.00,1.00") + block(3, "-4.00,-5.00", "", "-34.00,1.00");
    const std::string tail = "</Mixer>\n";
    const std::string plain = head + outputs("0.00", "1.00") + first + block(4, "-9.00,-7.00", "", "-64.00,2.00") +
                              block(5, "-9.00,-7.00", "0.30,0.20", "-64.00,2.00") + tail;
    // The current mix is copied, with entries that only one of them had. The snapshots and the
    // output's own volume stay, and so does the second channel of the pair, as in TotalMix FX.
    const std::string mirrored = head + outputs("2.00", "1.00") + first + block(4, "-3.00,-7.00", "-0.50,0.00", "-64.00,2.00") +
                                 block(5, "-9.00,-7.00", "0.30,0.20", "-64.00,2.00") + tail;
    std::string doc = plain, err;
    int source = 9;
    CHECK(ws::readMirror(doc, 2, source, err) && source == -1);
    CHECK(ws::setMirror(doc, 0, 2, err) && doc == mirrored);
    CHECK(ws::readMirror(doc, 2, source, err) && source == 0);
    CHECK(ws::setMirror(doc, 0, 2, err) && doc == mirrored);  // again: nothing more
    // No chains of mirrors, in either direction.
    CHECK(!ws::setMirror(doc, 2, 0, err) && err.find("mirror of another output") != std::string::npos && doc == mirrored);
    // Removing it keeps the mix.
    const std::string removed = head + outputs("0.00", "1.00") + mirrored.substr(mirrored.find("<Mixer>"));
    CHECK(ws::removeMirror(doc, 2, err) && doc == removed);
    CHECK(!ws::removeMirror(doc, 2, err) && err.find("not a mirror") != std::string::npos && doc == removed);
    // Refused, and the file left alone: the same output, stereo to mono, no such output, no mixer.
    doc = plain;
    // A mono output that follows another: an entry the followed one lacks is cleared, or dropped if
    // nothing is left in it.
    const std::string monos = [&] {
        std::string m = plain;
        for (size_t p = m.find("v=\"1.00,1.00,"); p != std::string::npos; p = m.find("v=\"1.00,1.00,")) m.replace(p + 3, 4, "0.00");
        return m;
    }();
    doc = monos;
    CHECK(ws::setMirror(doc, 1, 3, err) && doc.find("\"Pan 05 00\" v=\"0.00,0.20,\"") != std::string::npos &&
          doc.find("\"Slider 05 00\" v=\"-4.00,-7.00,\"") != std::string::npos);
    CHECK(doc.find("Pan 04 00") == std::string::npos);
    CHECK(ws::readMirror(doc, 2, source, err) && source == -1);
    CHECK(ws::readMirror(doc, 3, source, err) && source == 1);
    doc = plain;
    CHECK(!ws::setMirror(doc, 2, 2, err) && doc == plain);
    CHECK(!ws::setMirror(doc, 0, 8, err) && doc == plain);
    std::string mono = head + outputs("0.00", "0.00") + plain.substr(plain.find("<Mixer>")), kept = mono;
    CHECK(!ws::setMirror(mono, 0, 2, err) && err.find("mono") != std::string::npos && mono == kept);
    std::string cut = plain.substr(0, plain.find("<Mixer>")), cutKept = cut;
    CHECK(!ws::setMirror(cut, 0, 2, err) && err.find("Mixer") != std::string::npos && cut == cutKept);
}

static void testWorkspace() {
    namespace ws = rme::workspace;
    // The layout of a TotalMix FX workspace: window state first (which also has "Name" entries),
    // then the device with its Inputs, Playbacks and Outputs sections.
    const std::string original =
        "<Windows>\n\t<Frame0>\n\t\t<Cache0>\n\t\t\t<val e=\"Name 04\" v=\"Voyager\"/>\n\t\t</Cache0>\n"
        "\t</Frame0>\n</Windows>\n<FirefaceUFX+1>\n\t<FirefaceUFX+1>\n"
        "\t\t<Inputs>\n\t\t\t<val e=\"Stereo 04\" v=\"1.00,\"/>\n\t\t\t<val e=\"Name 04\" v=\"Voyager\"/>\n"
        "\t\t\t<val e=\"Name 05\" v=\"\"/>\n\t\t</Inputs>\n"
        "\t\t<Playbacks>\n\t\t\t<val e=\"Name 04\" v=\"\"/>\n\t\t\t<val e=\"Name 70\" v=\"\"/>\n\t\t</Playbacks>\n"
        "\t\t<Outputs>\n\t\t\t<val e=\"Name 04\" v=\"Voyager\"/>\n\t\t\t<val e=\"Name 07\" v=\"A &amp; B\"/>\n"
        "\t\t</Outputs>\n\t</FirefaceUFX+1>\n</FirefaceUFX+1>\n";
    std::string doc = original, name, err;

    CHECK(std::string(ws::sectionName(1)) == "Playbacks");
    CHECK(ws::readChannelName(doc, 0, 4, name, err) && name == "Voyager");
    CHECK(ws::readChannelName(doc, 1, 70, name, err) && name.empty());  // default name
    CHECK(ws::readChannelName(doc, 2, 7, name, err) && name == "A & B");
    CHECK(!ws::readChannelName(doc, 1, 5, name, err) && err.find("Playbacks channel 6") != std::string::npos);
    CHECK(!ws::readChannelName(doc, 3, 0, name, err));

    // Renaming changes that one value and nothing else.
    CHECK(ws::setChannelName(doc, 1, 70, "Rename Test", err));
    std::string expected = original;
    const std::string from = "<val e=\"Name 70\" v=\"\"/>";
    expected.replace(expected.find(from), from.size(), "<val e=\"Name 70\" v=\"Rename Test\"/>");
    CHECK(doc == expected);
    CHECK(ws::readChannelName(doc, 1, 70, name, err) && name == "Rename Test");
    // Only the Inputs entry changes, not the window cache or the Outputs entry of the same number.
    CHECK(ws::setChannelName(doc, 0, 4, "Moog", err));
    CHECK(ws::readChannelName(doc, 0, 4, name, err) && name == "Moog");
    CHECK(ws::readChannelName(doc, 2, 4, name, err) && name == "Voyager");
    CHECK(doc.find("<val e=\"Name 04\" v=\"Voyager\"/>\n\t\t</Cache0>") != std::string::npos);
    // Back to the default name.
    CHECK(ws::setChannelName(doc, 1, 70, "", err));
    CHECK(ws::readChannelName(doc, 1, 70, name, err) && name.empty());

    // Names TotalMix FX would not keep are refused, and the file is left alone.
    const std::string before = doc;
    CHECK(!ws::setChannelName(doc, 1, 70, "Twelve chars", err) && err.find("at most 11") != std::string::npos);
    CHECK(!ws::setChannelName(doc, 1, 70, "A \"quote\"", err));
    CHECK(!ws::setChannelName(doc, 1, 70, "R&B", err));
    CHECK(!ws::setChannelName(doc, 1, 70, " Lead", err));
    CHECK(!ws::setChannelName(doc, 1, 70, "Caf\xc3\xa9", err));
    CHECK(!ws::setChannelName(doc, 1, 5, "Bass", err));  // no such entry
    CHECK(doc == before);
    CHECK(ws::checkName("3rd Wave-1R").empty());
    CHECK(ws::checkName("").empty());

    // A file that is not a workspace, or one whose section appears twice, is not touched.
    std::string notWs = "<Preferences/>";
    CHECK(!ws::setChannelName(notWs, 0, 0, "Bass", err) && err.find("no Inputs section") != std::string::npos);
    std::string twice = original + "<Inputs>\n<val e=\"Name 04\" v=\"\"/>\n</Inputs>\n";
    CHECK(!ws::setChannelName(twice, 0, 4, "Bass", err) && err.find("more than one Inputs") != std::string::npos);

    CHECK(ws::quickWorkspaceFile(1) == "preset1.tmws");
    const auto names = ws::quickWorkspaceNames(
        "<QuickWorkspace>\n<Presets>\n<val e=\"PresetName1\" v=\"FeelTheNoize\"/>\n<val e=\"PresetName2\" v=\"\"/>\n"
        "<val e=\"PresetName12\" v=\"Live\"/>\n<val e=\"LastPresetSel\" v=\"0\"/>\n</Presets>\n</QuickWorkspace>\n");
    CHECK(names.size() == 30);
    CHECK(names[0] == "FeelTheNoize");
    CHECK(names[1].empty());
    CHECK(names[11] == "Live");
    CHECK(names[29].empty());
}

static void testMackie() {
    using namespace rme::mackie;
    // ---- Protocol ----
    auto ev = parse(Bytes{0x90, 0x03, 0x7F});
    CHECK(ev && ev->type == Event::Type::Button && ev->index == 3 && ev->down);
    ev = parse(Bytes{0x90, 0x03, 0x00});
    CHECK(ev && ev->type == Event::Type::Button && !ev->down);
    ev = parse(Bytes{0x80, 0x34, 0x40});
    CHECK(ev && ev->type == Event::Type::Button && ev->index == 0x34 && !ev->down);
    ev = parse(Bytes{0x90, 0x6A, 0x7F});
    CHECK(ev && ev->type == Event::Type::Touch && ev->index == 2 && ev->down);
    ev = parse(Bytes{0x90, 0x70, 0x7F});
    CHECK(ev && ev->type == Event::Type::Touch && ev->index == kMasterFader);
    ev = parse(Bytes{0xB0, 0x13, 0x41});
    CHECK(ev && ev->type == Event::Type::VPot && ev->index == 3 && ev->value == -1);
    ev = parse(Bytes{0xB0, 0x10, 0x05});
    CHECK(ev && ev->type == Event::Type::VPot && ev->index == 0 && ev->value == 5);
    ev = parse(Bytes{0xB0, 0x3C, 0x01});
    CHECK(ev && ev->type == Event::Type::Jog && ev->value == 1);
    ev = parse(Bytes{0xE2, 0x7F, 0x7F});
    CHECK(ev && ev->type == Event::Type::Fader && ev->index == 2 && ev->value == kFaderMax);
    ev = parse(Bytes{0xE8, 0x00, 0x40});
    CHECK(ev && ev->type == Event::Type::Fader && ev->index == kMasterFader && ev->value == 8192);
    CHECK(!parse(Bytes{0xE9, 0x00, 0x40}));  // no fader on channel 10
    CHECK(!parse(Bytes{0xB0, 0x07, 0x40}));  // not a Mackie control change
    CHECK(!parse(Bytes{0xF8}));
    CHECK((faderMessage(2, 1.0) == Bytes{0xE2, 0x7F, 0x7F}));
    CHECK((faderMessage(kMasterFader, 0.0) == Bytes{0xE8, 0x00, 0x00}));
    CHECK((ledMessage(0x10, true) == Bytes{0x90, 0x10, 0x7F}));
    CHECK((ringMessage(1, 0.5) == Bytes{0xB0, 0x31, 6}));
    CHECK((ringMessage(1, 0.0) == Bytes{0xB0, 0x31, 1}));
    CHECK(lcdCell("Phones 1/2") == "Phones ");
    CHECK(lcdCell("AN 1") == "AN 1   ");
    CHECK(lcdCell("Caf\xc3\xa9") == "Caf?   ");
    CHECK((lcdMessage(56, "ab") == Bytes{0xF0, 0x00, 0x00, 0x66, 0x14, 0x12, 56, 'a', 'b', 0xF7}));
    CHECK(buttonName(0x34) == "Name/Value");
    CHECK(buttonName(0x38) == "F3");
    CHECK(buttonName(0x11) == "Mute 2");
    CHECK(buttonName(0x7F).empty());

    // ---- Surface ----
    std::vector<OscMessage> osc;
    std::vector<Bytes> midi;
    std::vector<std::string> said;
    std::vector<std::pair<std::string, std::string>> changes;
    std::vector<Nav> navs;
    std::vector<voice::Command> runs;
    bool allow = true;
    SurfaceHost host;
    host.beginChange = [&]() { return allow; };
    host.sendOsc = [&](const OscMessage& m) { osc.push_back(m); };
    host.sendMidi = [&](const Bytes& b) { midi.push_back(b); };
    host.say = [&](const std::string& t) { said.push_back(t); };
    host.sayChange = [&](const std::string& k, const std::string& t) { changes.emplace_back(k, t); };
    host.navigate = [&](Nav n) { navs.push_back(n); };
    host.run = [&](const voice::Command& c) { runs.push_back(c); };
    Surface s(host);
    s.setSubmixes({{0, "AN 1/2"}, {2, "Phones 1/2"}, {4, "ADAT 1/2"}});
    auto text = [](const std::string& a, const std::string& t) {
        OscMessage m(a);
        m.args.push_back(OscArg::makeString(t));
        return m;
    };
    s.onOsc(OscMessage::withFloat("/1/busInput", 1.0f));
    s.onOsc(text("/1/trackname1", "AN 1"));
    s.onOsc(text("/1/trackname2", "AN 2 "));
    s.onOsc(OscMessage::withFloat("/1/volume1", 0.5f));
    s.onOsc(OscMessage::withFloat("/1/mute/1/2", 1.0f));
    s.onOsc(text("/1/labelSubmix", "Phones 1/2"));
    s.onOsc(OscMessage::withFloat("/2/volume1", 1.0f));  // page 2 is not the surface's
    CHECK(s.row() == 0);
    CHECK(s.submix() == "Phones 1/2");
    CHECK(s.position() == "Submix Phones 1/2, Inputs row, channels AN 1 to AN 2");
    int64_t t = 1000;
    s.tick(t);
    auto sent = [&](const Bytes& b) { return std::find(midi.begin(), midi.end(), b) != midi.end(); };
    CHECK(sent(faderMessage(0, 0.5)));
    CHECK(sent(ledMessage(note::kMute + 1, true)));
    CHECK(sent(ledMessage(note::kViewInputs, true)));
    bool lcdNames = false;
    for (const auto& b : midi)
        if (b.size() > 7 && b[6] == 0 && std::string(b.begin() + 7, b.begin() + 21) == "AN 1   AN 2   ") lcdNames = true;
    CHECK(lcdNames);

    // Touch says the channel and its level; the fader's moves go to TotalMix FX once per tick.
    s.onMidi(Bytes{0x90, 0x68, 0x7F}, t);
    CHECK(!said.empty() && said.back() == "AN 1, " + scale::formatDb(scale::faderToDb(0.5)));
    midi.clear();
    s.onMidi(Bytes{0xE0, 0x00, 0x20}, t);  // 4096
    s.onMidi(Bytes{0xE0, 0x7F, 0x7F}, t);
    s.tick(t += 20);
    CHECK(osc.size() == 1 && osc.back().address == "/1/volume1" && near(osc.back().number(), 1.0));
    s.onOsc(OscMessage::withFloat("/1/volume1", 0.9f));  // TotalMix FX's answer while it is touched
    s.tick(t += 1000);
    CHECK(!sent(faderMessage(0, 0.9)));  // the motor leaves the hand alone
    s.onMidi(Bytes{0x90, 0x68, 0x00}, t);
    s.tick(t += 100);
    CHECK(!sent(faderMessage(0, 0.9)));  // not straight after letting go either
    s.tick(t += 500);
    CHECK(sent(faderMessage(0, 0.9)));

    // V-Pot, its push, mute and solo.
    osc.clear();
    s.onMidi(Bytes{0xB0, 0x11, 0x03}, t);
    s.onMidi(Bytes{0xB0, 0x11, 0x02}, t);
    s.tick(t += 20);
    CHECK(osc.size() == 1 && osc[0].address == "/1/pan2" && near(osc[0].number(), 0.55));
    s.onMidi(Bytes{0x90, 0x21, 0x7F}, t);
    s.onMidi(Bytes{0x90, 0x11, 0x7F}, t);  // Mute 2: on, so it is turned off
    s.onMidi(Bytes{0x90, 0x08, 0x7F}, t);  // Solo 1
    s.tick(t += 20);
    CHECK(osc.size() == 4);
    if (osc.size() == 4) {
        CHECK(osc[1].address == "/1/mute/1/2" && osc[1].number() == 0.0f);
        CHECK(osc[2].address == "/1/solo/1/1" && osc[2].number() == 1.0f);
        CHECK(osc[3].address == "/1/pan2" && near(osc[3].number(), 0.5));
    }

    // TotalMix FX's answers to changes from the surface are said; other changes are left to the app.
    CHECK(!changes.empty() && changes.back().first == "/1/volume1");  // the answer to the fader move
    changes.clear();
    s.onOsc(OscMessage::withFloat("/1/mute/1/2", 0.0f));
    s.onOsc(OscMessage::withFloat("/1/mute/1/3", 1.0f));
    CHECK(changes.size() == 1 && changes[0].first == "/1/mute/1/2" && changes[0].second == "AN 2 Mute off");
    s.onOsc(OscMessage::withFloat("/1/pan2", 0.5f));
    CHECK(changes.size() == 2 && changes[1].second == "AN 2 Pan " + scale::formatPan(0.5));
    s.tick(t += 2000);
    s.onOsc(OscMessage::withFloat("/1/mute/1/2", 1.0f));  // too late to be an answer
    CHECK(changes.size() == 2);

    // Jog wheel: the next submix; past the last one it says so.
    osc.clear();
    said.clear();
    s.onMidi(Bytes{0xB0, 0x3C, 0x01}, t);
    s.tick(t += 20);
    CHECK(osc.size() == 1 && osc[0].address == "/setSubmix" && osc[0].number() == 4.0f);
    s.onMidi(Bytes{0xB0, 0x3C, 0x01}, t);  // before TotalMix FX has answered
    s.tick(t += 20);
    CHECK(osc.size() == 1);
    CHECK(!said.empty() && said.back() == "Submix ADAT 1/2, last");
    s.onOsc(text("/1/labelSubmix", "ADAT 1/2"));
    s.onMidi(Bytes{0xB0, 0x3C, 0x42}, t);  // two steps back
    s.tick(t += 20);
    CHECK(osc.size() == 2 && osc[1].number() == 0.0f);

    // Rec chooses the submix on the Outputs row only.
    said.clear();
    s.onMidi(Bytes{0x90, 0x00, 0x7F}, t);
    CHECK(!said.empty() && said.back().find("Outputs row") != std::string::npos);
    s.onOsc(OscMessage::withFloat("/1/busOutput", 1.0f));
    s.onOsc(text("/1/trackname1", "Phones 1/2"));
    s.onOsc(text("/1/labelSubmix", "AN 1/2"));
    osc.clear();
    s.tick(t += 2000);
    CHECK(sent(ledMessage(note::kViewOutputs, true)));
    s.onMidi(Bytes{0x90, 0x00, 0x7F}, t);
    CHECK(osc.size() == 1 && osc[0].address == "/setSubmix" && osc[0].number() == 2.0f);
    s.onMidi(Bytes{0x90, 0x01, 0x7F}, t);  // AN 2 is not a submix
    CHECK(!said.empty() && said.back() == "AN 2 is not a submix");
    s.onOsc(text("/1/labelSubmix", "Phones 1/2"));
    midi.clear();
    s.tick(t += 20);
    CHECK(sent(ledMessage(note::kRec, true)));
    osc.clear();
    s.onMidi(Bytes{0x90, 0x08, 0x7F}, t);  // Solo on the Outputs row is cue
    CHECK(osc.size() == 1 && osc[0].address == "/1/cue/1/1");

    // Navigation, position, snapshots and unused buttons.
    s.onMidi(Bytes{0x90, note::kCursorDown, 0x7F}, t);
    s.onMidi(Bytes{0x90, note::kCursorDown, 0x00}, t);  // releases do nothing
    s.onMidi(Bytes{0x90, note::kBankRight, 0x7F}, t);
    s.onMidi(Bytes{0x90, note::kViewInputs, 0x7F}, t);
    CHECK((navs == std::vector<Nav>{Nav::RowNext, Nav::BankNext, Nav::RowInputs}));
    s.onMidi(Bytes{0x90, note::kNameValue, 0x7F}, t);
    CHECK(said.back() == "Submix Phones 1/2, Outputs row, channels Phones 1/2 to AN 2");
    s.onMidi(Bytes{0x90, 0x38, 0x7F}, t);
    CHECK(runs.size() == 1 && runs[0].action == voice::Action::Snapshot && runs[0].snapshot == 3);
    s.onMidi(Bytes{0x90, 0x50, 0x7F}, t);
    CHECK(said.back() == "Save, not used");
    osc.clear();
    s.onMidi(Bytes{0x90, note::kStop, 0x7F}, t);
    CHECK(osc.size() == 1 && osc[0].address == "/1/mainDim" && osc[0].number() == 1.0f);

    // Refused changes are not sent; strips past the bank size do nothing.
    allow = false;
    osc.clear();
    s.onMidi(Bytes{0xE1, 0x00, 0x40}, t);
    s.onMidi(Bytes{0x90, 0x10, 0x7F}, t);
    s.tick(t += 20);
    CHECK(osc.empty());
    allow = true;
    s.setBankSize(4);
    s.onMidi(Bytes{0xE5, 0x00, 0x40}, t);
    s.tick(t += 20);
    CHECK(osc.empty());
    s.onMidi(Bytes{0x90, 0x6D, 0x7F}, t);
    CHECK(said.back() == "No channel: the bank has 4 strips");
    s.onMidi(Bytes{0x90, 0x70, 0x7F}, t);
    CHECK(said.back() == "Main out");
    CHECK(s.stripName(2) == "Channel 3");

    // Shift twice quickly: help mode, where buttons say what they do and change nothing.
    osc.clear();
    s.onMidi(Bytes{0x90, note::kShift, 0x7F}, t);
    s.onMidi(Bytes{0x90, note::kShift, 0x7F}, t += 200);
    CHECK(said.back().find("Help mode on") == 0);
    s.onMidi(Bytes{0x90, 0x11, 0x7F}, t);
    CHECK(said.back() == "Mute 2: mute AN 2");
    s.onMidi(Bytes{0x90, note::kStop, 0x7F}, t);
    CHECK(said.back() == "Stop: dim");
    s.onMidi(Bytes{0x90, 0x16, 0x7F}, t);
    CHECK(said.back() == "Mute 7: no channel");
    s.onMidi(Bytes{0xB0, 0x10, 0x01}, t);
    CHECK(said.back().find("V-Pot 1: pan of ") == 0);
    s.onMidi(Bytes{0xE0, 0x00, 0x40}, t);
    CHECK(said.back().find("Fader 1: volume of ") == 0);
    s.tick(t += 20);
    CHECK(osc.empty());
    s.onMidi(Bytes{0x90, note::kShift, 0x7F}, t += 1000);  // too slow for a double tap
    s.onMidi(Bytes{0x90, note::kShift, 0x7F}, t += 1000);
    CHECK(said.back().find("Fader 1") == 0);
    s.onMidi(Bytes{0x90, note::kShift, 0x7F}, t += 100);
    CHECK(said.back() == "Help mode off");
}

static void testBeatStepPro() {
    using namespace rme::mackie;
    std::vector<OscMessage> osc;
    std::vector<Bytes> midi;
    std::vector<std::string> said;
    std::vector<Nav> navs;
    std::vector<voice::Command> runs;
    SurfaceHost host;
    host.beginChange = [&]() { return true; };
    host.sendOsc = [&](const OscMessage& m) { osc.push_back(m); };
    host.sendMidi = [&](const Bytes& b) { midi.push_back(b); };
    host.say = [&](const std::string& t) { said.push_back(t); };
    host.navigate = [&](Nav n) { navs.push_back(n); };
    host.run = [&](const voice::Command& c) { runs.push_back(c); };
    Surface s(host);
    s.setModel(Model::BeatStepPro);
    s.setName("Booth");
    s.setSubmixes({{0, "AN 1/2"}, {2, "Phones 1/2"}});
    auto text = [](const std::string& a, const std::string& t) {
        OscMessage m(a);
        m.args.push_back(OscArg::makeString(t));
        return m;
    };
    s.onOsc(OscMessage::withFloat("/1/busInput", 1.0f));
    s.onOsc(text("/1/trackname1", "AN 1"));
    s.onOsc(text("/1/trackname2", "AN 2"));
    s.onOsc(OscMessage::withFloat("/1/volume1", 0.5f));
    s.onOsc(text("/1/labelSubmix", "AN 1/2"));
    int64_t t = 1000;
    s.tick(t);
    CHECK(midi.empty());  // nothing goes back to a BeatStep Pro
    auto bend = [](int ch, int v) {  // v: -8192..8191, as the BeatStep Pro's knobs report
        const int u = v + 8192;
        return Bytes{static_cast<uint8_t>(0xE0 | ch), static_cast<uint8_t>(u & 0x7F), static_cast<uint8_t>(u >> 7)};
    };

    // A bottom knob's first reading only says where it is; later ones change the volume by the difference.
    s.onMidi(bend(0, -7961), t);
    s.tick(t += 20);
    CHECK(osc.empty());
    CHECK(!said.empty() && said.back() == "AN 1, " + scale::formatDb(scale::faderToDb(0.5)));
    s.onMidi(bend(0, -7833), t);
    s.tick(t += 20);
    CHECK(osc.size() == 1 && osc[0].address == "/1/volume1" && near(osc[0].number(), 0.5 + 128.0 / kFaderMax));
    s.onOsc(OscMessage::withFloat("/1/volume1", 0.5f));  // a late echo does not undo the step
    s.onMidi(bend(0, -7961), t);
    s.onMidi(bend(0, -8192), t);
    s.onMidi(bend(0, -8192), t);  // at its end the knob repeats its value: one more click down
    s.tick(t += 20);
    CHECK(osc.size() == 2 && near(osc[1].number(), 0.5 - 359.0 / kFaderMax));
    s.onMidi(bend(1, 8176), t);
    s.onMidi(bend(1, 8176), t);  // knob 2: first reading, then the top end
    s.tick(t += 20);
    CHECK(osc.size() == 2);  // AN 2's level is not known yet
    CHECK(said.back() == "AN 2, level not known yet");

    // Top knobs pan, after a first turn that only says the channel; step 1 is Solo 1, step 2 Mute 1.
    osc.clear();
    s.onMidi(Bytes{0xB0, 0x10, 0x01}, t);
    s.tick(t += 20);
    CHECK(osc.empty() && said.back() == "AN 1, pan Center");
    s.onMidi(Bytes{0xB0, 0x10, 0x01}, t);
    s.onMidi(Bytes{0x90, 0x08, 0x7F}, t);
    s.onMidi(Bytes{0x90, 0x08, 0x00}, t);
    s.onMidi(Bytes{0x90, 0x10, 0x7F}, t);
    s.tick(t += 20);
    CHECK(osc.size() == 3);
    if (osc.size() == 3) {
        CHECK(osc[0].address == "/1/solo/1/1");
        CHECK(osc[1].address == "/1/mute/1/1");
        CHECK(osc[2].address == "/1/pan1");
    }

    // A note on another channel (a sequencer sharing the port) is not a step button.
    osc.clear();
    s.onMidi(Bytes{0x94, 0x08, 0x64}, t);
    s.onMidi(Bytes{0xB4, 0x10, 0x01}, t);
    s.tick(t += 20);
    CHECK(osc.empty());

    // Pads: the bottom row only, on channel 1. Pad 8 held gives the second job.
    osc.clear();
    auto pad = [&](int cc, bool down) { s.onPadMidi(Bytes{0xB0, static_cast<uint8_t>(cc), static_cast<uint8_t>(down ? 127 : 0)}, t); };
    pad(41, true);
    pad(41, false);
    pad(47, true);
    pad(40, true);
    pad(40, false);
    pad(47, false);
    CHECK((navs == std::vector<Nav>{Nav::BankNext, Nav::RowPrev}));
    pad(51, true);  // top row (and Stop): ignored
    s.onPadMidi(Bytes{0x90, 40, 100}, t);  // a sequencer note: ignored
    s.onPadMidi(Bytes{0xB1, 44, 127}, t);  // another channel: ignored
    pad(44, true);
    pad(43, true);
    s.tick(t += 20);
    CHECK(osc.size() == 2);
    if (osc.size() == 2) {
        CHECK(osc[0].address == "/1/mainDim");
        CHECK(osc[1].address == "/setSubmix" && osc[1].number() == 2.0f);
    }
    s.onOsc(text("/1/labelSubmix", "Phones 1/2"));

    // Pad 8 tapped: where you are, once it is clear that no second tap follows.
    said.clear();
    pad(47, true);
    pad(47, false);
    s.tick(t += 100);
    CHECK(said.empty());
    s.tick(t += 400);
    CHECK(said.size() == 1 && said[0] == "Submix Phones 1/2, Inputs row, channels AN 1 to AN 2");

    // Pad 8 twice: help mode. Nothing changes; each control says what it does.
    osc.clear();
    navs.clear();
    pad(47, true);
    pad(47, false);
    t += 150;
    pad(47, true);
    pad(47, false);
    s.tick(t += 1000);
    CHECK(said.back().find("Help mode on") == 0);
    pad(40, true);
    CHECK(said.back() == "Pad 1: previous bank. With pad 8 held: previous row");
    pad(47, true);
    pad(45, true);
    CHECK(said.back() == "Pad 8 and Pad 6: speaker B");
    pad(47, false);
    s.onMidi(Bytes{0x90, 0x11, 0x7F}, t);
    CHECK(said.back() == "Step 4: mute AN 2");
    s.onMidi(Bytes{0x90, 0x08, 0x7F}, t);
    CHECK(said.back() == "Step 1: solo AN 1");
    s.onMidi(Bytes{0xB0, 0x11, 0x41}, t);
    CHECK(said.back().find("Top knob 2: pan of AN 2, now ") == 0);
    s.onMidi(bend(0, -7000), t);
    CHECK(said.back().find("Bottom knob 1: volume of AN 1, now ") == 0);
    s.tick(t += 20);
    CHECK(osc.empty() && navs.empty());
    pad(47, true);
    pad(47, false);
    s.tick(t += 1000);
    CHECK(said.back().find("Pad 8: tap") == 0);
    pad(47, true);
    pad(47, false);
    t += 100;
    pad(47, true);
    pad(47, false);
    CHECK(said.back() == "Help mode off");
    s.onMidi(bend(0, -6872), t);  // the knob moved in help mode: only the new click counts
    s.tick(t += 20);
    CHECK(osc.size() == 1 && osc[0].address == "/1/volume1");

    // The top row, once given control changes 102-109: rows, channel moves, undo, Main out volume;
    // with pad 8 held, snapshots.
    navs.clear();
    osc.clear();
    pad(102, true);
    pad(106, true);
    pad(107, true);
    CHECK((navs == std::vector<Nav>{Nav::RowInputs, Nav::ChannelNext}));
    CHECK(runs.size() == 1 && runs[0].action == voice::Action::Undo);
    pad(47, true);
    pad(104, true);
    pad(47, false);
    CHECK(runs.size() == 2 && runs[1].action == voice::Action::Snapshot && runs[1].snapshot == 3);
    pad(109, true);
    CHECK(said.back() == "Main out level not known yet");
    s.onOsc(OscMessage::withFloat("/1/mastervolume", static_cast<float>(scale::dbToFader(-10.0))));
    pad(109, true);
    pad(108, true);
    pad(108, true);
    s.tick(t += 20);
    CHECK(osc.size() == 1 && osc[0].address == "/1/mastervolume" && near(scale::faderToDb(osc[0].number()), -11.0, 0.05));

    // KNOBS off: a knob sends 64 then 65 on the first port. That is said (not every click), and the
    // next Mackie Control knob message says that Mackie mode is on.
    said.clear();
    pad(10, false);  // value 0: not a knob click
    CHECK(said.empty());
    s.onPadMidi(Bytes{0xB0, 10, 64}, t);
    s.onPadMidi(Bytes{0xB0, 10, 65}, t);
    s.onPadMidi(Bytes{0xB0, 18, 64}, t += 100);
    CHECK(said.size() == 1 && said[0] == "Booth: the knobs are not in Mackie mode. In Control Mode, press KNOBS.");
    s.onMidi(Bytes{0xB0, 0x12, 0x01}, t += 1000);  // top knob 3, first turn
    CHECK(said.size() == 2 && said[1] == "Mackie mode on. Channel 3, pan Center");
    s.onMidi(Bytes{0xB0, 0x12, 0x01}, t += 100);
    s.tick(t += 20);
    CHECK(said.size() == 2);  // the second turn changes the pan, without saying "Mackie mode on" again
    // Through a MIDI interface the knobs may share the port: CC 18 at 64 then 65 is not top knob 3.
    osc.clear();
    s.onMidi(Bytes{0xB0, 0x12, 64}, t += 6000);
    s.onMidi(Bytes{0xB0, 0x12, 65}, t);
    s.tick(t += 20);
    CHECK(osc.empty());
    CHECK(said.back().find("not in Mackie mode") != std::string::npos);
}

static void testClip() {
    using namespace rme::voice;
    using clip::Reading;
    std::string err;

    // Report and summary.
    CHECK(clip::percent(0.694f) == "69%" && clip::percent(1.0f) == "100%" && clip::percent(-1.0f) == "0%");
    std::vector<Reading> r(6);
    r[0] = {Bus::Input, "Gemini (U)", true, 0.61f, 0, std::nullopt};
    r[1] = {Bus::Input, "Sea Legs", true, 0.69f, 0, std::nullopt};
    r[2] = {Bus::Input, "Cosmic", true, 0.0f, 0, std::nullopt};
    r[3] = {Bus::Output, "3rd Wave", true, 1.0f, 6, -0.6};
    r[4] = {Bus::Output, "Sea Legs", true, 0.44f, 0, 0.0};
    r[5] = {Bus::Output, "Phones", false, 0.0f, 0, std::nullopt};
    clip::Sources src;
    src["3rd Wave"] = {{Bus::Input, "Gemini (U)", 5.5}, {Bus::Input, "Sea Legs", -0.6}, {Bus::Input, "Cosmic", -0.6},
                       {Bus::Playback, "AN 5/6", 6.0}};
    const std::vector<feedback::FxPair> pairs = {{"Sea Legs", "Sea Legs"}, {"Cosmic", "Cosmic"}};
    CHECK(clip::summary(r) == "Clipping on 1 channel: Output 3rd Wave");
    const std::string rep = clip::report(r, src, pairs);
    CHECK(rep.find("1 channel clipped, most often first.\n\nOutput 3rd Wave reached the top of its meter 6 times.\n"
                   "An output clips when its submix adds up to too much.\nIts own fader is at -0.6 dB.\n") !=
          std::string::npos);
    CHECK(rep.find("Channels turned up in its submix that were playing, loudest meter first:\n"
                   "Input Sea Legs at -0.6 dB, meter 69%\nInput Gemini (U) at +5.5 dB, meter 61%\n") != std::string::npos);
    CHECK(rep.find("2 channels more turned up in its submix but silent during the check: Input Cosmic and Playback "
                   "AN 5/6.\n") != std::string::npos);
    CHECK(rep.find("Input Gemini (U) is above 0 dB in this submix, so boosted on the way to this output: turn it "
                   "down first.\n") != std::string::npos);
    CHECK(rep.find("Effects that come back louder than they go out:\nThe Sea Legs return peaked at 69% of the meter, "
                   "its send at 44%.\n") != std::string::npos);
    CHECK(rep.find("The Cosmic return") == std::string::npos);  // its send was not heard
    CHECK(rep.find("Channels that played, loudest first:\nOutput 3rd Wave: 100%, reached the top 6 times\n") !=
          std::string::npos);
    CHECK(rep.find("Silent during the check: Input Cosmic.\n") != std::string::npos);
    CHECK(rep.find("1 channel sent no level meter data, so it could not be checked: Output Phones.\n") !=
          std::string::npos);
    {
        auto quiet = r;
        quiet[3].clips = 0;
        quiet[3].peak = 0.76f;
        CHECK(clip::summary(quiet) == "Nothing clipped. Loudest: Output 3rd Wave, 76% of the meter");
        CHECK((clip::report(quiet, {}, {}).find("Mixer > Find Distortion") != std::string::npos));
        auto in = quiet;
        in[0].clips = 2;
        const std::string ri = clip::report(in, {}, {});
        CHECK(ri.find("Input Gemini (U) reached the top of its meter 2 times.\nAn input clips before TotalMix FX "
                      "mixes it") != std::string::npos);
        auto out = r;  // a clipping output whose submix was not read
        CHECK((clip::report(out, {}, {}).find("Its submix was not read") != std::string::npos));
        CHECK((clip::summary({}) == "No level meter data arrived, so nothing could be checked"));
    }

    // Live warning: the bank shown on page 1, and the channel on page 2.
    {
        clip::LiveWatch w;
        auto f = [](const std::string& a, float v) { return OscMessage::withFloat(a, v); };
        auto t = [](const std::string& a, const std::string& text) {
            OscMessage m(a);
            m.args.push_back(OscArg::makeString(text));
            return m;
        };
        int64_t now = 1000;
        w.onReceive(f("/1/busOutput", 1.0f), now);
        w.onReceive(f("/1/busInput", 0.0f), now);
        w.onReceive(t("/1/trackname4", "3rd Wave"), now);
        w.onReceive(f("/1/level4Left", 1.0f), now += 100);
        CHECK(w.take().empty());  // just after the bank changed: the meter may be the old strip's
        w.onReceive(f("/1/level4Left", 0.98f), now += 600);
        CHECK(w.take().empty());  // not at the top
        w.onReceive(f("/1/level4Right", 1.0f), now += 20);
        w.onReceive(f("/1/level4Left", 1.0f), now += 20);
        CHECK(w.take() == "Clipping on Output 3rd Wave");
        w.onReceive(f("/1/level4Left", 1.0f), now += 5000);
        CHECK(w.take().empty());  // said less than 10 seconds ago
        w.onReceive(f("/1/level4Left", 1.0f), now += 5100);
        CHECK(w.take() == "Clipping on Output 3rd Wave");
        w.onReceive(f("/1/level5Left", 1.0f), now += 20);
        CHECK(w.take().empty());  // no name for strip 5
        w.onReceive(f("/2/busInput", 1.0f), now);
        w.onReceive(t("/2/trackname", "Gemini (U)"), now);
        w.onReceive(f("/2/levelLeft", 1.0f), now += 600);
        w.onReceive(t("/1/trackname5", "AN 1"), now);
        w.onReceive(f("/1/level4Left", 1.0f), now += 20);
        CHECK(w.take() == "Clipping on Input Gemini (U)");  // the page 1 change came too late for strip 4
    }

    // Distortion test plan and diagnosis, with what the user heard on 11 December 2026.
    {
        const std::vector<std::string> ret = {"Sea Legs", "Cosmic", "Black DSP"};
        const auto plan = clip::distortionPlan(ret);
        CHECK(plan.size() == 6);
        CHECK(clip::describeStep(plan[0], 3) == "everything on");
        CHECK(clip::describeStep(plan[1], 3) == "every return down, only the dry sound");
        CHECK(clip::describeStep(plan[2], 3) == "Sea Legs return down");
        CHECK((clip::describeStep({{"A", "B"}}, 3) == "A and B returns down"));
        CHECK(plan[5].down.empty());
        const std::vector<bool> seaLegs = {false, true, true, false, false, false};
        CHECK(clip::diagnosisSummary(ret, plan, seaLegs) == "The distortion comes from the Sea Legs effect");
        const std::string d = clip::diagnose(ret, plan, seaLegs);
        CHECK(d.find("Step 3, Sea Legs return down: distortion stopped or much less\nStep 4, Cosmic return down: "
                     "distorted\n") != std::string::npos);
        CHECK(clip::diagnosisSummary(ret, plan, std::vector<bool>(6, false)) ==
              "The distortion was there in every step, even with every return down");
        CHECK(clip::diagnosisSummary(ret, plan, std::vector<bool>(6, true)) ==
              "You marked every step as clean, including the ones with everything on, so the distortion did not "
              "happen during the test");
        CHECK(clip::diagnosisSummary(ret, plan, {false, true, false, false, false, false}) ==
              "The distortion stopped only with every return down, so more than one of these effects distorts, or "
              "they distort only together");
        CHECK(clip::diagnosisSummary(ret, plan, {true, true, true, false, false, false}) ==
              "The distortion came and went even with everything on, in step 1, so these results are not reliable");
        CHECK(clip::diagnosisSummary(ret, plan, {false, false, true, false, true, false}) ==
              "The results do not point to one effect");
        const auto one = clip::distortionPlan({"Sea Legs"});
        CHECK(one.size() == 3 && one[1].down.size() == 1);
        CHECK(clip::diagnosisSummary({"Sea Legs"}, one, {false, true, false}) ==
              "The distortion comes from the Sea Legs effect");
        CHECK((clip::distortionPlan({}).empty()));
    }

    // The sequencer, against the simulated TotalMix FX.
    auto setup = [](SeqHarness& h) {
        h.tm.names[0] = {"AN 1/2", "", "AN 3", "Vocal", "AN 5", "AN 6", "AN 7", "AN 8", "ADAT 1", "ADAT 2"};
        h.tm.names[1] = {"PB 1", "PB 2", "PB 3"};
        h.tm.names[2] = {"Main", "", "Phones"};
        h.tm.submixNames = h.tm.names[2];
        std::string e;
        CHECK(h.seq.startSubmixScan(1, h.now, e));
        CHECK(h.run(120000).has_value());
        h.tm.log.clear();
    };
    auto sentNumbers = [](const SeqHarness& h, bool submix) {
        bool any = false;
        for (const auto& l : h.tm.log)
            any = any || l.rfind("/setBankStart", 0) == 0 || (submix && l.rfind("/setSubmix", 0) == 0);
        return any;
    };
    {  // Clipping check: Main clips; Vocal is boosted into it.
        SeqHarness h;
        setup(h);
        h.tm.level[2][0] = 1.0f;   // Main
        h.tm.level[2][2] = 0.3f;   // Phones
        h.tm.level[0][3] = 0.6f;   // Vocal
        h.tm.level[0][2] = 0.2f;   // AN 3
        h.tm.level[0][9] = 0.0f;   // ADAT 2: silent
        h.tm.level[1][1] = 0.4f;   // PB 2
        h.tm.mix[{0, 3}] = static_cast<float>(scale::dbToFader(4.0));    // Vocal in Main
        h.tm.mix[{0, 2}] = static_cast<float>(scale::dbToFader(-10.0));  // AN 3 in Main
        h.tm.mix[{2, 3}] = static_cast<float>(scale::dbToFader(-20.0));  // Vocal in Phones: not Main's business
        h.tm.pmix[{0, 1}] = static_cast<float>(scale::dbToFader(0.0));   // PB 2 in Main
        h.tm.volume[2][0] = static_cast<float>(scale::dbToFader(-3.0));
        h.tm.bankStart = 2;
        h.tm.submix = 2;  // Phones shown
        h.tm.page = 2;
        CHECK(h.seq.startClipScan(2, 1000, h.now, err));
        const auto f = h.run(240000);
        CHECK(f && f->ok && f->text == "Clipping check finished, 14 channels checked");
        CHECK(h.seq.clipVersion() == 1);
        const auto& rd = h.seq.clipReadings();
        auto find = [&](Bus b, const std::string& n) -> const Reading* {
            for (const auto& x : rd)
                if (x.bus == b && x.name == n) return &x;
            return nullptr;
        };
        const Reading* main = find(Bus::Output, "Main");
        CHECK(main && main->heard && main->clips == 1 && main->peak == 1.0f && main->faderDb &&
              near(*main->faderDb, -3.0, 0.05));
        const Reading* vocal = find(Bus::Input, "Vocal");
        CHECK(vocal && vocal->heard && near(vocal->peak, 0.6) && vocal->clips == 0);
        const Reading* an12 = find(Bus::Input, "AN 1/2");
        CHECK(an12 && !an12->heard);
        const auto& sources = h.seq.clipSources();
        CHECK(sources.size() == 1 && sources.count("Main"));
        if (sources.count("Main")) {
            const auto& s = sources.at("Main");
            CHECK(s.size() == 3);
            auto has = [&](Bus b, const std::string& n, double db) {
                return std::any_of(s.begin(), s.end(), [&](const clip::Source& x) {
                    return x.bus == b && x.name == n && near(x.db, db, 0.05);
                });
            };
            CHECK(has(Bus::Input, "Vocal", 4.0) && has(Bus::Input, "AN 3", -10.0) && has(Bus::Playback, "PB 2", 0.0));
        }
        CHECK(clip::summary(rd) == "Clipping on 1 channel: Output Main");
        CHECK((clip::report(rd, sources, {}).find("Input Vocal at +4.0 dB, meter 60%\n") != std::string::npos));
        CHECK(!h.tm.crashed);
        CHECK(h.tm.submix == 2 && h.tm.bus == 0 && h.tm.bankStart == 2 && h.tm.page == 2);  // all put back
        CHECK(!sentNumbers(h, false));
        CHECK((h.tm.mix[{0, 3}] == static_cast<float>(scale::dbToFader(4.0))));  // nothing in the mix changed
    }

    // The distortion test: what the faders are at each step, read when the step is announced.
    auto runTest = [](SeqHarness& h, std::vector<std::pair<float, float>>& atStep, int stopAtStep,
                      std::vector<std::string>& notices) {
        for (const int64_t end = h.now + 240000; h.now < end; h.now += 20) {
            std::vector<OscMessage> in;
            in.swap(h.tm.outbox);
            for (const auto& m : in) h.seq.onReceive(m);
            if (h.now % 100 == 0) h.tm.sendMeters();
            auto f = h.seq.tick(h.now);
            if (const std::string n = h.seq.takeNotice(); !n.empty()) {
                notices.push_back(n);
                if (n.rfind("Step ", 0) == 0) {
                    atStep.emplace_back(h.tm.mix[{0, 3}], h.tm.mix[{0, 9}]);
                    if (static_cast<int>(atStep.size()) == stopAtStep) h.seq.cancel(1);
                }
            }
            if (f) return f;
        }
        return std::optional<voice::CommandSequencer::Finished>();
    };
    {  // Vocal is in the first bank, ADAT 2 only in the last, which overlaps it.
        SeqHarness h;
        setup(h);
        h.tm.mix[{0, 3}] = 0.7f;
        h.tm.mix[{0, 9}] = 0.8f;
        h.tm.mix[{2, 3}] = 0.5f;  // Phones: another submix, never touched
        h.tm.bankStart = 2;
        h.tm.page = 2;
        CHECK((h.seq.startDistortionTest({"Vocal", "ADAT 2", "Vocal"}, 2000, 2, h.now, err)));
        CHECK(h.seq.distortionTestRunning());
        std::vector<std::pair<float, float>> at;
        std::vector<std::string> notices;
        const auto f = runTest(h, at, 0, notices);
        CHECK(f && f->ok && f->text == "Distortion test finished. The faders are back as they were");
        CHECK(!h.seq.distortionTestRunning());
        CHECK(h.seq.distortionVersion() == 1 && h.seq.distortionSubmix() == "Main");
        CHECK(h.seq.distortionReturns().size() == 2 && h.seq.distortionPlan().size() == 5);
        CHECK(at.size() == 5);
        if (at.size() == 5) {
            CHECK(at[0] == std::make_pair(0.7f, 0.8f));  // everything on
            CHECK(at[1] == std::make_pair(0.0f, 0.0f));  // every return down
            CHECK(at[2] == std::make_pair(0.0f, 0.8f));  // Vocal down
            CHECK(at[3] == std::make_pair(0.7f, 0.0f));  // ADAT 2 down
            CHECK(at[4] == std::make_pair(0.7f, 0.8f));  // everything on
        }
        CHECK(notices.size() == 6 && notices.back() == "Test finished. Putting the faders back");
        CHECK((h.tm.mix[{0, 3}] == 0.7f && h.tm.mix[{0, 9}] == 0.8f && h.tm.mix[{2, 3}] == 0.5f));
        CHECK(h.tm.submix == 0 && h.tm.bus == 0 && h.tm.bankStart == 2 && h.tm.page == 2);
        CHECK(!sentNumbers(h, true) && !h.tm.crashed);
    }
    {  // Cancelled during step 2, with both returns down: they are put back first.
        SeqHarness h;
        setup(h);
        h.tm.mix[{0, 3}] = 0.7f;
        h.tm.mix[{0, 9}] = 0.8f;
        h.tm.bus = 2;
        CHECK((h.seq.startDistortionTest({"Vocal", "ADAT 2"}, 2000, 1, h.now, err)));
        std::vector<std::pair<float, float>> at;
        std::vector<std::string> notices;
        const auto f = runTest(h, at, 2, notices);
        CHECK(at.size() == 2 && at.back() == std::make_pair(0.0f, 0.0f));
        CHECK(f && f->ok && f->text == "Distortion test stopped. The faders are back as they were");
        CHECK(h.seq.distortionVersion() == 0 && !h.seq.distortionTestRunning());
        CHECK((h.tm.mix[{0, 3}] == 0.7f && h.tm.mix[{0, 9}] == 0.8f));
        CHECK(h.tm.bus == 2 && h.tm.page == 1);
    }
    {  // A return that is not on the Inputs row: nothing changes.
        SeqHarness h;
        setup(h);
        h.tm.mix[{0, 3}] = 0.7f;
        CHECK((h.seq.startDistortionTest({"Vocal", "Sea Legs"}, 2000, 1, h.now, err)));
        const auto f = h.run(240000);
        CHECK(f && !f->ok &&
              f->text == "Nothing was changed: could not find Sea Legs on the Inputs row, or read its fader. Check the "
                         "returns in Mixer > Feedback Pairs");
        CHECK((h.tm.mix[{0, 3}] == 0.7f && !h.seq.distortionTestRunning()));
        bool volume = false;
        for (const auto& l : h.tm.log) volume = volume || l.rfind("/1/volume", 0) == 0;
        CHECK(!volume);
    }
    CHECK(!SeqHarness().seq.startDistortionTest({}, 2000, 1, 0, err) &&
          err == "No effect returns to test. Add your effects in Mixer > Feedback Pairs.");
}

static void testSubmixCopy() {
    std::string err;
    using Sub = voice::CommandSequencer::Submix;
    const Sub main{0, "Main"}, phones{2, "Phones"};
    auto setup = [&](SeqHarness& h) {
        // Two banks of inputs, the second overlapping the first, and two strips of the same name.
        h.tm.names[0] = {"AN 1/2", "", "AN 3", "Vocal", "AN 5", "AN 6", "AN 7", "Vocal", "ADAT 1", "ADAT 2"};
        h.tm.names[1] = {"PB 1", "PB 2", "PB 3"};
        h.tm.names[2] = {"Main", "", "Phones"};
        h.tm.submixNames = h.tm.names[2];
        CHECK(h.seq.startSubmixScan(1, h.now, err));
        CHECK(h.run(120000).has_value());
        h.tm.mix = {{{0, 0}, 0.6f}, {{0, 3}, 0.7f}, {{0, 7}, 0.2f}, {{0, 9}, 0.8f}, {{2, 2}, 0.9f}, {{2, 3}, 0.1f}};
        h.tm.pmix = {{{0, 1}, 0.5f}, {{2, 2}, 0.4f}};
        h.tm.panMix[0] = {{{0, 3}, 0.25f}, {{2, 0}, 0.9f}};
        h.tm.panMix[1] = {{{0, 1}, 1.0f}};
        h.tm.volume[2][0] = 0.75f;
        h.tm.volume[2][2] = 0.3f;
        h.tm.bus = 1;
        h.tm.page = 2;
        h.tm.log.clear();
    };
    auto level = [](const std::map<std::pair<int, int>, float>& m, int submix, int c, float none) {
        const auto it = m.find({submix, c});
        return it == m.end() ? none : it->second;
    };
    // Every volume and pan of a submix.
    auto all = [&](const SeqHarness& h, int submix) {
        std::vector<float> out;
        for (int c = 0; c < 10; ++c) {
            out.push_back(level(h.tm.mix, submix, c, 0.0f));
            out.push_back(level(h.tm.panMix[0], submix, c, 0.5f));
            out.push_back(level(h.tm.pmix, submix, c, 0.0f));
            out.push_back(level(h.tm.panMix[1], submix, c, 0.5f));
        }
        return out;
    };
    auto writes = [](const SeqHarness& h) {
        int n = 0;
        for (const auto& l : h.tm.log) n += l.rfind("/1/volume", 0) == 0 || l.rfind("/1/pan", 0) == 0;
        return n;
    };
    {  // Copy, then undo.
        SeqHarness h;
        setup(h);
        const auto from = all(h, 0), before = all(h, 2);
        CHECK(from != before && !h.seq.canUndoCopy());
        CHECK(h.seq.startSubmixCopy(main, phones, 2, h.now, err));
        auto f = h.run(240000);
        CHECK(f && f->ok && f->text == "Copied the mix of Main to Phones");
        CHECK(all(h, 2) == from && all(h, 0) == from);
        CHECK(h.tm.volume[2][0] == 0.75f && h.tm.volume[2][2] == 0.3f);  // the outputs' own volumes
        CHECK(h.tm.submix == 0 && h.tm.bus == 1 && h.tm.page == 2 && !h.tm.crashed);
        CHECK(h.seq.canUndoCopy() && h.seq.undoCopyName() == "Phones" && !h.seq.copyChangingMix());
        for (const auto& l : h.tm.log) CHECK(l.rfind("/setBankStart", 0) != 0);
        CHECK(h.seq.startSubmixUndo(2, h.now, err));
        f = h.run(240000);
        CHECK(f && f->ok && f->text == "The mix of Phones is back as it was before the copy");
        CHECK(all(h, 2) == before && all(h, 0) == from && !h.seq.canUndoCopy());
        CHECK(!h.seq.startSubmixUndo(2, h.now, err) && err == "There is no submix copy to undo.");
    }
    // Runs until 'when' writes have been made, does 'then' once, and carries on to the end.
    auto interrupted = [&](SeqHarness& h, int when, const std::function<void()>& then) {
        bool done = false;
        for (const int64_t end = h.now + 240000; h.now < end; h.now += 20) {
            std::vector<OscMessage> in;
            in.swap(h.tm.outbox);
            for (const auto& m : in) h.seq.onReceive(m);
            if (auto f = h.seq.tick(h.now)) return f;
            if (!done && writes(h) >= when) {
                done = true;
                then();
            }
        }
        return std::optional<voice::CommandSequencer::Finished>();
    };
    for (int when = 1; when <= 6; ++when) {  // stopped after any number of changes: the old mix comes back
        SeqHarness h;
        setup(h);
        const auto from = all(h, 0), before = all(h, 2);
        CHECK(h.seq.startSubmixCopy(main, phones, 1, h.now, err));
        const auto f = interrupted(h, when, [&]() {
            CHECK(h.seq.copyChangingMix());
            h.seq.cancel(1);
        });
        CHECK(f && f->ok && f->text == "Copy stopped. The mix of Phones is as it was before");
        CHECK(all(h, 2) == before && all(h, 0) == from && !h.seq.canUndoCopy() && !h.seq.copyChangingMix());
    }
    // Someone selects another submix in TotalMix FX, at any point: it is not changed, and the old mix comes back.
    for (int when = 1; when <= 8; ++when) {
        SeqHarness h;
        setup(h);
        const auto from = all(h, 0), before = all(h, 2);
        CHECK(h.seq.startSubmixCopy(main, phones, 1, h.now, err));
        const auto f = interrupted(h, when, [&]() { h.tm.receive(OscMessage::withFloat("/setSubmix", 0.0f)); });
        CHECK(f && !f->ok && f->text.find("TotalMix FX no longer shows the submix Phones") == 0 &&
              f->text.find(". The mix of Phones is as it was before") != std::string::npos);
        CHECK(all(h, 2) == before && all(h, 0) == from);
    }
    {  // TotalMix FX goes away half-way: the old mix is kept for Undo.
        SeqHarness h;
        setup(h);
        const auto before = all(h, 2);
        CHECK(h.seq.startSubmixCopy(main, phones, 1, h.now, err));
        const auto f = interrupted(h, 2, [&]() { h.tm.silent = true; });
        CHECK(f && !f->ok && f->text.find("could not be put back completely. Try Mixer > Undo Copy Submix") !=
                                 std::string::npos);
        h.tm.silent = false;
        CHECK(h.seq.canUndoCopy() && h.seq.startSubmixUndo(1, h.now, err));
        CHECK(h.run(240000)->ok && all(h, 2) == before);
    }
    {  // Trim on, or cancelled while reading: nothing is changed.
        SeqHarness h;
        setup(h);
        h.tm.trim = true;
        CHECK(h.seq.startSubmixCopy(main, phones, 1, h.now, err));
        auto f = h.run(240000);
        CHECK(f && !f->ok && f->text.find("Trim gains is on") == 0 && writes(h) == 0);
        h.tm.trim = false;
        CHECK(h.seq.startSubmixCopy(main, phones, 1, h.now, err));
        CHECK(!h.run(1000) && !h.seq.copyChangingMix());
        h.seq.cancel();
        CHECK(!h.seq.busy() && writes(h) == 0);
        CHECK(!h.seq.startSubmixCopy(main, main, 1, h.now, err) && !h.seq.startSubmixCopy(main, {7, "X"}, 1, h.now, err));
    }
}

int main() {
    testSubmixCopy();
    testPortCheck();
    testOscRoundTrip();
    testOscBundles();
    testScale();
    testValueScale();
    testParams();
    testLink();
    testVoiceParse();
    testSequencer();
    testFeedback();
    testClip();
    testWorkspace();
    testMirror();
    testMackie();
    testBeatStepPro();
    testRenameLearned();
    testUdpLoopback();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
