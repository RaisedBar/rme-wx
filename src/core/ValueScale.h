// What the 0..1 of a linear OSC value means ("-30.0 dB", "300 ms"), so that a value can be read before TotalMix FX
// has answered with its own text. RME's OSC table does not say: the ranges are from the TotalMix FX chapters of RME's manual
// (Fireface UFX+), and the defaults from a TotalMix FX workspace file, where every untouched channel and unused preset has
// the same ones. TotalMix FX's text always has the last word: see agrees().
#pragma once

#include <limits>
#include <string>
#include <vector>

#include "Params.h"

namespace rme::scale {

constexpr double kNoDefault = std::numeric_limits<double>::quiet_NaN();

struct ValueRange {
    double min = 0, max = 0;
    double step = 1;          // the finest change
    int decimals = 0;
    std::string unit;         // " dB", " ms", " to 1"
    double reset = kNoDefault;
    int line = 1, page = 10;  // Up / Down and Page Up / Page Down, in steps
    bool offAtMin = false;    // the lowest value is minus infinity
    bool known() const { return max > min; }
    int steps() const;
    double at(int position) const { return min + position * step; }
};

// The range of a Lin value, or one that is not known(). An input gain's depends on the input: see gainRanges().
ValueRange rangeOf(const ParamDef& d);
bool isInputGain(const ParamDef& d);
// The ranges an input gain can have, on RME's devices.
const std::vector<ValueRange>& gainRanges();

// For Freq values: the lowest and highest frequency the setting has, and its default.
struct FreqRange {
    double min = 20, max = 20000, reset = kNoDefault;
};
FreqRange freqRangeOf(const ParamDef& d);

// "+3.0 dB" (signed if the range has negative levels), "300 ms", "4.0 to 1". 'decimals' -1: the range's.
std::string formatValue(const ValueRange& r, double value, int decimals = -1);

// Reads a display text of TotalMix FX: "-5.2", "1.25 kHz", "-oo" (minus infinity). 'decimals': how many it shows.
bool parseShown(const std::string& text, double& value, int& decimals);

// Whether TotalMix FX's text for the OSC value 'v' is what the range says, within the rounding.
bool agrees(const ValueRange& r, double v, double shown, int decimals);

// The input gain's range, worked out from what TotalMix FX sends. It is known once only one fits.
class GainLearner {
public:
    // Returns true if the answer changed.
    bool add(double v, double shown, int decimals);
    const ValueRange& range() const { return range_; }

private:
    struct Pair { double v, shown; int decimals; };
    std::vector<Pair> pairs_;
    ValueRange range_ = unknown();
    static ValueRange unknown();
};

}  // namespace rme::scale
