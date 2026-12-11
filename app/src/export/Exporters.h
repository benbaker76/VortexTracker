// The tracker's File > Exports: AY/YM register dumps (.ym, .psg), the module
// with a ZX Spectrum player (hobeta, .ay, .scl, .tap), SNDH for the Atari ST,
// and WAV with the C# ExportWavOptionsForm's options.
//
// Ported from the C# tracker (ChildForm.SaveYMRegisterDump /
// SavePSGRegisterDump, MainForm.SaveForZXMenu_Click / SaveSNDHMenu_Click,
// ChildForm.ExportToWavFile). Where the C# wrote broken files the Delphi
// Vortex Tracker II it was ported from is followed instead (see
// Exporters.cpp: the PSG register writes, the whole ZX export, the SNDH
// branch offsets); everything else writes what the C# wrote.
//
// All of these drive libvt's player (static state) on the calling thread:
// they stop playback first and hold vt::WaveOutAPI::LockAudio() while the
// player runs. The host restarts playback afterwards if it wants it.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace vt {
class VTM;
}

namespace exporters {

// The open song's modules: chip 0 first, then the TurboSound chips.
using Chips = std::vector<vt::VTM*>;

// "<Product> <Version>", which the C# wrote into .ay and .sndh files.
inline constexpr const char* DefaultConverter = "Vortex Tracker 3.0.0";

// ---- YM / PSG register dumps -----------------------------------------------

// One frame per interrupt until the module ends (no loop); one dump per
// chip (file), in YmFileNames / PsgFileNames order. The modules are made the
// player's (AY::PlayingModule, AY::ChipCount), as after pressing Play in the
// C#, so each dump starts from reset player state.
// YM: the C#'s YM6 header (uninterleaved, 1773400 Hz, 50 Hz, no digidrums,
// the literal strings "name", "author", "comment", no "End!" trailer), then
// 16 bytes a frame (R0..R13, two zero bytes), the frame count patched in.
std::vector<std::vector<uint8_t>> RenderYm(const Chips& chips);
// PSG: "PSG" 1A, 12 zero bytes; per frame FF and (register, value) for each
// register that changed.
std::vector<std::vector<uint8_t>> RenderPsg(const Chips& chips);

// The files a multi-chip export writes: `path` itself for one chip,
// otherwise name.1.ym, name.2.ym, ... (name.1.psg ...).
std::vector<std::string> YmFileNames(const std::string& path, int chipCount);
std::vector<std::string> PsgFileNames(const std::string& path, int chipCount);

// Write one file per chip (names above). false with `error` on failure.
bool ExportYm(const Chips& chips, const std::string& path, std::string& error);
bool ExportPsg(const Chips& chips, const std::string& path, std::string& error);

// ---- ZX Spectrum: player + module ------------------------------------------

enum class ZxFormat {
    HobetaWithPlayer = 0,   // .$c
    HobetaModuleOnly = 1,   // .$m (no player; TurboSound: PT3 + the 02TS trailer)
    AyFile = 2,             // .ay  (ZXAYEMUL)
    Scl = 3,                // .scl (player and module as two files)
    Tap = 4,                // .tap (player and module as two blocks)
};
inline constexpr std::array<const char*, 5> ZxFormatNames = {
    "Hobeta with Player", "Hobeta without Player", ".AY-File",
    ".SCL-File (Player and Module Separately)", ".TAP-File (Player and Module Separately)"};
// ".$c", ".$m", ".ay", ".scl", ".tap"
const char* ZxExtension(ZxFormat format);

struct ZxOptions {
    ZxFormat format = ZxFormat::HobetaWithPlayer;
    int address = 0xC000;     // compilation address; lowered to fit (see ZxLayout)
    bool disableLoop = false; // sets bit 0 of the player's setup byte
    std::string converter = DefaultConverter;  // .ay "misc" string
};

// What the export dialog shows (ExportZXForm.ShowZXStat). Values are
// addresses/lengths; -1 means "----".
struct ZxLayout {
    int moduleSize1 = 0, moduleSize2 = 0;  // compiled PT3 sizes (2 = TurboSound)
    int playerSize = 0, dataSize = 0;      // the player's code and variables
    int maxAddress = 0;                    // "Compilation Address (Max)"
    int address = 0;                       // the address that will be used
    int initCall = -1, playCall = -1, muteCall = -1;
    int setupByte = -1, currentPosition = -1;
    int variablesAddress = -1, variablesLength = -1, playerLength = -1;
    int moduleAddress = 0, moduleLength = 0;
    int module2Address = -1, module2Length = -1;
};

// Compiles the module(s) (chip 0 and, for TurboSound, chip 1: the ZX
// TurboSound player plays two) and lays them out for `options`. false with
// `error` if a module doesn't compile (64K) or player + modules exceed 64K.
bool ZxPrepare(const Chips& chips, const ZxOptions& options, ZxLayout& layout, std::string& error);
// The file's bytes. `fileName` gives the names inside (hobeta, SCL, TAP):
// its stem, as the Delphi took it from the file name with the extension
// above.
bool BuildZx(const Chips& chips, const ZxOptions& options, const std::string& fileName,
             std::vector<uint8_t>& out, std::string& error);
bool ExportZx(const Chips& chips, const ZxOptions& options, const std::string& path, std::string& error);

// ---- SNDH (Atari ST) -------------------------------------------------------

struct SndhOptions {
    std::string year;  // the "Year of release" prompt; empty: no YEAR tag
    std::string converter = DefaultConverter;  // CONV tag
};
// Chip 0's module with the 68000 PT3 player. The tags: TITL, COMM (author),
// CONV, YEAR, TC<Hz>, TIME (seconds, from the module's length).
bool BuildSndh(const vt::VTM& vtm, const SndhOptions& options, std::vector<uint8_t>& out, std::string& error);
bool ExportSndh(const vt::VTM& vtm, const SndhOptions& options, const std::string& path, std::string& error);

// ---- WAV -------------------------------------------------------------------

// ExportWavOptionsForm: its combo boxes' choices, in order.
inline constexpr std::array<int, 6> WavSampleRates = {22050, 44100, 48000, 88200, 96000, 192000};
inline constexpr std::array<int, 3> WavBitDepths = {16, 24, 32};

struct WavOptions {
    int sampleRate = 44100;
    int bits = 16;        // 16, 24 or 32
    int channels = 2;     // 1 (mono) or 2
    bool ym = true;       // chip: false AY, true YM
    int repeats = 0;      // "Repeat Loop: N Times" (from the loop position)
    // "Export Selected Positions". As in the C# (WaveAyumi.PlayAll =
    // ExportSelected), checked exports the whole song; unchecked exports
    // fromPosition..toPosition, which the C# took from the positions
    // selection, or the current position if nothing was selected. The C#
    // dialog checked it whenever there was a selection.
    bool exportSelected = true;
    int fromPosition = 0, toPosition = 0;
    // "Export Each Channel to Separate File": mono, one pass per channel.
    // As in the C#, each pass writes `path` again, so the last channel's is
    // the file that remains.
    bool separate = false;
};

// Renders chip 0 and the TurboSound chips that have positions. Blocks.
// The host routes libvt's export events to vt::Headless::Dispatch while
// this runs (as for Song::ExportWav).
bool ExportWav(const Chips& chips, const WavOptions& options, const std::string& path, std::string& error);

} // namespace exporters
