// Runs a voice command against TotalMix FX's paged OSC interface.
//
// TotalMix FX only works on one page at a time, so a command is a short script: switch row,
// select the channel, switch to page 2 (one channel's fader, pan, mute and FX send), wait for
// TotalMix to send that page, set the value, and finally go back to the page the user was on.
// Snapshots, reverb / echo on-off and undo / redo use page 3 the same way.
//
// Like Link, time comes from the caller: feed every received message to onReceive() and call
// tick() regularly (e.g. every 20 ms). tick() reports when the command has finished.
#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "ClipCheck.h"
#include "FeedbackCheck.h"
#include "Osc.h"
#include "VoiceCommand.h"

namespace rme::voice {

// Where the channel of a channel command is.
struct ChannelTarget {
    Bus bus = Bus::Input;
    // true: 'index' is the strip offset (0-based) in the bank shown on page 1;
    // false: 'index' is the channel number - 1 (TotalMix's /setBankStart numbering).
    bool inBank = false;
    int index = 0;
};

class CommandSequencer {
public:
    using SendFn = std::function<void(const OscMessage&)>;

    static constexpr int64_t kReplyMs = 1500;     // a page must arrive within this
    static constexpr int64_t kSettleMs = 150;     // let the rest of a page arrive
    static constexpr int64_t kStepMs = 40;        // between related messages
    static constexpr int64_t kValueReplyMs = 600; // display string after a change
    static constexpr int64_t kScanReplyMs = 700;  // one channel during a name scan
    static constexpr int kMaxSearchSteps = 8;     // FX send dB search

    explicit CommandSequencer(SendFn send) : send_(std::move(send)) {}

    // Starts 'c' (not StopListening, which the caller handles). 'where' is required for channel
    // actions. 'userPage' (1..4) is restored at the end. Returns false with 'error' if busy.
    bool start(const Command& c, const std::optional<ChannelTarget>& where, int userPage, int64_t nowMs,
               std::string& error);
    // Visits every channel of every row on page 2 to learn the channel names.
    bool startNameScan(int userPage, int64_t nowMs, std::string& error);
    // Selects each submix in turn (/setSubmix 0, 1, ...) to learn the submix names that TotalMix
    // FX sends back, then selects the submix that was shown before.
    bool startSubmixScan(int userPage, int64_t nowMs, std::string& error);
    // Listens to the level meters of every channel on every row, one bank at a time for
    // 'listenMs' each, to find channels that make noise while nothing is playing. It only uses
    // the row and bank buttons, which stop at the ends of a row, and puts row, bank and page back.
    bool startNoiseScan(int userPage, int64_t listenMs, int64_t nowMs, std::string& error);

    static constexpr double kSilentDb = -1e9;  // a level meter showing minus infinity
    struct NoiseReading {
        Bus bus = Bus::Input;
        std::string name;
        bool heard = false;         // level meter data arrived for the channel
        bool hasDb = false;         // TotalMix FX sent the level as text in dB
        double peakDb = kSilentDb;  // the highest level seen in dB, left or right
        float meterPeak = -1.0f;    // the highest meter number seen, 0 to 1; -1 if none came
    };
    // The channels the last noise scan listened to, in row and strip order.
    const std::vector<NoiseReading>& noiseReadings() const { return noise_; }
    // Counts up each time a noise scan finishes.
    uint64_t noiseVersion() const { return noiseVersion_; }

    // Listens like the noise scan, but keeps each channel's level meter numbers and counts how often
    // they reach the top (clip::kTopOfMeter). Then, for every output that clipped and whose submix was
    // learned, selects that submix and reads the faders of the Inputs and Playbacks rows, to say what
    // the output's level is made of. Submix, row, bank and page are put back; nothing in the mix changes.
    bool startClipScan(int userPage, int64_t listenMs, int64_t nowMs, std::string& error);
    // The channels the last clipping check listened to, in row and strip order.
    const std::vector<clip::Reading>& clipReadings() const { return clip_; }
    // The channels turned up in each clipping output's submix, by output name.
    const clip::Sources& clipSources() const { return clipSources_; }
    // Counts up each time a clipping check finishes.
    uint64_t clipVersion() const { return clipVersion_; }

