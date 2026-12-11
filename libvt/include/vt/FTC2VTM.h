// libvt: Fast Tracker (.ftc) to VTM converter (port of
// LibVT/Modules/FTC2VTM.cs).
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

struct FTC_Position {
    uint8_t Pattern = 0;
    int8_t Transposition = 0;
};

// The module header (C# struct FTC, Pack = 1). The positions that follow it
// (32661 of them in the C# struct) are read from the module bytes
// (FTC::Positions).
struct FTC {
    std::array<uint8_t, 69> MusicName{};       // offset 0
    uint8_t Delay = 0;                         // 69
    uint8_t Loop_Position = 0;                 // 70
    int32_t Slack = 0;                         // 71
    uint16_t PatternsPointer = 0;              // 75
    std::array<uint8_t, 5> Slack2{};           // 77
    std::array<uint16_t, 32> SamplesPointers{};    // 82
    std::array<uint16_t, 33> OrnamentsPointers{};  // 146
    // Positions: offset 212, 2 bytes each

    static FTC FromBytes(const std::vector<uint8_t>& data);
    // FTC.Positions[index] (fields past the end of the module read as 0).
    static FTC_Position Positions(const std::vector<uint8_t>& data, int index);
};

struct FTCPat {
    int Numb = 0;
    int Trans = 0;
};

class FTC2VTM {
public:
    FTC2VTM() = default;

    // Converts the module in `data` into `vtm`. Returns true (the C# result,
    // which was never false). Throws std::out_of_range on a malformed module.
    bool Initialize(const std::vector<uint8_t>& data, VTM& vtm);
    void PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum);

private:
    std::array<uint16_t, 3> _chPtr{};
    std::array<int8_t, 3> _skipCounter{};
    std::array<int8_t, 3> _prevOrn{};
    std::array<int8_t, 3> _tsStep{};
    std::array<int, 32> _sams{};
    std::array<int, 32 + 1> _orns{};
    int _nOrns = 0;
    int _nSams = 0;
    int _ns = 0;
    FTCPat _cPat;
    int _pos = 0;
    int _patMax = 0;
    std::array<FTCPat, MaxPatternIndex + 1> _pats{};
    vt::FTC _ftc;
    VTM* _vtm = nullptr;
};

} // namespace vt
