// libvt: the Vortex Tracker player, chip emulation and module formats.
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2026 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).
//
// The constants and the small enums that were members of VTModule in the C#
// library. They are free here so the model headers need nothing else;
// VTModule.h repeats them as class members for code ported verbatim.
#pragma once

#include <cstdint>

namespace vt {

constexpr int MaxPatternLength = 256;   // Pro Tracker 3.xx allows 64 max
constexpr int DefaultPatternLength = 64;
constexpr int MaxPatternIndex = 84;     // Pro Tracker 3.6x+ player supports up to 85 patterns
constexpr int MaxPatternCount = MaxPatternIndex + 1;
constexpr int MaxOrnamentLength = 255;  // 64 in the ZX version of the PT3 editor
constexpr int MaxSampleLength = 64;     // the players' limit
constexpr int MaxPositionIndex = 255;
constexpr int MaxPositionCount = MaxPositionIndex + 1;
constexpr int NoteCount = 96;           // 8 octaves * 12 semitones
constexpr int PreviewSampleIndex = 32;
constexpr int PreviewOrnamentIndex = 32;
constexpr int MaxSoundChipCount = 3;

enum class PlayLineResult : int {
    Normal,
    LineEnded,
    PatternEnded,
    AllPatternsEnded
};

enum class FeaturesLevel : int {
    PT35 = 0,       // Pro Tracker 3.5 and older
    VTII_PT36 = 1,  // Vortex Tracker II and Pro Tracker 3.6 (Correct3xxxInterpretation)
    PT37 = 2,       // Pro Tracker 3.7 (New1xxx2xxxInterpretation)
    AutoDetect,
};

enum class ModuleType {
    Unknown,
    STCFile,
    ASCFile,
    ASC0File,
    STPFile,
    PSCFile,
    FLSFile,
    FTCFile,
    PT1File,
    PT2File,
    PT3File,
    SQTFile,
    GTRFile,
    FXMFile,
    PSMFile
};

enum class NoteTableType : uint8_t {
    ProTracker,    // ProTracker 3.3
    SoundTracker,  // Sound Tracker
    ASM,           // ASM or PSC (1.75 MHz)
    Real,          // RealSound
    Natural,       // IvanRochin NATURAL Cmaj/Am
    Custom         // Custom
};

} // namespace vt
