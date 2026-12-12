// libvt: the AY/YM player core (port of LibVT/AY/AY.cs): level tables, the
// sample synthesizers of the three render engines, and the per-interrupt
// glue (MakeBuffer) between the module player (VTModule) and the chips.
//
// Static state, as in C#. Everything that the render path touches is
// guarded by WaveOutAPI's audio mutex while playback is running: call the
// setters below from the UI thread either while nothing plays, or the way
// the C# code did (they stop/reset playback around their changes
// themselves), or hold WaveOutAPI::LockAudio() around them.
#pragma once

#include "vt/Ayumi.h"
#include "vt/Constants.h"
#include "vt/SoundChip.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace vt {

class VTM;

class RegisterEventArgs {
public:
    int ChipIndex;
    std::array<uint8_t, 14> Registers;
    int SlotUs;
    int64_t PlayAtUs; // absolute target time in µs (on AY::SongClock)
    // The player wrote the envelope shape this interrupt (Registers[13]), which
    // restarts the envelope on a real chip. When false Registers[13] is only the
    // current shape: a chip must not be sent it again.
    bool EnvWritten;

    RegisterEventArgs(int chipIndex, const std::array<uint8_t, 14>& registers, int slotUs, int64_t playAtUs,
                      bool envWritten = false)
        : ChipIndex(chipIndex), Registers(registers), SlotUs(slotUs), PlayAtUs(playAtUs), EnvWritten(envWritten)
    {
    }

    std::string ToString() const;
};

// [FieldOffset(0)] ushort Lo; [FieldOffset(2)] ushort Hi; [FieldOffset(0)] uint Re.
struct Tik {
    uint32_t Re = 0;

    uint16_t Lo() const { return static_cast<uint16_t>(Re); }
    uint16_t Hi() const { return static_cast<uint16_t>(Re >> 16); }
    void SetLo(uint16_t v) { Re = (Re & 0xFFFF0000u) | v; }
    void SetHi(uint16_t v) { Re = (Re & 0x0000FFFFu) | (static_cast<uint32_t>(v) << 16); }
};

// [FieldOffset(0)] uint Lo; [FieldOffset(4)] uint Hi; [FieldOffset(0)] long Re.
struct TikCount {
    uint64_t Raw = 0;

    uint32_t Lo() const { return static_cast<uint32_t>(Raw); }
    uint32_t Hi() const { return static_cast<uint32_t>(Raw >> 32); }
    int64_t Re() const { return static_cast<int64_t>(Raw); }
    void SetLo(uint32_t v) { Raw = (Raw & 0xFFFFFFFF00000000ull) | v; }
    void SetHi(uint32_t v) { Raw = (Raw & 0x00000000FFFFFFFFull) | (static_cast<uint64_t>(v) << 32); }
    void SetRe(int64_t v) { Raw = static_cast<uint64_t>(v); }
};

// Available sound chips
enum class ChipType {
    None,
    AY,
    YM
};

enum class PlayModes {
    PlayModule,
    PlayPattern,
    PlayLine
};

class AY {
public:
    static constexpr int AYFreqDefault = 1750000; // 1773400;
    static constexpr int InterruptFreqDefault = 48828; // 50000;
    static constexpr int NumberOfChannelsDefault = 2;
    static constexpr int SampleRateDefault = 44100;
    static constexpr int SampleBitDefault = 16;
    static constexpr int IndexA_L_Default = 255;
    static constexpr int IndexA_R_Default = 13;
    static constexpr int IndexB_L_Default = 170;
    static constexpr int IndexB_R_Default = 170;
    static constexpr int IndexC_L_Default = 13;
    static constexpr int IndexC_R_Default = 255;
    static constexpr int StdChannelsAllocationDefault = 1;
    static constexpr int FilterLengthDefault = 32; // powers of 2

    // Writes one block of interleaved PCM into the buffer (the C# delegate
    // took the byte[] of one OpenAL buffer: WaveOutAPI::BufferLength frames).
    using SynthesizerDelegate = void (*)(uint8_t* buf);

    inline static int FilterLength = FilterLengthDefault;
    inline static bool FilterEnabled = false;
    inline static std::vector<int> FilterKernel;
    inline static std::vector<int> DelayLineL;
    inline static std::vector<int> DelayLineR;
    inline static int FilterIndex = 0;
    inline static PlayModes PlayMode = PlayModes::PlayModule;
    inline static int DCType = 1;
    inline static int DCCutOff = 3;
    inline static int ChipCount = MaxSoundChipCount; // Sound chip parameters
    inline static std::array<std::unique_ptr<vt::SoundChip>, MaxSoundChipCount> SoundChip;
    inline static std::array<std::unique_ptr<Ayumi>, MaxSoundChipCount> AyumiChip;
    // Parameters for all sound chips
    inline static uint8_t IndexA_L = 0;
    inline static uint8_t IndexA_R = 0;
    inline static uint8_t IndexB_L = 0;
    inline static uint8_t IndexB_R = 0;
    inline static uint8_t IndexC_L = 0;
    inline static uint8_t IndexC_R = 0;
    inline static ChipType EmulatingChip = ChipType::AY;
    inline static int AYFreq = 0;
    inline static std::array<int, 32> LevelA_L{};
    inline static std::array<int, 32> LevelA_R{};
    inline static std::array<int, 32> LevelB_L{};
    inline static std::array<int, 32> LevelB_R{};
    inline static std::array<int, 32> LevelC_L{};
    inline static std::array<int, 32> LevelC_R{};
    inline static int ChannelL = 0;
    inline static int ChannelR = 0;
    inline static uint8_t TickCounter = 0;
    inline static vt::Tik Tik;
    inline static int DelayInTiks = 0;
    inline static uint32_t CurrentTik = 0;
    inline static vt::TikCount TikCount;
    inline static bool IntFlag = false;
    inline static uint32_t AYTiksInInterrupt = 0;
    inline static SynthesizerDelegate Synthesizer = nullptr;
    inline static int StdChannelsAllocation = 0;
    inline static std::array<bool, MaxSoundChipCount> RealEnd{};
    inline static VTM* ActiveModule = nullptr;
    inline static std::array<VTM*, MaxSoundChipCount> PlayingModule{};
    inline static int PlayingModuleCount = 0;
    inline static bool RealEndAll = false;
    inline static bool LoopAllowed = false;
    inline static bool IsFinished = false;
    inline static int RenderEngine = 2;

