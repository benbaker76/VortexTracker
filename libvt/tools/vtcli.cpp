// vtcli: loads a module with libvt as the tracker does, dumps it as .vt2 text
// and renders it twice (the live synthesizer path and the WAV export path)
// to raw PCM, mirroring tools/golden/GoldenGen step for step so the outputs
// can be compared byte for byte with the C# library's.
//
//     vtcli <module> <outBase> [seconds]
//
// writes <outBase>.vt2 (or .1.vt2, .2.vt2 ... for TurboSound),
// <outBase>.live.pcm and <outBase>.export.pcm (s16le stereo 44100 Hz).
// The order (dump, live, export) and the state carried between them are
// GoldenGen's, since libvt, like LibVT, keeps its state in statics.

#include <vt/AY.h>
#include <vt/AppEvents.h>
#include <vt/Ayumi.h>
#include <vt/FXM2VTM.h>
#include <vt/Main.h>
#include <vt/ModuleLoader.h>
#include <vt/SoundChip.h>
#include <vt/VTModule.h>
#include <vt/WaveAyumi.h>
#include <vt/WaveOutAPI.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace vt;

namespace {

constexpr int SampleRate = 44100;
constexpr int Channels = 2;
constexpr int Bits = 16;
constexpr int FrameBytes = Channels * Bits / 8;
constexpr int TracksCursorXLeft = 3;
int MaxFrames = SampleRate * 20;

std::array<int, 3> WindowPositionIndex{};

void ApplyGlobals()
{
    VTModule::FeaturesLevel = FeaturesLevel::VTII_PT36;
    VTModule::DetectFeaturesLevel = true;
    VTModule::VortexModuleHeader = true;
    VTModule::DetectModuleHeader = true;
    VTModule::UnlimitedDelay = false;
    Main::NoteTableOnLoad = static_cast<NoteTableType>(0);
    Main::DefaultChipFreq = 1750000;
    Main::DefaultIntFreq = 48828;
    Main::ManualChipFreq = 0;
    Main::GlobalVolume = 56;
    Main::GlobalVolumeMax = 64;
    Main::ChanAllocIndex = 1;
    Main::Panoram = {64, 128, 192};
    Main::LoopAllAllowed = false;
    Main::MoveBetweenPatterns = true;
    Main::EnvelopeAsNote = false;
    Main::DecBaseLinesOn = false;
    Main::DecBaseNoiseOn = false;
    Main::VTExit = false;
    AY::RenderEngine = 2;
    AY::DCType = 1;
    AY::DCCutOff = 3;
    AY::LoopAllowed = false;
    AY::PlayingModuleCount = 0;
    WaveOutAPI::IsPlaying = false;
    WaveOutAPI::HasReset = false;
    WaveOutAPI::ExportStarted = false;
    WaveOutAPI::ExportFinished = false;
    WaveOutAPI::ExportLoops = 0;
}

// ChildForm.RerollToInt
void RerollToInt(int intIndex, int chip)
{
    VTM* vtm = AY::PlayingModule[chip];
    VTModule::Module_SetPointer(vtm, chip);
    VTModule::Module_SetDelay(static_cast<int8_t>(vtm->InitialDelay));
    VTModule::Module_SetCurrentPosition(0);
    if (intIndex > 0) {
        do {
            if (VTModule::Module_PlayCurrentLine() == PlayLineResult::AllPatternsEnded) {
                if (!AY::LoopAllowed && (!Main::LoopAllAllowed || AY::ChipCount != 1)) {
                    AY::RealEnd[chip] = true;
                    AY::SoundChip[chip]->SetAmplitudeA(0);
                    AY::SoundChip[chip]->SetAmplitudeB(0);
                    AY::SoundChip[chip]->SetAmplitudeC(0);
                }
            }
        } while (VTModule::PlayArgs[chip].IntCount < intIndex && !AY::RealEnd[chip]);
        WaveOutAPI::LineReady = true;
    }
}

// ChildForm.RestartPlayingPosition on the lead window, without UnResetPlaying
void RestartPlayingPosition(int position)
{
    if (!WaveOutAPI::IsPlaying || AY::PlayMode == PlayModes::PlayLine)
        return;
    VTM* vtm = AY::PlayingModule[0];
    if (position > vtm->Positions.Length - 1)
        return;
    WaveOutAPI::InitForAllTypes(true);
    VTModule::Module_SetPointer(vtm, 0);
    VTModule::Module_SetDelay(static_cast<int8_t>(vtm->InitialDelay));
    VTModule::Module_SetCurrentPosition(0);
    if (position > 0) {
        PlayLineResult r;
        do
            r = VTModule::Module_PlayCurrentLine();
        while (r != PlayLineResult::AllPatternsEnded && VTModule::PlayArgs[0].PositionIndex != position);
        WaveOutAPI::LineReady = true;
    }
    for (int i = 1; i < AY::ChipCount; i++)
        RerollToInt(VTModule::PlayArgs[0].IntCount, i);
}

// ChildForm.ChangePositions, lead window = chip 0
void ChangePositions(int chip)
{
    VTM* vtm = AY::PlayingModule[chip];
    const int ci = VTModule::ChipIndex;
    if (chip != 0) {
        if (WindowPositionIndex[chip] >= vtm->Positions.Length - 1)
            VTModule::Module_SetCurrentPosition(vtm->Positions.Loop);
        else
            VTModule::Module_SetCurrentPosition(VTModule::PlayArgs[ci].PositionIndex + 1);
        WindowPositionIndex[chip] = VTModule::PlayArgs[ci].PositionIndex;
        return;
    }
    if (VTModule::PlayArgs[ci].PositionIndex == WaveAyumi::ToPosition) {
        if (WaveAyumi::PlayAll)
            VTModule::Module_SetCurrentPosition(vtm->Positions.Loop);
        else
            VTModule::Module_SetCurrentPosition(WaveAyumi::FromPosition);
        if (WaveOutAPI::ExportLoops > 0)
            WaveOutAPI::ExportLoops--;
        else
            WaveOutAPI::ExportFinished = true;
    } else {
        VTModule::Module_SetCurrentPosition(VTModule::PlayArgs[ci].PositionIndex + 1);
    }
    WindowPositionIndex[0] = VTModule::PlayArgs[ci].PositionIndex;
}

void InstallHeadlessUi()
{
    AppEvents::IsOnUIThread = [] { return true; };
    AppEvents::Dispatcher = [](AppEventArgs& e) {
        switch (e.EventType) {
        case EventType::MessageBox: {
            auto buttons = std::any_cast<MyMessageBoxButtons>(e.Params.at(2));
            const bool yesNo = buttons == MyMessageBoxButtons::YesNo || buttons == MyMessageBoxButtons::YesNoCancel;
            e.Result = yesNo ? 6 : 1;
            break;
        }
        case EventType::SetFromAndToPosition:
            WaveAyumi::FromPosition = 0;
            WaveAyumi::ToPosition = AY::PlayingModule[0]->Positions.Length - 1;
            WaveAyumi::PositionCount = WaveAyumi::ToPosition - WaveAyumi::FromPosition + 1;
            break;
        case EventType::RestartPlayingPosition:
            RestartPlayingPosition(std::any_cast<int>(e.Params.at(0)));
            break;
        case EventType::ChangePositions:
            ChangePositions(std::any_cast<int>(e.Params.at(0)));
            break;
        default:  // FXMDialog: keep the computed values; the rest is UI only
            break;
        }
        e.Complete();
    };
}

using Modules = std::vector<std::unique_ptr<VTM>>;

bool LoadLikeApp(const std::string& path, Modules& mods)
{
    ApplyGlobals();
    mods.clear();
    std::unique_ptr<VTM> vtm2, vtm3;
    int cnt = 0;
    for (int iter = 0; iter < 3; iter++) {
        auto child = std::make_unique<VTM>();
        if (!ModuleLoader::LoadTrackerModule(path, iter, cnt, child, vtm2, vtm3))
            return false;
        mods.push_back(std::move(child));
        if (iter + 1 >= cnt)
            break;
    }
    for (auto& m : mods) {
        for (int i = 1; i < 32; i++) {
            if (!m->Samples[i])
                continue;
            m->Samples[i]->Enabled = true;
            for (int j = m->Samples[i]->Length; j < MaxSampleLength; j++)
                m->Samples[i]->Ticks[j] = SampleTick{};
        }
        for (int i = 1; i < 32; i++) {
            if (!m->Ornaments[i])
                continue;
            for (int j = m->Ornaments[i]->Length; j < MaxOrnamentLength; j++)
                m->Ornaments[i]->Offsets[j] = 0;
        }
    }
    return true;
}

void CommonAySetup(const Modules& mods)
{
    AY::ChipCount = MaxSoundChipCount;
    AY::SetDefault(AY::SampleRateDefault, 2, 16);
    AY::SetSampleRate(SampleRate);
    AY::SetBitRate(Bits);
    AY::SetNChans(Channels);
    AY::SetBuffers(WaveOutAPI::BufferLengthMsDefault, WaveOutAPI::BufferCountDefault);
    AY::ChipCount = static_cast<int>(mods.size());
    AY::LoopAllowed = false;
    AY::ActiveModule = mods[0].get();
    for (int i = 0; i < 3; i++)
        AY::PlayingModule[i] = i < static_cast<int>(mods.size()) ? mods[i].get() : nullptr;
}

void RenderLive(const Modules& mods, const std::string& pcmPath)
{
    CommonAySetup(mods);
    AY::PlayMode = PlayModes::PlayModule;
    for (int i = 0; i < AY::ChipCount; i++) {
        VTModule::Module_SetPointer(AY::PlayingModule[i], i);
        VTModule::Module_SetDelay(static_cast<int8_t>(AY::PlayingModule[i]->InitialDelay));
        VTModule::Module_SetCurrentPosition(0);
    }
    WaveOutAPI::InitForAllTypes(true);
    AY::SetAYFreq(AY::ActiveModule->ChipFreq);
    AY::SetIntFreq(AY::ActiveModule->IntFreq);
    WaveOutAPI::ExportStarted = false;
    const int samplesPerBuffer = (WaveOutAPI::SampleRate * WaveOutAPI::BufferLengthMs) / 1000;
    WaveOutAPI::BufferLength = samplesPerBuffer;
    WaveOutAPI::BufferPosition = samplesPerBuffer;
    for (auto& a : AY::AyumiChip)
        a.reset();
    for (int i = 0; i < AY::ChipCount; i++) {
        AY::AyumiChip[i] = std::make_unique<Ayumi>();
        AY::AyumiChip[i]->Configure(AY::EmulatingChip == ChipType::YM, AY::AYFreq, WaveOutAPI::SampleRate, AY::DCType);
        AY::AyumiChip[i]->SetDCCutoff(AY::DCCutOff);
        for (int c = 0; c < 3; c++)
            AY::AyumiChip[i]->SetPan(c, Main::Panoram[c] / 255.0, false);
    }
    WaveOutAPI::HasReset = false;

    std::vector<uint8_t> buf(static_cast<size_t>(samplesPerBuffer) * FrameBytes);
    std::ofstream out(pcmPath, std::ios::binary);
    int frames = 0;
    while (frames < MaxFrames) {
        AY::MakeBuffer(buf.data());
        const int n = WaveOutAPI::BufferPosition;
        const int take = std::min(n, MaxFrames - frames);
        out.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(take) * FrameBytes);
        frames += take;
        if (AY::RealEndAll)
            break;
        if (n < samplesPerBuffer)
            throw std::runtime_error("short buffer without RealEndAll");
    }
    for (auto& a : AY::AyumiChip)
        a.reset();
}

