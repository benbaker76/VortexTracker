// libvt: Pro Tracker 3.x module import (port of LibVT/Modules/PT32VTM.cs).
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace vt {

class VTM;

// The PT3 header (Pack = 1, 201 bytes = 0xC9; the position list follows it).
struct PT3 {
    static constexpr int Size = 0xC9;

    // Delphi: array[0..$62] of char -> 99 bytes (0..98)
    std::array<uint8_t, 99> Name{};
    uint8_t Table = 0;
    uint8_t Delay = 0;
    uint8_t NumberOfPositions = 0;
    uint8_t LoopPosition = 0;
    uint16_t PatternsPointer = 0;
    std::array<uint16_t, 32> SamplePointers{};
    std::array<uint16_t, 16> OrnamentPointers{};

    // Helpers.CastToStruct<PT3>(data); bytes past the end of data read as 0.
    static PT3 FromBytes(const std::vector<uint8_t>& data);
    // Helpers.CastToArray(pt3) copied to data[0..0xC8].
    void ToBytes(std::vector<uint8_t>& data) const;
};

class PT32VTM {
public:
    PT32VTM() = default;

    // vtm2 is reset, and created (a copy of vtm1) when the module holds a
    // second (TurboSound) module: PT 3.7+ TS, or a PT 3.6 TS the user agrees
    // to import (FoundPT36TS asks through AppEvents).
    bool Initialize(const std::vector<uint8_t>& data, int fSize, VTM& vtm1, std::unique_ptr<VTM>& vtm2);
    void PatternInterpreter(const std::vector<uint8_t>& data, VTM& vtm, int patNum, int lnNum, int chNum);
    void DecodePattern(const std::vector<uint8_t>& data, VTM& vtm, int j, int jj);
    bool FoundPT36TS(const std::vector<uint8_t>& data, int fSize, VTM& vtm1, std::unique_ptr<VTM>& vtm2);

private:
    std::array<uint16_t, 3> _chPtr{};
    std::array<uint8_t, 3> _skip{};
    std::array<uint8_t, 3> _skipCounter{};
    std::array<uint8_t, 3> _prevOrn{};
    int _nsBase = 0;
    int _ts = 0;
    int _pos = 0;
    PT3 _pt3;
    VTM* _vtm = nullptr;
};

} // namespace vt
