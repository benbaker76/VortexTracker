#include "midi/MidiService.h"

#include <RtMidi.h>

#include <algorithm>

namespace midi {

namespace {

template <class Port>
std::vector<std::string> portNames(Port& port)
{
    std::vector<std::string> names;
    const unsigned count = port.getPortCount();
    for (unsigned i = 0; i < count; i++)
        names.push_back(port.getPortName(i));
    return names;
}

template <class Port>
int findPort(Port& port, const std::string& name)
{
    const unsigned count = port.getPortCount();
    for (unsigned i = 0; i < count; i++)
        if (port.getPortName(i) == name)
            return static_cast<int>(i);
    return -1;
}

} // namespace

MidiService::MidiService()
{
    try {
        in_ = std::make_unique<RtMidiIn>(RtMidi::UNSPECIFIED, "Vortex Tracker");
        // sysex in (patch dumps from the synth), timing and sensing dropped
        in_->ignoreTypes(false, true, true);
    } catch (const RtMidiError& e) {
        lastError_ = e.getMessage();
    }
    try {
        out_ = std::make_unique<RtMidiOut>(RtMidi::UNSPECIFIED, "Vortex Tracker");
    } catch (const RtMidiError& e) {
        lastError_ = e.getMessage();
    }
}

MidiService::~MidiService()
{
    CloseInput();
    AllNotesOff();
    CloseOutput();
}

std::vector<std::string> MidiService::InputNames() { return in_ ? portNames(*in_) : std::vector<std::string>{}; }
std::vector<std::string> MidiService::OutputNames() { return out_ ? portNames(*out_) : std::vector<std::string>{}; }

bool MidiService::InputOpen() const { return in_ && in_->isPortOpen(); }
bool MidiService::OutputOpen() const { return out_ && out_->isPortOpen(); }

bool MidiService::OpenInput(const std::string& name)
{
    CloseInput();
    if (!in_ || name.empty())
        return false;
    const int port = findPort(*in_, name);
    if (port < 0) {
        lastError_ = "No MIDI input called " + name;
        return false;
    }
    try {
        in_->setCallback(&MidiService::inputCallback, this);
        in_->openPort(static_cast<unsigned>(port), "Vortex Tracker In");
    } catch (const RtMidiError& e) {
        lastError_ = e.getMessage();
        return false;
    }
    return true;
}

bool MidiService::OpenOutput(const std::string& name)
{
    CloseOutput();
    if (!out_ || name.empty())
        return false;
    const int port = findPort(*out_, name);
    if (port < 0) {
        lastError_ = "No MIDI output called " + name;
        return false;
    }
    try {
        std::lock_guard lock(outMutex_);
        out_->openPort(static_cast<unsigned>(port), "Vortex Tracker Out");
    } catch (const RtMidiError& e) {
        lastError_ = e.getMessage();
        return false;
    }
    return true;
}

void MidiService::CloseInput()
{
    if (in_ && in_->isPortOpen()) {
        in_->closePort();
        in_->cancelCallback();
    }
}

void MidiService::CloseOutput()
{
    std::lock_guard lock(outMutex_);
    if (out_ && out_->isPortOpen())
        out_->closePort();
}

void MidiService::inputCallback(double timestamp, std::vector<unsigned char>* message, void* user)
{
    auto* self = static_cast<MidiService*>(user);
    if (!message || message->empty())
        return;
    Message m;
    m.timestamp = timestamp;
    m.bytes.assign(message->begin(), message->end());
    std::lock_guard lock(self->queueMutex_);
    self->queue_.push_back(std::move(m));
}

void MidiService::Poll(const std::function<void(const Message&)>& handler)
{
    std::deque<Message> pending;
    {
        std::lock_guard lock(queueMutex_);
        pending.swap(queue_);
    }
    for (const Message& m : pending)
        handler(m);
}

void MidiService::Send(const uint8_t* bytes, size_t count)
{
    std::lock_guard lock(outMutex_);
    if (!out_ || !out_->isPortOpen())
        return;
    try {
        out_->sendMessage(bytes, count);
    } catch (const RtMidiError& e) {
        lastError_ = e.getMessage();
    }
}

void MidiService::NoteOn(int channel, int note, int velocity)
{
    const uint8_t m[3] = {static_cast<uint8_t>(0x90 | (channel & 0x0F)), static_cast<uint8_t>(note & 0x7F),
                          static_cast<uint8_t>(velocity & 0x7F)};
    Send(m, 3);
}

void MidiService::NoteOff(int channel, int note, int velocity)
{
    const uint8_t m[3] = {static_cast<uint8_t>(0x80 | (channel & 0x0F)), static_cast<uint8_t>(note & 0x7F),
                          static_cast<uint8_t>(velocity & 0x7F)};
    Send(m, 3);
}

void MidiService::ControlChange(int channel, int controller, int value)
{
    const uint8_t m[3] = {static_cast<uint8_t>(0xB0 | (channel & 0x0F)), static_cast<uint8_t>(controller & 0x7F),
                          static_cast<uint8_t>(std::clamp(value, 0, 127))};
    Send(m, 3);
}

void MidiService::ProgramChange(int channel, int program)
{
    const uint8_t m[2] = {static_cast<uint8_t>(0xC0 | (channel & 0x0F)), static_cast<uint8_t>(program & 0x7F)};
    Send(m, 2);
}

void MidiService::PitchBend(int channel, int value14)
{
    value14 = std::clamp(value14, 0, 16383);
    const uint8_t m[3] = {static_cast<uint8_t>(0xE0 | (channel & 0x0F)), static_cast<uint8_t>(value14 & 0x7F),
                          static_cast<uint8_t>((value14 >> 7) & 0x7F)};
    Send(m, 3);
}

void MidiService::AllNotesOff()
{
    for (int ch = 0; ch < 16; ch++)
        ControlChange(ch, 123, 0);
}

} // namespace midi
