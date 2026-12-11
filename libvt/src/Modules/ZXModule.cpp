// libvt: ZX module detection, TurboSound containers and AY files
// (port of LibVT/Modules/ZXModule.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2025 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).

#include "vt/ZXModule.h"

#include "Modules/ModuleData.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace vt {

using namespace moduledata;

namespace {

std::array<uint8_t, 4> AsciiBytes4(const std::string& s)
{
    std::array<uint8_t, 4> r{};
    for (size_t i = 0; i < 4 && i < s.size(); i++)
        r[i] = static_cast<unsigned char>(s[i]) < 0x80 ? static_cast<uint8_t>(s[i]) : '?';
    return r;
}

uint16_t LeWord(const uint8_t* p)
{
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

void PutLeWord(uint8_t* p, uint16_t v)
{
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
}

// Helpers.IntelWord: swaps the bytes of a word.
uint16_t IntelWord(uint16_t value)
{
    return static_cast<uint16_t>((value >> 8) | (value << 8));
}

// Path.GetExtension(fileName).ToLower()
std::string LowerExtension(const std::string& fileName)
{
    const size_t sep = fileName.find_last_of("/\\:");
    const size_t dot = fileName.rfind('.');
    if (dot == std::string::npos || (sep != std::string::npos && dot < sep) || dot + 1 == fileName.size())
        return "";
    std::string ext = fileName.substr(dot);
    for (char& c : ext)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return ext;
}

// The FileStream + BinaryReader the C# used, over the whole file read into
// memory. Reads past the end behave as .NET's: Read/ReadBytes return fewer
// bytes, ReadByte/ReadUInt16/ReadChar throw (EndOfStreamException).
class FileReader {
public:
    explicit FileReader(const std::string& fileName)
    {
        const std::filesystem::path path(std::u8string(fileName.begin(), fileName.end()));
        std::ifstream f(path, std::ios::binary);
        if (!f)
            throw std::runtime_error("cannot open file: " + fileName);
        _bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }

    int64_t Length() const { return static_cast<int64_t>(_bytes.size()); }
    int64_t Position() const { return _pos; }

    void Seek(int64_t position)
    {
        if (position < 0)
            throw std::runtime_error("seek before the beginning of the file");
        _pos = position;
    }

    // BinaryReader.Read(buffer, index, count)
    int Read(std::vector<uint8_t>& buffer, int index, int count)
    {
        int n = 0;
        while (n < count && _pos < Length() && index + n < static_cast<int>(buffer.size()))
            buffer[index + n++] = _bytes[static_cast<size_t>(_pos++)];
        return n;
    }

    // BinaryReader.ReadBytes(count)
    std::vector<uint8_t> ReadBytes(int count)
    {
        std::vector<uint8_t> r;
        while (static_cast<int>(r.size()) < count && _pos < Length())
            r.push_back(_bytes[static_cast<size_t>(_pos++)]);
        return r;
    }

    uint8_t ReadByte()
    {
        if (_pos >= Length())
            throw std::out_of_range("end of stream");
        return _bytes[static_cast<size_t>(_pos++)];
    }

    uint16_t ReadUInt16()
    {
        const uint8_t lo = ReadByte();
        const uint8_t hi = ReadByte();
        return static_cast<uint16_t>(lo | (hi << 8));
    }

    // BinaryReader.ReadChar() with the default (UTF-8) encoding; returns the
    // UTF-16 code units of one character.
    std::u16string ReadChar()
    {
        if (_pos >= Length())
            throw std::out_of_range("end of stream");
        size_t i = static_cast<size_t>(_pos);
        uint32_t cp = DecodeUtf8(_bytes.data(), _bytes.size(), i);
        _pos = static_cast<int64_t>(i);
        std::u16string r;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            r += static_cast<char16_t>(0xD800 + (cp >> 10));
            r += static_cast<char16_t>(0xDC00 + (cp & 0x3FF));
        } else {
            r += static_cast<char16_t>(cp);
        }
        return r;
    }

    // do { ch = ReadChar(); if (ch != '\0') s += ch; } while (ch != '\0');
    std::u16string ReadZString()
    {
        std::u16string s;
        for (;;) {
            const std::u16string ch = ReadChar();
            if (ch.size() == 1 && ch[0] == u'\0')
                break;
            s += ch;
        }
        return s;
    }

    const std::vector<uint8_t>& Bytes() const { return _bytes; }

private:
    std::vector<uint8_t> _bytes;
    int64_t _pos = 0;
};

} // namespace

TSData2::TSData2(const std::string& type1, const std::string& type2, const std::string& tsid)
    : Type1(AsciiBytes4(type1)), Size1(0), Type2(AsciiBytes4(type2)), Size2(0), TSID(AsciiBytes4(tsid))
{
}

