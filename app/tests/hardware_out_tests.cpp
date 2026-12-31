// hw::HardwareOut tests: the packet and MIDI encoders, the release timing,
// and real modules played through libvt headless with a recording transport
// (no audio device, no serial port, no RtMidi).
//
//   hardware_out_tests [modules dir]
//
// The module tests use <dir>/Vortex Tracker II/{Kristina,EnvTest}.pt3 (the
// C# repo's Data/TestModules); they are skipped if those aren't there.

#include "midi/HardwareOut.h"
#include "serial/SerialPort.h"

#include <vt/AY.h>
#include <vt/ModuleLoader.h>
#include <vt/VTM.h>
#include <vt/VTModule.h>
#include <vt/WaveOutAPI.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <fcntl.h>
#include <unistd.h>
#endif

#ifndef VT_TEST_MODULES
#define VT_TEST_MODULES ""
#endif

namespace {

int failures = 0;
int checks = 0;

#define CHECK(cond)                                                                   \
    do {                                                                              \
        checks++;                                                                     \
        if (!(cond)) {                                                                \
            failures++;                                                               \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                             \
    } while (0)

#define CHECK_EQ(a, b)                                                                              \
    do {                                                                                            \
        checks++;                                                                                   \
        const auto va = (a);                                                                        \
        const auto vb = (b);                                                                        \
        if (!(va == vb)) {                                                                          \
            failures++;                                                                             \
            std::fprintf(stderr, "%s:%d: CHECK_EQ failed: %s (%lld) != %s (%lld)\n", __FILE__, __LINE__, \
                         #a, static_cast<long long>(va), #b, static_cast<long long>(vb));           \
        }                                                                                           \
    } while (0)

using Bytes = std::vector<uint8_t>;

// Records what would have gone to the ports, with the audible frame at the
// time (set by the test before each Pump).
struct Recorder : hw::Transport {
    struct Sent {
        Bytes bytes;
        uint64_t at = 0;
    };
    bool serialOpen = false, midiOpen = false;
    std::vector<Sent> serial, midi;
    uint64_t now = 0;

    bool OpenSerial(const std::string& name, int, std::string& error) override
    {
        if (name == "bad") {
            error = "no such port";
            return false;
        }
        serialOpen = true;
        return true;
    }
    void CloseSerial() override { serialOpen = false; }
    bool WriteSerial(const uint8_t* d, size_t n) override
    {
        serial.push_back({Bytes(d, d + n), now});
        return serialOpen;
    }
    bool OpenMidi(const std::string&, std::string&) override { return midiOpen = true; }
    void CloseMidi() override { midiOpen = false; }
    void SendMidi(const uint8_t* d, size_t n) override { midi.push_back({Bytes(d, d + n), now}); }
};

hw::ChipFrame frame(int chip, uint64_t at, std::initializer_list<int> regs, int clock = 1750000)
{
    hw::ChipFrame f;
    f.chip = static_cast<uint8_t>(chip);
    f.streamFrame = at;
    f.moduleClockHz = clock;
    int i = 0;
    for (int r : regs)
        f.regs[static_cast<size_t>(i++)] = static_cast<uint8_t>(r);
    return f;
}

void setTone(hw::ChipFrame& f, int k, int period)
{
    f.regs[static_cast<size_t>(2 * k)] = static_cast<uint8_t>(period & 0xFF);
    f.regs[static_cast<size_t>(2 * k + 1)] = static_cast<uint8_t>(period >> 8);
}

// tone period for a (fractional) MIDI note at `clock`
int periodFor(double note, int clock = 1750000)
{
    const double hz = 440.0 * std::pow(2.0, (note - 69.0) / 12.0);
    return static_cast<int>(std::lround(clock / (16.0 * hz)));
}

// ===========================================================================

void testRescale()
{
    using hw::RescalePeriod;
    CHECK_EQ(RescalePeriod(0, 1750000, 500000, 4095), 0);
    CHECK_EQ(RescalePeriod(1, 1750000, 500000, 4095), 1);         // never 0 when the source isn't
    CHECK_EQ(RescalePeriod(3500, 1750000, 500000, 4095), 1000);
    CHECK_EQ(RescalePeriod(4095, 1750000, 2000000, 4095), 4095);  // clamped
    CHECK_EQ(RescalePeriod(31, 1750000, 500000, 31), 9);
    CHECK_EQ(RescalePeriod(100, 1750000, 1750000, 4095), 100);
    CHECK_EQ(RescalePeriod(0x1234, 1773400, 1773400, 0xFFFF), 0x1234);
}

void testPacket()
{
    // A tone 0x6D6 (1750), B 0x0FFF, C 7; noise 31; mixer 0x38; volumes 15, 0x10, 3;
    // envelope 0x0BB8 (3000), shape 14
    hw::ChipFrame f = frame(1, 0, {0xD6, 0x06, 0xFF, 0x0F, 0x07, 0x00, 31, 0x38, 15, 0x10, 3, 0xB8, 0x0B, 14});
    f.envWritten = true;
    auto p = hw::EncodePacket(f, 500000);
    CHECK_EQ(p.size(), size_t{17});
    CHECK_EQ(p[0], 1);
    CHECK_EQ(p[1] | (p[2] << 8), 500);    // 1750 * 500/1750
    CHECK_EQ(p[3] | (p[4] << 8), 1170);   // 4095 * 2/7 = 1170
    CHECK_EQ(p[5] | (p[6] << 8), 2);      // 7 * 2/7
    CHECK_EQ(p[7], 9);                    // 31 * 2/7 = 8.86
    CHECK_EQ(p[8], 0x38);
    CHECK_EQ(p[9], 15);
    CHECK_EQ(p[10], 0x10);
    CHECK_EQ(p[11], 3);
    CHECK_EQ(p[12] | (p[13] << 8), 857);  // 3000 * 2/7 = 857.1
    CHECK_EQ(p[14], 14);                  // R13 written
    CHECK_EQ(p[15], 0);
    CHECK_EQ(p[16], 0);

    f.envWritten = false;
    p = hw::EncodePacket(f, 500000);
    CHECK_EQ(p[14], hw::PacketEnvShapeUnchanged);  // not written: leave it (YM format)
    CHECK_EQ(p[15], 0);

    // the same clock: registers through untouched
    f.envWritten = true;
    p = hw::EncodePacket(f, 1750000);
    for (int i = 0; i < 14; i++)
        CHECK_EQ(p[static_cast<size_t>(i + 1)], f.regs[static_cast<size_t>(i)] & (i == 1 || i == 3 || i == 5 ? 0x0F : 0xFF));

    const auto m = hw::MutePacket(2);
    CHECK_EQ(m[0], 2);
    CHECK_EQ(m[8], 0x3F);
    CHECK_EQ(m[9] | m[10] | m[11], 0);
    CHECK_EQ(m[14], hw::PacketEnvShapeUnchanged);
}

void testPitch()
{
    // (within the period's resolution)
    CHECK(std::abs(hw::NotesMapper::PitchOf(periodFor(69.0), 1750000) - 69.0) < 0.05);
    CHECK(std::abs(hw::NotesMapper::PitchOf(periodFor(36.3), 1750000) - 36.3) < 0.01);
    CHECK(std::abs(hw::NotesMapper::PitchOf(3500, 1750000) - 23.2131) < 0.001);  // 31.25 Hz
}

// --- notes ---------------------------------------------------------------------

struct NotesRig {
    hw::NotesMapper m;
    std::vector<Bytes> out;
    hw::NotesMapper::Send send = [this](const uint8_t* b, size_t n) { out.emplace_back(b, b + n); };
    explicit NotesRig(bool ay = false) { m.SetOptions(500000, 0, true, true, false, ay); }
    void run(const hw::ChipFrame& f)
    {
        out.clear();
        m.Process(f, send);
    }
    int count(uint8_t status) const
    {
        return static_cast<int>(std::count_if(out.begin(), out.end(), [&](const Bytes& b) { return b[0] == status; }));
    }
    const Bytes* find(uint8_t status) const
    {
        for (const auto& b : out)
            if (b[0] == status)
                return &b;
        return nullptr;
    }
};

hw::ChipFrame toneFrame(double noteA, int volA, bool trigger = false)
{
    hw::ChipFrame f = frame(0, 0, {});
    f.regs[7] = 0x3E;  // tone A only
    setTone(f, 0, periodFor(noteA));
    f.regs[8] = static_cast<uint8_t>(volA);
    f.trigger[0] = trigger;
    return f;
}

void testNotes()
{
    NotesRig r;
    r.out.clear();
    r.m.Start(r.send);
    CHECK_EQ(r.out.size(), size_t{10});
    CHECK_EQ(r.out[0][0], 0xFA);
    CHECK(r.out[1] == (Bytes{0xB0, 70, 80}));  // MONO
    // the voice settings' defaults: no detune or octave, full volume, no ADSR or tremolo
    CHECK(r.out[2] == (Bytes{0xB0, 14, 64}));
    CHECK(r.out[3] == (Bytes{0xB0, 15, 64}));
    CHECK(r.out[4] == (Bytes{0xB0, 16, 127}));
    CHECK(r.out[7] == (Bytes{0xB0, 20, 127}));
    CHECK(r.out[9] == (Bytes{0xB0, 22, 0}));
    r.out.clear();

    // the bend that puts `note` at a frame's exact pitch
    auto bendFor = [](const hw::ChipFrame& f, int note) {
        const int period = f.regs[0] | (f.regs[1] << 8);
        return static_cast<int>(std::lround(8192 + (hw::NotesMapper::PitchOf(period, f.moduleClockHz) - note) * 4096));
    };
    auto bendSent = [&]() {
        const Bytes* b = r.find(0xE0);
        return b ? (*b)[1] | ((*b)[2] << 7) : -1;
    };

    // the device's volume curve (the firmwares' velocityVolume table, CC 7 at 127)
    CHECK_EQ(hw::NotesMapper::DeviceVolume(0, 127), 2);
    CHECK_EQ(hw::NotesMapper::DeviceVolume(1, 127), 8);
    CHECK_EQ(hw::NotesMapper::DeviceVolume(97, 127), 14);
    CHECK_EQ(hw::NotesMapper::DeviceVolume(98, 127), 15);
    CHECK_EQ(hw::NotesMapper::DeviceVolume(127, 0), 11);  // CC 7 takes off 30%
    CHECK_EQ(hw::NotesMapper::DeviceVolume(1, 0), 6);
    for (int level = 6; level <= 15; level++) {
        const auto l = hw::NotesMapper::LoudnessFor(level);
        CHECK_EQ(hw::NotesMapper::DeviceVolume(l.velocity, l.expression), level);
    }
    CHECK(hw::NotesMapper::LoudnessFor(15).velocity == 127 && hw::NotesMapper::LoudnessFor(15).expression == 127);

    // A-4 at volume 15, triggered: note on 69, velocity 127, the bend for
    // the period's few cents off before it
    hw::ChipFrame a4 = toneFrame(69.0, 15, true);
    r.run(a4);
    CHECK_EQ(r.count(0x90), 1);
    CHECK_EQ(r.count(0xE0), 1);
    CHECK_EQ(bendSent(), bendFor(a4, 69));
    CHECK(r.out.size() == 2 && r.out[0][0] == 0xE0);
    CHECK_EQ(r.count(0xB0), 0);
    CHECK(r.find(0x90) && (*r.find(0x90))[1] == 69 && (*r.find(0x90))[2] == 127);
    CHECK_EQ(r.m.HeldNote(0), 69);

    // the same again: nothing
    r.run(toneFrame(69.0, 15));
    CHECK(r.out.empty());

    // +0.5 semitone: a bend of about +1/4 range (8192 + 2048), no new note
    hw::ChipFrame up = toneFrame(69.5, 15);
    r.run(up);
    CHECK_EQ(r.count(0x90), 0);
    CHECK_EQ(r.count(0xE0), 1);
    CHECK_EQ(bendSent(), bendFor(up, 69));
    CHECK(std::abs(bendSent() - (8192 + 2048)) < 150);

    // volume 15 -> 12: CC 7 alone reaches it from velocity 127
    r.run(toneFrame(69.5, 12));
    CHECK(r.out.size() == 1 && r.out[0][0] == 0xB0 && r.out[0][1] == 7);
    if (r.out.size() == 1)
        CHECK_EQ(hw::NotesMapper::DeviceVolume(127, r.out[0][2]), 12);

    // volume 12 -> 5: below what CC 7 can take off: the note again at a low
    // velocity, the nearest the device has (6)
    r.run(toneFrame(69.5, 5));
    {
        const Bytes* on = r.find(0x90);
        const Bytes* cc7 = r.find(0xB0);
        CHECK(on != nullptr && (*on)[1] == 69);
        CHECK_EQ(r.count(0x80), 0);
        const int vel = on ? (*on)[2] : 127;
        const int expr = cc7 ? (*cc7)[2] : 127;
        CHECK_EQ(hw::NotesMapper::DeviceVolume(vel, expr), 6);
    }

    // +4 semitones (an ornament step): out of reach, legato to 73: on 73 then off 69
    r.run(toneFrame(73.0, 5));
    CHECK_EQ(r.count(0x90), 1);
    CHECK_EQ(r.count(0x80), 1);
    if (r.out.size() >= 2) {
        const auto on = std::find_if(r.out.begin(), r.out.end(), [](const Bytes& b) { return b[0] == 0x90; });
        const auto off = std::find_if(r.out.begin(), r.out.end(), [](const Bytes& b) { return b[0] == 0x80; });
        CHECK(on < off);
        CHECK((*on)[1] == 73);
        CHECK((*off)[1] == 69);
    }
    CHECK_EQ(r.m.HeldNote(0), 73);

    // a new row note of the same pitch: off then on
    r.run(toneFrame(73.0, 5, true));
    CHECK_EQ(r.count(0x80), 1);
    CHECK_EQ(r.count(0x90), 1);
    if (r.out.size() >= 2)
        CHECK(r.out.front()[0] == 0x80);

    // volume 0: note off; R--: nothing more
    r.run(toneFrame(73.0, 0));
    CHECK(r.out.size() == 1 && r.out[0][0] == 0x80 && r.out[0][1] == 73);
    CHECK_EQ(r.m.HeldNote(0), -1);
    r.run(toneFrame(73.0, 0));
    CHECK(r.out.empty());

    // R-- with the registers still sounding: off
    r.run(toneFrame(60.0, 12, true));
    CHECK_EQ(r.count(0x90), 1);
    hw::ChipFrame rel = toneFrame(60.0, 12);
    rel.release[0] = true;
    r.run(rel);
    CHECK_EQ(r.count(0x80), 1);

    // noise-only channel: no note; CC 17 once for the noise period
    hw::ChipFrame n = frame(0, 0, {});
    n.regs[7] = 0x37;  // noise A only
    n.regs[8] = 15;
    n.regs[6] = 31;
    r.run(n);
    CHECK_EQ(r.count(0x90), 0);
    CHECK(r.out.size() == 1 && r.out[0][0] == 0xB0 && r.out[0][1] == 17);
    if (!r.out.empty())
        CHECK_EQ(r.out[0][2] * 31 / 127, 9);  // the firmware's mapping gives back the rescaled period
    r.run(n);
    CHECK(r.out.empty());

    // chip 2 voice C is MIDI channel 8
    hw::ChipFrame c = frame(2, 0, {});
    c.regs[7] = 0x3B;  // tone C
    setTone(c, 2, periodFor(48.0));
    c.regs[10] = 15;
    c.trigger[2] = true;
    r.run(c);
    CHECK(r.find(0x98) != nullptr);

    // envelope mode: velocity 127 even with volume bits 0
    hw::ChipFrame e = toneFrame(50.0, 0x10, true);
    r.run(e);
    CHECK(r.find(0x90) && (*r.find(0x90))[2] == 127);

    // stop: offs for the held notes (channel 0 and 8), CC 123 x 9, 0xFC
    r.out.clear();
    r.m.Stop(r.send);
    CHECK_EQ(r.count(0x80) + r.count(0x88), 2);
    CHECK_EQ(static_cast<int>(std::count_if(r.out.begin(), r.out.end(),
                                            [](const Bytes& b) { return (b[0] & 0xF0) == 0xB0 && b[1] == 123; })),
             9);
    CHECK_EQ(r.out.back()[0], 0xFC);
}

// --- timing ----------------------------------------------------------------------

void testTiming()
{
    Recorder rec;
    hw::HardwareOut out(rec);
    hw::HardwareConfig cfg;
    cfg.mode = hw::OutputMode::RegisterStream;
    cfg.serialPort = "/dev/fake";
    cfg.threaded = false;
    std::string err;
    CHECK(out.Configure(cfg, err));
    out.SetEnabled(true);

    // 10 interrupts, 882 frames apart (50 Hz at 44.1 kHz), all rendered ahead
    for (int i = 0; i < 10; i++)
        out.Enqueue(frame(0, 1000 + static_cast<uint64_t>(i) * 882, {}));
    CHECK_EQ(out.Pending(), size_t{10});

    rec.now = 999;
    out.Pump(rec.now);
    CHECK(rec.serial.empty());  // not yet audible

    // the audible frame advances 64 at a time: every packet goes out within 64 frames of its time
    for (uint64_t a = 1000; a < 1000 + 10 * 882; a += 64) {
        rec.now = a;
        out.Pump(a);
    }
    // 2 mute packets first (chips 1 and 2 unused), then the 10 frames
    CHECK_EQ(rec.serial.size(), size_t{12});
    if (rec.serial.size() == 12) {
        CHECK_EQ(rec.serial[0].bytes[0], 1);
        CHECK_EQ(rec.serial[1].bytes[0], 2);
        for (int i = 0; i < 10; i++) {
            const uint64_t due = 1000 + static_cast<uint64_t>(i) * 882;
            const uint64_t at = rec.serial[static_cast<size_t>(2 + i)].at;
            CHECK(at >= due && at < due + 64);
        }
    }

    // the end marker: chips muted when the audio stops
    rec.serial.clear();
    out.Enqueue(frame(0, 20000, {}));
    out.Pump(20000);
    CHECK_EQ(rec.serial.size(), size_t{1});

    // latency setting holds everything back
    cfg.latencyMs = 100;  // 4410 frames
    CHECK(out.Configure(cfg, err));
    out.SetEnabled(true);
    rec.serial.clear();
    out.Enqueue(frame(0, 30000, {}));
    out.Pump(30000 + 4409);
    CHECK(rec.serial.empty());
    out.Pump(30000 + 4410);
    CHECK_EQ(rec.serial.size(), size_t{3});  // 2 mute + the frame

    // watchdog: half a second without frames after the last: muted
    rec.serial.clear();
    out.Pump(30000 + 4410 + 22050 + 10);
    CHECK_EQ(rec.serial.size(), size_t{3});  // 3 mute packets

    // disabled: nothing queued, nothing sent
    out.SetEnabled(false);
    rec.serial.clear();
    out.Enqueue(frame(0, 40000, {}));  // (Enqueue is the test hook: Capture checks enabled itself)
    CHECK(out.Pending() == 1);
    out.Panic();
    CHECK_EQ(out.Pending(), size_t{0});

    // a port that won't open: Off, with the error
    cfg.serialPort = "bad";
    CHECK(!out.Configure(cfg, err));
    CHECK(err == "no such port");
    CHECK(out.Config().mode == hw::OutputMode::Off);
}

void testThreaded()
{
    // the release thread with a callback clock running at real time
    Recorder rec;
    hw::HardwareOut out(rec);
    hw::HardwareConfig cfg;
    cfg.mode = hw::OutputMode::RegisterStream;
    cfg.serialPort = "/dev/fake";
    std::string err;
    CHECK(out.Configure(cfg, err));
    out.SetEnabled(true);

    const auto t0 = std::chrono::steady_clock::now();
    auto clock = [t0] {
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        return static_cast<uint64_t>(s * 44100.0);
    };
    out.SetAudioClock(clock);
    for (int i = 0; i < 10; i++)
        out.Enqueue(frame(0, 4410 + static_cast<uint64_t>(i) * 882, {}));  // from 100 ms to 280 ms
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    // none due before 100 ms; a runner that overslept that far (macOS CI
    // has) can't tell held from released, so the check needs the time
    if (std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(90))
        CHECK_EQ(out.Pending(), size_t{10});
    std::this_thread::sleep_for(std::chrono::milliseconds(350));
    CHECK_EQ(out.Pending(), size_t{0});
    CHECK_EQ(rec.serial.size(), size_t{12});
}

// --- real modules -------------------------------------------------------------------

struct Player {
    std::vector<std::unique_ptr<vt::VTM>> modules;

    bool Load(const std::string& path)
    {
        modules.clear();
        std::unique_ptr<vt::VTM> vtm2, vtm3;
        int count = 0;
        for (int iter = 0; iter < 3; iter++) {
            auto chip = std::make_unique<vt::VTM>();
            if (!vt::ModuleLoader::LoadTrackerModule(path, iter, count, chip, vtm2, vtm3))
                return false;
            modules.push_back(std::move(chip));
            if (iter + 1 >= count)
                break;
        }
        for (auto& m : modules)
            for (int i = 1; i < 32; i++) {
                if (auto& s = m->Samples[static_cast<size_t>(i)]) {
                    s->Enabled = true;
                    for (int j = s->Length; j < vt::MaxSampleLength; j++)
                        s->Ticks[static_cast<size_t>(j)] = vt::SampleTick{};
                }
                if (auto& o = m->Ornaments[static_cast<size_t>(i)])
                    for (int j = o->Length; j < vt::MaxOrnamentLength; j++)
                        o->Offsets[static_cast<size_t>(j)] = 0;
            }
        return true;
    }

    vt::VTM* M(int i) { return i < static_cast<int>(modules.size()) ? modules[static_cast<size_t>(i)].get() : nullptr; }
};

void initEngine()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    vt::WaveOutAPI::SampleRate = 44100;
    vt::WaveOutAPI::NumberOfChannels = 2;
    vt::WaveOutAPI::SampleBit = 16;
    vt::AY::ChipCount = vt::MaxSoundChipCount;
    vt::AY::SetDefault(44100, 2, 16);
    vt::AY::SetSampleRate(44100);
    vt::AY::SetBitRate(16);
    vt::AY::SetNChans(2);
    vt::AY::SetBuffers(vt::WaveOutAPI::BufferLengthMsDefault, vt::WaveOutAPI::BufferCountDefault);
}

struct Raw {
    int chip;
    std::array<uint8_t, 14> regs;
    bool envWritten;
    int64_t playAtUs;
    int slotUs;
};

// Plays `seconds` of a module through Render in SDL-sized pieces, with the
// audible position `queued` frames behind what was rendered, pumping every
// 64 frames of audio. Returns the raw register events seen.
std::vector<Raw> play(Player& p, hw::HardwareOut& out, Recorder& rec, double seconds, uint64_t queued = 2048)
{
    std::vector<Raw> raw;
    {
        auto lock = vt::WaveOutAPI::LockAudio();
        vt::AY::RegisterEvent = [&](const vt::RegisterEventArgs& e) {
            raw.push_back({e.ChipIndex, e.Registers, e.EnvWritten, e.PlayAtUs, e.SlotUs});
            out.Capture(e);
        };
    }
    vt::WaveOutAPI::PlaybackEnded = [&] { out.PlaybackEnded(); };

    vt::WaveOutAPI::EnqueuePlayModule(p.M(0), p.M(1), p.M(2), static_cast<int>(p.modules.size()), false);

    const int frames = static_cast<int>(seconds * 44100);
    std::vector<int16_t> buf(1024 * 2);
    for (int done = 0; done < frames; done += 1024) {
        vt::WaveOutAPI::Render(reinterpret_cast<uint8_t*>(buf.data()), 1024 * 4);
        const uint64_t rendered = vt::WaveOutAPI::TotalSamplesRendered();
        // the device plays the 1024 just queued over the next 1024 frames
        for (uint64_t a = rendered - 1024; a < rendered; a += 64) {
            const uint64_t audible = a > queued ? a - queued : 0;
            rec.now = audible;
            out.Pump(audible);
        }
    }
    vt::WaveOutAPI::StopPlaying();  // -> PlaybackEnded -> end marker
    // the device plays out its queue
    const uint64_t rendered = vt::WaveOutAPI::TotalSamplesRendered();
    for (uint64_t a = rendered - queued; a <= rendered; a += 64) {
        rec.now = a;
        out.Pump(a);
    }
    rec.now = rendered;
    out.Pump(rendered);

    {
        auto lock = vt::WaveOutAPI::LockAudio();
        vt::AY::RegisterEvent = nullptr;
    }
    vt::WaveOutAPI::PlaybackEnded = nullptr;
    return raw;
}

void testModuleRegisterStream(const std::string& dir)
{
    const std::string path = dir + "/Vortex Tracker II/Kristina.pt3";
    Player p;
    if (!std::filesystem::exists(path) || !p.Load(path)) {
        std::printf("SKIP register stream: %s not found\n", path.c_str());
        return;
    }
    initEngine();

    Recorder rec;
    hw::HardwareOut out(rec);
    hw::HardwareConfig cfg;
    cfg.mode = hw::OutputMode::RegisterStream;
    cfg.serialPort = "/dev/fake";
    cfg.threaded = false;
    std::string err;
    CHECK(out.Configure(cfg, err));
    out.SetEnabled(true);

    const double seconds = 20;
    const auto raw = play(p, out, rec, seconds);
    const double intHz = vt::WaveOutAPI::InterruptFreq / 1000.0;
    const int chips = static_cast<int>(p.modules.size());

    // packets: a mute packet for each unused chip, one per interrupt per
    // chip, 3 mute packets at the end
    const size_t lead = static_cast<size_t>(3 - chips);
    CHECK(rec.serial.size() >= lead + 3);
    if (rec.serial.size() < lead + 3)
        return;
    const std::vector<Recorder::Sent> frames(rec.serial.begin() + static_cast<ptrdiff_t>(lead), rec.serial.end() - 3);
    const double expected = seconds * intHz * chips;
    std::printf("register stream: %zu packets (%zu register frames, %zu raw events) for %.0f s at %.3f Hz x %d chip(s): expected ~%.0f\n",
                rec.serial.size(), frames.size(), raw.size(), seconds, intHz, chips, expected);
    CHECK(std::abs(static_cast<double>(frames.size()) - expected) < expected * 0.03);
    // the events rendered past the stop (the rest of the block) are not sent
    CHECK(frames.size() <= raw.size() && raw.size() - frames.size() <= static_cast<size_t>(6 * chips));
    for (const auto& s : rec.serial)
        CHECK_EQ(s.bytes.size(), size_t{17});
    for (size_t i = 0; i < lead; i++)
        CHECK(rec.serial[i].bytes[0] == chips + i && rec.serial[i].bytes[8] == 0x3F);

    // every register frame, in order, rescaled from AYFreq to the default device clock
    const int clock = vt::AY::AYFreq;
    const int device = hw::HardwareConfig{}.deviceClockHz;
    std::printf("module chip clock %d Hz -> device %d Hz\n", clock, device);
    size_t mismatched = 0;
    std::map<int, int> usedVolumes;
    int envWrites = 0;
    for (size_t j = 0; j < frames.size(); j++) {
        const auto& s = frames[j];
        const auto& r = raw[j].regs;
        auto period = [&](int lo) { return r[static_cast<size_t>(lo)] | ((r[static_cast<size_t>(lo + 1)] & 0x0F) << 8); };
        bool ok = s.bytes[0] == raw[j].chip;
        for (int k = 0; k < 3; k++) {
            const int want = hw::RescalePeriod(period(2 * k), clock, device, 4095);
            ok &= (s.bytes[static_cast<size_t>(1 + 2 * k)] | (s.bytes[static_cast<size_t>(2 + 2 * k)] << 8)) == want;
            if (period(2 * k) > 0)
                // (1 and 4095: clamped to the 12-bit range, a note below the device's lowest)
                ok &= std::abs(want - period(2 * k) * static_cast<double>(device) / clock) <= 0.5 + 1e-9 || want == 1 ||
                      want == 4095;
        }
        ok &= s.bytes[7] == hw::RescalePeriod(r[6] & 0x1F, clock, device, 31);
        ok &= s.bytes[8] == (r[7] & 0x3F);
        ok &= s.bytes[9] == (r[8] & 0x1F) && s.bytes[10] == (r[9] & 0x1F) && s.bytes[11] == (r[10] & 0x1F);
        ok &= (s.bytes[12] | (s.bytes[13] << 8)) == hw::RescalePeriod(r[11] | (r[12] << 8), clock, device, 0xFFFF);
        ok &= s.bytes[14] == (raw[j].envWritten ? (r[13] & 0x0F) : 0xFF);
        ok &= s.bytes[15] == 0 && s.bytes[16] == 0;
        envWrites += raw[j].envWritten;
        usedVolumes[r[8] & 0x0F]++;
        mismatched += !ok;
    }
    std::printf("compared %zu packets with the player's registers: %zu mismatched; R13 written in %d\n", frames.size(),
                mismatched, envWrites);
    CHECK_EQ(mismatched, size_t{0});
    CHECK(usedVolumes.size() > 4);  // it's music

    // timing: each released within one pump step (64 frames) of its
    // interrupt, so chip 0's packets are one interrupt (~903 frames) apart
    std::vector<uint64_t> at;
    for (const auto& s : frames)
        if (s.bytes[0] == 0)
            at.push_back(s.at);
    int bad = 0;
    for (size_t i = 1; i < at.size(); i++) {
        const double gap = static_cast<double>(at[i] - at[i - 1]);
        if (std::abs(gap - 44100.0 / intHz) > 64 + 1) {
            bad++;
            std::printf("  gap %zu: %.0f frames (at %llu)\n", i, gap, static_cast<unsigned long long>(at[i]));
        }
    }
    std::printf("chip 0 packet spacing: %d of %zu gaps off by more than one pump step\n", bad, at.size());
    CHECK_EQ(bad, 0);

    // the end: 3 mute packets last
    CHECK(rec.serial.size() >= 3);
    for (size_t i = rec.serial.size() - 3; i < rec.serial.size(); i++)
        CHECK(rec.serial[i].bytes[8] == 0x3F && rec.serial[i].bytes[9] == 0 && rec.serial[i].bytes[14] == 0xFF);
    CHECK_EQ(out.Pending(), size_t{0});
}

void testModuleEnvelope(const std::string& dir)
{
    const std::string path = dir + "/Vortex Tracker II/EnvTest.pt3";
    Player p;
    if (!std::filesystem::exists(path) || !p.Load(path)) {
        std::printf("SKIP envelope: %s not found\n", path.c_str());
        return;
    }
    initEngine();
    Recorder rec;
    hw::HardwareOut out(rec);
    hw::HardwareConfig cfg;
    cfg.mode = hw::OutputMode::RegisterStream;
    cfg.serialPort = "/dev/fake";
    cfg.threaded = false;
    std::string err;
    CHECK(out.Configure(cfg, err));
    out.SetEnabled(true);
    const auto raw = play(p, out, rec, 10);

    // count the envelope commands in the rows played vs the R13 writes sent
    int written = 0, skipped = 0;
    for (const auto& s : rec.serial) {
        if (s.bytes[14] != 0xFF)
            written++;
        else
            skipped++;
    }
    std::printf("EnvTest: %d packets write R13, %d leave it alone\n", written, skipped);
    CHECK(written > 1);
    CHECK(skipped > written);  // shapes are written on rows, not every interrupt

    // engine 0 (no Ayumi): the flag is cleared by Capture, so the same count
    vt::AY::Set_Engine(0);
    Recorder rec0;
    hw::HardwareOut out0(rec0);
    CHECK(out0.Configure(cfg, err));
    out0.SetEnabled(true);
    play(p, out0, rec0, 10);
    vt::AY::Set_Engine(2);
    int written0 = 0;
    for (const auto& s : rec0.serial)
        written0 += s.bytes[14] != 0xFF;
    std::printf("EnvTest, engine 0: %d packets write R13\n", written0);
    CHECK_EQ(written0, written);
}

// RegisterEventArgs.PlayAtUs on a Turbo Sound song: the chips of one
// interrupt share a time, the times step one interrupt at a time, and a new
// play counts from 0 again. (The C# stepped once per chip, so two chips ran
// twice as fast, and never restarted the count.)
void testModulePlayClock(const std::string& dir)
{
    const std::string path = dir + "/Turbo-Sound/DncDick.pt3";
    Player p;
    if (!std::filesystem::exists(path) || !p.Load(path) || p.modules.size() != 2) {
        std::printf("SKIP play clock: %s not found (or not two chips)\n", path.c_str());
        return;
    }
    for (int run = 0; run < 2; run++) {
        initEngine();
        Recorder rec;
        hw::HardwareOut out(rec);
        const auto raw = play(p, out, rec, 2);
        CHECK(raw.size() > 100);
        if (raw.size() < 4)
            return;
        CHECK(raw[0].chip == 0 && raw[1].chip == 1);
        CHECK(raw[0].playAtUs < 1000000);  // from this play's start, not the last one's
        bool pairs = true, steps = true;
        for (size_t i = 0; i + 1 < raw.size(); i += 2) {
            pairs = pairs && raw[i].chip == 0 && raw[i + 1].chip == 1 && raw[i].playAtUs == raw[i + 1].playAtUs;
            if (i >= 2)
                steps = steps && raw[i].playAtUs - raw[i - 2].playAtUs == raw[i].slotUs;
        }
        CHECK(pairs);
        CHECK(steps);
    }
}

void testModuleNotes(const std::string& dir)
{
    const std::string path = dir + "/Vortex Tracker II/Kristina.pt3";
    Player p;
    if (!std::filesystem::exists(path) || !p.Load(path)) {
        std::printf("SKIP notes: %s not found\n", path.c_str());
        return;
    }
    initEngine();
    Recorder rec;
    hw::HardwareOut out(rec);
    hw::HardwareConfig cfg;
    cfg.mode = hw::OutputMode::Notes;
    cfg.midiPort = "fake";
    cfg.threaded = false;
    std::string err;
    CHECK(out.Configure(cfg, err));
    out.SetEnabled(true);
    play(p, out, rec, 20);

    CHECK(!rec.midi.empty());
    if (rec.midi.empty())
        return;
    if (std::getenv("HW_DUMP"))
        for (size_t i = 0; i < std::min<size_t>(rec.midi.size(), 80); i++) {
            std::printf("  %7llu:", static_cast<unsigned long long>(rec.midi[i].at));
            for (uint8_t b : rec.midi[i].bytes)
                std::printf(" %02X", b);
            std::printf("\n");
        }
    CHECK_EQ(rec.midi.front().bytes[0], 0xFA);
    CHECK_EQ(rec.midi.back().bytes[0], 0xFC);

    std::array<int, 16> held;
    held.fill(-1);
    std::array<int, 16> lastBend, lastExpr;
    lastBend.fill(8192);
    lastExpr.fill(127);
    int ons = 0, offs = 0, bends = 0, ccs = 0, redundant = 0, badOff = 0, maxBendDev = 0;
    int lowest = 127, highest = 0, restrikes = 0;
    std::map<int, int> perChannel;
    for (const auto& m : rec.midi) {
        const auto& b = m.bytes;
        const int type = b[0] & 0xF0, ch = b[0] & 0x0F;
        if (b[0] == 0xFA || b[0] == 0xFC) {
            lastBend.fill(8192);
            lastExpr.fill(127);
            continue;
        }
        CHECK(ch < 9);
        if (type == 0x90 && held[static_cast<size_t>(ch)] == b[1]) {
            restrikes++;  // the held note again: a new volume (MONO)
            CHECK(b[2] > 0);
        } else if (type == 0x90) {
            ons++;
            perChannel[ch]++;
            held[static_cast<size_t>(ch)] = b[1];
            lowest = std::min<int>(lowest, b[1]);
            highest = std::max<int>(highest, b[1]);
            CHECK(b[2] > 0);
        } else if (type == 0x80) {
            offs++;
            if (held[static_cast<size_t>(ch)] == b[1])
                held[static_cast<size_t>(ch)] = -1;
        } else if (type == 0xE0) {
            bends++;
            const int v = b[1] | (b[2] << 7);
            redundant += v == lastBend[static_cast<size_t>(ch)];
            lastBend[static_cast<size_t>(ch)] = v;
            maxBendDev = std::max(maxBendDev, std::abs(v - 8192));
        } else if (type == 0xB0) {
            ccs++;
            if (b[1] == 7) {
                redundant += b[2] == lastExpr[static_cast<size_t>(ch)];
                lastExpr[static_cast<size_t>(ch)] = b[2];
            }
        }
    }
    (void)badOff;
    std::printf("notes: %d on, %d off, %d volume restrikes, %d bends (max %+.2f semitones), %d CCs, notes %d..%d, %zu "
                "channels used\n",
                ons, offs, restrikes, bends, maxBendDev / 4096.0, ccs, lowest, highest, perChannel.size());
    CHECK(ons > 50);
    CHECK(offs >= ons - 9);  // every note ended (the stop sends offs for what was held)
    CHECK_EQ(redundant, 0);
    CHECK(maxBendDev <= 8192);
    CHECK(lowest >= 12 && highest <= 120);
    CHECK(perChannel.size() >= 2);
    for (int h : held)
        CHECK_EQ(h, -1);
}

void testSerialList()
{
    // just that it runs and gives names Open would take
    for (const auto& port : serial::SerialPort::List()) {
        CHECK(!port.name.empty());
        std::printf("serial port: %s\n", port.Label().c_str());
    }
    serial::SerialPort s;
    CHECK(!s.Open("/nonexistent/port", 2000000));
    CHECK(!s.LastError().empty());
    CHECK(!s.IsOpen());

#if defined(__linux__)
    // a pseudo-terminal stands in for the device: open at 2 Mbaud, write a packet, read it back
    const int master = posix_openpt(O_RDWR | O_NOCTTY);
    if (master >= 0 && grantpt(master) == 0 && unlockpt(master) == 0) {
        const std::string slave = ptsname(master);
        CHECK(s.Open(slave, 2000000));
        CHECK(s.IsOpen());
        const auto p = hw::MutePacket(1);
        CHECK(s.Write(p.data(), p.size()));
        uint8_t back[64] = {};
        size_t got = 0;
        for (int tries = 0; tries < 100 && got < p.size(); tries++) {
            const ssize_t n = read(master, back + got, sizeof back - got);
            if (n > 0)
                got += static_cast<size_t>(n);
        }
        CHECK_EQ(got, p.size());
        CHECK(std::equal(p.begin(), p.end(), back));
        s.Close();
        CHECK(!s.IsOpen());
        CHECK(s.Open(slave, 250000));  // not a Bxxx constant: termios2
        s.Close();
    }
    if (master >= 0)
        close(master);
#endif
}

} // namespace

// the AY voice controls (CC 112-117): mixer, exact level, the chip's noise and envelope
void testAyVoiceControls()
{
    NotesRig r(true);
    auto ccSent = [&](int ch, int n) -> int {
        for (const auto& b : r.out)
            if (b[0] == (0xB0 | ch) && b[1] == n)
                return b[2];
        return -1;
    };
    // tone + noise on A at level 3 (unreachable by velocity), noise period 9
    hw::ChipFrame f = toneFrame(60.0, 3, true);
    f.regs[7] = 0x36;  // tone A and noise A on
    f.regs[6] = 9;
    r.run(f);
    CHECK_EQ(ccSent(0, 112), 3);
    CHECK_EQ(ccSent(0, 113), 3);
    CHECK_EQ(ccSent(0, 114), hw::RescalePeriod(9, 1750000, 500000, 31));
    CHECK_EQ(ccSent(0, 7), -1);        // no expression games: the level is exact
    CHECK_EQ(ccSent(0, 17), -1);       // CC 17 writes all chips: not with CC 114
    CHECK(r.count(0x90) == 1);
    // the same again: nothing new
    f.trigger[0] = false;
    r.run(f);
    CHECK(r.out.empty() || (r.out.size() == 1 && r.out[0][0] == 0xE0));
    // level 2, then noise only (drums): still a note
    f.regs[8] = 2;
    r.run(f);
    CHECK_EQ(ccSent(0, 113), 2);
    f.regs[7] = 0x37;  // noise A only
    r.run(f);
    CHECK_EQ(ccSent(0, 112), 2);
    CHECK_EQ(r.count(0x80), 0);        // still held
    // the envelope as A's volume: CC 112 bit 4, the period (CC 115/116) and the shape (CC 117)
    f.regs[7] = 0x3E;
    f.regs[8] = 0x10;
    f.regs[11] = 0x34;
    f.regs[12] = 0x01;  // 0x134 at 1.75 MHz
    f.regs[13] = 12;
    f.envWritten = true;
    r.run(f);
    CHECK_EQ(ccSent(0, 112), 5);
    const int e = hw::RescalePeriod(0x134, 1750000, 500000, 16383);
    CHECK_EQ(ccSent(0, 115), e >> 7);
    CHECK_EQ(ccSent(0, 116), e & 0x7F);
    CHECK_EQ(ccSent(0, 117), 12);
    CHECK_EQ(ccSent(0, 75), -1);
    f.envWritten = false;
    r.run(f);
    CHECK_EQ(ccSent(0, 117), -1);      // R13 not written: no restart
    // chip 2's noise goes to its own first channel (6)
    hw::ChipFrame g = frame(2, 0, {});
    g.regs[7] = 0x37;
    g.regs[8] = 9;
    g.regs[6] = 20;
    g.trigger[0] = true;
    r.run(g);
    CHECK(ccSent(6, 114) >= 0);
    CHECK_EQ(ccSent(6, 112), 2);
}

int main(int argc, char** argv)
{
    std::string dir = argc > 1 ? argv[1] : VT_TEST_MODULES;

    testRescale();
    testPacket();
    testPitch();
    testNotes();
    testAyVoiceControls();
    testTiming();
    testThreaded();
    testSerialList();
    if (!dir.empty()) {
        testModuleRegisterStream(dir);
        testModuleEnvelope(dir);
        testModuleNotes(dir);
        testModulePlayClock(dir);
    } else {
        std::printf("SKIP module tests: no modules directory\n");
    }

    vt::VTModule::StopEventWorker();
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
