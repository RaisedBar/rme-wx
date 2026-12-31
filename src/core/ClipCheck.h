// Finds clipping, and where it comes from, from TotalMix FX's level meters; and the distortion test,
// which takes effect returns out of the mix in turn so that the user can hear which one distorts.
//
// TotalMix FX sends each level meter as a number from 0 to 1 ("/1/level3Left") with no display
// string, and sends 1.0 when the channel reaches full scale (measured on a Fireface UFX+, 11 December
// 2026: an output driven into clipping read exactly 1.0, in steps of about 0.024 below it). The scale
// in dB is not documented, so readings are given as a percentage of the meter, never in dB.
//
// A meter at the top shows clipping inside TotalMix FX: at an input's converter, in a playback from
// the computer, or in a submix that adds up to too much. Distortion made inside an external effect
// does not reach the top of any meter; the distortion test is for that.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "FeedbackCheck.h"
#include "Osc.h"
#include "VoiceCommand.h"

namespace rme::clip {

constexpr float kTopOfMeter = 0.999f;  // a meter value at or above this is clipping

// One channel's level meter during a clipping check.
struct Reading {
    voice::Bus bus = voice::Bus::Input;
    std::string name;
    bool heard = false;  // level meter data arrived for the channel
    float peak = 0.0f;   // the highest meter value, left or right, 0..1
    int clips = 0;       // how many times a meter reached the top
    std::optional<double> faderDb;  // Outputs: the output's own fader
};

// A channel turned up in a submix: one of the things an output's level is made of.
struct Source {
    voice::Bus bus = voice::Bus::Input;  // Input or Playback
    std::string name;
    double db = 0.0;  // its fader in the submix
};
// The channels turned up in each clipping output's submix: output name -> sources.
using Sources = std::map<std::string, std::vector<Source>>;

// "69%" for 0.69.
std::string percent(float meter);

// One sentence for the screen reader: "Clipping on 2 channels: Output 3rd Wave, Input AN 1" or
// "Nothing clipped. Loudest: Output 3rd Wave, 76% of the meter".
std::string summary(const std::vector<Reading>& readings);

// The report as plain text that reads well in order: each clipping channel and where its level comes
// from, effects that come back louder than they go out, then every channel, loudest first.
std::string report(const std::vector<Reading>& readings, const Sources& sources,
                   const std::vector<feedback::FxPair>& pairs);

// Watches the level meters TotalMix FX sends for the bank shown (page 1) or the channel shown on
// Channel Settings (page 2), and says when one reaches the top: "Clipping on Output 3rd Wave".
// Each channel is said at most once every kRepeatMs. Meters are ignored for kSettleMs after the
// row, bank or channel changes, because the new names and the old meters can arrive in any order.
class LiveWatch {
public:
    static constexpr int64_t kRepeatMs = 10000;
    static constexpr int64_t kSettleMs = 500;

    void onReceive(const OscMessage& m, int64_t nowMs);
    // What to say, or empty. Reading it clears it.
    std::string take();

private:
    void moved(int64_t nowMs) { movedAt_ = nowMs; }
    std::string label(int strip) const;  // strip 0 is page 2's channel

    int row_ = -1;   // page 1: 0 Inputs, 1 Playbacks, 2 Outputs
    int row2_ = -1;  // page 2
    std::map<int, std::string> names_;  // page 1 strip 1.. -> name; 0 -> page 2's channel
    int64_t movedAt_ = 0;
    std::map<std::string, int64_t> saidAt_;  // label -> when it was last said
    std::vector<std::string> pending_;
};

// ---- Distortion test ----------------------------------------------------------------------------
//
// The user plays continuously while the test turns effect returns down in the submix they listen
// to, one step at a time, and says only the step number. Afterwards the user marks the steps where
// the distortion stopped, and diagnose() says which effect it points to.

struct Step {
    std::vector<std::string> down;  // the returns turned down in this step; empty: everything on
};

// Everything on; every return down (only the dry sound); each return down on its own; everything on
// again. With one return: everything on, it down, everything on.
std::vector<Step> distortionPlan(const std::vector<std::string>& returns);

// "Everything on", "Every return down: only the dry sound", "Sea Legs return down".
std::string describeStep(const Step& step, size_t returnCount);

// What the steps marked clean (the distortion stopped or was much less) point to, as plain text:
// the step list with the user's marks, then the finding and what to do about it.
std::string diagnose(const std::vector<std::string>& returns, const std::vector<Step>& plan,
                     const std::vector<bool>& clean);
// The first sentence of the finding, for the screen reader.
std::string diagnosisSummary(const std::vector<std::string>& returns, const std::vector<Step>& plan,
                             const std::vector<bool>& clean);

}  // namespace rme::clip
