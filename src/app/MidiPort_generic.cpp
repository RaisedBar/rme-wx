// Control surfaces are only available on Windows so far.
#include "MidiPort.h"

struct MidiPort::Impl {
    std::string empty;
};

MidiPort::MidiPort() : impl_(std::make_unique<Impl>()) {}
MidiPort::~MidiPort() = default;
bool MidiPort::available() { return false; }
std::vector<std::string> MidiPort::inputs() { return {}; }
std::vector<std::string> MidiPort::outputs() { return {}; }

bool MidiPort::open(const std::string&, const std::string&, std::string& error) {
    error = "Control surfaces are only available on Windows so far.";
    return false;
}

void MidiPort::close() {}
bool MidiPort::isOpen() const { return false; }
const std::string& MidiPort::inputName() const { return impl_->empty; }
const std::string& MidiPort::outputName() const { return impl_->empty; }
std::vector<std::vector<uint8_t>> MidiPort::take() { return {}; }
bool MidiPort::send(const std::vector<uint8_t>&) { return false; }
