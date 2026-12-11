// libvt: port of LibVT/Modules/VTModule.cs.
//
// Where the C# threw (NullReferenceException, IndexOutOfRangeException) the
// port throws too (std::runtime_error / std::out_of_range via .at()), so a
// malformed module fails the same way instead of being undefined behaviour.

#include "vt/VTModule.h"

#include "vt/AY.h"
#include "vt/Helpers.h"
#include "vt/Main.h"
#include "vt/WaveOutAPI.h"

#include <cstdlib>
#include <fstream>
#include <limits>
#include <ostream>
#include <stdexcept>

namespace vt {

namespace {

// AY::SoundChip[] may hold values or (smart) pointers: give back the chip.
template <class T>
decltype(auto) Deref(T& v)
{
    if constexpr (requires { *v; })
        return (*v);
    else
        return (v);
}

template <class T>
T& Ref(T* p)
{
    if (p == nullptr)
        throw std::runtime_error("Object reference not set to an instance of an object.");
    return *p;
}

template <class T>
T& Ref(const std::unique_ptr<T>& p)
{
    return Ref(p.get());
}

vt::VTM& CurrentVTM() { return Ref(VTModule::VTM); }

const std::array<uint16_t, 96>& NoteTableFor(NoteTableType noteTableType)
{
    switch (noteTableType) {
    case NoteTableType::ProTracker: return VTModule::PT3NoteTable_PT;
    case NoteTableType::SoundTracker: return VTModule::PT3NoteTable_ST;
    case NoteTableType::ASM: return VTModule::PT3NoteTable_ASM;
    case NoteTableType::Real: return VTModule::PT3NoteTable_Real;
    case NoteTableType::Natural: return VTModule::PT3NoteTable_Natural;
    default: return VTModule::CustomNoteTable;
    }
}

// C# enum ToString(): the member name, or the number when there is none.
std::string NoteTableTypeName(NoteTableType t)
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

std::string X(int64_t v, int digits = 0, int bits = 32) { return Helpers::FormatHex(v, digits, bits); }
std::string D(int64_t v, int digits = 0) { return Helpers::FormatDec(v, digits); }

} // namespace

// ---------------------------------------------------------------------------
// Tables

// Table #0 of Pro Tracker 3.4x - 3.5x
std::array<uint16_t, 96> VTModule::PT3NoteTable_PT = {
    0x0C22, 0x0B73, 0x0ACF, 0x0A33, 0x09A1, 0x0917, 0x0894, 0x0819, 0x07A4, 0x0737, 0x06CF, 0x066D,
    0x0611, 0x05BA, 0x0567, 0x051A, 0x04D0, 0x048B, 0x044A, 0x040C, 0x03D2, 0x039B, 0x0367, 0x0337,
    0x0308, 0x02DD, 0x02B4, 0x028D, 0x0268, 0x0246, 0x0225, 0x0206, 0x01E9, 0x01CE, 0x01B4, 0x019B,
    0x0184, 0x016E, 0x015A, 0x0146, 0x0134, 0x0123, 0x0112, 0x0103, 0x00F5, 0x00E7, 0x00DA, 0x00CE,
    0x00C2, 0x00B7, 0x00AD, 0x00A3, 0x009A, 0x0091, 0x0089, 0x0082, 0x007A, 0x0073, 0x006D, 0x0067,
    0x0061, 0x005C, 0x0056, 0x0052, 0x004D, 0x0049, 0x0045, 0x0041, 0x003D, 0x003A, 0x0036, 0x0033,
    0x0031, 0x002E, 0x002B, 0x0029, 0x0027, 0x0024, 0x0022, 0x0020, 0x001F, 0x001D, 0x001B, 0x001A,
    0x0018, 0x0017, 0x0016, 0x0014, 0x0013, 0x0012, 0x0011, 0x0010, 0x000F, 0x000E, 0x000D, 0x000C};

// Table #1 of Pro Tracker 3.3x - 3.5x
std::array<uint16_t, 96> VTModule::PT3NoteTable_ST = {
    0x0EF8, 0x0E10, 0x0D60, 0x0C80, 0x0BD8, 0x0B28, 0x0A88, 0x09F0, 0x0960, 0x08E0, 0x0858, 0x07E0,
    0x077C, 0x0708, 0x06B0, 0x0640, 0x05EC, 0x0594, 0x0544, 0x04F8, 0x04B0, 0x0470, 0x042C, 0x03FD,
    0x03BE, 0x0384, 0x0358, 0x0320, 0x02F6, 0x02CA, 0x02A2, 0x027C, 0x0258, 0x0238, 0x0216, 0x01F8,
    0x01DF, 0x01C2, 0x01AC, 0x0190, 0x017B, 0x0165, 0x0151, 0x013E, 0x012C, 0x011C, 0x010A, 0x00FC,
    0x00EF, 0x00E1, 0x00D6, 0x00C8, 0x00BD, 0x00B2, 0x00A8, 0x009F, 0x0096, 0x008E, 0x0085, 0x007E,
    0x0077, 0x0070, 0x006B, 0x0064, 0x005E, 0x0059, 0x0054, 0x004F, 0x004B, 0x0047, 0x0042, 0x003F,
    0x003B, 0x0038, 0x0035, 0x0032, 0x002F, 0x002C, 0x002A, 0x0027, 0x0025, 0x0023, 0x0021, 0x001F,
    0x001D, 0x001C, 0x001A, 0x0019, 0x0017, 0x0016, 0x0015, 0x0013, 0x0012, 0x0011, 0x0010, 0x000F};

// Table #2 of Pro Tracker 3.4x - 3.5x
std::array<uint16_t, 96> VTModule::PT3NoteTable_ASM = {
    0x0D10, 0x0C55, 0x0BA4, 0x0AFC, 0x0A5F, 0x09CA, 0x093D, 0x08B8, 0x083B, 0x07C5, 0x0755, 0x06EC,
    0x0688, 0x062A, 0x05D2, 0x057E, 0x052F, 0x04E5, 0x049E, 0x045C, 0x041D, 0x03E2, 0x03AB, 0x0376,
    0x0344, 0x0315, 0x02E9, 0x02BF, 0x0298, 0x0272, 0x024F, 0x022E, 0x020F, 0x01F1, 0x01D5, 0x01BB,
    0x01A2, 0x018B, 0x0174, 0x0160, 0x014C, 0x0139, 0x0128, 0x0117, 0x0107, 0x00F9, 0x00EB, 0x00DD,
    0x00D1, 0x00C5, 0x00BA, 0x00B0, 0x00A6, 0x009D, 0x0094, 0x008C, 0x0084, 0x007C, 0x0075, 0x006F,
    0x0069, 0x0063, 0x005D, 0x0058, 0x0053, 0x004E, 0x004A, 0x0046, 0x0042, 0x003E, 0x003B, 0x0037,
    0x0034, 0x0031, 0x002F, 0x002C, 0x0029, 0x0027, 0x0025, 0x0023, 0x0021, 0x001F, 0x001D, 0x001C,
    0x001A, 0x0019, 0x0017, 0x0016, 0x0015, 0x0014, 0x0012, 0x0011, 0x0010, 0x000F, 0x000E, 0x000D};

// Table #3 of Pro Tracker 3.4x - 3.5x
std::array<uint16_t, 96> VTModule::PT3NoteTable_Real = {
    0x0CDA, 0x0C22, 0x0B73, 0x0ACF, 0x0A33, 0x09A1, 0x0917, 0x0894, 0x0819, 0x07A4, 0x0737, 0x06CF,
    0x066D, 0x0611, 0x05BA, 0x0567, 0x051A, 0x04D0, 0x048B, 0x044A, 0x040C, 0x03D2, 0x039B, 0x0367,
    0x0337, 0x0308, 0x02DD, 0x02B4, 0x028D, 0x0268, 0x0246, 0x0225, 0x0206, 0x01E9, 0x01CE, 0x01B4,
    0x019B, 0x0184, 0x016E, 0x015A, 0x0146, 0x0134, 0x0123, 0x0112, 0x0103, 0x00F5, 0x00E7, 0x00DA,
    0x00CE, 0x00C2, 0x00B7, 0x00AD, 0x00A3, 0x009A, 0x0091, 0x0089, 0x0082, 0x007A, 0x0073, 0x006D,
    0x0067, 0x0061, 0x005C, 0x0056, 0x0052, 0x004D, 0x0049, 0x0045, 0x0041, 0x003D, 0x003A, 0x0036,
    0x0033, 0x0031, 0x002E, 0x002B, 0x0029, 0x0027, 0x0024, 0x0022, 0x0020, 0x001F, 0x001D, 0x001B,
    0x001A, 0x0018, 0x0017, 0x0016, 0x0014, 0x0013, 0x0012, 0x0011, 0x0010, 0x000F, 0x000E, 0x000D};

// Table #4 of IvanRochin NATURAL Cmaj/Am
std::array<uint16_t, 96> VTModule::PT3NoteTable_Natural = {
    0x0B40, 0x0A8C, 0x0A00, 0x0960, 0x0900, 0x0870, 0x07E9, 0x0780, 0x0708, 0x06C0, 0x0654, 0x0600,
    0x05A0, 0x0546, 0x0500, 0x04B0, 0x0480, 0x0438, 0x03F5, 0x03C0, 0x0384, 0x0360, 0x032A, 0x0300,
    0x02D0, 0x02A3, 0x0280, 0x0258, 0x0240, 0x021C, 0x01FA, 0x01E0, 0x01C2, 0x01B0, 0x0195, 0x0180,
    0x0168, 0x0152, 0x0140, 0x012C, 0x0120, 0x010E, 0x00FD, 0x00F0, 0x00E1, 0x00D8, 0x00CB, 0x00C0,
    0x00B4, 0x00A9, 0x00A0, 0x0096, 0x0090, 0x0087, 0x007F, 0x0078, 0x0071, 0x006C, 0x0065, 0x0060,
    0x005A, 0x0054, 0x0050, 0x004B, 0x0048, 0x0044, 0x003F, 0x003C, 0x0038, 0x0036, 0x0033, 0x0030,
    0x002D, 0x002A, 0x0028, 0x0026, 0x0024, 0x0022, 0x0020, 0x001E, 0x001C, 0x001B, 0x0019, 0x0018,
    0x0017, 0x0015, 0x0014, 0x0013, 0x0012, 0x0011, 0x0010, 0x000F, 0x000E, 0x000E, 0x000D, 0x000C};

std::array<uint16_t, 96> VTModule::CustomNoteTable = {
    0x0D10, 0x0C55, 0x0BA4, 0x0AFC, 0x0A5F, 0x09CA, 0x093D, 0x08B8, 0x083B, 0x07C5, 0x0755, 0x06EC,
    0x0688, 0x062A, 0x05D2, 0x057E, 0x052F, 0x04E5, 0x049E, 0x045C, 0x041D, 0x03E2, 0x03AB, 0x0376,
    0x0344, 0x0315, 0x02E9, 0x02BF, 0x0298, 0x0272, 0x024F, 0x022E, 0x020F, 0x01F1, 0x01D5, 0x01BB,
    0x01A2, 0x018B, 0x0174, 0x0160, 0x014C, 0x0139, 0x0128, 0x0117, 0x0107, 0x00F9, 0x00EB, 0x00DD,
    0x00D1, 0x00C5, 0x00BA, 0x00B0, 0x00A6, 0x009D, 0x0094, 0x008C, 0x0084, 0x007C, 0x0075, 0x006F,
    0x0069, 0x0063, 0x005D, 0x0058, 0x0053, 0x004E, 0x004A, 0x0046, 0x0042, 0x003E, 0x003B, 0x0037,
    0x0034, 0x0031, 0x002F, 0x002C, 0x0029, 0x0027, 0x0025, 0x0023, 0x0021, 0x001F, 0x001D, 0x001C,
    0x001A, 0x0019, 0x0017, 0x0016, 0x0015, 0x0014, 0x0012, 0x0011, 0x0010, 0x000F, 0x000E, 0x000D};

// Volume table of Pro Tracker 3.5x
std::array<std::array<uint8_t, 16>, 16> VTModule::PT3VolumeTable = {{
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01},
    {0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02, 0x02, 0x02, 0x02},
    {0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02, 0x02, 0x02, 0x02, 0x02, 0x03, 0x03, 0x03},
    {0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x02, 0x02, 0x02, 0x02, 0x03, 0x03, 0x03, 0x03, 0x04, 0x04},
    {0x00, 0x00, 0x01, 0x01, 0x01, 0x02, 0x02, 0x02, 0x03, 0x03, 0x03, 0x04, 0x04, 0x04, 0x05, 0x05},
    {0x00, 0x00, 0x01, 0x01, 0x02, 0x02, 0x02, 0x03, 0x03, 0x04, 0x04, 0x04, 0x05, 0x05, 0x06, 0x06},
    {0x00, 0x00, 0x01, 0x01, 0x02, 0x02, 0x03, 0x03, 0x04, 0x04, 0x05, 0x05, 0x06, 0x06, 0x07, 0x07},
    {0x00, 0x01, 0x01, 0x02, 0x02, 0x03, 0x03, 0x04, 0x04, 0x05, 0x05, 0x06, 0x06, 0x07, 0x07, 0x08},
    {0x00, 0x01, 0x01, 0x02, 0x02, 0x03, 0x04, 0x04, 0x05, 0x05, 0x06, 0x07, 0x07, 0x08, 0x08, 0x09},
    {0x00, 0x01, 0x01, 0x02, 0x03, 0x03, 0x04, 0x05, 0x05, 0x06, 0x07, 0x07, 0x08, 0x09, 0x09, 0x0A},
    {0x00, 0x01, 0x01, 0x02, 0x03, 0x04, 0x04, 0x05, 0x06, 0x07, 0x07, 0x08, 0x09, 0x0A, 0x0A, 0x0B},
    {0x00, 0x01, 0x02, 0x02, 0x03, 0x04, 0x05, 0x06, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0A, 0x0B, 0x0C},
    {0x00, 0x01, 0x02, 0x03, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0A, 0x0B, 0x0C, 0x0D},
    {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E},
    {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F}}};

