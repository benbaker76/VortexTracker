// A WAV recording of one note (or drum hit) as a Vortex Tracker sample.
//
// The AY plays a square wave or noise, so a recording's timbre can't come
// across; its shape over time can. Each tick of the player (one interrupt,
// about 1/49 s) becomes one sample line:
//   volume: the tick's loudness against the loudest tick, the chip's level
//     nearest it (its own table, not 3 dB a step);
//   tone offset: the tick's pitch against the reference note, in AY periods
//     (vibrato, a slide, a drum's falling pitch);
//   tone / noise: how periodic the tick is (YIN's aperiodicity); a drum's
//     pitch one fitted falling curve, its low tail kept as tone;
//   noise period: the period (0..31) whose chip noise is as bright above
//     1 kHz (the spectral centroid, against simulated AY noise).
// A sound still going after the sample's 64 ticks loops its last steady part.
#pragma once

#include <vt/Sample.h>

#include <string>
#include <vector>

namespace wavsample {

struct Audio {
    int rate = 44100;
    std::vector<float> mono;  // -1..1, the channels mixed
};

// PCM 8, 16, 24 or 32 bit, or 32-bit float; any number of channels.
bool ReadWav(const std::string& path, Audio& audio, std::string& error);

struct Options {
    double intHz = 48.828;  // the interrupt (Main::DefaultIntFreq / 1000)
    int chipFreq = 1750000;
    int maxTicks = 64;      // the players' limit
    int note = -1;          // the VT note (0..95) the recording plays; -1: detected
    bool drum = false;      // tone and noise by the sound (else tone throughout)
    bool ym = true;         // the levels: YM2149's table, else the AY-3-8910's
};

struct Result {
    vt::Sample sample;
    int note = 36;           // the reference note the tone offsets are from
    double frequency = 0;    // the pitch heard (0: none)
};

bool Convert(const Audio& audio, const Options& options, Result& result, std::string& error);

// The .vts file's text: "[Sample]" and a line a tick.
std::string ToVts(const vt::Sample& sample);

// The chip's output level (0..15) in dB (0 at 15), and the level nearest a
// loudness: the chip's steps aren't even (YM 15 to 14 is 2.4 dB, 4 to 3 is 3.5).
double LevelDb(int level, bool ym);
int NearestLevel(double db, bool ym);

// A pitch vibrato as the original library's synths have it: `depth` tone
// periods each way, a cycle of `cycle` ticks (8 is about 6 Hz), from tick
// `onset` (ramping in over a cycle when there is room before the loop). A
// sustained sample's loop becomes whole cycles; a decaying loop keeps its
// volume slide. Depth in periods is relative: 6 is 25 cents at C-4.
void AddVibrato(vt::Sample& sample, int depth, int cycle = 8, int onset = 0);
// Whether the sample's loop already moves its pitch (by 3 periods or more).
bool HasVibrato(const vt::Sample& sample);

// VT's note n (C-1 = 0) in equal temperament, A-4 (45) at 440 Hz.
double NoteFrequency(int note);

}  // namespace wavsample
