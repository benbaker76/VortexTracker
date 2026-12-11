// libvt: Global Tracker (.gtr) to VTM converter (port of
// LibVT/Modules/GTR2VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2026 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).
//
// Errors: a read outside the module throws std::out_of_range from
// Initialize, where C# threw IndexOutOfRangeException (never caught).
//
// Note: the C# converter could not run at all: its GTR struct held an array
// of the class PatternTriple, which Marshal.PtrToStructure cannot fill (the
// CLR aborts the process). This port does what the code meant; a position
// naming a pattern past the 32 in the header throws std::out_of_range, as
// indexing the C# PatternsPointers[32] array would have.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace vt {

class VTM;

// The module header (C# struct GTR, Pack = 1). The positions that follow it
// are read from the module bytes (GTR::Positions).
struct GTR {
    uint8_t Delay = 0;                                       // offset 0
    std::array<uint8_t, 4> ID{};                             // 1
    uint16_t Address = 0;                                    // 5
    std::array<uint8_t, 32> Name{};                          // 7
    std::array<uint16_t, 15> SamplesPointers{};              // 39
    std::array<uint16_t, 16> OrnamentsPointers{};            // 69
    std::array<std::array<uint16_t, 3>, 32> PatternsPointers{};  // 101
    uint8_t NumberOfPositions = 0;                           // 293
    uint8_t LoopPosition = 0;                                // 294
    // Positions: offset 295

    static GTR FromBytes(const std::vector<uint8_t>& data);
    // GTR.Positions[index] (past the end of the module it reads as 0).
    static uint8_t Positions(const std::vector<uint8_t>& data, int index);
};

class GTR2VTM {
public:
    GTR2VTM() = default;

    // Converts the module in `data` into `vtm`. Returns true (the C# result,
    // which was never false). Throws std::out_of_range on a malformed module.
    bool Initialize(const std::vector<uint8_t>& data, VTM& vtm);
    void PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum);

private:
    std::array<uint16_t, 3> _chPtr{};
    std::array<int8_t, 3> _skipCounter{};
    std::array<bool, 16> _isOrnament{};
    std::array<bool, 17> _isSample{};
    std::array<uint8_t, 3> _cOrn{};
    std::array<bool, 3> _envEn{};
    int _envT = 0;
    int _pos = 0;
    vt::GTR _gtr;
    VTM* _vtm = nullptr;
};

} // namespace vt
