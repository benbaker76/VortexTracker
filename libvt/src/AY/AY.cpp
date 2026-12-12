// libvt: port of LibVT/AY/AY.cs.
#include "vt/AY.h"

#include "vt/AppEvents.h"
#include "vt/Helpers.h"
#include "vt/Main.h"
#include "vt/VTM.h"
#include "vt/VTModule.h"
#include "vt/WaveOutAPI.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>

namespace vt {

namespace {

constexpr double PI = 3.14159265358979323846; // Math.PI

// (int)Math.Round(x)
inline int RoundToInt(double x) { return static_cast<int>(RoundHalfEven(x)); }

// The 16-bit sample of the integer engines: (short)Math.Clamp(v, -32768, 32767).
inline void Put16(uint8_t* p, int v)
{
    const int16_t s = static_cast<int16_t>(std::clamp(v, -32768, 32767));
    p[0] = static_cast<uint8_t>(s & 0xFF);
    p[1] = static_cast<uint8_t>((s >> 8) & 0xFF);
}

inline void Put16(uint8_t* p, int16_t s)
{
    p[0] = static_cast<uint8_t>(s & 0xFF);
    p[1] = static_cast<uint8_t>((s >> 8) & 0xFF);
}

inline void Put24(uint8_t* p, int v)
{
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
}

inline void Put32(uint8_t* p, int v)
{
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

// `(int)(channelGate & Noise.Value)`: int & uint is long in C#.
inline int GateNoise(int gate, uint32_t value)
{
    return static_cast<int>(static_cast<int64_t>(gate) & static_cast<int64_t>(value));
}

// The mixer of the _P (per sample) synthesizers, which C# repeated inline
// in each of them: adds chip `sc`'s three channels to the levels.
template <bool Stereo>
inline void MixChipP(const SoundChip& sc, int& levelL, int& levelR)
{
    int channelGateA = 1;

    if (sc.ToneEnvA)
        channelGateA = sc.ToneA;

    if (sc.NoiseEnvA)
        channelGateA = GateNoise(channelGateA, sc.Noise.Value());

    if (channelGateA != 0) {
        if (sc.EnvelopeEnvA) {
            levelL += AY::LevelA_L[sc.AYRegisters.AmplitudeA * 2 + 1];
            if constexpr (Stereo)
                levelR += AY::LevelA_R[sc.AYRegisters.AmplitudeA * 2 + 1];
        } else {
            levelL += AY::LevelA_L[sc.Amplitude];
            if constexpr (Stereo)
                levelR += AY::LevelA_R[sc.Amplitude];
        }
    }

    int channelGateB = 1;

    if (sc.ToneEnvB)
        channelGateB = sc.ToneB;

    if (sc.NoiseEnvB)
        channelGateB = GateNoise(channelGateB, sc.Noise.Value());

    if (channelGateB != 0) {
        if (sc.EnvelopeEnvB) {
            levelL += AY::LevelB_L[sc.AYRegisters.AmplitudeB * 2 + 1];
            if constexpr (Stereo)
                levelR += AY::LevelB_R[sc.AYRegisters.AmplitudeB * 2 + 1];
        } else {
            levelL += AY::LevelB_L[sc.Amplitude];
            if constexpr (Stereo)
                levelR += AY::LevelB_R[sc.Amplitude];
        }
    }

    int channelGateC = 1;

    if (sc.ToneEnvC)
        channelGateC = sc.ToneC;

    if (sc.NoiseEnvC)
        channelGateC = GateNoise(channelGateC, sc.Noise.Value());

    if (channelGateC != 0) {
        if (sc.EnvelopeEnvC) {
            levelL += AY::LevelC_L[sc.AYRegisters.AmplitudeC * 2 + 1];
            if constexpr (Stereo)
                levelR += AY::LevelC_R[sc.AYRegisters.AmplitudeC * 2 + 1];
        } else {
            levelL += AY::LevelC_L[sc.Amplitude];
            if constexpr (Stereo)
                levelR += AY::LevelC_R[sc.Amplitude];
        }
    }
}

// The common tail of every synthesizer after a sample was written.
inline void SampleDone()
{
    AY::FillPlayGrid();

    WaveOutAPI::BufferPosition++;
    WaveOutAPI::TickCount++;
}

// True when the buffer is full (the synthesizer returns).
inline bool BufferFull()
{
    if (WaveOutAPI::BufferPosition == WaveOutAPI::BufferLength) {
        if (AY::CurrentTik < AY::TikCount.Hi())
            AY::IntFlag = true;

        return true;
    }

    return false;
}

// Tik.Re += DelayInTiks; Tik.Hi -= TickCounter;
inline void AdvanceTik()
{
    AY::Tik.Re += static_cast<uint32_t>(AY::DelayInTiks);
    AY::Tik.SetHi(static_cast<uint16_t>(AY::Tik.Hi() - AY::TickCounter));
}

inline void EndOfInterrupt()
{
    AY::TikCount.SetHi(0);
    AY::CurrentTik = 0;
}

} // namespace

// --------------------------------------------------------------------------

std::string RegisterEventArgs::ToString() const
{
    std::string regs;
    char hex[4];

    for (size_t i = 0; i < Registers.size() && i < 16; i++) {
        std::snprintf(hex, sizeof hex, "%02X", Registers[i]);
        if (i)
            regs += ' ';
        regs += hex;
    }

    if (Registers.size() > 16)
        regs += " \xE2\x80\xA6"; // …

    return "Chip=" + std::to_string(ChipIndex) + ", SlotUs=" + std::to_string(SlotUs) +
           ", PlayAtUs=" + std::to_string(PlayAtUs) + ", Regs=[" + regs + "]";
}

// --------------------------------------------------------------------------

int AY::NoiseGenerator(int seed)
{
    int high16 = seed >> 16;
    int high13 = seed >> 13;
    int xorBit = (high16 ^ high13) & 1;
    int result = static_cast<int>((static_cast<uint32_t>(seed) * 2u) & 0x1FFFFu) + 1;

    return result ^ xorBit;
}

int AY::ApplyFilter(int level, std::vector<int>& delayLine)
{
    delayLine[FilterIndex] = level;

    int64_t accumulator = static_cast<int64_t>(level) * FilterKernel[0];
    int index = FilterIndex;

    for (int i = 1; i <= FilterLength; i++) {
        if (--index < 0)
            index = FilterLength;

        accumulator += static_cast<int64_t>(delayLine[index]) * FilterKernel[i];
    }

    FilterIndex = index;

    if (accumulator < 0)
        accumulator += 0xFFFFFF;

    int result = static_cast<int>(static_cast<uint32_t>(static_cast<uint64_t>(accumulator) >> 24));

    return result;
}

void AY::InitPlayGrid()
{
    WaveOutAPI::PlayGridLength = static_cast<uint32_t>(WaveOutAPI::BufferLength * WaveOutAPI::BufferCount * 2);
    WaveOutAPI::PlayGrid.assign(WaveOutAPI::PlayGridLength, vt::PlayGrid{});
    WaveOutAPI::PlayGridChanged();
}

void AY::FillPlayGrid()
{
    uint32_t k = WaveOutAPI::TickCount / WaveOutAPI::PlayGridLength;
    WaveOutAPI::PlayGridIndex = WaveOutAPI::TickCount - (WaveOutAPI::PlayGridLength * k);

    for (int i = 0; i < ChipCount; i++) {
        const auto& playArgs = VTModule::PlayArgs[i];
        PlayInfo& playInfo = WaveOutAPI::PlayGrid[WaveOutAPI::PlayGridIndex].Module[i];

        playInfo.Position = playArgs.PositionIndex;
        playInfo.Pattern = playArgs.PatternIndex;
        playInfo.Line = playArgs.LineIndex - 1;
    }
}

void AY::SetAyumiRegisters(Ayumi& ayumi, AYRegisters& regs)
{
    ayumi.SetTone(0, regs.ToneA);
    ayumi.SetTone(1, regs.ToneB);
    ayumi.SetTone(2, regs.ToneC);

    ayumi.SetNoise(regs.Noise);

    // (Channel A's envelope flag is not masked with & 1 in C#; kept.)
    ayumi.SetMixer(0, regs.Mixer & 1, (regs.Mixer >> 3) & 1, regs.AmplitudeA >> 4);
    ayumi.SetMixer(1, (regs.Mixer >> 1) & 1, (regs.Mixer >> 4) & 1, (regs.AmplitudeB >> 4) & 1);
    ayumi.SetMixer(2, (regs.Mixer >> 2) & 1, (regs.Mixer >> 5) & 1, (regs.AmplitudeC >> 4) & 1);

    ayumi.SetVolume(0, regs.AmplitudeA & 0x0F);
    ayumi.SetVolume(1, regs.AmplitudeB & 0x0F);
    ayumi.SetVolume(2, regs.AmplitudeC & 0x0F);

    ayumi.SetEnvelope(regs.Envelope);

    if (regs.GetEnvType() != 0xFF)
        ayumi.SetEnvelopeShape(regs.GetEnvType());

    regs.SetEnvType(0xFF);
}

// --------------------------------------------------------------------------
// Engine 0: integer emulation run at the AY tick rate, box-filtered down.

void AY::Synthesizer_Stereo16(uint8_t* buffer)
{
    do {
        int levelL = 0;
        int levelR = 0;

        for (int i = 0; i < ChipCount; i++) {
            SoundChip[i]->Synthesizer_Logic_Q();
            SoundChip[i]->Synthesizer_Mixer_Q(levelL, levelR);
        }

        if (FilterEnabled) {
            int filterIndex = FilterIndex;
            levelL = ApplyFilter(levelL, DelayLineL);
            FilterIndex = filterIndex;
            levelR = ApplyFilter(levelR, DelayLineR);
        }

        ChannelL += levelL;
        ChannelR += levelR;

        CurrentTik++;
        TickCounter++;

        if (TickCounter >= Tik.Hi()) {
            AdvanceTik();

            int bufferPosition = WaveOutAPI::BufferPosition * 4;
            Put16(buffer + bufferPosition + 0, ChannelL / TickCounter);
            Put16(buffer + bufferPosition + 2, ChannelR / TickCounter);

            SampleDone();

            ChannelL = 0;
            ChannelR = 0;

            TickCounter = 0;

            if (BufferFull())
                return;
        }
    } while (CurrentTik < TikCount.Hi());

    EndOfInterrupt();
}

void AY::Synthesizer_Stereo8(uint8_t* buffer)
{
    do {
        int levelL = 0;
        int levelR = 0;

        for (int i = 0; i < ChipCount; i++) {
            SoundChip[i]->Synthesizer_Logic_Q();
            SoundChip[i]->Synthesizer_Mixer_Q(levelL, levelR);
        }

        if (FilterEnabled) {
            int filterIndex = FilterIndex;
            levelL = ApplyFilter(levelL, DelayLineL);
            FilterIndex = filterIndex;
            levelR = ApplyFilter(levelR, DelayLineR);
        }

        ChannelL += levelL;
        ChannelR += levelR;

        CurrentTik++;
        TickCounter++;

        if (TickCounter >= Tik.Hi()) {
            AdvanceTik();

            int bufferPosition = WaveOutAPI::BufferPosition * 2;

            buffer[bufferPosition + 0] = static_cast<uint8_t>(128 + std::clamp(ChannelL / TickCounter, -128, 127));
            buffer[bufferPosition + 1] = static_cast<uint8_t>(128 + std::clamp(ChannelR / TickCounter, -128, 127));

            SampleDone();

            ChannelL = 0;
            ChannelR = 0;
            TickCounter = 0;

            if (BufferFull())
                return;
        }
    } while (CurrentTik < TikCount.Hi());

    EndOfInterrupt();
}

void AY::OutputRegisters(const AYRegisters& regs)
{
    char s[160];
    std::snprintf(s, sizeof s, "TA=%04X, TB=%04X, TC=%04X, N=%02X, M=%02X, AA=%02X, AB=%02X, AC=%02X, E=%04X, ET=%02X",
                  regs.ToneA, regs.ToneB, regs.ToneC, regs.Noise, regs.Mixer, regs.AmplitudeA, regs.AmplitudeB,
                  regs.AmplitudeC, regs.Envelope, regs.GetEnvType());

    std::cout << s << '\n';
}

// --------------------------------------------------------------------------
// Engine 2: Ayumi.

void AY::Synthesizer_Ayumi(uint8_t* buffer)
{
    int volume = 0;
    double levelRatio = 0;
    constexpr double minPeak = -1.6;
    constexpr double maxPeak = 1.6;

    for (int i = 0; i < ChipCount; i++) {
        if (!AyumiChip[i])
            continue;

        AYRegisters& regs = SoundChip[i]->AYRegisters;

        SetAyumiRegisters(*AyumiChip[i], regs);

        // OutputRegisters(regs);
    }

    do {
        CurrentTik++;
        TickCounter++;

        if (TickCounter >= Tik.Hi()) {
            AdvanceTik();

            double levelL = 0;
            double levelR = 0;

            for (int i = 0; i < ChipCount; i++) {
                if (!AyumiChip[i])
                    continue;

                AyumiChip[i]->Process();
                AyumiChip[i]->RemoveDC();

                levelL += AyumiChip[i]->Left;
                levelR += AyumiChip[i]->Right;
            }

            if (Main::GlobalVolume != volume) {
                volume = Main::GlobalVolume;
                levelRatio = std::exp(volume * std::log(2.0) / Main::GlobalVolumeMax) - 1;
            }

            levelL *= levelRatio;
            levelR *= levelRatio;

            levelL = std::clamp(levelL, minPeak, maxPeak);
            levelR = std::clamp(levelR, minPeak, maxPeak);

            switch (WaveOutAPI::NumberOfChannels) {
            // MONO
            case 1:
                switch (WaveOutAPI::SampleBit) {
                case 16: {
                    int bufferPosition = WaveOutAPI::BufferPosition * 2; // 2 bytes per sample
                    int16_t sample = static_cast<int16_t>(RoundHalfEven(((levelL + levelR) / 2) * 0x4FFF));
                    Put16(buffer + bufferPosition, sample);
                } break;

                case 24: {
                    int bufferPosition = WaveOutAPI::BufferPosition * 3; // 3 bytes per sample
                    int sample = static_cast<int>(RoundHalfEven(((levelL + levelR) / 2) * 0x4FFFFF));
                    Put24(buffer + bufferPosition, sample);
                } break;

                case 32: {
                    int bufferPosition = WaveOutAPI::BufferPosition * 4; // 4 bytes per sample
                    int sample = static_cast<int>(RoundHalfEven(((levelL + levelR) / 2) * 0x4FFFFFFF));
                    Put32(buffer + bufferPosition, sample);
                } break;
                }
                break;
            // STEREO
            case 2:
                switch (WaveOutAPI::SampleBit) {
                case 16: {
                    int bufferPosition = WaveOutAPI::BufferPosition * 4; // 2 channels * 2 bytes = 4 bytes per frame
                    int16_t sampleLeft = static_cast<int16_t>(RoundHalfEven(levelL * 0x4FFF));
                    int16_t sampleRight = static_cast<int16_t>(RoundHalfEven(levelR * 0x4FFF));
                    Put16(buffer + bufferPosition + 0, sampleLeft);
                    Put16(buffer + bufferPosition + 2, sampleRight);
                } break;

                case 24: {
                    int bufferPosition = WaveOutAPI::BufferPosition * 6; // 3 bytes per sample * 2 channels
                    int sampleLeft = static_cast<int>(RoundHalfEven(levelL * 0x4FFFFF));
                    int sampleRight = static_cast<int>(RoundHalfEven(levelR * 0x4FFFFF));
                    Put24(buffer + bufferPosition + 0, sampleLeft);
                    Put24(buffer + bufferPosition + 3, sampleRight);
                } break;

                case 32: {
                    int bufferPosition = WaveOutAPI::BufferPosition * 8; // 4 bytes per sample * 2 channels
                    int sampleLeft = static_cast<int>(RoundHalfEven(levelL * 0x4FFFFFFF));
                    int sampleRight = static_cast<int>(RoundHalfEven(levelR * 0x4FFFFFFF));
                    Put32(buffer + bufferPosition + 0, sampleLeft);
                    Put32(buffer + bufferPosition + 4, sampleRight);
                } break;
                }
                break;
            }

            SampleDone();

            TickCounter = 0;

            if (BufferFull())
                return;
        }
    } while (CurrentTik < TikCount.Hi());

    EndOfInterrupt();
}

void AY::Synthesizer_Mono16(uint8_t* buffer)
{
    do {
        int level = 0;

        for (int i = 0; i < ChipCount; i++) {
            SoundChip[i]->Synthesizer_Logic_Q();
            SoundChip[i]->Synthesizer_Mixer_Q_Mono(level);
        }

        if (FilterEnabled)
            level = ApplyFilter(level, DelayLineL);

        ChannelL += level;

        CurrentTik++;
        TickCounter++;

        if (TickCounter >= Tik.Hi()) {
            AdvanceTik();

            int bufferPosition = WaveOutAPI::BufferPosition * 2;
            Put16(buffer + bufferPosition, ChannelL / TickCounter);

            SampleDone();

            ChannelL = 0;
            TickCounter = 0;

            if (BufferFull())
                return;
        }
    } while (CurrentTik < TikCount.Hi());

    EndOfInterrupt();
}

void AY::Synthesizer_Mono8(uint8_t* buffer)
{
    do {
        int level = 0;

        for (int i = 0; i < ChipCount; i++) {
            SoundChip[i]->Synthesizer_Logic_Q();
            SoundChip[i]->Synthesizer_Mixer_Q_Mono(level);
        }

        if (FilterEnabled)
            level = ApplyFilter(level, DelayLineL);

        ChannelL += level;

        CurrentTik++;
        TickCounter++;

        if (TickCounter >= Tik.Hi()) {
            AdvanceTik();

            int bufferPosition = WaveOutAPI::BufferPosition;
            buffer[bufferPosition] = static_cast<uint8_t>(128 + std::clamp(ChannelL / TickCounter, -128, 127));

            SampleDone();

            ChannelL = 0;
            TickCounter = 0;

            if (BufferFull())
                return;
        }
    } while (CurrentTik < TikCount.Hi());

    EndOfInterrupt();
}

// --------------------------------------------------------------------------
// Engine 1: integer emulation stepped once per output sample.

void AY::Synthesizer_Stereo16_P(uint8_t* buffer)
{
    do {
        CurrentTik++;
        TickCounter++;

        if (TickCounter >= Tik.Hi()) {
            AdvanceTik();

            for (int i = 0; i < ChipCount; i++)
                SoundChip[i]->Synthesizer_Logic_P();

            int levelL = 0;
            int levelR = 0;

            for (int i = 0; i < ChipCount; i++)
                MixChipP<true>(*SoundChip[i], levelL, levelR);

            if (levelL > 32767)
                levelL = 32767;

            if (levelR > 32767)
                levelR = 32767;

            int bufferPosition = WaveOutAPI::BufferPosition * 4;
            Put16(buffer + bufferPosition + 0, static_cast<int16_t>(levelL));
            Put16(buffer + bufferPosition + 2, static_cast<int16_t>(levelR));

            SampleDone();

            TickCounter = 0;

            if (BufferFull())
                return;
        }
    } while (CurrentTik < TikCount.Hi());

    EndOfInterrupt();
}

void AY::Synthesizer_Stereo8_P(uint8_t* buffer)
{
    do {
        CurrentTik++;
        TickCounter++;

        if (TickCounter >= Tik.Hi()) {
            AdvanceTik();

            for (int i = 0; i < ChipCount; i++)
                SoundChip[i]->Synthesizer_Logic_P();

            int levelL = 128;
            int levelR = 128;

            for (int i = 0; i < ChipCount; i++)
                MixChipP<true>(*SoundChip[i], levelL, levelR);

            if (levelL > 255)
                levelL = 255;

            if (levelR > 255)
                levelR = 255;

            int bufferPosition = WaveOutAPI::BufferPosition * 2;
            buffer[bufferPosition + 0] = static_cast<uint8_t>(levelL);
            buffer[bufferPosition + 1] = static_cast<uint8_t>(levelR);

            SampleDone();

            TickCounter = 0;

            if (BufferFull())
                return;
        }
    } while (CurrentTik < TikCount.Hi());

    EndOfInterrupt();
}

void AY::Synthesizer_Mono16_P(uint8_t* buffer)
{
    do {
        CurrentTik++;
        TickCounter++;

        if (TickCounter >= Tik.Hi()) {
            AdvanceTik();

            for (int i = 0; i < ChipCount; i++)
                SoundChip[i]->Synthesizer_Logic_P();

            int level = 0;
            int unused = 0;

            for (int i = 0; i < ChipCount; i++)
                MixChipP<false>(*SoundChip[i], level, unused);

            if (level > 32767)
                level = 32767;

            int bufferPosition = WaveOutAPI::BufferPosition * 2;
            Put16(buffer + bufferPosition, static_cast<int16_t>(level));

            SampleDone();

            TickCounter = 0;

            if (BufferFull())
                return;
        }
    } while (CurrentTik < TikCount.Hi());

    EndOfInterrupt();
}

void AY::Synthesizer_Mono8_P(uint8_t* buffer)
{
    do {
        CurrentTik++;
        TickCounter++;

        if (TickCounter >= Tik.Hi()) {
            AdvanceTik();

            for (int i = 0; i < ChipCount; i++)
                SoundChip[i]->Synthesizer_Logic_P();

            int level = 128;
            int unused = 0;

            for (int i = 0; i < ChipCount; i++)
                MixChipP<false>(*SoundChip[i], level, unused);

            if (level > 255)
                level = 255;

            int bufferPosition = WaveOutAPI::BufferPosition;
            buffer[bufferPosition] = static_cast<uint8_t>(level);

            SampleDone();

            TickCounter = 0;

            if (BufferFull())
                return;
        }
    } while (CurrentTik < TikCount.Hi());

    EndOfInterrupt();
}

// --------------------------------------------------------------------------

void AY::UpdatePanoram()
{
    {
        auto lock = WaveOutAPI::LockAudio();

        CalculateLevelTables();

        // Ayumi render
        if (RenderEngine == 2) {
            for (int i = 0; i < ChipCount; i++) {
                if (!AyumiChip[i])
                    continue;

                AyumiChip[i]->SetPan(0, Main::Panoram[0] / 255.0, false);
                AyumiChip[i]->SetPan(1, Main::Panoram[1] / 255.0, false);
                AyumiChip[i]->SetPan(2, Main::Panoram[2] / 255.0, false);
            }

            return;
        }
    }

    // TChildWin.PlayingWindow[0].StopAndRestart();
    AppEvents::SendEvent(EventType::StopAndRestart, 0);
}

void AY::FrameSynthesizer(uint8_t* buf)
{
    if (IntFlag)
        IntFlag = false;
    else
        TikCount.SetHi(AYTiksInInterrupt);

    Synthesizer(buf);
}

void AY::ClearRegisters()
{
    for (int i = 0; i < ChipCount; i++)
        SoundChip[i]->ClearRegisters();
}

void AY::ClearSpec()
{
    for (int i = 0; i < ChipCount; i++)
        SoundChip[i]->ClearSpec();
}

void AY::UpdateSpec()
{
    UpdateSpec(VTModule::ChipIndex);
}

void AY::UpdateSpec(int chip)
{
    SoundChip[chip]->SpecAddAY(AYFreq);
    SoundChip[chip]->UpdateSpec();
}

void AY::Get_Registers()
{
    const int chip = VTModule::ChipIndex;

    if (RealEnd[chip]) {
        SoundChip[chip]->SetAmplitudeA(0);
        SoundChip[chip]->SetAmplitudeB(0);
        SoundChip[chip]->SetAmplitudeC(0);

        return;
    }

    switch (PlayMode) {
    case PlayModes::PlayModule:
        if (VTModule::Module_PlayCurrentLine() == PlayLineResult::AllPatternsEnded) {
            if (WaveOutAPI::ExportStarted) {
                // Export loops checker
                AY::LoopAllowed = WaveOutAPI::ExportLoops > 0;

                if (AY::LoopAllowed)
                    WaveOutAPI::ExportLoops--;
                else
                    IsFinished = true;
            } else {
                IsFinished = !AY::LoopAllowed && (!Main::LoopAllAllowed || PlayingModuleCount != 1);
            }

            // STOP playing!
            if (IsFinished) {
                WaveOutAPI::ExportFinished = true;
                RealEnd[VTModule::ChipIndex] = true;
                SoundChip[VTModule::ChipIndex]->SetAmplitudeA(0);
                SoundChip[VTModule::ChipIndex]->SetAmplitudeB(0);
                SoundChip[VTModule::ChipIndex]->SetAmplitudeC(0);
            }
        }
        break;
    case PlayModes::PlayPattern:
        if (VTModule::Pattern_PlayCurrentLine() == PlayLineResult::PatternEnded) {
            if (Main::MoveBetweenPatterns) // && ((Win32.GetKeyState(Keys.Return) & 0x8000) == 0x8000))
                VTModule::Module_GoNextPosition();
            else if (!LoopAllowed && !Main::LoopAllAllowed) {
                RealEnd[VTModule::ChipIndex] = true;
                SoundChip[VTModule::ChipIndex]->SetAmplitudeA(0);
                SoundChip[VTModule::ChipIndex]->SetAmplitudeB(0);
                SoundChip[VTModule::ChipIndex]->SetAmplitudeC(0);
            } else {
                // Play the same pattern from start if Loop active
                VTModule::Pattern_SetCurrentLine(0);
                VTModule::Pattern_PlayCurrentLine();
            }
        }
        break;
    case PlayModes::PlayLine:
        VTModule::Pattern_PlayOnlyCurrentLine();
        break;
    }
}

void AY::MakeBuffer(uint8_t* buf)
{
    WaveOutAPI::BufferPosition = 0;

    if (IntFlag)
        FrameSynthesizer(buf);

    if (IntFlag)
        return;

    if (WaveOutAPI::LineReady) {
        WaveOutAPI::LineReady = false;
        FrameSynthesizer(buf);
    }

    while (!RealEndAll && WaveOutAPI::BufferPosition < WaveOutAPI::BufferLength) {
        RealEndAll = true;

        // One interrupt: every chip's registers are for the same moment. (The
        // C# stepped the clock once per chip, so with two or three chips the
        // times ran two or three times too fast and the chips' frames of one
        // interrupt got different times.)
        if (_nextPlayUs == 0) // first time
            _nextPlayUs = std::chrono::duration_cast<std::chrono::microseconds>(
                              std::chrono::steady_clock::now() - SongClock)
                              .count();
        const int64_t playAtUs = _nextPlayUs;
        _nextPlayUs += SlotUs; // step for the next interrupt

        for (int i = 0; i < ChipCount; i++) {
            if (!PlayingModule[i])
                continue;

            VTModule::Module_SetPointer(PlayingModule[i], i);

            Get_Registers();

            if (RegisterEvent) {
                AYRegisters& ayRegs = SoundChip[VTModule::ChipIndex]->AYRegisters;
                std::array<uint8_t, 14> regs = ayRegs.Bytes();
                // AYRegisters keeps "no shape written since the last read" as
                // EnvType 0xFF. The Ayumi engine (2) reads and clears it when it
                // synthesizes this interrupt; engines 0 and 1 never read it, so
                // it is cleared here for them (nothing else reads it).
                const bool envWritten = ayRegs.GetEnvType() != 0xFF;
                if (envWritten && RenderEngine != 2)
                    ayRegs.SetEnvType(0xFF);

                RegisterEvent(RegisterEventArgs(VTModule::ChipIndex, regs, SlotUs, playAtUs, envWritten));
            }

            UpdateSpec();

            RealEndAll = RealEndAll && RealEnd[i];
        }

        if (!RealEndAll)
            FrameSynthesizer(buf);
    }
}

void AY::CalculateLevelTables()
{
    int level;

    int indexA = IndexA_L;
    int indexB = IndexB_L;
    int indexC = IndexC_L;

    int left = indexA + indexB + indexC;
    int right = IndexA_R + IndexB_R + IndexC_R;

    if (WaveOutAPI::NumberOfChannels == 2) {
        if (left < right)
            left = right;
    } else {
        left = left + right;
        indexA += IndexA_R;
        indexB += IndexB_R;
        indexC += IndexC_R;
    }

    if (left == 0)
        left++;

    if (WaveOutAPI::SampleBit == 8)
        right = 127;
    else
        right = 32767;

    left = 255 * right / left;

    switch (EmulatingChip) {
    case ChipType::AY:
        for (int i = 0; i < 16; i++) {
            // Channel A
            level = RoundToInt(indexA / 255.0 * Amplitudes_AY[i]);
            level = RoundToInt(level / 65535.0 * left);
            LevelA_L[i * 2] = level;
            LevelA_L[i * 2 + 1] = level;
            level = RoundToInt(IndexA_R / 255.0 * Amplitudes_AY[i]);
            level = RoundToInt(level / 65535.0 * left);
            LevelA_R[i * 2] = level;
            LevelA_R[i * 2 + 1] = level;

            // Channel B
            level = RoundToInt(indexB / 255.0 * Amplitudes_AY[i]);
            level = RoundToInt(level / 65535.0 * left);
            LevelB_L[i * 2] = level;
            LevelB_L[i * 2 + 1] = level;
            level = RoundToInt(IndexB_R / 255.0 * Amplitudes_AY[i]);
            level = RoundToInt(level / 65535.0 * left);
            LevelB_R[i * 2] = level;
            LevelB_R[i * 2 + 1] = level;

            // Channel C
            level = RoundToInt(indexC / 255.0 * Amplitudes_AY[i]);
            level = RoundToInt(level / 65535.0 * left);
            LevelC_L[i * 2] = level;
            LevelC_L[i * 2 + 1] = level;
            level = RoundToInt(IndexC_R / 255.0 * Amplitudes_AY[i]);
            level = RoundToInt(level / 65535.0 * left);
            LevelC_R[i * 2] = level;
            LevelC_R[i * 2 + 1] = level;
        }
        break;
    case ChipType::YM:
        for (int i = 0; i < 32; i++) {
            // Channel A
            level = RoundToInt(indexA / 255.0 * Amplitudes_YM[i]);
            LevelA_L[i] = RoundToInt(level / 65535.0 * left);
            level = RoundToInt(IndexA_R / 255.0 * Amplitudes_YM[i]);
            LevelA_R[i] = RoundToInt(level / 65535.0 * left);

            // Channel B
            level = RoundToInt(indexB / 255.0 * Amplitudes_YM[i]);
            LevelB_L[i] = RoundToInt(level / 65535.0 * left);
            level = RoundToInt(IndexB_R / 255.0 * Amplitudes_YM[i]);
            LevelB_R[i] = RoundToInt(level / 65535.0 * left);

            // Channel C
            level = RoundToInt(indexC / 255.0 * Amplitudes_YM[i]);
            LevelC_L[i] = RoundToInt(level / 65535.0 * left);
            level = RoundToInt(IndexC_R / 255.0 * Amplitudes_YM[i]);
            LevelC_R[i] = RoundToInt(level / 65535.0 * left);
        }
        break;
    case ChipType::None:
        break;
    }

    double globalVolume = std::exp(Main::GlobalVolume * std::log(2.0) / Main::GlobalVolumeMax) - 1;

    for (int i = 0; i < 32; i++) {
        LevelA_L[i] = RoundToInt(LevelA_L[i] * globalVolume);
        LevelA_R[i] = RoundToInt(LevelA_R[i] * globalVolume);
        LevelB_L[i] = RoundToInt(LevelB_L[i] * globalVolume);
        LevelB_R[i] = RoundToInt(LevelB_R[i] * globalVolume);
        LevelC_L[i] = RoundToInt(LevelC_L[i] * globalVolume);
        LevelC_R[i] = RoundToInt(LevelC_R[i] * globalVolume);
    }
}

void AY::SetDefault(int samRate, int nChan, int samBit)
{
    WaveOutAPI::SampleRate = samRate;

    AYFreq = AYFreqDefault;

    WaveOutAPI::InterruptFreq = InterruptFreqDefault;

    double tickHz = WaveOutAPI::InterruptFreq / 1000.0;
    SlotUs = static_cast<int>(1000000.0 / tickHz);

    DelayInTiks = RoundToInt(8192.0 / WaveOutAPI::SampleRate * AYFreq);
    AYTiksInInterrupt = static_cast<uint32_t>(RoundHalfEven(AYFreq / (tickHz * 8.0)));

    WaveOutAPI::SampleBit = samBit;
    WaveOutAPI::BufferCount = WaveOutAPI::BufferCountDefault;
    WaveOutAPI::BufferLengthMs = WaveOutAPI::BufferLengthMsDefault;
    WaveOutAPI::BufferLength = RoundToInt(WaveOutAPI::BufferLengthMs * WaveOutAPI::SampleRate / 1000.0);
    WaveOutAPI::NumberOfChannels = nChan;

    StdChannelsAllocation = StdChannelsAllocationDefault;

    IndexA_L = IndexA_L_Default;
    IndexA_R = IndexA_R_Default;
    IndexB_L = IndexB_L_Default;
    IndexB_R = IndexB_R_Default;
    IndexC_L = IndexC_L_Default;
    IndexC_R = IndexC_R_Default;

    EmulatingChip = ChipType::YM;

    CalculateLevelTables();
    InitPlayGrid();

    FilterEnabled = true;
    FilterLength = FilterLengthDefault;
    FilterKernel.resize(FilterLength + 1);

    CalcFiltCoefs();

    DelayLineL.resize(FilterLength + 1);
    DelayLineR.resize(FilterLength + 1);
    FilterIndex = 0;

    SoundChip[0] = nullptr;

    for (int i = 0; i < ChipCount; i++)
        SoundChip[i] = std::make_unique<vt::SoundChip>();
}

std::string AY::ToggleChanMode()
{
    StdChannelsAllocation++;

    if (StdChannelsAllocation > 3)
        StdChannelsAllocation = 0;

    return SetStdChannelsAllocation(StdChannelsAllocation);
}

std::string AY::SetStdChannelsAllocation(int ca)
{
    auto lock = WaveOutAPI::LockAudio();

    std::string result;

    StdChannelsAllocation = ca;

    switch (StdChannelsAllocation) {
    case 0:
        VTModule::CenterChannel = 0;
        result = "Mono";
        Main::Panoram[0] = 128;
        Main::Panoram[1] = 128;
        Main::Panoram[2] = 128;
        break;
    case 1:
        VTModule::CenterChannel = 1;
        result = "ABC";
        Main::Panoram[0] = 64;
        Main::Panoram[1] = 128;
        Main::Panoram[2] = 192;
        break;
    case 2:
        VTModule::CenterChannel = 2;
        result = "ACB";
        Main::Panoram[0] = 64;
        Main::Panoram[1] = 192;
        Main::Panoram[2] = 128;
        break;
    case 3:
        VTModule::CenterChannel = 0;
        result = "BAC";
        Main::Panoram[0] = 128;
        Main::Panoram[1] = 64;
        Main::Panoram[2] = 192;
        break;
    case 4:
        VTModule::CenterChannel = 2;
        result = "BCA";
        Main::Panoram[0] = 192;
        Main::Panoram[1] = 64;
        Main::Panoram[2] = 128;
        break;
    case 5:
        VTModule::CenterChannel = 0;
        result = "CAB";
        Main::Panoram[0] = 128;
        Main::Panoram[1] = 192;
        Main::Panoram[2] = 64;
        break;
    case 6:
        VTModule::CenterChannel = 1;
        result = "CBA";
        Main::Panoram[0] = 192;
        Main::Panoram[1] = 128;
        Main::Panoram[2] = 64;
        break;
    }

    IndexA_L = static_cast<uint8_t>(0xFF - Main::Panoram[0]);
    IndexA_R = Main::Panoram[0];
    IndexB_L = static_cast<uint8_t>(0xFF - Main::Panoram[1]);
    IndexB_R = Main::Panoram[1];
    IndexC_L = static_cast<uint8_t>(0xFF - Main::Panoram[2]);
    IndexC_R = Main::Panoram[2];

    CalculateLevelTables();

    return result;
}

void AY::SetIntFreq(int frequency)
{
    bool r;

    if (frequency < 1000 || frequency > 2000000)
        return;

    r = WaveOutAPI::IsPlaying && !WaveOutAPI::HasReset && PlayMode == PlayModes::PlayModule;

    if (!r && WaveOutAPI::IsPlaying && !WaveOutAPI::HasReset)
        WaveOutAPI::StopPlaying();

    if (r)
        WaveOutAPI::ResetPlaying();

    WaveOutAPI::InterruptFreq = frequency;

    AYTiksInInterrupt = static_cast<uint32_t>(RoundHalfEven(AYFreq / (WaveOutAPI::InterruptFreq / 1000.0 * 8.0)));

    InitPlayGrid();

    if (r) {
        // TChildWin.PlayingWindow[0].RerollToLine(0);
        AppEvents::SendEvent(EventType::RerollToLine, 0);
        WaveOutAPI::UnResetPlaying();
    }
}

void AY::SetSampleRate(int sampleRate)
{
    if (sampleRate == WaveOutAPI::SampleRate)
        return;

    if (RenderEngine < 2 && sampleRate > 96000)
        sampleRate = 96000;

    WaveOutAPI::SampleRate = sampleRate;

    DelayInTiks = RoundToInt(8192.0 / WaveOutAPI::SampleRate * AYFreq);

    WaveOutAPI::BufferLength = RoundToInt(WaveOutAPI::BufferLengthMs * WaveOutAPI::SampleRate / 1000.0);

    InitPlayGrid();

    CalcFiltCoefs();
}

void AY::SetBuffers(int length, int numberOfBuffers)
{
    if (WaveOutAPI::BufferLengthMs == length && WaveOutAPI::BufferCount == numberOfBuffers)
        return;

    WaveOutAPI::BufferLengthMs = length;
    WaveOutAPI::BufferCount = numberOfBuffers;
    WaveOutAPI::BufferLength = RoundToInt(WaveOutAPI::BufferLengthMs * WaveOutAPI::SampleRate / 1000.0);

    InitPlayGrid();
}

namespace {

void SelectSynthesizer(int engineIndex, int sampleBit)
{
    if (engineIndex == 2)
        AY::Synthesizer = AY::Synthesizer_Ayumi;
    else if (engineIndex == 0) {
        if (WaveOutAPI::NumberOfChannels == 2)
            AY::Synthesizer = sampleBit == 8 ? AY::Synthesizer_Stereo8 : AY::Synthesizer_Stereo16;
        else
            AY::Synthesizer = sampleBit == 8 ? AY::Synthesizer_Mono8 : AY::Synthesizer_Mono16;
    } else {
        if (WaveOutAPI::NumberOfChannels == 2)
            AY::Synthesizer = sampleBit == 8 ? AY::Synthesizer_Stereo8_P : AY::Synthesizer_Stereo16_P;
        else
            AY::Synthesizer = sampleBit == 8 ? AY::Synthesizer_Mono8_P : AY::Synthesizer_Mono16_P;
    }
}

} // namespace

void AY::SetBitRate(int sampleBit)
{
    WaveOutAPI::SampleBit = sampleBit;

    if (RenderEngine == 2) {
        Synthesizer = Synthesizer_Ayumi;

        if (WaveOutAPI::SampleBit == 8)
            WaveOutAPI::SampleBit = 16;
    } else {
        if (WaveOutAPI::SampleBit > 16)
            WaveOutAPI::SampleBit = 16;

        // (C# chose on the argument, not on the clamped SampleBit.)
        SelectSynthesizer(RenderEngine, sampleBit);
    }

    CalculateLevelTables();
}

void AY::SetNChans(int numberOfChannels)
{
    WaveOutAPI::NumberOfChannels = numberOfChannels;

    SelectSynthesizer(RenderEngine, WaveOutAPI::SampleBit);

    CalculateLevelTables();
}

void AY::Set_Engine(int engineIndex)
{
    bool isPlaying = WaveOutAPI::IsPlaying;

    if (isPlaying)
        WaveOutAPI::StopPlaying();

    RenderEngine = engineIndex;
    // uint / int and long / int are integer divisions (in long) in C#.
    CurrentTik = static_cast<uint32_t>(static_cast<int64_t>(
        RoundHalfEven(static_cast<double>(static_cast<int64_t>(CurrentTik) / WaveOutAPI::SampleRate) * (AYFreq / 8.0))));
    TikCount.SetRe(static_cast<int64_t>(
        RoundHalfEven(static_cast<double>(TikCount.Re() / WaveOutAPI::SampleRate) * (AYFreq / 8.0))));

    // Ayumi render
    SelectSynthesizer(engineIndex, WaveOutAPI::SampleBit);

    if (isPlaying) {
        // TChildWin.PlayingWindow[0].RerollToLine(0);
        AppEvents::SendEvent(EventType::RerollToLine, 0);
        WaveOutAPI::StartWOThread();
    }
}

void AY::SetAYFreq(int frequency)
{
    bool r;

    if (frequency < 700000 || frequency > 3546800)
        return;

    r = WaveOutAPI::IsPlaying && RenderEngine != 2;

    if (r)
        WaveOutAPI::StopPlaying();

    {
        // Ayumi keeps playing through this (as in C#): change it between
        // two rendered buffers.
        auto lock = WaveOutAPI::LockAudio();

        AYFreq = frequency;
        DelayInTiks = RoundToInt(8192.0 / WaveOutAPI::SampleRate * AYFreq);
        AYTiksInInterrupt = static_cast<uint32_t>(RoundHalfEven(AYFreq / (WaveOutAPI::InterruptFreq / 1000.0 * 8.0)));

        CalcFiltCoefs();

        if (RenderEngine == 2) {
            for (int i = 0; i < ChipCount; i++) {
                if (!AyumiChip[i])
                    continue;

                AyumiChip[i]->SetChipFreq(AYFreq);
            }
        }
    }

    if (r) {
        // TChildWin.PlayingWindow[0].RerollToLine(0);
        AppEvents::SendEvent(EventType::RerollToLine, 0);
        WaveOutAPI::StartWOThread();
    }
}

void AY::CalcFiltCoefs()
{
    int halfLength = FilterLength / 2;
    double sumCoeffs = 0;
    double omegaC = PI * WaveOutAPI::SampleRate / (AYFreq / 8.0);
    std::vector<double> coeffTemp(FilterLength + 1);

    for (int i = 0; i <= FilterLength; i++) {
        int relTap = i - halfLength;
        double coeff = relTap == 0 ? omegaC
                                   : std::sin(omegaC * relTap) / relTap *
                                         (0.54 - 0.46 * std::cos(2.0 * PI / FilterLength * i));
        coeffTemp[i] = coeff;
        sumCoeffs += coeff;
    }

    // (C# threw if SetDefault had not sized the kernel yet.)
    if (static_cast<int>(FilterKernel.size()) < FilterLength + 1)
        FilterKernel.resize(FilterLength + 1);

    for (int i = 0; i <= FilterLength; i++)
        FilterKernel[i] = RoundToInt(coeffTemp[i] / sumCoeffs * 0x1000000);
}

void AY::SetFilter(bool filt, int m)
{
    if (FilterLength == m && FilterEnabled == filt)
        return;

    bool r = WaveOutAPI::IsPlaying && !WaveOutAPI::HasReset && PlayMode == PlayModes::PlayModule;

    if (!r && WaveOutAPI::IsPlaying && !WaveOutAPI::HasReset)
        WaveOutAPI::StopPlaying();

    if (r)
        WaveOutAPI::ResetPlaying();

    FilterEnabled = filt;

    if (FilterLength != m) {
        FilterLength = m;
        FilterKernel.resize(m + 1);

        CalcFiltCoefs();

        DelayLineL.resize(m + 1);
        DelayLineR.resize(m + 1);
        FilterIndex = 0;
    }

    if (r) {
        // TChildWin.PlayingWindow[0].RerollToLine(0);
        AppEvents::SendEvent(EventType::RerollToLine, 0);
        WaveOutAPI::UnResetPlaying();
    }
}

} // namespace vt
