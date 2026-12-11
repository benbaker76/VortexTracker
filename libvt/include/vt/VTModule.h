// libvt: the PT3 player and the module text helpers (port of
// LibVT/Modules/VTModule.cs and VTModule_MidiWorker.cs).
//
// VTModule is a static class in C#: here a class with static members.
// Members that share a type's name (VTM, PlayArgs, FeaturesLevel) are
// declared with the qualified type; inside VTModule the unqualified name
// means the member, so write vt::VTM etc. for the type.
#pragma once

#include "vt/Constants.h"
#include "vt/Pattern.h"
#include "vt/Sample.h"
#include "vt/SoundChip.h"
#include "vt/VTM.h"

#include <array>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace vt {

struct FamiRow {
    uint8_t Note = 0;
    uint8_t Octave = 0;
    uint8_t NoteVolume = 0;
    uint8_t Instrument = 0;
    uint8_t Fx1Cmd = 0;
    uint8_t Fx2Cmd = 0;
    uint8_t Fx3Cmd = 0;
    uint8_t Fx4Cmd = 0;
    uint8_t Fx1Prm = 0;
    uint8_t Fx2Prm = 0;
    uint8_t Fx3Prm = 0;
    uint8_t Fx4Prm = 0;

    static constexpr int Size = 12;  // packed size in bytes

    // FamiRow.Read(BinaryReader): 12 bytes at data[offset]; offset advances.
    // Throws std::out_of_range past the end (EndOfStreamException in C#).
    static FamiRow Read(const std::vector<uint8_t>& data, size_t& offset);
};

struct FamiTrackerBufferHeader {
    int32_t Channels = 0;
    int32_t Rows = 0;
    int32_t SelectStart = 0;
    int32_t SelectEnd = 0;
    int32_t Undefined1 = 0;
    int32_t Undefined2 = 0;
};

// FamiTracker clipboard
struct FamiTrackerBuffer {
    FamiTrackerBufferHeader Header;
    std::vector<FamiRow> Data;
};

struct LastNoteParams {
    uint8_t Line = 0;      // 0..255
    uint8_t Sample = 0;    // 0..31
    uint8_t Ornament = 0;  // 0..15
    int8_t Volume = 0;     // 1-15 vol, 0 prev vol
    uint8_t Envelope = 0;
};

struct PatternTriple {
    uint16_t PatternA = 0;
    uint16_t PatternB = 0;
    uint16_t PatternC = 0;
};

struct SongData {
    uint8_t ChanA = 0;
    uint8_t ChanB = 0;
    uint8_t ChanC = 0;
    uint8_t Noise = 0;
    uint16_t SongLength = 0;
    uint16_t FadeLength = 0;
    uint8_t HiReg = 0;
    uint8_t LoReg = 0;
    int16_t PPoints = 0;
    int16_t PAddresses = 0;
};

struct Points {
    uint16_t Stek = 0;
    uint16_t Init = 0;
    uint16_t Inter = 0;
    uint16_t Adr1 = 0;
    uint16_t Len1 = 0;
    uint16_t Offs1 = 0;
    uint16_t Adr2 = 0;
    uint16_t Len2 = 0;
    uint16_t Offs2 = 0;
    uint16_t Zero = 0;
};

struct ChannelParams {
    uint8_t SamplePosition = 0;
    uint8_t SamplePrevPosition = 0;
    uint8_t OrnamentPosition = 0;
    bool SoundEnabled = false;
    uint8_t SlideToNote = 0;
    uint8_t Note = 0;
    int8_t ToneSlideDelay = 0;
    int8_t ToneSlideCount = 0;
    int16_t ToneSlideStep = 0;
    int16_t ToneSlideDelta = 0;
    int ToneSlideType = 0;
    int16_t CurrentToneSliding = 0;
    int8_t OnOffDelay = 0;
    int8_t OffOnDelay = 0;
    int8_t CurrentOnOff = 0;
    uint16_t Tone = 0;
    uint16_t ToneAccumulator = 0;
    uint8_t Amplitude = 0;
    int8_t CurrentAmplitudeSliding = 0;
    int8_t CurrentEnvelopeSliding = 0;
    int8_t CurrentNoiseSliding = 0;
};

