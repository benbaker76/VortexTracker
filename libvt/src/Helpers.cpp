// libvt: port of LibVT/Helpers.cs, plus the .NET string behaviour the port needs.

#include "vt/Helpers.h"
#include "vt/VTModule.h"

#include <istream>
#include <limits>

namespace vt {

namespace {

// char.IsWhiteSpace for one code point.
bool IsWhiteSpace(char32_t c)
{
    return (c >= 0x09 && c <= 0x0D) || c == 0x20 || c == 0x85 || c == 0xA0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F ||
           c == 0x205F || c == 0x3000;
}

// Decodes one code point at s[i] (WHATWG/.NET rules). Sets `len` to the bytes
// consumed; invalid input yields U+FFFD and consumes the maximal subpart.
char32_t DecodeUtf8(std::string_view s, size_t i, size_t& len)
{
    const auto b0 = static_cast<uint8_t>(s[i]);
    len = 1;
    if (b0 < 0x80)
        return b0;
    int need;
    uint8_t lower = 0x80, upper = 0xBF;
    char32_t cp;
    if (b0 >= 0xC2 && b0 <= 0xDF) { need = 1; cp = b0 & 0x1F; }
    else if (b0 >= 0xE0 && b0 <= 0xEF) {
        need = 2; cp = b0 & 0x0F;
        if (b0 == 0xE0) lower = 0xA0;
        if (b0 == 0xED) upper = 0x9F;
    } else if (b0 >= 0xF0 && b0 <= 0xF4) {
        need = 3; cp = b0 & 0x07;
        if (b0 == 0xF0) lower = 0x90;
        if (b0 == 0xF4) upper = 0x8F;
    } else
        return 0xFFFD;
    for (int k = 0; k < need; k++) {
        if (i + len >= s.size())
            return 0xFFFD;
        const auto b = static_cast<uint8_t>(s[i + len]);
        if (b < lower || b > upper)
            return 0xFFFD;
        lower = 0x80; upper = 0xBF;
        cp = (cp << 6) | (b & 0x3F);
        len++;
    }
    return cp;
}

void AppendCodePoint(std::string& out, char32_t cp)
{
    if (cp < 0x80)
        out += static_cast<char>(cp);
    else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// Byte offset where leading / trailing white space ends.
size_t WhiteStart(std::string_view s)
{
    size_t i = 0;
    while (i < s.size()) {
        size_t len;
        if (!IsWhiteSpace(DecodeUtf8(s, i, len)))
            break;
        i += len;
    }
    return i;
}

size_t WhiteEnd(std::string_view s)
{
    // Walk forwards, remembering the end of the last non-white character.
    size_t i = 0, end = 0;
    while (i < s.size()) {
        size_t len;
        const char32_t cp = DecodeUtf8(s, i, len);
        i += len;
        if (!IsWhiteSpace(cp))
            end = i;
    }
    return end;
}

bool IsAsciiWhite(char c) { return (c >= 0x09 && c <= 0x0D) || c == ' '; }

} // namespace

// ---- Port of Helpers.cs ----------------------------------------------------

void Helpers::Move(std::span<const uint8_t> source, int sourceIndex, std::span<uint16_t> dest, int destIndex, int copyCount)
{
    const int destByte = destIndex * 2;
    if (sourceIndex < 0 || destIndex < 0 || copyCount < 0 ||
        sourceIndex + copyCount > static_cast<int>(source.size()) ||
        destByte + copyCount > static_cast<int>(dest.size()) * 2)
        throw std::out_of_range("Helpers::Move: range outside the array");
    for (int b = 0; b < copyCount; b++) {
        const int d = destByte + b;
        uint16_t& w = dest[d >> 1];
        if (d & 1)
            w = static_cast<uint16_t>((w & 0x00FF) | (source[sourceIndex + b] << 8));
        else
            w = static_cast<uint16_t>((w & 0xFF00) | source[sourceIndex + b]);
    }
}

void Helpers::Move(std::span<const uint8_t> source, int sourceIndex, std::span<uint16_t> dest, int copyCount)
{
    Move(source, sourceIndex, dest, 0, copyCount);
}

void Helpers::Move(const PatternTriple& source, std::span<uint16_t> dest, int destIndex)
{
    dest[destIndex] = source.PatternA;
    dest[destIndex + 1] = source.PatternB;
    dest[destIndex + 2] = source.PatternC;
}

std::string Helpers::CopyBytesToString(std::span<const uint8_t> source, int sourceIndex, int length)
{
    if (sourceIndex < 0 || length < 0 || sourceIndex + length > static_cast<int>(source.size()))
        throw std::out_of_range("Helpers::CopyBytesToString: range outside the array");
    std::string result;
    result.reserve(length);
    for (int i = 0; i < length; i++) {
        const uint8_t b = source[sourceIndex + i];
        result += b < 0x80 ? static_cast<char>(b) : '?';
    }
    return result;
}

std::string Helpers::CopyCharsToString(std::span<const uint8_t> source, int sourceIndex, int length)
{
    std::string result;
    const int size = static_cast<int>(source.size());
    const int start = std::max(sourceIndex, 0);
    for (int i = start; i < size && i - start < length; i++)
        AppendCodePoint(result, source[i]);
    return result;
}

void Helpers::CopyStringToByteArray(const std::string& source, int sourceIndex, std::span<uint8_t> destination, int destIndex, int length)
{
    const int sourceLength = Utf16Length(source);
    const std::string subString = Utf16Substring(source, sourceIndex, std::min(length, sourceLength - sourceIndex));
    CopyStringToByteArray(subString, destination, destIndex, length);
}

void Helpers::CopyStringToByteArray(const std::string& source, std::span<uint8_t> destination, int destIndex)
{
    const int maxLength = static_cast<int>(destination.size()) - destIndex;
    CopyStringToByteArray(source, destination, destIndex, maxLength);
}

void Helpers::CopyStringToByteArray(const std::string& source, std::span<uint8_t> destination, int destIndex, int length)
{
    const std::u16string units = Utf8ToUtf16(source);
    const int copyLength = std::min(std::min(static_cast<int>(units.size()), length),
                                    static_cast<int>(destination.size()) - destIndex);
    for (int i = 0; i < copyLength; i++)
        destination[destIndex + i] = static_cast<uint8_t>(units[i]);
}

int Helpers::GetWord(std::span<const uint8_t> data, int index)
{
    return data[index] | (data[index + 1] << 8);
}

uint16_t Helpers::IntelWord(uint16_t value)
{
    return static_cast<uint16_t>((value >> 8) | (value << 8));
}

double Helpers::Frac(double value)
{
    return value - std::floor(value);
}

int Helpers::StrLComp(const std::string& str1, const std::string& str2, int maxLength)
{
    const std::u16string s1 = Utf8ToUtf16(str1);
    const std::u16string s2 = Utf8ToUtf16(str2);
    int i = 0;
    while (i < maxLength) {
        const char16_t c1 = i < static_cast<int>(s1.size()) ? s1[i] : u'\0';
        const char16_t c2 = i < static_cast<int>(s2.size()) ? s2[i] : u'\0';
        if (c1 != c2)
            return static_cast<int>(c1) - static_cast<int>(c2);
        if (c1 == u'\0')
            break;
        i++;
    }
    return 0;
}

int Helpers::Mod(int a, int b)
{
    const int result = a % b;
    return (result < 0) ? result + std::abs(b) : result;
}

bool Helpers::ReadLine(std::istream& streamReader, std::string& lineText, int& lineCount)
{
    bool result;
    do {
        result = streamReader.peek() != std::char_traits<char>::eof();
        if (result)
            StreamReadLine(streamReader, lineText);
        lineCount++;
        lineText = Trim(lineText);
        if (!result)
            break;  // the C# loop spun forever here when lineText was not empty
    } while (!result && lineText != "");
    return result;
}

// ---- .NET equivalents ------------------------------------------------------

bool Helpers::StreamReadLine(std::istream& stream, std::string& line)
{
    line.clear();
    using Traits = std::char_traits<char>;
    auto c = stream.get();
    if (c == Traits::eof())
        return false;
    while (c != Traits::eof()) {
        if (c == '\n')
            return true;
        if (c == '\r') {
            if (stream.peek() == '\n')
                stream.get();
            return true;
        }
        line += static_cast<char>(c);
        c = stream.get();
    }
    stream.clear(stream.rdstate() & ~std::ios::failbit);  // a last line without a terminator is a line
    return true;
}

std::string Helpers::Trim(std::string_view s)
{
    const size_t start = WhiteStart(s);
    const size_t end = WhiteEnd(s);
    return end > start ? std::string(s.substr(start, end - start)) : std::string();
}

std::string Helpers::TrimStart(std::string_view s)
{
    return std::string(s.substr(WhiteStart(s)));
}

std::string Helpers::TrimEnd(std::string_view s)
{
    return std::string(s.substr(0, WhiteEnd(s)));
}

std::string Helpers::ToUpper(std::string_view s)
{
    std::string r(s);
    for (char& c : r)
        if (c >= 'a' && c <= 'z')
            c = static_cast<char>(c - 'a' + 'A');
    return r;
}

std::string Helpers::ToLower(std::string_view s)
{
    std::string r(s);
    for (char& c : r)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return r;
}

std::string Helpers::Substring(const std::string& s, int startIndex)
{
    if (startIndex < 0 || startIndex > static_cast<int>(s.size()))
        throw std::out_of_range("Substring: startIndex");
    return s.substr(startIndex);
}

std::string Helpers::Substring(const std::string& s, int startIndex, int length)
{
    if (startIndex < 0 || length < 0 || startIndex > static_cast<int>(s.size()) - length)
        throw std::out_of_range("Substring: startIndex/length");
    return s.substr(startIndex, length);
}

std::u16string Helpers::Utf8ToUtf16(std::string_view s)
{
    std::u16string r;
    r.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        size_t len;
        const char32_t cp = DecodeUtf8(s, i, len);
        i += len;
        if (cp >= 0x10000) {
            r += static_cast<char16_t>(0xD800 + ((cp - 0x10000) >> 10));
            r += static_cast<char16_t>(0xDC00 + ((cp - 0x10000) & 0x3FF));
        } else
            r += static_cast<char16_t>(cp);
    }
    return r;
}

std::string Helpers::Utf16ToUtf8(std::u16string_view s)
{
    std::string r;
    r.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        const char16_t c = s[i];
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
            AppendCodePoint(r, 0x10000 + ((static_cast<char32_t>(c) - 0xD800) << 10) + (s[i + 1] - 0xDC00));
            i++;
        } else if (c >= 0xD800 && c <= 0xDFFF)
            AppendCodePoint(r, 0xFFFD);
        else
            AppendCodePoint(r, static_cast<char32_t>(static_cast<uint32_t>(c)));  // a BMP character, not a surrogate
    }
    return r;
}

