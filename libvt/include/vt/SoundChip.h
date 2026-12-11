// libvt: the integer AY/YM emulation of one sound chip (port of
// LibVT/AY/SoundChip.cs), used by render engines 0 and 1.
//
// Counter32, Counter64 and Noise were [StructLayout(LayoutKind.Explicit)]
// unions in C#. They hold their raw little-endian bytes here and the fields
// are accessors doing the shifts and masks, so overlapping fields behave as
// they did: Counter64.Hi is the 32 bits at byte offset 2 (it overlaps both
// halves of Lo/Re), and Noise.Value is the 32 bits at byte offset 2 of a
// 6-byte struct whose first 4 bytes are Seed.
#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace vt {

enum class SpecType {
    ChannelA = 0,
    ChannelB = 1,
    ChannelC = 2,
    Envelope = 3,
    Notes = 4,
    NotesAndEnvelope = 5
};

class AYRegisters {
public:
    uint16_t ToneA = 0;
    uint16_t ToneB = 0;
    uint16_t ToneC = 0;
    uint8_t Noise = 0;
    uint8_t Mixer = 0;
    uint8_t AmplitudeA = 0;
    uint8_t AmplitudeB = 0;
    uint8_t AmplitudeC = 0;
    uint16_t Envelope = 0;

    void Clear();

    // The 14 AY registers R0..R13 (C# property Bytes). R13 is the last shape
    // written, even after it has been consumed (GetEnvType() is then 0xFF).
    std::array<uint8_t, 14> Bytes() const;

    // C# property EnvType: 0xFF means "no new shape since the last read",
    // which writing 0xFF sets without losing the stored shape.
    uint8_t GetEnvType() const { return _envTypeRepeat ? static_cast<uint8_t>(0xFF) : _envType; }
    void SetEnvType(uint8_t value);

private:
    uint8_t _envType = 0;
    bool _envTypeRepeat = false;
};

// [FieldOffset(0)] ushort Lo; [FieldOffset(2)] ushort Hi; [FieldOffset(0)] uint Re.
struct Counter32 {
    uint32_t Re = 0;

    uint16_t Lo() const { return static_cast<uint16_t>(Re); }
    uint16_t Hi() const { return static_cast<uint16_t>(Re >> 16); }
    void SetLo(uint16_t v) { Re = (Re & 0xFFFF0000u) | v; }
    void SetHi(uint16_t v) { Re = (Re & 0x0000FFFFu) | (static_cast<uint32_t>(v) << 16); }
};

// [FieldOffset(0)] int Lo; [FieldOffset(2)] int Hi; [FieldOffset(0)] long Re.
// Hi is bytes 2..5: writing it keeps bytes 0..1 and 6..7.
struct Counter64 {
    uint64_t Raw = 0;

    int32_t Lo() const { return static_cast<int32_t>(static_cast<uint32_t>(Raw)); }
    int32_t Hi() const { return static_cast<int32_t>(static_cast<uint32_t>(Raw >> 16)); }
    int64_t Re() const { return static_cast<int64_t>(Raw); }
    void SetLo(int32_t v) { Raw = (Raw & 0xFFFFFFFF00000000ull) | static_cast<uint32_t>(v); }
    void SetHi(int32_t v)
    {
        Raw = (Raw & ~(0xFFFFFFFFull << 16)) | (static_cast<uint64_t>(static_cast<uint32_t>(v)) << 16);
    }
    void SetRe(int64_t v) { Raw = static_cast<uint64_t>(v); }
};

// [FieldOffset(0)] uint Seed; [FieldOffset(0)] ushort Lo; [FieldOffset(2)] uint Value.
// The struct is 6 bytes: Value's top 16 bits are bytes 4..5, which only
// Value itself writes.
struct Noise {
    uint64_t Raw = 0; // low 48 bits used

    uint32_t Seed() const { return static_cast<uint32_t>(Raw); }
    uint16_t Lo() const { return static_cast<uint16_t>(Raw); }
    uint32_t Value() const { return static_cast<uint32_t>(Raw >> 16); }
    void SetSeed(uint32_t v) { Raw = (Raw & 0xFFFF00000000ull) | v; }
    void SetLo(uint16_t v) { Raw = (Raw & 0xFFFFFFFF0000ull) | v; }
    void SetValue(uint32_t v) { Raw = (Raw & 0xFFFFull) | (static_cast<uint64_t>(v) << 16); }
};

class SoundChip {
public:
    using EnvTypeDelegate = void (SoundChip::*)();

    vt::AYRegisters AYRegisters;
    bool FirstPeriod = false;
    int Amplitude = 0;
    Counter32 ToneCounterA;
    Counter32 ToneCounterB;
    Counter32 ToneCounterC;
    Counter32 NoiseCounter;
    Counter64 EnvelopeCounter;
    int ToneA = 0;
    int ToneB = 0;
    int ToneC = 0;
    vt::Noise Noise;
    EnvTypeDelegate EnvType = nullptr;
    bool ToneEnvA = false;
    bool ToneEnvB = false;
    bool ToneEnvC = false;
    bool NoiseEnvA = false;
    bool NoiseEnvB = false;
    bool NoiseEnvC = false;
    bool EnvelopeEnvA = false;
    bool EnvelopeEnvB = false;
    bool EnvelopeEnvC = false;

private:
    static constexpr int SpecBands = 42;
    static constexpr int SpecRange = 1000;
    static constexpr float SpecDecay = 0.12f;
    static constexpr float VUDecay = 0.06f;

public:
    std::array<float, 3> VULevel{};
    std::array<float, SpecBands> SpecLevels{};
    std::array<SpecType, SpecBands> SpecTypes{};

    SpecType Spectrum = SpecType::NotesAndEnvelope;

    SoundChip() = default;

    void EnvType_0_3__9();
    void EnvType_4_7__15();
    void EnvType_8();
    void EnvType_10();
    void EnvType_11();
    void EnvType_12();
    void EnvType_13();
    void EnvType_14();

    void Synthesizer_Logic_Q();
    void Synthesizer_Logic_P();

    void SetMixerRegister(uint8_t value);
    void SetEnvelopeRegister(uint8_t value);
    void SetAmplitudeA(uint8_t value);
    void SetAmplitudeB(uint8_t value);
    void SetAmplitudeC(uint8_t value);

    void Synthesizer_Mixer_Q(int& levelL, int& levelR);
    void Synthesizer_Mixer_Q_Mono(int& levelL);

    void ClearSpec();
    void UpdateSpec();
    void SpecAdd(int hz, int level, SpecType type);
    void SpecAddNote(int note, int level, SpecType type);
    void SpecAddAY(int ayClock);

    void ClearRegisters();

    std::string ToString() const;

private:
    void SpecAddAtBand(int off, int level, SpecType type);
};

} // namespace vt
