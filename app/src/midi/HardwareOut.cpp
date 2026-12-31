#include "midi/HardwareOut.h"

#include <vt/AY.h>
#include <vt/Pattern.h>
#include <vt/VTM.h>
#include <vt/VTModule.h>
#include <vt/WaveOutAPI.h>

#include <algorithm>
#include <cmath>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

// THE FIRMWARE. Both boards' serial players read 17-byte packets with no
// framing (a lost byte shifts every packet after it): byte 0 the chip (> 2
// dropped), bytes 1..14 R0..R13, masked to their fields and written.
//
// * YM2149F-TS-x3 (Ym2149Synth/YMPlayerSerial.cpp, built with YMPLAYER, on
//   by default): bytes 15 and 16 are the YM format's R14 / R15, the timer
//   counts of its special effects (SID voice, DigiDrum), started by flags in
//   R1 / R3 bits 4-5; we send none (0 there, 12-bit periods).
// * YM2149F-Pi3 (src/YMPlayerSerial.cpp, USE_YMPLAYER_SERIAL): bytes 15 and
//   16 ignored.
//
// The clock: 2 MHz on both. The board maker's TS-x3 MIDI firmware
// (Chiptune-Anamnesis/ym2149f-turbo-sound-x3) computes its notes with
// "YM_CLOCK_HZ = 2000000.0f; // 2 MHz crystal", as the Pi3's YM2149.h does;
// the 500 kHz in their READMEs and in a YM2149.h of the TS-x3's that nothing
// calls is stale. A setting, for other boards.
//
// Writing R13 restarts the envelope on a real YM2149, so the YM file format
// marks a frame that leaves the shape alone with R13 = 0xFF, and so do we.
// Both firmwares wrote it anyway (masked to 0x0F, shape 15), restarting the
// envelope every interrupt. Fixed in the TS-x3's (which also kept R8..R10's
// envelope-mode bit masked off, and let R7 turn its I/O ports to inputs);
// offered upstream for the Pi3's:
//
//     for (int i = 0; i < 14; ++i) {
//         if (i == 13 && buffer[14] == 0xFF) continue;   // shape unchanged
//         Ym.write(chip, i, buffer[i + 1] & regMask[i]);
//     }

