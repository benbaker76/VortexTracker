// libvt: loading a module file of any supported format (port of
// WaveOutAPI.ConvertTrackerModule and WaveOutAPI.LoadTrackerModule).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2025 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).

#include "vt/ModuleLoader.h"

#include "Modules/ModuleMessages.h"
#include "vt/ASC2VTM.h"
#include "vt/FLS2VTM.h"
#include "vt/FTC2VTM.h"
#include "vt/FXM2VTM.h"
#include "vt/GTR2VTM.h"
#include "vt/Main.h"
#include "vt/PSC2VTM.h"
#include "vt/PSM2VTM.h"
#include "vt/PT12VTM.h"
#include "vt/PT22VTM.h"
#include "vt/PT32VTM.h"
#include "vt/SQT2VTM.h"
#include "vt/STC2VTM.h"
#include "vt/STP2VTM.h"
#include "vt/VTM.h"
#include "vt/VTModule.h"
#include "vt/ZXModule.h"

#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace vt {

using namespace moduledata;

namespace {

std::filesystem::path PathFromUtf8(const std::string& fileName)
{
    return std::filesystem::path(std::u8string(fileName.begin(), fileName.end()));
}

// File.Exists: an existing file (not a directory); never throws.
bool FileExists(const std::string& fileName)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(PathFromUtf8(fileName), ec);
}

