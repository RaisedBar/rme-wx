#include "ClipCheck.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

#include "Scale.h"

namespace rme::clip {
namespace {

std::string channelLabel(voice::Bus bus, const std::string& name) { return std::string(voice::busName(bus)) + " " + name; }

std::string channels(size_t n) { return std::to_string(n) + (n == 1 ? " channel" : " channels"); }

std::string times(int n) { return n == 1 ? "once" : std::to_string(n) + " times"; }

std::string joinList(const std::vector<std::string>& items, const char* last = " and ") {
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i > 0) out += i + 1 == items.size() ? last : ", ";
        out += items[i];
    }
    return out;
}

const Reading* findReading(const std::vector<Reading>& readings, voice::Bus bus, const std::string& name) {
    for (const auto& r : readings)
        if (r.bus == bus && r.name == name) return &r;
    return nullptr;
}

// The Outputs strip a submix label names (labels are cut to 11 characters).
const Reading* findOutput(const std::vector<Reading>& readings, const std::string& submix) {
    for (const auto& r : readings)
        if (r.bus == voice::Bus::Output && feedback::sameName(submix, r.name)) return &r;
    return nullptr;
}

// Channels with level data, loudest first.
std::vector<Reading> loudestFirst(const std::vector<Reading>& readings) {
    std::vector<Reading> out;
    for (const auto& r : readings)
        if (r.heard) out.push_back(r);
    std::stable_sort(out.begin(), out.end(), [](const Reading& a, const Reading& b) { return a.peak > b.peak; });
    return out;
}

std::string clippedLine(const Reading& r) {
    return channelLabel(r.bus, r.name) + " reached the top of its meter " + times(r.clips) + ".";
}

// Where an output's level comes from: the channels turned up in its submix that were playing.
std::string outputCause(const Reading& out, const Sources& sources, const std::vector<Reading>& readings) {
    std::string text;
    if (out.faderDb) text += "Its own fader is at " + scale::formatDb(*out.faderDb) + ".\n";
    const auto it = sources.find(out.name);
    if (it == sources.end()) {
        return text +
               "Its submix was not read, so what feeds it is not known. If TotalMix Access has not learned the "
               "submix names, choose Mixer > Learn Submix Names, then check again.\n";
    }
    struct Playing {
        Source s;
        float peak;
        bool clipped;
    };
    std::vector<Playing> playing;
    std::vector<std::string> silent, boosted;
    for (const auto& s : it->second) {
        const Reading* r = findReading(readings, s.bus, s.name);
        if (r && r->heard && r->peak > 0.0f)
            playing.push_back({s, r->peak, r->clips > 0});
        else
            silent.push_back(channelLabel(s.bus, s.name));
    }
    std::stable_sort(playing.begin(), playing.end(), [](const Playing& a, const Playing& b) { return a.peak > b.peak; });
    if (it->second.empty()) return text + "No channel is turned up in its submix.\n";
    if (playing.empty()) {
        text += "Nothing turned up in its submix was heard during the check. The clipping may come from a channel "
                "that played only while its own bank was not being listened to.\n";
    } else {
        text += "Channels turned up in its submix that were playing, loudest meter first:\n";
        for (const auto& p : playing) {
            text += channelLabel(p.s.bus, p.s.name) + " at " + scale::formatDb(p.s.db) + ", meter " + percent(p.peak);
            if (p.clipped) text += ", clipped itself";
            text += "\n";
            if (p.s.db > 0.05) boosted.push_back(channelLabel(p.s.bus, p.s.name));
        }
    }
    if (!silent.empty())
        text += channels(silent.size()) + " more turned up in its submix but silent during the check: " +
                joinList(silent) + ".\n";
    std::vector<std::string> clippedSources;
    for (const auto& p : playing)
        if (p.clipped) clippedSources.push_back(channelLabel(p.s.bus, p.s.name));
    if (!clippedSources.empty())
        text += joinList(clippedSources) + (clippedSources.size() == 1 ? " is" : " are") +
                " already clipped before reaching this submix: fix that first.\n";
    if (!boosted.empty())
        text += joinList(boosted) + (boosted.size() == 1 ? " is" : " are") +
                " above 0 dB in this submix, so boosted on the way to this output: turn " +
                (boosted.size() == 1 ? "it" : "them") + " down first.\n";
    else if (!playing.empty())
        text += "To stop the clipping, turn down the loudest of these in this submix, or the output's fader.\n";
    return text;
}

