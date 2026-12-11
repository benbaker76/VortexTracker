// The real ports behind hw::HardwareOut: a serial port of its own for the
// register stream, the app's MidiService output for notes.
#pragma once

#include "midi/HardwareOut.h"
#include "serial/SerialPort.h"

namespace midi {
class MidiService;
}

namespace hw {

class DeviceTransport : public Transport {
public:
    // `midi` may be null (no MIDI on this platform/build).
    explicit DeviceTransport(midi::MidiService* midi) : midi_(midi) {}

    bool OpenSerial(const std::string& name, int baud, std::string& error) override;
    void CloseSerial() override;
    bool WriteSerial(const uint8_t* data, size_t size) override;
    bool OpenMidi(const std::string& name, std::string& error) override;
    void CloseMidi() override;
    void SendMidi(const uint8_t* data, size_t size) override;

private:
    serial::SerialPort serial_;
    midi::MidiService* midi_;
    bool midiOpenedByUs_ = false;
};

} // namespace hw
