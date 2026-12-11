#include "Song.h"

#include <vt/AY.h>
#include <vt/Main.h>
#include <vt/ModuleLoader.h>
#include <vt/VTModule.h>
#include <vt/WaveOutAPI.h>

#include <exception>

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

void Song::New()
{
    Stop();
    modules_.clear();
    auto m = std::make_unique<vt::VTM>();
    m->Patterns[0] = std::make_unique<vt::Pattern>();
    m->Positions.Length = 1;
    m->Positions.Value[0] = 0;
    modules_.push_back(std::move(m));
    path_.clear();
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

void Song::Render(int16_t* samples, int frames, int channels)
{
    vt::WaveOutAPI::Render(reinterpret_cast<uint8_t*>(samples),
                           frames * channels * static_cast<int>(sizeof(int16_t)));
}

bool Song::AudiblePosition(uint64_t queuedBytes, PlayPosition& where) const
{
    if (!Playing())
        return false;
    std::array<vt::PlayInfo, 3> info;
    if (!vt::WaveOutAPI::GetAudiblePlayPosition(queuedBytes, info))
        return false;
    where = {info[0].Position, info[0].Pattern, info[0].Line};
    return true;
}
