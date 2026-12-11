// A MIDI input and output pair for a control surface.
//
// Windows: the Windows multimedia MIDI API (WinMM). It works with USB surfaces (Mackie Control
// Universal, Behringer X-Touch) and with virtual ports such as loopMIDI. Without Windows MIDI
// Services a WinMM port can be open in one program at a time, so a surface that TotalMix FX uses
// cannot be opened here; with it (seen on Windows 11 in December 2026) several programs can share
// an input.
// Messages arrive on a WinMM thread and wait in a queue until take() is called from the GUI
// timer, as the OSC socket is polled.
//
// Other platforms: not available yet (MidiPort_generic.cpp).
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class MidiPort {
public:
    MidiPort();
    ~MidiPort();
    MidiPort(const MidiPort&) = delete;
    MidiPort& operator=(const MidiPort&) = delete;

    static bool available();
    // Port names (UTF-8), in the system's order.
    static std::vector<std::string> inputs();
    static std::vector<std::string> outputs();

    // Opens both ports by name. An empty output name opens only the input. On failure, 'error'
    // says what went wrong and what to do, and nothing is left open.
    bool open(const std::string& input, const std::string& output, std::string& error);
    void close();
    bool isOpen() const;
    const std::string& inputName() const;
    const std::string& outputName() const;

    // Complete messages received since the last call. System exclusive input is dropped.
    std::vector<std::vector<uint8_t>> take();
    // Short messages and system exclusive. False if the output is not open or the send failed.
    bool send(const std::vector<uint8_t>& message);

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};