struct PlayArgs {
    int PositionIndex = 0;
    int PatternIndex = 0;
    int LineIndex = 0;
    int16_t EnvBase = 0;
    std::array<vt::ChannelParams, 3> ChannelParams{};
    int8_t Delay = 0;
    int8_t DelayCount = 0;
    int16_t CurEnvSlide = 0;
    int8_t CurEnvDelay = 0;
    int8_t EnvDelay = 0;
    int16_t EnvSlideAdd = 0;
    int8_t AddToEnv = 0;
    int8_t AddToNoise = 0;
    uint8_t PT3Noise = 0;
    int IntCount = 0;
    // MIDI output
    std::array<int, 3> LastNoteSent{-1, -1, -1};  // MIDI note numbers
    std::array<bool, 3> NoteOnState{};            // whether the note is on
};

// A snapshot of one chip's registers and channel state, taken each tick by
// the player and handed to VTModule::PlaybackEvent on the event worker.
struct PlaybackEventArgs {
    int ChipIndex = 0;
    vt::AYRegisters AYRegisters;
    std::array<uint8_t, 3> ChannelNotes{};
    std::array<uint16_t, 3> ChannelTones{};
    std::array<bool, 3> ChannelSoundEnabled{};

    PlaybackEventArgs() = default;
    PlaybackEventArgs(int chipIndex, const SoundChip& soundChip, const vt::PlayArgs& playArgs);

    std::string ToString() const;  // "ChipIndex=N"
};

class VTModule {
public:
    // The constants of vt/Constants.h, as the C# class members.
    static constexpr int MaxPatternLength = vt::MaxPatternLength;
    static constexpr int DefaultPatternLength = vt::DefaultPatternLength;
    static constexpr int MaxPatternIndex = vt::MaxPatternIndex;
    static constexpr int MaxPatternCount = vt::MaxPatternCount;
    static constexpr int MaxOrnamentLength = vt::MaxOrnamentLength;
    static constexpr int MaxSampleLength = vt::MaxSampleLength;
    static constexpr int MaxPositionIndex = vt::MaxPositionIndex;
    static constexpr int MaxPositionCount = vt::MaxPositionCount;
    static constexpr int NoteCount = vt::NoteCount;
    static constexpr int PreviewSampleIndex = vt::PreviewSampleIndex;
    static constexpr int PreviewOrnamentIndex = vt::PreviewOrnamentIndex;
    static constexpr int MaxSoundChipCount = vt::MaxSoundChipCount;

    inline static std::string FamiClipboardFormatName = "FamiTracker Pattern";
    inline static bool UnlimitedDelay = false;
    inline static int CenterChannel = 1;
    inline static int ChipIndex = 0;
    inline static std::array<vt::PlayArgs, vt::MaxSoundChipCount> PlayArgs{};
    inline static vt::VTM* VTM = nullptr;  // not owned (Module_SetPointer)
    inline static std::array<int, 3> StdChns{0, 1, 2};  // ABC (for export to text/clipboard)
    // 0 for PT 3.5 and older; 1 for VT II and PT 3.6; 2 for PT 3.7.
    inline static vt::FeaturesLevel FeaturesLevel = vt::FeaturesLevel::VTII_PT36;
    inline static bool DetectFeaturesLevel = true;
    inline static bool VortexModuleHeader = true;
    inline static bool DetectModuleHeader = true;

    inline static std::array<std::string, 12> FamiNotes{"C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"};
    static constexpr std::string_view KsaId = "KSA SOFTWARE COMPILATION OF ";
    inline static std::array<std::string, 12> Notes{"C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"};
    inline static std::array<std::string, 6> NoteTableNames{
        "ProTracker 3.3", "Sound Tracker", "ASM or PSC (1.75 MHz)", "RealSound",
        "IvanRochin NATURAL Cmaj/Am", "Custom"};

    static std::array<uint16_t, 96> PT3NoteTable_PT;
    static std::array<uint16_t, 96> PT3NoteTable_ST;
    static std::array<uint16_t, 96> PT3NoteTable_ASM;
    static std::array<uint16_t, 96> PT3NoteTable_Real;
    static std::array<uint16_t, 96> PT3NoteTable_Natural;
    static std::array<uint16_t, 96> CustomNoteTable;
    static std::array<std::array<uint8_t, 16>, 16> PT3VolumeTable;

    // C# `static event EventHandler<PlaybackEventArgs> PlaybackEvent`. Called
    // on libvt's event worker thread (never on the audio thread). Set it
    // before playback starts: it is read without a lock.
    inline static std::function<void(const PlaybackEventArgs&)> PlaybackEvent;

