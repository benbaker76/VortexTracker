// libvt: Pro Sound Maker (.psm) to VTM converter (port of
// LibVT/Modules/PSM2VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2026 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).
//
// Errors: a read outside the module throws std::out_of_range from
// Initialize, where C# threw IndexOutOfRangeException (never caught).
#pragma once

#include "vt/Constants.h"

#include <array>
#include <cstdint>
#include <vector>

namespace vt {

class VTM;

// The module header (C# struct PSM, Pack = 1). The C# struct also held the
// 65528-byte Remark that follows; it is read from the module bytes directly.
struct PSM {
    uint16_t PositionsPointer = 0;  // offset 0
    uint16_t SamplesPointer = 0;    // 2
    uint16_t OrnamentsPointer = 0;  // 4
    uint16_t PatternsPointer = 0;   // 6
    // Remark: offset 8

    static PSM FromBytes(const std::vector<uint8_t>& data);
};

struct PSMPat {
    int Numb = 0;
    int Trans = 0;
};

// A pattern's header in the module (C# struct Ch, Pack = 1): delay, then the
// three channels' addresses.
struct Ch {
    uint8_t Dl = 0;
    std::array<uint16_t, 3> Ptr{};
};

class PSM2VTM {
public:
    PSM2VTM() = default;

    // Converts the module in `data` into `vtm`. Returns true (the C# result,
    // which was never false). Throws std::out_of_range on a malformed module.
    bool Initialize(const std::vector<uint8_t>& data, VTM& vtm);
    void PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum);

private:
    int _pos = 0;
    int _patMax = 0;
    std::array<PSMPat, MaxPatternIndex + 1> _pats{};
    vt::Ch _ch;
    std::array<uint16_t, 3> _retAddress{};
    std::array<uint8_t, 3> _retCnt{};
    std::array<uint8_t, 3> _vol{};
    std::array<uint8_t, 3> _envType{};
    std::array<uint8_t, 3> _envDiv{};
    std::array<uint8_t, 3> _prevSam{};
    std::array<int8_t, 3> _nt{};
    std::array<int8_t, 3> _skipCounter{};
    std::array<int8_t, 3> _skp{};
    std::array<int8_t, 3> _ornTick{};
    std::array<int8_t, 3> _orn{};
    std::array<int8_t, 3> _sam{};
    int _maxSample = 0;
    int _maxOrnament = 0;
    // C# int[14 + 1, 15 + 1]
    std::array<std::array<int, 15 + 1>, 14 + 1> _samples{};
    std::array<int, 32> _ornaments{};
    std::array<bool, 3> _wasEn{};
    PSMPat _cPat;
    vt::PSM _psm;
    VTM* _vtm = nullptr;
};

} // namespace vt
