// libvt: small helpers shared by the port, and the port of LibVT/Helpers.cs.
//
// Strings are UTF-8 std::string throughout libvt. Where the C# code relied
// on .NET string semantics (UTF-16 lengths, Trim's whitespace set,
// int.TryParse, "X2"-style formatting, Substring throwing on a bad range),
// the helpers below reproduce them so ported code produces the same bytes.
//
// Dropped from Helpers.cs (C# marshalling only; ported code uses explicit
// little-endian reads/writes instead): ReadBytes, WriteBytes, CastToStruct,
// CastToArray, ToByteArray, the struct Move<T>(T, ref T, int) /
// Move<T>(T, byte[], int) overloads and FillChar<T>(T[,], ...).
#pragma once

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <iosfwd>
#include <iterator>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

namespace vt {

// .NET's Math.Round(double): to the nearest, halves to even. std::nearbyint
// does the same in the default rounding mode, which nothing here changes.
inline double RoundHalfEven(double value) { return std::nearbyint(value); }
inline float RoundHalfEven(float value) { return std::nearbyint(value); }

struct PatternTriple;  // vt/VTModule.h

class Helpers {
public:
    // ---- Port of Helpers.cs ------------------------------------------------

    // FillChar(array, count, value): the first `count` elements (clamped).
    template <class C, class T>
    static void FillChar(C& array, int fillCount, const T& fillValue)
    {
        const int size = static_cast<int>(std::size(array));
        for (int i = 0; i < fillCount && i < size; i++)
            array[i] = static_cast<std::ranges::range_value_t<C>>(fillValue);
    }

    template <class C, class T>
    static void FillChar(C& array, int fillOffset, int fillCount, const T& fillValue)
    {
        const int size = static_cast<int>(std::size(array));
        for (int i = fillOffset; i < fillOffset + fillCount && i < size; i++)
            array[i] = static_cast<std::ranges::range_value_t<C>>(fillValue);
    }

    // Array.Copy(source, dest, count) between arrays of the same element type.
    template <std::ranges::random_access_range S, std::ranges::random_access_range D>
        requires std::same_as<std::ranges::range_value_t<S>, std::ranges::range_value_t<D>>
    static void Move(const S& sourceArray, D& destArray, int copyCount)
    {
        Move(sourceArray, 0, destArray, 0, copyCount);
    }

    // Array.Copy(source, sourceIndex, dest, destIndex, count). Throws
    // std::out_of_range where Array.Copy threw.
    template <std::ranges::random_access_range S, std::ranges::random_access_range D>
        requires std::same_as<std::ranges::range_value_t<S>, std::ranges::range_value_t<D>>
    static void Move(const S& sourceArray, int sourceIndex, D& destArray, int destIndex, int copyCount)
    {
        if (sourceIndex < 0 || destIndex < 0 || copyCount < 0 ||
            sourceIndex + copyCount > static_cast<int>(std::size(sourceArray)) ||
            destIndex + copyCount > static_cast<int>(std::size(destArray)))
            throw std::out_of_range("Helpers::Move: range outside the array");
        // Array.Copy copes with overlap (same array) like memmove.
        if (static_cast<const void*>(std::data(sourceArray)) == static_cast<const void*>(std::data(destArray)) &&
            sourceIndex < destIndex) {
            for (int i = copyCount - 1; i >= 0; i--)
                destArray[destIndex + i] = sourceArray[sourceIndex + i];
        } else {
            for (int i = 0; i < copyCount; i++)
                destArray[destIndex + i] = sourceArray[sourceIndex + i];
        }
    }

    // Buffer.BlockCopy from bytes into a ushort array: copyCount is in BYTES,
    // destIndex in ushorts; little-endian, as on the PCs the C# ran on.
    static void Move(std::span<const uint8_t> source, int sourceIndex, std::span<uint16_t> dest, int destIndex, int copyCount);
    static void Move(std::span<const uint8_t> source, int sourceIndex, std::span<uint16_t> dest, int copyCount);
    static void Move(const PatternTriple& source, std::span<uint16_t> dest, int destIndex);

