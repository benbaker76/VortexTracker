// The open song: one module per sound chip (two or three for TurboSound),
// loaded as the C# tracker loaded them, and played through libvt.
//
// libvt keeps its player state in statics, so there is one Song playing at
// a time; the audio device's callback calls Song::Render.
#pragma once

#include <vt/VTM.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class Song {
public:
    // Sets libvt's output format and defaults once, before any audio.
    static void InitEngine(int sampleRate, int channels);

    // Loads any format libvt reads. On failure the song is unchanged and
    // `error` says why.
    bool Load(const std::string& path, std::string& error);
    // A new, empty module (one pattern, one position).
    void New();

    bool Empty() const { return modules_.empty(); }
    int ChipCount() const { return static_cast<int>(modules_.size()); }
    vt::VTM* Module(int chip = 0) const
    {
        return chip < ChipCount() ? modules_[static_cast<size_t>(chip)].get() : nullptr;
    }
    const std::string& Path() const { return path_; }

    void PlayModule(bool loop = true);
    void PlayPattern(int pattern, bool loop = true);
    void Stop();
    bool Playing() const;

    // Called on the audio thread.
    static void Render(int16_t* samples, int frames, int channels);

    // Where the sound being heard now comes from, given how many bytes the
    // device still holds. false while nothing plays.
    struct PlayPosition {
        int position = 0, pattern = 0, line = 0;
    };
    bool AudiblePosition(uint64_t queuedBytes, PlayPosition& where) const;

private:
    std::vector<std::unique_ptr<vt::VTM>> modules_;
    std::string path_;
};
