// libvt: private helpers for the module converters (PT12VTM ... ZXModule,
// ModuleLoader). Not installed; included from src/ only.
//
// The C# converters indexed byte[] arrays directly; a malformed file made
// them throw IndexOutOfRangeException (or ArgumentException from
// BitConverter). Here every read of module bytes goes through Byte()/Word(),
// which throw std::out_of_range instead of reading out of bounds;
// ModuleLoader catches it and fails the load.
//
// Strings: the C# converters built .NET strings (UTF-16) from the module's
// bytes, either one char per byte (CopyCharsToString: Latin-1) or with
// Encoding.ASCII (bytes > 0x7F become '?'), and trimmed them with
// String.TrimEnd. The helpers below do the same on std::u16string and then
// convert to UTF-8, which is what the .vt2 writer (StreamWriter, UTF-8)
// produced from the C# string.
#pragma once

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace vt::moduledata {

[[noreturn]] inline void ThrowOutOfRange()
{
    throw std::out_of_range("module data index out of range");
}

// data[index], as C# would: throws if index is out of the array.
inline uint8_t Byte(const std::vector<uint8_t>& data, int64_t index)
{
    if (index < 0 || index >= static_cast<int64_t>(data.size()))
        ThrowOutOfRange();
    return data[static_cast<size_t>(index)];
}

inline void SetByte(std::vector<uint8_t>& data, int64_t index, uint8_t value)
{
    if (index < 0 || index >= static_cast<int64_t>(data.size()))
        ThrowOutOfRange();
    data[static_cast<size_t>(index)] = value;
}

// BitConverter.ToUInt16(data, index) (little-endian).
inline uint16_t Word(const std::vector<uint8_t>& data, int64_t index)
{
    if (index < 0 || index + 1 >= static_cast<int64_t>(data.size()))
        ThrowOutOfRange();
    const size_t i = static_cast<size_t>(index);
    return static_cast<uint16_t>(data[i] | (data[i + 1] << 8));
}

// BitConverter.ToInt16(data, index).
inline int16_t SWord(const std::vector<uint8_t>& data, int64_t index)
{
    return static_cast<int16_t>(Word(data, index));
}

inline void SetWord(std::vector<uint8_t>& data, int64_t index, uint16_t value)
{
    if (index < 0 || index + 1 >= static_cast<int64_t>(data.size()))
        ThrowOutOfRange();
    const size_t i = static_cast<size_t>(index);
    data[i] = static_cast<uint8_t>(value);
    data[i + 1] = static_cast<uint8_t>(value >> 8);
}

// A read of a little-endian word when the bytes may be missing (header
// fields of a struct cast from a short array): missing bytes read as 0.
inline uint8_t ByteOr0(const std::vector<uint8_t>& data, size_t index)
{
    return index < data.size() ? data[index] : 0;
}

inline uint16_t WordOr0(const std::vector<uint8_t>& data, size_t index)
{
    return static_cast<uint16_t>(ByteOr0(data, index) | (ByteOr0(data, index + 1) << 8));
}

// C# int << n masks the count to 5 bits.
inline int32_t CsShl(int32_t value, int32_t count)
{
    return static_cast<int32_t>(static_cast<uint32_t>(value) << (count & 31));
}

// C# int >> n (arithmetic), count masked to 5 bits.
inline int32_t CsShr(int32_t value, int32_t count)
{
    return value >> (count & 31);
}

// C# integer division / remainder: throws on a zero divisor
// (DivideByZeroException) instead of being undefined.
inline int32_t CsDiv(int32_t a, int32_t b)
{
    if (b == 0)
        throw std::domain_error("division by zero in module data");
    return a / b;
}

inline int32_t CsMod(int32_t a, int32_t b)
{
    if (b == 0)
        throw std::domain_error("division by zero in module data");
    return a % b;
}

// Helpers.CopyCharsToString(byte[], index, length): one char per byte
// (Latin-1); Skip/Take, so it stops quietly at the end of the array.
inline std::u16string CharsFromBytes(const std::vector<uint8_t>& data, int64_t index, int length)
{
    std::u16string result;
    if (index < 0)
        index = 0;  // Skip(n) with n < 0 skips nothing
    for (int64_t i = index; i < index + length; i++) {
        if (i >= static_cast<int64_t>(data.size()))
            break;
        result += static_cast<char16_t>(data[static_cast<size_t>(i)]);
    }
    return result;
}

// Encoding.ASCII.GetString(byte[], index, count): bytes > 0x7F become '?';
// throws if the range is outside the array.
inline std::u16string AsciiFromBytes(const std::vector<uint8_t>& data, int64_t index, int count)
{
    if (index < 0 || count < 0 || index + count > static_cast<int64_t>(data.size()))
        ThrowOutOfRange();
    std::u16string result;
    for (int64_t i = index; i < index + count; i++) {
        uint8_t b = data[static_cast<size_t>(i)];
        result += static_cast<char16_t>(b < 0x80 ? b : '?');
    }
    return result;
}

inline std::u16string AsciiFromBytes(const uint8_t* bytes, size_t count)
{
    std::u16string result;
    for (size_t i = 0; i < count; i++)
        result += static_cast<char16_t>(bytes[i] < 0x80 ? bytes[i] : '?');
    return result;
}

// CopyCharsToString over a fixed array of a struct (one char per byte).
inline std::u16string CharsFromArray(const uint8_t* bytes, size_t count)
{
    std::u16string result;
    for (size_t i = 0; i < count; i++)
        result += static_cast<char16_t>(bytes[i]);
    return result;
}

inline std::u16string AsciiToU16(const char* s)
{
    std::u16string result;
    for (; *s; s++)
        result += static_cast<char16_t>(static_cast<unsigned char>(*s));
    return result;
}

// char.IsWhiteSpace for a UTF-16 code unit.
inline bool IsNetWhiteSpace(char16_t c)
{
    return (c >= 0x09 && c <= 0x0D) || c == 0x20 || c == 0x85 || c == 0xA0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F ||
           c == 0x205F || c == 0x3000;
}

// String.TrimEnd()
inline std::u16string TrimEnd(std::u16string s)
{
    size_t n = s.size();
    while (n > 0 && IsNetWhiteSpace(s[n - 1]))
        n--;
    s.resize(n);
    return s;
}

// String.Trim()
inline std::u16string Trim(const std::u16string& s)
{
    size_t b = 0;
    while (b < s.size() && IsNetWhiteSpace(s[b]))
        b++;
    return TrimEnd(s.substr(b));
}

// UTF-16 -> UTF-8 (lone surrogates become U+FFFD, as .NET's UTF-8 encoder does).
inline std::string ToUtf8(const std::u16string& s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        uint32_t cp = s[i];
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (s[i + 1] - 0xDC00);
            i++;
        } else if (cp >= 0xD800 && cp <= 0xDFFF) {
            cp = 0xFFFD;
        }
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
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
    return out;
}