// ---------------------------------------------------------------------------
// Small types

FamiRow FamiRow::Read(const std::vector<uint8_t>& data, size_t& offset)
{
    if (offset + Size > data.size())
        throw std::out_of_range("FamiRow::Read: past the end of the data");
    const uint8_t* p = data.data() + offset;
    FamiRow row;
    row.Note = p[0];
    row.Octave = p[1];
    row.NoteVolume = p[2];
    row.Instrument = p[3];
    row.Fx1Cmd = p[4];
    row.Fx2Cmd = p[5];
    row.Fx3Cmd = p[6];
    row.Fx4Cmd = p[7];
    row.Fx1Prm = p[8];
    row.Fx2Prm = p[9];
    row.Fx3Prm = p[10];
    row.Fx4Prm = p[11];
    offset += Size;
    return row;
}

PlaybackEventArgs::PlaybackEventArgs(int chipIndex, const SoundChip& soundChip, const vt::PlayArgs& playArgs)
    : ChipIndex(chipIndex)
{
    // Field by field, as the C# did (EnvType through its property).
    const auto& r = soundChip.AYRegisters;
    AYRegisters.ToneA = r.ToneA;
    AYRegisters.ToneB = r.ToneB;
    AYRegisters.ToneC = r.ToneC;
    AYRegisters.Noise = r.Noise;
    AYRegisters.Mixer = r.Mixer;
    AYRegisters.AmplitudeA = r.AmplitudeA;
    AYRegisters.AmplitudeB = r.AmplitudeB;
    AYRegisters.AmplitudeC = r.AmplitudeC;
    AYRegisters.Envelope = r.Envelope;
    AYRegisters.SetEnvType(r.GetEnvType());

    for (int i = 0; i < 3; i++) {
        ChannelNotes[i] = playArgs.ChannelParams[i].Note;
        ChannelTones[i] = playArgs.ChannelParams[i].Tone;
        ChannelSoundEnabled[i] = playArgs.ChannelParams[i].SoundEnabled;
    }
}