void RenderExport(const Modules& mods, const std::string& outBase, const std::string& pcmPath)
{
    CommonAySetup(mods);
    AY::SetAYFreq(mods[0]->ChipFreq);
    AY::SetIntFreq(mods[0]->IntFreq);
    WaveAyumi::IsYm = true;
    WaveAyumi::SampleRate = SampleRate;
    WaveAyumi::BitRate = Bits;
    WaveAyumi::NumChannels = Channels;
    WaveAyumi::ExportSelected = true;
    WaveAyumi::ExportSeparate = false;
    WaveAyumi::IsrStep = (mods[0]->IntFreq / 1000.0) / SampleRate;
    WaveOutAPI::ExportLoops = 0;
    WindowPositionIndex = {};

    const std::string wav = outBase + ".export.tmp.wav";
    Main::VTExit = false;
    WaveAyumi::CreateWaveAyumi(wav);
    std::ifstream in(wav, std::ios::binary);
    std::vector<char> all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    std::filesystem::remove(wav);
    if (all.size() < 44)
        throw std::runtime_error("export wrote no WAV");
    const int total = static_cast<int>((all.size() - 44) / FrameBytes);
    const int frames = std::min(total, MaxFrames);
    std::ofstream out(pcmPath, std::ios::binary);
    out.write(all.data() + 44, static_cast<std::streamsize>(frames) * FrameBytes);
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 3) {
        std::fprintf(stderr, "usage: vtcli <module> <outBase> [seconds]\n");
        return 2;
    }
    const std::string path = argv[1];
    const std::string outBase = argv[2];
    if (argc > 3)
        MaxFrames = SampleRate * std::max(1, std::atoi(argv[3]));
    InstallHeadlessUi();

    int status = 0;
    try {
        Modules mods;
        if (!LoadLikeApp(path, mods)) {
            std::printf("rejected\n");
            return 3;
        }
        for (size_t i = 0; i < mods.size(); i++) {
            const std::string name =
                mods.size() == 1 ? outBase + ".vt2" : outBase + "." + std::to_string(i + 1) + ".vt2";
            std::filesystem::remove(name);
            VTModule::Module_SetPointer(mods[i].get(), static_cast<int>(i));
            VTModule::VTM2TextFile(name, *mods[i], i > 0, TracksCursorXLeft);
        }
        std::printf("loaded %zu chip(s)\n", mods.size());
    } catch (const std::exception& e) {
        std::printf("load exception: %s\n", e.what());
        return 4;
    }
    try {
        Modules mods;
        LoadLikeApp(path, mods);
        RenderLive(mods, outBase + ".live.pcm");
    } catch (const std::exception& e) {
        std::printf("live exception: %s\n", e.what());
        status = 5;
    }
    try {
        Modules mods;
        LoadLikeApp(path, mods);
        RenderExport(mods, outBase, outBase + ".export.pcm");
    } catch (const std::exception& e) {
        std::printf("export exception: %s\n", e.what());
        status = 6;
    }
    return status;
}