TSData2 TSData2::FromBytes(const uint8_t* b)
{
    TSData2 r;
    std::copy(b, b + 4, r.Type1.begin());
    r.Size1 = LeWord(b + 4);
    std::copy(b + 6, b + 10, r.Type2.begin());
    r.Size2 = LeWord(b + 10);
    std::copy(b + 12, b + 16, r.TSID.begin());
    return r;
}

std::array<uint8_t, TSData2::Size> TSData2::ToBytes() const
{
    std::array<uint8_t, Size> b{};
    std::copy(Type1.begin(), Type1.end(), b.begin());
    PutLeWord(b.data() + 4, Size1);
    std::copy(Type2.begin(), Type2.end(), b.begin() + 6);
    PutLeWord(b.data() + 10, Size2);
    std::copy(TSID.begin(), TSID.end(), b.begin() + 12);
    return b;
}

TSData3::TSData3(const std::string& type1, const std::string& type2, const std::string& type3,
                 const std::string& tsid)
    : Type0(AsciiBytes4(type1)), Size0(0), Type1(AsciiBytes4(type2)), Size1(0), Type2(AsciiBytes4(type3)),
      Size2(0), TSID(AsciiBytes4(tsid))
{
}

TSData3 TSData3::FromBytes(const uint8_t* b)
{
    TSData3 r;
    std::copy(b, b + 4, r.Type0.begin());
    r.Size0 = LeWord(b + 4);
    std::copy(b + 6, b + 10, r.Type1.begin());
    r.Size1 = LeWord(b + 10);
    std::copy(b + 12, b + 16, r.Type2.begin());
    r.Size2 = LeWord(b + 16);
    std::copy(b + 18, b + 22, r.TSID.begin());
    return r;
}

std::array<uint8_t, TSData3::Size> TSData3::ToBytes() const
{
    std::array<uint8_t, Size> b{};
    std::copy(Type0.begin(), Type0.end(), b.begin());
    PutLeWord(b.data() + 4, Size0);
    std::copy(Type1.begin(), Type1.end(), b.begin() + 6);
    PutLeWord(b.data() + 10, Size1);
    std::copy(Type2.begin(), Type2.end(), b.begin() + 12);
    PutLeWord(b.data() + 16, Size2);
    std::copy(TSID.begin(), TSID.end(), b.begin() + 18);
    return b;
}

AYFileHeader AYFileHeader::FromBytes(const uint8_t* b)
{
    AYFileHeader r;
    r.FileID = static_cast<uint32_t>(b[0] | (b[1] << 8) | (b[2] << 16)) | (static_cast<uint32_t>(b[3]) << 24);
    r.TypeID = static_cast<uint32_t>(b[4] | (b[5] << 8) | (b[6] << 16)) | (static_cast<uint32_t>(b[7]) << 24);
    r.FileVersion = b[8];
    r.PlayerVersion = b[9];
    r.PSpecialPlayer = static_cast<int16_t>(LeWord(b + 10));
    r.PAuthor = static_cast<int16_t>(LeWord(b + 12));
    r.PMisc = static_cast<int16_t>(LeWord(b + 14));
    r.NumOfSongs = b[16];
    r.FirstSong = b[17];
    r.PSongsStructure = static_cast<int16_t>(LeWord(b + 18));
    return r;
}

