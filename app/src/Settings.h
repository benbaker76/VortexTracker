// The tracker's settings, kept in VortexTracker.ini in the user's preference
// folder (SDL_GetPrefPath; the browser's IndexedDB-backed one on the web).
#pragma once

#include "HotKeys.h"
#include "Themes.h"

#include <map>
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
    // the original's LoopMode: 0 off, 1 Loop (its default), 2 Loop All
    int loopMode = 1;
    // [MidiImport]: File > Import MIDI's last choices (0: Auto where it has one)
    struct {
        int chips = 0, rowsPerBeat = 0, patternLength = 0, transpose = 0, arpeggioSpeed = 1;
        int instruments = 0;   // 0 the original library (MidiImport.ini), 1 General MIDI (MidiImportGM.ini), 2 AY templates (MidiImportAY.ini)
        int drumChannel = 10;  // 1..16, 0 none
        bool tempoChanges = true, velocity = true, noteOffs = true, arpeggios = true, pitchBend = true, modWheel = true;
        bool balanceLevels = true, buzzBass = true;
    } midiImport;
    // the browsers' user folders (C# SamplesQuickDir / OrnamentsQuickDir)
    std::string samplesUserDir, ornamentsUserDir;
    bool toolBars[3] = {true, true, true};
    std::string fileAssociations = "11000000000000";  // Options' list, "1" / "0" each (C# FileAssociations)  // File, Play, Track Tools (C# ToolBar0..2)
    std::string theme = "FruityLoops";  // a colour theme by name (the original's screenshots' one)
    themes::ThemeList themeList;        // [ColorThemes]: the built-in ones and the user's
    hotkeys::Table hotKeys;             // [HotKeys]: the reassignable shortcuts
    // [Visualizations]: the pattern bars (C# Tracks.DrawBars) and the
    // text effects of the GL editors (MsdfText::TextFx)
    bool barsSpectrum = true;         // the spectrum analyzer
    bool barsVu = true;               // the channels' VU meters
    int barsOpacity = 50;             // the spectrum's, % (the original's half transparent)
    int barsHeight = 0;               // 0 the upper half above the cursor line (original), 1 all of it
    int barsColours = 0;              // 0 rainbow (original), 1 the colour theme's
    int textEffect = 0;               // 0 none, 1 rainbow, 2 breathing glow
    int textGlow = 0;                 // %, 0 off
    int textGlowWidth = 35;           // % of the letter's reach, 10..50
    bool textGlowStroke = false;      // a stroke round the letters, not a soft halo
    int rainbowSpeed = 8;             // 1..50

    // [Plugins]
    std::string plugins = "OrGen";    // the enabled ones, "a;b"
    // [Plugin.<name>]: each plugin's own settings (VtHost get/set_setting)
    std::map<std::string, std::map<std::string, std::string>> pluginSettings;

    // [MIDI]
    std::string midiInput;
    std::string midiOutput;

    // [Hardware]
    int hardwareMode = 0;             // 0 off, 1 register stream (serial), 2 notes (MIDI)
    std::string serialPort;
    int deviceClock = 2000000;        // the chips' clock: 2 MHz on both boards (their firmwares' note maths)

    // [Interface] (Options > Main)
    bool decLines = false;            // line numbers in decimal: vt::Main::DecBaseLinesOn
    bool decNoise = false;            // noise in decimal: vt::Main::DecBaseNoiseOn
    bool highlightSpeed = false;      // highlight the speed position in samples/ornaments
    bool disableSeparators = false;   // editor::PatternTheme::drawSeparators = !this
    bool disableHints = false;
    bool disableCtrlClick = false;
    bool disableInfoWindow = false;   // don't show Track Info when a module is loaded
    int startupAction = 1;            // 0 open the template, 1 a blank song, 2 nothing
    std::string templateSong;
    bool autoBackups = false;
    int backupMinutes = 1;            // 1..30
    int defaultTable = 2;             // vt::Main::NoteTableOnLoad (0..5)
    int priority = 0;                 // 0 normal, 1 high

    // [Appearance] (Options > Appearance; face, fontSize and theme are under [Editor])
    bool fontBold = false;
    int positionSize = 2;             // 0..5, the position list's font size step (8..18 pt)
    int windowTheme = 0;              // 0 System (follows the desktop's light / dark), 1 Dark, 2 Light

    // [Chip] (Options > Chip Emulation)
    int panA = 64, panB = 128, panC = 192;  // vt::Main::Panoram, 0..255
    int chipFreq = 1750000;           // Hz: vt::Main::DefaultChipFreq
    int intFreq = 48828;              // mHz: vt::Main::DefaultIntFreq
    int engine = 2;                   // vt::AY::RenderEngine: 0 VT quality, 1 VT performance, 2 Ayumi
    bool firFilter = false;           // vt::AY::FilterEnabled (VT quality only)
    int filterLength = 32;            // vt::AY::FilterLength, 16..512
    int dcType = 1;                   // vt::AY::DCType: 0 off, 1 Ayumi, 2 wbcbz7
    int dcCutOff = 3;                 // vt::AY::DCCutOff, 3..10

    // [Audio] more (Options > Audio)
    int sampleBits = 16;              // 8, 16, 24, 32
    int audioChannels = 2;            // 1, 2
    int bufferLengthMs = 100;         // 5..2000
    int bufferCount = 3;              // 2..10

    // [Compatibility] (Options > Compatibility)
    int saveHeader = 2;               // 0 VT II header where possible, 1 PT 3.x always, 2 detect
    int featuresLevel = 3;            // 0 PT 3.5, 1 VT II (PT 3.6), 2 PT 3.7, 3 detect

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
