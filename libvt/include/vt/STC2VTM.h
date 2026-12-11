// libvt: Sound Tracker (compiled) module import (port of LibVT/Modules/STC2VTM.cs).
#pragma once

#include "vt/Constants.h"

#include <array>
#include <cstdint>
#include <vector>

namespace vt {

class VTM;

// The ST header (Pack = 1, 27 bytes).
struct ST {
    uint8_t Delay = 0;
    uint16_t PositionsPointer = 0;
    uint16_t OrnamentsPointer = 0;
    uint16_t PatternsPointer = 0;
    std::array<uint8_t, 18> Name{};
    uint16_t Size = 0;

    static ST FromBytes(const std::vector<uint8_t>& data);
};

struct STCPat {
    int Numb = 0;
    int Trans = 0;
};

class STC2VTM {
public:
    STC2VTM() = default;

    // fSize: the file size the module's Size field is checked against
    // (ConvertTrackerModule passes 0, as the C# did).
    bool Initialize(const std::vector<uint8_t>& data, int fSize, VTM& vtm);
    void PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum, int fSize);

private:
    std::array<uint16_t, 3> _chPtr{};
    std::array<int8_t, 3> _skip{};
    std::array<int8_t, 3> _skipCounter{};
    std::array<bool, 16> _isOrnament{};
    std::array<bool, 17> _isSample{};
    STCPat _cPat;
    std::array<uint8_t, 16> _orn2Sam{};
    std::array<uint8_t, 3> _cSam{};
    std::array<uint8_t, 3> _cOrn{};
    int _pos = 0;
    int _patMax = 0;
    std::array<STCPat, MaxPatternIndex + 1> _pats{};
    ST _stc;
    VTM* _vtm = nullptr;
};

} // namespace vt