namespace hw {

namespace {

constexpr int MidiChannels = 9;
constexpr size_t RingCapacity = 4096;  // ~27 s of 3 chips at 50 Hz

int clampInt(long long v, int lo, int hi) { return static_cast<int>(std::clamp<long long>(v, lo, hi)); }

uint8_t data7(int v) { return static_cast<uint8_t>(std::clamp(v, 0, 127)); }

} // namespace

// ===========================================================================
// Register stream

int RescalePeriod(int period, int fromClockHz, int toClockHz, int maxValue)
{
    if (period <= 0)
        return 0;  // 0 behaves as 1 on the chip either way
    if (fromClockHz <= 0 || toClockHz <= 0 || fromClockHz == toClockHz)
        return std::min(period, maxValue);
    // same frequency: f = clock / (16 * period), so period scales with the clock
    const long long v = std::llround(static_cast<double>(period) * toClockHz / fromClockHz);
    return clampInt(v, 1, maxValue);
}

std::array<uint8_t, PacketSize> EncodePacket(const ChipFrame& f, int deviceClockHz)
{
    std::array<uint8_t, PacketSize> p{};
    const auto& r = f.regs;
    p[0] = f.chip;
    for (int k = 0; k < 3; k++) {
        const int period = r[2 * k] | ((r[2 * k + 1] & 0x0F) << 8);
        const int dev = RescalePeriod(period, f.moduleClockHz, deviceClockHz, 0x0FFF);
        p[1 + 2 * k] = static_cast<uint8_t>(dev & 0xFF);
        p[2 + 2 * k] = static_cast<uint8_t>(dev >> 8);
    }
    p[7] = static_cast<uint8_t>(RescalePeriod(r[6] & 0x1F, f.moduleClockHz, deviceClockHz, 0x1F));
    p[8] = static_cast<uint8_t>(r[7] & 0x3F);
    p[9] = static_cast<uint8_t>(r[8] & 0x1F);
    p[10] = static_cast<uint8_t>(r[9] & 0x1F);
    p[11] = static_cast<uint8_t>(r[10] & 0x1F);
    const int env = RescalePeriod(r[11] | (r[12] << 8), f.moduleClockHz, deviceClockHz, 0xFFFF);
    p[12] = static_cast<uint8_t>(env & 0xFF);
    p[13] = static_cast<uint8_t>(env >> 8);
    p[14] = f.envWritten ? static_cast<uint8_t>(r[13] & 0x0F) : PacketEnvShapeUnchanged;
    p[15] = 0;
    p[16] = 0;
    return p;
}

std::array<uint8_t, PacketSize> MutePacket(int chip)
{
    std::array<uint8_t, PacketSize> p{};
    p[0] = static_cast<uint8_t>(chip);
    p[8] = 0x3F;  // tone and noise off on A, B, C; volumes (9..11) 0
    p[14] = PacketEnvShapeUnchanged;
    return p;
}

// ===========================================================================
// Notes

int NotesMapper::DeviceVolume(int velocity, int expression)
{
    // voice_manager.cpp noteOn(): velocityMin 2 + pow(vel / 127, 0.15) * 13;
    // updatePitchMod(): expr' = 127 - (127 - expr) * 0.3, vol * expr' / 127
    const double curve = std::pow(std::clamp(velocity, 0, 127) / 127.0, 0.15);
    const int volume = static_cast<int>(2.0 + curve * 13.0 + 0.5);
    const int effective = 127 - static_cast<int>((127 - std::clamp(expression, 0, 127)) * 0.3f);
    return (volume * effective + 63) / 127;
}

NotesMapper::Loudness NotesMapper::LoudnessFor(int level)
{
    static const std::array<Loudness, 16> table = [] {
        std::array<Loudness, 16> t{};
        for (int l = 0; l < 16; l++) {
            Loudness best{127, 127};
            int bestErr = 99;
            // CC 7 as high as possible, then the highest velocity: 15 is 127 / 127
            for (int e = 127; e >= 0; e--)
                for (int v = 127; v >= 1; v--) {
                    const int err = std::abs(DeviceVolume(v, e) - l);
                    if (err < bestErr) {
                        bestErr = err;
                        best = {v, e};
                    }
                }
            t[static_cast<size_t>(l)] = best;
        }
        return t;
    }();
    return table[static_cast<size_t>(std::clamp(level, 0, 15))];
}

double NotesMapper::PitchOf(int period, int clockHz)
{
    const double hz = static_cast<double>(clockHz) / (16.0 * std::max(period, 1));
    return 69.0 + 12.0 * std::log2(hz / 440.0);
}

void NotesMapper::SetOptions(int deviceClockHz, int octaveOffset, bool setMonoMode, bool sendNoise, bool sendEnvelope,
                             bool ayVoiceControls)
{
    ayVoiceControls_ = ayVoiceControls;
    deviceClockHz_ = deviceClockHz;
    octaveOffset_ = octaveOffset;
    setMonoMode_ = setMonoMode;
    sendNoise_ = sendNoise;
    sendEnvelope_ = sendEnvelope;
}

void NotesMapper::Reset()
{
    voices_ = {};
    noiseCC_ = envFreqCC_ = -1;
    chipNoise_ = {-1, -1, -1};
    chipEnvPeriod_ = {-1, -1, -1};
}

void NotesMapper::Start(const Send& send)
{
    // Start makes the firmware reset the controllers of channels 0..8
    // (bend centre, expression 127, portamento off...): our cache matches.
    const uint8_t start = 0xFA;
    send(&start, 1);
    Reset();
    if (setMonoMode_) {
        // CC 70: 64..95 = MONO (midi_handler.cpp; MIDI_CC_MAP.md's 85..127 is stale)
        const uint8_t m[3] = {0xB0, 70, 80};
        send(m, 3);
    }
    // the voice settings (CC 14-24, all voices) survive Start and CC 121: their
    // defaults, so the notes come out as the module has them (no detune or
    // octave shift, full volume, no ADSR or tremolo) whatever was set before
    static const uint8_t voiceDefaults[][2] = {{14, 64}, {15, 64}, {16, 127}, {18, 0}, {19, 0},
                                               {20, 127}, {21, 0}, {22, 0}};
    for (const auto& d : voiceDefaults) {
        const uint8_t m[3] = {0xB0, d[0], d[1]};
        send(m, 3);
    }
}

void NotesMapper::Stop(const Send& send)
{
    for (int ch = 0; ch < MidiChannels; ch++) {
        Voice& v = voices_[static_cast<size_t>(ch)];
        if (v.note >= 0) {
            const uint8_t off[3] = {static_cast<uint8_t>(0x80 | ch), static_cast<uint8_t>(v.note), 0};
            send(off, 3);
            v.note = -1;
        }
    }
    for (int ch = 0; ch < MidiChannels; ch++) {
        const uint8_t m[3] = {static_cast<uint8_t>(0xB0 | ch), 123, 0};
        send(m, 3);
    }
    const uint8_t stop = 0xFC;  // the firmware: panic, FX reset, controllers reset
    send(&stop, 1);
    Reset();
}

void NotesMapper::Panic(const Send& send)
{
    for (int ch = 0; ch < 16; ch++) {
        const uint8_t sound[3] = {static_cast<uint8_t>(0xB0 | ch), 120, 0};
        const uint8_t notes[3] = {static_cast<uint8_t>(0xB0 | ch), 123, 0};
        send(sound, 3);
        send(notes, 3);
    }
    const uint8_t stop = 0xFC;
    send(&stop, 1);
    Reset();
}

// The firmwares play notes 23 (B0) .. 108 (C8): others are moved by octaves,
// which can make a new note the held one's number (and a legato Note Off then
// stops it). Notes stay inside; the bend (+-2) reaches past the ends.
constexpr int DeviceNoteMin = 23, DeviceNoteMax = 108;

void NotesMapper::Process(const ChipFrame& f, const Send& send)
{
    if (f.chip > 2)
        return;
    const auto& r = f.regs;
    const int mixer = r[7];

    auto cc = [&](int ch, int controller, int value) {
        const uint8_t m[3] = {static_cast<uint8_t>(0xB0 | ch), static_cast<uint8_t>(controller), data7(value)};
        send(m, 3);
    };
    auto noteOn = [&](int ch, int note, int velocity) {
        const uint8_t m[3] = {static_cast<uint8_t>(0x90 | ch), data7(note), data7(std::max(velocity, 1))};
        send(m, 3);
    };
    auto noteOff = [&](int ch, int note) {
        const uint8_t m[3] = {static_cast<uint8_t>(0x80 | ch), data7(note), 0};
        send(m, 3);
    };
    auto bendTo = [&](int ch, Voice& v, double pitch, int note) {
        // the firmware: semitones = (value - 8192) / 8192 * 2
        const int value = clampInt(std::llround(8192.0 + (pitch - note) * 4096.0), 0, 16383);
        if (value != v.bend) {
            const uint8_t m[3] = {static_cast<uint8_t>(0xE0 | ch), static_cast<uint8_t>(value & 0x7F),
                                  static_cast<uint8_t>((value >> 7) & 0x7F)};
            send(m, 3);
            v.bend = value;
        }
    };
    auto exprTo = [&](int ch, Voice& v, int value) {
        if (value != v.expr) {
            cc(ch, 7, value);
            v.expr = value;
        }
    };

    bool noiseInUse = false, envInUse = false;

    for (int k = 0; k < 3; k++) {
        const int ch = f.chip * 3 + k;
        Voice& v = voices_[static_cast<size_t>(ch)];

        const int period = r[2 * k] | ((r[2 * k + 1] & 0x0F) << 8);
        const int amp = r[8 + k] & 0x1F;
        const bool envMode = (amp & 0x10) != 0;
        const int level = envMode ? 15 : (amp & 0x0F);
        const bool toneOn = (mixer & (1 << k)) == 0;
        const bool noiseOn = (mixer & (8 << k)) == 0;
        if (level > 0 && noiseOn)
            noiseInUse = true;
        if (envMode && (toneOn || noiseOn || ayVoiceControls_))
            envInUse = true;

        // Without the AY voice controls only tone is a note; noise-only
        // channels (drums) and silent ones are not. With them a voice sounds
        // with tone, noise or the envelope: its mixer and level say how.
        const bool sounding = ayVoiceControls_
                                  ? level > 0 && (toneOn || noiseOn || envMode) && (period > 0 || !toneOn) && !f.release[k]
                                  : toneOn && level > 0 && period > 0 && !f.release[k];
        if (!sounding) {
            if (v.note >= 0) {
                noteOff(ch, v.note);
                v.note = -1;
            }
            continue;
        }

        if (ayVoiceControls_) {
            // CC 112 and 113 before the note, so it starts as it should sound
            const int mix = (toneOn ? 1 : 0) | (noiseOn ? 2 : 0) | (envMode ? 4 : 0);
            if (mix != v.mixer) {
                cc(ch, 112, mix);
                v.mixer = mix;
            }
            if (level != v.level) {
                cc(ch, 113, level);
                v.level = level;
            }
            // noise only: the period isn't heard; the note held (or a C) gates it
            const double pitch = toneOn && period > 0 ? PitchOf(period, f.moduleClockHz) + 12.0 * octaveOffset_
                                 : v.note >= 0       ? v.note
                                                     : 60.0;
            const bool inReach = v.note >= 0 && std::abs(pitch - v.note) <= 2.0;
            if (v.note >= 0 && inReach && !f.trigger[k]) {
                bendTo(ch, v, pitch, v.note);
                continue;
            }
            const int note = clampInt(std::llround(pitch), DeviceNoteMin, DeviceNoteMax);
            if (v.note >= 0 && f.trigger[k]) {
                noteOff(ch, v.note);
                v.note = -1;
            }
            bendTo(ch, v, pitch, note);
            noteOn(ch, note, 127);
            v.velocity = 127;
            if (v.note >= 0 && v.note != note)
                noteOff(ch, v.note);
            v.note = note;
            continue;
        }

        const double pitch = PitchOf(period, f.moduleClockHz) + 12.0 * octaveOffset_;
        const bool inReach = v.note >= 0 && std::abs(pitch - v.note) <= 2.0;

        if (v.note >= 0 && inReach && !f.trigger[k]) {
            bendTo(ch, v, pitch, v.note);
            if (DeviceVolume(v.velocity, v.expr) != level) {
                // CC 7 if it reaches the volume from this velocity (it only
                // takes off up to 30%), else the note again at a new velocity:
                // in MONO a Note On on the held note just sets its volume
                int expr = -1;
                for (int e = 127; e >= 0 && expr < 0; e--)
                    if (DeviceVolume(v.velocity, e) == level)
                        expr = e;
                if (expr >= 0) {
                    exprTo(ch, v, expr);
                } else {
                    const Loudness l = LoudnessFor(level);
                    exprTo(ch, v, l.expression);
                    if (l.velocity != v.velocity) {
                        noteOn(ch, v.note, l.velocity);
                        v.velocity = l.velocity;
                    }
                }
            }
            continue;
        }

        const int note = clampInt(std::llround(pitch), DeviceNoteMin, DeviceNoteMax);
        const Loudness loud = LoudnessFor(level);
        if (v.note >= 0 && f.trigger[k]) {
            // a new note on the row: restart it
            noteOff(ch, v.note);
            v.note = -1;
        }
        bendTo(ch, v, pitch, note);
        exprTo(ch, v, loud.expression);
        noteOn(ch, note, loud.velocity);
        v.velocity = loud.velocity;
        if (v.note >= 0 && v.note != note)
            noteOff(ch, v.note);  // out of bend reach: legato to the new note (MONO: the off is ignored)
        v.note = note;
    }

    const int base = f.chip * 3;
    if (ayVoiceControls_) {
        // this chip's noise and envelope (CC 114-117, on its first channel)
        const size_t c = f.chip;
        if (noiseInUse) {
            const int n = RescalePeriod(r[6] & 0x1F, f.moduleClockHz, deviceClockHz_, 31);
            if (n != chipNoise_[c]) {
                cc(base, 114, n);
                chipNoise_[c] = n;
            }
        }
        if (envInUse) {
            const int e = RescalePeriod(r[11] | (r[12] << 8), f.moduleClockHz, deviceClockHz_, 16383);
            if (e != chipEnvPeriod_[c]) {
                cc(base, 115, e >> 7);
                cc(base, 116, e & 0x7F);
                chipEnvPeriod_[c] = e;
            }
        }
        // R13 restarts the envelope: only when the player wrote it
        if (f.envWritten)
            cc(base, 117, r[13] & 0x0F);
        return;
    }
    if (sendNoise_ && noiseInUse) {
        // CC 17: noise = value * 31 / 127; the smallest value that gives n
        const int n = RescalePeriod(r[6] & 0x1F, f.moduleClockHz, deviceClockHz_, 31);
        const int value = (n * 127 + 30) / 31;
        if (value != noiseCC_) {
            cc(base, 17, value);
            noiseCC_ = value;
        }
    }
    if (sendEnvelope_ && envInUse) {
        // CC 74: the firmware writes 127 - value to R11 (fine period only)
        const int e = RescalePeriod(r[11] | (r[12] << 8), f.moduleClockHz, deviceClockHz_, 127);
        const int value = 127 - e;
        if (value != envFreqCC_) {
            cc(base, 74, value);
            envFreqCC_ = value;
        }
        // CC 75 writes R13, which restarts the envelope: only when the player wrote it.
        // The firmware knows 4 shapes: <32 = 8 (\\\\), <64 = 10 (\/\/), <96 = 12 (////), else 14 (/\/\).
        if (f.envWritten) {
            const int shape = r[13] & 0x0F;
            int value75;
            if (shape == 10 || shape == 11)
                value75 = 48;
            else if (shape == 14)
                value75 = 112;
            else if ((shape >= 4 && shape <= 7) || shape == 12 || shape == 13 || shape == 15)
                value75 = 80;  // rising shapes
            else
                value75 = 16;  // falling shapes: 0..3, 8, 9
            cc(base, 75, value75);
        }
    }
}

// ===========================================================================
// HardwareOut

HardwareOut::HardwareOut(Transport& transport) : transport_(transport)
{
    ring_.resize(RingCapacity);
}

HardwareOut::~HardwareOut()
{
    if (attached_)
        DetachFromPlayer();
    stopThread();
    std::lock_guard lock(transportMutex_);
    if (running_)
        stopSequence();
    transport_.CloseSerial();
    transport_.CloseMidi();
}

HardwareConfig HardwareOut::Config() const
{
    std::lock_guard lock(transportMutex_);
    return config_;
}

std::string HardwareOut::LastError() const
{
    std::lock_guard lock(transportMutex_);
    return lastError_;
}

bool HardwareOut::Configure(const HardwareConfig& config, std::string& error)
{
    stopThread();
    capturing_ = false;
    clearQueue();

    bool ok = true;
    {
        std::lock_guard lock(transportMutex_);
        if (running_)
            stopSequence();
        transport_.CloseSerial();
        transport_.CloseMidi();
        config_ = config;
#if defined(__EMSCRIPTEN__)
        config_.threaded = false;
#endif
        notes_.SetOptions(config_.deviceClockHz, config_.octaveOffset, config_.setMonoMode, config_.sendNoise,
                          config_.sendEnvelope, config_.ayVoiceControls);
        notes_.Reset();
        lastError_.clear();

        error.clear();
        if (config_.mode == OutputMode::RegisterStream)
            ok = transport_.OpenSerial(config_.serialPort, config_.serialBaud, error);
        else if (config_.mode == OutputMode::Notes)
            ok = transport_.OpenMidi(config_.midiPort, error);
        if (!ok) {
            lastError_ = error;
            config_.mode = OutputMode::Off;
        }
    }

    if (config_.mode != OutputMode::Off) {
        capturing_ = enabled_.load();
        if (config_.threaded)
            startThread();
    }
    return ok;
}

void HardwareOut::SetEnabled(bool enabled)
{
    enabled_ = enabled;
    {
        std::lock_guard lock(transportMutex_);
        capturing_ = enabled && config_.mode != OutputMode::Off;
        if (!enabled) {
            clearQueue();
            if (running_)
                stopSequence();
        }
    }
}

void HardwareOut::Panic()
{
    clearQueue();
    std::lock_guard lock(transportMutex_);
    running_ = false;
    if (config_.mode == OutputMode::RegisterStream) {
        for (int chip = 0; chip < 3; chip++) {
            const auto p = MutePacket(chip);
            sendSerial(p.data(), p.size());
        }
    } else if (config_.mode == OutputMode::Notes) {
        notes_.Panic([this](const uint8_t* b, size_t n) { sendMidi(b, n); });
    }
    std::lock_guard clock(clockMutex_);
    wallAnchored_ = false;
}

// --- the player --------------------------------------------------------------

void HardwareOut::AttachToPlayer()
{
    auto lock = vt::WaveOutAPI::LockAudio();
    vt::AY::RegisterEvent = [this](const vt::RegisterEventArgs& e) { Capture(e); };
    attached_ = true;
}

void HardwareOut::DetachFromPlayer()
{
    auto lock = vt::WaveOutAPI::LockAudio();
    vt::AY::RegisterEvent = nullptr;
    attached_ = false;
}

void HardwareOut::Capture(const vt::RegisterEventArgs& e)
{
    // Runs in AY::MakeBuffer, right after the player computed this chip's
    // registers for the interrupt and before the synthesizer consumed them.
    using namespace vt;
    const int chip = e.ChipIndex;
    if (chip < 0 || chip > 2)
        return;

    // Which of the ENVELOPE writes are new: libvt works it out as it raises
    // the event (AY::MakeBuffer), for everyone listening.
    const bool envWritten = e.EnvWritten;

    // Rows: a line was interpreted this interrupt if the player's line moved
    // or its delay counter was just reloaded.
    const vt::PlayArgs& pa = VTModule::PlayArgs[static_cast<size_t>(chip)];
    const std::array<int, 3> line{pa.PositionIndex, pa.PatternIndex, pa.LineIndex};
    const bool lineMoved = line != lastLine_[static_cast<size_t>(chip)];
    lastLine_[static_cast<size_t>(chip)] = line;

    if (!capturing_.load(std::memory_order_relaxed) || WaveOutAPI::Exporting || WaveOutAPI::ExportStarted)
        return;

    ChipFrame f;
    f.chip = static_cast<uint8_t>(chip);
    f.chipCount = static_cast<uint8_t>(std::clamp(AY::ChipCount, 1, 3));
    f.envWritten = envWritten;
    f.regs = e.Registers;
    f.moduleClockHz = AY::AYFreq > 0 ? AY::AYFreq : AY::AYFreqDefault;
    // The block being rendered starts at the end of what Render has handed
    // out; BufferPosition frames of it are done, this interrupt starts there.
    f.streamFrame = WaveOutAPI::TotalSamplesRendered() + static_cast<uint64_t>(std::max(WaveOutAPI::BufferPosition, 0));

    const bool processed = lineMoved || (pa.DelayCount == pa.Delay && !VTModule::UnlimitedDelay);
    if (AY::PlayMode != PlayModes::PlayLine && processed && pa.PatternIndex >= 0 && pa.LineIndex > 0) {
        const VTM* vtm = AY::PlayingModule[static_cast<size_t>(chip)];
        const Pattern* pattern = vtm && static_cast<size_t>(pa.PatternIndex) < vtm->Patterns.size()
                                     ? vtm->Patterns[static_cast<size_t>(pa.PatternIndex)].get()
                                     : nullptr;
        if (pattern && pa.LineIndex - 1 < static_cast<int>(pattern->Lines.size())) {
            const Line& l = pattern->Lines[static_cast<size_t>(pa.LineIndex - 1)];
            for (int k = 0; k < 3; k++) {
                const ChannelLine& c = l.Channel[static_cast<size_t>(k)];
                f.trigger[static_cast<size_t>(k)] = c.Note >= 0 && c.AdditionalCommand.Number != 3;
                f.release[static_cast<size_t>(k)] = c.Note == -2;
            }
        }
    }

    sampleRate_.store(WaveOutAPI::SampleRate > 0 ? WaveOutAPI::SampleRate : 44100, std::memory_order_relaxed);
    Enqueue(f);
}

void HardwareOut::PlaybackEnded()
{
    if (!capturing_.load())
        return;
    // Silence starts at the end of what Render has handed out; frames of the
    // block that was being played out past it were thrown away.
    const uint64_t end = vt::WaveOutAPI::TotalSamplesRendered();
    std::lock_guard lock(queueMutex_);
    while (count_ > 0) {
        const ChipFrame& last = ring_[(head_ + count_ - 1) % ring_.size()];
        if (last.kind == ChipFrame::Kind::Registers && last.streamFrame >= end)
            count_--;
        else
            break;
    }
    ChipFrame marker;
    marker.kind = ChipFrame::Kind::End;
    marker.streamFrame = end;
    if (count_ < ring_.size()) {
        ring_[(head_ + count_) % ring_.size()] = marker;
        count_++;
    } else {
        dropped_++;
    }
}

void HardwareOut::Enqueue(const ChipFrame& frame)
{
    std::lock_guard lock(queueMutex_);
    if (count_ >= ring_.size()) {
        dropped_++;
        return;
    }
    ring_[(head_ + count_) % ring_.size()] = frame;
    count_++;
}

size_t HardwareOut::Pending() const
{
    std::lock_guard lock(queueMutex_);
    return count_;
}

void HardwareOut::clearQueue()
{
    std::lock_guard lock(queueMutex_);
    head_ = count_ = 0;
}

// --- the clock -----------------------------------------------------------------

void HardwareOut::SetAudioClock(std::function<uint64_t()> audibleFrame)
{
    std::lock_guard lock(clockMutex_);
    clockFn_ = std::move(audibleFrame);
    clockSource_ = clockFn_ ? ClockSource::Callback : ClockSource::Wall;
    estValid_ = false;
}

void HardwareOut::UseWallClock()
{
    std::lock_guard lock(clockMutex_);
    clockFn_ = nullptr;
    clockSource_ = ClockSource::Wall;
    wallAnchored_ = false;
}

void HardwareOut::Pump(uint64_t audibleFrame)
{
    {
        std::lock_guard lock(clockMutex_);
        if (clockSource_ != ClockSource::Pumped) {
            clockSource_ = ClockSource::Pumped;
            clockFn_ = nullptr;
            estValid_ = false;
        }
    }
    pumped_.store(audibleFrame);

    bool threaded;
    {
        std::lock_guard lock(transportMutex_);
        threaded = config_.threaded && thread_.joinable();
    }
    if (!threaded) {
        // Released on this thread, at the value given (no smoothing: the
        // caller's clock is the clock).
        std::lock_guard lock(transportMutex_);
        releaseDue(audibleFrame);
    }
}

uint64_t HardwareOut::estimateAudible(std::chrono::steady_clock::time_point now)
{
    std::lock_guard lock(clockMutex_);
    const double rate = sampleRate_.load(std::memory_order_relaxed);

    if (clockSource_ == ClockSource::Wall) {
        if (!wallAnchored_) {
            // anchor on the first frame waiting: it plays now
            std::lock_guard q(queueMutex_);
            if (count_ == 0)
                return 0;
            wallFrame_ = ring_[head_].streamFrame;
            wallTime_ = now;
            wallAnchored_ = true;
        }
        const double dt = std::chrono::duration<double>(now - wallTime_).count();
        return wallFrame_ + static_cast<uint64_t>(std::max(0.0, dt * rate));
    }

    // Callback / Pumped: SDL's queue drains a device period at a time, so the
    // reading is a staircase. Run a clock at the sample rate and pull it
    // gently towards the readings (time constant ~125 ms); jump on a big
    // difference (start, seek, underrun). Never go backwards.
    const uint64_t reading = clockSource_ == ClockSource::Callback ? (clockFn_ ? clockFn_() : 0) : pumped_.load();
    if (!estValid_) {
        est_ = static_cast<double>(reading);
        estTime_ = now;
        estValid_ = true;
    } else {
        const double dt = std::chrono::duration<double>(now - estTime_).count();
        estTime_ = now;
        est_ += dt * rate;
        const double err = static_cast<double>(reading) - est_;
        if (std::abs(err) > rate * 0.25)
            est_ = static_cast<double>(reading);
        else
            est_ += err * std::min(1.0, dt * 8.0);
    }
    const uint64_t out = static_cast<uint64_t>(std::max(0.0, est_));
    estOut_ = std::max(estOut_, out);
    if (out + static_cast<uint64_t>(rate) < estOut_)
        estOut_ = out;  // the stream restarted from far back: follow it
    return estOut_;
}

void HardwareOut::releaseDue(uint64_t audible)
{
    const int rate = sampleRate_.load(std::memory_order_relaxed);
    const uint64_t latency = static_cast<uint64_t>(std::max(config_.latencyMs, 0)) * static_cast<uint64_t>(rate) / 1000;

    for (;;) {
        ChipFrame f;
        {
            std::lock_guard lock(queueMutex_);
            if (count_ == 0)
                break;
            const ChipFrame& front = ring_[head_];
            if (front.streamFrame + latency > audible)
                break;
            f = front;
            head_ = (head_ + 1) % ring_.size();
            count_--;
        }
        handle(f);
        lastReleasedFrame_ = f.streamFrame;
    }

    // Nothing for half a second past the last interrupt (playback stopped
    // without PlaybackEnded, or the renderer stalled): stop the device.
    // (Lock order: transportMutex_, clockMutex_, queueMutex_.)
    if (running_ && audible > lastReleasedFrame_ + latency + static_cast<uint64_t>(rate / 2) && Pending() == 0) {
        stopSequence();
        std::lock_guard clock(clockMutex_);
        wallAnchored_ = false;
    }
}

void HardwareOut::handle(const ChipFrame& f)
{
    if (config_.mode == OutputMode::Off)
        return;
    if (f.kind == ChipFrame::Kind::End) {
        if (running_)
            stopSequence();
        std::lock_guard clock(clockMutex_);
        wallAnchored_ = false;
        return;
    }
    if (!running_ || f.chipCount != runningChips_)
        startSequence(f.chipCount);

    if (config_.mode == OutputMode::RegisterStream) {
        const auto p = EncodePacket(f, config_.deviceClockHz);
        sendSerial(p.data(), p.size());
    } else {
        notes_.Process(f, [this](const uint8_t* b, size_t n) { sendMidi(b, n); });
    }
}

void HardwareOut::startSequence(int chipCount)
{
    if (config_.mode == OutputMode::RegisterStream) {
        // chips the module doesn't use: silence whatever they held
        for (int chip = chipCount; chip < 3; chip++) {
            const auto p = MutePacket(chip);
            sendSerial(p.data(), p.size());
        }
    } else if (config_.mode == OutputMode::Notes && !running_) {
        notes_.Start([this](const uint8_t* b, size_t n) { sendMidi(b, n); });
    }
    running_ = true;
    runningChips_ = chipCount;
}

void HardwareOut::stopSequence()
{
    if (config_.mode == OutputMode::RegisterStream) {
        for (int chip = 0; chip < 3; chip++) {
            const auto p = MutePacket(chip);
            sendSerial(p.data(), p.size());
        }
    } else if (config_.mode == OutputMode::Notes) {
        notes_.Stop([this](const uint8_t* b, size_t n) { sendMidi(b, n); });
    }
    running_ = false;
    runningChips_ = 0;
}

void HardwareOut::sendSerial(const uint8_t* data, size_t size)
{
    if (!transport_.WriteSerial(data, size))
        lastError_ = "Serial write failed";
}

void HardwareOut::sendMidi(const uint8_t* data, size_t size) { transport_.SendMidi(data, size); }

// --- the release thread ----------------------------------------------------------

void HardwareOut::startThread()
{
    if (thread_.joinable())
        return;
    quit_ = false;
    thread_ = std::thread([this] { threadMain(); });
}

void HardwareOut::stopThread()
{
    if (!thread_.joinable())
        return;
    quit_ = true;
    thread_.join();
}

void HardwareOut::threadMain()
{
#if defined(_WIN32)
    // Sleep(1) is a whole scheduler tick (15.6 ms) unless the timer runs
    // fast; a high-resolution waitable timer (Windows 10 1803+) gets ~1 ms.
    // (Looked up at run time: older MinGW headers don't declare it.)
    using CreateTimerEx = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, LPCWSTR, DWORD, DWORD);
    constexpr DWORD highResolution = 0x00000002;  // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
    constexpr DWORD timerAllAccess = 0x001F0003;  // TIMER_ALL_ACCESS
    HANDLE timer = nullptr;
    if (HMODULE kernel = GetModuleHandleW(L"kernel32.dll"))
        if (auto create = reinterpret_cast<CreateTimerEx>(
                reinterpret_cast<void*>(GetProcAddress(kernel, "CreateWaitableTimerExW"))))
            timer = create(nullptr, nullptr, highResolution, timerAllAccess);
    if (!timer)
        timer = CreateWaitableTimerW(nullptr, TRUE, nullptr);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
#endif

    while (!quit_.load()) {
        const uint64_t audible = estimateAudible(std::chrono::steady_clock::now());
        {
            std::lock_guard lock(transportMutex_);
            releaseDue(audible);
        }
#if defined(_WIN32)
        if (timer) {
            LARGE_INTEGER due;
            due.QuadPart = -10000;  // 1 ms, relative, in 100 ns units
            SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
            WaitForSingleObject(timer, 5);
            continue;
        }
#endif
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

#if defined(_WIN32)
    if (timer)
        CloseHandle(timer);
#endif
}

} // namespace hw
