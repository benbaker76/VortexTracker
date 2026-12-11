// libvt: port of LibVT/Modules/Ornament.cs.

#include "vt/Ornament.h"

#include "vt/Helpers.h"

namespace vt {

namespace {

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

} // namespace

bool Ornament::RecognizeOrnamentString(const std::string& orst, Ornament& ornament)
{
    int lp = 0, l = 0, i = 0, j;
    const int sl = static_cast<int>(orst.size());

    while (i < sl && l < MaxOrnamentLength) {
        // Skip characters that are not digits, '-', '+' or 'L'
        while (i < sl && !(IsDigit(orst[i]) || orst[i] == '-' || orst[i] == '+' || orst[i] == 'L'))
            i++;

        if (i < sl) {
            if (orst[i] == 'L') {
                lp = l;
                i++;
            } else {
                // A number: mark the start of the token, sign included
                j = i;
                if (i < sl && (orst[i] == '-' || orst[i] == '+'))
                    i++;

                while (i < sl && IsDigit(orst[i]))
                    i++;

                // sbyte.TryParse
                int value;
                const bool ok = Helpers::TryParseInt(orst.substr(j, i - j), value) && value >= -128 && value <= 127;
                ornament.Offsets[l] = ok ? static_cast<int8_t>(value) : int8_t(0);
                if (!ok)
                    return false;

                l++;
            }
        }
    }

    const bool result = l != 0;

    if (result) {
        ornament.Length = l;
        ornament.Loop = lp;
        for (int k = l; k < MaxOrnamentLength; k++)
            ornament.Offsets[k] = 0;
    }

    return result;
}

std::string Ornament::ToString() const
{
    std::string sb;

    for (int i = 0; i < Length; i++) {
        if (i == Loop)
            sb += "L";

        sb += Helpers::FormatDec(Offsets[i]);

        if (i < Length - 1)
            sb += ",";
    }

    return sb + "\n";
}

} // namespace vt
