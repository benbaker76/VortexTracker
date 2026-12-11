// libvt: Sound Tracker Pro module import (port of LibVT/Modules/STP2VTM.cs).
#pragma once

#include "vt/Constants.h"

#include <array>
#include <cstdint>
#include <vector>

namespace vt {

class VTM;

// The STP header (Pack = 1, 10 bytes).
struct STP {
    uint8_t Delay = 0;
    uint16_t PositionsPointer = 0;
    uint16_t PatternsPointer = 0;
    uint16_t OrnamentsPointer = 0;
    uint16_t SamplesPointer = 0;
    uint8_t Init_Id = 0;

    static STP FromBytes(const std::vector<uint8_t>& data);
};

struct STPPat {
    int Numb = 0;
    int Trans = 0;
};

class STP2VTM {
public:
    STP2VTM() = default;

    bool Initialize(const std::vector<uint8_t>& data, VTM& vtm);
    void PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum);

private:
    std::array<uint16_t, 3> _chPtr{};
    std::array<int8_t, 3> _gliss{};
    std::array<int8_t, 3> _skip{};
    std::array<int8_t, 3> _skipCounter{};
    std::array<bool, 16> _isOrnament{};
    std::array<bool, 16> _isSample{};
    STPPat _cPat;
    int _pos = 0;
    int _patMax = 0;
    std::array<STPPat, MaxPatternIndex + 1> _pats{};
    STP _stp;
    VTM* _vtm = nullptr;
};

} // namespace vt