int stripNumber(const std::string& address, const std::string& prefix, std::string* rest = nullptr) {
    if (address.rfind(prefix, 0) != 0) return 0;
    size_t i = prefix.size();
    const size_t from = i;
    while (i < address.size() && std::isdigit(static_cast<unsigned char>(address[i]))) ++i;
    if (i == from) return 0;
    if (rest) *rest = address.substr(i);
    return std::atoi(address.substr(from, i - from).c_str());
}

int rowOf(const std::string& tail) {
    if (tail == "busInput") return 0;
    if (tail == "busPlayback") return 1;
    if (tail == "busOutput") return 2;
    return -1;
}

}  // namespace

std::string percent(float meter) {
    const int p = static_cast<int>(std::lround(std::clamp(meter, 0.0f, 1.0f) * 100.0f));
    return std::to_string(p) + "%";
}

std::string summary(const std::vector<Reading>& readings) {
    std::vector<const Reading*> clipped;
    for (const auto& r : readings)
        if (r.clips > 0) clipped.push_back(&r);
    std::stable_sort(clipped.begin(), clipped.end(), [](const Reading* a, const Reading* b) { return a->clips > b->clips; });
    if (!clipped.empty()) {
        std::vector<std::string> names;
        for (const Reading* r : clipped) names.push_back(channelLabel(r->bus, r->name));
        return "Clipping on " + channels(clipped.size()) + ": " + joinList(names, ", ");
    }
    const auto loud = loudestFirst(readings);
    if (loud.empty()) return "No level meter data arrived, so nothing could be checked";
    return "Nothing clipped. Loudest: " + channelLabel(loud.front().bus, loud.front().name) + ", " +
           percent(loud.front().peak) + " of the meter";
}

std::string report(const std::vector<Reading>& readings, const Sources& sources,
                   const std::vector<feedback::FxPair>& pairs) {
    std::string out =
        "Clipping check: the channels whose level meter reached the top, full scale, while you played.\n"
        "Meter readings are a percentage of the meter's height; 100% is full scale.\n\n";
    std::vector<Reading> clipped;
    for (const auto& r : readings)
        if (r.clips > 0) clipped.push_back(r);
    std::stable_sort(clipped.begin(), clipped.end(), [](const Reading& a, const Reading& b) { return a.clips > b.clips; });
    const auto loud = loudestFirst(readings);
    if (clipped.empty()) {
        if (loud.empty()) {
            out += "No level meter data arrived, so nothing could be checked. Check that TotalMix FX is sending to "
                   "TotalMix Access, then try again.\n";
            return out;
        }
        out += "Nothing clipped. The loudest channel was " + channelLabel(loud.front().bus, loud.front().name) +
               ", at " + percent(loud.front().peak) + " of the meter.\n"
               "If you still hear distortion, it is made outside TotalMix FX's mixer, for example in an external "
               "effect or the instrument itself. Mixer > Find Distortion can tell which effect it comes from.\n";
    } else {
        out += channels(clipped.size()) + " clipped, most often first.\n";
        for (const auto& r : clipped) {
            out += "\n" + clippedLine(r) + "\n";
            switch (r.bus) {
                case voice::Bus::Input:
                    out += "An input clips before TotalMix FX mixes it: lower the output level of what is plugged "
                           "in, or this input's gain or reference level on Channel Settings.\n";
                    break;
                case voice::Bus::Playback:
                    out += "It comes clipped from the computer: lower it in the software that plays it.\n";
                    break;
                case voice::Bus::Output:
                    out += "An output clips when its submix adds up to too much.\n" +
                           outputCause(r, sources, readings);
                    break;
            }
        }
    }

    // Effects whose return is clearly louder than their send.
    std::string louder;
    for (const auto& p : pairs) {
        const Reading* send = findOutput(readings, p.send);
        const Reading* ret = findReading(readings, voice::Bus::Input, p.ret);
        if (!send || !ret || !send->heard || !ret->heard || send->peak < 0.05f) continue;
        if (ret->peak < send->peak + 0.1f) continue;
        louder += "The " + p.ret + " return peaked at " + percent(ret->peak) + " of the meter, its send at " +
                  percent(send->peak) + ".\n";
    }
    if (!louder.empty())
        out += "\nEffects that come back louder than they go out:\n" + louder +
               "An effect that adds this much level may be distorting: check its drive, gain and input level, or "
               "use Mixer > Find Distortion. The send and the return were measured at different moments, so play "
               "the same way throughout for this to be fair.\n";

    std::vector<std::string> silent;
    std::string playing;
    for (const auto& r : loud) {
        if (r.peak <= 0.0f) {
            silent.push_back(channelLabel(r.bus, r.name));
            continue;
        }
        playing += channelLabel(r.bus, r.name) + ": " + percent(r.peak);
        if (r.clips > 0) playing += ", reached the top " + times(r.clips);
        playing += "\n";
    }
    if (!playing.empty()) out += "\nChannels that played, loudest first:\n" + playing;
    if (!silent.empty()) out += "\nSilent during the check: " + joinList(silent) + ".\n";
    std::vector<std::string> unheard;
    for (const auto& r : readings)
        if (!r.heard) unheard.push_back(channelLabel(r.bus, r.name));
    if (!unheard.empty())
        out += "\n" + channels(unheard.size()) + " sent no level meter data, so " +
               (unheard.size() == 1 ? "it" : "they") + " could not be checked: " + joinList(unheard) + ".\n";
    return out;
}

