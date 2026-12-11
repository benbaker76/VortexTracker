#include "midi/HardwareTransport.h"

#include "midi/MidiService.h"

namespace hw {

bool DeviceTransport::OpenSerial(const std::string& name, int baud, std::string& error)
{
    if (name.empty()) {
        error = "No serial port chosen";
        return false;
    }
    if (!serial_.Open(name, baud)) {
        error = serial_.LastError();
        return false;
    }
    return true;
}

void DeviceTransport::CloseSerial() { serial_.Close(); }

bool DeviceTransport::WriteSerial(const uint8_t* data, size_t size)
{
    // 17 bytes at a time; a device that stops reading costs 50 ms, not a hang
    return serial_.Write(data, size, 50);
}

bool DeviceTransport::OpenMidi(const std::string& name, std::string& error)
{
    if (!midi_) {
        error = "MIDI is not available";
        return false;
    }
    if (name.empty()) {
        error = "No MIDI output chosen";
        return false;
    }
    // MidiService has one output, shared with anything else that sends MIDI.
    if (!midi_->OpenOutput(name)) {
        error = midi_->LastError();
        return false;
    }
    midiOpenedByUs_ = true;
    return true;
}

void DeviceTransport::CloseMidi()
{
    if (midi_ && midiOpenedByUs_)
        midi_->CloseOutput();
    midiOpenedByUs_ = false;
}

void DeviceTransport::SendMidi(const uint8_t* data, size_t size)
{
    if (midi_)
        midi_->Send(data, size);
}

} // namespace hw
