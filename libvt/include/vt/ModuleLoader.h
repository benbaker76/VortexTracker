// libvt: loading a module file of any supported format (port of
// WaveOutAPI.ConvertTrackerModule and WaveOutAPI.LoadTrackerModule, which
// came from ChildForm.cs).
#pragma once

#include "vt/Constants.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace vt {

class VTM;

class ModuleLoader {
public:
    // Converts module bytes of fileType (from ZXModule::LoadAndDetect) into
    // vtm; ModuleType::Unknown means a text (.vt2) module, read from
    // fileName. vtm2/vtm3 receive the second/third TurboSound module (PT3
    // TS, or the extra [Module] sections of a text file). Validates the
    // result; on failure shows a message box through AppEvents and returns
    // false. A malformed binary module (the C# converters threw
    // IndexOutOfRangeException, which nothing caught) also returns false.
    static bool ConvertTrackerModule(const std::string& fileName, const std::vector<uint8_t>& data,
                                     ModuleType fileType, int zxAddr, int tm, int andSix,
                                     const std::string& songName, const std::string& authorName, VTM& vtm,
                                     std::unique_ptr<VTM>& vtm2, std::unique_ptr<VTM>& vtm3);

    // Loads fileName (UTF-8 path). With iter == 0 the file is read and
    // converted: vtm is created if null (else filled in), vtm2/vtm3 get the
    // TurboSound modules, cnt the number of modules (1..3). With iter == 1
    // or 2 nothing is read: vtm takes over vtm2 or vtm3 (C# made vtm refer
    // to the same object; here ownership moves, so vtm2/vtm3 becomes null).
    // Finally VTModule::Module_SetPointer(vtm, iter).
    static bool LoadTrackerModule(const std::string& fileName, int iter, int& cnt, std::unique_ptr<VTM>& vtm,
                                  std::unique_ptr<VTM>& vtm2, std::unique_ptr<VTM>& vtm3);
};

} // namespace vt