// ---- LiveWatch ----------------------------------------------------------------------------------

std::string LiveWatch::label(int strip) const {
    const int row = strip == 0 ? row2_ : row_;
    const auto it = names_.find(strip);
    if (row < 0 || it == names_.end() || it->second.empty()) return {};
    return channelLabel(static_cast<voice::Bus>(row), it->second);
}

void LiveWatch::onReceive(const OscMessage& m, int64_t nowMs) {
    const std::string& a = m.address;
    if (a.size() < 4 || a[0] != '/' || (a[1] != '1' && a[1] != '2') || a[2] != '/') return;
    const bool page1 = a[1] == '1';
    const std::string tail = a.substr(3);
    if (const int row = rowOf(tail); row >= 0) {
        if (!m.hasNumber() || m.number() < 0.5f) return;
        int& slot = page1 ? row_ : row2_;
        if (slot != row) {
            slot = row;
            moved(nowMs);
        }
        return;
    }
    if (page1) {
        if (const int k = stripNumber(a, "/1/trackname"); k > 0) {
            if (m.hasString() && names_[k] != m.text()) {
                names_[k] = m.text();
                moved(nowMs);
            }
            return;
        }
    } else if (a == "/2/trackname") {
        if (m.hasString() && names_[0] != m.text()) {
            names_[0] = m.text();
            moved(nowMs);
        }
        return;
    }
    // Level meters: "/1/level3Left", "/2/levelRight".
    int strip = -1;
    std::string side;
    if (page1) {
        strip = stripNumber(a, "/1/level", &side);
        if (strip <= 0) return;
    } else if (a == "/2/levelLeft" || a == "/2/levelRight") {
        strip = 0;
        side = a.substr(8);
    } else {
        return;
    }
    if ((side != "Left" && side != "Right") || !m.hasNumber() || m.number() < kTopOfMeter) return;
    if (nowMs - movedAt_ < kSettleMs) return;
    const std::string what = label(strip);
    if (what.empty()) return;
    const auto said = saidAt_.find(what);
    if (said != saidAt_.end() && nowMs - said->second < kRepeatMs) return;
    saidAt_[what] = nowMs;
    if (std::find(pending_.begin(), pending_.end(), what) == pending_.end()) pending_.push_back(what);
}

std::string LiveWatch::take() {
    if (pending_.empty()) return {};
    std::string text = "Clipping on " + joinList(pending_);
    pending_.clear();
    return text;
}

// ---- Distortion test ----------------------------------------------------------------------------