std::string PlaybackEventArgs::ToString() const
{
    return "ChipIndex=" + std::to_string(ChipIndex);
}

// ---------------------------------------------------------------------------
// Player

void VTModule::Module_SetPointer(vt::VTM* vtm, int chipIndex)
{
    VTM = vtm;
    ChipIndex = chipIndex;
}

void VTModule::Module_SetDelay(int8_t delay)
{
    PlayArgs[ChipIndex].Delay = delay;
}

void VTModule::InitTrackerParameters(bool all)
{
    WaveOutAPI::ResetAYChipEmulation(ChipIndex);

    vt::PlayArgs& pa = PlayArgs[ChipIndex];
    pa.DelayCount = 1;
    pa.PT3Noise = 0;
    pa.EnvBase = 0;
    pa.IntCount = 0;

    if (all && VTM != nullptr) {
        for (int k = 0; k < 3; k++) {
            VTM->ChannelStates[k].Sample = 1;
            VTM->ChannelStates[k].EnvelopeEnabled = false;
            VTM->ChannelStates[k].Ornament = 0;
            VTM->ChannelStates[k].Volume = 15;
        }
    }

    for (int k = 0; k < 3; k++) {
        vt::ChannelParams& cp = pa.ChannelParams[k];
        cp.SamplePosition = 0;
        cp.OrnamentPosition = 0;
        cp.SoundEnabled = false;
        cp.Note = 0;
        cp.ToneSlideCount = 0;
        cp.CurrentToneSliding = 0;
        cp.CurrentOnOff = 0;
        cp.ToneAccumulator = 0;
        cp.Tone = 0;
        cp.CurrentAmplitudeSliding = 0;
        cp.CurrentEnvelopeSliding = 0;
        cp.CurrentNoiseSliding = 0;
    }

    pa.LineIndex = 0;
}

void VTModule::Pattern_SetCurrentLine(int line)
{
    PlayArgs[ChipIndex].LineIndex = line;
}

void VTModule::Module_SetCurrentPattern(int pattern)
{
    PlayArgs[ChipIndex].PatternIndex = pattern;
    Pattern_SetCurrentLine(0);
}

void VTModule::Module_SetCurrentPosition(int position)
{
    vt::VTM& vtm = CurrentVTM();
    if (vtm.Positions.Length == 0)
        return;

    PlayArgs[ChipIndex].PositionIndex = position;
    Module_SetCurrentPattern(vtm.Positions.Value.at(position));
}

void VTModule::Module_GoNextPosition()
{
    vt::VTM& vtm = CurrentVTM();
    const auto nextPosition = static_cast<uint8_t>(PlayArgs[ChipIndex].PositionIndex + 1);
    const auto lastPosition = static_cast<uint8_t>(vtm.Positions.Length - 1);

    if (nextPosition > lastPosition) {
        if (AY::LoopAllowed || Main::LoopAllAllowed)
            Module_SetCurrentPosition(vtm.Positions.Loop);
        else
            Pattern_SetCurrentLine(0);
    } else
        Module_SetCurrentPosition(nextPosition);

    Pattern_PlayCurrentLine();
}

int VTModule::GetNoteFreq(NoteTableType noteTable, int note)
{
    return NoteTableFor(noteTable).at(note);
}

int VTModule::GetNoteByEnvelope2(NoteTableType noteTableType, int e)
{
    const auto& noteTable = NoteTableFor(noteTableType);
    int result = -1;

    for (int i = 0; i < static_cast<int>(noteTable.size()); i++) {
        const double f = noteTable[i] / 16.0;
        const int n = static_cast<int>(RoundHalfEven(f));
        if (n == e)
            return i;
    }

    // Search the nearest note
    int nearestNote = -1;
    uint16_t bestDistanceFoundYet = 0xFFFF;

    for (int i = 0; i < static_cast<int>(noteTable.size()); i++) {
        const int n = static_cast<int>(RoundHalfEven(noteTable[i] / 16.0));
        const int d = std::abs(e - n);
        if (d < bestDistanceFoundYet) {
            bestDistanceFoundYet = static_cast<uint16_t>(d);
            nearestNote = i;
        }
    }

    result = nearestNote;
    return result;
}

int VTModule::GetNoteByEnvelope(int e)
{
    if (VTM == nullptr)
        return 0;
    return GetNoteByEnvelope2(VTM->NoteTable, e);
}

int VTModule::GetNoteByTone(NoteTableType noteTableType, int tone)
{
    const auto& noteTable = NoteTableFor(noteTableType);
    int nearestNote = -1;
    int bestDistance = std::numeric_limits<int>::max();

    for (int i = 0; i < static_cast<int>(noteTable.size()); i++) {
        const int d = std::abs(tone - noteTable[i]);
        if (d < bestDistance) {
            bestDistance = d;
            nearestNote = i;
            if (d == 0)
                break;
        }
    }

    return nearestNote;
}

int VTModule::GetNoteByTone(int tone)
{
    if (VTM == nullptr)
        return -1;
    return GetNoteByTone(VTM->NoteTable, tone);
}

