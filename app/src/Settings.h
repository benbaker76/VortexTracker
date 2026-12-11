// The tracker's settings, kept in VortexTracker.ini in the user's preference
// folder (SDL_GetPrefPath; the browser's IndexedDB-backed one on the web).
#pragma once

#include <string>
#include <vector>

struct Settings {
    // [Audio]
    std::string audioDevice;          // empty: the system default
    int sampleRate = 44100;

    // [Chip]
    bool ym = true;                   // false: AY-3-8910 levels
    int channelAllocation = 1;        // 0 mono, 1 ABC, 2 ACB, 3 BAC, 4 BCA, 5 CAB, 6 CBA
    int globalVolume = 56;            // of 64

    // [Editor]
    std::string face = "consolamono"; // one of gfx::MsdfText::FaceNames(): the original used Consolas
    int fontSize = 16;                // points, as the original's TrackFontSize (minimum 12)
    bool followPlay = true;
    std::string theme = "FruityLoops";  // a C# colour theme by name (the original's screenshots); empty: built-in dark
    // [Plugins]
    std::string plugins = "OrGen";    // the enabled ones, "a;b"

    // [MIDI]
    std::string midiInput;
    std::string midiOutput;

    // [Hardware]
    int hardwareMode = 0;             // 0 off, 1 register stream (serial), 2 notes (MIDI)
    std::string serialPort;
    int deviceClock = 500000;

    // [Files]
    std::vector<std::string> recentFiles;  // most recent first
    std::string lastFolder;

    static constexpr int MaxRecent = 10;

    void Load();
    void Save() const;
    void AddRecent(const std::string& path);

    // Puts the chip settings into libvt. Safe while playing (takes libvt's
    // audio lock), and also installed as WaveOutAPI::PlayContextApplied, since
    // every play command resets them.
    void ApplyToEngine() const;

    static std::string FilePath();
};
