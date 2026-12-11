// libvt: SQ-Tracker module import (port of LibVT/Modules/SQT2VTM.cs).
#pragma once

#include "vt/Constants.h"

#include <array>
#include <cstdint>
#include <vector>

namespace vt {

class VTM;

// The SQT header (Pack = 1, 12 bytes).
struct SQT {
    uint16_t Size = 0;
    uint16_t SamplesPointer = 0;
    uint16_t OrnamentsPointer = 0;
    uint16_t PatternsPointer = 0;
    uint16_t PositionsPointer = 0;
    uint16_t LoopPointer = 0;

    static SQT FromBytes(const std::vector<uint8_t>& data);
};

struct SQTPat {
    struct Channel {
        bool EnableEffects = false;
        int PatChanNumber = 0;
        int Vol = 0;
        int Trans = 0;
    };

    int Del = 0;
    std::array<Channel, 3> Chn{};
};

class SQT2VTM {
public:
    SQT2VTM() = default;

    bool Initialize(const std::vector<uint8_t>& data, VTM& vtm);
    void Call_LC1D1(const std::vector<uint8_t>& data, uint8_t a, int patNum, int lnNum, int chNum);
    void Call_LC2A8(const std::vector<uint8_t>& data, uint8_t a, int patNum, int lnNum, int chNum);
    void Call_LC2D9(const std::vector<uint8_t>& data, uint8_t a, int patNum, int lnNum, int chNum);
    void Call_LC283(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum);
    void Call_LC191(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum);
    void PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum);

private:
    std::array<uint16_t, 3> _chPtr{};
    std::array<uint8_t, 3> _prevNote{};
    std::array<uint8_t, 3> _prevOrn{};
    std::array<uint8_t, 3> _prevSamp{};
    std::array<uint8_t, 3> _ix21{};
    std::array<uint16_t, 3> _ix27{};
    std::array<bool, 3> _b6ix0{};
    std::array<bool, 3> _b7ix0{};
    std::array<bool, 3> _envEn{};
    std::array<int, 32> _orns{};
    std::array<bool, 32> _isSample{};
    uint8_t _cDelay = 0;
    uint8_t _envP = 0;
    uint8_t _envT = 0;
    SQTPat _cPat;
    std::array<uint8_t, 3> _cVol{};
    int _nOrns = 0;
    std::array<uint8_t, 16> _orn2Sam{};
    int _pos = 0;
    int _patMax = 0;
    std::array<bool, MaxPatternIndex + 1> _isPattern{};
    std::array<SQTPat, MaxPatternIndex + 1> _pats{};
    SQT _sqt;
    VTM* _vtm = nullptr;

    uint16_t _ptr = 0;
    int _temp = 0, _prOrn = 0;
    bool _sampleSet = false;
};

} // namespace vt
