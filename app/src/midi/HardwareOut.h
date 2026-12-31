// Hardware output: plays what the player plays on three real YM2149F, in
// one of two modes. The register stream suits both boards' serial players:
// the YM2149F Turbo Sound x3 (ATmega32u4, firmware YM2149F-TS-x3) and the
// YM2149F-Pi3 (RP2040), both with the chips at 2 MHz; the notes mode speaks
// the MIDI of the Pi3 (and of the TS-x3 maker's firmware it grew from).
//
// * Register stream (exact): every player interrupt, one 17-byte packet per
//   chip over the serial port (USB CDC), as the firmware's YMPlayerSerial
//   reads it:
//
//       [0]      chip 0..2
//       [1..14]  R0..R13 (the firmware masks each to its field width);
//                R13 = 0xFF when the player didn't write it this interrupt,
//                the YM file format's "shape unchanged", as writing R13
//                restarts the envelope (firmware before the fix in
//                Chiptune-Anamnesis/YM2149F-Pi3's YMPlayerSerial wrote it
//                anyway, as shape 15)
//       [15..16] 0, reserved
//
//   Tone, noise and envelope periods are rescaled from the emulated chip's
//   clock (vt::AY::AYFreq, usually 1.75 MHz) to the device's (2 MHz on both
//   boards) and clamped to their fields; mixer, volumes and shape as is.
//
// * Notes (expressive, MIDI): the device in MONO mode, MIDI channel
//   chip*3+voice (0-based: 0..2 chip 0 A/B/C, 3..5 chip 1, 6..8 chip 2).
//   Per channel and interrupt, from the registers and the pattern rows:
//   Note On/Off (exact pitch from the tone period, so ornaments, slides and
//   any note table come out right), Pitch Bend (+-2 semitones, the device's
//   fixed range) for whatever is within reach of the held note, a new note
//   beyond it (legato) or on a new row note; velocity and CC 7 chosen from
//   the firmware's volume curve to give the module's volume (DeviceVolume;
//   1..5 play as 6), the note sent again when CC 7 can't reach a new
//   volume; CC 17 noise period (optional CC 74/75 envelope);
//   Start/Stop and CC 123. Nothing is sent that the device already has.
//
// TIMING. libvt renders ahead of what is heard (SDL's queue plus up to one
// 100 ms block). Capture() runs in the render path (AY::RegisterEvent, on
// the audio thread, under the audio mutex), stamps each chip's registers
// with the stream frame at which that interrupt starts, and queues them.
// They are released when the audible position (the clock) reaches that
// frame (+ latencyMs). By default a thread of HardwareOut's own releases
// them, polling every ~1 ms: the UI loop runs at the display rate, so it
// would bunch a 50 Hz stream into 60 Hz (or 30 Hz when busy) steps, which
// is audible on the hardware (envelopes, arpeggios); the thread keeps it to
// about a millisecond. The clock may be
//   * a function the thread calls (SetAudioClock: SDL's queue is
//     thread-safe), smoothed because SDL's queue drains in device periods,
//   * the value the UI loop last passed to Pump() (smoothed the same way),
//   * or the wall clock, when there is no audio output at all.
// With Config::threaded = false (or on the web) nothing runs in the
// background: Pump(audibleFrame) releases what is due on the calling
// thread.
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace vt {
class RegisterEventArgs;
}

namespace hw {

enum class OutputMode {
    Off,
    RegisterStream,  // serial: register packets
    Notes            // MIDI: notes, bends and CCs
};

struct HardwareConfig {
    OutputMode mode = OutputMode::Off;

    // Register stream
    std::string serialPort;        // serial::PortInfo::name: "COM5", "/dev/ttyACM0"
    int serialBaud = 2000000;      // the firmware's Serial.begin (ignored by USB CDC)
    int deviceClockHz = 2000000;   // the chips' clock: 2 MHz on the TS-x3 and the Pi3

    // Notes
    std::string midiPort;          // midi::MidiService::OutputNames() entry
    int octaveOffset = 0;          // added to every note, in octaves
    bool setMonoMode = true;       // send CC 70 = MONO on start (the channel mapping needs it)
    bool sendNoise = true;         // CC 17 when a channel uses noise
    bool sendEnvelope = false;     // CC 74/75 when a channel uses the hardware envelope (SID-mode CCs on the device)
    // the AY voice controls (CC 112-117, the TS-x3 firmware and the Pi3
    // proposal): each voice's mixer and exact level, each chip's noise and
    // envelope, so noise, buzz basses and quiet levels come out as the module
    // has them. A device without them ignores them (CC 17, 74, 75 are then not sent).
    bool ayVoiceControls = true;

