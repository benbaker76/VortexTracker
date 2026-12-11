// See Exporters.h.
//
// Faithfulness. Each export writes what the C# tracker wrote, except where
// the C# file is unusable; there the Delphi Vortex Tracker II (2.6.x,
// main.pas / CHILDWIN.pas), which the C# was ported from, is followed:
//  * PSG: the C# wrote every value with BinaryWriter.Write(int) (4 bytes)
//    and, for a changed register, the whole 14-byte register array. The
//    Delphi's bytes are written (Write(f, fByte)).
//  * ZX: the C# export cannot run (its header structs overlap byte arrays,
//    their Ind arrays are never allocated) and, past that, wrote the player
//    unrelocated, the modules from the wrong buffer offset and no padding,
//    checksums or data area. The whole of SaveforZXMenuClick is the Delphi's.
//  * SNDH: the C# read the player's three branch offsets 2 bytes too far
//    on (at 4, 8, 12 instead of 2, 6, 10). The Delphi's are used.
// The YM export (C#-only; the Delphi had none) and everything else are the
// C#'s, byte for byte.

#include "export/Exporters.h"
#include "export/Players.h"

#include <vt/AY.h>
#include <vt/Constants.h>
#include <vt/Headless.h>
#include <vt/Helpers.h>
#include <vt/PT32VTM.h>
#include <vt/SoundChip.h>
#include <vt/VTM.h>
#include <vt/VTM2PT3.h>
#include <vt/VTModule.h>
#include <vt/WaveAyumi.h>
#include <vt/WaveOutAPI.h>
#include <vt/ZXModule.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <span>

