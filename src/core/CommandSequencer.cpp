#include "CommandSequencer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "Params.h"
#include "Scale.h"

namespace rme::voice {

namespace {
const char* const kBusParams[3] = {"busInput", "busPlayback", "busOutput"};
const char* const kBusPlural[3] = {"input", "playback", "output"};
constexpr int kScanGiveUpRepeats = 4;
constexpr int kMaxSubmix = 128;       // the Submix number control's old range
constexpr int kSubmixGiveUp = 5;      // silent numbers in a row after the last submix
constexpr int64_t kSubmixReplyMs = 400;
constexpr int kMaxBankPresses = 64;   // bank and channel buttons pressed while finding the end
}  // namespace

std::optional<double> parseDisplayDb(const std::string& text) {
    if (text.find("-oo") != std::string::npos || text.find("\xE2\x88\x9E") != std::string::npos ||
        text.find("inf") != std::string::npos)
        return scale::kFaderMinDb;
    const char* s = text.c_str();
    while (*s && !(*s == '-' || *s == '+' || *s == '.' || (*s >= '0' && *s <= '9'))) ++s;
    if (!*s) return std::nullopt;
    char* end = nullptr;
    const double v = std::strtod(s, &end);
    if (end == s) return std::nullopt;
    return v;
}

std::optional<double> parseLevelDb(const std::string& text) {
    if (text.find("-oo") != std::string::npos || text.find("\xE2\x88\x9E") != std::string::npos ||
        text.find("inf") != std::string::npos)
        return CommandSequencer::kSilentDb;
    return parseDisplayDb(text);
}

// ---- Script building ---------------------------------------------------------------------

void CommandSequencer::begin(int userPage) {
    ops_.clear();
    inserted_.clear();
    rx_.clear();
    pageSeq_.clear();
    active_ = true;
    failed_ = false;
    result_.clear();
    userPage_ = userPage;
    tmPage_ = userPage;
    startSeq_ = seq_;
}

void CommandSequencer::push(Op op) {
    // Ops added while a Run op executes go right after it; otherwise at the end.
    if (inRun_)
        inserted_.push_back(std::move(op));
    else
        ops_.push_back(std::move(op));
}

void CommandSequencer::sendOp(OscMessage m) {
    Op op;
    op.type = Op::Type::Send;
    op.msg = std::move(m);
    push(std::move(op));
}

void CommandSequencer::sendFloat(const std::string& address, float v) { sendOp(OscMessage::withFloat(address, v)); }

void CommandSequencer::wait(int64_t ms) {
    Op op;
    op.type = Op::Type::Wait;
    op.ms = ms;
    push(std::move(op));
}

void CommandSequencer::expect(const std::string& address, int64_t ms, const std::string& failText, bool optional) {
    Op op;
    op.type = Op::Type::Expect;
    op.address = address;
    op.ms = ms;
    op.failText = failText;
    op.optional = optional;
    push(std::move(op));
}

void CommandSequencer::expectPage(int page, int64_t ms, const std::string& failText) {
    Op op;
    op.type = Op::Type::Expect;
    op.page = page;
    op.ms = ms;
    op.failText = failText;
    push(std::move(op));
}

void CommandSequencer::run(std::function<void()> fn) {
    Op op;
    op.type = Op::Type::Run;
    op.fn = std::move(fn);
    push(std::move(op));
}

void CommandSequencer::goToPage(int page) {
    // Selecting the page TotalMix FX is already on may not make it send the page again, so go
    // via another page then (not page 4, which switches TotalMix to the Outputs row).
    if (tmPage_ == page) sendOp(OscMessage(pageAddress(page == 1 ? 2 : 1)));
    sendOp(OscMessage(pageAddress(page)));
}

void CommandSequencer::restorePage(int tmPage) {
    if (userPage_ == tmPage) return;
    sendOp(OscMessage(pageAddress(userPage_)));
    wait(kSettleMs);
}

void CommandSequencer::fail(const std::string& text) {
    failed_ = true;
    noiseListening_ = false;
    distRunning_ = false;
    cpPhase_ = CopyPhase::Reading;
    result_ = text;
    ops_.clear();
    inserted_.clear();
    if (tmPage_ != userPage_ && send_) send_(OscMessage(pageAddress(userPage_)));
    tmPage_ = userPage_;
}

void CommandSequencer::cancel(int userPageAfter) {
    if (!active_) return;
    if (userPageAfter >= 1 && userPageAfter <= 4) userPage_ = userPageAfter;
    if (distRunning_) {
        // Never leave a return turned down: put the faders back, then finish.
        if (distRestoring_) return;
        ops_.clear();
        inserted_.clear();
        result_ = "Distortion test stopped. The faders are back as they were";
        distRestore();
        return;
    }
    if (cpPhase_ == CopyPhase::Restoring) return;
    if (cpPhase_ == CopyPhase::Writing) {  // never leave half a mix
        ops_.clear();
        inserted_.clear();
        cpRestore("Copy stopped", false);
        return;
    }
    fail("Cancelled");
    active_ = false;
}

const CommandSequencer::Rx* CommandSequencer::received(const std::string& address, uint64_t since) const {
    const auto it = rx_.find(address);
    if (it == rx_.end() || it->second.seq <= std::max(since, startSeq_)) return nullptr;
    return &it->second;
}

void CommandSequencer::learn(Bus bus, int number, const std::string& name) {
    if (name.empty() || number < 1) return;
    auto& slot = learned_[{static_cast<int>(bus), number}];
    if (slot == name) return;
    slot = name;
    ++namesVersion_;
}

void CommandSequencer::renameLearned(Bus bus, int number, const std::string& name) {
    if (name.empty()) {
        if (learned_.erase({static_cast<int>(bus), number}) > 0) ++namesVersion_;
        return;
    }
    learn(bus, number, name);
}

std::vector<NamedChannel> CommandSequencer::learnedNames() const {
    std::vector<NamedChannel> out;
    for (const auto& [key, name] : learned_) out.push_back({static_cast<Bus>(key.first), key.second, name});
    return out;
}

void CommandSequencer::setLearnedNames(const std::vector<NamedChannel>& names) {
    learned_.clear();
    for (const auto& n : names)
        if (n.number >= 1 && !n.name.empty()) learned_[{static_cast<int>(n.bus), n.number}] = n.name;
    ++namesVersion_;
}

// ---- Commands ----------------------------------------------------------------------------

bool CommandSequencer::start(const Command& c, const std::optional<ChannelTarget>& where, int userPage,
                             int64_t /*nowMs*/, std::string& error) {
    if (active_) {
        error = "Still working on the last command";
        return false;
    }
    if (c.action == Action::StopListening) {
        error = "Not a mixer command";
        return false;
    }
    if (c.isChannelAction()) {
        if (!where) {
            error = describeChannel(c.channel) + " is not known";
            return false;
        }
        if (c.action == Action::FxSend && where->bus == Bus::Output) {
            error = "Outputs have no effects send";
            return false;
        }
        if (!where->inBank) {
            // A channel number past the end of the row can crash TotalMix FX: never send one.
            bool exact = false;
            const int limit = channelLimit(where->bus, &exact);
            const std::string plural = kBusPlural[static_cast<int>(where->bus)];
            if (limit == 0) {
                error = "The number of " + plural + "s is not known yet. Use Mixer, Learn Submix Names, then try again";
                return false;
            }
            if (where->index + 1 > limit) {
                error = exact ? describeChannel(c.channel) + " does not exist. The last " + plural + " is number " +
                                    std::to_string(limit)
                              : describeChannel(c.channel) + " is past the " + plural + "s known so far, up to number " +
                                    std::to_string(limit) + ". Use Voice, Learn Channel Names to reach every " + plural;
                return false;
            }
        }
    }
    begin(userPage);
    if (c.isChannelAction())
        channelCommand(c, *where);
    else
        pageThreeCommand(c);
    return true;
}

void CommandSequencer::channelCommand(const Command& c, const ChannelTarget& where) {
    const int bus = static_cast<int>(where.bus);
    const std::string noReply = "No reply from TotalMix FX";
    // Selecting the row switches TotalMix FX to page 1, so the page 2 request below always
    // makes it send page 2.
    sendFloat(std::string("/1/") + kBusParams[bus], 1.0f);
    wait(kStepMs);
    if (where.inBank) {
        sendFloat(kSetOffsetInBank, static_cast<float>(where.index));
        wait(kStepMs);
        sendOp(OscMessage(pageAddress(2)));
        expect("/2/trackname", kReplyMs, noReply);
        wait(kSettleMs);
        run([this, c, where]() { channelAction(c, where); });
        return;
    }
    // TotalMix FX ignores /setBankStart for a number that is no channel (the right half of a
    // stereo channel, or past the last channel) and page 2 would still show the previous
    // channel. Select channel 1 first, so an ignored request shows up as channel 1's name.
    sendFloat(kSetBankStart, 0.0f);
    wait(kStepMs);
    sendOp(OscMessage(pageAddress(2)));
    expect("/2/trackname", kReplyMs, noReply);
    wait(kSettleMs);
    run([this, c, where, noReply]() {
        const Rx* first = received("/2/trackname");
        const std::string firstName = first ? first->text : std::string();
        learn(where.bus, 1, firstName);
        if (where.index == 0) {
            channelAction(c, where);
            return;
        }
        const uint64_t mark = seq_;
        sendOp(OscMessage(pageAddress(1)));
        sendFloat(kSetBankStart, static_cast<float>(where.index));
        wait(kStepMs);
        sendOp(OscMessage(pageAddress(2)));
        expect("/2/trackname", kReplyMs, noReply);
        wait(kSettleMs);
        run([this, c, where, firstName, mark]() {
            const Rx* now = received("/2/trackname", mark);
            if (!now || now->text == firstName) {
                fail(describeChannel(c.channel) +
                     " is not a channel in TotalMix FX. For a stereo channel use the number of its left channel.");
                return;
            }
            channelAction(c, where);
        });
    });
}

void CommandSequencer::channelAction(const Command& c, const ChannelTarget& where) {
    const Rx* nameRx = received("/2/trackname");
    const std::string name = nameRx && !nameRx->text.empty() ? nameRx->text : describeChannel(c.channel);
    if (!where.inBank) learn(where.bus, where.index + 1, name);

    switch (c.action) {
        case Action::Volume: {
            const double db = std::min(c.value, kMaxFaderDb);
            sendFloat("/2/volume", static_cast<float>(scale::dbToFader(db)));
            result_ = name + (db <= scale::kFaderMinDb ? " volume off" : " volume " + scale::formatDb(db));
            break;
        }
        case Action::VolumeRelative: {
            const Rx* cur = received("/2/volume");
            if (!cur || !cur->hasNumber) {
                fail("The volume of " + name + " is not known");
                return;
            }
            const double from = scale::faderToDb(cur->number);
            double to = std::max(from, scale::kFaderMinDb) + c.value;
            // Raising never goes above 0 dB unless the level is already there; say "plus".
            if (c.value > 0 && from <= 0.0) to = std::min(to, 0.0);
            to = std::clamp(to, scale::kFaderMinDb, kMaxFaderDb);
            sendFloat("/2/volume", static_cast<float>(scale::dbToFader(to)));
            result_ = name + " volume " + scale::formatDb(to);
            break;
        }
        case Action::Mute:
        case Action::Unmute: {
            const bool want = c.action == Action::Mute;
            const Rx* cur = received("/2/mute");
            const bool muted = cur && cur->hasNumber && cur->number >= 0.5f;
            if (muted == want) {
                result_ = name + (want ? " already muted" : " already unmuted");
                break;
            }
            sendFloat("/2/mute", 1.0f);  // a toggle
            result_ = name + (want ? " muted" : " unmuted");
            break;
        }
        case Action::Pan: {
            const double v = std::clamp((c.value + 100.0) / 200.0, 0.0, 1.0);
            sendFloat("/2/pan", static_cast<float>(v));
            const std::string p = scale::formatPan(v);
            result_ = name + " pan " + (p == "Center" ? std::string("center")
                                                      : (p[0] == 'L' ? "left " : "right ") + p.substr(1));
            break;
        }
        case Action::FxSend: {
            if (c.value <= scale::kFaderMinDb) {
                sendFloat("/2/reverbSend", 0.0f);
                result_ = name + " effects send off";
                break;
            }
            // The OSC table gives no curve for the FX send, so search for the value whose
            // display string TotalMix FX reports as the requested dB.
            result_ = name;
            const double target = std::min(c.value, kMaxFaderDb);
            fxSendSearch(target, 0.0, 1.0, scale::dbToFader(target), 0);
            break;
        }
        default: break;
    }
    restorePage(2);
}

void CommandSequencer::fxSendSearch(double targetDb, double lo, double hi, double guess, int step) {
    const uint64_t mark = seq_;
    sendFloat("/2/reverbSend", static_cast<float>(guess));
    expect("/2/reverbSendVal", kValueReplyMs, "", true);
    run([this, targetDb, lo, hi, guess, step, mark]() {
        const std::string name = result_;
        const Rx* val = received("/2/reverbSendVal", mark);
        const std::optional<double> got = val ? parseDisplayDb(val->text) : std::nullopt;
        if (!got) {  // no display string: keep the estimate
            result_ = name + " effects send " + scale::formatDb(targetDb);
            return;
        }
        if (std::fabs(*got - targetDb) <= 0.25 || step + 1 >= kMaxSearchSteps) {
            result_ = name + " effects send " + scale::formatDb(*got);
            return;
        }
        double nlo = lo, nhi = hi;
        if (*got < targetDb)
            nlo = guess;
        else
            nhi = guess;
        fxSendSearch(targetDb, nlo, nhi, (nlo + nhi) / 2.0, step + 1);
        // Keep the channel name for the next step's result.
        result_ = name;
    });
}

void CommandSequencer::pageThreeCommand(const Command& c) {
    const std::string noReply = "No reply from TotalMix FX";
    goToPage(3);
    switch (c.action) {
        case Action::Snapshot:
            expectPage(3, kReplyMs, noReply);
            wait(kSettleMs);
            sendFloat("/3/snapshots/" + std::to_string(9 - c.snapshot) + "/1", 1.0f);
            wait(2 * kSettleMs);
            result_ = "Snapshot " + std::to_string(c.snapshot) + " loaded";
            break;
        case Action::Reverb:
        case Action::Echo: {
            const std::string param = c.action == Action::Reverb ? "reverbEnable" : "echoEnable";
            const std::string label = c.action == Action::Reverb ? "Reverb" : "Echo";
            expect("/3/" + param, kReplyMs, noReply);
            wait(kSettleMs);
            run([this, c, param, label]() {
                const Rx* cur = received("/3/" + param);
                if (!cur || !cur->hasNumber) {
                    fail(label + " state is not known");
                    return;
                }
                if ((cur->number >= 0.5f) == c.on) {
                    result_ = label + (c.on ? " already on" : " already off");
                    return;
                }
                sendFloat("/3/" + param, 1.0f);  // a toggle
                wait(kSettleMs);
                result_ = label + (c.on ? " on" : " off");
            });
            break;
        }
        case Action::Undo:
        case Action::Redo:
            expectPage(3, kReplyMs, noReply);
            wait(kSettleMs);
            sendFloat(c.action == Action::Undo ? "/3/undo" : "/3/redo", 1.0f);
            wait(2 * kSettleMs);
            result_ = c.action == Action::Undo ? "Undo" : "Redo";
            break;
        default: break;
    }
    restorePage(3);
}

// ---- Name scan -----------------------------------------------------------------------------

// ---- Row layout, channel names and submix names --------------------------------------------
//
// A channel number or /setSubmix value past the end of a row can crash TotalMix FX, so the
// scans first page through each row with TotalMix's own Previous / Next bank buttons, which
// stop at the ends. That gives each row's strips and its last strip, and the scans stop there.

int CommandSequencer::channelLimit(Bus bus, bool* exact) const {
    const int b = static_cast<int>(bus);
    if (exact) *exact = lastChannel_[b] > 0;
    if (lastChannel_[b] > 0) return lastChannel_[b];
    // A strip is one channel number or two (stereo), so the strip count is a safe limit.
    return static_cast<int>(rowStrips_[b].size());
}

bool CommandSequencer::startScan(int userPage, std::string& error) {
    if (active_) {
        error = "Still working on the last command";
        return false;
    }
    begin(userPage);
    originalSubmix_.clear();
    originalFirst_.clear();
    originalRow_ = -1;
    return true;
}

void CommandSequencer::recordOriginal(std::function<void()> then) {
    // What page 1 shows now, so that the scan can put it back.
    const uint64_t mark = seq_;
    goToPage(1);
    expect("/1/trackname1", kReplyMs, "No reply from TotalMix FX");
    wait(kSettleMs);
    run([this, mark, then]() {
        if (const Rx* r = received("/1/labelSubmix", mark)) originalSubmix_ = r->text;
        for (int bus = 0; bus < 3; ++bus) {
            const Rx* r = received(std::string("/1/") + kBusParams[bus], mark);
            if (r && r->hasNumber && r->number > 0.5f) originalRow_ = bus;
        }
        const auto bank = currentBank();
        if (!bank.empty()) originalFirst_ = bank.front();
        then();
    });
}

void CommandSequencer::pageRow(int bus, std::function<void()> then) {
    sendFloat(std::string("/1/") + kBusParams[bus], 1.0f);
    wait(kStepMs);
    refreshBank([this, bus, then](const std::vector<std::string>& names) {
        rowStrips_[bus].clear();
        rowLast_[bus].clear();
        for (const auto& n : names) rowStrips_[bus].insert(n);
        firstBank(bus, 0, then);
    });
}

void CommandSequencer::firstBank(int bus, int presses, std::function<void()> then) {
    const BankMark mark = bankMark();
    sendFloat("/1/bank-", 1.0f);
    expect("/1/trackname1", kSubmixReplyMs, "", true);
    wait(kSettleMs);
    run([this, bus, presses, mark, then]() {
        if (bankChangedSince(mark) && presses + 1 < kMaxBankPresses) {
            for (const auto& n : currentBank()) rowStrips_[bus].insert(n);
            firstBank(bus, presses + 1, then);
        } else {
            nextBank(bus, 0, then);  // at the start of the row
        }
    });
}

void CommandSequencer::nextBank(int bus, int presses, std::function<void()> then) {
    const BankMark mark = bankMark();
    sendFloat("/1/bank+", 1.0f);
    expect("/1/trackname1", kSubmixReplyMs, "", true);
    wait(kSettleMs);
    run([this, bus, presses, mark, then]() {
        const auto bank = currentBank();
        if (bankChangedSince(mark) && presses + 1 < kMaxBankPresses) {
            for (const auto& n : bank) rowStrips_[bus].insert(n);
            nextBank(bus, presses + 1, then);
            return;
        }
        // At the end: the last strip of the bank is the last strip of the row.
        rowLast_[bus] = bank.empty() ? std::string() : bank.back();
        rowStrips_[bus].erase(std::string());
        if (rowLast_[bus].empty()) rowStrips_[bus].clear();
        then();
    });
}

void CommandSequencer::pageRows(int bus, std::function<void()> then) {
    if (bus > 2) {
        then();
        return;
    }
    pageRow(bus, [this, bus, then]() { pageRows(bus + 1, then); });
}

bool CommandSequencer::startNameScan(int userPage, int64_t /*nowMs*/, std::string& error) {
    if (!startScan(userPage, error)) return false;
    for (int& n : scanCount_) n = 0;
    recordOriginal([this]() { scanBus(0); });
    return true;
}

void CommandSequencer::scanBus(int bus) {
    if (bus > 2) {
        result_ = "Learned " + std::to_string(scanCount_[0]) + " input, " + std::to_string(scanCount_[1]) +
                  " playback and " + std::to_string(scanCount_[2]) + " output channel names";
        restoreRowAndBank([this]() { restorePage(1); });
        return;
    }
    pageRow(bus, [this, bus]() {
        if (rowStrips_[bus].empty()) {
            scanBus(bus + 1);  // no channels on this row
            return;
        }
        scanChannel(bus, 0, 0, std::string());
    });
}

void CommandSequencer::scanChannel(int bus, int index, int repeats, std::string previous) {
    const uint64_t mark = seq_;
    sendOp(OscMessage(pageAddress(1)));
    sendFloat(kSetBankStart, static_cast<float>(index));
    wait(kStepMs);
    sendOp(OscMessage(pageAddress(2)));
    expect("/2/trackname", kScanReplyMs, "", true);
    run([this, bus, index, repeats, previous, mark]() {
        const Rx* r = received("/2/trackname", mark);
        int rep = repeats;
        std::string prev = previous;
        bool last = false;
        if (!r || r->text.empty() || r->text == previous) {
            // Ignored: the right half of a stereo channel.
            ++rep;
            if (index == 0 && !r) {
                fail(std::string("No reply from TotalMix FX while learning ") + kBusPlural[bus] + " names");
                return;
            }
        } else {
            learn(static_cast<Bus>(bus), index + 1, r->text);
            ++scanCount_[bus];
            rep = 0;
            prev = r->text;
            last = r->text == rowLast_[bus];
            if (last) lastChannel_[bus] = index + 1;
        }
        // Stop at the last strip, never after it. The other limits are only a safety net in
        // case its name does not match: a strip uses at most two channel numbers.
        const int strips = static_cast<int>(rowStrips_[bus].size());
        if (last || scanCount_[bus] >= strips || rep >= kScanGiveUpRepeats || index + 1 >= 2 * strips ||
            index + 1 >= kMaxChannel)
            scanBus(bus + 1);
        else
            scanChannel(bus, index + 1, rep, prev);
    });
}

bool CommandSequencer::startSubmixScan(int userPage, int64_t /*nowMs*/, std::string& error) {
    if (!startScan(userPage, error)) return false;
    scanned_.clear();
    silent_.clear();
    recordOriginal([this]() { scanSubmixes(); });
    return true;
}

void CommandSequencer::scanSubmixes() {
    // Learns every row's strips (for the channel number limits) and the Outputs row's last
    // strip, the last output: the submix sweep stops there.
    pageRows(0, [this]() {
        if (rowLast_[2].empty()) {
            restoreRowAndBank([this]() { fail("TotalMix FX sent no output names"); });
            return;
        }
        restoreRowAndBank([this]() { scanSubmix(0, 0, std::string()); });
    });
}

CommandSequencer::Layout CommandSequencer::layout() const {
    Layout l;
    l.submixes = submixes_;
    for (int b = 0; b < 3; ++b) {
        l.rowStrips[b].assign(rowStrips_[b].begin(), rowStrips_[b].end());
        l.rowLast[b] = rowLast_[b];
    }
    return l;
}

bool CommandSequencer::startLayoutCheck(const Layout& saved, int userPage, int64_t /*nowMs*/, std::string& error) {
    if (!startScan(userPage, error)) return false;
    scanned_.clear();
    silent_.clear();
    recordOriginal([this, saved]() {
        if (!layoutFits(saved)) {
            notice_ = "The submix names learned before do not match TotalMix FX. Learning them again. Changes are "
                      "paused until it finishes.";
            scanSubmixes();
            return;
        }
        submixes_ = saved.submixes;
        ++submixesVersion_;
        for (int b = 0; b < 3; ++b) {
            rowStrips_[b] = std::set<std::string>(saved.rowStrips[b].begin(), saved.rowStrips[b].end());
            rowStrips_[b].erase(std::string());
            rowLast_[b] = saved.rowLast[b];
        }
        result_ = "Using the submix names learned before";
        restorePage(1);
    });
    return true;
}

bool CommandSequencer::layoutFits(const Layout& l) const {
    // A /setSubmix value past the outputs can crash TotalMix FX: the scan never goes past twice
    // the number of output strips, so neither may a saved (or hand-edited) layout.
    const size_t outputs = l.rowStrips[2].size();
    if (l.submixes.empty() || l.rowLast[2].empty() || outputs == 0) return false;
    for (const Submix& s : l.submixes)
        if (s.index < 0 || static_cast<size_t>(s.index) >= 2 * outputs) return false;
    for (int b = 0; b < 3; ++b)
        if (!l.rowLast[b].empty() &&
            std::find(l.rowStrips[b].begin(), l.rowStrips[b].end(), l.rowLast[b]) == l.rowStrips[b].end())
            return false;
    if (originalSubmix_.empty() || originalRow_ < 0) return false;
    if (std::none_of(l.submixes.begin(), l.submixes.end(), [&](const Submix& s) { return s.name == originalSubmix_; }))
        return false;
    const auto bank = currentBank();
    if (bank.empty()) return false;
    const auto& strips = l.rowStrips[originalRow_];
    for (const auto& name : bank)
        if (!name.empty() && std::find(strips.begin(), strips.end(), name) == strips.end()) return false;
    return true;
}

std::string CommandSequencer::takeNotice() {
    std::string n;
    n.swap(notice_);
    return n;
}

void CommandSequencer::renameInLayout(Bus bus, const std::string& oldName, const std::string& newName) {
    if (oldName.empty() || newName.empty() || oldName == newName) return;
    const int b = static_cast<int>(bus);
    if (rowStrips_[b].erase(oldName) > 0) rowStrips_[b].insert(newName);
    if (rowLast_[b] == oldName) rowLast_[b] = newName;
    if (bus != Bus::Output) return;
    bool changed = false;
    for (Submix& s : submixes_)
        if (s.name == oldName) {
            s.name = newName;
            changed = true;
        }
    if (changed) ++submixesVersion_;
}

std::vector<std::string> CommandSequencer::currentBank() const {
    // The latest strip names TotalMix FX sent ("/1/trackname1" ...), up to the first missing.
    std::vector<std::string> out;
    for (int k = 1; k <= kMaxBankSize; ++k) {
        const Rx* r = received("/1/trackname" + std::to_string(k));
        if (!r) break;
        out.push_back(r->text);
    }
    while (!out.empty() && out.back().empty()) out.pop_back();
    return out;
}

CommandSequencer::BankMark CommandSequencer::bankMark() const { return {seq_, currentBank()}; }

bool CommandSequencer::bankChangedSince(const BankMark& mark) const {
    // TotalMix FX sends the whole page again when a bank button is pressed at the end of a row,
    // names and all, so only different names mean that the bank moved.
    bool arrived = false;
    for (int k = 1; k <= kMaxBankSize && !arrived; ++k)
        arrived = received("/1/trackname" + std::to_string(k), mark.seq) != nullptr;
    return arrived && currentBank() != mark.names;
}

void CommandSequencer::refreshBank(std::function<void(const std::vector<std::string>&)> then) {
    goToPage(1);
    expect("/1/trackname1", kReplyMs, "", true);
    wait(kSettleMs);
    run([this, then]() { then(currentBank()); });
}

void CommandSequencer::restoreRowAndBank(std::function<void()> then) {
    if (originalRow_ >= 0) {
        sendFloat(std::string("/1/") + kBusParams[originalRow_], 1.0f);
        wait(kStepMs);
    }
    refreshBank([this, then](const std::vector<std::string>&) { moveBankBack(0, then); });
}

void CommandSequencer::moveBankBack(int steps, std::function<void()> then) {
    // Back to the bank that starts with the strip shown first before the scan, using
    // TotalMix's own Previous bank / Next channel buttons (they cannot go past the ends).
    const auto bank = currentBank();
    const auto at = std::find(bank.begin(), bank.end(), originalFirst_);
    if (originalFirst_.empty() || bank.empty() || at == bank.begin() || steps >= kMaxBankPresses) {
        then();
        return;
    }
    const BankMark mark = bankMark();
    sendFloat(at == bank.end() ? "/1/bank-" : "/1/track+", 1.0f);
    expect("/1/trackname1", kSubmixReplyMs, "", true);
    wait(kSettleMs);
    run([this, steps, then, mark]() {
        if (!bankChangedSince(mark)) {
            then();  // did not move: stop here rather than loop
            return;
        }
        moveBankBack(steps + 1, then);
    });
}

bool CommandSequencer::isLastOutput(const std::string& label) const {
    // TotalMix FX shortens submix names to 11 characters; strip names are complete.
    const std::string& last = rowLast_[2];
    if (label == last) return true;
    return label.size() >= 11 && last.rfind(label, 0) == 0;
}

void CommandSequencer::scanSubmix(int index, int repeats, std::string previous) {
    const uint64_t mark = seq_;
    sendFloat(kSetSubmix, static_cast<float>(index));
    expect("/1/labelSubmix", kSubmixReplyMs, "", true);
    run([this, index, repeats, previous, mark]() {
        const Rx* r = received("/1/labelSubmix", mark);
        int rep = repeats;
        std::string prev = previous;
        const bool known = r && std::any_of(scanned_.begin(), scanned_.end(),
                                            [&](const Submix& s) { return s.name == r->text; });
        bool last = false;
        if (!r || r->text.empty() || r->text == previous || known) {
            // No answer: the right half of a stereo submix, or the submix already shown
            // (selecting it again changes nothing, so TotalMix FX says nothing).
            if (!r) silent_.push_back(index);
            ++rep;
        } else {
            scanned_.push_back({index, r->text});
            rep = 0;
            prev = r->text;
            last = isLastOutput(r->text);
        }
        // Stop at the last output, never after it. The other limits are only a safety net in
        // case its name does not match: there are no more submixes than outputs, and a stereo
        // output uses two numbers. The submix shown at the start counts as found even before
        // it answers: if the sweep reaches it first, it never does.
        const bool originalSeen = std::any_of(scanned_.begin(), scanned_.end(),
                                              [&](const Submix& s) { return s.name == originalSubmix_; });
        const size_t found = scanned_.size() + (originalSubmix_.empty() || originalSeen ? 0 : 1);
        if (last || found >= rowStrips_[2].size() || rep >= kSubmixGiveUp ||
            index + 1 >= 2 * static_cast<int>(rowStrips_[2].size()))
            finishSubmixScan();
        else
            scanSubmix(index + 1, rep, prev);
    });
}

void CommandSequencer::findOriginalSubmix(size_t candidate) {
    // Another submix is shown now, and TotalMix FX ignores right halves, so the first silent
    // number that answers is the submix that was shown before the scan.
    if (candidate >= silent_.size() || silent_[candidate] > scanned_.back().index) {
        completeSubmixScan(false);
        return;
    }
    const int index = silent_[candidate];
    const uint64_t mark = seq_;
    sendFloat(kSetSubmix, static_cast<float>(index));
    expect("/1/labelSubmix", kSubmixReplyMs, "", true);
    run([this, candidate, index, mark]() {
        const Rx* r = received("/1/labelSubmix", mark);
        if (!r || r->text.empty()) {
            findOriginalSubmix(candidate + 1);
            return;
        }
        scanned_.push_back({index, r->text});
        std::sort(scanned_.begin(), scanned_.end(), [](const Submix& x, const Submix& y) { return x.index < y.index; });
        completeSubmixScan(true);
    });
}

void CommandSequencer::finishSubmixScan() {
    if (scanned_.empty()) {
        fail("TotalMix FX sent no submix names");
        return;
    }
    for (const Submix& s : scanned_)
        if (s.name == originalSubmix_) {
            // Already seen: show it again.
            sendFloat(kSetSubmix, static_cast<float>(s.index));
            wait(kSettleMs);
            completeSubmixScan(true);
            return;
        }
    // The submix shown before did not answer: leave it, then look for it.
    sendFloat(kSetSubmix, static_cast<float>(scanned_.front().index));
    expect("/1/labelSubmix", kSubmixReplyMs, "", true);
    run([this]() { findOriginalSubmix(0); });  // after that answer, so it is not taken for the original
}

void CommandSequencer::completeSubmixScan(bool restored) {
    submixes_ = scanned_;
    ++submixesVersion_;
    result_ = "Learned " + std::to_string(submixes_.size()) + " submix names";
    if (!restored) result_ += ". The submix shown before could not be selected again";
    restorePage(1);
}

// ---- Feedback scan -------------------------------------------------------------------------
//
// Page 1 on the Inputs row shows each input's fader in the selected submix. The scan selects each
// effect send submix and reads every bank of the Inputs row. /setSubmix gets only numbers from
// the submix scan (a number past the outputs can crash TotalMix FX); banks move with TotalMix's
// own buttons, which stop at the ends of the row.

bool CommandSequencer::startFeedbackScan(const std::vector<Submix>& sends, int userPage, int64_t /*nowMs*/,
                                         std::string& error) {
    if (active_) {
        error = "Still working on the last command";
        return false;
    }
    fbSends_.clear();
    fbSkipped_.clear();
    for (const Submix& s : sends) {
        const bool known = std::any_of(submixes_.begin(), submixes_.end(),
                                       [&](const Submix& k) { return k.index == s.index && k.name == s.name; });
        if (known)
            fbSends_.push_back(s);
        else
            fbSkipped_.push_back(s.name);
    }
    if (fbSends_.empty()) {
        error = "None of the effect sends is among the submixes TotalMix FX has. Choose Mixer > Learn Submix Names, "
                "then check the pairs in Mixer > Feedback Pairs.";
        return false;
    }
    if (!startScan(userPage, error)) return false;
    fbScanned_.clear();
    recordOriginal([this]() {
        sendFloat("/1/busInput", 1.0f);
        wait(kStepMs);
        refreshBank([this](const std::vector<std::string>& names) {
            if (names.empty()) {
                restoreRowAndBank([this]() { fail("TotalMix FX sent no input names"); });
                return;
            }
            fbSubmix(0);
        });
    });
    return true;
}

void CommandSequencer::fbSubmix(size_t i) {
    if (i >= fbSends_.size()) {
        finishFeedbackScan();
        return;
    }
    // TotalMix FX sends the faders of the bank for the submix selected (nothing if it is shown).
    sendFloat(kSetSubmix, static_cast<float>(fbSends_[i].index));
    expect("/1/labelSubmix", kSubmixReplyMs, "", true);
    wait(kSettleMs);
    run([this, i]() { fbFirstBank(i, 0); });
}

void CommandSequencer::fbFirstBank(size_t i, int presses) {
    const BankMark mark = bankMark();
    sendFloat("/1/bank-", 1.0f);
    expect("/1/trackname1", kSubmixReplyMs, "", true);
    wait(kSettleMs);
    run([this, i, presses, mark]() {
        if (bankChangedSince(mark) && presses + 1 < kMaxBankPresses)
            fbFirstBank(i, presses + 1);
        else
            fbBank(i, 0);  // at the start of the row
    });
}

void CommandSequencer::fbBank(size_t i, int presses) {
    recordFeedback(i);
    const BankMark mark = bankMark();
    sendFloat("/1/bank+", 1.0f);
    expect("/1/trackname1", kSubmixReplyMs, "", true);
    wait(kSettleMs);
    run([this, i, presses, mark]() {
        if (bankChangedSince(mark) && presses + 1 < kMaxBankPresses)
            fbBank(i, presses + 1);
        else
            fbSubmix(i + 1);
    });
}

void CommandSequencer::recordFeedback(size_t i) {
    const auto bank = currentBank();
    for (size_t k = 0; k < bank.size(); ++k) {
        if (bank[k].empty()) continue;
        const Rx* v = received("/1/volume" + std::to_string(k + 1));
        if (!v || !v->hasNumber) continue;
        fbScanned_[{fbSends_[i].name, bank[k]}] = scale::faderToDb(v->number);
    }
}

void CommandSequencer::finishFeedbackScan() {
    fbLevels_ = fbScanned_;
    ++fbVersion_;
    result_ = "Feedback check finished, " + std::to_string(fbSends_.size()) +
              (fbSends_.size() == 1 ? " send checked" : " sends checked");
    // Put the submix back if it is known; the row, bank and page follow.
    for (const Submix& s : submixes_)
        if (s.name == originalSubmix_) {
            sendFloat(kSetSubmix, static_cast<float>(s.index));
            wait(kSettleMs);
            break;
        }
    restoreRowAndBank([this]() { restorePage(1); });
}

// ---- Bank walking --------------------------------------------------------------------------

void CommandSequencer::toFirstBank(int presses, std::function<void()> then) {
    const BankMark mark = bankMark();
    sendFloat("/1/bank-", 1.0f);
    expect("/1/trackname1", kSubmixReplyMs, "", true);
    wait(kSettleMs);
    run([this, presses, mark, then]() {
        if (bankChangedSince(mark) && presses + 1 < kMaxBankPresses)
            toFirstBank(presses + 1, then);
        else
            then();
    });
}

void CommandSequencer::eachBank(int index, std::function<void(int)> visit, std::function<void()> then) {
    visit(index);
    const BankMark mark = bankMark();
    sendFloat("/1/bank+", 1.0f);
    expect("/1/trackname1", kSubmixReplyMs, "", true);
    wait(kSettleMs);
    run([this, index, visit, then, mark]() {
        if (bankChangedSince(mark) && index + 1 < kMaxBankPresses)
            eachBank(index + 1, visit, then);
        else
            then();
    });
}

// ---- Clipping check ------------------------------------------------------------------------
//
// The noise scan's walk, keeping the meter numbers (TotalMix FX sends no display string for level
// meters). Then each clipped output's submix is selected and the Inputs and Playbacks rows are read:
// on page 1 their faders are the levels sent to the selected submix.

bool CommandSequencer::startClipScan(int userPage, int64_t listenMs, int64_t /*nowMs*/, std::string& error) {
    if (!startScan(userPage, error)) return false;
    meterScan_ = MeterScan::Clip;
    noiseListenMs_ = std::clamp<int64_t>(listenMs, 200, 60000);
    noiseListening_ = false;
    clipScanned_.clear();
    clipSourcesScanned_.clear();
    clipOutputs_.clear();
    recordOriginal([this]() { noiseRow(0); });
    return true;
}

void CommandSequencer::recordClip(int bus) {
    // The last bank of a row can overlap the one before it: a strip already listed adds this reading.
    const auto bank = currentBank();
    for (size_t k = 0; k < bank.size(); ++k) {
        if (bank[k].empty()) continue;
        clip::Reading r;
        r.bus = static_cast<Bus>(bus);
        r.name = bank[k];
        for (const char* side : {"Left", "Right"}) {
            const std::string a = "/1/level" + std::to_string(k + 1) + side;
            const auto p = clipPeaks_.find(a);
            if (p == clipPeaks_.end()) continue;
            r.heard = true;
            r.peak = std::max(r.peak, p->second);
            if (const auto c = clipCounts_.find(a); c != clipCounts_.end()) r.clips += c->second;
        }
        if (bus == 2)
            if (const Rx* v = received("/1/volume" + std::to_string(k + 1)); v && v->hasNumber)
                r.faderDb = scale::faderToDb(v->number);
        const auto same = std::find_if(clipScanned_.begin(), clipScanned_.end(), [&](const clip::Reading& o) {
            return o.bus == r.bus && o.name == r.name;
        });
        if (same == clipScanned_.end()) {
            clipScanned_.push_back(r);
        } else if (r.heard) {
            same->heard = true;
            same->peak = std::max(same->peak, r.peak);
            same->clips += r.clips;
        }
    }
}

void CommandSequencer::readClipSources() {
    for (const auto& r : clipScanned_) {
        if (r.bus != Bus::Output || r.clips == 0) continue;
        for (const Submix& s : submixes_)
            if (feedback::sameName(s.name, r.name)) {
                clipOutputs_.emplace_back(r.name, s);
                clipSourcesScanned_[r.name];  // read, even if nothing turns out to be up in it
                break;
            }
    }
    clipSubmix(0);
}

void CommandSequencer::clipSubmix(size_t i) {
    if (i >= clipOutputs_.size()) {
        finishClipScan();
        return;
    }
    // Selecting the submix shown gets no answer, so the reply is optional.
    sendFloat(kSetSubmix, static_cast<float>(clipOutputs_[i].second.index));
    expect("/1/labelSubmix", kSubmixReplyMs, "", true);
    wait(kSettleMs);
    run([this, i]() { clipRow(i, 0); });
}

void CommandSequencer::clipRow(size_t i, int bus) {
    if (bus > 1) {  // Inputs and Playbacks feed submixes
        clipSubmix(i + 1);
        return;
    }
    sendFloat(std::string("/1/") + kBusParams[bus], 1.0f);
    wait(kStepMs);
    refreshBank([this, i, bus](const std::vector<std::string>& names) {
        if (names.empty()) {
            clipRow(i, bus + 1);
            return;
        }
        toFirstBank(0, [this, i, bus]() {
            eachBank(0, [this, i, bus](int) { recordSources(i, bus); }, [this, i, bus]() { clipRow(i, bus + 1); });
        });
    });
}

void CommandSequencer::recordSources(size_t i, int bus) {
    auto& list = clipSourcesScanned_[clipOutputs_[i].first];
    const auto bank = currentBank();
    for (size_t k = 0; k < bank.size(); ++k) {
        if (bank[k].empty()) continue;
        const Rx* v = received("/1/volume" + std::to_string(k + 1));
        if (!v || !v->hasNumber) continue;
        const double db = scale::faderToDb(v->number);
        if (db <= scale::kFaderMinDb) continue;
        const bool listed = std::any_of(list.begin(), list.end(), [&](const clip::Source& s) {
            return s.bus == static_cast<Bus>(bus) && s.name == bank[k];
        });
        if (!listed) list.push_back({static_cast<Bus>(bus), bank[k], db});
    }
}

void CommandSequencer::finishClipScan() {
    clip_ = clipScanned_;
    clipSources_ = clipSourcesScanned_;
    ++clipVersion_;
    result_ = "Clipping check finished, " + std::to_string(clip_.size()) + " channels checked";
    if (!clipOutputs_.empty())
        for (const Submix& s : submixes_)
            if (s.name == originalSubmix_) {
                sendFloat(kSetSubmix, static_cast<float>(s.index));
                wait(kSettleMs);
                break;
            }
    restoreRowAndBank([this]() { restorePage(1); });
}

// ---- Submix copy ---------------------------------------------------------------------------
//
// On page 1 the Inputs and Playbacks faders and pans are the ones of the submix selected. TotalMix FX has no
// message for its own Copy Submix, so this walks through both rows, bank by bank: it reads 'from', reads
// 'to', writes 'to' and reads it again. The strips are known by row, bank and place, since names can repeat;
// the names must still be the same when writing.

namespace {
constexpr float kSameVolume = 0.003f, kSamePan = 0.01f;  // TotalMix FX rounds what it is sent
}

bool CommandSequencer::startSubmixCopy(const Submix& from, const Submix& to, int userPage, int64_t /*nowMs*/,
                                       std::string& error) {
    auto known = [this](const Submix& s) {
        return std::any_of(submixes_.begin(), submixes_.end(),
                           [&](const Submix& k) { return k.index == s.index && k.name == s.name; });
    };
    if (!known(from) || !known(to)) {
        error = "That submix is not known. Choose Mixer > Learn Submix Names, then try again.";
        return false;
    }
    if (from.index == to.index) {
        error = "Choose two different submixes.";
        return false;
    }
    if (!startScan(userPage, error)) return false;
    cpFrom_ = from;
    cpTo_ = to;
    cpUndoing_ = false;
    cpBegin();
    return true;
}

bool CommandSequencer::startSubmixUndo(int userPage, int64_t /*nowMs*/, std::string& error) {
    if (!canUndoCopy()) {
        error = "There is no submix copy to undo.";
        return false;
    }
    if (std::none_of(submixes_.begin(), submixes_.end(), [this](const Submix& k) {
            return k.index == cpUndoTo_.index && k.name == cpUndoTo_.name;
        })) {
        error = "The submix " + cpUndoTo_.name + " is no longer known, so its old mix cannot be put back.";
        return false;
    }
    if (!startScan(userPage, error)) return false;
    cpTo_ = cpUndoTo_;
    cpSource_ = cpUndo_;
    cpUndoing_ = true;
    cpBegin();
    return true;
}

void CommandSequencer::cpBegin() {
    cpPhase_ = CopyPhase::Reading;
    cpBefore_ = cpAfter_ = Mix();
    if (!cpUndoing_) cpSource_ = Mix();
    recordOriginal([this]() {
        if (const Rx* trim = received("/1/trim"); trim && trim->hasNumber && trim->number > 0.5f) {
            cpProblem("Trim gains is on in TotalMix FX, so moving one fader would move others. Turn it off first");
            return;
        }
        if (cpUndoing_)
            cpReadTarget();
        else
            cpWalkIn(cpFrom_, cpRecord(cpSource_), [this]() { cpReadTarget(); });
    });
}

void CommandSequencer::cpReadTarget() {
    cpWalkIn(cpTo_, cpRecord(cpBefore_), [this]() {
        size_t strips = 0;
        for (int row = 0; row < 2; ++row) {
            const MixRow &a = cpSource_.rows[row], &b = cpBefore_.rows[row];
            bool same = a.size() == b.size();
            for (size_t k = 0; same && k < a.size(); ++k) {
                same = a[k].size() == b[k].size();
                for (size_t i = 0; same && i < a[k].size(); ++i) same = a[k][i].name == b[k][i].name;
                strips += a[k].size();
            }
            if (!same) {
                cpProblem("The channels changed while the mixes were being read");
                return;
            }
        }
        if (strips == 0) {
            cpProblem("TotalMix FX sent no channels");
            return;
        }
        cpPhase_ = CopyPhase::Writing;
        cpWalk(cpWrite(cpSource_), [this]() {
            cpWalk(cpRecord(cpAfter_), [this]() {
                int different = 0;
                for (int row = 0; row < 2; ++row)
                    for (size_t k = 0; k < cpSource_.rows[row].size() && k < cpAfter_.rows[row].size(); ++k) {
                        const auto &a = cpSource_.rows[row][k], &b = cpAfter_.rows[row][k];
                        for (size_t i = 0; i < a.size() && i < b.size(); ++i)
                            if (std::abs(a[i].volume - b[i].volume) > kSameVolume ||
                                (a[i].hasPan && b[i].hasPan && std::abs(a[i].pan - b[i].pan) > kSamePan))
                                ++different;
                    }
                const std::string done = cpUndoing_ ? "The mix of " + cpTo_.name + " is back as it was before the copy"
                                                    : "Copied the mix of " + cpFrom_.name + " to " + cpTo_.name;
                if (cpUndoing_ && different == 0) {
                    cpUndoTo_ = Submix();
                } else if (!cpUndoing_) {
                    cpUndoTo_ = cpTo_;
                    cpUndo_ = cpBefore_;
                }
                if (different == 0)
                    cpFinish(done, true);
                else
                    cpFinish(done + ", but " + std::to_string(different) +
                                 (different == 1 ? " channel does" : " channels do") +
                                 " not match. A fader group in TotalMix FX may have moved them",
                             false);
            });
        });
    });
}

void CommandSequencer::cpWalk(const CopyVisit& visit, std::function<void()> then) { cpWalkIn(cpTo_, visit, then); }

void CommandSequencer::cpWalkIn(const Submix& s, const CopyVisit& visit, std::function<void()> then) {
    // Selecting the submix shown gets no answer; cpBank checks which one is shown.
    sendFloat(kSetSubmix, static_cast<float>(s.index));
    expect("/1/labelSubmix", kSubmixReplyMs, "", true);
    wait(kSettleMs);
    run([this, s, visit, then]() { cpRow(s, 0, visit, then); });
}

void CommandSequencer::cpRow(const Submix& s, int row, const CopyVisit& visit, std::function<void()> then) {
    if (row > 1) {
        then();
        return;
    }
    const uint64_t start = seq_;
    sendFloat(std::string("/1/") + kBusParams[row], 1.0f);
    wait(kStepMs);
    refreshBank([this, s, row, visit, then, start](const std::vector<std::string>& names) {
        if (!received("/1/trackname1", start)) {
            cpProblem("TotalMix FX stopped answering");
            return;
        }
        if (names.empty()) {
            cpRow(s, row + 1, visit, then);  // no channels on this row
            return;
        }
        toFirstBank(0, [this, s, row, visit, then]() {
            const uint64_t mark = seq_;
            refreshBank([this, s, row, visit, then, mark](const std::vector<std::string>&) {
                cpBank(s, row, 0, mark, visit, then);
            });
        });
    });
}

void CommandSequencer::cpBank(const Submix& s, int row, size_t bank, uint64_t mark, const CopyVisit& visit,
                              std::function<void()> then) {
    const Rx* label = received("/1/labelSubmix");
    const Rx* bus = received(std::string("/1/") + kBusParams[row]);
    if (!label || label->text != s.name || !bus || bus->number < 0.5f) {
        cpProblem("TotalMix FX no longer shows the submix " + s.name);
        return;
    }
    std::vector<MixStrip> shown;
    const auto names = currentBank();
    for (size_t k = 0; k < names.size(); ++k) {
        const Rx* v = received("/1/volume" + std::to_string(k + 1), mark);
        if (!v || !v->hasNumber) {
            cpProblem("TotalMix FX did not send every fader");
            return;
        }
        MixStrip m;
        m.name = names[k];
        m.volume = v->number;
        if (const Rx* p = received("/1/pan" + std::to_string(k + 1), mark); p && p->hasNumber) {
            m.hasPan = true;
            m.pan = p->number;
        }
        shown.push_back(m);
    }
    if (const std::string wrong = visit(row, bank, shown); !wrong.empty()) {
        cpProblem(wrong);
        return;
    }
    run([this, s, row, bank, visit, then]() {  // after what 'visit' sent
        const BankMark before = bankMark();
        sendFloat("/1/bank+", 1.0f);
        expect("/1/trackname1", kSubmixReplyMs, "", true);
        wait(kSettleMs);
        run([this, s, row, bank, visit, then, before]() {
            if (!received("/1/trackname1", before.seq))
                cpProblem("TotalMix FX stopped answering");  // at the end of a row it still sends the page again
            else if (bankChangedSince(before) && bank + 1 < static_cast<size_t>(kMaxBankPresses))
                cpBank(s, row, bank + 1, before.seq, visit, then);
            else
                cpRow(s, row + 1, visit, then);
        });
    });
}

CommandSequencer::CopyVisit CommandSequencer::cpRecord(Mix& into) {
    return [&into](int row, size_t, const std::vector<MixStrip>& shown) {
        into.rows[row].push_back(shown);
        return std::string();
    };
}

CommandSequencer::CopyVisit CommandSequencer::cpWrite(const Mix& from) {
    return [this, &from](int row, size_t bank, const std::vector<MixStrip>& shown) -> std::string {
        const std::string moved = "The channels in TotalMix FX changed";
        if (bank >= from.rows[row].size() || from.rows[row][bank].size() != shown.size()) return moved;
        const auto& want = from.rows[row][bank];
        for (size_t k = 0; k < shown.size(); ++k)
            if (want[k].name != shown[k].name) return moved;
        run([this, want, shown]() { cpWriteStrip(want, shown, 0); });  // queued, as a problem there drops what follows
        return {};
    };
}

void CommandSequencer::cpWriteStrip(const std::vector<MixStrip>& want, const std::vector<MixStrip>& shown, size_t k) {
    for (; k < shown.size(); ++k) {
        const bool pan = want[k].hasPan && shown[k].hasPan && want[k].pan != shown[k].pan;
        const bool volume = want[k].volume != shown[k].volume;
        if (!pan && !volume) continue;
        // Someone may have selected another submix or bank in TotalMix FX since the last strip.
        const Rx* label = received("/1/labelSubmix");
        const auto names = currentBank();
        if (!label || label->text != cpTo_.name || k >= names.size() || names[k] != want[k].name) {
            cpProblem("TotalMix FX no longer shows the submix " + cpTo_.name + ", or its channels moved");
            return;
        }
        const std::string n = std::to_string(k + 1);
        if (pan) sendFloat("/1/pan" + n, want[k].pan);
        if (volume) sendFloat("/1/volume" + n, want[k].volume);
        wait(kStepMs);
        run([this, want, shown, k]() { cpWriteStrip(want, shown, k + 1); });
        return;
    }
}

void CommandSequencer::cpProblem(const std::string& what) {
    ops_.clear();  // whatever was to follow
    inserted_.clear();
    if (cpPhase_ == CopyPhase::Reading) {
        cpFinish(what + ". Nothing was changed", false);
    } else if (cpPhase_ == CopyPhase::Writing) {
        cpRestore(what, true);
    } else {
        cpUndoTo_ = cpTo_;
        cpUndo_ = cpBefore_;
        cpFinish(what + ". The old mix of " + cpTo_.name +
                     " could not be put back completely. Try Mixer > Undo Copy Submix",
                 false);
    }
}

void CommandSequencer::cpRestore(const std::string& why, bool problem) {
    cpPhase_ = CopyPhase::Restoring;
    notice_ = why + ". Putting the old mix of " + cpTo_.name + " back";
    cpWalk(cpWrite(cpBefore_), [this, why, problem]() {
        cpFinish(why + ". The mix of " + cpTo_.name + " is as it was before", !problem);
    });
}

void CommandSequencer::cpFinish(const std::string& text, bool ok) {
    for (const Submix& s : submixes_)
        if (s.name == originalSubmix_) {
            sendFloat(kSetSubmix, static_cast<float>(s.index));
            wait(kSettleMs);
            break;
        }
    restoreRowAndBank([this, text, ok]() {
        restorePage(1);
        run([this, text, ok]() {
            cpPhase_ = CopyPhase::Reading;
            if (ok)
                result_ = text;
            else
                fail(text);
        });
    });
}

// ---- Distortion test -----------------------------------------------------------------------
//
// Works in the submix shown, on the Inputs row's faders (page 1), moving with the bank buttons only.
// Every return's fader is read before anything changes. Going back from the last bank is done via
// the first bank, because the last bank can overlap the one before it.

bool CommandSequencer::startDistortionTest(const std::vector<std::string>& returns, int64_t stepMs, int userPage,
                                           int64_t /*nowMs*/, std::string& error) {
    std::vector<std::string> unique;
    for (const auto& r : returns)
        if (!r.empty() && std::find(unique.begin(), unique.end(), r) == unique.end()) unique.push_back(r);
    if (unique.empty()) {
        error = "No effect returns to test. Add your effects in Mixer > Feedback Pairs.";
        return false;
    }
    if (!startScan(userPage, error)) return false;
    distReturns_ = unique;
    distPlan_ = clip::distortionPlan(distReturns_);
    distStepMs_ = std::clamp<int64_t>(stepMs, 1000, 120000);
    dist_.clear();
    for (const auto& r : distReturns_) dist_.push_back({r});
    distSubmix_.clear();
    distBank_ = distLastBank_ = 0;
    distRunning_ = true;
    distChanged_ = distRestoring_ = false;
    recordOriginal([this]() {
        distSubmix_ = originalSubmix_;
        sendFloat("/1/busInput", 1.0f);
        wait(kStepMs);
        refreshBank([this](const std::vector<std::string>& names) {
            if (names.empty()) {
                restoreRowAndBank([this]() { fail("TotalMix FX sent no input names"); });
                return;
            }
            toFirstBank(0, [this]() { distFind(0); });
        });
    });
    return true;
}

void CommandSequencer::distFind(int index) {
    // Record each return's bank, strip and fader, and walk on to the end of the row to know the last bank.
    const auto bank = currentBank();
    for (size_t k = 0; k < bank.size(); ++k)
        for (DistStrip& d : dist_) {
            if (d.bank >= 0 || bank[k].empty() || d.name != bank[k]) continue;
            const Rx* v = received("/1/volume" + std::to_string(k + 1));
            if (!v || !v->hasNumber) continue;
            d.bank = index;
            d.strip = static_cast<int>(k) + 1;
            d.original = d.now = v->number;
        }
    const BankMark mark = bankMark();
    sendFloat("/1/bank+", 1.0f);
    expect("/1/trackname1", kSubmixReplyMs, "", true);
    wait(kSettleMs);
    run([this, index, mark]() {
        if (bankChangedSince(mark) && index + 1 < kMaxBankPresses) {
            distFind(index + 1);
            return;
        }
        distBank_ = distLastBank_ = index;
        distReady();
    });
}

void CommandSequencer::distReady() {
    std::vector<std::string> missing;
    for (const DistStrip& d : dist_)
        if (d.bank < 0) missing.push_back(d.name);
    if (!missing.empty()) {
        std::string list;
        for (size_t i = 0; i < missing.size(); ++i) list += (i ? ", " : "") + missing[i];
        const std::string text = "Nothing was changed: could not find " + list + " on the Inputs row, or read " +
                                 (missing.size() == 1 ? "its" : "their") +
                                 " fader. Check the returns in Mixer > Feedback Pairs";
        restoreRowAndBank([this, text]() { fail(text); });
        return;
    }
    distStep(0);
}

void CommandSequencer::distStep(size_t k) {
    if (k >= distPlan_.size()) {
        ++distVersion_;
        result_ = "Distortion test finished. The faders are back as they were";
        notice_ = "Test finished. Putting the faders back";
        distRestore();
        return;
    }
    distApply(distPlan_[k].down, 0, [this, k]() {
        // Queued after the fader changes, so the step is said once they are made.
        run([this, k]() { notice_ = "Step " + std::to_string(k + 1); });
        wait(distStepMs_);
        run([this, k]() { distStep(k + 1); });
    });
}

void CommandSequencer::distApply(const std::vector<std::string>& down, size_t i, std::function<void()> then) {
    if (i >= dist_.size()) {
        then();
        return;
    }
    DistStrip& d = dist_[i];
    const bool off = std::find(down.begin(), down.end(), d.name) != down.end();
    const float target = off ? 0.0f : d.original;
    // When putting things back, send every fader, even one thought unchanged: a cancel can drop a
    // change that was queued but not yet sent.
    if (target == d.now && !(distRestoring_ && distChanged_)) {
        distApply(down, i + 1, then);
        return;
    }
    distGoTo(d.bank, [this, down, i, then, target]() {
        DistStrip& d = dist_[i];
        const auto bank = currentBank();
        int strip = 0;
        if (d.strip >= 1 && d.strip <= static_cast<int>(bank.size()) && bank[d.strip - 1] == d.name)
            strip = d.strip;
        else
            for (size_t k = 0; k < bank.size(); ++k)
                if (bank[k] == d.name) strip = static_cast<int>(k) + 1;
        if (strip == 0) {
            if (distRestoring_)
                notice_ = "Could not put back the " + d.name + " fader. Set it to " +
                          scale::formatDb(scale::faderToDb(d.original)) + " in the " + distSubmix_ + " submix";
        } else {
            sendFloat("/1/volume" + std::to_string(strip), target);
            wait(kStepMs);
            d.now = target;
            distChanged_ = true;
        }
        distApply(down, i + 1, then);
    });
}

void CommandSequencer::distGoTo(int bank, std::function<void()> then) {
    if (bank == distBank_) {
        then();
        return;
    }
    if (bank < distBank_ && distBank_ == distLastBank_) {
        toFirstBank(0, [this, bank, then]() {
            distBank_ = 0;
            distGoTo(bank, then);
        });
        return;
    }
    const bool forward = bank > distBank_;
    sendFloat(forward ? "/1/bank+" : "/1/bank-", 1.0f);
    expect("/1/trackname1", kSubmixReplyMs, "", true);
    wait(kSettleMs);
    run([this, bank, then, forward]() {
        distBank_ += forward ? 1 : -1;
        distGoTo(bank, then);
    });
}

void CommandSequencer::distRestore() {
    distRestoring_ = true;
    // From a known place: a cancel can come between a bank button and the note of where it went.
    toFirstBank(0, [this]() {
        distBank_ = 0;
        distApply({}, 0, [this]() {
            restoreRowAndBank([this]() {
                restorePage(1);
                run([this]() {
                    distRunning_ = false;
                    distRestoring_ = false;
                });
            });
        });
    });
}

// ---- Noise scan ----------------------------------------------------------------------------
//
// Page 1 sends the level meters of the bank shown, so the scan shows each bank of each row in
// turn and keeps the highest level of every strip. It moves with TotalMix's Previous / Next
// bank buttons only: they stop at the ends of a row, so no channel number is ever sent.

bool CommandSequencer::startNoiseScan(int userPage, int64_t listenMs, int64_t /*nowMs*/, std::string& error) {
    if (!startScan(userPage, error)) return false;
    meterScan_ = MeterScan::Noise;
    noiseListenMs_ = std::clamp<int64_t>(listenMs, 200, 60000);
    noiseListening_ = false;
    noisePeaks_.clear();
    noiseScanned_.clear();
    recordOriginal([this]() { noiseRow(0); });
    return true;
}

void CommandSequencer::noiseRow(int bus) {
    if (bus > 2 && meterScan_ == MeterScan::Clip) {
        readClipSources();
        return;
    }
    if (bus > 2) {
        noise_ = noiseScanned_;
        ++noiseVersion_;
        result_ = "Noise check finished, " + std::to_string(noise_.size()) + " channels checked";
        restoreRowAndBank([this]() { restorePage(1); });
        return;
    }
    sendFloat(std::string("/1/") + kBusParams[bus], 1.0f);
    wait(kStepMs);
    refreshBank([this, bus](const std::vector<std::string>& names) {
        if (names.empty()) {
            noiseRow(bus + 1);  // no channels on this row
            return;
        }
        noiseFirstBank(bus, 0);
    });
}

void CommandSequencer::noiseFirstBank(int bus, int presses) {
    const BankMark mark = bankMark();
    sendFloat("/1/bank-", 1.0f);
    expect("/1/trackname1", kSubmixReplyMs, "", true);
    wait(kSettleMs);
    run([this, bus, presses, mark]() {
        if (bankChangedSince(mark) && presses + 1 < kMaxBankPresses)
            noiseFirstBank(bus, presses + 1);
        else
            noiseBank(bus, 0);  // at the start of the row
    });
}

void CommandSequencer::noiseBank(int bus, int presses) {
    // Listen to the bank shown, then move on to the next one until the row ends.
    run([this]() {
        noisePeaks_.clear();
        clipPeaks_.clear();
        clipCounts_.clear();
        clipAtTop_.clear();
        noiseListening_ = true;
    });
    wait(noiseListenMs_);
    run([this, bus, presses]() {
        noiseListening_ = false;
        recordNoise(bus);
        const BankMark mark = bankMark();
        sendFloat("/1/bank+", 1.0f);
        expect("/1/trackname1", kSubmixReplyMs, "", true);
        wait(kSettleMs);
        run([this, bus, presses, mark]() {
            if (bankChangedSince(mark) && presses + 1 < kMaxBankPresses)
                noiseBank(bus, presses + 1);
            else
                noiseRow(bus + 1);
        });
    });
}

void CommandSequencer::recordNoise(int bus) {
    if (meterScan_ == MeterScan::Clip) {
        recordClip(bus);
        return;
    }
    // The last bank of a row can overlap the one before it: a strip already listed keeps the
    // higher of its readings.
    const auto bank = currentBank();
    for (size_t k = 0; k < bank.size(); ++k) {
        if (bank[k].empty()) continue;
        NoiseReading r;
        r.bus = static_cast<Bus>(bus);
        r.name = bank[k];
        for (const char* side : {"Left", "Right"}) {
            const std::string meter = "/1/level" + std::to_string(k + 1) + side;
            if (const auto it = noisePeaks_.find(meter + "Val"); it != noisePeaks_.end()) {
                r.heard = r.hasDb = true;
                r.peakDb = std::max(r.peakDb, it->second);
            }
            // TotalMix FX may send the meter only as a number from 0 to 1 (measured on a UFX+).
            if (const auto it = clipPeaks_.find(meter); it != clipPeaks_.end()) {
                r.heard = true;
                r.meterPeak = std::max(r.meterPeak, it->second);
            }
        }
        const auto same = std::find_if(noiseScanned_.begin(), noiseScanned_.end(), [&](const NoiseReading& o) {
            return o.bus == r.bus && o.name == r.name;
        });
        if (same == noiseScanned_.end()) {
            noiseScanned_.push_back(r);
        } else if (r.heard) {
            same->heard = true;
            same->hasDb = same->hasDb || r.hasDb;
            same->peakDb = std::max(same->peakDb, r.peakDb);
            same->meterPeak = std::max(same->meterPeak, r.meterPeak);
        }
    }
}

namespace {
using Reading = CommandSequencer::NoiseReading;

std::string rowWord(Bus b) {
    switch (b) {
        case Bus::Input: return "Input";
        case Bus::Playback: return "Playback";
        default: return "Output";
    }
}

std::string levelText(const Reading& r) {
    if (r.hasDb) {
        if (r.peakDb <= CommandSequencer::kSilentDb) return "silent";
        char b[32];
        std::snprintf(b, sizeof b, "%.1f dB", r.peakDb);
        return b;
    }
    if (r.meterPeak <= 0.0f) return "silent";
    return clip::percent(r.meterPeak) + " of the meter";
}

// A channel counts as noisy above the threshold when its level came in dB, and when only meter
// numbers came (whose dB scale is not known), as soon as the meter moves above zero.
bool noisy(const Reading& r, int thresholdDb) {
    return r.hasDb ? r.peakDb > thresholdDb : r.meterPeak > 0.0f;
}

// Channels with dB levels sort before those with meter numbers only; each group loudest first.
bool louder(const Reading& a, const Reading& b) {
    if (a.hasDb != b.hasDb) return a.hasDb;
    return a.hasDb ? a.peakDb > b.peakDb : a.meterPeak > b.meterPeak;
}

bool anyMeterOnly(const std::vector<Reading>& readings) {
    for (const auto& r : readings)
        if (r.heard && !r.hasDb) return true;
    return false;
}

std::string channels(size_t n) { return std::to_string(n) + (n == 1 ? " channel" : " channels"); }

// Channels with level data, loudest first ('above': only those louder than the threshold).
std::vector<Reading> loudestFirst(const std::vector<Reading>& readings, int thresholdDb, bool above) {
    std::vector<Reading> out;
    for (const auto& r : readings)
        if (r.heard && (!above || noisy(r, thresholdDb))) out.push_back(r);
    std::stable_sort(out.begin(), out.end(), louder);
    return out;
}
}  // namespace

std::string noiseSummary(const std::vector<Reading>& readings, int thresholdDb) {
    const std::string limit = std::to_string(thresholdDb) + " dB";
    const auto loud = loudestFirst(readings, thresholdDb, true);
    const std::string what = anyMeterOnly(readings) ? "noisy" : "louder than " + limit;
    if (loud.empty()) return "No channel is " + what;
    return channels(loud.size()) + " " + what + ". Loudest: " + rowWord(loud.front().bus) + " " + loud.front().name +
           ", " + levelText(loud.front());
}

std::string noiseReport(const std::vector<Reading>& readings, int thresholdDb) {
    const std::string limit = std::to_string(thresholdDb) + " dB";
    const bool meterOnly = anyMeterOnly(readings);
    const std::string what = meterOnly ? "noisy" : "louder than " + limit;
    std::string out = "Noise check: channels louder than " + limit + " while nothing was playing.\n";
    if (meterOnly)
        out += "TotalMix FX sent some levels only as meter positions, with no dB values. Those channels count as "
               "noisy when their meter moved at all, and their level is given as a percentage of the meter.\n";
    out += "\n";
    const auto loud = loudestFirst(readings, thresholdDb, true);
    if (loud.empty()) {
        out += "No channel is " + what + ".\n";
    } else {
        out += channels(loud.size()) + (loud.size() == 1 ? " is " : " are ") + what + ", loudest first:\n";
        for (const auto& r : loud) out += rowWord(r.bus) + " " + r.name + ": " + levelText(r) + "\n";
    }
    std::vector<Reading> unheard;
    for (const auto& r : readings)
        if (!r.heard) unheard.push_back(r);
    if (!unheard.empty()) {
        out += "\n" + channels(unheard.size()) + " sent no level meter data, so " + (unheard.size() == 1 ? "it" : "they") + " could not be checked:\n";
        for (const auto& r : unheard) out += rowWord(r.bus) + " " + r.name + "\n";
    }
    const auto all = loudestFirst(readings, thresholdDb, false);
    if (!all.empty()) {
        out += "\nAll " + channels(all.size()) + " with level data, loudest first:\n";
        for (const auto& r : all) out += rowWord(r.bus) + " " + r.name + ": " + levelText(r) + "\n";
    }
    return out;
}

// ---- Running -------------------------------------------------------------------------------

void CommandSequencer::onReceive(const OscMessage& m) {
    if (!active_) return;
    Rx& r = rx_[m.address];
    r.seq = ++seq_;
    if (m.hasNumber()) {
        r.hasNumber = true;
        r.number = m.number();
    }
    if (m.hasString()) r.text = m.text();
    if (noiseListening_ && m.hasNumber() && m.address.rfind("/1/level", 0) == 0 &&
        m.address.compare(m.address.size() - 3, 3, "Val") != 0) {
        const float v = m.number();
        float& peak = clipPeaks_[m.address];
        peak = std::max(peak, v);
        if (meterScan_ == MeterScan::Clip) {  // count each time it gets to the top
            if (v < clip::kTopOfMeter)
                clipAtTop_.erase(m.address);
            else if (clipAtTop_.insert(m.address).second)
                ++clipCounts_[m.address];
        }
    }
    if (noiseListening_ && meterScan_ == MeterScan::Noise && m.hasString() && m.address.rfind("/1/level", 0) == 0 &&
        m.address.size() > 3 &&
        m.address.compare(m.address.size() - 3, 3, "Val") == 0) {
        if (const auto db = parseLevelDb(m.text())) {
            const auto it = noisePeaks_.find(m.address);
            if (it == noisePeaks_.end())
                noisePeaks_[m.address] = *db;
            else
                it->second = std::max(it->second, *db);
        }
    }
    // Level meters arrive on their own and say nothing about a page change.
    if (m.address.find("/level") == std::string::npos) pageSeq_[pageOf(m.address)] = seq_;
}

std::optional<CommandSequencer::Finished> CommandSequencer::tick(int64_t nowMs) {
    if (!active_) return std::nullopt;
    while (!ops_.empty() && !failed_) {
        Op& op = ops_.front();
        switch (op.type) {
            case Op::Type::Send: {
                OscMessage m = std::move(op.msg);
                ops_.pop_front();
                if (const int p = m.args.empty() && m.address.size() == 2 ? m.address[1] - '0' : pageOf(m.address);
                    p >= 1 && p <= 4)
                    tmPage_ = p;
                if (send_) send_(m);
                continue;
            }
            case Op::Type::Wait:
                if (!op.started) {
                    op.started = true;
                    op.deadline = nowMs + op.ms;
                }
                if (nowMs < op.deadline) return std::nullopt;
                ops_.pop_front();
                continue;
            case Op::Type::Expect: {
                if (!op.started) {
                    op.started = true;
                    op.deadline = nowMs + op.ms;
                    op.since = seq_;
                }
                bool got = false;
                if (op.address.empty()) {
                    const auto it = pageSeq_.find(op.page);
                    got = it != pageSeq_.end() && it->second > op.since;
                } else {
                    got = received(op.address, op.since) != nullptr;
                }
                if (got) {
                    ops_.pop_front();
                    continue;
                }
                if (nowMs < op.deadline) return std::nullopt;
                if (op.optional) {
                    ops_.pop_front();
                    continue;
                }
                fail(op.failText);
                break;
            }
            case Op::Type::Run: {
                std::function<void()> fn = std::move(op.fn);
                ops_.pop_front();
                inRun_ = true;
                fn();
                inRun_ = false;
                ops_.insert(ops_.begin(), inserted_.begin(), inserted_.end());
                inserted_.clear();
                continue;
            }
        }
    }
    active_ = false;
    Finished f;
    f.ok = !failed_;
    f.text = result_;
    return f;
}

}  // namespace rme::voice
