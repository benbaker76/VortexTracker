// libvt: ASC Sound Master module import (port of LibVT/Modules/ASC2VTM.cs).
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace vt {

class VTM;

// The ASC0 header (Pack = 1); Positions is read from the module bytes at
// PositionsOffset.
struct ASC0 {
    static constexpr int PositionsOffset = 8;

    uint8_t Delay = 0;
    uint16_t PatternsPointers = 0;
    uint16_t SamplesPointers = 0;
    uint16_t OrnamentsPointers = 0;
    uint8_t NumberOfPositions = 0;

    static ASC0 FromBytes(const std::vector<uint8_t>& data);
};

// The ASC1 header (Pack = 1); Positions is read from the module bytes at
// PositionsOffset.
struct ASC1 {
    static constexpr int PositionsOffset = 9;

    uint8_t Delay = 0;
    uint8_t LoopingPosition = 0;
    uint16_t PatternsPointers = 0;
    uint16_t SamplesPointers = 0;
    uint16_t OrnamentsPointers = 0;
    uint8_t NumberOfPositions = 0;

    static ASC1 FromBytes(const std::vector<uint8_t>& data);
};

class ASC2VTM {
public:
    bool Initialize(const std::vector<uint8_t>& data, VTM& vtm);
    void PatternInterpreter_CalcSlide(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum);
    void PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum);

private:
    std::array<uint16_t, 3> _chPtr{};
    std::array<bool, 3> _envEn{};
    std::array<int8_t, 3> _skip{};
    std::array<int8_t, 3> _skipCounter{};
    std::array<int8_t, 3> _tsCnt{};
    int _envT = 0;
    int _cDelay = 0;
    int _nOrns = 0;
    int _nSams = 0;
    int _ns = 0;
    std::array<int, 32> _orns{};
    std::array<int, 32> _sams{};
    std::array<int8_t, 3> _prevOrn{};
    std::array<int8_t, 3> _prevNote{};
    std::array<int8_t, 3> _prevVol{};
    std::array<int8_t, 3> _vol{};
    std::array<int8_t, 3> _patVol{};
    std::array<int, 3> _volumeCounter{};
    std::array<int, 3> _vCDop{};
    std::array<int16_t, 3> _ts{};
    std::array<int16_t, 3> _tsAdd{};
    int _pos = 0;
    VTM* _vtm = nullptr;
    ASC1 _asc;
};

} // namespace vt