int Helpers::Utf16Length(std::string_view s)
{
    int n = 0;
    size_t i = 0;
    while (i < s.size()) {
        size_t len;
        n += DecodeUtf8(s, i, len) >= 0x10000 ? 2 : 1;
        i += len;
    }
    return n;
}

std::string Helpers::Utf16Substring(std::string_view s, int startIndex, int length)
{
    const std::u16string u = Utf8ToUtf16(s);
    if (startIndex < 0 || length < 0 || startIndex > static_cast<int>(u.size()) - length)
        throw std::out_of_range("Substring: startIndex/length");
    return Utf16ToUtf8(std::u16string_view(u).substr(startIndex, length));
}

std::string Helpers::SanitizeUtf8(std::string_view s)
{
    std::string r;
    r.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        size_t len;
        const char32_t cp = DecodeUtf8(s, i, len);
        if (cp == 0xFFFD && !(len == 3 && s.substr(i, 3) == "\xEF\xBF\xBD"))
            AppendCodePoint(r, 0xFFFD);
        else
            r.append(s.substr(i, len));
        i += len;
    }
    return r;
}

void Helpers::AppendChar(std::string& s, char16_t c)
{
    AppendCodePoint(s, (c >= 0xD800 && c <= 0xDFFF) ? char32_t(0xFFFD) : char32_t(c));
}