    // The distortion test. In the submix shown, turns the Inputs strips named in 'returns' (effect
    // returns) down step by step as clip::distortionPlan() says, 'stepMs' each, and gives "Step 1",
    // "Step 2" ... through takeNotice() once each step's faders are set. Every fader is read before
    // the first change and put back at the end, and also when the test is cancelled. Fails before
    // changing anything if a return is not on the Inputs row or its fader cannot be read.
    bool startDistortionTest(const std::vector<std::string>& returns, int64_t stepMs, int userPage, int64_t nowMs,
                             std::string& error);
    bool distortionTestRunning() const { return active_ && distRunning_; }
    const std::vector<clip::Step>& distortionPlan() const { return distPlan_; }
    const std::vector<std::string>& distortionReturns() const { return distReturns_; }
    // The submix the last test changed faders in.
    const std::string& distortionSubmix() const { return distSubmix_; }
    // Counts up each time a test runs through all its steps (not when cancelled).
    uint64_t distortionVersion() const { return distVersion_; }

    void onReceive(const OscMessage& m);

    struct Finished {
        bool ok = false;
        std::string text;  // spoken result: "AN 3 volume -10.0 dB", "No reply from TotalMix FX"
    };
    std::optional<Finished> tick(int64_t nowMs);

    bool busy() const { return active_; }
    // Stops the command. A distortion test does not stop at once: it puts its faders back first,
    // then finishes. 'userPageAfter' (1..4), if given, is the page to leave TotalMix FX on.
    void cancel(int userPageAfter = 0);

    // Names learned while selecting channels by number and during name scans.
    std::vector<NamedChannel> learnedNames() const;
    void setLearnedNames(const std::vector<NamedChannel>& names);
    // A channel was renamed: 'name' replaces the one learned for it. An empty name (TotalMix's
    // default, which is not known here) forgets the channel until it is learned again.
    void renameLearned(Bus bus, int number, const std::string& name);
    // Counts up each time learnedNames() changes.
    uint64_t namesVersion() const { return namesVersion_; }

    // Submixes learned by startSubmixScan(), in TotalMix's order. 'index' is the /setSubmix value.
    struct Submix {
        int index = 0;
        std::string name;
    };
    const std::vector<Submix>& submixes() const { return submixes_; }

    // Selects each of 'sends' in turn and reads the Inputs row's faders, one bank at a time, for
    // the feedback check. Only submixes learned by a submix scan are selected (others are
    // skipped), and only the row and bank buttons move the view; submix, row, bank and page are
    // put back. Nothing in the mix is changed.
    bool startFeedbackScan(const std::vector<Submix>& sends, int userPage, int64_t nowMs, std::string& error);
    // The levels the last feedback scan read: (submix, Inputs strip) -> dB.
    const feedback::Levels& feedbackLevels() const { return fbLevels_; }
    // The sends the last feedback scan could not select (not among the submixes learned).
    const std::vector<std::string>& feedbackSkipped() const { return fbSkipped_; }
    // Counts up each time a feedback scan finishes.
    uint64_t feedbackVersion() const { return fbVersion_; }

    // Copies a mix: gives every input and playback the volume and pan in submix 'to' that it has in
    // 'from'. Both must be among submixes(). Both mixes are read before anything changes. Before each
    // bank is changed, TotalMix FX must still show 'to' and the same channels. If it does not, or the copy is
    // cancelled, the old mix is put back. At the end the copy is read back and compared. The output's own
    // volume, and mute and solo, which are the same in every submix, are left alone.
    bool startSubmixCopy(const Submix& from, const Submix& to, int userPage, int64_t nowMs, std::string& error);
    // Puts back the mix the last copy replaced. It is kept until then, or until another copy.
    bool startSubmixUndo(int userPage, int64_t nowMs, std::string& error);
    bool canUndoCopy() const { return !cpUndoTo_.name.empty(); }
    const std::string& undoCopyName() const { return cpUndoTo_.name; }
    // True while faders are being changed or put back: cancel() then takes a while.
    bool copyChangingMix() const { return active_ && cpPhase_ != CopyPhase::Reading; }

