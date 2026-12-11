// libvt: port of LibVT/AY/SoundChip.cs.
#include "vt/SoundChip.h"

#include "vt/AY.h"
#include "vt/VTModule.h"

#include <algorithm>

namespace vt {

// --------------------------------------------------------------------------
// AYRegisters

void AYRegisters::Clear()
{
    ToneA = 0;
    ToneB = 0;
    ToneC = 0;
    Noise = 0;
    Mixer = 0;
    AmplitudeA = 0;
    AmplitudeB = 0;
    AmplitudeC = 0;
    Envelope = 0;
    SetEnvType(0);
    _envTypeRepeat = false;
}

std::array<uint8_t, 14> AYRegisters::Bytes() const
{
    return {
        static_cast<uint8_t>(ToneA & 0xFF),
        static_cast<uint8_t>(ToneA >> 8),
        static_cast<uint8_t>(ToneB & 0xFF),
        static_cast<uint8_t>(ToneB >> 8),
        static_cast<uint8_t>(ToneC & 0xFF),
        static_cast<uint8_t>(ToneC >> 8),
        Noise,
        Mixer,
        AmplitudeA,
        AmplitudeB,
        AmplitudeC,
        static_cast<uint8_t>(Envelope & 0xFF),
        static_cast<uint8_t>(Envelope >> 8),
        _envType,
    };
}

void AYRegisters::SetEnvType(uint8_t value)
{
    if (value == 0xFF)
        _envTypeRepeat = true;
    else {
        _envType = value;
        _envTypeRepeat = false;
    }
}

// --------------------------------------------------------------------------
// Envelope shapes

void SoundChip::EnvType_0_3__9()
{
    if (FirstPeriod) {
        if (--Amplitude == 0)
            FirstPeriod = false;
    }
}

void SoundChip::EnvType_4_7__15()
{
    if (FirstPeriod) {
        if (++Amplitude == 32) {
            FirstPeriod = false;
            Amplitude = 0;
        }
    }
}

void SoundChip::EnvType_8()
{
    Amplitude = (Amplitude - 1) & 31;
}

void SoundChip::EnvType_10()
{
    if (FirstPeriod) {
        if (--Amplitude < 0) {
            FirstPeriod = false;
            Amplitude = 0;
        }
    } else {
        if (++Amplitude == 32) {
            FirstPeriod = true;
            Amplitude = 31;
        }
    }
}

void SoundChip::EnvType_11()
{
    if (FirstPeriod) {
        if (--Amplitude < 0) {
            FirstPeriod = false;
            Amplitude = 31;
        }
    }
}

void SoundChip::EnvType_12()
{
    Amplitude = (Amplitude + 1) & 31;
}

void SoundChip::EnvType_13()
{
    if (FirstPeriod) {
        if (++Amplitude == 32) {
            FirstPeriod = false;
            Amplitude = 31;
        }
    }
}

void SoundChip::EnvType_14()
{
    if (!FirstPeriod) {
        if (--Amplitude < 0) {
            FirstPeriod = true;
            Amplitude = 0;
        }
    } else {
        if (++Amplitude == 32) {
            FirstPeriod = false;
            Amplitude = 31;
        }
    }
}

// --------------------------------------------------------------------------
// Synthesis

namespace {

// C# `int++` on a field: wraps on overflow (unchecked).
inline int32_t IncWrap(int32_t v) { return static_cast<int32_t>(static_cast<uint32_t>(v) + 1u); }

} // namespace

void SoundChip::Synthesizer_Logic_Q()
{
    ToneCounterA.SetHi(static_cast<uint16_t>(ToneCounterA.Hi() + 1));

    if (ToneCounterA.Hi() >= AYRegisters.ToneA) {
        ToneCounterA.SetHi(0);
        ToneA ^= 1;
    }

    ToneCounterB.SetHi(static_cast<uint16_t>(ToneCounterB.Hi() + 1));

    if (ToneCounterB.Hi() >= AYRegisters.ToneB) {
        ToneCounterB.SetHi(0);
        ToneB ^= 1;
    }

    ToneCounterC.SetHi(static_cast<uint16_t>(ToneCounterC.Hi() + 1));

    if (ToneCounterC.Hi() >= AYRegisters.ToneC) {
        ToneCounterC.SetHi(0);
        ToneC ^= 1;
    }

    NoiseCounter.SetHi(static_cast<uint16_t>(NoiseCounter.Hi() + 1));

    if (((NoiseCounter.Hi() & 1) == 0) && (NoiseCounter.Hi() >= (AYRegisters.Noise << 1))) {
        NoiseCounter.SetHi(0);
        Noise.SetSeed(static_cast<uint32_t>(AY::NoiseGenerator(static_cast<int>(Noise.Seed()))));
    }

    // C# called a null delegate here only if no shape was ever set (it threw).
    if (EnvelopeCounter.Hi() == 0 && EnvType)
        (this->*EnvType)();

    EnvelopeCounter.SetHi(IncWrap(EnvelopeCounter.Hi()));

    if (EnvelopeCounter.Hi() >= static_cast<int32_t>(AYRegisters.Envelope))
        EnvelopeCounter.SetHi(0);
}

void SoundChip::Synthesizer_Logic_P()
{
    ToneCounterA.Re += static_cast<uint32_t>(AY::DelayInTiks);

    uint16_t tonePeriodA = AYRegisters.ToneA;

    if (tonePeriodA == 0)
        tonePeriodA++;

    if (tonePeriodA <= ToneCounterA.Hi()) {
        ToneA ^= (ToneCounterA.Hi() / tonePeriodA) & 1;
        ToneCounterA.SetHi(static_cast<uint16_t>(ToneCounterA.Hi() % tonePeriodA));
    }

    ToneCounterB.Re += static_cast<uint32_t>(AY::DelayInTiks);

    uint16_t tonePeriodB = AYRegisters.ToneB;

    if (tonePeriodB == 0)
        tonePeriodB++;

    if (tonePeriodB <= ToneCounterB.Hi()) {
        ToneB ^= (ToneCounterB.Hi() / tonePeriodB) & 1;
        ToneCounterB.SetHi(static_cast<uint16_t>(ToneCounterB.Hi() % tonePeriodB));
    }

    ToneCounterC.Re += static_cast<uint32_t>(AY::DelayInTiks);

    uint16_t tonePeriodC = AYRegisters.ToneC;

    if (tonePeriodC == 0)
        tonePeriodC++;

    if (tonePeriodC <= ToneCounterC.Hi()) {
        ToneC ^= (ToneCounterC.Hi() / tonePeriodC) & 1;
        ToneCounterC.SetHi(static_cast<uint16_t>(ToneCounterC.Hi() % tonePeriodC));
    }

    NoiseCounter.Re += static_cast<uint32_t>(AY::DelayInTiks);

    uint16_t noisePeriod = AYRegisters.Noise;

    if (noisePeriod == 0)
        noisePeriod++;

    noisePeriod = static_cast<uint16_t>(noisePeriod << 1);

    if (NoiseCounter.Hi() >= noisePeriod) {
        NoiseCounter.SetHi(static_cast<uint16_t>(NoiseCounter.Hi() % noisePeriod));
        Noise.SetSeed(static_cast<uint32_t>(AY::NoiseGenerator(static_cast<int>(Noise.Seed()))));
    }

    uint32_t envelopePeriod = AYRegisters.Envelope;

    if (envelopePeriod == 0)
        envelopePeriod++;

    if (EnvelopeCounter.Hi() == 0)
        EnvelopeCounter.SetHi(static_cast<int32_t>(static_cast<uint32_t>(EnvelopeCounter.Hi()) + envelopePeriod));

    // C# compares int with uint as long.
    while (static_cast<int64_t>(EnvelopeCounter.Hi()) >= static_cast<int64_t>(envelopePeriod)) {
        EnvelopeCounter.SetHi(static_cast<int32_t>(static_cast<uint32_t>(EnvelopeCounter.Hi()) - envelopePeriod));
        if (EnvType)
            (this->*EnvType)();
    }

    // `AY.DelayInTiks << 16` is an int shift in C# (it overflows and wraps
    // for the usual DelayInTiks ~ 325000), sign-extended into the long add.
    const int32_t delayShifted = static_cast<int32_t>(static_cast<uint32_t>(AY::DelayInTiks) << 16);
    EnvelopeCounter.SetRe(static_cast<int64_t>(static_cast<uint64_t>(EnvelopeCounter.Re()) +
                                               static_cast<uint64_t>(static_cast<int64_t>(delayShifted))));
}

void SoundChip::SetMixerRegister(uint8_t value)
{
    AYRegisters.Mixer = value;
    ToneEnvA = (value & 1) == 0;
    NoiseEnvA = (value & 8) == 0;
    ToneEnvB = (value & 2) == 0;
    NoiseEnvB = (value & 16) == 0;
    ToneEnvC = (value & 4) == 0;
    NoiseEnvC = (value & 32) == 0;
}

void SoundChip::SetEnvelopeRegister(uint8_t value)
{
    EnvelopeCounter.SetHi(0);
    FirstPeriod = true;
    Amplitude = (value & 4) == 0 ? 32 : -1;
    AYRegisters.SetEnvType(value);

    if (value <= 3 || value == 9)
        EnvType = &SoundChip::EnvType_0_3__9;
    else if ((value >= 4 && value <= 7) || value == 15)
        EnvType = &SoundChip::EnvType_4_7__15;

    // (In C# this block follows the else-if without an `else`; the cases
    // do not overlap the ones above, so it makes no difference.)
    switch (value) {
    case 8:
        EnvType = &SoundChip::EnvType_8;
        break;
    case 10:
        EnvType = &SoundChip::EnvType_10;
        break;
    case 11:
        EnvType = &SoundChip::EnvType_11;
        break;
    case 12:
        EnvType = &SoundChip::EnvType_12;
        break;
    case 13:
        EnvType = &SoundChip::EnvType_13;
        break;
    case 14:
        EnvType = &SoundChip::EnvType_14;
        break;
    }
}

void SoundChip::SetAmplitudeA(uint8_t value)
{
    AYRegisters.AmplitudeA = value;
    EnvelopeEnvA = (value & 16) == 0;
}

void SoundChip::SetAmplitudeB(uint8_t value)
{
    AYRegisters.AmplitudeB = value;
    EnvelopeEnvB = (value & 16) == 0;
}

void SoundChip::SetAmplitudeC(uint8_t value)
{
    AYRegisters.AmplitudeC = value;
    EnvelopeEnvC = (value & 16) == 0;
}

namespace {

// `(int)(channelGate & Noise.Value)`: int & uint is long in C#.
inline int GateNoise(int gate, uint32_t value)
{
    return static_cast<int>(static_cast<int64_t>(gate) & static_cast<int64_t>(value));
}

} // namespace

void SoundChip::Synthesizer_Mixer_Q(int& levelL, int& levelR)
{
    int channelGateA = 1;

    if (ToneEnvA)
        channelGateA = ToneA;

    if (NoiseEnvA)
        channelGateA = GateNoise(channelGateA, Noise.Value());

    if (channelGateA != 0) {
        if (EnvelopeEnvA) {
            levelL += AY::LevelA_L[AYRegisters.AmplitudeA * 2 + 1];
            levelR += AY::LevelA_R[AYRegisters.AmplitudeA * 2 + 1];
        } else {
            levelL += AY::LevelA_L[Amplitude];
            levelR += AY::LevelA_R[Amplitude];
        }
    }

    int channelGateB = 1;

    if (ToneEnvB)
        channelGateB = ToneB;

    if (NoiseEnvB)
        channelGateB = GateNoise(channelGateB, Noise.Value());

    if (channelGateB != 0) {
        if (EnvelopeEnvB) {
            levelL += AY::LevelB_L[AYRegisters.AmplitudeB * 2 + 1];
            levelR += AY::LevelB_R[AYRegisters.AmplitudeB * 2 + 1];
        } else {
            levelL += AY::LevelB_L[Amplitude];
            levelR += AY::LevelB_R[Amplitude];
        }
    }

    int channelGateC = 1;

    if (ToneEnvC)
        channelGateC = ToneC;

    if (NoiseEnvC)
        channelGateC = GateNoise(channelGateC, Noise.Value());

    if (channelGateC != 0) {
        if (EnvelopeEnvC) {
            levelL += AY::LevelC_L[AYRegisters.AmplitudeC * 2 + 1];
            levelR += AY::LevelC_R[AYRegisters.AmplitudeC * 2 + 1];
        } else {
            levelL += AY::LevelC_L[Amplitude];
            levelR += AY::LevelC_R[Amplitude];
        }
    }
}

void SoundChip::Synthesizer_Mixer_Q_Mono(int& levelL)
{
    int channelGateA = 1;

    if (ToneEnvA)
        channelGateA = ToneA;

    if (NoiseEnvA)
        channelGateA = GateNoise(channelGateA, Noise.Value());

    if (channelGateA != 0)
        levelL += EnvelopeEnvA ? AY::LevelA_L[AYRegisters.AmplitudeA * 2 + 1] : AY::LevelA_L[Amplitude];

    int channelGateB = 1;

    if (ToneEnvB)
        channelGateB = ToneB;

    if (NoiseEnvB)
        channelGateB = GateNoise(channelGateB, Noise.Value());

    if (channelGateB != 0)
        levelL += EnvelopeEnvB ? AY::LevelB_L[AYRegisters.AmplitudeB * 2 + 1] : AY::LevelB_L[Amplitude];

    int channelGateC = 1;

    if (ToneEnvC)
        channelGateC = ToneC;

    if (NoiseEnvC)
        channelGateC = GateNoise(channelGateC, Noise.Value());

    if (channelGateC != 0)
        levelL += EnvelopeEnvC ? AY::LevelC_L[AYRegisters.AmplitudeC * 2 + 1] : AY::LevelC_L[Amplitude];
}

// --------------------------------------------------------------------------
// Spectrum / VU

void SoundChip::ClearSpec()
{
    for (int i = 0; i < SpecBands; ++i) {
        SpecLevels[i] = 0;
        SpecTypes[i] = SpecType::ChannelA;
    }

    for (int i = 0; i < 3; i++)
        VULevel[i] = 0.0f;
}

void SoundChip::UpdateSpec()
{
    for (int i = 0; i < SpecBands; ++i) {
        SpecLevels[i] -= SpecDecay;
        if (SpecLevels[i] < 0)
            SpecLevels[i] = 0;
    }

    for (int i = 0; i < 3; i++) {
        VULevel[i] -= VUDecay;
        VULevel[i] = std::max(VULevel[i], 0.0f);
    }
}

void SoundChip::SpecAddAtBand(int off, int level, SpecType type)
{
    static constexpr float curve[] = { 0.25f, 0.5f, 1.0f, 0.5f, 0.25f };
    float normLevel = level / 15.0f; // Normalize input level (0..15) to 0..1

    for (int i = 0; i < 5; ++i) {
        if (off >= 0 && off < SpecBands) {
            float weight = curve[i] * normLevel;

            if (weight > SpecLevels[off]) {
                SpecLevels[off] = weight;
                SpecTypes[off] = type;
            }
        }

        ++off;
    }
}

void SoundChip::SpecAdd(int hz, int level, SpecType type)
{
    if (hz == 0)
        return;

    int off = hz / (SpecRange / SpecBands) - 2;

    if (off > SpecBands - 1)
        off = SpecBands - 1;

    SpecAddAtBand(off, level, type);
}

void SoundChip::SpecAddNote(int note, int level, SpecType type)
{
    // GetNoteByTone returns -1 when no module is loaded; skip in that case.
    if (note < 0)
        return;

    // 2 semitones per bar: notes 0..83 fit into SpecBands=42 with the bell
    // curve centred on the note; the -2 offset places the leftmost of the
    // 5-bar bell at `off`.
    int off = (note >> 1) - 2;

    if (off > SpecBands - 1)
        off = SpecBands - 1;

    SpecAddAtBand(off, level, type);
}

void SoundChip::SpecAddAY(int ayClock)
{
    bool useNotes = Spectrum == SpecType::Notes || Spectrum == SpecType::NotesAndEnvelope;
    bool useEnvelope = Spectrum == SpecType::Envelope || Spectrum == SpecType::NotesAndEnvelope;

    // Channel A
    if ((AYRegisters.Mixer & 0x01) == 0 && (AYRegisters.AmplitudeA & 0x10) == 0) {
        int toneA = AYRegisters.ToneA;

        if (toneA != 0) {
            if (useNotes)
                SpecAddNote(VTModule::GetNoteByTone(toneA), AYRegisters.AmplitudeA, SpecType::ChannelA);
            else
                SpecAdd(ayClock / 16 / toneA, AYRegisters.AmplitudeA, SpecType::ChannelA);
        }

        VULevel[0] = std::max(VULevel[0], AYRegisters.AmplitudeA / 15.0f);
    }

    // Channel B
    if ((AYRegisters.Mixer & 0x02) == 0 && (AYRegisters.AmplitudeB & 0x10) == 0) {
        int toneB = AYRegisters.ToneB;

        if (toneB != 0) {
            if (useNotes)
                SpecAddNote(VTModule::GetNoteByTone(toneB), AYRegisters.AmplitudeB, SpecType::ChannelB);
            else
                SpecAdd(ayClock / 16 / toneB, AYRegisters.AmplitudeB, SpecType::ChannelB);
        }

        VULevel[1] = std::max(VULevel[1], AYRegisters.AmplitudeB / 15.0f);
    }

    // Channel C
    if ((AYRegisters.Mixer & 0x04) == 0 && (AYRegisters.AmplitudeC & 0x10) == 0) {
        int toneC = AYRegisters.ToneC;

        if (toneC != 0) {
            if (useNotes)
                SpecAddNote(VTModule::GetNoteByTone(toneC), AYRegisters.AmplitudeC, SpecType::ChannelC);
            else
                SpecAdd(ayClock / 16 / toneC, AYRegisters.AmplitudeC, SpecType::ChannelC);
        }

        VULevel[2] = std::max(VULevel[2], AYRegisters.AmplitudeC / 15.0f);
    }

    // Envelope
    if (useEnvelope && ((AYRegisters.AmplitudeA & 0x10) != 0 || (AYRegisters.AmplitudeB & 0x10) != 0 ||
                        (AYRegisters.AmplitudeC & 0x10) != 0)) {
        int envelope = AYRegisters.Envelope;

        if (envelope != 0)
            SpecAdd(ayClock / 16 / 16 / envelope, 12, SpecType::Envelope);
    }
}

void SoundChip::ClearRegisters()
{
    AYRegisters.ToneA = 0;
    AYRegisters.ToneB = 0;
    AYRegisters.ToneC = 0;
    AYRegisters.Noise = 0;
    AYRegisters.Mixer = 0;
    AYRegisters.AmplitudeA = 0;
    AYRegisters.AmplitudeB = 0;
    AYRegisters.AmplitudeC = 0;
    AYRegisters.Envelope = 0;
    AYRegisters.SetEnvType(0);
}

std::string SoundChip::ToString() const
{
    auto b = [](bool v) { return std::string(v ? "True" : "False"); };
    auto n = [](auto v) { return std::to_string(v); };

    std::string result;
    result += "AYRegisters.ToneA: " + n(AYRegisters.ToneA) + "\n";
    result += "AYRegisters.ToneB: " + n(AYRegisters.ToneB) + "\n";
    result += "AYRegisters.ToneC: " + n(AYRegisters.ToneC) + "\n";
    result += "AYRegisters.Noise: " + n(AYRegisters.Noise) + "\n";
    result += "AYRegisters.Mixer: " + n(AYRegisters.Mixer) + "\n";
    result += "AYRegisters.AmplitudeA: " + n(AYRegisters.AmplitudeA) + "\n";
    result += "AYRegisters.AmplitudeB: " + n(AYRegisters.AmplitudeB) + "\n";
    result += "AYRegisters.AmplitudeC: " + n(AYRegisters.AmplitudeC) + "\n";
    result += "AYRegisters.Envelope: " + n(AYRegisters.Envelope) + "\n";
    result += "AYRegisters.EnvType: " + n(AYRegisters.GetEnvType()) + "\n";
    result += "FirstPeriod: " + b(FirstPeriod) + "\n";
    result += "Amplitude: " + n(Amplitude) + "\n";
    result += "ToneCounterA.Lo: " + n(ToneCounterA.Lo()) + "\n";
    result += "ToneCounterA.Hi: " + n(ToneCounterA.Hi()) + "\n";
    result += "ToneCounterB.Lo: " + n(ToneCounterB.Lo()) + "\n";
    result += "ToneCounterB.Hi: " + n(ToneCounterB.Hi()) + "\n";
    result += "ToneCounterC.Lo: " + n(ToneCounterC.Lo()) + "\n";
    result += "ToneCounterC.Hi: " + n(ToneCounterC.Hi()) + "\n";
    result += "NoiseCounter.Lo: " + n(NoiseCounter.Lo()) + "\n";
    result += "NoiseCounter.Hi: " + n(NoiseCounter.Hi()) + "\n";
    result += "EnvelopeCounter.Lo: " + n(EnvelopeCounter.Lo()) + "\n";
    result += "EnvelopeCounter.Hi: " + n(EnvelopeCounter.Hi()) + "\n";
    result += "ToneA: " + n(ToneA) + "\n";
    result += "ToneB: " + n(ToneB) + "\n";
    result += "ToneC: " + n(ToneC) + "\n";
    result += "Noise.Seed: " + n(Noise.Seed()) + "\n";
    result += "Noise.Lo: " + n(Noise.Lo()) + "\n";
    result += "Noise.Val: " + n(Noise.Value()) + "\n";
    result += std::string("EnvType: ") + (EnvType ? "EnvTypeDelegate" : "") + "\n";
    result += "ToneEnvA: " + b(ToneEnvA) + "\n";
    result += "ToneEnvB: " + b(ToneEnvB) + "\n";
    result += "ToneEnvC: " + b(ToneEnvC) + "\n";
    result += "NoiseEnvA: " + b(NoiseEnvA) + "\n";
    result += "NoiseEnvB: " + b(NoiseEnvB) + "\n";
    result += "NoiseEnvC: " + b(NoiseEnvC) + "\n";
    result += "EnvelopeEnvA: " + b(EnvelopeEnvA) + "\n";
    result += "EnvelopeEnvB: " + b(EnvelopeEnvB) + "\n";
    result += "EnvelopeEnvC: " + b(EnvelopeEnvC) + "\n";
    return result;
}

} // namespace vt
