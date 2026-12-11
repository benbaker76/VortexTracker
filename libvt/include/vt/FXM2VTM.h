// libvt: Fuxoft AY Language (.fxm, and AY files holding one) to VTM
// converter (port of LibVT/Modules/FXM2VTM.cs).
//
// (c)2000-2009 S.V.Bulba; (c)2017-2021 Ivan Pirog; (c)2022-2026 Dexus (Volutar);
// (c)2025-2026 Ben Baker (C# port and C++ port).
//
// FXM is a program more than a module: the converter first runs the three
// channels to find the song's length and loop and the most used note length
// (the tempo), then asks the host to confirm or change them (the C# app
// showed a dialog), then runs the channels again to write the patterns.
//
// Errors: a read outside the module, or a pop from an empty FXM stack,
// throws std::out_of_range from Initialize, where C# threw
// IndexOutOfRangeException (never caught). Notably, with no host callback,
// a song whose length could not be found (GetTime gave up) gets Length 0,
// and the C# code then indexed Patterns[-1]: Initialize throws then, too.
#pragma once

#include "vt/Constants.h"
#include "vt/Pattern.h"
#include "vt/Sample.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace vt {

class VTM;

struct TVPattern {
    uint8_t Noise = 0;
    uint16_t Envelope = 0;
    std::array<ChannelLine, 3> Channel{};
};

struct TVSample {
    SampleTick ST;
    uint16_t CAddr = 0;
};

struct TVOrnament {
    int8_t OT = 0;
    uint16_t CAddr = 0;
};

struct ChParams {
    uint16_t AddressInPattern = 0;
    std::vector<uint16_t> Stek;
    uint8_t Note = 0;
    uint8_t PrevNote = 0;
    uint8_t NoteSkipCounter = 0;
    uint8_t PrevOrn = 0;
    uint8_t PrevSam = 0;
    int8_t Transposit = 0;
    int CurTick = 0;
    uint16_t SamplePointer = 0;
    uint16_t OrnamentPointer = 0;
    uint8_t FXM_Mixer = 0;
    bool B0e = false;
    bool B1e = false;
};

struct Instrument {
    uint16_t SamplePtr = 0;
    uint16_t OrnPtr = 0;
    uint8_t Mixer = 0;
    uint8_t SamNum = 0;
    uint8_t OrnNum = 0;
};

// The conversion parameters the C# app let the user edit in its "FXM
// parameters" dialog (C# class FxmParamsEventArgs). FXM2VTM fills them with
// what it found and hands them to FXM2VTM::FXMDialog, which may change them.
struct FxmParamsEventArgs {
    int Length = 0;           // song length in interrupts (0 if not found)
    int LoopInterrupt = 0;    // interrupt the song loops back to
    int InitialTempo = 0;     // ticks per line (the speed)
    int PatternSize = 0;      // lines per pattern (64)
    int GlobalTranspose = 0;  // added to every note (-1, or 0)
    int AmadAndSix = 0;       // noise mask (31)
};

class FXM2VTM {
public:
    // The host's hook for the parameters dialog: replaces
    // AppEvents.SendEvent(EventType.FXMDialog, e). Called synchronously from
    // Initialize, on the caller's thread, with the values found; whatever it
    // leaves in the struct is used. Unset (the default), the values found
    // are used unchanged, which is what the C# dialog's Cancel did.
    // A host that edits them must keep InitialTempo and PatternSize > 0 (the
    // C# loop never ended otherwise; here Initialize throws
    // std::invalid_argument).
    using FxmParamsHandler = std::function<void(FxmParamsEventArgs&)>;
    inline static FxmParamsHandler FXMDialog;

    FXM2VTM() = default;

    // Converts the module into `vtm`. data is the 64K ZX memory image with the
    // module at zxAddr (ZXModule::LoadAndDetect makes it); tm is the length
    // in interrupts if known (from an AY file), 0 to find it, negative when
    // not to be trusted. Returns what C# returned: _delay == 0, i.e. false
    // in practice (callers ignore it).
    bool Initialize(const std::vector<uint8_t>& data, int zxAddr, int tm, int andSix,
                    const std::string& songName, const std::string& authorName, VTM& vtm);
    bool LoopFound(const std::vector<uint8_t>& data, uint16_t j11, uint16_t j22, uint16_t j33);
    void GetTime(const std::vector<uint8_t>& data);
    bool PatternInterpreter(const std::vector<uint8_t>& data, int chan);
    void ClearPat();

private:
    std::array<ChParams, 3> _chParams{};
    std::vector<Instrument> _instruments;
    int _maxInstr = 0;
    std::array<int, 256> _skipFreqs{};
    int _tick = 0;
    int _delay = 0;
    int _curDelay = 0;
    int _pat = 0;
    int _line = 0;
    int _line2 = 0;
    int _minSkip = 0;
    int _vpLen = 0;
    std::vector<TVPattern> _virtualPattern;
    std::array<TVSample, MaxSampleLength> _virtualSample{};
    std::array<TVOrnament, MaxOrnamentLength> _virtualOrnament{};
    uint8_t _noiseBase = 0;
    uint8_t _ns = 0;
    int _samCnt = 0;
    int _samLoop = 0;
    int _ornLoop = 0;
    int _ornLen = 0;
    int _samLen = 0;
    int _vol = 0;
    int _maxOrn = 0;
    int _maxSam = 0;
    uint16_t _samAddr = 0;
    uint16_t _ornAddr = 0;
    int _lp = 0;
    int _patSz = 0;
    int _ntCorr = 0;
    int _zxAddr = 0;
    int _tm = 0;
    int _amadAndSix = 0;
    VTM* _vtm = nullptr;
};

} // namespace vt