    // Counts up each time submixes() changes.
    uint64_t submixesVersion() const { return submixesVersion_; }

    // What a submix scan learns: the submixes and each row's strips. Saved by the app, so that the
    // scan, which takes a minute or more, need not run at every start.
    struct Layout {
        std::vector<Submix> submixes;
        std::vector<std::string> rowStrips[3];  // Inputs, Playbacks, Outputs
        std::string rowLast[3];                 // each row's last strip
    };
    Layout layout() const;
    // Uses a saved layout if it fits what TotalMix FX shows: the submix shown and every strip of
    // the bank shown are in it, and no submix number is past the outputs. Otherwise it scans as
    // startSubmixScan() does, and takeNotice() says so.
    bool startLayoutCheck(const Layout& saved, int userPage, int64_t nowMs, std::string& error);
    // Something to say while a command carries on, or empty. Reading it clears it.
    std::string takeNotice();
    // A channel was renamed in the app: the layout learned uses the new name. An empty name
    // (TotalMix's default, not known here) changes nothing.
    void renameInLayout(Bus bus, const std::string& oldName, const std::string& newName);

    // The highest channel number known to exist on a row: the last channel once a name scan
    // has reached it ('exact'), otherwise the number of strips (a stereo strip uses two
    // numbers, so there are at least that many). 0 until a scan has paged through the row.
    // Higher numbers must not be sent: they can crash TotalMix FX.
    int channelLimit(Bus bus, bool* exact = nullptr) const;

private:
    struct Op {
        enum class Type { Send, Wait, Expect, Run } type = Type::Send;
        OscMessage msg;          // Send
        int64_t ms = 0;          // Wait / Expect timeout
        std::string address;     // Expect: exact address, or empty for any message of 'page'
        int page = 0;            // Expect
        bool optional = false;   // Expect: carry on after the timeout
        std::string failText;    // Expect
        std::function<void()> fn;  // Run
        // Running state.
        bool started = false;
        int64_t deadline = 0;
        uint64_t since = 0;
    };
    struct Rx {
        uint64_t seq = 0;
        bool hasNumber = false;
        float number = 0.0f;
        std::string text;
    };

    void begin(int userPage);
    void push(Op op);
    void sendOp(OscMessage m);
    void sendFloat(const std::string& address, float v);
    void wait(int64_t ms);
    void expect(const std::string& address, int64_t ms, const std::string& failText, bool optional = false);
    void expectPage(int page, int64_t ms, const std::string& failText);
    void run(std::function<void()> fn);
    // Makes TotalMix FX switch to 'page' and send all of it.
    void goToPage(int page);
    void restorePage(int tmPage);
    void fail(const std::string& text);

    // Received since the command started ('since' = sequence number to compare against).
    const Rx* received(const std::string& address, uint64_t since = 0) const;

    void channelCommand(const Command& c, const ChannelTarget& where);
    void channelAction(const Command& c, const ChannelTarget& where);
    void fxSendSearch(double targetDb, double lo, double hi, double guess, int step);
    void pageThreeCommand(const Command& c);
    void scanBus(int bus);
    void scanChannel(int bus, int index, int repeats, std::string previous);
    void scanSubmixes();
    bool layoutFits(const Layout& l) const;
    void scanSubmix(int index, int repeats, std::string previous);
    void finishSubmixScan();
    std::vector<std::string> currentBank() const;
    // The bank shown before pressing a bank button, to tell whether it moved.
    struct BankMark {
        uint64_t seq = 0;
        std::vector<std::string> names;
    };
    BankMark bankMark() const;
    bool bankChangedSince(const BankMark& mark) const;
    void refreshBank(std::function<void(const std::vector<std::string>&)> then);
    bool startScan(int userPage, std::string& error);
    void recordOriginal(std::function<void()> then);
    void pageRow(int bus, std::function<void()> then);
    void pageRows(int bus, std::function<void()> then);
    void firstBank(int bus, int presses, std::function<void()> then);
    void nextBank(int bus, int presses, std::function<void()> then);
    void restoreRowAndBank(std::function<void()> then);
    void moveBankBack(int steps, std::function<void()> then);
    bool isLastOutput(const std::string& label) const;
    void findOriginalSubmix(size_t candidate);
    void completeSubmixScan(bool restored);
    void noiseRow(int bus);
    void noiseFirstBank(int bus, int presses);
    void noiseBank(int bus, int presses);
    void recordNoise(int bus);