    static void Module_SetPointer(vt::VTM* vtm, int chipIndex);
    static void Module_SetDelay(int8_t delay);
    static void InitTrackerParameters(bool all);
    static void Pattern_SetCurrentLine(int line);
    static void Module_SetCurrentPattern(int pattern);
    static void Module_SetCurrentPosition(int position);
    static void Module_GoNextPosition();
    static int GetNoteFreq(NoteTableType noteTable, int note);
    static int GetNoteByEnvelope2(NoteTableType noteTableType, int e);
    static int GetNoteByEnvelope(int e);
    static int GetNoteByTone(NoteTableType noteTableType, int tone);
    static int GetNoteByTone(int tone);
    static void Pattern_PlayOnlyCurrentLine_GetRegisters(int& tempMixer, int chNum);
    static void Pattern_PlayOnlyCurrentLine();
    static void Pattern_PlayCurrentLine_PatternInterpreter(int channelIndex);
    static PlayLineResult Pattern_PlayCurrentLine();
    static PlayLineResult Module_PlayCurrentLine();
    static void CleanPattern(Pattern* pattern);
    static void ValidateSample(int index, vt::VTM& vtm);
    static void ValidatePattern(int index, vt::VTM& vtm);
    static bool SGetNumber(const std::string& s, int max, int& res);
    static bool SGetDecNumber(const std::string& s, int max, int& res);
    static bool SGetNote(const std::string& s, int& res);
    static int SGetNote2(const std::string& s);
    static std::string GetSampleString(const SampleTick& sl, bool vol, bool ns);
    static std::string GetSampleStringForRedraw(const SampleTick& sl);
    static std::string Int4DToStr(int i);
    static std::string Int2DToStr(int i);
    static std::string Int2DToDecStr(int i);
    static std::string Int1DToStr(int i);
    static std::string NoteToStr(int i);
    static std::string NoteToStr2(int i);
    static std::string SampToStr(int i);
    static std::string IntsToTime(int i);
    static std::string GetOutPatternLineString(int patNum, const Pattern* patPtr, int lineNum, const std::array<int, 3>& chn,
                                               bool previous, bool decBaseLinesOn, bool decBaseNoiseOn);
    static std::string GetPatternLineString_Envelope2NoteText(int e);
    static std::string GetPatternLineString(const Pattern* patPtr, int line, const std::array<int, 3>& chn, bool lineNums,
                                            bool separators, bool decBaseLinesOn, bool decBaseNoiseOn);
    static int GetModuleTime(const vt::VTM& vtm);
    static int GetPositionTime(const vt::VTM& vtm, int pos, int& posDelay);
    static int GetPositionTimeEx(const vt::VTM& vtm, int position, int& positionDelay, int lineIndex);
    static void GetTimeParams(const vt::VTM& vtm, int time, int& position, int& lineIndex);
    static bool IsSampleEmpty(const vt::VTM& vtm, int i);
    static bool IsOrnamentEmpty(const vt::VTM& vtm, int i);
    // FreeVTM(ref VTM): drops the module's samples, ornaments and patterns
    // and nulls the reference (the unique_ptr overload also frees it).
    static void FreeVTM(std::unique_ptr<vt::VTM>& vtm);
    static void FreeVTM(vt::VTM*& vtm);

    // Writes the module as .vt2 text, exactly as the C# did (including its
    // quirks: see VTModule.cpp). The C# StreamWriter wrote
    // Environment.NewLine, "\r\n" on Windows where the golden files are made.
    // `append` reproduces FileMode.OpenOrCreate: the file is NOT truncated
    // and writing starts at offset 0.
    // Writes the module as Vortex Tracker II text, which LoadModuleFromText
    // reads back. csharpQuirks reproduces the C# writer byte for byte, bugs
    // included (NoteTable by name, an unsubstituted Colors= line,
    // [Ornament0]/[Sample0], a sample's ticks on one line, a trailing comma
    // after an ornament) -- files its own loader rejected. Only the golden
    // checks (vtcli) want that.
    static void VTM2TextFile(const std::string& fileName, const vt::VTM& vtm, bool append, int tracksCursorXLeft,
                             std::string_view newLine = "\r\n", bool csharpQuirks = false);
    static void VTM2TextFile(std::ostream& textWriter, const vt::VTM& vtm, bool append, int tracksCursorXLeft,
                             std::string_view newLine = "\r\n", bool csharpQuirks = false);

    // MIDI/playback event worker (VTModule_MidiWorker.cs). Started lazily by
    // the first queued event (C# started it in the static constructor).
    // StopEventWorker waits up to 1 s for the thread, is idempotent, and runs
    // automatically at exit.
    static void StartEventWorker();
    static void StopEventWorker();

private:
    static void QueuePlaybackEvent(int chipIndex, const SoundChip& soundChip, const vt::PlayArgs& playArgs);
};

} // namespace vt
