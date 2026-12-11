// libvt: Pro Tracker 1.x module import (port of LibVT/Modules/PT12VTM.cs).
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace vt {

class VTM;

// The PT1 header (Pack = 1). The C# struct also held MusicName and the
// 65437-byte PositionList; here the header fields are read from the bytes
// (missing bytes read as 0) and the position list is read from the module
// bytes at PositionListOffset.
struct PT1 {
    static constexpr int MusicNameOffset = 69;
    static constexpr int PositionListOffset = 99;

    uint8_t Delay = 0;
    uint8_t NumberOfPositions = 0;
    uint8_t LoopPosition = 0;
    std::array<uint16_t, 16> SamplesPointers{};
    std::array<uint16_t, 16> OrnamentsPointers{};
    uint16_t PatternsPointer = 0;
    std::array<uint8_t, 30> MusicName{};

    static PT1 FromBytes(const std::vector<uint8_t>& data);
};

class PT12VTM {
public:
    PT12VTM() = default;

    // Converts the PT1 module in `data` into `vtm`. Throws std::out_of_range
    // where the C# code would have thrown IndexOutOfRangeException.
    bool Initialize(const std::vector<uint8_t>& data, VTM& vtm);
    void PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum);

private:
    std::array<uint16_t, 3> _chPtr{};
    std::array<int8_t, 3> _skip{};
    std::array<int8_t, 3> _skipCounter{};
    std::array<bool, 16> _isOrnament{};
    std::array<bool, 17> _isSample{};
    std::array<uint8_t, 16> _orn2Sam{};
    std::array<uint8_t, 3> _cSam{};
    std::array<uint8_t, 3> _cOrn{};
    int _pos = 0;
    PT1 _pt1;
    VTM* _vtm = nullptr;
};

} // namespace vt
