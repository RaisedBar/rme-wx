// Finds feedback loops through external effects.
//
// An effect is fed from a submix (its send, an output) and comes back on an input (its return).
// In TotalMix FX an input's fader in a submix is how much of that input goes to that output, so a
// return whose fader is up in its own send feeds back. So does a chain: the Cosmic return into
// the Sea Legs send and the Sea Legs return into the Cosmic send. The app learns which submix and
// input belong together (FxPair), the fader levels it sees (Levels), and asks for the loops.
#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "Osc.h"

namespace rme::feedback {

// One external effect: the submix that feeds it and the Inputs strip it comes back on.
struct FxPair {
    std::string send;    // the submix name, as TotalMix FX labels it (at most 11 characters)
    std::string ret;     // the Inputs strip name
    bool operator==(const FxPair& o) const { return send == o.send && ret == o.ret; }
};

// True if a submix label and a strip name name the same thing: the same apart from case and
// spaces at the ends, allowing for TotalMix FX shortening submix labels to 11 characters.
bool sameName(const std::string& submix, const std::string& strip);

// True for a name in TotalMix FX's default pattern: letters, a space and a channel number or
// pair, such as "AN 3", "ADAT 13/14" or "MA 37/38". Inputs and outputs share these names.
bool defaultName(const std::string& name);

// Pairs each submix with the Inputs strip of the same name ("Sea Legs" and "Sea Legs"), in
// submix order. A submix with no such strip, or with more than one, is left out, and so are
// default names (defaultName): a MADI input routed to the MADI output of the same name is
// pass-through, not an effect.
std::vector<FxPair> suggestPairs(const std::vector<std::string>& submixes, const std::vector<std::string>& inputs);

// The fader level of an Inputs strip in a submix, in dB: (submix label, strip name) -> dB.
// At or below scale::kFaderMinDb the fader is down (minus infinity) and passes nothing.
using Levels = std::map<std::pair<std::string, std::string>, double>;

// The Inputs fader levels page 1 shows: fed every message, it knows the submix, the row and the
// bank's strip names and faders. Commit once the values have settled after a change, because a
// bank change sends the new names and faders one by one.
class LiveLevels {
public:
    void onReceive(const OscMessage& m);
    // Writes the bank's levels into 'levels' if the Inputs row and the submix are known. Returns
    // true if anything changed.
    bool commit(Levels& levels) const;
    // True once a message that can change the levels has arrived since the last call.
    bool takeChanged();

private:
    std::string submix_;
    int row_ = -1;  // 0 Inputs, 1 Playbacks, 2 Outputs
    std::map<int, std::string> names_;  // strip 1.. -> name
    std::map<int, double> db_;          // strip 1.. -> fader dB
    bool changed_ = false;
};

// A loop: the pairs it goes through, in order. Pair i's return feeds pair i+1's send, and the
// last pair's return feeds the first pair's send; one pair is a return in its own send.
struct Loop {
    std::vector<size_t> pairs;  // indexes into the pairs given to findLoops
    std::vector<double> db;     // db[i]: pair i's return in the next pair's send
};

// Every loop through up to 'maxLength' pairs whose faders are all up, each once, shortest first.
std::vector<Loop> findLoops(const std::vector<FxPair>& pairs, const Levels& levels, size_t maxLength = 4);

// "Feedback loop: the Sea Legs return is at +6.0 dB in its own send, the Sea Legs submix."
std::string describe(const Loop& loop, const std::vector<FxPair>& pairs);
// A key that is the same for the same loop at any levels, for warning about each loop once.
std::string loopKey(const Loop& loop, const std::vector<FxPair>& pairs);

// The report of a feedback check, as plain text that reads well in order. 'unchecked' lists the
// sends that could not be checked (their submix is not known).
std::string report(const std::vector<FxPair>& pairs, const Levels& levels, const std::vector<std::string>& unchecked);
// One sentence for the screen reader: "No feedback loops" or "2 feedback loops found".
std::string summary(const std::vector<FxPair>& pairs, const Levels& levels);

}  // namespace rme::feedback
