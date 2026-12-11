// libvt: port of LibVT/Modules/Sample.cs.

#include "vt/Sample.h"

#include "vt/Helpers.h"
#include "vt/VTM.h"
#include "vt/VTModule.h"

#include <initializer_list>

namespace vt {

namespace {

bool IsHexDigit(char c)  // Uri.IsHexDigit
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

bool FindNextChar(const std::string& str, int& pos, std::initializer_list<char> chars)
{
    const int len = static_cast<int>(str.size());
    auto contains = [&](char c) {
        for (char x : chars)
            if (x == c)
                return true;
        return false;
    };
    while (pos < len && !contains(str[pos]))
        pos++;
    return pos < len;
}

bool GetNum(const std::string& str, int& pos, bool decNoise, int& num)
{
    num = 0;
    int sign = 1;
    const int len = static_cast<int>(str.size());
    std::string hexValue;

    // Move to the next valid character
    while (pos < len && !IsHexDigit(str[pos]) && str[pos] != '+' && str[pos] != '-')
        pos++;

    if (pos >= len)
        return false;

    if (str[pos] == '+' || str[pos] == '-') {
        sign = (str[pos] == '-') ? -1 : 1;
        pos++;
    }

    // Special handling when decNoise is true and pos is 11
    if (decNoise && pos == 11 && pos + 1 < len) {
        if (Helpers::TryParseHex(str.substr(pos, 2), num)) {
            num = static_cast<int>(static_cast<uint32_t>(num) * static_cast<uint32_t>(sign));
            pos += 2;
            return true;
        }
        return false;
    }

    // Read the numeric portion
    while (pos < len && IsHexDigit(str[pos])) {
        hexValue += str[pos];
        pos++;
    }

    if (hexValue.empty())
        return false;

    if (!Helpers::TryParseHex(hexValue, num))
        return false;

    num = static_cast<int>(static_cast<uint32_t>(num) * static_cast<uint32_t>(sign));  // unchecked, as C#

    return true;
}

bool RecognizeSampleString(std::string str, Sample& sample, bool decNoise, int length, int& loop)
{
    str = Helpers::Trim(str);
    loop = -1;

    if (str.empty())
        return false;

    int pos = 0, num = 0;
    SampleTick& tick = sample.Ticks[length];
    tick = SampleTick();

    if (!FindNextChar(str, pos, {'t', 'T', '.'}))
        return false;
    tick.Mixer_Ton = str[pos++] == 'T';

    if (!FindNextChar(str, pos, {'n', 'N', '.'}))
        return false;
    tick.Mixer_Noise = str[pos++] == 'N';

    if (!FindNextChar(str, pos, {'e', 'E', '.'}))
        return false;
    tick.Envelope_Enabled = str[pos++] == 'E';

    if (!GetNum(str, pos, decNoise, num))
        return false;
    tick.AddToTone = static_cast<int16_t>(num);

    if (!FindNextChar(str, pos, {'_', '^'}))
        return false;
    tick.Ton_Accumulation = str[pos++] == '^';

    if (!GetNum(str, pos, decNoise, num))
        return false;
    tick.Add_to_Envelope_or_Noise = static_cast<int8_t>(num & 0x1F);
    if ((tick.Add_to_Envelope_or_Noise & 0x10) != 0)
        tick.Add_to_Envelope_or_Noise = static_cast<int8_t>(tick.Add_to_Envelope_or_Noise | static_cast<int8_t>(0xF0));

    if (!FindNextChar(str, pos, {'_', '^'}))
        return false;
    tick.Envelope_or_Noise_Accumulation = str[pos++] == '^';

    if (!GetNum(str, pos, decNoise, num))
        return false;
    tick.Amplitude = static_cast<uint8_t>(num & 15);

    if (!FindNextChar(str, pos, {'_', '+', '-'}))
        return false;
    if (str[pos] == '+' || str[pos] == '-') {
        tick.Amplitude_Sliding = true;
        tick.Amplitude_Slide_Up = str[pos] == '+';
    }
    pos++;

    if (FindNextChar(str, pos, {'l', 'L'}))
        loop = length;

    return true;
}

} // namespace

void Sample::ValidateSample(int sam, VTM& vtm)
{
    if (vtm.Samples.at(sam) == nullptr) {
        auto sample = std::make_unique<Sample>();
        sample->Loop = 0;
        sample->Length = 1;
        sample->Enabled = true;
        sample->Ticks = {};
        vtm.Samples[sam] = std::move(sample);
    }
}

int Sample::LoadSampleDataTxt(const std::vector<std::string>& sampleLines, Sample& sample, bool decNoise)
{
    sample = Sample();
    int length = 0;
    int loop = -1;  // -1: no loop

    for (const std::string& line : sampleLines) {
        int lineLoop;
        if (!RecognizeSampleString(line, sample, decNoise, length, lineLoop))
            return 6;

        if (lineLoop != -1)
            loop = lineLoop;

        if (++length == MaxSampleLength)
            break;
    }

    if (length == 0)
        return 6;

    sample.Loop = static_cast<uint8_t>(loop != -1 ? loop : 0);
    sample.Length = static_cast<uint8_t>(length);
    sample.Enabled = true;

    for (int i = length; i < MaxSampleLength; i++)
        sample.Ticks[i] = SampleTick();

    return 0;
}

std::string Sample::ToString() const
{
    std::string result;

    for (int i = 0; i < Length; i++) {
        result += VTModule::GetSampleString(Ticks.at(i), false, false);

        if (i == Loop)
            result += " L";

        result += "\n";
    }

    return result;
}

} // namespace vt