std::vector<Step> distortionPlan(const std::vector<std::string>& returns) {
    std::vector<Step> plan;
    if (returns.empty()) return plan;
    plan.push_back({});
    if (returns.size() > 1) plan.push_back({returns});
    for (const auto& r : returns) plan.push_back({{r}});
    plan.push_back({});
    return plan;
}

std::string describeStep(const Step& step, size_t returnCount) {
    if (step.down.empty()) return "everything on";
    if (returnCount > 1 && step.down.size() == returnCount) return "every return down, only the dry sound";
    return joinList(step.down) + (step.down.size() == 1 ? " return down" : " returns down");
}

namespace {

bool isDown(const Step& s, const std::string& r) { return std::find(s.down.begin(), s.down.end(), r) != s.down.end(); }

std::string finding(const std::vector<std::string>& returns, const std::vector<Step>& plan,
                    const std::vector<bool>& clean) {
    auto at = [&](size_t k) { return k < clean.size() && clean[k]; };
    size_t cleanCount = 0;
    for (size_t k = 0; k < plan.size(); ++k) cleanCount += at(k) ? 1 : 0;
    if (plan.empty()) return "There were no steps, so there is nothing to compare.";
    if (cleanCount == 0) {
        return std::string("The distortion was there in every step, even with ") +
               (returns.size() == 1 ? "the " + returns.front() + " return down" : "every return down") +
               ". It does not come from " + (returns.size() == 1 ? "this effect" : "these effects") +
               ": look at the dry sound, such as the instrument's own settings, its cable and input, or the speakers.";
    }
    if (cleanCount == plan.size()) {
        return "You marked every step as clean, including the ones with everything on, so the distortion did not "
               "happen during the test. Run it again while it is happening, playing the same way throughout.";
    }
    for (const auto& r : returns) {
        bool fits = true;
        for (size_t k = 0; k < plan.size() && fits; ++k) fits = at(k) == isDown(plan[k], r);
        if (fits)
            return "The distortion comes from the " + r + " effect: it stopped every time the " + r +
                   " return was down, and was there every time it was up. Check the effect's own drive, gain and "
                   "level settings, its power supply and its cables. If lowering what is sent to it helps, its input "
                   "was overdriven.";
    }
    std::vector<size_t> baselineClean;
    for (size_t k = 0; k < plan.size(); ++k)
        if (plan[k].down.empty() && at(k)) baselineClean.push_back(k + 1);
    if (!baselineClean.empty()) {
        return "The distortion came and went even with everything on, in step " + std::to_string(baselineClean.front()) +
               ", so these results are not reliable. Run the test again, playing the same way throughout.";
    }
    if (returns.size() > 1) {
        bool onlyAllDown = true;
        for (size_t k = 0; k < plan.size() && onlyAllDown; ++k)
            onlyAllDown = at(k) == (plan[k].down.size() == returns.size());
        if (onlyAllDown)
            return "The distortion stopped only with every return down, so more than one of these effects distorts, "
                   "or they distort only together. Run the test again with fewer effects to narrow it down.";
    }
    return "The results do not point to one effect. Run the test again, playing the same way throughout, and "
           "listen for the same sound in each step.";
}

}  // namespace

std::string diagnose(const std::vector<std::string>& returns, const std::vector<Step>& plan,
                     const std::vector<bool>& clean) {
    std::string out = "Distortion test result.\n\nThe steps, and what you heard:\n";
    for (size_t k = 0; k < plan.size(); ++k) {
        const bool c = k < clean.size() && clean[k];
        out += "Step " + std::to_string(k + 1) + ", " + describeStep(plan[k], returns.size()) + ": " +
               (c ? "distortion stopped or much less" : "distorted") + "\n";
    }
    return out + "\n" + finding(returns, plan, clean) + "\n";
}

std::string diagnosisSummary(const std::vector<std::string>& returns, const std::vector<Step>& plan,
                             const std::vector<bool>& clean) {
    const std::string f = finding(returns, plan, clean);
    const size_t end = f.find(": ");
    const size_t stop = f.find(". ");
    return f.substr(0, std::min(end, stop));
}

}  // namespace rme::clip