void VTModule::Pattern_PlayOnlyCurrentLine_GetRegisters(int& tempMixer, int chNum)
{
    uint8_t j;
    uint16_t w;
    bool globalTone, globalNoise, globalEnvelope;

    vt::VTM& vtm = CurrentVTM();
    vt::PlayArgs& pa = PlayArgs[ChipIndex];
    vt::ChannelParams& channelParams = pa.ChannelParams[chNum];
    ChannelState& channelState = vtm.ChannelStates[chNum];

    Sample* sample = vtm.Samples.at(channelState.Sample).get();
    Ornament* ornament = vtm.Ornaments.at(channelState.Ornament).get();

    if (channelParams.SoundEnabled) {
        if (sample == nullptr || channelParams.SamplePosition >= sample->Length)
            channelParams.Tone = 0;
        else {
            const SampleTick& tick = sample->Ticks.at(channelParams.SamplePosition);
            channelParams.Tone = static_cast<uint16_t>(channelParams.ToneAccumulator + tick.AddToTone);
            if (tick.Ton_Accumulation)
                channelParams.ToneAccumulator = channelParams.Tone;
        }

        if (ornament == nullptr || channelParams.OrnamentPosition >= ornament->Length)
            j = channelParams.Note;
        else
            j = static_cast<uint8_t>(channelParams.Note + ornament->Offsets.at(channelParams.OrnamentPosition));

        if (static_cast<int8_t>(j) < 0)
            j = 0;
        else if (j > 95)
            j = 95;

        w = static_cast<uint16_t>(GetNoteFreq(vtm.NoteTable, j));
        channelParams.Tone = static_cast<uint16_t>((channelParams.Tone + channelParams.CurrentToneSliding + w) & 0xFFF);

        if (channelParams.ToneSlideCount > 0) {
            channelParams.ToneSlideCount--;

            if (channelParams.ToneSlideCount == 0) {
                channelParams.CurrentToneSliding = static_cast<int16_t>(channelParams.CurrentToneSliding + channelParams.ToneSlideStep);
                channelParams.ToneSlideCount = channelParams.ToneSlideDelay;

                if (channelParams.ToneSlideType == 1) {
                    if ((channelParams.ToneSlideStep < 0 && channelParams.CurrentToneSliding <= channelParams.ToneSlideDelta) ||
                        (channelParams.ToneSlideStep >= 0 && channelParams.CurrentToneSliding >= channelParams.ToneSlideDelta)) {
                        channelParams.Note = channelParams.SlideToNote;
                        channelParams.ToneSlideCount = 0;
                        channelParams.CurrentToneSliding = 0;
                    }
                }
            }
        }

        if (sample == nullptr || channelParams.SamplePosition >= sample->Length)
            channelParams.Amplitude = 0;
        else {
            const SampleTick& tick = sample->Ticks.at(channelParams.SamplePosition);
            channelParams.Amplitude = tick.Amplitude;

            if (tick.Amplitude_Sliding) {
                if (tick.Amplitude_Slide_Up) {
                    if (channelParams.CurrentAmplitudeSliding < 15)
                        channelParams.CurrentAmplitudeSliding++;
                } else if (channelParams.CurrentAmplitudeSliding > -15)
                    channelParams.CurrentAmplitudeSliding--;
            }

            channelParams.Amplitude = static_cast<uint8_t>(channelParams.Amplitude + static_cast<uint8_t>(channelParams.CurrentAmplitudeSliding));

            if (static_cast<int8_t>(channelParams.Amplitude) < 0)
                channelParams.Amplitude = 0;
            else if (channelParams.Amplitude > 15)
                channelParams.Amplitude = 15;

            channelParams.Amplitude = PT3VolumeTable.at(channelState.Volume).at(channelParams.Amplitude);

            if (tick.Envelope_Enabled && channelState.EnvelopeEnabled)
                channelParams.Amplitude = static_cast<uint8_t>(channelParams.Amplitude | 16);

            if (!tick.Mixer_Noise) {
                j = static_cast<uint8_t>(channelParams.CurrentEnvelopeSliding + tick.Add_to_Envelope_or_Noise);

                if (tick.Envelope_or_Noise_Accumulation)
                    channelParams.CurrentEnvelopeSliding = static_cast<int8_t>(j);

                pa.AddToEnv = static_cast<int8_t>(pa.AddToEnv + static_cast<int8_t>(j));
            } else {
                pa.PT3Noise = static_cast<uint8_t>(channelParams.CurrentNoiseSliding + tick.Add_to_Envelope_or_Noise);

                if (tick.Envelope_or_Noise_Accumulation)
                    channelParams.CurrentNoiseSliding = static_cast<int8_t>(pa.PT3Noise);
            }

            if (!tick.Mixer_Ton)
                tempMixer |= 8;

            if (!tick.Mixer_Noise)
                tempMixer |= 0x40;
        }

        if (sample != nullptr) {
            channelParams.SamplePrevPosition = channelParams.SamplePosition;
            channelParams.SamplePosition++;

            if (channelParams.SamplePosition >= sample->Length)
                channelParams.SamplePosition = sample->Loop;
        }

        if (ornament != nullptr) {
            channelParams.OrnamentPosition++;

            if (channelParams.OrnamentPosition >= ornament->Length)
                channelParams.OrnamentPosition = static_cast<uint8_t>(ornament->Loop);
        }
    } else
        channelParams.Amplitude = 0;

    tempMixer >>= 1;

    if (channelParams.CurrentOnOff > 0) {
        channelParams.CurrentOnOff--;

        if (channelParams.CurrentOnOff == 0) {
            channelParams.SoundEnabled = !channelParams.SoundEnabled;
            channelParams.CurrentOnOff = channelParams.SoundEnabled ? channelParams.OnOffDelay : channelParams.OffOnDelay;
        }
    }

    if (pa.PatternIndex == -1)
        return;

    globalTone = vtm.ChannelStates[chNum].GlobalTone;
    globalNoise = vtm.ChannelStates[chNum].GlobalNoise;
    globalEnvelope = vtm.ChannelStates[chNum].GlobalEnvelope;

    if (sample != nullptr && !sample->Enabled) {
        globalTone = false;
        globalNoise = false;
        globalEnvelope = false;
    }

    if (!globalTone)
        tempMixer |= 4;

    if (!globalNoise)
        tempMixer |= 32;

    if (!globalEnvelope)
        channelParams.Amplitude &= 15;

    if ((!globalTone || !globalNoise) && ((channelParams.Amplitude & 16) == 0) && ((tempMixer & 36) == 36))
        channelParams.Amplitude = 0;
}

void VTModule::Pattern_PlayOnlyCurrentLine()
{
    vt::PlayArgs& playArgs = PlayArgs[ChipIndex];
    playArgs.IntCount++;
    playArgs.AddToEnv = 0;
    int tempMixer = 0;

    for (int k = 0; k < 3; k++)
        Pattern_PlayOnlyCurrentLine_GetRegisters(tempMixer, k);

    SoundChip& soundChip = Deref(AY::SoundChip[ChipIndex]);

    soundChip.SetMixerRegister(static_cast<uint8_t>(tempMixer));

    soundChip.AYRegisters.ToneA = playArgs.ChannelParams[0].Tone;
    soundChip.AYRegisters.ToneB = playArgs.ChannelParams[1].Tone;
    soundChip.AYRegisters.ToneC = playArgs.ChannelParams[2].Tone;

    soundChip.SetAmplitudeA(playArgs.ChannelParams[0].Amplitude);
    soundChip.SetAmplitudeB(playArgs.ChannelParams[1].Amplitude);
    soundChip.SetAmplitudeC(playArgs.ChannelParams[2].Amplitude);

    soundChip.AYRegisters.Noise = static_cast<uint8_t>((playArgs.PT3Noise + playArgs.AddToNoise) & 31);
    soundChip.AYRegisters.Envelope = static_cast<uint16_t>(playArgs.AddToEnv + playArgs.CurEnvSlide + playArgs.EnvBase);

    QueuePlaybackEvent(ChipIndex, soundChip, playArgs);

    if (playArgs.CurEnvDelay > 0) {
        playArgs.CurEnvDelay--;

        if (playArgs.CurEnvDelay == 0) {
            playArgs.CurEnvDelay = playArgs.EnvDelay;
            playArgs.CurEnvSlide = static_cast<int16_t>(playArgs.CurEnvSlide + playArgs.EnvSlideAdd);
        }
    }
}