    void learn(Bus bus, int number, const std::string& name);

    SendFn send_;
    std::deque<Op> ops_;
    std::vector<Op> inserted_;  // ops added while one runs; they go first, in order
    bool inRun_ = false;
    bool active_ = false;
    bool failed_ = false;
    std::string result_;
    int userPage_ = 1;
    // The page TotalMix FX is on: while building a script, the page it will be on when the
    // script reaches this point is not tracked; this is updated as page messages are sent.
    int tmPage_ = 0;
    uint64_t seq_ = 0;
    uint64_t startSeq_ = 0;
    std::map<std::string, Rx> rx_;
    std::map<int, uint64_t> pageSeq_;  // latest message per page

    std::map<std::pair<int, int>, std::string> learned_;  // (bus, number) -> name
    uint64_t namesVersion_ = 0;
    int scanCount_[3] = {};

    std::vector<Submix> submixes_;
    std::vector<Submix> scanned_;   // collected during a submix scan
    std::vector<int> silent_;       // /setSubmix values that got no answer during the scan
    std::string originalSubmix_;    // the submix shown when the scan started
    int originalRow_ = -1;          // the row shown then (0 Inputs, 1 Playbacks, 2 Outputs)
    std::string originalFirst_;     // the first strip of the bank shown then
    // Per row (0 Inputs, 1 Playbacks, 2 Outputs), learned by paging through it.
    std::set<std::string> rowStrips_[3];  // the strip names
    std::string rowLast_[3];              // the last strip
    std::string notice_;                  // takeNotice()
    int lastChannel_[3] = {};             // its channel number, once a name scan has reached it
    uint64_t submixesVersion_ = 0;

    // Feedback scan.
    void fbSubmix(size_t i);
    void fbFirstBank(size_t i, int presses);
    void fbBank(size_t i, int presses);
    void recordFeedback(size_t i);
    void finishFeedbackScan();
    std::vector<Submix> fbSends_;
    std::vector<std::string> fbSkipped_;
    feedback::Levels fbScanned_, fbLevels_;
    uint64_t fbVersion_ = 0;

    // Bank walking for the clipping check and the distortion test: to the first bank of the row
    // shown, then each bank in turn ('visit' gets the bank's index, 0 first); TotalMix's own buttons
    // stop at the ends of the row.
    void toFirstBank(int presses, std::function<void()> then);
    void eachBank(int index, std::function<void(int)> visit, std::function<void()> then);

    // Clipping check (shares the noise scan's walk through the rows).
    enum class MeterScan { Noise, Clip };
    MeterScan meterScan_ = MeterScan::Noise;
    void recordClip(int bus);
    void readClipSources();
    void clipSubmix(size_t i);
    void clipRow(size_t i, int bus);
    void recordSources(size_t i, int bus);
    void finishClipScan();
    std::map<std::string, float> clipPeaks_;  // "/1/level3Left" -> highest value while listening
    std::map<std::string, int> clipCounts_;   // ... -> times it reached the top
    std::set<std::string> clipAtTop_;         // meters at the top now
    std::vector<clip::Reading> clip_, clipScanned_;
    clip::Sources clipSources_, clipSourcesScanned_;
    std::vector<std::pair<std::string, Submix>> clipOutputs_;  // clipped outputs and their submixes
    uint64_t clipVersion_ = 0;