    // Timing
    int latencyMs = 0;             // hold everything back this much more (device / USB latency)
    bool threaded = true;          // a release thread of our own (forced off under Emscripten)
};

// Where the bytes go: the app's ports, or a test's recorder.
class Transport {
public:
    virtual ~Transport() = default;
    virtual bool OpenSerial(const std::string& name, int baud, std::string& error) = 0;
    virtual void CloseSerial() = 0;
    virtual bool WriteSerial(const uint8_t* data, size_t size) = 0;
    virtual bool OpenMidi(const std::string& name, std::string& error) = 0;
    virtual void CloseMidi() = 0;
    virtual void SendMidi(const uint8_t* data, size_t size) = 0;
};

// One chip's state at one player interrupt.
struct ChipFrame {
    enum class Kind : uint8_t { Registers, End };
    Kind kind = Kind::Registers;
    uint8_t chip = 0;
    uint8_t chipCount = 1;               // chips the player is running
    bool envWritten = false;             // R13 written by the player this interrupt
    std::array<bool, 3> trigger{};       // a note on this row (not a 3xx glide)
    std::array<bool, 3> release{};       // R-- on this row
    uint64_t streamFrame = 0;            // on the WaveOutAPI::TotalSamplesRendered() timeline
    int moduleClockHz = 1750000;
    std::array<uint8_t, 14> regs{};      // R0..R13 (R13 = last shape written)
};

// --- the two encoders, pure (tested on their own) --------------------------

constexpr size_t PacketSize = 17;
constexpr uint8_t PacketEnvShapeUnchanged = 0xFF;  // R13's byte: don't write it (YM format)

int RescalePeriod(int period, int fromClockHz, int toClockHz, int maxValue);

// The register-stream packet for a frame.
std::array<uint8_t, PacketSize> EncodePacket(const ChipFrame& frame, int deviceClockHz);
// A packet that silences a chip (mixer all off, volumes 0, R13 untouched).
std::array<uint8_t, PacketSize> MutePacket(int chip);

// Turns frames into MIDI messages for the YM2149Fx3 in MONO mode.
class NotesMapper {
public:
    using Send = std::function<void(const uint8_t* bytes, size_t size)>;

    void SetOptions(int deviceClockHz, int octaveOffset, bool setMonoMode, bool sendNoise, bool sendEnvelope,
                    bool ayVoiceControls = true);
    void Start(const Send& send);            // 0xFA (+ CC 70 MONO), the voice settings' defaults (CC 14-16, 18-22)
    void Process(const ChipFrame& frame, const Send& send);
    void Stop(const Send& send);             // note offs, CC 123 on 0..8, 0xFC
    void Panic(const Send& send);            // CC 120 + 123 on all channels, 0xFC
    void Reset();                            // forget what the device has (after reopening the port)
    int HeldNote(int channel) const { return voices_[static_cast<size_t>(channel)].note; }

    static double PitchOf(int period, int clockHz);  // MIDI note number (fractional) of a tone period
    // The device's YM volume (0..15) for a note's velocity and CC 7: the
    // YM2149F-Pi3's noteOn velocity curve (gamma 0.15, volume 2..15) and its
    // expression (CC 7 takes off at most 30%), the TS-x3 firmware's the same.
    // Volumes 1..5 can't be reached (velocity 1, CC 7 0 is 6).
    static int DeviceVolume(int velocity, int expression);
    struct Loudness {
        int velocity, expression;
    };
    // The velocity and CC 7 that give `level` (or the nearest volume),
    // CC 7 as high as possible.
    static Loudness LoudnessFor(int level);

private:
    struct Voice {
        int note = -1;      // held MIDI note, -1 none
        int velocity = 127; // the held note's velocity
        int bend = 8192;    // last pitch bend sent
        int expr = 127;     // last CC 7 sent
        int mixer = 1;      // last CC 112 sent (the device's default: tone only)
        int level = 0;      // last CC 113 sent (0: the velocity's)
    };
    std::array<Voice, 9> voices_{};
    int noiseCC_ = -1, envFreqCC_ = -1;
    std::array<int, 3> chipNoise_{-1, -1, -1}, chipEnvPeriod_{-1, -1, -1};  // CC 114, 115/116 sent
    int deviceClockHz_ = 2000000;
    int octaveOffset_ = 0;
    bool setMonoMode_ = true, sendNoise_ = true, sendEnvelope_ = false, ayVoiceControls_ = true;
};

// --- the output ------------------------------------------------------------

class HardwareOut {
public:
    explicit HardwareOut(Transport& transport);
    ~HardwareOut();
    HardwareOut(const HardwareOut&) = delete;
    HardwareOut& operator=(const HardwareOut&) = delete;

