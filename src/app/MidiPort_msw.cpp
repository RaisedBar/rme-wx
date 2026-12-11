#include "MidiPort.h"

#include <windows.h>
#include <mmsystem.h>

#include <deque>
#include <mutex>

namespace {

std::string utf8(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

size_t shortLength(uint8_t status) {
    if (status < 0x80) return 0;
    if (status < 0xF0) return (status & 0xE0) == 0xC0 ? 2 : 3;  // program change, channel pressure: 2
    switch (status) {
        case 0xF1: case 0xF3: return 2;
        case 0xF2: return 3;
        case 0xF0: case 0xF7: return 0;  // system exclusive comes as long data
        default: return 1;
    }
}

constexpr size_t kMaxQueued = 4096;  // if nobody takes them, drop the oldest

std::string inErrorText(MMRESULT r) {
    wchar_t buf[MAXERRORLENGTH] = {};
    midiInGetErrorTextW(r, buf, MAXERRORLENGTH);
    return utf8(buf);
}

std::string outErrorText(MMRESULT r) {
    wchar_t buf[MAXERRORLENGTH] = {};
    midiOutGetErrorTextW(r, buf, MAXERRORLENGTH);
    return utf8(buf);
}

const char* const kInUseHelp =
    " is in use by another program. If TotalMix FX uses it, open Options > Settings > MIDI in TotalMix FX and "
    "untick In Use for that remote, then choose the port again in TotalMix > Control Surfaces.";
const char* const kMissingHelp =
    " was not found. Check that the surface is connected and switched on, then choose its port in "
    "TotalMix > Control Surfaces.";

}  // namespace

struct MidiPort::Impl {
    HMIDIIN in = nullptr;
    HMIDIOUT out = nullptr;
    std::string inName, outName;
    std::mutex mutex;
    std::deque<std::vector<uint8_t>> queue;
    struct LongMessage {
        MIDIHDR header{};
        std::vector<char> data;
    };
    std::deque<std::unique_ptr<LongMessage>> sending;  // system exclusive the driver still has

    static void CALLBACK onInput(HMIDIIN, UINT msg, DWORD_PTR instance, DWORD_PTR p1, DWORD_PTR) {
        if (msg != MIM_DATA) return;
        auto* self = reinterpret_cast<Impl*>(instance);
        const uint8_t status = static_cast<uint8_t>(p1 & 0xFF);
        const size_t len = shortLength(status);
        if (len == 0) return;
        std::vector<uint8_t> m = {status, static_cast<uint8_t>((p1 >> 8) & 0x7F), static_cast<uint8_t>((p1 >> 16) & 0x7F)};
        m.resize(len);
        std::lock_guard<std::mutex> lock(self->mutex);
        if (self->queue.size() >= kMaxQueued) self->queue.pop_front();
        self->queue.push_back(std::move(m));
    }