    // Submix copy.
    struct MixStrip {
        std::string name;
        float volume = 0.0f;
        bool hasPan = false;
        float pan = 0.5f;
    };
    using MixRow = std::vector<std::vector<MixStrip>>;  // by bank, as the bank buttons show them
    struct Mix {
        MixRow rows[2];  // Inputs, Playbacks
    };
    enum class CopyPhase { Reading, Writing, Restoring };
    // Returns what went wrong, or an empty text.
    using CopyVisit = std::function<std::string(int row, size_t bank, const std::vector<MixStrip>& shown)>;
    void cpBegin();
    void cpWalk(const CopyVisit& visit, std::function<void()> then);  // every bank of both rows in the submix cpTo_
    void cpWalkIn(const Submix& s, const CopyVisit& visit, std::function<void()> then);
    void cpRow(const Submix& s, int row, const CopyVisit& visit, std::function<void()> then);
    void cpBank(const Submix& s, int row, size_t bank, uint64_t mark, const CopyVisit& visit,
                std::function<void()> then);
    static CopyVisit cpRecord(Mix& into);
    CopyVisit cpWrite(const Mix& from);
    void cpWriteStrip(const std::vector<MixStrip>& want, const std::vector<MixStrip>& shown, size_t k);
    void cpReadTarget();
    void cpProblem(const std::string& what);
    void cpRestore(const std::string& why, bool problem);
    void cpFinish(const std::string& text, bool ok);
    Submix cpFrom_, cpTo_, cpUndoTo_;
    Mix cpSource_, cpBefore_, cpAfter_, cpUndo_;
    CopyPhase cpPhase_ = CopyPhase::Reading;
    bool cpUndoing_ = false;

    // Distortion test.
    struct DistStrip {
        std::string name;
        int bank = -1;  // bank index on the Inputs row, 0 first
        int strip = 0;  // 1..8 in that bank
        float original = 0.0f;
        float now = 0.0f;
    };
    void distFind(int presses);
    void distReady();
    void distStep(size_t k);
    // Sets each return to its value in 'down' (0) or its original, moving bank by bank.
    void distApply(const std::vector<std::string>& down, size_t i, std::function<void()> then);
    void distGoTo(int bank, std::function<void()> then);
    void distRestore();
    std::vector<DistStrip> dist_;
    std::vector<clip::Step> distPlan_;
    std::vector<std::string> distReturns_;
    std::string distSubmix_;
    int64_t distStepMs_ = 15000;
    int distBank_ = 0;      // the bank index shown
    int distLastBank_ = 0;  // the last bank's index (it can overlap the one before)
    bool distRunning_ = false;
    bool distChanged_ = false;    // a fader has been changed: put them back if the test stops
    bool distRestoring_ = false;
    uint64_t distVersion_ = 0;

    // Noise scan.
    int64_t noiseListenMs_ = 2000;
    bool noiseListening_ = false;
    std::map<std::string, double> noisePeaks_;  // "/1/level3LeftVal" -> highest dB while listening
    std::vector<NoiseReading> noise_;           // the last finished scan
    std::vector<NoiseReading> noiseScanned_;    // collected during a scan
    uint64_t noiseVersion_ = 0;
};

// The dB value of a level meter display string; kSilentDb for minus infinity, nothing if it is
// not a level.
std::optional<double> parseLevelDb(const std::string& text);

// The noise scan's report as plain text that reads well in order: the channels louder than
// 'thresholdDb', loudest first; the channels without level data; then every channel.
std::string noiseReport(const std::vector<CommandSequencer::NoiseReading>& readings, int thresholdDb);
// One sentence for the screen reader: "2 channels louder than -80 dB. Loudest: Input AN 3, -61.5 dB".
std::string noiseSummary(const std::vector<CommandSequencer::NoiseReading>& readings, int thresholdDb);

// The dB value of a TotalMix FX display string ("-12.3", "+0.0 dB", "-oo"); nothing if not a
// number. Minus infinity comes back as kFaderMinDb.
std::optional<double> parseDisplayDb(const std::string& text);

}  // namespace rme::voice