// Decodes one UTF-8 sequence starting at s[i] the way .NET's decoder does
// (an ill-formed sequence yields one U+FFFD for its maximal subpart).
// Advances i past what was consumed.
inline uint32_t DecodeUtf8(const uint8_t* s, size_t n, size_t& i)
{
    const uint8_t b0 = s[i];
    if (b0 < 0x80) {
        i++;
        return b0;
    }
    int need;
    uint32_t cp;
    uint8_t lo = 0x80, hi = 0xBF;
    if (b0 >= 0xC2 && b0 <= 0xDF) {
        need = 1;
        cp = b0 & 0x1F;
    } else if (b0 >= 0xE0 && b0 <= 0xEF) {
        need = 2;
        cp = b0 & 0x0F;
        if (b0 == 0xE0)
            lo = 0xA0;
        else if (b0 == 0xED)
            hi = 0x9F;
    } else if (b0 >= 0xF0 && b0 <= 0xF4) {
        need = 3;
        cp = b0 & 0x07;
        if (b0 == 0xF0)
            lo = 0x90;
        else if (b0 == 0xF4)
            hi = 0x8F;
    } else {
        i++;
        return 0xFFFD;
    }
    i++;
    for (int k = 0; k < need; k++) {
        if (i >= n)
            return 0xFFFD;
        const uint8_t b = s[i];
        if (b < lo || b > hi)
            return 0xFFFD;
        lo = 0x80;
        hi = 0xBF;
        cp = (cp << 6) | (b & 0x3F);
        i++;
    }
    return cp;
}

// UTF-8 -> UTF-16 (what the C# string held).
inline std::u16string FromUtf8(const std::string& s)
{
    std::u16string out;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(s.data());
    size_t i = 0;
    while (i < s.size()) {
        uint32_t cp = DecodeUtf8(p, s.size(), i);
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out += static_cast<char16_t>(0xD800 + (cp >> 10));
            out += static_cast<char16_t>(0xDC00 + (cp & 0x3FF));
        } else {
            out += static_cast<char16_t>(cp);
        }
    }
    return out;
}

} // namespace vt::moduledata
