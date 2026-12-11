// libvt: Pro Sound Creator (.psc) to VTM converter (port of
// LibVT/Modules/PSC2VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2026 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).
//
// Errors: the C# converter indexed the module's byte[] directly, so a
// malformed module made it throw IndexOutOfRangeException, which no caller
// caught. Here every read of the module is bounds-checked and a read outside
// it throws std::out_of_range from Initialize, at the same point.
#pragma once

#include "vt/Constants.h"

#include <array>
#include <cstdint>
#include <vector>

namespace vt {

class VTM;

// The module header (C# struct PSC, Pack = 1), read from the first bytes of
// the module. Fields past the end of a short module read as 0 (the C#
// Marshal.PtrToStructure read past the array there).
struct PSC {
    std::array<uint8_t, 69> MusicName{};  // offset 0
    uint16_t UnknownPointer = 0;          // 69
    uint16_t PatternsPointer = 0;         // 71
    uint8_t Delay = 0;                    // 73
    uint16_t OrnamentsPointer = 0;        // 74
    std::array<uint16_t, 32> SamplesPointers{};  // 76

    static PSC FromBytes(const std::vector<uint8_t>& data);
};

class PSC2VTM {
public:
    PSC2VTM() = default;

    // Converts the module in `data` into `vtm`. Returns true (the C# result,
    // which was never false). Throws std::out_of_range on a malformed module.
    bool Initialize(const std::vector<uint8_t>& data, VTM& vtm);
    void PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum);
    bool IsNsInSam(const std::vector<uint8_t>& data, int sn);

private:
    std::array<uint16_t, 3> _chPtr{};
    std::array<uint8_t, 3> _skipCounter{};
    std::array<int, 32> _orns{};
    std::array<int, 32> _sams{};
    int _nOrns = 0;
    int _nSams = 0;
    int _nsC = 0;
    int _nsB = 0;
    std::array<bool, 3> _envEn{};
    std::array<bool, 3> _envSet{};
    std::array<bool, 3> _ntSet{};
    int _envT = 0;
    int _envP = 0;
    int _cDelay = 0;
    std::array<int8_t, 3> _ornSet{};
    std::array<int8_t, 3> _ornUsed{};
    std::array<int8_t, 3> _prevVol{};
    std::array<int8_t, 3> _prevVol1{};
    std::array<int8_t, 3> _initVol{};
    std::array<bool, 3> _ornEnabled{};
    std::array<int, 3> _volumeCounter{};
    std::array<int, 3> _vCDop{};
    std::array<int, 3> _curSam{};
    bool _psc1_00 = false;
    int _pos = 0;
    int _patMax = 0;
    uint16_t _pp = 0;
    // C# ushort[MaxPatternCount, 3]
    std::array<std::array<uint16_t, 3>, MaxPatternCount> _pats{};
    PSC _psc;
    VTM* _vtm = nullptr;
};

} // namespace vt
