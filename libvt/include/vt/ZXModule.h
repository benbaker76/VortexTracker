// libvt: ZX module detection, TurboSound containers and AY files
// (port of LibVT/Modules/ZXModule.cs).
#pragma once

#include "vt/Constants.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace vt {

// The trailer of a two-module TurboSound file (16 bytes, little-endian).
struct TSData2 {
    static constexpr int Size = 16;

    std::array<uint8_t, 4> Type1{};
    uint16_t Size1 = 0;
    std::array<uint8_t, 4> Type2{};
    uint16_t Size2 = 0;
    std::array<uint8_t, 4> TSID{};

    TSData2() = default;
    TSData2(const std::string& type1, const std::string& type2, const std::string& tsid);

    static TSData2 FromBytes(const uint8_t* bytes);  // Size bytes
    std::array<uint8_t, Size> ToBytes() const;
};

// The trailer of a three-module TurboSound file (22 bytes, little-endian).
struct TSData3 {
    static constexpr int Size = 22;

    std::array<uint8_t, 4> Type0{};
    uint16_t Size0 = 0;
    std::array<uint8_t, 4> Type1{};
    uint16_t Size1 = 0;
    std::array<uint8_t, 4> Type2{};
    uint16_t Size2 = 0;
    std::array<uint8_t, 4> TSID{};

    TSData3() = default;
    TSData3(const std::string& type1, const std::string& type2, const std::string& type3, const std::string& tsid);

    static TSData3 FromBytes(const uint8_t* bytes);  // Size bytes
    std::array<uint8_t, Size> ToBytes() const;
};

struct SongStructure {
    int16_t PSongName = 0;
    int16_t PSongData = 0;
};

// AY-file header (20 bytes).
struct AYFileHeader {
    static constexpr int Size = 20;

    uint32_t FileID = 0;
    uint32_t TypeID = 0;
    uint8_t FileVersion = 0;
    uint8_t PlayerVersion = 0;
    int16_t PSpecialPlayer = 0;
    int16_t PAuthor = 0;
    int16_t PMisc = 0;
    uint8_t NumOfSongs = 0;
    uint8_t FirstSong = 0;
    int16_t PSongsStructure = 0;

    static AYFileHeader FromBytes(const uint8_t* bytes);  // Size bytes
};

class ZXModule {
public:
    // Relocates FLS and SQT modules (their pointers are absolute ZX
    // addresses) in place; sets moduleType to Unknown if an FLS module's
    // base cannot be found. Throws std::out_of_range where the C# threw.
    static void Prepare(std::vector<uint8_t>& data, ModuleType& moduleType, int length);

    // The module type of a TurboSound trailer's 4-byte type id.
    static ModuleType GetTSType(const std::array<uint8_t, 4>& tsData);

    // Reads `fileName` (UTF-8 path) and detects its type from the extension
    // and a TurboSound trailer; for .fxm/.ay reads the FXM parameters. data
    // is the 64K module image (empty when the result is Unknown early).
    // Throws (std::runtime_error / std::out_of_range) where the C# threw:
    // file errors, reading past the end of an AY file.
    static ModuleType LoadAndDetect(const std::string& fileName, int& length, ModuleType& fileType1,
                                    ModuleType& fileType2, int& tsSize1, int& tsSize2, uint16_t& zxAddr, int& tm,
                                    uint8_t& andSix, std::string& authorName, std::string& songName,
                                    std::vector<uint8_t>& data);
};

} // namespace vt
