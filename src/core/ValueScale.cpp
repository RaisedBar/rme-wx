#include "ValueScale.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "Scale.h"

namespace rme::scale {

namespace {
ValueRange make(double min, double max, double step, int decimals, const char* unit, double reset, int line, int page,
                bool offAtMin = false) {
    ValueRange r;
    r.min = min;
    r.max = max;
    r.step = step;
    r.decimals = decimals;
    r.unit = unit;
    r.reset = reset;
    r.line = line;
    r.page = page;
    r.offAtMin = offAtMin;
    return r;
}
bool starts(const std::string& s, const char* with) { return s.rfind(with, 0) == 0; }
}  // namespace

int ValueRange::steps() const { return known() ? static_cast<int>(std::lround((max - min) / step)) : 0; }

bool isInputGain(const ParamDef& d) { return d.name == "gain" || d.name == "gainRight" || starts(d.name, "micgain"); }

ValueRange rangeOf(const ParamDef& d) {
    if (d.kind != Kind::Lin || d.readout == Readout::Pan || d.readout == Readout::Selection) return {};
    const std::string& n = d.name;
    // Levels go in 0.5 dB steps like the faders, but keep what TotalMix FX has between those. Off is the default.
    if (n == "reverbSend" || n == "reverbReturn") return make(-65, 6, 0.1, 1, " dB", -65, 5, 30, true);
    if (n == "reverbVolume" || n == "echoVolume") return make(-65, 6, 0.1, 1, " dB", -3, 5, 30, true);
    if (n == "width") return make(-1, 1, 0.01, 2, "", 1, 1, 10);
    if (starts(n, "eqGain")) return make(-20, 20, 0.5, 1, " dB", 0, 1, 6);
    if (starts(n, "eqQ")) return make(0.4, 9.9, 0.1, 1, "", 1, 1, 10);
    if (starts(n, "reqGain")) return make(-20, 20, 0.1, 1, " dB", 0, 5, 30);
    if (starts(n, "reqQ")) return make(0.4, 9.9, 0.1, 1, "", n == "reqQ1" || n == "reqQ9" ? 0.7 : 5, 1, 10);
    if (n == "reqDelay") return make(0, 42, 0.01, 2, " ms", 0, 10, 100);
    if (n == "reqVolumeCorr") return make(-24, 3, 0.1, 1, " dB", 0, 5, 30);
    if (n == "compTrsh") return make(-60, 0, 0.5, 1, " dB", -30, 1, 6);
    if (n == "expTrsh") return make(-99, -20, 0.5, 1, " dB", -60, 1, 6);
    if (n == "compRatio" || n == "expRatio") return make(1, 10, 0.1, 1, " to 1", 1, 1, 10);
    if (n == "compexpAttack") return make(0, 200, 1, 0, " ms", 10, 1, 10);
    if (n == "compexpRelease") return make(100, 999, 1, 0, " ms", 300, 1, 50);
    if (n == "compexpGain") return make(-30, 30, 0.5, 1, " dB", 0, 1, 6);
    if (n == "alevMaxgain") return make(0, 18, 0.5, 1, " dB", 6, 1, 6);
    if (n == "alevHeadroom") return make(3, 12, 0.5, 1, " dB", 6, 1, 6);
    if (n == "alevRisetime") return make(0.1, 9.9, 0.1, 1, " s", 5, 1, 10);
    if (n == "reverbPredelay") return make(0, 999, 1, 0, " ms", 35, 1, 50);
    if (n == "reverbRoomscale") return make(0.5, 3, 0.01, 2, "", 1, 1, 10);
    if (n == "reverbAttack") return make(5, 400, 1, 0, " ms", 100, 1, 20);
    if (n == "reverbHold") return make(5, 400, 1, 0, " ms", 80, 1, 20);
    if (n == "reverbRelease") return make(5, 400, 1, 0, " ms", 200, 1, 20);
    if (n == "reverbTime") return make(0.1, 4.9, 0.1, 1, " s", 3, 1, 5);
    if (n == "reverbSmooth") return make(0, 100, 1, 0, "", 100, 1, 10);
    if (n == "reverbWidth") return make(0, 1, 0.01, 2, "", 0.8, 1, 10);
    // The manual gives no range for these two: assumed, and checked against what TotalMix FX sends.
    if (n == "echoDelaytime") return make(0, 2, 0.01, 2, " s", 1, 1, 10);
    if (n == "echoFeedback") return make(0, 100, 1, 0, "", 20, 1, 10);
    if (n == "echoWidth") return make(0, 1, 0.01, 2, "", 0.6, 1, 10);
    return {};
}

const std::vector<ValueRange>& gainRanges() {
    static const std::vector<ValueRange> r = {
        make(0, 75, 1, 0, " dB", kNoDefault, 1, 6),   make(0, 65, 1, 0, " dB", kNoDefault, 1, 6),
        make(0, 60, 1, 0, " dB", kNoDefault, 1, 6),   make(0, 50, 1, 0, " dB", kNoDefault, 1, 6),
        make(8, 50, 1, 0, " dB", kNoDefault, 1, 6),   make(0, 24, 0.5, 1, " dB", kNoDefault, 1, 6),
        make(0, 12, 0.5, 1, " dB", kNoDefault, 1, 6),
    };
    return r;
}

FreqRange freqRangeOf(const ParamDef& d) {
    const std::string& n = d.name;
    if (n == "lowcutFreq") return {20, 500, 20};
    if (n == "reverbLowcut") return {20, 500, 80};
    if (n == "reverbHighcut" || n == "reverbHighdamp") return {5000, 20000, 18000};
    if (n == "eqFreq1") return {20, 20000, 80};
    if (n == "eqFreq2") return {20, 20000, 1000};
    if (n == "eqFreq3") return {20, 20000, 5000};
    if (starts(n, "reqFreq") && n.size() == 8 && n[7] >= '1' && n[7] <= '9') {
        static const double hz[] = {50, 100, 150, 200, 250, 300, 400, 600, 800};
        return {20, 20000, hz[n[7] - '1']};
    }
    return {};
}

std::string formatValue(const ValueRange& r, double value, int decimals) {
    if (r.offAtMin && value <= r.min + r.step / 2) return "-\xE2\x88\x9E" + r.unit;
    if (decimals < 0) decimals = r.decimals;
    const double unit = std::pow(10.0, decimals);
    double rounded = std::round(value * unit) / unit;
    if (rounded == 0.0) rounded = 0.0;  // not "-0.0"
    char buf[40];
    std::snprintf(buf, sizeof buf, r.unit == " dB" && r.min < 0 ? "%+.*f" : "%.*f", decimals, rounded);
    return buf + r.unit;
}

bool parseShown(const std::string& text, double& value, int& decimals) {
    decimals = 0;
    const size_t at = text.find_first_not_of(" \t+");
    if (at == std::string::npos) return false;
    if (text.compare(at, 3, "-oo") == 0 || text.compare(at, 4, "-\xE2\x88\x9E") == 0) {
        value = -std::numeric_limits<double>::infinity();
        return true;
    }
    const char* begin = text.c_str() + at;
    char* end = nullptr;
    value = std::strtod(begin, &end);
    if (end == begin || !std::isfinite(value)) return false;
    const std::string number(begin, static_cast<const char*>(end));
    if (const size_t dot = number.find('.'); dot != std::string::npos) decimals = static_cast<int>(number.size() - dot - 1);
    const std::string rest(end);
    const size_t k = rest.find_first_not_of(' ');
    if (k != std::string::npos && (rest[k] == 'k' || rest[k] == 'K')) {
        value *= 1000;
        decimals = std::max(0, decimals - 3);
    }
    return true;
}

bool agrees(const ValueRange& r, double v, double shown, int decimals) {
    const double expected = r.min + std::clamp(v, 0.0, 1.0) * (r.max - r.min);
    const double tolerance = 0.51 * std::max(r.step, std::pow(10.0, -decimals)) + 0.001 * (r.max - r.min);
    if (std::isinf(shown)) return r.offAtMin && expected <= r.min + tolerance;
    return std::fabs(expected - shown) <= tolerance;
}

ValueRange GainLearner::unknown() {
    ValueRange r;
    r.unit = " dB";
    return r;
}

bool GainLearner::add(double v, double shown, int decimals) {
    auto fits = [](const ValueRange& r, const Pair& p) { return agrees(r, p.v, p.shown, p.decimals); };
    const Pair p{v, shown, decimals};
    if (range_.known() && fits(range_, p)) return false;
    const bool was = range_.known();
    if (was) pairs_.clear();  // another channel, with another kind of input
    auto matching = [&] {
        std::vector<const ValueRange*> found;
        for (const auto& r : gainRanges())
            if (std::all_of(pairs_.begin(), pairs_.end(), [&](const Pair& q) { return fits(r, q); })) found.push_back(&r);
        return found;
    };
    pairs_.push_back(p);
    auto found = matching();
    if (found.empty() && pairs_.size() > 1) {
        pairs_ = {p};
        found = matching();
    }
    if (pairs_.size() > 16) pairs_.erase(pairs_.begin());
    range_ = found.size() == 1 ? *found.front() : unknown();
    return was || range_.known();
}

}  // namespace rme::scale
