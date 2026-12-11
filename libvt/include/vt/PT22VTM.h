// libvt: Pro Tracker 2.x module import (port of LibVT/Modules/PT22VTM.cs).
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace vt {

class VTM;

// The PT2 header (Pack = 1); PositionList is read from the module bytes at
// PositionListOffset.
struct PT2 {
    static constexpr int MusicNameOffset = 101;
    static constexpr int PositionListOffset = 131;

    uint8_t Delay = 0;
    uint8_t NumberOfPositions = 0;
    uint8_t LoopPosition = 0;
    std::array<uint16_t, 32> SamplePointers{};
    std::array<uint16_t, 16> OrnamentPointers{};
    uint16_t PatternsPointer = 0;
    std::array<uint8_t, 30> MusicName{};

    static PT2 FromBytes(const std::vector<uint8_t>& data);
};

class PT22VTM {
public:
    PT22VTM() = default;

    bool Initialize(const std::vector<uint8_t>& data, VTM& vtm);

private:
    void PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum);

    std::array<uint16_t, 3> _chPtr{};
    std::array<int8_t, 3> _skip{};
    std::array<int8_t, 3> _skipCounter{};
    std::array<uint8_t, 3> _prevOrn{};
    int _nsBase = 0;
    int _pos = 0;
    PT2 _pt2;
    VTM* _vtm = nullptr;
};

} // namespace vt
