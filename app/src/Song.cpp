#include "Song.h"

#include <algorithm>

#include <vt/AY.h>
#include <vt/Headless.h>
#include <vt/PT32VTM.h>
#include <vt/VTM2PT3.h>
#include <vt/WaveAyumi.h>
#include <vt/ZXModule.h>
#include <vt/Main.h>
#include <vt/ModuleLoader.h>
#include <vt/VTModule.h>
#include <vt/WaveOutAPI.h>

#include <exception>
#include <filesystem>
#include <fstream>

void Song::InitEngine(int sampleRate, int channels)
{
    vt::WaveOutAPI::SampleRate = sampleRate;
    vt::WaveOutAPI::NumberOfChannels = channels;
    vt::WaveOutAPI::SampleBit = 16;
    vt::AY::ChipCount = vt::MaxSoundChipCount;
    vt::AY::SetDefault(sampleRate, channels, 16);
    vt::AY::SetSampleRate(sampleRate);
    vt::AY::SetBitRate(16);
    vt::AY::SetNChans(channels);
    vt::AY::SetBuffers(vt::WaveOutAPI::BufferLengthMsDefault, vt::WaveOutAPI::BufferCountDefault);
}

bool Song::Load(const std::string& path, std::string& error)
{
    Stop();
    std::vector<std::unique_ptr<vt::VTM>> loaded;
    std::unique_ptr<vt::VTM> vtm2, vtm3;
    int count = 0;
    try {
        for (int iter = 0; iter < 3; iter++) {
            auto chip = std::make_unique<vt::VTM>();
            if (!vt::ModuleLoader::LoadTrackerModule(path, iter, count, chip, vtm2, vtm3)) {
                error = "Not a module Vortex Tracker can read.";
                return false;
            }
            loaded.push_back(std::move(chip));
            if (iter + 1 >= count)
                break;
        }
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    // ChildForm.LoadTrackerModule's tidying: samples enabled, the unused
    // tail of samples and ornaments cleared
    for (auto& m : loaded) {
        for (int i = 1; i < 32; i++) {
            if (auto& s = m->Samples[i]) {
                s->Enabled = true;
                for (int j = s->Length; j < vt::MaxSampleLength; j++)
                    s->Ticks[j] = vt::SampleTick{};
            }
            if (auto& o = m->Ornaments[i]) {
                for (int j = o->Length; j < vt::MaxOrnamentLength; j++)
                    o->Offsets[j] = 0;
            }
        }
    }
    modules_ = std::move(loaded);
    path_ = path;
    return true;
}

void Song::New(int chips)
{
    Stop();
    modules_.clear();
    for (int i = 0; i < std::clamp(chips, 1, 3); i++) {
        auto m = std::make_unique<vt::VTM>();
        m->Patterns[0] = std::make_unique<vt::Pattern>();
        m->Positions.Length = 1;
        m->Positions.Value[0] = 0;
        modules_.push_back(std::move(m));
    }
    path_.clear();
}

void Song::Replace(std::vector<std::unique_ptr<vt::VTM>> modules)
{
    Stop();
    modules_ = std::move(modules);
    path_.clear();
}

std::vector<std::unique_ptr<vt::VTM>> Song::TakeModules()
{
    Stop();
    std::vector<std::unique_ptr<vt::VTM>> m = std::move(modules_);
    modules_.clear();
    return m;
}

bool Song::AddChip(std::unique_ptr<vt::VTM> module)
{
    if (!module || ChipCount() >= 3)
        return false;
    Stop();
    modules_.push_back(std::move(module));
    return true;
}

std::unique_ptr<vt::VTM> Song::RemoveChip(int chip)
{
    if (ChipCount() <= 1 || chip < 0 || chip >= ChipCount())
        return nullptr;
    Stop();
    auto m = std::move(modules_[static_cast<size_t>(chip)]);
    modules_.erase(modules_.begin() + chip);
    return m;
}

void Song::PlayModule(bool loop)
{
    if (Empty())
        return;
    vt::WaveOutAPI::StopPlaying();
    vt::WaveOutAPI::EnqueuePlayModule(Module(0), Module(1), Module(2), ChipCount(), loop);
}

void Song::PlayPattern(int pattern, bool loop)
{
    if (Empty() || !Module(0)->Patterns[static_cast<size_t>(pattern)])
        return;
    vt::WaveOutAPI::StopPlaying();
    vt::WaveOutAPI::EnqueuePlayPattern(Module(0), Module(1), Module(2), ChipCount(), loop, pattern);
}

void Song::Stop()
{
    if (vt::WaveOutAPI::IsPlaying)
        vt::WaveOutAPI::StopPlaying();
}

bool Song::Playing() const { return vt::WaveOutAPI::IsPlaying; }

void Song::Render(uint8_t* samples, int frames)
{
    vt::WaveOutAPI::Render(samples, frames * vt::WaveOutAPI::FrameBytes());
}

int Song::SetOutputFormat(int sampleRate, int channels, int bits)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    vt::WaveOutAPI::SampleRate = sampleRate;
    vt::AY::SetSampleRate(sampleRate);
    vt::AY::SetNChans(std::clamp(channels, 1, 2));
    vt::AY::SetBitRate(bits == 24 ? 32 : bits);
    return vt::WaveOutAPI::SampleBit;
}