namespace exporters {

namespace {

using Bytes = std::vector<uint8_t>;

void Put16LE(Bytes& b, unsigned v)
{
    b.push_back(static_cast<uint8_t>(v));
    b.push_back(static_cast<uint8_t>(v >> 8));
}

// Delphi IntelWord(x) stored as a little-endian word: big-endian bytes
void Put16BE(Bytes& b, unsigned v)
{
    b.push_back(static_cast<uint8_t>(v >> 8));
    b.push_back(static_cast<uint8_t>(v));
}

void Put32BE(Bytes& b, uint32_t v)
{
    b.push_back(static_cast<uint8_t>(v >> 24));
    b.push_back(static_cast<uint8_t>(v >> 16));
    b.push_back(static_cast<uint8_t>(v >> 8));
    b.push_back(static_cast<uint8_t>(v));
}

// paths are UTF-8 strings
std::filesystem::path ToPath(const std::string& utf8)
{
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

std::string FromPath(const std::filesystem::path& p)
{
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

void Append(Bytes& b, std::span<const uint8_t> s) { b.insert(b.end(), s.begin(), s.end()); }

void Append(Bytes& b, const char* s)
{
    while (*s)
        b.push_back(static_cast<uint8_t>(*s++));
}

// A Delphi AnsiString's bytes: the low byte of each UTF-16 unit, as libvt
// stores the module's title in the PT3 header.
Bytes AnsiBytes(const std::string& utf8)
{
    Bytes b;
    for (char16_t c : vt::Helpers::Utf8ToUtf16(utf8))
        b.push_back(static_cast<uint8_t>(c));
    return b;
}

// .NET Encoding.ASCII.GetBytes: '?' for anything outside ASCII (one per
// character; a surrogate pair is one character).
Bytes AsciiBytes(const std::string& utf8)
{
    const std::u16string s = vt::Helpers::Utf8ToUtf16(utf8);
    Bytes b;
    for (size_t i = 0; i < s.size(); i++) {
        const char16_t c = s[i];
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF)
            i++;
        b.push_back(c < 0x80 ? static_cast<uint8_t>(c) : static_cast<uint8_t>('?'));
    }
    return b;
}

// string.IsNullOrWhiteSpace (char.IsWhiteSpace)
bool IsNullOrWhiteSpace(const std::string& utf8)
{
    for (char16_t c : vt::Helpers::Utf8ToUtf16(utf8)) {
        const bool ws = (c >= 0x09 && c <= 0x0D) || c == 0x20 || c == 0x85 || c == 0xA0 || c == 0x1680 ||
                        (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F ||
                        c == 0x205F || c == 0x3000;
        if (!ws)
            return false;
    }
    return true;
}

bool WriteFile(const std::string& path, const Bytes& data, std::string& error)
{
    std::ofstream out(ToPath(path), std::ios::binary | std::ios::trunc);
    if (!out) {
        error = "Can't write " + path;
        return false;
    }
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    out.close();
    if (!out) {
        error = "Writing " + path + " failed.";
        return false;
    }
    return true;
}

// The player runs on the caller's thread: playback stopped, the audio
// callback kept off the player state.
class PlayerSession {
public:
    explicit PlayerSession(const Chips& chips)
    {
        if (vt::WaveOutAPI::IsPlaying)
            vt::WaveOutAPI::StopPlaying();
        lock_ = vt::WaveOutAPI::LockAudio();
        vt::WaveOutAPI::Exporting = true;
        loopAllowed_ = vt::AY::LoopAllowed;
        chipCount_ = vt::AY::ChipCount;
        playing_ = vt::AY::PlayingModule;
        int n = 0;
        for (; n < static_cast<int>(chips.size()) && n < vt::MaxSoundChipCount && chips[static_cast<size_t>(n)]; n++)
            vt::AY::PlayingModule[static_cast<size_t>(n)] = chips[static_cast<size_t>(n)];
        for (int i = n; i < vt::MaxSoundChipCount; i++)
            vt::AY::PlayingModule[static_cast<size_t>(i)] = nullptr;
        vt::AY::ChipCount = n;
    }
    ~PlayerSession()
    {
        vt::AY::PlayingModule = playing_;
        vt::AY::ChipCount = chipCount_;
        vt::AY::LoopAllowed = loopAllowed_;
        vt::WaveOutAPI::Exporting = false;
    }
    PlayerSession(const PlayerSession&) = delete;
    PlayerSession& operator=(const PlayerSession&) = delete;

private:
    std::unique_lock<std::recursive_mutex> lock_;
    bool loopAllowed_ = false;
    int chipCount_ = 0;
    std::array<vt::VTM*, vt::MaxSoundChipCount> playing_{};
};

// SaveYMRegisterDump / SavePSGRegisterDump: set up and start the player
void StartDump(vt::VTM& vtm, int chip)
{
    vt::AY::PlayMode = vt::PlayModes::PlayModule;
    vt::WaveOutAPI::InitForAllTypes(true);
    vt::VTModule::Module_SetPointer(&vtm, chip);
    vt::VTModule::Module_SetDelay(static_cast<int8_t>(vtm.InitialDelay));
    vt::VTModule::Module_SetCurrentPosition(0);
}

void BeginDumpFlags()
{
    vt::WaveOutAPI::ExportLoops = 1;
    vt::AY::LoopAllowed = false;
    vt::WaveOutAPI::ExportStarted = true;
    vt::WaveOutAPI::ExportFinished = false;
}

void EndDumpFlags()
{
    vt::WaveOutAPI::ExportStarted = false;
    vt::WaveOutAPI::ExportFinished = true;
}

// Path.ChangeExtension(path, ".<n>.<ext>")
std::string NumberedName(const std::string& path, int n, const char* ext)
{
    std::filesystem::path p = ToPath(path);
    p.replace_extension("." + std::to_string(n) + ext);
    return FromPath(p);
}

std::vector<std::string> NumberedNames(const std::string& path, int chipCount, const char* ext)
{
    if (chipCount <= 1)
        return {path};
    std::vector<std::string> names;
    for (int i = 0; i < chipCount; i++)
        names.push_back(NumberedName(path, i + 1, ext));
    return names;
}

bool CheckChips(const Chips& chips, std::string& error)
{
    if (chips.empty() || !chips[0]) {
        error = "Nothing to export.";
        return false;
    }
    return true;
}

int ChipCountOf(const Chips& chips)
{
    int n = 0;
    while (n < static_cast<int>(chips.size()) && n < vt::MaxSoundChipCount && chips[static_cast<size_t>(n)])
        n++;
    return n;
}

const char* const TooBig =
    "Can't compile the module: PT3 modules are limited to 64 KiB. It can still be saved as text (.vt2).";

} // namespace

// ---- YM / PSG ---------------------------------------------------------------

namespace {

// ChildForm.SaveYMRegisterDump
Bytes DumpYm(vt::VTM& vtm, int chip)
{
    Bytes out;

    StartDump(vtm, chip);

    // WriteYmHeader
    Append(out, "YM6!LeOnArD!");
    Put32BE(out, 0);              // frames, patched below
    Put32BE(out, 0);              // attributes
    out.push_back(0);             // digidrums
    out.push_back(0);
    Put32BE(out, 1773400);        // master clock
    out.push_back(0);             // player rate
    out.push_back(50);
    Put32BE(out, 0);              // loop frame
    out.push_back(0);             // skip
    out.push_back(0);
    out.insert(out.end(), {'n', 'a', 'm', 'e', 0});
    out.insert(out.end(), {'a', 'u', 't', 'h', 'o', 'r', 0});
    out.insert(out.end(), {'c', 'o', 'm', 'm', 'e', 'n', 't', 0});

    BeginDumpFlags();
    uint32_t frames = 0;
    while (vt::VTModule::Module_PlayCurrentLine() != vt::PlayLineResult::AllPatternsEnded) {
        Append(out, vt::AY::SoundChip[static_cast<size_t>(chip)]->AYRegisters.Bytes());
        out.push_back(0);
        out.push_back(0);
        frames++;
    }
    out[12] = static_cast<uint8_t>(frames >> 24);
    out[13] = static_cast<uint8_t>(frames >> 16);
    out[14] = static_cast<uint8_t>(frames >> 8);
    out[15] = static_cast<uint8_t>(frames);

    vt::AY::ClearRegisters();
    EndDumpFlags();
    return out;
}

// ChildForm.SavePSGRegisterDump, with the Delphi's byte writes
Bytes DumpPsg(vt::VTM& vtm, int chip)
{
    Bytes out = {'P', 'S', 'G', 0x1A};
    out.resize(16, 0);

    std::array<uint8_t, 14> curr{};
    StartDump(vtm, chip);
    BeginDumpFlags();
    while (vt::VTModule::Module_PlayCurrentLine() != vt::PlayLineResult::AllPatternsEnded) {
        out.push_back(0xFF);
        const auto next = vt::AY::SoundChip[static_cast<size_t>(chip)]->AYRegisters.Bytes();
        for (int i = 0; i < 14; i++) {
            if (curr[static_cast<size_t>(i)] != next[static_cast<size_t>(i)]) {
                out.push_back(static_cast<uint8_t>(i));
                out.push_back(next[static_cast<size_t>(i)]);
            }
            curr[static_cast<size_t>(i)] = next[static_cast<size_t>(i)];
        }
    }
    EndDumpFlags();
    return out;
}

} // namespace

std::vector<std::vector<uint8_t>> RenderYm(const Chips& chips)
{
    std::vector<Bytes> files;
    if (chips.empty() || !chips[0])
        return files;
    PlayerSession session(chips);
    const int n = ChipCountOf(chips);
    for (int i = 0; i < n; i++) {
        // ChildForm.ExportYM: the lead module on chip 0, TSWindow[k] on chip k
        files.push_back(DumpYm(*chips[static_cast<size_t>(i)], i == 0 ? 0 : i - 1));
    }
    return files;
}

std::vector<std::vector<uint8_t>> RenderPsg(const Chips& chips)
{
    std::vector<Bytes> files;
    if (chips.empty() || !chips[0])
        return files;
    PlayerSession session(chips);
    const int n = ChipCountOf(chips);
    for (int i = 0; i < n; i++)
        files.push_back(DumpPsg(*chips[static_cast<size_t>(i)], i));
    return files;
}

std::vector<std::string> YmFileNames(const std::string& path, int chipCount)
{
    return NumberedNames(path, chipCount, ".ym");
}

std::vector<std::string> PsgFileNames(const std::string& path, int chipCount)
{
    return NumberedNames(path, chipCount, ".psg");
}

namespace {

bool WriteFiles(const std::vector<std::string>& names, const std::vector<Bytes>& files, std::string& error)
{
    for (size_t i = 0; i < files.size() && i < names.size(); i++)
        if (!WriteFile(names[i], files[i], error))
            return false;
    return true;
}

} // namespace

bool ExportYm(const Chips& chips, const std::string& path, std::string& error)
{
    if (!CheckChips(chips, error))
        return false;
    return WriteFiles(YmFileNames(path, ChipCountOf(chips)), RenderYm(chips), error);
}

bool ExportPsg(const Chips& chips, const std::string& path, std::string& error)
{
    if (!CheckChips(chips, error))
        return false;
    return WriteFiles(PsgFileNames(path, ChipCountOf(chips)), RenderPsg(chips), error);
}

// ---- ZX -----------------------------------------------------------------------

const char* ZxExtension(ZxFormat format)
{
    switch (format) {
    case ZxFormat::HobetaWithPlayer: return ".$c";
    case ZxFormat::HobetaModuleOnly: return ".$m";
    case ZxFormat::AyFile: return ".ay";
    case ZxFormat::Scl: return ".scl";
    case ZxFormat::Tap: return ".tap";
    }
    return ".$c";
}

namespace {

struct ZxCompiled {
    Bytes module1, module2;
    bool ts = false;
    std::span<const uint8_t> player;  // the resource: sizes, code, relocations
    int playerSize = 0, dataSize = 0;
    int totInts = 0;
};

bool CompileZx(const Chips& chips, ZxCompiled& c, std::string& error)
{
    if (!CheckChips(chips, error))
        return false;
    c.ts = ChipCountOf(chips) >= 2;
    // as Song::Save (the C# SavePT3): one compiler and one buffer
    vt::VTM2PT3 compiler;
    vt::PT3 pt3;
    Bytes data(65536);
    int size = 0;
    if (!compiler.Initialize(data, pt3, *chips[0], size)) {
        error = TooBig;
        return false;
    }
    c.module1.assign(data.begin(), data.begin() + size);
    c.totInts = vt::VTModule::GetModuleTime(*chips[0]);
    if (c.ts) {
        if (!compiler.Initialize(data, pt3, *chips[1], size)) {
            error = TooBig;
            return false;
        }
        c.module2.assign(data.begin(), data.begin() + size);
        c.totInts = std::max(c.totInts, vt::VTModule::GetModuleTime(*chips[1]));
    }
    if (c.ts)
        c.player = players::ZXTSPLAYER;
    else
        c.player = players::ZXAYPLAYER;
    c.playerSize = c.player[0] | c.player[1] << 8;
    c.dataSize = c.player[2] | c.player[3] << 8;
    return true;
}

// ExportZXForm.ShowZXStat
ZxLayout Layout(const ZxCompiled& c, const ZxOptions& o)
{
    ZxLayout l;
    l.moduleSize1 = static_cast<int>(c.module1.size());
    l.moduleSize2 = static_cast<int>(c.module2.size());
    l.playerSize = c.playerSize;
    l.dataSize = c.dataSize;
    int blockSize = l.moduleSize1 + l.moduleSize2;
    if (o.format != ZxFormat::HobetaModuleOnly)
        blockSize += c.playerSize + c.dataSize;
    else
        blockSize += 16;
    l.maxAddress = 65536 - blockSize;
    int a = o.address & 65535;
    if (a + blockSize > 65536)
        a = 65536 - blockSize;
    l.address = a;
    l.moduleLength = l.moduleSize1;
    if (l.moduleSize2 != 0)
        l.module2Length = l.moduleSize2;
    if (o.format == ZxFormat::HobetaModuleOnly) {
        l.moduleAddress = a;
        if (l.moduleSize2 != 0)
            l.module2Address = a + l.moduleSize1;
    } else {
        l.initCall = a;
        l.playCall = a + 5;
        l.muteCall = a + 8;
        l.setupByte = a + 10;
        if (l.moduleSize2 == 0)
            l.currentPosition = a + 11;
        l.variablesAddress = a + c.playerSize;
        l.variablesLength = c.dataSize;
        l.playerLength = c.playerSize;
        l.moduleAddress = a + c.playerSize + c.dataSize;
        if (l.moduleSize2 != 0)
            l.module2Address = l.moduleAddress + l.moduleSize1;
    }
    return l;
}

// The player for `address`: the resource's code with its three relocation
// tables applied (words, low bytes, high bytes of address + value), each
// ended by an offset past the code.
Bytes RelocatedPlayer(const ZxCompiled& c, int address, bool disableLoop)
{
    const int size = c.playerSize;
    Bytes pl(c.player.begin() + 4, c.player.begin() + 4 + size);
    size_t p = 4 + static_cast<size_t>(size);
    auto word = [&](size_t at) { return c.player[at] | c.player[at + 1] << 8; };
    while (word(p) < size - 1) {
        const int i = word(p);
        const int v = (pl[static_cast<size_t>(i)] | pl[static_cast<size_t>(i) + 1] << 8) + address;
        pl[static_cast<size_t>(i)] = static_cast<uint8_t>(v);
        pl[static_cast<size_t>(i) + 1] = static_cast<uint8_t>(v >> 8);
        p += 2;
    }
    p += 2;
    while (word(p) < size) {
        pl[static_cast<size_t>(word(p))] = static_cast<uint8_t>(pl[static_cast<size_t>(word(p))] + address);
        p += 2;
    }
    p += 2;
    while (word(p) < size) {
        const int i = word(p);
        p += 2;
        pl[static_cast<size_t>(i)] = static_cast<uint8_t>((word(p) + address) >> 8);
        p += 2;
    }
    if (disableLoop)
        pl[10] |= 1;
    return pl;
}

// a name field: the file name's stem, space padded
void PutName(Bytes& out, const std::string& fileName, size_t width)
{
    const std::filesystem::path p = ToPath(fileName);
    Bytes name = AnsiBytes(FromPath(p.stem()));
    name.resize(std::min(name.size(), width));
    name.resize(width, ' ');
    Append(out, name);
}

} // namespace

bool ZxPrepare(const Chips& chips, const ZxOptions& options, ZxLayout& layout, std::string& error)
{
    ZxCompiled c;
    if (!CompileZx(chips, c, error))
        return false;
    layout = Layout(c, options);
    if (options.format != ZxFormat::HobetaModuleOnly &&
        layout.moduleSize1 + layout.moduleSize2 + c.playerSize + c.dataSize > 65536) {
        error = "Size of module with player exceeds 65536 bytes.";
        return false;
    }
    return true;
}

bool BuildZx(const Chips& chips, const ZxOptions& options, const std::string& fileName, std::vector<uint8_t>& out,
             std::string& error)
{
    ZxCompiled c;
    if (!CompileZx(chips, c, error))
        return false;
    const ZxLayout l = Layout(c, options);
    const int t = static_cast<int>(options.format);
    const int addr = l.address;
    const int plsz = c.playerSize, dtsz = c.dataSize;
    const int size1 = l.moduleSize1, size2 = l.moduleSize2;

    Bytes pl;
    if (t != 1) {
        if (size1 + size2 + plsz + dtsz > 65536) {
            error = "Size of module with player exceeds 65536 bytes.";
            return false;
        }
        pl = RelocatedPlayer(c, addr, options.disableLoop);
    }

    out.clear();
    int i = size1;
    int sectLeng = 0;
    uint32_t sclSum = 0;
    switch (t) {
    case 0:
    case 1: {
        i += size2;
        i += t == 0 ? plsz + dtsz : 16;
        Bytes h;
        PutName(h, fileName, 8);
        h.push_back(t == 0 ? 'C' : 'm');
        Put16LE(h, static_cast<unsigned>(addr));
        Put16LE(h, static_cast<unsigned>(i));
        sectLeng = (i & 0xFF00) + ((i & 255) != 0 ? 0x100 : 0);
        sectLeng &= 0xFFFF;  // a word
        if (sectLeng == 0) {
            error = "Size of hobeta file exceeds 255 sectors.";
            return false;
        }
        Put16LE(h, static_cast<unsigned>(sectLeng));
        unsigned k = 0;
        for (int j = 0; j <= 14; j++)
            k += h[static_cast<size_t>(j)];
        Put16LE(h, k * 257 + 105);
        Append(out, h);
        break;
    }
    case 2: {
        const Bytes title = AnsiBytes(chips[0]->Title), author = AnsiBytes(chips[0]->Author);
        const Bytes conv = AnsiBytes(options.converter);
        const int t1 = static_cast<int>(title.size()), a1 = static_cast<int>(author.size());
        const int v1 = static_cast<int>(conv.size());
        // TAYFileHeader
        Append(out, "ZXAYEMUL");
        out.push_back(0);  // FileVersion
        out.push_back(0);  // PlayerVersion
        Put16LE(out, 0);   // PSpecialPlayer
        int j = 8 + 4 + 14 + 20 + t1 + 1;
        Put16BE(out, static_cast<unsigned>(j));  // PAuthor
        j += a1 + 1 - 2;
        Put16BE(out, static_cast<unsigned>(j));  // PMisc
        out.push_back(0);  // NumOfSongs
        out.push_back(0);  // FirstSong
        Put16LE(out, 0x200);  // PSongsStructure
        // TSongStructure
        Put16BE(out, 4 + 14 + 20);  // PSongName
        Put16LE(out, 0x200);        // PSongData
        // TSongData
        out.insert(out.end(), {0, 1, 2, 3});
        if (c.totInts > 65535)
            Put16LE(out, 65535);
        else
            Put16BE(out, static_cast<unsigned>(c.totInts));
        Put16LE(out, 0);  // FadeLength
        if (!c.ts) {
            out.push_back(0);
            out.push_back(0);
        } else {
            const int m2 = addr + plsz + dtsz + size1;
            out.push_back(static_cast<uint8_t>(m2 >> 8));
            out.push_back(static_cast<uint8_t>(m2));
        }
        Put16LE(out, 0x400);  // PPoints
        Put16LE(out, 0x800);  // PAddresses
        // TPoints
        Put16BE(out, static_cast<unsigned>(addr));      // Stek
        Put16BE(out, static_cast<unsigned>(addr));      // Init
        Put16BE(out, static_cast<unsigned>(addr + 5));  // Inter
        Put16BE(out, static_cast<unsigned>(addr));      // Adr1
        Put16BE(out, static_cast<unsigned>(plsz));      // Len1
        j = 10 + t1 + a1 + v1 + 3;
        Put16BE(out, static_cast<unsigned>(j));                        // Offs1
        Put16BE(out, static_cast<unsigned>(addr + plsz + dtsz));       // Adr2
        Put16BE(out, static_cast<unsigned>(size1 + size2));            // Len2
        Put16BE(out, static_cast<unsigned>(j - 6 + plsz));             // Offs2
        Put16LE(out, 0);                                               // Zero
        Append(out, title);
        out.push_back(0);
        Append(out, author);
        out.push_back(0);
        Append(out, conv);
        out.push_back(0);
        break;
    }
    case 3: {
        Bytes h;
        Append(h, "SINCLAIR");
        h.push_back(2);
        Append(h, c.ts ? "tsplayer" : "vtplayer");
        h.push_back('C');
        Put16LE(h, static_cast<unsigned>(addr));
        Put16LE(h, static_cast<unsigned>(plsz));
        h.push_back(static_cast<uint8_t>((plsz >> 8) + ((plsz & 255) != 0 ? 1 : 0)));
        PutName(h, fileName, 8);
        h.push_back('C');
        Put16LE(h, static_cast<unsigned>(addr + plsz + dtsz));
        const int leng2 = (size1 + size2) & 0xFFFF;
        Put16LE(h, static_cast<unsigned>(leng2));
        h.push_back(static_cast<uint8_t>((leng2 >> 8) + ((leng2 & 255) != 0 ? 1 : 0)));
        for (uint8_t b : h)
            sclSum += b;
        Append(out, h);
        for (uint8_t b : pl)
            sclSum += b;
        for (uint8_t b : c.module1)
            sclSum += b;
        for (uint8_t b : c.module2)
            sclSum += b;
        break;
    }
    case 4: {
        Bytes h;
        Put16LE(h, 19);
        h.push_back(0);  // Flag
        h.push_back(3);  // Typ: code
        Append(h, c.ts ? "tsplayer  " : "vtplayer  ");
        Put16LE(h, static_cast<unsigned>(plsz));
        Put16LE(h, static_cast<unsigned>(addr));
        Put16LE(h, 32768);
        uint8_t k = 0;
        for (int j = 2; j <= 19; j++)
            k ^= h[static_cast<size_t>(j)];
        h.push_back(k);
        Append(out, h);
        Put16LE(out, static_cast<unsigned>(2 + plsz));
        out.push_back(255);
        break;
    }
    default:
        error = "Unknown ZX format.";
        return false;
    }

    if (t != 1)
        Append(out, pl);

    switch (t) {
    case 4: {
        uint8_t k = 255;
        for (uint8_t b : pl)
            k ^= b;
        out.push_back(k);
        Bytes h;
        Put16LE(h, 19);
        h.push_back(0);
        h.push_back(3);
        PutName(h, fileName, 10);
        Put16LE(h, static_cast<unsigned>(size1 + size2));
        Put16LE(h, static_cast<unsigned>(addr + plsz + dtsz));
        Put16LE(h, 32768);
        k = 0;
        for (int j = 2; j <= 19; j++)
            k ^= h[static_cast<size_t>(j)];
        h.push_back(k);
        Append(out, h);
        Put16LE(out, static_cast<unsigned>(2 + size1 + size2));
        out.push_back(255);
        break;
    }
    case 3:
        if (plsz % 256 != 0)
            out.resize(out.size() + static_cast<size_t>(256 - plsz % 256), 0);
        break;
    case 0:
        out.resize(out.size() + static_cast<size_t>(dtsz), 0);  // the variables
        break;
    default:
        break;
    }

    Append(out, c.module1);
    if (c.ts)
        Append(out, c.module2);

    switch (t) {
    case 4: {
        uint8_t k = 255;
        for (uint8_t b : c.module1)
            k ^= b;
        for (uint8_t b : c.module2)
            k ^= b;
        out.push_back(k);
        break;
    }
    case 3: {
        const int j = (size1 + size2) % 256;
        if (j != 0)
            out.resize(out.size() + static_cast<size_t>(256 - j), 0);
        out.push_back(static_cast<uint8_t>(sclSum));
        out.push_back(static_cast<uint8_t>(sclSum >> 8));
        out.push_back(static_cast<uint8_t>(sclSum >> 16));
        out.push_back(static_cast<uint8_t>(sclSum >> 24));
        break;
    }
    case 0:
    case 1:
        if (t == 1 && c.ts) {
            vt::TSData2 ts("PT3!", "PT3!", "02TS");
            ts.Size1 = static_cast<uint16_t>(size1);
            ts.Size2 = static_cast<uint16_t>(size2);
            Append(out, ts.ToBytes());
        }
        if (sectLeng != i)
            out.resize(out.size() + static_cast<size_t>(sectLeng - i), 0);
        break;
    default:
        break;
    }
    return true;
}

bool ExportZx(const Chips& chips, const ZxOptions& options, const std::string& path, std::string& error)
{
    Bytes data;
    if (!BuildZx(chips, options, path, data, error))
        return false;
    return WriteFile(path, data, error);
}

// ---- SNDH ---------------------------------------------------------------------

bool BuildSndh(const vt::VTM& vtm, const SndhOptions& options, std::vector<uint8_t>& out, std::string& error)
{
    vt::VTM2PT3 compiler;
    vt::PT3 pt3;
    Bytes data(65536);
    int pt3Size = 0;
    if (!compiler.Initialize(data, pt3, vtm, pt3Size)) {
        error = TooBig;
        return false;
    }
    const std::span<const uint8_t> player = players::SNDHPLAYER;

    out.assign(player.begin(), player.begin() + 16);
    int hdrSize = 10;
    auto tag = [&](const char* name, const std::string& value) {
        if (IsNullOrWhiteSpace(value))
            return;
        Bytes b = AsciiBytes(value);
        b.push_back(0);
        Append(out, name);
        Append(out, b);
        hdrSize += 4 + static_cast<int>(b.size());
    };
    tag("TITL", vtm.Title);
    tag("COMM", vtm.Author);
    tag("CONV", options.converter);
    // InputQuery gave the year; Trim()
    std::string year = options.year;
    while (!year.empty() && std::isspace(static_cast<unsigned char>(year.back())))
        year.pop_back();
    year.erase(0, std::min(year.size(), year.find_first_not_of(" \t\r\n\v\f")));
    tag("YEAR", year);

    // the C# took WaveOutAPI.InterruptFreq, which follows the active module
    const int hz = static_cast<int>(vt::RoundHalfEven(vtm.IntFreq / 1000.0));
    const std::string tc = "TC" + std::to_string(hz);
    Append(out, tc.c_str());
    out.push_back(0);
    hdrSize += static_cast<int>(tc.size()) + 1;

    Append(out, "TIME");
    int duration = hz != 0 ? static_cast<int>(vt::RoundHalfEven(
                                 static_cast<double>(vt::VTModule::GetModuleTime(vtm)) / hz))
                           : 65535;
    if (duration > 65535)
        duration = 65535;
    Put16BE(out, static_cast<unsigned>(duration));
    hdrSize += 6;

    if (hdrSize & 1) {
        out.push_back(0);
        hdrSize++;
    }

    out.insert(out.end(), player.begin() + 16, player.end());
    out.insert(out.end(), data.begin(), data.begin() + pt3Size);

    // the three BRA.W at the start jump over the header, which grew
    for (int i = 0; i < 3; i++) {
        const size_t at = 2 + static_cast<size_t>(i) * 4;
        const unsigned v = ((player[at] << 8) | player[at + 1]) + static_cast<unsigned>(hdrSize);
        out[at] = static_cast<uint8_t>(v >> 8);
        out[at + 1] = static_cast<uint8_t>(v);
    }
    return true;
}

bool ExportSndh(const vt::VTM& vtm, const SndhOptions& options, const std::string& path, std::string& error)
{
    Bytes data;
    if (!BuildSndh(vtm, options, data, error))
        return false;
    return WriteFile(path, data, error);
}

// ---- WAV ----------------------------------------------------------------------

bool ExportWav(const Chips& chips, const WavOptions& options, const std::string& path, std::string& error)
{
    if (!CheckChips(chips, error))
        return false;
    // ChildForm.ExportToWavFile: the TurboSound modules that have positions
    int chipCount = 1;
    if (chips.size() > 1 && chips[1] && chips[1]->Positions.Length != 0) {
        chipCount = 2;
        if (chips.size() > 2 && chips[2] && chips[2]->Positions.Length != 0)
            chipCount = 3;
    }
    vt::VTM* lead = chips[0];

    if (vt::WaveOutAPI::IsPlaying)
        vt::WaveOutAPI::StopPlaying();
    {
        auto lock = vt::WaveOutAPI::LockAudio();
        vt::AY::ChipCount = chipCount;
        vt::AY::LoopAllowed = false;
        vt::AY::ActiveModule = lead;
        for (int i = 0; i < vt::MaxSoundChipCount; i++)
            vt::AY::PlayingModule[static_cast<size_t>(i)] = i < chipCount ? chips[static_cast<size_t>(i)] : nullptr;
        vt::AY::SetAYFreq(lead->ChipFreq);
        vt::AY::SetIntFreq(lead->IntFreq);
    }
    vt::WaveAyumi::IsYm = options.ym;
    vt::WaveAyumi::SampleRate = options.sampleRate;
    vt::WaveAyumi::BitRate = options.bits;
    vt::WaveAyumi::NumChannels = options.channels;
    vt::WaveAyumi::ExportSelected = options.exportSelected;
    vt::WaveAyumi::ExportSeparate = options.separate;
    vt::WaveAyumi::IsrStep = (lead->IntFreq / 1000.0) / options.sampleRate;
    // what SetFromAndToPosition answers when the whole song isn't wanted
    const int last = std::max(0, lead->Positions.Length - 1);
    vt::WaveAyumi::FromPosition = std::clamp(std::min(options.fromPosition, options.toPosition), 0, last);
    vt::WaveAyumi::ToPosition = std::clamp(std::max(options.fromPosition, options.toPosition), 0, last);
    vt::WaveOutAPI::ExportLoops = std::max(0, options.repeats);
    vt::Headless::BeginExport();
    try {
        vt::WaveAyumi::CreateWaveAyumi(ToPath(path));
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::exists(ToPath(path), ec)) {
        error = "The export wrote nothing.";
        return false;
    }
    return true;
}

} // namespace exporters
