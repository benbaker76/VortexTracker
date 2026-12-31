// A Standard MIDI File reader (formats 0, 1 and 2): every track's events,
// merged into one list in time order, for File > Import MIDI.
//
// The whole file is read first, so a format 1 file that stores each part as
// a track of its own (rather than interleaved) is no harder than any other.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace midi {

enum class EventType : uint8_t {
    NoteOff,        // a: key, b: velocity
    NoteOn,         // a: key, b: velocity (> 0; a note on with velocity 0 is read as a NoteOff)
    Controller,     // a: controller, b: value
    Program,        // a: program
    PitchBend,      // value: -8192..8191
    Tempo,          // value: microseconds a quarter note
    TimeSignature,  // a: numerator, b: the denominator's power of two (3, 3: 3/8)
    TrackName,      // text
    Marker,         // text (also lyrics and cue points are left out)
};

struct Event {
    uint64_t tick = 0;
    EventType type = EventType::NoteOn;
    uint8_t channel = 0;  // 0..15 (channel events)
    uint8_t a = 0, b = 0;
    int32_t value = 0;
    uint16_t track = 0;
    std::string text;
};

struct File {
    int format = 0;
    int tracks = 0;
    int ppq = 96;  // ticks a quarter note (SMPTE time is converted to 25 fps x 40 = an "ppq" at 120 BPM)
    std::vector<std::string> trackNames;  // one a track ("" without one)
    std::vector<Event> events;            // all tracks', by tick; a tick's events in file order
};

// false with `error` set if the data isn't a MIDI file. A truncated last
// track keeps the events read before the cut.
bool Parse(const uint8_t* data, size_t size, File& file, std::string& error);
bool Load(const std::string& path, File& file, std::string& error);

// General MIDI's names: programs 0..127 and the 16 families of 8.
const char* ProgramName(int program);
const char* FamilyName(int family);
// a drum key's name (35..81), else "Drum"
const char* DrumName(int key);

}  // namespace midi
