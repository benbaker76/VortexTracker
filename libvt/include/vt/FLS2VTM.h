// libvt: Flash Tracker (.fls) to VTM converter (port of
// LibVT/Modules/FLS2VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2026 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).
//
// Errors: a read outside the module throws std::out_of_range from
// Initialize, where C# threw IndexOutOfRangeException (never caught).
//
// Note: the C# converter could not run at all: its FLS struct held an array
// of the class PatternTriple, which Marshal.PtrToStructure cannot fill (the
// CLR aborts the process). This port does what the code meant (the Delphi
// original): FLS_PatternsPointers is array[1..] there, so pattern j's three
// channel pointers are at offset 6 + (j - 1) * 6, as ZXModule.Prepare also
// assumes ("patternOffset = 6; // FLS_PatternsPointers[1]").
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace vt {

class VTM;

// The module header (C# struct FLS, Pack = 1). The pattern pointers that
// follow it are read from the module bytes (FLS2VTM::PatternsPointers).
struct FLS {
    uint16_t PositionsPointer = 0;  // offset 0
    uint16_t OrnamentsPointer = 0;  // 2
    uint16_t SamplesPointer = 0;    // 4
    // PatternsPointers: offset 6, 3 words per pattern, pattern 1 first

    static FLS FromBytes(const std::vector<uint8_t>& data);
};

class FLS2VTM {
public:
    FLS2VTM() = default;

    // Converts the module in `data` into `vtm`. Returns true (the C# result,
    // which was never false). Throws std::out_of_range (or std::runtime_error
    // where C# would have dereferenced a null sample) on a malformed module.
    bool Initialize(const std::vector<uint8_t>& data, VTM& vtm);
    void PatternInterpreter(const std::vector<uint8_t>& data, int patNum, int lnNum, int chNum);

    // FLS.FLS_PatternsPointers[pattern] (Delphi indexing, from 1).
    static std::array<uint16_t, 3> PatternsPointers(const std::vector<uint8_t>& data, int pattern);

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
    vt::FLS _fls;
    VTM* _vtm = nullptr;
};

} // namespace vt