void VTModule::Pattern_PlayCurrentLine_PatternInterpreter(int channelIndex)
{
    int toneSliding, prNote, gls;
    int channel = channelIndex;

    vt::VTM& vtm = CurrentVTM();
    vt::PlayArgs& pa = PlayArgs[ChipIndex];

    if (pa.PatternIndex == -1)
        channel = CenterChannel;

    const Pattern& pattern = pa.PatternIndex == -1 ? vtm.ReservedPattern : Ref(vtm.Patterns.at(pa.PatternIndex));
    const ChannelLine& channelLine = pattern.Lines.at(pa.LineIndex).Channel[channelIndex];
    vt::ChannelParams& cp = pa.ChannelParams.at(channel);
    ChannelState& cs = vtm.ChannelStates.at(channel);

    toneSliding = cp.CurrentToneSliding;
    prNote = cp.Note;

    if (channelLine.Note == -2) {
        cp.SoundEnabled = false;
        cp.CurrentEnvelopeSliding = 0;
        cp.ToneSlideCount = 0;
        cp.SamplePosition = 0;
        cp.OrnamentPosition = 0;
        cp.CurrentNoiseSliding = 0;
        cp.CurrentAmplitudeSliding = 0;
        cp.CurrentOnOff = 0;
        cp.CurrentToneSliding = 0;
        cp.ToneAccumulator = 0;
    } else if (channelLine.Note != -1) {
        cp.SoundEnabled = true;
        cp.Note = static_cast<uint8_t>(channelLine.Note);
        cp.CurrentEnvelopeSliding = 0;
        cp.ToneSlideCount = 0;
        cp.SamplePosition = 0;
        cp.OrnamentPosition = 0;
        cp.CurrentNoiseSliding = 0;
        cp.CurrentAmplitudeSliding = 0;
        cp.CurrentOnOff = 0;
        cp.CurrentToneSliding = 0;
        cp.ToneAccumulator = 0;
    }

    if (channelLine.Note != -1 && channelLine.Sample != 0)
        cs.Sample = channelLine.Sample;

    if (channelLine.Envelope != 0 && channelLine.Envelope != 15) {
        cs.EnvelopeEnabled = true;
        // C# read Patterns[PatternIndex] here even for the reserved pattern (-1).
        pa.EnvBase = static_cast<int16_t>(Ref(vtm.Patterns.at(pa.PatternIndex)).Lines.at(pa.LineIndex).Envelope);

        Deref(AY::SoundChip[ChipIndex]).SetEnvelopeRegister(channelLine.Envelope);

        cs.Ornament = channelLine.Ornament;
        cp.OrnamentPosition = 0;
        pa.CurEnvSlide = 0;
        pa.CurEnvDelay = 0;
    } else if (channelLine.Envelope == 15) {
        cs.EnvelopeEnabled = false;
        cs.Ornament = channelLine.Ornament;
        cp.OrnamentPosition = 0;
    } else if (channelLine.Ornament != 0) {
        cs.Ornament = channelLine.Ornament;
        cp.OrnamentPosition = 0;
    }

    if (channelLine.Volume > 0)
        cs.Volume = static_cast<uint8_t>(channelLine.Volume);

    const AdditionalCommand& ac = channelLine.AdditionalCommand;

    switch (ac.Number) {
    case 0x1:
        gls = ac.Delay;
        cp.ToneSlideDelay = static_cast<int8_t>(gls);
        if (gls == 0 && vtm.FeaturesLevel >= vt::FeaturesLevel::PT37)
            gls++;
        cp.ToneSlideCount = static_cast<int8_t>(gls);
        cp.ToneSlideStep = ac.Parameter;
        cp.ToneSlideType = 0;
        cp.CurrentOnOff = 0;
        break;
    case 0x2:
        gls = ac.Delay;
        cp.ToneSlideDelay = static_cast<int8_t>(gls);
        if (gls == 0 && vtm.FeaturesLevel >= vt::FeaturesLevel::PT37)
            gls++;
        cp.ToneSlideCount = static_cast<int8_t>(gls);
        cp.ToneSlideStep = static_cast<int16_t>(-ac.Parameter);
        cp.ToneSlideType = 0;
        cp.CurrentOnOff = 0;
        break;
    case 0x3:
        if (channelLine.Note >= 0 || (channelLine.Note != -2 && vtm.FeaturesLevel >= vt::FeaturesLevel::VTII_PT36)) {
            cp.ToneSlideDelay = static_cast<int8_t>(ac.Delay);
            cp.ToneSlideCount = cp.ToneSlideDelay;
            cp.ToneSlideStep = ac.Parameter;
            cp.ToneSlideDelta = static_cast<int16_t>(GetNoteFreq(vtm.NoteTable, cp.Note) - GetNoteFreq(vtm.NoteTable, prNote));
            cp.SlideToNote = cp.Note;
            cp.Note = static_cast<uint8_t>(prNote);

            if (vtm.FeaturesLevel >= vt::FeaturesLevel::VTII_PT36)
                cp.CurrentToneSliding = static_cast<int16_t>(toneSliding);

            if (cp.ToneSlideDelta - cp.CurrentToneSliding < 0)
                cp.ToneSlideStep = static_cast<int16_t>(-cp.ToneSlideStep);

            cp.ToneSlideType = 1;
            cp.CurrentOnOff = 0;
        }
        break;
    case 0x4:
        cp.SamplePosition = ac.Parameter;
        break;
    case 0x5:
        cp.OrnamentPosition = ac.Parameter;
        break;
    case 0x6:
        cp.OffOnDelay = static_cast<int8_t>(ac.Parameter & 15);
        cp.OnOffDelay = static_cast<int8_t>(ac.Parameter >> 4);
        cp.CurrentOnOff = cp.OnOffDelay;
        cp.ToneSlideCount = 0;
        cp.CurrentToneSliding = 0;
        break;
    case 0x9:
        pa.EnvDelay = static_cast<int8_t>(ac.Delay);
        pa.CurEnvDelay = pa.EnvDelay;
        pa.EnvSlideAdd = ac.Parameter;
        break;
    case 0xA:
        pa.EnvDelay = static_cast<int8_t>(ac.Delay);
        pa.CurEnvDelay = pa.EnvDelay;
        pa.EnvSlideAdd = static_cast<int16_t>(-ac.Parameter);
        break;
    case 0xB:
        if (ac.Parameter == 0)
            break;
        pa.Delay = static_cast<int8_t>(ac.Parameter);
        break;
    }
}

PlayLineResult VTModule::Pattern_PlayCurrentLine()
{
    vt::VTM& vtm = CurrentVTM();
    vt::PlayArgs& pa = PlayArgs[ChipIndex];

    if (pa.PatternIndex == -1) {
        pa.AddToNoise = static_cast<int8_t>(vtm.ReservedPattern.Lines.at(pa.LineIndex).Noise);
        Pattern_PlayCurrentLine_PatternInterpreter(0);
    } else {
        if (!UnlimitedDelay || !WaveOutAPI::IsPlaying)
            pa.DelayCount--;

        if (pa.DelayCount == 0) {
            const Pattern* pattern = vtm.Patterns.at(pa.PatternIndex).get();
            if (pattern == nullptr)
                return PlayLineResult::LineEnded;

            if (pa.LineIndex >= pattern->Length) {
                pa.DelayCount++;
                return PlayLineResult::PatternEnded;
            }

            pa.AddToNoise = static_cast<int8_t>(pattern->Lines.at(pa.LineIndex).Noise);

            for (int k = 0; k < 3; k++)
                Pattern_PlayCurrentLine_PatternInterpreter(k);

            pa.LineIndex++;
            pa.DelayCount = pa.Delay;
        }
    }

    Pattern_PlayOnlyCurrentLine();

    return PlayLineResult::Normal;
}