    // UI thread. Closes what the old configuration had open and opens the
    // port the mode needs (mode Off closes everything). false and `error`
    // when that port won't open (the output is then Off).
    bool Configure(const HardwareConfig& config, std::string& error);
    HardwareConfig Config() const;

    // Enabled: frames are captured and sent. Disabling silences the device.
    void SetEnabled(bool enabled);
    bool Enabled() const { return enabled_.load(); }
    // Silence now: drops what is queued, all notes/sound off, chips muted.
    void Panic();
    // Last transport error ("" if none), for a status line.
    std::string LastError() const;

    // --- the player --------------------------------------------------------
    // Installs Capture as vt::AY::RegisterEvent (replacing what was there;
    // if something else needs it too, install your own handler and call
    // Capture from it). The destructor detaches if attached.
    void AttachToPlayer();
    void DetachFromPlayer();
    // From AY::RegisterEvent only: the render path, audio mutex held.
    void Capture(const vt::RegisterEventArgs& e);
    // From WaveOutAPI::PlaybackEnded (user stop or natural end, any thread):
    // the device stops when the audio does.
    void PlaybackEnded();

    // --- the clock -----------------------------------------------------------
    // audibleFrame(): the stream frame being heard now, on the
    // WaveOutAPI::TotalSamplesRendered() timeline; called from the release
    // thread, so it must be thread-safe.
    void SetAudioClock(std::function<uint64_t()> audibleFrame);
    // From the UI loop, once a frame: the audible frame. Feeds the clock; if
    // there is no release thread, also releases what is due.
    void Pump(uint64_t audibleFrame);
    // No audio output: frames are released in real time from the moment the
    // first one is captured.
    void UseWallClock();

    // Tests: frames waiting, frames dropped (queue full).
    size_t Pending() const;
    uint64_t Dropped() const { return dropped_.load(); }
    // Tests (and Capture): queue a frame as if captured.
    void Enqueue(const ChipFrame& frame);

private:
    enum class ClockSource { Wall, Callback, Pumped };

    void startThread();
    void stopThread();
    void threadMain();
    uint64_t estimateAudible(std::chrono::steady_clock::time_point now);
    void releaseDue(uint64_t audibleFrame);   // transportMutex_ held
    void handle(const ChipFrame& f);          // transportMutex_ held
    void startSequence(int chipCount);        // transportMutex_ held
    void stopSequence();                      // transportMutex_ held
    void sendSerial(const uint8_t* data, size_t size);
    void sendMidi(const uint8_t* data, size_t size);
    void clearQueue();

    Transport& transport_;

    // configuration, device state: transportMutex_
    mutable std::mutex transportMutex_;
    HardwareConfig config_;
    NotesMapper notes_;
    bool running_ = false;             // start sequence sent, frames flowing
    int runningChips_ = 0;
    uint64_t lastReleasedFrame_ = 0;
    std::string lastError_;

    // the queue: queueMutex_ (taken briefly by the audio thread)
    mutable std::mutex queueMutex_;
    std::vector<ChipFrame> ring_;
    size_t head_ = 0, count_ = 0;
    std::atomic<uint64_t> dropped_{0};

    std::atomic<bool> enabled_{false};
    std::atomic<bool> capturing_{false};   // enabled and a mode
    std::atomic<int> sampleRate_{44100};

    bool attached_ = false;

    // render-thread-only: last (position, pattern, line) seen per chip
    std::array<std::array<int, 3>, 3> lastLine_{};

    // clock
    std::mutex clockMutex_;
    ClockSource clockSource_ = ClockSource::Wall;
    std::function<uint64_t()> clockFn_;
    std::atomic<uint64_t> pumped_{0};
    bool estValid_ = false;
    double est_ = 0;
    uint64_t estOut_ = 0;
    std::chrono::steady_clock::time_point estTime_{};
    bool wallAnchored_ = false;
    uint64_t wallFrame_ = 0;
    std::chrono::steady_clock::time_point wallTime_{};

    // release thread
    std::thread thread_;
    std::atomic<bool> quit_{false};
};

} // namespace hw