void ZXModule::Prepare(std::vector<uint8_t>& data, ModuleType& moduleType, int length)
{
    int i, j, k, i1, i2;

    switch (moduleType) {
    case ModuleType::FLSFile: {
        // Extract FLS pointers directly from the data
        const int ornamentsPointer = Word(data, 2);
        const int samplesPointer = Word(data, 4);

        i = ornamentsPointer - 16;

        if (i >= 0) {
            do {
                i2 = samplesPointer + 2 - i;

                if (i2 >= 8 && i2 < length) {
                    i1 = Word(data, i2) - i;

                    if (i1 >= 8 && i1 < length) {
                        i2 = Word(data, i2 - 4) - i;

                        if (i2 >= 6 && i2 < length) {
                            if (i1 - i2 == 0x20) {
                                const int patternOffset = 6;  // FLS_PatternsPointers[1]
                                const int patternB = Word(data, patternOffset + 2) - i;
                                if (patternB > 21 && patternB < length) {
                                    const int patternA = Word(data, patternOffset + 0) - i;
                                    if (patternA > 20 && patternA < length) {
                                        if (Byte(data, patternA - 1) == 0) {
                                            i1 = patternA;
                                            while (i1 < length && Byte(data, i1) != 255) {
                                                while (i1 < length) {
                                                    const uint8_t val = Byte(data, i1);

                                                    if (val <= 0x5F || val == 0x80 || val == 0x81) {
                                                        i1++;
                                                        break;
                                                    } else if (val >= 0x82 && val <= 0x8E) {
                                                        i1++;
                                                    }

                                                    i1++;
                                                }
                                            }

                                            if (i1 + 1 == patternB)
                                                break;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                i--;
            } while (i >= 0);
        }

        if (i < 0) {
            moduleType = ModuleType::Unknown;
        } else {
            // Adjust all pointer values
            i1 = Word(data, 4) - i;      // FLS_SamplesPointer
            i2 = Word(data, 0) - i + 2;  // FLS_PositionsPointer + 2

            int ptrOffset = 0;
            const int dataLength = static_cast<int>(data.size());

            while (ptrOffset + 1 < dataLength && ptrOffset != i1) {
                SetWord(data, ptrOffset, static_cast<uint16_t>(Word(data, ptrOffset) - static_cast<uint16_t>(i)));
                ptrOffset += 2;
            }

            ptrOffset += 2;

            while (ptrOffset + 1 < dataLength && ptrOffset != i2) {
                SetWord(data, ptrOffset, static_cast<uint16_t>(Word(data, ptrOffset) - static_cast<uint16_t>(i)));
                ptrOffset += 4;
            }
        }
        break;
    }

    case ModuleType::SQTFile: {
        // Helpers.CastToStruct<SQT>(data)
        const int samplesPointer = WordOr0(data, 2);
        const int patternsPointer = WordOr0(data, 6);
        const int positionsPointer = WordOr0(data, 8);

        i = samplesPointer - 10;
        j = 0;
        k = positionsPointer - i;

        while (Byte(data, k) != 0) {
            j = std::max(j, Byte(data, k) & 0x7F);
            k += 2;
            j = std::max(j, Byte(data, k) & 0x7F);
            k += 2;
            j = std::max(j, Byte(data, k) & 0x7F);
            k += 3;
        }

        int patchOffset = 2;
        const int iterations = (patternsPointer - i + (j << 1)) / 2;

        for (k = 1; k <= iterations; k++) {
            SetWord(data, patchOffset, static_cast<uint16_t>(Word(data, patchOffset) - static_cast<uint16_t>(i)));
            patchOffset += 2;
        }

        break;
    }

    default:
        break;
    }
}

ModuleType ZXModule::GetTSType(const std::array<uint8_t, 4>& tsData)
{
    const uint32_t tsInt = static_cast<uint32_t>(tsData[0] | (tsData[1] << 8) | (tsData[2] << 16)) |
                           (static_cast<uint32_t>(tsData[3]) << 24);

    switch (tsInt) {
    case 0x21435453:
        return ModuleType::STCFile;
    case 0x21435341:
        return ModuleType::ASCFile;
    case 0x21505453:
        return ModuleType::STPFile;
    case 0x21435350:
        return ModuleType::PSCFile;
    case 0x21534C46:
        return ModuleType::FLSFile;
    case 0x21435446:
        return ModuleType::FTCFile;
    case 0x21315450:
        return ModuleType::PT1File;
    case 0x21325450:
        return ModuleType::PT2File;
    case 0x21335450:
        return ModuleType::PT3File;
    case 0x21545153:
        return ModuleType::SQTFile;
    case 0x21525447:
        return ModuleType::GTRFile;
    case 0x214D5350:
        return ModuleType::PSMFile;
    default:
        break;
    }

    return ModuleType::Unknown;
}

ModuleType ZXModule::LoadAndDetect(const std::string& fileName, int& length, ModuleType& fileType1,
                                   ModuleType& fileType2, int& tsSize1, int& tsSize2, uint16_t& zxAddr, int& tm,
                                   uint8_t& andSix, std::string& authorName, std::string& songName,
                                   std::vector<uint8_t>& data)
{
    length = 0;
    fileType1 = ModuleType::Unknown;
    fileType2 = ModuleType::Unknown;
    tsSize1 = 0;
    tsSize2 = 0;
    zxAddr = 0;
    tm = 0;
    andSix = 0;
    authorName = "";
    songName = "";
    data.clear();

    ModuleType result = ModuleType::Unknown;

    const std::string ext = LowerExtension(fileName);

    if (ext == ".stc")
        result = ModuleType::STCFile;
    else if (ext == ".asc")
        result = ModuleType::ASCFile;
    else if (ext == ".stp")
        result = ModuleType::STPFile;
    else if (ext == ".psc")
        result = ModuleType::PSCFile;
    else if (ext == ".fls")
        result = ModuleType::FLSFile;
    else if (ext == ".ftc")
        result = ModuleType::FTCFile;
    else if (ext == ".pt1")
        result = ModuleType::PT1File;
    else if (ext == ".pt2")
        result = ModuleType::PT2File;
    else if (ext == ".pt3")
        result = ModuleType::PT3File;
    else if (ext == ".sqt")
        result = ModuleType::SQTFile;
    else if (ext == ".fxm" || ext == ".ay")
        result = ModuleType::FXMFile;
    else if (ext == ".gtr")
        result = ModuleType::GTRFile;
    else if (ext == ".psm")
        result = ModuleType::PSMFile;

    FileReader reader(fileName);
    const std::vector<uint8_t>& file = reader.Bytes();

    int len = 65536;

    if (result != ModuleType::FXMFile) {
        if (TSData2::Size >= reader.Length())
            return ModuleType::Unknown;

        const TSData2 tsData2 = TSData2::FromBytes(file.data() + file.size() - TSData2::Size);
        const std::u16string tsid = AsciiFromBytes(tsData2.TSID.data(), 4);

        if (tsid == u"02TS") {
            result = GetTSType(tsData2.Type1);

            if (result == ModuleType::Unknown)
                return ModuleType::Unknown;

            len = tsData2.Size1;
            fileType1 = GetTSType(tsData2.Type2);
            tsSize1 = tsData2.Size2;
            tsSize2 = 0;
        } else if (tsid == u"03TS") {
            if (TSData3::Size >= reader.Length())
                return ModuleType::Unknown;

            const TSData3 tsData3 = TSData3::FromBytes(file.data() + file.size() - TSData3::Size);

            result = GetTSType(tsData3.Type0);

            if (result == ModuleType::Unknown)
                return ModuleType::Unknown;

            len = tsData3.Size0;
            fileType1 = GetTSType(tsData3.Type1);
            tsSize1 = tsData3.Size1;
            fileType2 = GetTSType(tsData3.Type2);
            tsSize2 = tsData3.Size2;
        }

        reader.Seek(0);
        data.assign(65536, 0);
        length = reader.Read(data, 0, len);
    } else if (ext == ".fxm") {
        tm = 0;
        andSix = 31;
        songName = "";
        authorName = "";

        reader.Seek(4);
        const std::vector<uint8_t> zxAddrBytes = reader.ReadBytes(2);

        if (zxAddrBytes.size() != 2)
            return ModuleType::Unknown;

        zxAddr = LeWord(zxAddrBytes.data());
        len = 65536 - zxAddr;
        data.assign(65536, 0);
        length = reader.Read(data, zxAddr, len);
    } else {
        result = ModuleType::Unknown;

        // Helpers.CastToStruct<AYFileHeader> of ReadBytes(20); a shorter
        // file reads as zeros here (C# read past the array).
        std::vector<uint8_t> ayHeaderBytes = reader.ReadBytes(AYFileHeader::Size);
        ayHeaderBytes.resize(AYFileHeader::Size, 0);

        const AYFileHeader ayFileHeader = AYFileHeader::FromBytes(ayHeaderBytes.data());

        if (ayFileHeader.FileID != 0x5941585A)
            return ModuleType::Unknown;

        if (ayFileHeader.TypeID != 0x44414D41)
            return ModuleType::Unknown;

        reader.Seek(IntelWord(static_cast<uint16_t>(ayFileHeader.PAuthor)) + 12);

        std::u16string author = Trim(reader.ReadZString());

        if (author.size() > 32)
            author = author.substr(0, 32);

        authorName = ToUtf8(author);

        reader.Seek(IntelWord(static_cast<uint16_t>(ayFileHeader.PSongsStructure)) + 18);

        const std::vector<uint8_t> songStructureBytes = reader.ReadBytes(4);
        if (songStructureBytes.size() < 4)
            throw std::out_of_range("AY song structure past the end of the file");

        SongStructure songStructure;
        songStructure.PSongName = static_cast<int16_t>(LeWord(songStructureBytes.data()));
        songStructure.PSongData = static_cast<int16_t>(LeWord(songStructureBytes.data() + 2));

        const int curPos = static_cast<int>(reader.Position());
        reader.Seek(IntelWord(static_cast<uint16_t>(songStructure.PSongName)) + curPos - 4);

        // C#: read into a local that is never assigned to songName.
        std::u16string songNameLocal = Trim(reader.ReadZString());

        if (songNameLocal.size() > 32)
            songNameLocal = songNameLocal.substr(0, 32);

        const int offset = IntelWord(static_cast<uint16_t>(songStructure.PSongData)) + curPos - 2;

        reader.Seek(offset);
        zxAddr = IntelWord(reader.ReadUInt16());

        andSix = reader.ReadByte();
        const uint8_t byt = reader.ReadByte();
        const uint16_t wrd = reader.ReadUInt16();

        tm = IntelWord(static_cast<uint16_t>(byt * wrd));

        reader.Seek(offset + 14);

        len = 65536 - zxAddr;
        data.assign(65536, 0);

        length = reader.Read(data, zxAddr, len);

        result = ModuleType::FXMFile;
    }

    Prepare(data, result, length);

    return result;
}

} // namespace vt
