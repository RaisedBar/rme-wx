// Channel names in TotalMix FX workspace files.
//
// TotalMix FX cannot rename a channel over OSC (it ignores names sent to /2/trackname), but its
// workspace files (.tmws), snapshots (.tmss) and its state file are text, with one entry per
// mono channel in the device's Inputs, Playbacks and Outputs sections:
//
//     <Playbacks>
//         ...
//         <val e="Name 70" v="MA 41/42"/>     (channel number 71; v="" = TotalMix's default name)
//
// The number after "Name" is the channel number - 1, the same numbering as /setBankStart. A
// stereo channel keeps its name on its left (first) channel. A workspace file holds several
// top-level elements, so it is not well-formed XML: these functions edit it as text and change
// nothing but the one value.
//
// A Quick Workspace (TotalMix FX's slots 1 to 30, loaded over OSC with /loadQuickWorkspace) is
// kept in TotalMix FX's settings folder as preset<slot>.tmws; the slot names are in
// rme.totalmix.preferences.xml as <val e="PresetName<slot>" v="..."/>.
#pragma once

#include <string>
#include <vector>

namespace rme::workspace {

constexpr int kMaxQuickWorkspace = 30;
// TotalMix FX's longest channel name.
constexpr size_t kMaxNameLength = 11;

// The section of a row: 0 Inputs, 1 Playbacks, 2 Outputs.
const char* sectionName(int row);

// What is wrong with 'name' as a channel name (empty if it can be used). An empty name gives the
// channel TotalMix FX's default name back.
std::string checkName(const std::string& name);

// The name stored for channel 'index' (channel number - 1) of 'row'; empty = the default name.
// Returns false with 'error' if the file has no such entry.
bool readChannelName(const std::string& doc, int row, int index, std::string& name, std::string& error);
// Changes that name in 'doc'. 'name' must pass checkName(). Returns false with 'error' (and
// leaves 'doc' unchanged) if the entry cannot be found exactly once.
bool setChannelName(std::string& doc, int row, int index, const std::string& name, std::string& error);

// Mirrors: an output that follows another output's submix. In Outputs, the "Mirror To NN" entries of
// the following output (both, if it is stereo) hold the followed output's index + 2 as their first
// value; 0 is no mirror. TotalMix FX also copies the mix when a mirror is set, so setMirror does too:
// in Mixer, the entries "Slider DD SS", "Pan DD SS" and "Group Flags DD SS" of output DD - 2, for every
// source SS (inputs, then playbacks). The next SS is the output's own volume, which stays.
// A stereo output uses the entries of its first channel.
// Every entry has nine values: the current mix, then the eight snapshots. Only the first changes.
//
// The index of the output that 'output' follows, or -1 for none. False with 'error' if not found.
bool readMirror(const std::string& doc, int output, int& source, std::string& error);
// Makes 'to' follow 'from'. Returns false with 'error' and leaves 'doc' unchanged if it cannot.
bool setMirror(std::string& doc, int from, int to, std::string& error);
// Ends it; the output keeps its mix.
bool removeMirror(std::string& doc, int output, std::string& error);

// The Quick Workspace file of 'slot' (1..30), e.g. "preset1.tmws".
std::string quickWorkspaceFile(int slot);
// Slot names from rme.totalmix.preferences.xml: element [slot - 1] for slots 1..30, empty where
// the slot has no name.
std::vector<std::string> quickWorkspaceNames(const std::string& prefs);

}  // namespace rme::workspace
