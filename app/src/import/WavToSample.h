// A WAV recording of one note (or drum hit) as a Vortex Tracker sample.
//
// The AY plays a square wave or noise, so a recording's timbre can't come
// across; its shape over time can. Each tick of the player (one interrupt,
// about 1/49 s) becomes one sample line:
//   volume: the tick's loudness against the loudest tick, 3 dB a level;
//   tone offset: the tick's pitch against the reference note, in AY periods
//     (vibrato, a slide, a drum's falling pitch);
//   tone / noise: how periodic the tick is (YIN's aperiodicity);
//   noise period: from the noise's brightness (zero crossings).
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
};

struct Result {
    vt::Sample sample;
    int note = 36;           // the reference note the tone offsets are from
    double frequency = 0;    // the pitch heard (0: none)
};

bool Convert(const Audio& audio, const Options& options, Result& result, std::string& error);

// The .vts file's text: "[Sample]" and a line a tick.
std::string ToVts(const vt::Sample& sample);

// VT's note n (C-1 = 0) in equal temperament, A-4 (45) at 440 Hz.
double NoteFrequency(int note);

}  // namespace wavsample