    void releaseSent(bool all) {
        while (!sending.empty()) {
            LongMessage& m = *sending.front();
            if (!all && !(m.header.dwFlags & MHDR_DONE)) break;
            midiOutUnprepareHeader(out, &m.header, sizeof(MIDIHDR));
            sending.pop_front();
        }
    }
};

MidiPort::MidiPort() : impl_(std::make_unique<Impl>()) {}

MidiPort::~MidiPort() { close(); }

bool MidiPort::available() { return true; }

std::vector<std::string> MidiPort::inputs() {
    std::vector<std::string> out;
    const UINT n = midiInGetNumDevs();
    for (UINT i = 0; i < n; ++i) {
        MIDIINCAPSW caps{};
        if (midiInGetDevCapsW(i, &caps, sizeof caps) == MMSYSERR_NOERROR) out.push_back(utf8(caps.szPname));
    }
    return out;
}

std::vector<std::string> MidiPort::outputs() {
    std::vector<std::string> out;
    const UINT n = midiOutGetNumDevs();
    for (UINT i = 0; i < n; ++i) {
        MIDIOUTCAPSW caps{};
        if (midiOutGetDevCapsW(i, &caps, sizeof caps) == MMSYSERR_NOERROR) out.push_back(utf8(caps.szPname));
    }
    return out;
}

bool MidiPort::open(const std::string& input, const std::string& output, std::string& error) {
    close();
    error.clear();
    auto find = [](const std::vector<std::string>& names, const std::string& name) {
        for (size_t i = 0; i < names.size(); ++i)
            if (names[i] == name) return static_cast<int>(i);
        return -1;
    };
    if (input.empty()) {
        error = "No MIDI input is chosen for the control surface. Choose one in TotalMix > Control Surfaces.";
        return false;
    }
    const int inId = find(inputs(), input);
    if (inId < 0) {
        error = "The MIDI input \"" + input + "\"" + kMissingHelp;
        return false;
    }
    int outId = -1;
    if (!output.empty()) {
        outId = find(outputs(), output);
        if (outId < 0) {
            error = "The MIDI output \"" + output + "\"" + kMissingHelp;
            return false;
        }
    }
    MMRESULT r = midiInOpen(&impl_->in, static_cast<UINT>(inId), reinterpret_cast<DWORD_PTR>(&Impl::onInput),
                            reinterpret_cast<DWORD_PTR>(impl_.get()), CALLBACK_FUNCTION);
    if (r != MMSYSERR_NOERROR) {
        impl_->in = nullptr;
        error = "The MIDI input \"" + input + "\"" +
                (r == MMSYSERR_ALLOCATED ? std::string(kInUseHelp) : " could not be opened: " + inErrorText(r));
        return false;
    }
    if (outId >= 0) {
        r = midiOutOpen(&impl_->out, static_cast<UINT>(outId), 0, 0, CALLBACK_NULL);
        if (r != MMSYSERR_NOERROR) {
            impl_->out = nullptr;
            close();
            error = "The MIDI output \"" + output + "\"" +
                    (r == MMSYSERR_ALLOCATED ? std::string(kInUseHelp) : " could not be opened: " + outErrorText(r));
            return false;
        }
    }
    midiInStart(impl_->in);
    impl_->inName = input;
    impl_->outName = outId >= 0 ? output : std::string();
    return true;
}

void MidiPort::close() {
    if (impl_->in) {
        midiInStop(impl_->in);
        midiInReset(impl_->in);
        midiInClose(impl_->in);
        impl_->in = nullptr;
    }
    if (impl_->out) {
        midiOutReset(impl_->out);  // hands back any system exclusive still being sent
        impl_->releaseSent(true);
        midiOutClose(impl_->out);
        impl_->out = nullptr;
    }
    impl_->inName.clear();
    impl_->outName.clear();
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->queue.clear();
}

bool MidiPort::isOpen() const { return impl_->in != nullptr; }
const std::string& MidiPort::inputName() const { return impl_->inName; }
const std::string& MidiPort::outputName() const { return impl_->outName; }

std::vector<std::vector<uint8_t>> MidiPort::take() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    std::vector<std::vector<uint8_t>> out(std::make_move_iterator(impl_->queue.begin()),
                                          std::make_move_iterator(impl_->queue.end()));
    impl_->queue.clear();
    return out;
}

bool MidiPort::send(const std::vector<uint8_t>& m) {
    if (!impl_->out || m.empty()) return false;
    impl_->releaseSent(false);
    if (m[0] != 0xF0) {
        DWORD packed = 0;
        for (size_t i = 0; i < m.size() && i < 3; ++i) packed |= static_cast<DWORD>(m[i]) << (8 * i);
        return midiOutShortMsg(impl_->out, packed) == MMSYSERR_NOERROR;
    }
    auto lm = std::make_unique<Impl::LongMessage>();
    lm->data.assign(m.begin(), m.end());
    lm->header.lpData = lm->data.data();
    lm->header.dwBufferLength = static_cast<DWORD>(lm->data.size());
    if (midiOutPrepareHeader(impl_->out, &lm->header, sizeof(MIDIHDR)) != MMSYSERR_NOERROR) return false;
    if (midiOutLongMsg(impl_->out, &lm->header, sizeof(MIDIHDR)) != MMSYSERR_NOERROR) {
        midiOutUnprepareHeader(impl_->out, &lm->header, sizeof(MIDIHDR));
        return false;
    }
    impl_->sending.push_back(std::move(lm));
    return true;
}
