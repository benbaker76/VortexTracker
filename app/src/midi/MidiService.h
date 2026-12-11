// MIDI in and out through RtMidi: WinMM on Windows, CoreMIDI on macOS, ALSA
// on Linux, Web MIDI in the browser.
//
// Input arrives on RtMidi's thread and is queued; the UI thread drains it
// (Poll), so nothing in the editor runs on a MIDI thread. Output may be sent
// from any thread (the playback mapper runs on libvt's event worker).
#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace rt::midi {
class RtMidiIn;
class RtMidiOut;
} // namespace rt::midi

namespace midi {

struct Message {
    double timestamp = 0;  // seconds since the previous message (RtMidi's delta)
    std::vector<uint8_t> bytes;

    uint8_t Status() const { return bytes.empty() ? 0 : bytes[0]; }
    uint8_t Type() const { return Status() & 0xF0; }
    uint8_t Channel() const { return Status() & 0x0F; }
    uint8_t Data1() const { return bytes.size() > 1 ? bytes[1] : 0; }
    uint8_t Data2() const { return bytes.size() > 2 ? bytes[2] : 0; }
};

class MidiService {
public:
    MidiService();
    ~MidiService();

    std::vector<std::string> InputNames();
    std::vector<std::string> OutputNames();

    // Opens by name; an empty name closes. false (and a message in
    // LastError) if the port isn't there or won't open.
    bool OpenInput(const std::string& name);
    bool OpenOutput(const std::string& name);
    void CloseInput();
    void CloseOutput();
    bool InputOpen() const;
    bool OutputOpen() const;
    const std::string& LastError() const { return lastError_; }

    // Drains the queued input on the calling thread.
    void Poll(const std::function<void(const Message&)>& handler);

    void Send(const uint8_t* bytes, size_t count);
    void NoteOn(int channel, int note, int velocity);
    void NoteOff(int channel, int note, int velocity = 0);
    void ControlChange(int channel, int controller, int value);
    void ProgramChange(int channel, int program);
    void PitchBend(int channel, int value14);  // 0..16383, 8192 centre
    void AllNotesOff();

private:
    static void inputCallback(double timestamp, std::vector<unsigned char>* message, void* user);
    std::unique_ptr<rt::midi::RtMidiIn> in_;
    std::unique_ptr<rt::midi::RtMidiOut> out_;
    std::mutex queueMutex_;
    std::deque<Message> queue_;
    std::mutex outMutex_;
    std::string lastError_;
};

} // namespace midi
