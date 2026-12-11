// libvt: port of LibVT/Modules/VTM.cs.

#include "vt/VTM.h"

#include "vt/Helpers.h"
#include "vt/Main.h"
#include "vt/VTModule.h"

#include <fstream>
#include <istream>
#include <iterator>
#include <ostream>
#include <sstream>
#include <stdexcept>

namespace vt {

namespace {

// The C# StreamReader: lines of the decoded text.
class TextReader {
public:
    explicit TextReader(std::istream& stream)
    {
        std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
        if (text.size() >= 3 && text.compare(0, 3, "\xEF\xBB\xBF") == 0)
            text.erase(0, 3);
        _stream.str(Helpers::SanitizeUtf8(text));
    }

    // false at the end (C#: ReadLine() returned null).
    bool ReadLine(std::string& line) { return Helpers::StreamReadLine(_stream, line); }

private:
    std::istringstream _stream;
};

VTM& Ref(VTM* vtm)
{
    if (vtm == nullptr)
        throw std::runtime_error("Object reference not set to an instance of an object.");
    return *vtm;
}

bool StartsWith(const std::string& s, std::string_view prefix) { return s.starts_with(prefix); }
bool EndsWith(const std::string& s, std::string_view suffix) { return s.ends_with(suffix); }

// string.Split(','): every field, empty ones included.
std::vector<std::string> Split(const std::string& s, char separator)
{
    std::vector<std::string> parts;
    size_t start = 0;
    for (;;) {
        const size_t pos = s.find(separator, start);
        if (pos == std::string::npos) {
            parts.push_back(s.substr(start));
            return parts;
        }
        parts.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
}

// value.Length > 32 ? value.Substring(0, 32) : value, in UTF-16 units.
std::string Truncate32(const std::string& value)
{
    return Helpers::Utf16Length(value) > 32 ? Helpers::Utf16Substring(value, 0, 32) : value;
}

void ProcessPlayOrder(const std::string& value, VTM& vtm)
{
    vtm.Positions = Position{};

    for (const std::string& part : Split(value, ',')) {
        if (vtm.Positions.Length >= MaxPositionCount)
            break;

        std::string trimmed = Helpers::Trim(part);
        const bool isLoop = StartsWith(trimmed, "L");
        if (isLoop)
            trimmed = trimmed.substr(1);

        int patternNum;
        if (Helpers::TryParseInt(trimmed, patternNum) && patternNum >= 0 && patternNum <= MaxPatternIndex) {
            if (isLoop)
                vtm.Positions.Loop = vtm.Positions.Length;

            vtm.Positions.Value[vtm.Positions.Length++] = patternNum;
        }
    }
}

void ProcessColors(const std::string& value, VTM& vtm)
{
    const std::vector<std::string> parts = Split(value, ',');
    for (size_t i = 0; i < parts.size() && i < vtm.Positions.Colors.size(); i++) {
        int color;
        if (Helpers::TryParseInt(parts[i], color))
            vtm.Positions.Colors[i] = color;
    }
}

int ProcessModuleInfo(TextReader& streamReader, VTM& vtm, bool& decNoise)
{
    std::string line;
    decNoise = false;

    while (streamReader.ReadLine(line)) {
        line = Helpers::Trim(line);

        if (line.empty())
            return 0;

        if (StartsWith(line, "[") && EndsWith(line, "]"))
            return 0;

        const size_t eq = line.find('=');
        const int eqPos = eq == std::string::npos ? -1 : static_cast<int>(eq);

        if (eqPos < 1)
            return 0;

        const std::string key = Helpers::ToUpper(Helpers::Trim(line.substr(0, eqPos)));
        const std::string value = eqPos == static_cast<int>(line.size()) - 1 ? "" : Helpers::Trim(line.substr(eqPos + 1));

        if (key == "VORTEXTRACKERII")
            vtm.HasHeader = value != "0";
        else if (key == "VERSION")
            vtm.FeaturesLevel = value == "3.5"   ? FeaturesLevel::PT35
                                : value == "3.7" ? FeaturesLevel::PT37
                                                 : FeaturesLevel::VTII_PT36;
        else if (key == "TITLE")
            vtm.Title = Truncate32(value);
        else if (key == "AUTHOR")
            vtm.Author = Truncate32(value);
        else if (key == "NOTETABLE") {
            int noteTable;
            if (!Helpers::TryParseInt(value, noteTable))
                return 2;
            if (noteTable < 0 || noteTable > 4)
                return 3;
            vtm.NoteTable = static_cast<NoteTableType>(noteTable);
        } else if (key == "SHOWINFO")
            vtm.ShowInfo = value == "1";
        else if (key == "CHIPFREQ") {
            if (!Helpers::TryParseInt(value, vtm.ChipFreq))
                return 2;
        } else if (key == "INTFREQ") {
            if (!Helpers::TryParseInt(value, vtm.IntFreq))
                return 2;
        } else if (key == "NOISE")
            decNoise = Helpers::ToUpper(value) == "DEC";
        else if (key == "SPEED") {
            int speed;
            if (!Helpers::TryParseInt(value, speed))
                return 2;
            if (speed < 1 || speed > 255)
                return 3;
            vtm.InitialDelay = static_cast<uint8_t>(speed);
        } else if (key == "PLAYORDER")
            ProcessPlayOrder(value, vtm);
        else if (key == "COLORS")
            ProcessColors(value, vtm);
    }

    return 0;
}

int ProcessInfo(TextReader& streamReader, VTM& vtm)
{
    std::string line;
    std::string info;
    bool first = true;

    while (streamReader.ReadLine(line)) {
        line = Helpers::Trim(line);

        if (StartsWith(line, "[") && EndsWith(line, "]"))
            break;

        if (!first)
            info += '\n';
        info += line;
        first = false;
    }

    vtm.Info = info;
    return 0;
}

bool ProcessOrnament(TextReader& streamReader, const std::string& sectionHeader, VTM* vtm, bool& ornamentsFound)
{
    ornamentsFound = false;

    // The ornament index from the section header "[OrnamentX]"
    int index;
    if (!Helpers::TryParseInt(sectionHeader.substr(8), index) || index < 1 || index > 31)
        return false;

    // The next line holds the ornament
    std::string line;
    const bool read = streamReader.ReadLine(line);

    if (!read || !VTM::IsLineValid(line))
        return false;

    auto orn = std::make_unique<Ornament>();

    if (!Ornament::RecognizeOrnamentString(line, *orn))
        return false;

    Ref(vtm).Ornaments[index] = std::move(orn);
    ornamentsFound = true;

    return true;
}

// Reads lines until one is not valid (C#: ReadLine()?.Trim() in a do/while).
std::vector<std::string> ReadSectionLines(TextReader& streamReader)
{
    std::vector<std::string> lines;
    std::string line;
    while (streamReader.ReadLine(line)) {
        line = Helpers::Trim(line);
        if (!VTM::IsLineValid(line))
            break;
        lines.push_back(line);
    }
    return lines;
}

bool ProcessSample(TextReader& streamReader, const std::string& sectionHeader, VTM* vtm, bool& samplesFound, bool decNoise)
{
    samplesFound = false;

    int index;
    if (!Helpers::TryParseInt(sectionHeader.substr(6), index) || index < 1 || index > 31)
        return false;

    const std::vector<std::string> sampleLines = ReadSectionLines(streamReader);

    auto sample = std::make_unique<Sample>();
    if (sampleLines.empty() || Sample::LoadSampleDataTxt(sampleLines, *sample, decNoise) != 0)
        return false;

    Ref(vtm).Samples[index] = std::move(sample);
    samplesFound = true;

    return true;
}

bool ProcessPattern(TextReader& streamReader, const std::string& sectionHeader, VTM* vtm, bool& patternsFound, bool decNoise)
{
    patternsFound = false;

    int index;
    if (!Helpers::TryParseInt(sectionHeader.substr(7), index) || index < 0 || index > MaxPatternIndex)
        return false;

    const std::vector<std::string> patternLines = ReadSectionLines(streamReader);

    auto pattern = std::make_unique<Pattern>();
    if (patternLines.empty() || Pattern::LoadPatternDataTxt(patternLines, *pattern, decNoise) != 0)
        return false;

    Ref(vtm).Patterns[index] = std::move(pattern);
    patternsFound = true;

    return true;
}

} // namespace

VTM::VTM()
{
    Title = "";
    Author = "";
    Info = "";
    ShowInfo = false;
    NoteTable = NoteTableType::ASM;
    InitialDelay = 3;
    Positions = Position{};

    ReservedPattern = Pattern();
    ReservedPattern.Length = 2;
    ReservedPattern.Lines[0].Channel[0].Note = 36;
    ReservedPattern.Lines[1].Channel[0].Note = 36;
    ReservedPattern.Lines[0].Channel[0].Sample = 1;
    ReservedPattern.Lines[1].Channel[0].Sample = 1;
    ReservedPattern.Lines[0].Channel[0].Envelope = 15;
    ReservedPattern.Lines[1].Channel[0].Envelope = 15;
    ReservedPattern.Lines[0].Channel[0].Ornament = 1;
    ReservedPattern.Lines[0].Channel[0].Volume = 15;
    ReservedPattern.Lines[1].Channel[0].Volume = 15;

    for (auto& cs : ChannelStates) {
        cs.GlobalTone = true;
        cs.GlobalNoise = true;
        cs.GlobalEnvelope = true;
        cs.Sample = 1;
        cs.EnvelopeEnabled = false;
        cs.Ornament = 0;
        cs.Volume = 15;
    }

    ChipFreq = Main::DefaultChipFreq;
    IntFreq = Main::DefaultIntFreq;
    FeaturesLevel = VTModule::FeaturesLevel;
    HasHeader = VTModule::VortexModuleHeader;
}

// VTM.Clone(). Like the C#, Data is not copied.
VTM::VTM(const VTM& other)
    : VTM()
{
    ChipFreq = other.ChipFreq;
    IntFreq = other.IntFreq;
    Title = other.Title;
    Author = other.Author;
    Info = other.Info;
    ShowInfo = other.ShowInfo;
    NoteTable = other.NoteTable;
    InitialDelay = other.InitialDelay;
    FeaturesLevel = other.FeaturesLevel;
    HasHeader = other.HasHeader;
    Positions = other.Positions;

    for (size_t i = 0; i < Samples.size(); i++)
        Samples[i] = other.Samples[i] ? std::make_unique<Sample>(*other.Samples[i]) : nullptr;
    for (size_t i = 0; i < Ornaments.size(); i++)
        Ornaments[i] = other.Ornaments[i] ? std::make_unique<Ornament>(*other.Ornaments[i]) : nullptr;
    for (size_t i = 0; i < Patterns.size(); i++)
        Patterns[i] = other.Patterns[i] ? std::make_unique<Pattern>(*other.Patterns[i]) : nullptr;

    ReservedPattern = other.ReservedPattern;
    ChannelStates = other.ChannelStates;
}

VTM& VTM::operator=(const VTM& other)
{
    if (this != &other) {
        VTM copy(other);
        *this = std::move(copy);
    }
    return *this;
}

int VTM::LoadModuleFromText(const std::string& fileName, VTM& vtm1, std::unique_ptr<VTM>& vtm2, std::unique_ptr<VTM>& vtm3)
{
    std::ifstream file(fileName, std::ios::binary);
    if (!file.is_open())
        throw std::runtime_error("Could not find file '" + fileName + "'.");
    return LoadModuleFromText(file, vtm1, vtm2, vtm3);
}

int VTM::LoadModuleFromText(std::istream& stream, VTM& vtm1, std::unique_ptr<VTM>& vtm2, std::unique_ptr<VTM>& vtm3)
{
    bool decNoise = false;
    bool patternsFound = false;
    bool samplesFound = false;
    bool ornamentsFound = false;
    VTM* vtm = nullptr;

    std::string line;
    std::string currentSection;
    int moduleIndex = 0;

    TextReader streamReader(stream);

    while (streamReader.ReadLine(line)) {
        line = Helpers::Trim(line);

        if (line.empty())
            continue;

        if (StartsWith(line, "[") && EndsWith(line, "]"))
            currentSection = Helpers::ToUpper(Helpers::Substring(line, 1, static_cast<int>(line.size()) - 2));

        if (currentSection == "MODULE") {
            switch (moduleIndex) {
            case 0:
                vtm = &vtm1;
                break;
            case 1:
                vtm2 = std::make_unique<VTM>();
                vtm = vtm2.get();
                break;
            case 2:
                vtm3 = std::make_unique<VTM>();
                vtm = vtm3.get();
                break;
            }

            const int result = ProcessModuleInfo(streamReader, Ref(vtm), decNoise);

            if (result != 0)
                return result;

            moduleIndex++;
        } else if (StartsWith(currentSection, "ORNAMENT")) {
            if (!ProcessOrnament(streamReader, currentSection, vtm, ornamentsFound))
                return 2;
        } else if (StartsWith(currentSection, "SAMPLE")) {
            if (!ProcessSample(streamReader, currentSection, vtm, samplesFound, decNoise))
                return 5;
        } else if (StartsWith(currentSection, "PATTERN")) {
            if (!ProcessPattern(streamReader, currentSection, vtm, patternsFound, decNoise))
                return 2;
        } else if (currentSection == "INFO") {
            ProcessInfo(streamReader, Ref(vtm));
        }
    }

    if (!patternsFound)
        return -1;

    if (!samplesFound)
        return -2;

    if (!ornamentsFound)
        return -3;

    return 0;
}

bool VTM::IsLineValid(const std::string& line)
{
    return !line.empty() && !line.starts_with("[");
}

void VTM::SavePattern(std::ostream& out, const VTM& vtm, int n, int tracksCursorXLeft, std::string_view newLine)
{
    const bool envelopeAsNode = Main::EnvelopeAsNote;
    const bool decBaseNoiseOn = Main::DecBaseNoiseOn;
    Main::EnvelopeAsNote = false;
    Main::DecBaseNoiseOn = false;
    int l = DefaultPatternLength;

    const Pattern* pattern = vtm.Patterns.at(n).get();
    if (pattern != nullptr)
        l = pattern->Length;

    for (int i = 0; i < l; i++) {
        const std::string s = VTModule::GetPatternLineString(pattern, i, VTModule::StdChns, true, true, false, false);
        out << Helpers::Substring(s, tracksCursorXLeft, static_cast<int>(s.size()) - tracksCursorXLeft) << newLine;
    }

    Main::EnvelopeAsNote = envelopeAsNode;
    Main::DecBaseNoiseOn = decBaseNoiseOn;
}

void VTM::SaveOrnament(std::ostream& out, const VTM& vtm, int n, std::string_view newLine, bool csharpQuirks)
{
    const Ornament* ornament = vtm.Ornaments.at(n).get();

    if (ornament == nullptr)
        out << "L0" << newLine;
    else {
        const int lp = ornament->Loop;
        const int l = ornament->Length;

        for (int i = 0; i < l; i++) {
            if (i == lp)
                out << 'L';

            out << Helpers::FormatDec(ornament->Offsets.at(i));

            if (csharpQuirks ? i < l : i < l - 1)  // the C# always wrote a trailing ','
                out << ',';
        }

        out << newLine;
    }
}

void VTM::SaveSample(std::ostream& out, const VTM& vtm, int n, std::string_view newLine, bool csharpQuirks)
{
    const Sample* sample = vtm.Samples.at(n).get();

    if (sample == nullptr)
        out << "... +000_ +00_ 0_ L" << newLine;
    else {
        const int lp = sample->Loop;
        const int l = sample->Length;

        // As the C#: all the ticks go on one line.
        for (int i = 0; i < l; i++) {
            out << VTModule::GetSampleString(sample->Ticks.at(i), false, false);

            if (i == lp)
                out << " L";
            // a line a tick (the C# put them all on one line, which its own
            // loader read back as one tick)
            if (!csharpQuirks && i < l - 1)
                out << newLine;
        }

        out << newLine;
    }
}

std::string VTM::ToString() const
{
    std::string result;

    for (size_t i = 0; i < Ornaments.size(); i++) {
        if (!Ornaments[i])
            continue;
        result += "[Ornament" + std::to_string(i) + "]\n";
        result += Ornaments[i]->ToString() + "\n";
    }

    for (size_t i = 0; i < Samples.size(); i++) {
        if (!Samples[i])
            continue;
        result += "[Sample" + std::to_string(i) + "]\n";
        result += Samples[i]->ToString() + "\n";
    }

    for (size_t i = 0; i < Patterns.size(); i++) {
        if (!Patterns[i])
            continue;
        result += "[Pattern" + std::to_string(i) + "]\n";
        result += Patterns[i]->ToString() + "\n";
    }

    return result;
}

} // namespace vt
