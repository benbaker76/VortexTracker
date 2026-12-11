// libvt: a module (port of LibVT/Modules/VTM.cs).
//
// Samples, ornaments and patterns that the C# module held as nullable
// references are std::unique_ptr here: null means "not in the module", as it
// did. Copying a VTM is a deep copy, as VTM.Clone() was.
#pragma once

#include "vt/Constants.h"
#include "vt/Ornament.h"
#include "vt/Pattern.h"
#include "vt/Sample.h"

#include <array>
#include <cstdint>
#include <iosfwd>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace vt {

struct Position {
    // 0..42 for compatibility with Pro Tracker 3.4r, i.e. max 43 patterns (85 in 3.6+)
    std::array<int, MaxPositionCount> Value{};
    std::array<int, MaxPositionCount> Colors{};
    int Length = 0;
    int Loop = 0;
};

struct ChannelState {
    bool GlobalTone = true;
    bool GlobalNoise = true;
    bool GlobalEnvelope = true;
    bool EnvelopeEnabled = false;
    uint8_t Ornament = 0;
    uint8_t Sample = 1;
    uint8_t Volume = 15;
};

class VTM {
public:
    // The C# arrays' sizes, kept as they were: Samples is MaxSampleLength + 1
    // long, Ornaments MaxOrnamentLength + 1, Patterns MaxPatternLength.
    static constexpr int SampleSlots = MaxSampleLength + 1;
    static constexpr int OrnamentSlots = MaxOrnamentLength + 1;
    static constexpr int PatternSlots = MaxPatternLength;

    int ChipFreq;
    int IntFreq;
    std::string Title;
    std::string Author;
    std::string Info;
    bool ShowInfo = false;
    NoteTableType NoteTable = NoteTableType::ASM;
    uint8_t InitialDelay = 3;
    Position Positions;
    std::array<std::unique_ptr<Sample>, SampleSlots> Samples;
    std::array<std::unique_ptr<Ornament>, OrnamentSlots> Ornaments;
    std::array<std::unique_ptr<Pattern>, PatternSlots> Patterns;
    Pattern ReservedPattern;
    vt::FeaturesLevel FeaturesLevel;  // qualified: the member shares the type's name
    bool HasHeader;
    std::array<ChannelState, 3> ChannelStates{};
    std::vector<uint8_t> Data;

    VTM();
    VTM(const VTM& other);
    VTM& operator=(const VTM& other);
    VTM(VTM&&) noexcept = default;
    VTM& operator=(VTM&&) noexcept = default;
    ~VTM() = default;

    // Reads a .vt2 text module. vtm1 is filled in; vtm2 and vtm3 are created
    // for the second and third [Module] sections of a TurboSound file.
    // Returns 0, or the C# error codes (2, 3, 5; -1 no patterns, -2 no
    // samples, -3 no ornaments). The file overload throws std::runtime_error
    // if the file cannot be opened (C#: FileNotFoundException). The text is
    // read as C#'s StreamReader did: UTF-8 BOM skipped, invalid UTF-8
    // replaced by U+FFFD, lines ending at \n, \r or \r\n.
    static int LoadModuleFromText(const std::string& fileName, VTM& vtm1,
                                  std::unique_ptr<VTM>& vtm2, std::unique_ptr<VTM>& vtm3);
    static int LoadModuleFromText(std::istream& stream, VTM& vtm1,
                                  std::unique_ptr<VTM>& vtm2, std::unique_ptr<VTM>& vtm3);

    static bool IsLineValid(const std::string& line);
    // `newLine` is what C#'s TextWriter.WriteLine wrote (Environment.NewLine,
    // "\r\n" on Windows where the golden files are made).
    static void SavePattern(std::ostream& out, const VTM& vtm, int n, int tracksCursorXLeft, std::string_view newLine = "\r\n");
    static void SaveOrnament(std::ostream& out, const VTM& vtm, int n, std::string_view newLine = "\r\n",
                             bool csharpQuirks = false);
    static void SaveSample(std::ostream& out, const VTM& vtm, int n, std::string_view newLine = "\r\n",
                             bool csharpQuirks = false);

    std::string ToString() const;
};

} // namespace vt
