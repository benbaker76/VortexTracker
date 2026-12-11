// libvt: pattern data (port of LibVT/Modules/Pattern.cs).
//
// The C# classes were reference types with Clone(); here they are plain
// values, so copying one is the deep copy Clone() made.
#pragma once

#include "vt/Constants.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace vt {

struct AdditionalCommand {
    uint8_t Number = 0;
    uint8_t Delay = 0;
    uint8_t Parameter = 0;
};

struct ChannelLine {
    int8_t Note = -1;      // 0..95, -2 sound off (R--), -1 no note (---)
    uint8_t Sample = 0;    // 0..31
    uint8_t Ornament = 0;  // 0..15
    int8_t Volume = 0;     // 1-15 volume, 0 previous volume
    uint8_t Envelope = 0;  // 1-14 R13, 15 envelope off, 0 previous
    vt::AdditionalCommand AdditionalCommand;
};

struct Line {
    uint8_t Noise = 0;
    uint16_t Envelope = 0;
    std::array<ChannelLine, 3> Channel{};
};

struct Pattern {
    int Length = DefaultPatternLength;
    std::array<Line, MaxPatternLength> Lines{};

    // Parses the text form of a pattern (one 48/49-character line per row).
    // Returns 0 on success, 6 on a malformed line (the C# error codes).
    static int LoadPatternDataTxt(const std::vector<std::string>& patternLines, Pattern& pattern, bool decNoise);

    std::string ToString() const;
};

} // namespace vt
