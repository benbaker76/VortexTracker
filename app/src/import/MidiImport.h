// File > Import MIDI: a Standard MIDI File turned into a song of one to
// three chips (TurboSound).
//
// Each AY channel takes its notes from one MIDI channel. Channels that share
// a MIDI channel split its notes between them (a chord over two or three AY
// channels); notes beyond them become an arpeggio ornament on the last, or
// are dropped. General MIDI programs and drum keys become samples from the
// original's library, as data/MidiImport.ini maps them. Velocity (with the
// channel's volume and expression) sets the volume column along General
// MIDI's curve, the AY's 16 levels being about 3 dB apart. The tempo sets the
// speed; tempo changes become speed (B) commands.
#pragma once

#include "import/MidiFile.h"

#include <vt/VTM.h>

#include <array>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace midiimport {

constexpr int Slots = 9;  // AY channels: chip * 3 + channel

// What's on one MIDI channel, for the dialog.
struct ChannelInfo {
    int channel = 0;  // 0..15
    int notes = 0;
    int maxPolyphony = 0;  // notes at once (after quantising to rows)
    int lowest = 127, highest = 0;
    double averageKey = 0;
    int program = 0;  // the first program change (0 without one)
    bool drums = false;
    bool ay = false;        // the file is the boards' MIDI: no General MIDI program
    std::string trackName;  // the track that first plays on it
    std::string Describe() const;  // "Ch 10 Drums, 812 notes"
};

struct Analysis {
    int ppq = 96;
    double bpm = 120;  // the first tempo
    double seconds = 0;
    int suggestedRowsPerBeat = 4;
    int beatsPerBar = 4, beatUnit = 4;  // the first time signature (4/4 without one)
    // The file speaks the YM2149 boards' MIDI (the YM2149F-Pi3's MONO mode and
    // the AY voice controls, as File > Exports > MIDI writes it): CC 70 or
    // CC 112-117 and notes on channels 1-9 only.
    bool ayMidi = false;
    std::string title;  // the first track's name
    std::vector<ChannelInfo> channels;  // the channels that play notes, in channel order
};

struct Options {
    // 0 General MIDI: programs and drums as library samples, chords split or
    // arpeggiated. 1 AY (the boards' MIDI): channel n plays chip n / 3, voice
    // n % 3; each note's sample from its CC 112 mixer (tone, noise, envelope),
    // its volume CC 113's exact level or the boards' velocity curve, CC 114-117
    // the noise and envelope columns, pitch bend +-2 (the boards' fixed range).
    int mode = 0;
    int rowsPerBeat = 0;     // 0: the analysis's suggestion (rows a quarter note; PPQ / rows is the import's PPQ)
    int patternLength = 0;   // 0: whole bars of the time signature, up to 64 rows
    bool tempoChanges = true;  // B commands where the tempo changes (else the first tempo throughout)
    bool velocity = true;
    bool noteOffs = true;      // a sound off (R--) where a note ends before the next (else it rings on)
    bool chordsAsArpeggios = true;  // else the top note (a bass's lowest)
    int arpeggioSpeed = 1;     // ticks each chord note plays in the ornament
    bool pitchBend = true;     // bends and scoops as tone slides
    bool modWheel = true;      // the mod wheel (CC1) as a vibrato
    int instruments = 0;       // the sample set: 0 the original library, 1 General MIDI, 2 AY templates (the host picks the .ini)
    // General MIDI mode's song-level rules: levels by role (lead, bass, drums
    // 15, other parts 13, pads 11), and each chip's bass below 150 Hz as the
    // hardware envelope's sawtooth at the note's pitch (one envelope a chip)
    bool balanceLevels = true;
    bool buzzBass = true;
    int drumChannel = 9;  // General MIDI's channel 10; -1 none
    int transpose = 0;    // semitones
    // a MIDI channel (0..15) for each AY channel (chip * 3 + channel), -1 none
    std::array<int, Slots> source{-1, -1, -1, -1, -1, -1, -1, -1, -1};
    std::string title;
};

// data/MidiImport.ini: General MIDI to the sample library.
struct Library {
    struct Drum {
        std::string sample;  // a path under the Samples folder
        int note = 36;       // the note it plays at (0..95, VT's C-1 = 0)
    };
    std::array<std::string, 16> families;        // by program / 8
    std::map<int, std::string> programs;         // overrides by program
    // an attack ornament ("path,12" or "path,12 19"): those semitones a tick
    // each from the note's start, then the note (plucks, bells, pianos)
    std::array<std::vector<int8_t>, 16> familyAttacks;
    std::map<int, std::vector<int8_t>> programAttacks;
    std::map<int, Drum> drums;                   // by key
    Drum drumDefault{"HitHats/HitHat3.vts", 60};
    std::string samplesDir;

    bool Load(const std::string& iniPath, const std::string& samplesDir, std::string& error);
    const std::string& ForProgram(int program) const;
    const std::vector<int8_t>& AttackFor(int program) const;
    const Drum& ForDrum(int key) const;
};

Analysis Analyse(const midi::File& file, int drumChannel = 9);
// Whole bars of the time signature at `rowsPerBeat`, up to 64 rows (4/4 at 4
// rows a beat: 64; 3/4: 60; 6/8: 60).
int BarPatternLength(const Analysis& analysis, int rowsPerBeat);
// The AY channels for `chips` chips: drums, bass and the busiest parts
// first; spare channels to the most polyphonic parts.
std::array<int, Slots> Suggest(const Analysis& analysis, int chips);
// AY mode: MIDI channel n on AY channel n (channels 1-9).
std::array<int, Slots> SuggestAy(const Analysis& analysis);
// The boards' volume (0..15) for a note's velocity and CC 7 / 11: the Pi3's
// curve (2 + 13 (v / 127)^0.15) less up to 30% for the expression.
int DeviceVolume(int velocity, int expression);

struct Result {
    std::vector<std::unique_ptr<vt::VTM>> modules;  // one a chip
    int rowsPerBeat = 4;
    int patternLength = 64;
    int speed = 6;
    int droppedNotes = 0;
    int chords = 0;  // arpeggio ornaments made
    std::vector<std::string> warnings;
};

bool Convert(const midi::File& file, const Options& options, const Library& library, Result& result,
             std::string& error);

// General MIDI velocity (0..127, scaled by volume and expression) to the
// volume column: 40 log10(v / 127) dB, the YM level nearest: 127 -> 15, 64 -> 11, 32 -> 6.
int VolumeFor(double velocity);

}  // namespace midiimport