// new FileStream(fileName) + Seek(offset) + ReadBytes(count): fewer bytes
// at the end of the file.
std::vector<uint8_t> ReadFileBytes(const std::string& fileName, int64_t offset, int count)
{
    std::ifstream f(PathFromUtf8(fileName), std::ios::binary);
    if (!f)
        throw std::runtime_error("cannot open file: " + fileName);
    std::vector<uint8_t> all((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::vector<uint8_t> r;
    for (int64_t i = offset; i < offset + count && i < static_cast<int64_t>(all.size()); i++)
        r.push_back(all[static_cast<size_t>(i)]);
    return r;
}

// $"{vtm.NoteTable}": the enum member's name, or its number.
std::string NoteTableName(NoteTableType t)
{
    switch (t) {
    case NoteTableType::ProTracker: return "ProTracker";
    case NoteTableType::SoundTracker: return "SoundTracker";
    case NoteTableType::ASM: return "ASM";
    case NoteTableType::Real: return "Real";
    case NoteTableType::Natural: return "Natural";
    case NoteTableType::Custom: return "Custom";
    }
    return std::to_string(static_cast<int>(t));
}

void ShowLoadingError(const std::string& errMsg)
{
    ShowMessageBox("Module Loading Error " + errMsg, Main::ProductName, MyMessageBoxButtons::OK,
                   MyMessageBoxIcon::Warning);
}

} // namespace

bool ModuleLoader::ConvertTrackerModule(const std::string& fileName, const std::vector<uint8_t>& data,
                                        ModuleType fileType, int zxAddr, int tm, int andSix,
                                        const std::string& songName, const std::string& authorName, VTM& vtm,
                                        std::unique_ptr<VTM>& vtm2, std::unique_ptr<VTM>& vtm3)
{
    std::string errMsg;
    bool result = true;
    int i, j;
    i = 0;

    try {
        switch (fileType) {
        case ModuleType::Unknown: {
            i = VTM::LoadModuleFromText(fileName, vtm, vtm2, vtm3);

            if (i != 0)
                result = false;

            const char* const caption = "Text Module Loader Error";

            if (i == -1)
                ShowMessageBox("Patterns Not Found", caption, MyMessageBoxButtons::OK, MyMessageBoxIcon::Exclamation);

            if (i == -2)
                ShowMessageBox("Samples Not Found", caption, MyMessageBoxButtons::OK, MyMessageBoxIcon::Exclamation);

            if (i == -3)
                ShowMessageBox("Ornaments Not Found", caption, MyMessageBoxButtons::OK, MyMessageBoxIcon::Exclamation);

            if (i > 0)
                ShowMessageBox("Error in Line " + std::to_string(i), caption, MyMessageBoxButtons::OK,
                               MyMessageBoxIcon::Exclamation);

            if (!result)
                return result;

            if (vtm2 != nullptr) {
                vtm2->ShowInfo = vtm.ShowInfo;
                vtm2->Info = vtm.Info;
            }

            if (vtm3 != nullptr) {
                vtm3->ShowInfo = vtm.ShowInfo;
                vtm3->Info = vtm.Info;
            }
            break;
        }
        case ModuleType::PT2File: {
            PT22VTM pt22vtm;
            pt22vtm.Initialize(data, vtm);
            break;
        }
        case ModuleType::PT1File: {
            PT12VTM pt12VTM;
            pt12VTM.Initialize(data, vtm);
            break;
        }
        case ModuleType::STCFile: {
            STC2VTM stc2VTM;
            stc2VTM.Initialize(data, i, vtm);
            break;
        }
        case ModuleType::STPFile: {
            STP2VTM stp2VTM;
            stp2VTM.Initialize(data, vtm);
            break;
        }
        case ModuleType::SQTFile: {
            SQT2VTM sqt2VTM;
            sqt2VTM.Initialize(data, vtm);
            break;
        }
        case ModuleType::ASCFile: {
            ASC2VTM asc2VTM;
            asc2VTM.Initialize(data, vtm);
            break;
        }
        case ModuleType::PSCFile: {
            PSC2VTM psc2VTM;
            psc2VTM.Initialize(data, vtm);
            break;
        }
        case ModuleType::FLSFile: {
            FLS2VTM fls2VTM;
            fls2VTM.Initialize(data, vtm);
            break;
        }
        case ModuleType::GTRFile: {
            GTR2VTM gTR2VTM;
            gTR2VTM.Initialize(data, vtm);
            break;
        }
        case ModuleType::FTCFile: {
            FTC2VTM ftc2VTM;
            ftc2VTM.Initialize(data, vtm);
            break;
        }
        case ModuleType::FXMFile: {
            FXM2VTM fxm2VTM;
            fxm2VTM.Initialize(data, zxAddr, tm, andSix, songName, authorName, vtm);
            break;
        }
        case ModuleType::PSMFile: {
            PSM2VTM psm2VTM;
            psm2VTM.Initialize(data, vtm);
            break;
        }
        case ModuleType::PT3File: {
            PT32VTM pt32VTM;
            pt32VTM.Initialize(data, static_cast<int>(data.size()), vtm, vtm2);
            // SavedAsText = false;
            break;
        }
        default:
            break;
        }

        // Validate loaded module
        for (j = 0; j < static_cast<int>(vtm.Patterns.size()); j++) {
            // Check for incorrect pattern length
            if (vtm.Patterns[j] != nullptr &&
                (vtm.Patterns[j]->Length <= 0 || vtm.Patterns[j]->Length > MaxPatternLength)) {
                errMsg = "Incorrect Pattern[" + std::to_string(j) + "] Length: " + std::to_string(vtm.Patterns[j]->Length);
                result = false;
                break;
            }
        }

        if (result) {
            for (j = 0; j < vtm.Positions.Length; j++) {
                const int value = vtm.Positions.Value.at(j);

                // Check for incorrect position value
                if (value > MaxPatternIndex || value < 0) {
                    errMsg = "Incorrect position[" + std::to_string(j) + "] Pattern Number: " + std::to_string(value);
                    result = false;
                    break;
                }

                // Check if pattern exists
                if (vtm.Patterns[value] == nullptr) {
                    errMsg = "Position[" + std::to_string(j) + "] Refers to Non-existent Pattern";
                    result = false;
                    break;
                }
            }
        }

        // Check for incorrect sample length
        if (result) {
            for (j = 0; j < static_cast<int>(vtm.Samples.size()); j++) {
                if (vtm.Samples[j] != nullptr &&
                    (vtm.Samples[j]->Length <= 0 || vtm.Samples[j]->Length > MaxSampleLength)) {
                    errMsg = "Incorrect sample[" + std::to_string(j) + "] Length: " + std::to_string(vtm.Samples[j]->Length);
                    result = false;
                    break;
                }
            }
        }

        // Check for incorrect ornament length
        if (result) {
            for (j = 0; j < static_cast<int>(vtm.Ornaments.size()); j++) {
                if (vtm.Ornaments[j] != nullptr &&
                    (vtm.Ornaments[j]->Length <= 0 || vtm.Ornaments[j]->Length > MaxOrnamentLength)) {
                    errMsg = "Incorrect Ornament[" + std::to_string(j) + "] Length: " + std::to_string(vtm.Ornaments[j]->Length);
                    result = false;
                    break;
                }
            }
        }
        // Check for incorrect sample tone value: disabled in the original too.

        // Check for incorrect speed
        if (vtm.InitialDelay == 0) {
            errMsg = "Initial delay = 0";
            result = false;
        }

        // Check for incorrect tone table
        if (static_cast<uint8_t>(vtm.NoteTable) > 4) {
            errMsg = "Invalid Ton Table (>5) = " + NoteTableName(vtm.NoteTable);
            result = false;
        }
    } catch (const std::exception& e) {
        // The C# converters threw on malformed data (nothing caught it).
        errMsg = e.what();
        result = false;
    }

    if (!result)
        ShowLoadingError(errMsg);

    return result;
}

bool ModuleLoader::LoadTrackerModule(const std::string& fileName, int iter, int& cnt, std::unique_ptr<VTM>& vtm,
                                     std::unique_ptr<VTM>& vtm2, std::unique_ptr<VTM>& vtm3)
{
    bool result = true;

    if (!FileExists(fileName)) {
        ShowMessageBox("Can't open file", "File not found: \"" + fileName + "\"", MyMessageBoxButtons::OK,
                       MyMessageBoxIcon::Warning);
        return false;
    }

    if (iter == 0) {
        try {
            int length = 0;
            std::vector<uint8_t> data;
            int tm = 0;
            int tsSize1 = 0;
            int tsSize2 = 0;
            uint8_t andSix = 0;
            uint16_t zxAddr = 0;
            std::string authorName;
            std::string songName;
            ModuleType fileType1 = ModuleType::Unknown;
            ModuleType fileType2 = ModuleType::Unknown;

            const ModuleType fileType = ZXModule::LoadAndDetect(fileName, length, fileType1, fileType2, tsSize1,
                                                                tsSize2, zxAddr, tm, andSix, authorName, songName,
                                                                data);
            if (vtm == nullptr)
                vtm = std::make_unique<VTM>();
            result = ConvertTrackerModule(fileName, data, fileType, zxAddr, tm, andSix, songName, authorName, *vtm,
                                          vtm2, vtm3);

            if (!result)
                return result;

            if (vtm2 == nullptr && vtm3 == nullptr)
                cnt = 1;
            else if (vtm3 == nullptr)
                cnt = 2;
            else
                cnt = 3;

            if (vtm2 == nullptr && fileType1 != ModuleType::Unknown && tsSize1 != 0) {
                std::vector<uint8_t> data2 = ReadFileBytes(fileName, length, tsSize1);

                if (static_cast<int>(data2.size()) == tsSize1) {
                    ZXModule::Prepare(data2, fileType1, tsSize1);

                    if (fileType1 != ModuleType::Unknown) {
                        vtm2 = std::make_unique<VTM>();
                        std::unique_ptr<VTM> dummy;
                        ConvertTrackerModule(fileName, data2, fileType1, zxAddr, tm, andSix, songName, authorName,
                                             *vtm2, dummy, dummy);

                        if (dummy != nullptr)
                            VTModule::FreeVTM(dummy);

                        cnt++;

                        // If third submodule exists
                        if (fileType2 != ModuleType::Unknown && tsSize2 != 0) {
                            std::vector<uint8_t> data3 = ReadFileBytes(fileName, length + tsSize1, tsSize2);

                            if (static_cast<int>(data3.size()) == tsSize2) {
                                ZXModule::Prepare(data3, fileType2, tsSize2);

                                if (fileType2 != ModuleType::Unknown) {
                                    vtm3 = std::make_unique<VTM>();
                                    dummy.reset();
                                    ConvertTrackerModule(fileName, data3, fileType2, zxAddr, tm, andSix, songName,
                                                         authorName, *vtm3, dummy, dummy);
                                    cnt++;
                                    if (dummy != nullptr)
                                        VTModule::FreeVTM(dummy);
                                }
                            }
                        }
                    }
                }
            }
        } catch (const std::exception& e) {
            // C#: an exception from LoadAndDetect/Prepare (file errors,
            // malformed data) was not caught.
            ShowLoadingError(e.what());
            return false;
        }
    }

    if (iter == 1)
        vtm = std::move(vtm2);
    else if (iter == 2)
        vtm = std::move(vtm3);

    VTModule::Module_SetPointer(vtm.get(), iter);  // iter 0..2 chip 0..2

    return result;
}

} // namespace vt
