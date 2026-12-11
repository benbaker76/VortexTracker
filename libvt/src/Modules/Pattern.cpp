// libvt: port of LibVT/Modules/Pattern.cs.

#include "vt/Pattern.h"

#include "vt/Helpers.h"
#include "vt/Main.h"
#include "vt/VTModule.h"

namespace vt {

namespace {

// Substring throws std::out_of_range where the C# threw (a 48-character
// line overruns by one in the last channel, as it did in C#).
bool RecognizePatternString(std::string patternLine, Pattern& pattern, bool decNoise, int len)
{
    int value = 0, j;

    if (patternLine.size() != 49 && patternLine.size() != 48)
        return false;

    Line& line = pattern.Lines[len];

    if (VTModule::SGetNumber(Helpers::Substring(patternLine, 0, 4), 65535, value))
        line.Envelope = static_cast<uint16_t>(value);
    else if (VTModule::SGetNote(Helpers::Substring(patternLine, 0, 3), value))
        line.Envelope = static_cast<uint16_t>(RoundHalfEven(VTModule::GetNoteFreq(Main::NoteTableOnLoad, value) / 16.0));
    else
        return false;

    patternLine = " " + patternLine;

    if (decNoise) {
        if (!VTModule::SGetDecNumber(Helpers::Substring(patternLine, 6, 2), 31, value))
            return false;
    } else if (!VTModule::SGetNumber(Helpers::Substring(patternLine, 6, 2), 31, value))
        return false;

    line.Noise = static_cast<uint8_t>(value);

    for (int ch = 0; ch < 3; ch++) {
        ChannelLine& c = line.Channel[ch];
        if (!VTModule::SGetNote(Helpers::Substring(patternLine, 9 + ch * 14, 3), j))
            return false;
        c.Note = static_cast<int8_t>(j);
        if (!VTModule::SGetNumber(Helpers::Substring(patternLine, 13 + ch * 14, 1), 32, j))
            return false;
        c.Sample = static_cast<uint8_t>(j);
        if (!VTModule::SGetNumber(Helpers::Substring(patternLine, 14 + ch * 14, 1), 16, j))
            return false;
        c.Envelope = static_cast<uint8_t>(j);
        if (!VTModule::SGetNumber(Helpers::Substring(patternLine, 15 + ch * 14, 1), 16, j))
            return false;
        c.Ornament = static_cast<uint8_t>(j);
        if (!VTModule::SGetNumber(Helpers::Substring(patternLine, 16 + ch * 14, 1), 16, j))
            return false;
        c.Volume = static_cast<int8_t>(j);
        if (!VTModule::SGetNumber(Helpers::Substring(patternLine, 18 + ch * 14, 1), 16, j))
            return false;
        c.AdditionalCommand.Number = static_cast<uint8_t>(j);
        if (!VTModule::SGetNumber(Helpers::Substring(patternLine, 19 + ch * 14, 1), 16, j))
            return false;
        c.AdditionalCommand.Delay = static_cast<uint8_t>(j);
        if (!VTModule::SGetNumber(Helpers::Substring(patternLine, 20 + ch * 14, 2), 256, j))
            return false;
        c.AdditionalCommand.Parameter = static_cast<uint8_t>(j);
    }

    return true;
}

} // namespace

int Pattern::LoadPatternDataTxt(const std::vector<std::string>& patternLines, Pattern& pattern, bool decNoise)
{
    pattern = Pattern();
    int length = 0;

    for (const std::string& patternLine : patternLines) {
        if (patternLine.empty())
            continue;

        if (!RecognizePatternString(patternLine, pattern, decNoise, length))
            return 6;

        if (++length == MaxPatternLength)
            break;
    }

    if (length == 0)
        return 6;

    pattern.Length = length;

    for (int l = length; l < MaxPatternLength; l++) {
        pattern.Lines[l].Noise = 0;
        pattern.Lines[l].Envelope = 0;
        for (int ch = 0; ch < 3; ch++)
            pattern.Lines[l].Channel[ch] = ChannelLine();
    }

    return 0;
}

std::string Pattern::ToString() const
{
    std::string result;
    static const std::array<int, 3> chn{0, 1, 2};

    for (int i = 0; i < Length; i++) {
        result += VTModule::GetPatternLineString(this, i, chn, true, true, false, false);
        result += "\n";
    }

    return result;
}

} // namespace vt
