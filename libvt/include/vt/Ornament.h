// libvt: ornaments (port of LibVT/Modules/Ornament.cs).
#pragma once

#include "vt/Constants.h"

#include <array>
#include <cstdint>
#include <string>

namespace vt {

struct Ornament {
    std::array<int8_t, MaxOrnamentLength> Offsets{};
    int Length = 0;
    int Loop = 0;
    bool CopyAll = false;

    // Parses "L0,1,-2,..." into the ornament. false if there is no number.
    static bool RecognizeOrnamentString(const std::string& orst, Ornament& ornament);

    std::string ToString() const;
};

} // namespace vt
