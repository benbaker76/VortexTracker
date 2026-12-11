// libvt: samples (port of LibVT/Modules/Sample.cs).
#pragma once

#include "vt/Constants.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace vt {

class VTM;

struct SampleTick {
    int16_t AddToTone = 0;
    bool Ton_Accumulation = false;
    uint8_t Amplitude = 0;
    bool Amplitude_Sliding = false;
    bool Amplitude_Slide_Up = false;
    bool Envelope_Enabled = false;
    bool Envelope_or_Noise_Accumulation = false;
    int8_t Add_to_Envelope_or_Noise = 0;
    bool Mixer_Ton = false;
    bool Mixer_Noise = false;
};

struct Sample {
    uint8_t Length = 1;
    uint8_t Loop = 0;
    bool Enabled = true;
    std::array<SampleTick, MaxSampleLength> Ticks{};

    // Creates sample `sam` in the module if it does not exist yet.
    static void ValidateSample(int sam, VTM& vtm);
    // Parses the text form of a sample. Returns 0 on success, 6 on error.
    static int LoadSampleDataTxt(const std::vector<std::string>& sampleLines, Sample& sample, bool decNoise);

    std::string ToString() const;
};

} // namespace vt
