// libvt: module -> Pro Tracker 3 binary export (port of LibVT/Modules/VTM2PT3.cs).
#pragma once

#include "vt/Constants.h"
#include "vt/PT32VTM.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace vt {

class VTM;

class VTM2PT3 {
public:
    VTM2PT3() = default;

    // Compiles `vtm` into PT3 bytes in data[0..moduleSize-1]. data must be
    // the 64K buffer the C# callers passed (it is grown to 65536 bytes if
    // smaller); its old content is the header template, as in C#. `pt3` is
    // unused (the C# signature had it). Returns false when the module does
    // not fit in 64K (moduleSize is then 0 and data partly written).
    // The object keeps state between calls, as the C# instance did.
    bool Initialize(std::vector<uint8_t>& data, const PT3& pt3, const VTM& vtm, int& moduleSize);

    // struct to avoid bug in Alone Coder's PT3 player
    struct AlCo {
        int DeltT = 0;
        int TnStp = 0;
        int TnDl = 0;
        int TnCurDl = 0;
        int Note = 0;
        int Sample = 0;
        int Ornament = 0;
        int Volume = 0;
        int SkipPrev = 0;
        int Skip = 0;
        int Envelope = 0;
    };

private:
    static constexpr int PatStrCount = MaxPatternCount * 3;

    // The C# pattern strings were .NET strings (16-bit chars); bytes are
    // their low bytes. They are kept 16-bit so the duplicate search compares
    // what the C# compared.
    std::array<std::u16string, PatStrCount> _patStrs;
    std::array<bool, MaxPatternIndex + 1> _patterns{};
    std::array<bool, MaxPatternIndex + 1> _compiledPatterns{};
    std::array<int, MaxPatternIndex + 1> _vtmPat2PT3Pat{};
    std::array<int, PatStrCount> _patOfs{};
    int _maxPattern = 0;
    std::array<std::array<int, 3>, MaxPatternIndex + 1> _patsIndexes{};
    int _patNum = 0;
    int _strNum = 0;

    std::array<AlCo, 3> _alCo{};

    bool _orn = false;
    bool _sam = false;
    bool _orn1 = false;
    bool _sam1 = false;
    int _prevNoise = 0;
    int _dl = 0;
    std::array<bool, 16> _isOrnament{};
    std::array<bool, 32> _isSample{};
    PT3 _pt3;
    const VTM* _vtm = nullptr;
};

} // namespace vt