PlayLineResult VTModule::Module_PlayCurrentLine()
{
    vt::VTM& vtm = CurrentVTM();

    if (vtm.Positions.Length == 0)
        return PlayLineResult::AllPatternsEnded;

    PlayLineResult result = Pattern_PlayCurrentLine();

    if (result == PlayLineResult::PatternEnded) {
        vt::PlayArgs& pa = PlayArgs[ChipIndex];
        pa.PositionIndex++;

        if (pa.PositionIndex >= vtm.Positions.Length) {
            pa.PositionIndex = vtm.Positions.Loop;
            result = PlayLineResult::AllPatternsEnded;
        }

        pa.PatternIndex = vtm.Positions.Value.at(pa.PositionIndex);
        pa.LineIndex = 0;

        Pattern_PlayCurrentLine();
    }

    return result;
}

// ---------------------------------------------------------------------------
// Module editing helpers

void VTModule::CleanPattern(Pattern* pattern)
{
    if (pattern == nullptr)
        return;

    for (int i = 0; i < MaxPatternLength; i++) {
        Line& line = pattern->Lines[i];
        line.Envelope = 0;
        line.Noise = 0;
        line.Channel[0] = ChannelLine();
        line.Channel[1] = ChannelLine();
        line.Channel[2] = ChannelLine();
    }

    pattern->Length = DefaultPatternLength;
}

void VTModule::ValidateSample(int index, vt::VTM& vtm)
{
    if (vtm.Samples.at(index) != nullptr)
        return;

    auto sample = std::make_unique<Sample>();
    sample->Loop = 0;
    sample->Length = 1;
    sample->Enabled = true;
    sample->Ticks = {};
    vtm.Samples[index] = std::move(sample);
}

void VTModule::ValidatePattern(int index, vt::VTM& vtm)
{
    if (vtm.Patterns.at(index) != nullptr)
        return;

    vtm.Patterns[index] = std::make_unique<Pattern>();
}

bool VTModule::SGetNumber(const std::string& s, int max, int& res)
{
    res = 0;
    const std::string chars = Helpers::ToUpper(s);
    for (char c : chars) {
        if (c == '.')
            c = '0';

        if (c >= '0' && c <= '9')
            res = res * 16 + (c - '0');
        else if (c >= 'A' && c <= 'V')
            res = res * 16 + (c - 'A' + 10);
        else
            return false;
    }
    return res <= max;
}

bool VTModule::SGetDecNumber(const std::string& s, int max, int& res)
{
    res = 0;
    for (char c : s) {
        if (c == '.')
            c = '0';
        if (c < '0' || c > '9')
            return false;
        res = res * 10 + (c - '0');
    }
    return res < max;
}

bool VTModule::SGetNote(const std::string& str, int& res)
{
    const std::string s = Helpers::ToUpper(str);
    res = -2;
    if (s == "R--")
        return true;
    res++;
    if (s == "---")
        return true;

    if (s.size() != 3)
        return false;
    const int d = s[1] == '#' ? 1 : (s[1] == '-' ? 0 : -1);
    if (d == -1)
        return false;

    const int o = s[2] - '1';
    if (o < 0 || o > 7)
        return false;

    int n;
    switch (s[0]) {
    case 'C': n = 0; break;
    case 'D': n = 2; break;
    case 'E': n = 4; break;
    case 'F': n = 5; break;
    case 'G': n = 7; break;
    case 'A': n = 9; break;
    case 'B': n = 11; break;
    default: return false;
    }

    res = n + d + o * 12;
    return res < 96;
}

int VTModule::SGetNote2(const std::string& s)
{
    int res;
    return SGetNote(s, res) ? res : -2;
}

std::string VTModule::GetSampleString(const SampleTick& sl, bool vol, bool ns)
{
    std::string result;

    result = sl.Mixer_Ton ? "T" : ".";
    result += sl.Mixer_Noise ? "N" : ".";
    result += sl.Envelope_Enabled ? "E" : ".";
    result += " ";

    result += sl.AddToTone >= 0 ? "+" + X(sl.AddToTone, 3, 16) : "-" + X(-sl.AddToTone, 3);
    result += sl.Ton_Accumulation ? "^ " : "_ ";
    result += sl.Add_to_Envelope_or_Noise >= 0 ? "+" + X(sl.Add_to_Envelope_or_Noise, 2, 8) : "-" + X(-sl.Add_to_Envelope_or_Noise, 2);

    if (ns)
        result += "(" + X(sl.Add_to_Envelope_or_Noise & 31, 2) + ")";

    result += sl.Envelope_or_Noise_Accumulation ? "^ " : "_ ";
    result += X(sl.Amplitude, 0, 8);
    result += sl.Amplitude_Sliding ? (sl.Amplitude_Slide_Up ? "+" : "-") : "_";

    if (vol) {
        result += "+";
        for (int j = 1; j < 16; j++)
            Helpers::AppendChar(result, j <= sl.Amplitude ? char16_t(149) : u' ');
    }

    return result;
}

std::string VTModule::GetSampleStringForRedraw(const SampleTick& sl)
{
    std::string result;

    result += sl.Mixer_Ton ? "T" : ".";
    result += sl.Mixer_Noise ? "N" : ".";
    result += sl.Envelope_Enabled ? "E" : ".";
    result += " ";

    result += sl.AddToTone >= 0 ? "+" + X(sl.AddToTone, 3, 16) : "-" + X(-sl.AddToTone, 3);

    result += sl.Ton_Accumulation ? "  " : ". ";

    if (sl.Add_to_Envelope_or_Noise >= 0)
        result += Main::DecBaseNoiseOn ? "+" + D(sl.Add_to_Envelope_or_Noise, 2) : "+" + X(sl.Add_to_Envelope_or_Noise, 2, 8);
    else
        result += Main::DecBaseNoiseOn ? "-" + D(-sl.Add_to_Envelope_or_Noise, 2) : "-" + X(-sl.Add_to_Envelope_or_Noise, 2);

    result += Main::DecBaseNoiseOn ? "(" + D(sl.Add_to_Envelope_or_Noise & 31, 2) + ")"
                                   : "(" + X(sl.Add_to_Envelope_or_Noise & 31, 2) + ")";

    result += sl.Envelope_or_Noise_Accumulation ? "  " : ". ";
    result += X(sl.Amplitude, 0, 8);
    result += sl.Amplitude_Sliding ? " " : ".";
    result += std::string(16, ' ');

    return result;
}

std::string VTModule::Int4DToStr(int i)
{
    if (i == 0)
        return "....";
    if (i < 0x10)
        return "..." + X(i);
    if (i < 0x100)
        return ".." + X(i);
    if (i < 0x1000)
        return "." + X(i);
    return X(i);
}

std::string VTModule::Int2DToStr(int i)
{
    if (i == 0)
        return "..";
    if (i < 0x10)
        return "." + X(i);
    return X(i);
}

std::string VTModule::Int2DToDecStr(int i)
{
    if (i == 0)
        return "..";
    if (i < 10)
        return "." + D(i);
    return D(i);
}

std::string VTModule::Int1DToStr(int i)
{
    return i == 0 ? "." : X(i);
}

std::string VTModule::NoteToStr(int i)
{
    if (i == -1)
        return "---";
    if (i == -2)
        return "R--";

    const int octave = i / 12 + 1;
    if (octave < 1)
        return "C-1";
    if (octave > 8)
        return "B-8";
    return Notes[std::abs(i) % 12] + D(octave);
}