bool Song::AudiblePosition(uint64_t queuedBytes, PlayPosition& where) const
{
    if (!Playing())
        return false;
    std::array<vt::PlayInfo, 3> info;
    if (!vt::WaveOutAPI::GetAudiblePlayPosition(queuedBytes, info))
        return false;
    where.position = info[0].Position;
    where.pattern = info[0].Pattern;
    where.line = info[0].Line;
    for (size_t c = 0; c < 3; c++)
        where.chips[c] = {info[c].Position, info[c].Pattern, info[c].Line};
    return true;
}

bool Song::Save(const std::string& path, bool asText, std::string& error)
{
    if (Empty()) {
        error = "Nothing to save.";
        return false;
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        error = "Can't write " + path;
        return false;
    }
    if (asText) {
        // the chips one after another; the 2nd and 3rd without the header
        // lines (C#'s append), into one stream rather than reopening the
        // file, which in C# overwrote the start of it
        for (int i = 0; i < ChipCount(); i++)
            vt::VTModule::VTM2TextFile(out, *Module(i), i > 0, 3);
    } else {
        static const char* TooBig =
            "Can't compile the module: PT3 modules are limited to 64 KiB. It can still be saved as text (.vt2).";
        vt::VTM2PT3 compiler;
        vt::PT3 pt3;
        std::vector<uint8_t> data(65536);
        int size = 0;
        uint16_t sizes[3] = {};
        for (int i = 0; i < ChipCount(); i++) {
            if (!compiler.Initialize(data, pt3, *Module(i), size)) {
                error = TooBig;
                return false;
            }
            out.write(reinterpret_cast<const char*>(data.data()), size);
            sizes[i] = static_cast<uint16_t>(size);
        }
        // TurboSound: the trailer that says where the modules are
        if (ChipCount() == 3) {
            vt::TSData3 ts("PT3!", "PT3!", "02TS", "03TS");
            ts.Size0 = sizes[0];
            ts.Size1 = sizes[1];
            ts.Size2 = sizes[2];
            const auto bytes = ts.ToBytes();
            out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        } else if (ChipCount() == 2) {
            vt::TSData2 ts("PT3!", "PT3!", "02TS");
            ts.Size1 = sizes[0];
            ts.Size2 = sizes[1];
            const auto bytes = ts.ToBytes();
            out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        }
    }
    out.close();
    if (!out) {
        error = "Writing " + path + " failed.";
        return false;
    }
    path_ = path;
    return true;
}

bool Song::ExportWav(const std::string& path, bool ym, int sampleRate, std::string& error)
{
    if (Empty()) {
        error = "Nothing to export.";
        return false;
    }
    Stop();
    {
        auto lock = vt::WaveOutAPI::LockAudio();
        vt::AY::ChipCount = ChipCount();
        vt::AY::LoopAllowed = false;
        vt::AY::ActiveModule = Module(0);
        for (int i = 0; i < 3; i++)
            vt::AY::PlayingModule[i] = Module(i);
        vt::AY::SetAYFreq(Module(0)->ChipFreq);
        vt::AY::SetIntFreq(Module(0)->IntFreq);
    }
    vt::WaveAyumi::IsYm = ym;
    vt::WaveAyumi::SampleRate = sampleRate;
    vt::WaveAyumi::BitRate = 16;
    vt::WaveAyumi::NumChannels = 2;
    vt::WaveAyumi::ExportSelected = true;  // the whole song
    vt::WaveAyumi::ExportSeparate = false;
    vt::WaveAyumi::IsrStep = (Module(0)->IntFreq / 1000.0) / sampleRate;
    vt::WaveOutAPI::ExportLoops = 0;
    vt::Headless::BeginExport();
    try {
        vt::WaveAyumi::CreateWaveAyumi(path);
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    if (!std::filesystem::exists(path)) {
        error = "The export wrote nothing.";
        return false;
    }
    return true;
}
