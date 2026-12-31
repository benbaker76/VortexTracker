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
    // Options' Audio format (rate, 1 or 2 channels, bits) for the player.
    // Returns the bits libvt renders: its own engines make 8 or 16, Ayumi 16
    // or 32 (24 becomes 32: there is no packed 24-bit audio stream).
    static int SetOutputFormat(int sampleRate, int channels, int bits);

    // Loads any format libvt reads. On failure the song is unchanged and
    // `error` says why.
    bool Load(const std::string& path, std::string& error);
    // A new, empty song: `chips` empty modules (one pattern, one position
    // each); 2 or 3 for TurboSound (C# NewTurboSound).
    void New(int chips = 1);
    // TurboSound joins (C# JoinChild / DisconnectButton_Click, one song here
    // rather than MDI windows): a module becomes the next chip (at most 3),
    // or chip `chip` leaves the song (never the last one). Stop playing first.
    bool AddChip(std::unique_ptr<vt::VTM> module);
    std::unique_ptr<vt::VTM> RemoveChip(int chip);
    // Made modules (File > Import MIDI): the song becomes them, untitled.
    void Replace(std::vector<std::unique_ptr<vt::VTM>> modules);
    // Every module, leaving the song empty (to join another song's chips).
    std::vector<std::unique_ptr<vt::VTM>> TakeModules();

    // Saves as Vortex Tracker text (.vt2) or compiled PT3 (asText false),
    // TurboSound chips included, as the C# SavePT3 did. A PT3 over 64 KiB
    // can't be compiled: false, with `error` saying so.
    bool Save(const std::string& path, bool asText, std::string& error);
    // Renders the whole song (no repeats) to a WAV file, as File > Export
    // WAV did with its default options. Stops playback. Blocks until done.
    bool ExportWav(const std::string& path, bool ym, int sampleRate, std::string& error);
    void SetPath(const std::string& path) { path_ = path; }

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
    // `frames` frames of the format set (WaveOutAPI::FrameBytes() each).
    static void Render(uint8_t* samples, int frames);

    // Where the sound being heard now comes from, given how many bytes the
    // device still holds. false while nothing plays.
    struct PlayPosition {
        int position = 0, pattern = 0, line = 0;  // chip 0's
        // every chip's (a TurboSound song's chips each follow their own list)
        std::array<std::array<int, 3>, 3> chips{};  // position, pattern, line
    };
    bool AudiblePosition(uint64_t queuedBytes, PlayPosition& where) const;

private:
    std::vector<std::unique_ptr<vt::VTM>> modules_;
    std::string path_;
};