std::string VTModule::NoteToStr2(int i)
{
    if (i == -1)
        return "---";
    if (i == -2)
        return "R--";
    return Notes.at(static_cast<size_t>(i % 12)) + D(i / 12 + 1);
}

std::string VTModule::SampToStr(int i)
{
    if (i == 0)
        return ".";
    if (i < 16)
        return X(i);
    std::string r;
    Helpers::AppendChar(r, static_cast<char16_t>(i + 'A' - 10));
    return r;
}

std::string VTModule::IntsToTime(int i)
{
    if (i == 0)
        return "0:04";

    int sec = static_cast<int>(RoundHalfEven(i * 1000.0 / WaveOutAPI::InterruptFreq));
    const int min = sec / 60;
    sec = sec % 60;
    return D(min) + ":" + D(sec, 2);
}

std::string VTModule::GetOutPatternLineString(int patNum, const Pattern* patPtr, int lineNum, const std::array<int, 3>& chn,
                                              bool previous, bool decBaseLinesOn, bool decBaseNoiseOn)
{
    bool isEmpty = false;

    if (previous && (patNum < 0 || Ref(patPtr).Length - lineNum < 0))
        isEmpty = true;

    if (!previous && (patNum < 0 || lineNum > Ref(patPtr).Length - 1))
        isEmpty = true;

    if (isEmpty)
        return std::string(decBaseLinesOn ? 53 : 52, ' ');
    if (previous)
        return GetPatternLineString(patPtr, patPtr->Length - lineNum, chn, false, false, decBaseLinesOn, decBaseNoiseOn);
    return GetPatternLineString(patPtr, lineNum, chn, false, false, decBaseLinesOn, decBaseNoiseOn);
}

std::string VTModule::GetPatternLineString_Envelope2NoteText(int e)
{
    std::string result = Int4DToStr(e);

    if (!Main::EnvelopeAsNote || e == 0)
        return result;

    const int note = GetNoteByEnvelope(e);

    if (note >= 0 && note <= 60)
        result = " " + NoteToStr(note);

    return result;
}

std::string VTModule::GetPatternLineString(const Pattern* patPtr, int line, const std::array<int, 3>& chn, bool lineNums,
                                           bool separators, bool decBaseLinesOn, bool decBaseNoiseOn)
{
    std::string result;
    const std::string sep = separators ? "|" : " ";

    if (lineNums) {
        if (decBaseLinesOn)
            result = D(line, 2) + sep;
        else
            result = X(line, 2) + sep;
    } else if (decBaseLinesOn)
        result = "   " + sep;
    else
        result = "  " + sep;

    if (patPtr == nullptr) {
        if (separators)
            result += "....|..|--- .... ....|--- .... ....|--- .... ....";
        else
            result += ".... .. --- .... .... --- .... .... --- .... ....";
    } else {
        const Line& l = patPtr->Lines.at(line);
        result += GetPatternLineString_Envelope2NoteText(l.Envelope) + sep;

        if (decBaseNoiseOn)
            result += Int2DToDecStr(l.Noise);
        else
            result += Int2DToStr(l.Noise);

        for (int j1 = 0; j1 < 3; j1++) {
            const ChannelLine& c = l.Channel.at(chn[j1]);
            result += sep + NoteToStr(c.Note) + ' ';
            result += SampToStr(c.Sample);
            result += Int1DToStr(c.Envelope);
            result += Int1DToStr(c.Ornament);
            result += Int1DToStr(c.Volume) + ' ';
            result += Int1DToStr(c.AdditionalCommand.Number);
            result += Int1DToStr(c.AdditionalCommand.Delay);
            result += Int2DToStr(c.AdditionalCommand.Parameter);
        }
    }

    return result;
}

// ---------------------------------------------------------------------------
// Timing

int VTModule::GetModuleTime(const vt::VTM& vtm)
{
    int result = 0;
    int d = vtm.InitialDelay;

    for (int i = 0; i < vtm.Positions.Length; i++) {
        const int p = vtm.Positions.Value.at(i);
        const Pattern* pattern = vtm.Patterns.at(p).get();
        if (pattern == nullptr)
            result += d * DefaultPatternLength;
        else {
            for (int j = 0; j < pattern->Length; j++) {
                for (int k = 2; k >= 0; k--) {
                    const AdditionalCommand& ac = pattern->Lines.at(j).Channel[k].AdditionalCommand;
                    if (ac.Number == 11 && ac.Parameter != 0) {
                        d = ac.Parameter;
                        break;
                    }
                }
                result += d;
            }
        }
    }
    return result;
}

int VTModule::GetPositionTime(const vt::VTM& vtm, int pos, int& posDelay)
{
    int result = 0;
    int d = vtm.InitialDelay;

    for (int i = 0; i < pos; i++) {
        const int p = vtm.Positions.Value.at(i);
        const Pattern* pattern = vtm.Patterns.at(p).get();
        if (pattern == nullptr)
            result += d * DefaultPatternLength;
        else {
            for (int j = 0; j < pattern->Length; j++) {
                for (int k = 2; k >= 0; k--) {
                    const AdditionalCommand& ac = pattern->Lines.at(j).Channel[k].AdditionalCommand;
                    if (ac.Number == 11 && ac.Parameter != 0) {
                        d = ac.Parameter;
                        break;
                    }
                }
                result += d;
            }
        }
    }
    posDelay = d;
    return result;
}

int VTModule::GetPositionTimeEx(const vt::VTM& vtm, int position, int& positionDelay, int lineIndex)
{
    int result = 0;
    const int p = vtm.Positions.Value.at(position);
    const Pattern* pattern = vtm.Patterns.at(p).get();
    if (pattern == nullptr)
        result += positionDelay * lineIndex;
    else {
        for (int j = 0; j < lineIndex; j++) {
            if (j > 255)
                return result;

            for (int k = 2; k >= 0; k--) {
                const AdditionalCommand& ac = pattern->Lines[j].Channel[k].AdditionalCommand;
                if (ac.Number == 11 && ac.Parameter != 0) {
                    positionDelay = ac.Parameter;
                    break;
                }
            }
            result += positionDelay;
        }
    }
    return result;
}

void VTModule::GetTimeParams(const vt::VTM& vtm, int time, int& position, int& lineIndex)
{
    position = -1;
    lineIndex = 0;

    int delay = vtm.InitialDelay;
    int ct = 0;

    for (int i = 0; i < vtm.Positions.Length; i++) {
        const int p = vtm.Positions.Value.at(i);
        const Pattern* pattern = vtm.Patterns.at(p).get();
        if (pattern == nullptr) {
            const int tmp = delay * DefaultPatternLength;
            if (ct + tmp < time)
                ct += tmp;
            else {
                position = i;
                lineIndex = (time - ct) / delay;
                return;
            }
        } else {
            for (int j = 0; j < pattern->Length; j++) {
                if (ct >= time) {
                    position = i;
                    lineIndex = j;
                    return;
                }
                for (int k = 2; k >= 0; k--) {
                    const AdditionalCommand& ac = pattern->Lines.at(j).Channel[k].AdditionalCommand;
                    if (ac.Number == 11 && ac.Parameter != 0) {
                        delay = ac.Parameter;
                        break;
                    }
                }
                ct += delay;
            }
        }
    }
}

