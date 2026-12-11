// libvt: global settings (port of LibVT/Main.cs).
#pragma once

#include "vt/Constants.h"
#include "vt/Ornament.h"
#include "vt/Sample.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace vt {

class Main {
public:
    // C# read the assembly name; the C++ library has a fixed product name.
    inline static std::string ProductName = "VortexTracker";
    inline static NoteTableType NoteTableOnLoad = static_cast<NoteTableType>(0);
    inline static bool LoopAllAllowed = false;
    inline static int GlobalVolume = 56;
    inline static int GlobalVolumeMax = 64;
    inline static std::unique_ptr<Sample> BuffSample;      // null until InitBuffSample
    inline static std::unique_ptr<Ornament> BuffOrnament;  // null until InitBuffOrnament
    inline static bool VTExit = false;
    inline static std::array<uint8_t, 3> Panoram{64, 128, 192};
    inline static bool EnvelopeAsNote = false;
    inline static bool MoveBetweenPatterns = true;
    inline static bool DecBaseLinesOn = false;
    inline static bool DecBaseNoiseOn = false;
    inline static int ManualChipFreq = 0;
    inline static int DefaultChipFreq = 1750000;
    inline static int DefaultIntFreq = 48828;
    inline static int ChanAllocIndex = 1;

    static void InitBuffSample()
    {
        BuffSample = std::make_unique<Sample>();
        BuffSample->Length = 1;
        BuffSample->Loop = 0;
        BuffSample->Ticks = {};
    }

    static void InitBuffOrnament()
    {
        BuffOrnament = std::make_unique<Ornament>();
        BuffOrnament->Length = 1;
        BuffOrnament->Loop = 0;
        BuffOrnament->Offsets[0] = 0;
    }
};

} // namespace vt