bool Helpers::TryParseInt(std::string_view s, int& result)
{
    result = 0;
    size_t i = 0, n = s.size();
    while (i < n && IsAsciiWhite(s[i])) i++;
    while (n > i && IsAsciiWhite(s[n - 1])) n--;
    bool negative = false;
    if (i < n && (s[i] == '+' || s[i] == '-')) {
        negative = s[i] == '-';
        i++;
    }
    if (i >= n)
        return false;
    int64_t value = 0;
    for (; i < n; i++) {
        if (s[i] < '0' || s[i] > '9')
            return false;
        value = value * 10 + (s[i] - '0');
        if (value > static_cast<int64_t>(std::numeric_limits<int>::max()) + 1)
            return false;
    }
    if (negative)
        value = -value;
    if (value > std::numeric_limits<int>::max() || value < std::numeric_limits<int>::min())
        return false;
    result = static_cast<int>(value);
    return true;
}

bool Helpers::TryParseHex(std::string_view s, int& result)
{
    result = 0;
    size_t i = 0, n = s.size();
    while (i < n && IsAsciiWhite(s[i])) i++;
    while (n > i && IsAsciiWhite(s[n - 1])) n--;
    if (i >= n)
        return false;
    uint32_t value = 0;
    int significant = 0;
    for (; i < n; i++) {
        const char c = s[i];
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return false;
        if (significant > 0 || d != 0)
            significant++;
        if (significant > 8)
            return false;
        value = (value << 4) | static_cast<uint32_t>(d);
    }
    result = static_cast<int>(value);
    return true;
}

std::string Helpers::FormatHex(int64_t value, int minDigits, int bits)
{
    uint64_t v = static_cast<uint64_t>(value);
    if (bits < 64)
        v &= (uint64_t(1) << bits) - 1;
    static const char digits[] = "0123456789ABCDEF";
    std::string r;
    do {
        r += digits[v & 15];
        v >>= 4;
    } while (v != 0);
    while (static_cast<int>(r.size()) < minDigits)
        r += '0';
    std::reverse(r.begin(), r.end());
    return r;
}

std::string Helpers::FormatDec(int64_t value, int minDigits)
{
    const bool negative = value < 0;
    uint64_t v = negative ? uint64_t(0) - static_cast<uint64_t>(value) : static_cast<uint64_t>(value);
    std::string r;
    do {
        r += static_cast<char>('0' + v % 10);
        v /= 10;
    } while (v != 0);
    while (static_cast<int>(r.size()) < minDigits)
        r += '0';
    if (negative)
        r += '-';
    std::reverse(r.begin(), r.end());
    return r;
}

} // namespace vt