    // C# Stopwatch SongClock: restarted when playback starts. RegisterEvent
    // timestamps (PlayAtUs) count from it.
    inline static std::chrono::steady_clock::time_point SongClock = std::chrono::steady_clock::now();
    inline static int SlotUs = 0;
    // Restarts SongClock and the PlayAtUs count with it (playback start).
    static void RestartSongClock()
    {
        SongClock = std::chrono::steady_clock::now();
        _nextPlayUs = 0;
    }

    // Raised from MakeBuffer, i.e. on the thread that calls
    // WaveOutAPI::Render (the audio callback), once per chip and interrupt,
    // with the chip's registers and the wall-clock time (on SongClock) at
    // which a real chip should be given them. It is rendered ahead of the
    // audio by up to the buffering latency, as in C#. For plugins / serial
    // or hardware AY output: the handler must not block (queue the frame and
    // pace it on a thread of its own, as the C# YmPlayer and SerialOut did).
    inline static std::function<void(const RegisterEventArgs&)> RegisterEvent;

    // Two amplitude tables of sound chips (c) Introspec
    static constexpr std::array<uint16_t, 16> Amplitudes_AY = {
        0x0000, 0x028F, 0x03B3, 0x0564, 0x07DC, 0x0BA9, 0x1083, 0x1B7C, 0x2068, 0x347A, 0x4ACE,
        0x5F72, 0x7E16, 0xA2A4, 0xCE3A, 0xFFFF
    };

    static constexpr std::array<uint16_t, 32> Amplitudes_YM = {
        0x0000, 0x0000, 0x0131, 0x01FA, 0x02CE, 0x0393, 0x045A, 0x0520, 0x063D, 0x079A, 0x08FA,
        0x0A57, 0x0C6D, 0x0EEF, 0x116C, 0x13E9, 0x17AF, 0x1C70, 0x2137, 0x2603, 0x2D3A, 0x3628,
        0x3F13, 0x47F6, 0x556F, 0x6682, 0x77A6, 0x88D0, 0xA29A, 0xC20C, 0xE142, 0xFFFF
    };

    static int NoiseGenerator(int seed);
    static int ApplyFilter(int level, std::vector<int>& delayLine);
    static void InitPlayGrid();
    static void FillPlayGrid();
    static void SetAyumiRegisters(Ayumi& ayumi, AYRegisters& regs);

    static void Synthesizer_Stereo16(uint8_t* buffer);
    static void Synthesizer_Stereo8(uint8_t* buffer);
    static void OutputRegisters(const AYRegisters& regs);
    static void Synthesizer_Ayumi(uint8_t* buffer);
    static void Synthesizer_Mono16(uint8_t* buffer);
    static void Synthesizer_Mono8(uint8_t* buffer);
    static void Synthesizer_Stereo16_P(uint8_t* buffer);
    static void Synthesizer_Stereo8_P(uint8_t* buffer);
    static void Synthesizer_Mono16_P(uint8_t* buffer);
    static void Synthesizer_Mono8_P(uint8_t* buffer);

    static void UpdatePanoram();
    static void FrameSynthesizer(uint8_t* buf);
    static void ClearRegisters();
    static void ClearSpec();
    static void UpdateSpec();
    static void UpdateSpec(int chip);
    static void Get_Registers();

    // Fills one buffer of WaveOutAPI::BufferLength frames (or fewer, when
    // all modules have ended: WaveOutAPI::BufferPosition tells how many).
    static void MakeBuffer(uint8_t* buf);

    static void CalculateLevelTables();
    static void SetDefault(int samRate, int nChan, int samBit);
    static std::string ToggleChanMode();
    static std::string SetStdChannelsAllocation(int ca);
    static void SetIntFreq(int frequency);
    static void SetSampleRate(int sampleRate);
    static void SetBuffers(int length, int numberOfBuffers);
    static void SetBitRate(int sampleBit);
    static void SetNChans(int numberOfChannels);
    static void Set_Engine(int engineIndex);
    static void SetAYFreq(int frequency);
    static void CalcFiltCoefs();
    static void SetFilter(bool filt, int m);

private:
    inline static int64_t _nextPlayUs = 0; // initialised on first call
};

} // namespace vt