    // Encoding.ASCII.GetString: bytes >= 0x80 become '?'. Throws
    // std::out_of_range on a bad range, as C# did.
    static std::string CopyBytesToString(std::span<const uint8_t> source, int sourceIndex, int length);
    // new string(bytes.Skip(i).Take(n).Select(b => (char)b)): each byte is a
    // Latin-1 character, so the result is UTF-8 (0x80..0xFF take 2 bytes),
    // exactly what the C# StreamWriter wrote for these strings. Out-of-range
    // counts are clamped (Skip/Take).
    static std::string CopyCharsToString(std::span<const uint8_t> source, int sourceIndex, int length);

    // C#: destination[i] = (byte)source[i] over UTF-16 code units. `source`
    // is UTF-8; it is decoded to UTF-16 first and each unit's low byte is
    // stored. Lengths and indices count UTF-16 units.
    static void CopyStringToByteArray(const std::string& source, int sourceIndex, std::span<uint8_t> destination, int destIndex, int length);
    static void CopyStringToByteArray(const std::string& source, std::span<uint8_t> destination, int destIndex);
    static void CopyStringToByteArray(const std::string& source, std::span<uint8_t> destination, int destIndex, int length);

    static int GetWord(std::span<const uint8_t> data, int index = 0);
    static uint16_t IntelWord(uint16_t value);
    static double Frac(double value);
    // Compares up to maxLength UTF-16 units; returns the difference of the
    // first differing units (C# char subtraction), 0 if equal.
    static int StrLComp(const std::string& str1, const std::string& str2, int maxLength);
    static int Mod(int a, int b);
    // Port of Helpers.ReadLine. The C# loop never ended once the stream was
    // at its end with a non-empty lineText; here it returns false instead.
    static bool ReadLine(std::istream& streamReader, std::string& lineText, int& lineCount);

    // ---- .NET equivalents the port needs (named after the .NET member) ----

    // StreamReader.ReadLine: a line ends at "\n", "\r" or "\r\n"; false at
    // the end of the stream. Bytes are passed through (no decoding).
    static bool StreamReadLine(std::istream& stream, std::string& line);

    // string.Trim/TrimStart/TrimEnd(): strips char.IsWhiteSpace characters
    // (ASCII and the Unicode spaces, decoded from UTF-8).
    static std::string Trim(std::string_view s);
    static std::string TrimStart(std::string_view s);
    static std::string TrimEnd(std::string_view s);
    // string.ToUpper()/ToLower(), ASCII letters only.
    static std::string ToUpper(std::string_view s);
    static std::string ToLower(std::string_view s);

    // String.Substring that throws std::out_of_range where .NET threw.
    // Byte indices (identical to UTF-16 indices for ASCII text).
    static std::string Substring(const std::string& s, int startIndex);
    static std::string Substring(const std::string& s, int startIndex, int length);

    // UTF-16 view of a UTF-8 string, for code that used string.Length or
    // Substring on text that may hold non-ASCII characters.
    static std::u16string Utf8ToUtf16(std::string_view s);  // invalid bytes -> U+FFFD, as .NET decodes
    static std::string Utf16ToUtf8(std::u16string_view s);  // lone surrogates -> U+FFFD, as .NET encodes
    static int Utf16Length(std::string_view s);
    static std::string Utf16Substring(std::string_view s, int startIndex, int length);
    // Replaces invalid UTF-8 the way StreamReader's UTF-8 decoder does.
    static std::string SanitizeUtf8(std::string_view s);
    // Appends one UTF-16 code unit (a C# char) as UTF-8.
    static void AppendChar(std::string& s, char16_t c);

    // int.TryParse(s) (NumberStyles.Integer, invariant): optional leading /
    // trailing white space, optional sign, decimal digits, no overflow.
    // `result` is 0 on failure, as the C# out parameter was.
    static bool TryParseInt(std::string_view s, int& result);
    // int.TryParse(s, NumberStyles.HexNumber, ...): white space, hex digits,
    // at most 8 significant digits, read as a two's complement int.
    static bool TryParseHex(std::string_view s, int& result);

    // C# number formatting. FormatHex(v, n) == v.ToString("Xn") for an int
    // (negative values print as 32-bit two's complement, as .NET does);
    // for byte/sbyte/short pass `bits` = 8/16 to get .NET's narrower form.
    static std::string FormatHex(int64_t value, int minDigits = 0, int bits = 32);
    // FormatDec(v, n) == v.ToString("Dn") == v.ToString("00..0") for ints.
    static std::string FormatDec(int64_t value, int minDigits = 0);
};

} // namespace vt