bool VTModule::IsSampleEmpty(const vt::VTM& vtm, int i)
{
    const Sample* sample = vtm.Samples.at(i).get();

    if (sample != nullptr) {
        if (sample->Length != 1)
            return false;
        if (sample->Loop != 0)
            return false;

        for (int j = 0; j < 64; j++) {
            const SampleTick& tick = sample->Ticks[j];
            if (tick.AddToTone != 0) return false;
            if (tick.Ton_Accumulation) return false;
            if (tick.Amplitude != 0) return false;
            if (tick.Amplitude_Sliding) return false;
            if (tick.Amplitude_Slide_Up) return false;
            if (tick.Envelope_Enabled) return false;
            if (tick.Envelope_or_Noise_Accumulation) return false;
            if (tick.Add_to_Envelope_or_Noise != 0) return false;
            if (tick.Mixer_Ton) return false;
            if (tick.Mixer_Noise) return false;
        }
    }

    return true;
}

bool VTModule::IsOrnamentEmpty(const vt::VTM& vtm, int i)
{
    const Ornament* ornament = vtm.Ornaments.at(i).get();

    if (ornament != nullptr) {
        if (ornament->Length != 1)
            return false;
        if (ornament->Loop != 0)
            return false;

        for (int j = 0; j < 255; j++)
            if (ornament->Offsets[j] != 0)
                return false;
    }

    return true;
}

void VTModule::FreeVTM(vt::VTM*& vtm)
{
    if (vtm == nullptr)
        return;

    for (auto& s : vtm->Samples)
        s.reset();
    for (auto& o : vtm->Ornaments)
        o.reset();
    for (int i = 0; i <= MaxPatternIndex; i++)
        vtm->Patterns[i].reset();

    vtm = nullptr;
}

void VTModule::FreeVTM(std::unique_ptr<vt::VTM>& vtm)
{
    vt::VTM* p = vtm.get();
    FreeVTM(p);
    vtm.reset();
}

// ---------------------------------------------------------------------------
// Text export
//
// The output reproduces the C# byte for byte, including what looks like
// bugs there, because the golden files come from it:
//  * NoteTable is written as the enum NAME ("NoteTable=ASM"), which
//    LoadModuleFromText cannot read back (it expects a number).
//  * Colors= repeats the literal text "${vtm.Positions.Colors[i]},"
//    (the C# string missed its '$'), then the value Colors[j + 1].
//  * Each sample is written on ONE line (no line break between ticks).
//  * Ornaments end with a trailing ','.
//  * [Ornament0] and [Sample0] are written, which the C# loader rejects.
//  * Pattern MaxPatternIndex (84) is never written (loop is i < 84).
//  * The 32-ornament check reads the static VTModule::VTM, not `vtm` (the
//    C# threw when it was null; here `vtm` is used then).

void VTModule::VTM2TextFile(std::ostream& textWriter, const vt::VTM& vtm, bool append, int tracksCursorXLeft,
                            std::string_view newLine, bool csharpQuirks)
{
    const bool decBaseNoiseOn = Main::DecBaseNoiseOn;
    const bool envelopeAsNode = Main::EnvelopeAsNote;
    int i, j = 0;

    auto writeLine = [&](std::string_view s) {
        textWriter << s << newLine;
    };

    Main::DecBaseNoiseOn = false;
    Main::EnvelopeAsNote = false;

    writeLine("[Module]");
    writeLine("VortexTrackerII=" + std::string(vtm.HasHeader ? "1" : "0"));
    writeLine("Version=3." + D(5 + static_cast<int>(vtm.FeaturesLevel)));
    writeLine("Title=" + vtm.Title);
    writeLine("Author=" + vtm.Author);

    if (!append)
        writeLine("ShowInfo=" + std::string(vtm.ShowInfo ? "1" : "0"));

    if (csharpQuirks)
        writeLine("NoteTable=" + NoteTableTypeName(vtm.NoteTable));
    else
        writeLine("NoteTable=" + D(static_cast<int>(vtm.NoteTable)));
    writeLine("ChipFreq=" + D(vtm.ChipFreq));
    writeLine("IntFreq=" + D(vtm.IntFreq));
    writeLine("Speed=" + D(vtm.InitialDelay));
    writeLine("Noise=HEX");
    textWriter << "PlayOrder=";

    const Position& position = vtm.Positions;

    for (i = 0; i < position.Length; i++) {
        if (i == position.Loop)
            textWriter << 'L';

        textWriter << D(position.Value.at(i));

        if (i != position.Length - 1)
            textWriter << ',';
    }

    writeLine("");

    if (csharpQuirks) {
        std::string colors;
        for (i = 0; i < vtm.Positions.Length - 1; i++) {
            colors += "${vtm.Positions.Colors[i]},";
            j = i;
        }

        colors += D(vtm.Positions.Colors.at(j + 1));
        writeLine("Colors=" + colors);
    } else {
        // the position colours, when any is set
        bool any = false;
        for (i = 0; i < vtm.Positions.Length; i++)
            any = any || vtm.Positions.Colors.at(i) != 0;
        if (any) {
            std::string colors;
            for (i = 0; i < vtm.Positions.Length; i++)
                colors += (i ? "," : "") + D(vtm.Positions.Colors.at(i));
            writeLine("Colors=" + colors);
        }
    }

    writeLine("");
    writeLine("");

    // is it the 32-ornament version?
    const vt::VTM& ornamentCheck = VTM != nullptr ? *VTM : vtm;
    int ornamentCount = 16;

    for (i = 16; i < 32; i++) {
        if (!IsOrnamentEmpty(ornamentCheck, i)) {
            ornamentCount = 32;
            break;
        }
    }

    // [Ornament0] and [Sample0] (the C# wrote them) aren't loadable
    for (i = csharpQuirks ? 0 : 1; i < ornamentCount; i++) {
        writeLine("[Ornament" + D(i) + "]");
        vt::VTM::SaveOrnament(textWriter, vtm, i, newLine, csharpQuirks);
        writeLine("");
    }

    for (i = csharpQuirks ? 0 : 1; i < 32; i++) {
        writeLine("[Sample" + D(i) + "]");
        vt::VTM::SaveSample(textWriter, vtm, i, newLine, csharpQuirks);
        writeLine("");
    }

    // the C# stopped one short and lost pattern 84
    for (i = 0; i < (csharpQuirks ? MaxPatternIndex : MaxPatternCount); i++) {
        if (vtm.Patterns[i] != nullptr) {
            writeLine("[Pattern" + D(i) + "]");
            vt::VTM::SavePattern(textWriter, vtm, i, tracksCursorXLeft, newLine);
            writeLine("");
        }
    }

    if (Helpers::Trim(vtm.Info) != "" && !append) {
        writeLine("[Info]");
        writeLine(vtm.Info);
        writeLine("[/Info]");
        writeLine("");
        writeLine("");
    }

    Main::DecBaseNoiseOn = decBaseNoiseOn;
    Main::EnvelopeAsNote = envelopeAsNode;
}

void VTModule::VTM2TextFile(const std::string& fileName, const vt::VTM& vtm, bool append, int tracksCursorXLeft,
                            std::string_view newLine, bool csharpQuirks)
{
    std::fstream file;
    if (append) {
        // FileMode.OpenOrCreate: keep the existing bytes, write from offset 0.
        file.open(fileName, std::ios::in | std::ios::out | std::ios::binary);
        if (!file.is_open())
            file.open(fileName, std::ios::out | std::ios::binary);
    } else
        file.open(fileName, std::ios::out | std::ios::trunc | std::ios::binary);

    if (!file.is_open())
        throw std::runtime_error("Could not open file: " + fileName);

    VTM2TextFile(file, vtm, append, tracksCursorXLeft, newLine, csharpQuirks);
}

} // namespace vt
