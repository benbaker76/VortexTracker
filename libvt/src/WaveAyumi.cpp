// libvt: port of LibVT/WaveAyumi.cs.
#include "vt/WaveAyumi.h"

#include "vt/AY.h"
#include "vt/AppEvents.h"
#include "vt/Helpers.h"
#include "vt/Main.h"
#include "vt/VTM.h"
#include "vt/VTModule.h"
#include "vt/WaveOutAPI.h"

#include <algorithm>
#include <fstream>
#include <system_error>

namespace vt {

namespace {

void Report(const ProgressBarEventArgs& e)
{
    if (WaveAyumi::Progress)
        WaveAyumi::Progress(e);
}

// (byte)Math.Round(x) in .NET 8 on x86-64: converted through int32 and
// truncated to 8 bits (wraps). Only reachable for |level| > ~1.0.
inline uint8_t ToByte(double x) { return static_cast<uint8_t>(static_cast<int32_t>(RoundHalfEven(x))); }

// (short)Math.Round(x) / (int)Math.Round(x): x is within range here (|level| <= 1.6).
inline int16_t ToInt16(double x) { return static_cast<int16_t>(RoundHalfEven(x)); }
inline int32_t ToInt32(double x) { return static_cast<int32_t>(RoundHalfEven(x)); }

inline void PutLE(uint8_t* p, uint32_t v, int bytes)
{
    for (int i = 0; i < bytes; i++)
        p[i] = static_cast<uint8_t>(v >> (8 * i));
}

// Keeps Render off the player state while the export runs.
struct ExportGuard {
    ExportGuard() { WaveOutAPI::Exporting = true; }
    ~ExportGuard() { WaveOutAPI::Exporting = false; }
};

} // namespace

std::string WaveAyumi::CreateWaveAyumi(const std::filesystem::path& fileName)
{
    int i;
    std::array<std::unique_ptr<Ayumi>, 3> ayumi;

    ExportGuard guard;

    AppEvents::SendEvent(EventType::SetControlsForExport, false);

    PlayAll = ExportSelected;

    if (ExportSeparate) {
        Separate = true;
        NumChannels = 1;
    } else
        Separate = false;

    CurChan = 0;
    Names = "";

    for (;;) { // MainLoop:
        PrevPatNum[1] = 0;
        PrevPosNum[1] = 0;
        PrevPatNum[2] = 0;
        PrevPosNum[2] = 0;

        IsrCounter = 1;
        CurPosition = 0;

        PrevChanAlloc = Main::ChanAllocIndex;
        PrevLoopAllowed = AY::LoopAllowed;

        // If mono, then set ABC
        if (Main::ChanAllocIndex == 0)
            AppEvents::SendEvent(EventType::SetChannelsAllocation, 1);

        if (WaveOutAPI::IsPlaying)
            WaveOutAPI::StopPlaying();

        AY::PlayMode = PlayModes::PlayModule;

        // Set chip & audio params for export
        for (i = 0; i < AY::ChipCount; i++) {
            if (!AY::PlayingModule[i])
                continue;

            ayumi[i] = std::make_unique<Ayumi>();
            ayumi[i]->Configure(IsYm, AY::AYFreq, SampleRate, AY::DCType);
            ayumi[i]->SetPan(0, Main::Panoram[0] / 255.0, false);
            ayumi[i]->SetPan(1, Main::Panoram[1] / 255.0, false);
            ayumi[i]->SetPan(2, Main::Panoram[2] / 255.0, false);
        }

        // Set from and to position
        AppEvents::SendEvent(EventType::SetFromAndToPosition);

        // Init pointer, position, delay
        WaveOutAPI::InitForAllTypes(true);

        for (i = 0; i < AY::ChipCount; i++) {
            VTModule::Module_SetPointer(AY::PlayingModule[i], i);
            VTModule::Module_SetDelay(static_cast<int8_t>(AY::PlayingModule[i]->InitialDelay));
        }

        IsPlaying_Old = WaveOutAPI::IsPlaying;
        HasReset_Old = WaveOutAPI::HasReset;
        WaveOutAPI::IsPlaying = true;
        WaveOutAPI::HasReset = true;
        AppEvents::SendEvent(EventType::RestartPlayingPosition, FromPosition);
        WaveOutAPI::IsPlaying = IsPlaying_Old;
        WaveOutAPI::HasReset = HasReset_Old;

        Report(ProgressBarEventArgs("Export to wav...", 0,
                                    PlayAll ? PositionCount + ((PositionCount - AY::PlayingModule[0]->Positions.Loop) *
                                                               WaveOutAPI::ExportLoops)
                                            : PositionCount * (WaveOutAPI::ExportLoops + 1),
                                    1, 0));

        // Prepare the temporary file and buffer
        std::filesystem::path tempFileName = fileName;
        tempFileName += ".tmp";

        {
            std::fstream tempFileStream(tempFileName, std::ios::in | std::ios::out | std::ios::binary | std::ios::trunc);
            int progress = 0;
            uint64_t tempLength = 0;

            WaveOutAPI::ExportStarted = true;
            WaveOutAPI::ExportFinished = false;

            do {
                if (Main::VTExit) // || Win32.GetAsyncKeyState(Keys.Escape) < 0)
                {
                    Report(ProgressBarEventArgs());

                    for (i = 0; i < static_cast<int>(ayumi.size()); i++)
                        ayumi[i] = nullptr;

                    tempFileStream.close();
                    std::error_code ec;
                    std::filesystem::remove(tempFileName, ec);

                    WaveOutAPI::ExportStarted = false;

                    if (Main::VTExit)
                        return std::string();

                    AY::LoopAllowed = PrevLoopAllowed;

                    AppEvents::SendEvent(EventType::SetChildPositions);
                    AppEvents::SendEvent(EventType::SetChannelsAllocation, PrevChanAlloc);
                    AppEvents::SendEvent(EventType::SetControlsForExport, true);

                    return std::string();
                }

                BytesPerSample = BitRate / 8;
                FrameBytes = BytesPerSample * NumChannels;
                TotalBytes = AudioBufferSize * FrameBytes;

                AudioBuffer.assign(static_cast<size_t>(TotalBytes), 0);

                // Make buffer and save it to the temporary file
                FillBuffer(ayumi);

                tempFileStream.write(reinterpret_cast<const char*>(AudioBuffer.data()),
                                     static_cast<std::streamsize>(FrameBytes) * RealBufferSize);
                tempLength += static_cast<uint64_t>(FrameBytes) * static_cast<uint64_t>(RealBufferSize);

                if (CurPosition != VTModule::PlayArgs[0].PositionIndex) {
                    Report(ProgressBarEventArgs(progress++));
                    CurPosition = VTModule::PlayArgs[0].PositionIndex;
                }

                if ((progress % 2) == 0)
                    AppEvents::SendEvent(EventType::DoEvents);
            } while (!WaveOutAPI::ExportFinished);

            Report(ProgressBarEventArgs());

            for (i = 0; i < static_cast<int>(ayumi.size()); i++)
                ayumi[i] = nullptr;

            // Save wav
            {
                std::ofstream fileStream(fileName, std::ios::binary | std::ios::trunc);

                WaveOutAPI::WriteWaveHeader(fileStream, static_cast<int>(tempLength), SampleRate,
                                            static_cast<int16_t>(BitRate), static_cast<int16_t>(NumChannels));

                tempFileStream.flush();
                tempFileStream.seekg(0);

                std::vector<char> chunk(1 << 16);
                while (tempFileStream) {
                    tempFileStream.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
                    const std::streamsize got = tempFileStream.gcount();
                    if (got <= 0)
                        break;
                    fileStream.write(chunk.data(), got);
                }
            }
        }

        {
            std::error_code ec;
            std::filesystem::remove(tempFileName, ec);
        }

        if (Separate) {
            SwapMixer();

            CurChan++;

            if (ayumi[2] != nullptr && CurChan < 9)
                continue; // goto MainLoop

            if (ayumi[1] != nullptr && CurChan < 6)
                continue;

            if (CurChan < 3)
                continue;
        }

        break;
    }

    AppEvents::SendEvent(EventType::SetChildPositions);
    AppEvents::SendEvent(EventType::SetChannelsAllocation, PrevChanAlloc);
    AppEvents::SendEvent(EventType::SetControlsForExport, true);

    AY::LoopAllowed = PrevLoopAllowed;

    WaveOutAPI::ExportStarted = true;
    WaveOutAPI::ExportStarted = false;

    AY::ClearRegisters();

    return std::string();
}

void WaveAyumi::SetAyumiParams(Ayumi* ayumi, int chipIndex)
{
    if (ayumi == nullptr)
        return;

    AYRegisters& regs = AY::SoundChip[chipIndex]->AYRegisters;

    ayumi->SetTone(0, regs.ToneA);
    ayumi->SetTone(1, regs.ToneB);
    ayumi->SetTone(2, regs.ToneC);

    ayumi->SetNoise(regs.Noise);

    ayumi->SetMixer(0, regs.Mixer & 1, (regs.Mixer >> 3) & 1, regs.AmplitudeA >> 4);
    ayumi->SetMixer(1, (regs.Mixer >> 1) & 1, (regs.Mixer >> 4) & 1, (regs.AmplitudeB >> 4) & 1);
    ayumi->SetMixer(2, (regs.Mixer >> 2) & 1, (regs.Mixer >> 5) & 1, (regs.AmplitudeC >> 4) & 1);

    ayumi->SetVolume(0, regs.AmplitudeA & 0x0F);
    ayumi->SetVolume(1, regs.AmplitudeB & 0x0F);
    ayumi->SetVolume(2, regs.AmplitudeC & 0x0F);

    ayumi->SetEnvelope(regs.Envelope);

    if (regs.GetEnvType() != 0xFF)
        ayumi->SetEnvelopeShape(regs.GetEnvType());

    regs.SetEnvType(0xFF);
}

void WaveAyumi::FillBuffer(std::array<std::unique_ptr<Ayumi>, 3>& ayumi)
{
    double left, right;
    constexpr double maxPeak = 1.6;
    constexpr double minPeak = -1.6;

    RealBufferSize = 0;

    for (int i = 0; i < AudioBufferSize; i++) {
        IsrCounter += IsrStep;

        if (IsrCounter >= 1) {
            IsrCounter--;

            for (int c = 0; c < AY::ChipCount; c++) {
                if (!ayumi[c] || !AY::PlayingModule[c])
                    continue;

                VTModule::Module_SetPointer(AY::PlayingModule[c], c);

                if (VTModule::Pattern_PlayCurrentLine() == PlayLineResult::PatternEnded) {
                    AppEvents::SendEvent(EventType::ChangePositions, c);

                    if (!WaveOutAPI::ExportFinished)
                        VTModule::Pattern_PlayCurrentLine();
                }

                SetAyumiParams(ayumi[c].get(), c);
            }
        }

        ayumi[0]->Process();
        ayumi[0]->RemoveDC();

        if (ayumi[1] && AY::PlayingModule[1]) {
            ayumi[1]->Process();
            ayumi[1]->RemoveDC();
        }

        if (ayumi[2] && AY::PlayingModule[2]) {
            ayumi[2]->Process();
            ayumi[2]->RemoveDC();
        }

        left = ayumi[0]->Left;
        right = ayumi[0]->Right;

        if (ayumi[1] && AY::PlayingModule[1]) {
            left += ayumi[1]->Left;
            right += ayumi[1]->Right;
        }

        if (ayumi[2] && AY::PlayingModule[2]) {
            left += ayumi[2]->Left;
            right += ayumi[2]->Right;
            left /= 1.2;
            right /= 1.2;
        }

        if (ayumi[1]) {
            left /= 1.2;
            right /= 1.2;
        }

        left = std::clamp(left, minPeak, maxPeak);
        right = std::clamp(right, minPeak, maxPeak);

        int frameOffset = i * FrameBytes;
        uint8_t* out = AudioBuffer.data() + frameOffset;

        switch (BitRate) {
        case 8: // 8-bit is unsigned PCM
            if (NumChannels == 1) {
                out[0] = ToByte(((left + right) / 2) * 127 + 128);
            } else { // stereo
                out[0] = ToByte(left * 127 + 128);
                out[1] = ToByte(right * 127 + 128);
            }
            break;

        case 16: // signed little-endian
            if (NumChannels == 1) {
                int16_t m = ToInt16(((left + right) / 2) * 0x4FFF);
                PutLE(out, static_cast<uint16_t>(m), 2);
            } else {
                int16_t l = ToInt16(left * 0x4FFF);
                int16_t r = ToInt16(right * 0x4FFF);
                PutLE(out, static_cast<uint16_t>(l), 2);
                PutLE(out + 2, static_cast<uint16_t>(r), 2);
            }
            break;

        case 24: // 24-bit signed PCM
            if (NumChannels == 1) {
                int m = ToInt32(((left + right) / 2) * 0x4FFFFF);
                PutLE(out, static_cast<uint32_t>(m), 3);
            } else {
                int l = ToInt32(left * 0x4FFFFF);
                int r = ToInt32(right * 0x4FFFFF);
                PutLE(out, static_cast<uint32_t>(l), 3);
                PutLE(out + 3, static_cast<uint32_t>(r), 3);
            }
            break;

        case 32: // signed 32-bit little-endian
            if (NumChannels == 1) {
                int m = ToInt32(((left + right) / 2) * 0x4FFFFFFF);
                PutLE(out, static_cast<uint32_t>(m), 4);
            } else {
                int l = ToInt32(left * 0x4FFFFFFF);
                int r = ToInt32(right * 0x4FFFFFFF);
                PutLE(out, static_cast<uint32_t>(l), 4);
                PutLE(out + 4, static_cast<uint32_t>(r), 4);
            }
            break;
        }

        // (Sic: the index, not the count, so the last frame of every block
        // is not written to the file. Kept for byte-exact output.)
        RealBufferSize = i;

        if (WaveOutAPI::ExportFinished)
            break;
    }
}

void WaveAyumi::SwapMixer()
{
    for (int chip = 0; chip < MaxSoundChipCount; chip++) {
        if (!AY::PlayingModule[chip])
            continue; // skip if no chip present

        for (int channel = 0; channel < 3; channel++) {
            int k = 3 * (chip * MaxSoundChipCount + channel);
            ChannelState& state = AY::PlayingModule[chip]->ChannelStates[channel];

            bool tm = StoredMix[k];
            StoredMix[k] = state.GlobalTone;
            state.GlobalTone = tm;

            tm = StoredMix[k + 1];
            StoredMix[k + 1] = state.GlobalNoise;
            state.GlobalNoise = tm;

            tm = StoredMix[k + 2];
            StoredMix[k + 2] = state.GlobalEnvelope;
            state.GlobalEnvelope = tm;
        }
    }
}

void WaveAyumi::SoloMixer(int ch)
{
    for (int i = 0; i < 3 * MaxSoundChipCount; i++) {
        bool solo = (i == ch);
        StoredMix[i * 3] = solo;     // tone
        StoredMix[i * 3 + 1] = solo; // noise
        StoredMix[i * 3 + 2] = solo; // envelope
    }
}

void WaveAyumi::HeadlessSetFromAndToPosition()
{
    if (PlayAll) {
        FromPosition = 0;
        ToPosition = AY::PlayingModule[0]->Positions.Length - 1;
    }

    PositionCount = ToPosition - FromPosition + 1;

    PrevPosNum[0] = FromPosition;
    PrevPatNum[0] = 0;
}

void WaveAyumi::HeadlessChangePositions(int chip)
{
    VTM* vtm = AY::PlayingModule[chip];
    if (!vtm)
        return;

    const int current = VTModule::PlayArgs[VTModule::ChipIndex].PositionIndex;

    if (chip != 0) {
        // Non-lead window logic
        if (current >= vtm->Positions.Length - 1)
            VTModule::Module_SetCurrentPosition(vtm->Positions.Loop);
        else
            VTModule::Module_SetCurrentPosition(current + 1);

        return;
    }

    // Lead:
    if (current == ToPosition) {
        if (PlayAll)
            VTModule::Module_SetCurrentPosition(vtm->Positions.Loop);
        else
            VTModule::Module_SetCurrentPosition(FromPosition);

        if (WaveOutAPI::ExportLoops > 0)
            WaveOutAPI::ExportLoops--;
        else
            WaveOutAPI::ExportFinished = true;
    } else
        VTModule::Module_SetCurrentPosition(current + 1);
}

} // namespace vt
