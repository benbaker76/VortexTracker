// exporters:: tests (app/src/export): YM, PSG, SNDH, ZX and WAV on real
// modules, played through libvt headless.
//
//   exporters_tests [modules dir]
//
// The module tests use <dir>/Vortex Tracker II/Kristina.pt3 and
// <dir>/Turbo-Sound/BallQuest2.pt3 (the C# repo's Data/TestModules); they are
// skipped if those aren't there. The pinned hashes are of the files the C#
// tracker's export code wrote for the same modules (YM as written; PSG and
// SNDH with the fixes Exporters.cpp describes), and for ZX of files checked
// against the Delphi layout and its assembled players.

#include "export/Exporters.h"

#include <vt/AY.h>
#include <vt/AppEvents.h>
#include <vt/Headless.h>
#include <vt/Main.h>
#include <vt/ModuleLoader.h>
#include <vt/VTM.h>
#include <vt/VTModule.h>
#include <vt/WaveOutAPI.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#ifndef VT_TEST_MODULES
#define VT_TEST_MODULES ""
#endif

namespace {

int failures = 0;
int checks = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        checks++;                                                                         \
        if (!(cond)) {                                                                    \
            failures++;                                                                   \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                                 \
    } while (0)

#define CHECK_EQ(a, b)                                                                                  \
    do {                                                                                                \
        checks++;                                                                                       \
        const auto va = (a);                                                                            \
        const auto vb = (b);                                                                            \
        if (!(va == vb)) {                                                                              \
            failures++;                                                                                 \
            std::fprintf(stderr, "%s:%d: CHECK_EQ failed: %s (%llu) != %s (%llu)\n", __FILE__, __LINE__, \
                         #a, static_cast<unsigned long long>(va), #b, static_cast<unsigned long long>(vb)); \
        }                                                                                               \
    } while (0)

using Bytes = std::vector<uint8_t>;

uint64_t Fnv1a(const Bytes& b)
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint8_t x : b)
        h = (h ^ x) * 0x100000001b3ull;
    return h;
}

unsigned Le16(const Bytes& b, size_t at) { return b[at] | b[at + 1] << 8; }
uint32_t Be32(const Bytes& b, size_t at)
{
    return static_cast<uint32_t>(b[at]) << 24 | b[at + 1] << 16 | b[at + 2] << 8 | b[at + 3];
}

// ---- headless libvt, as vtcli / the golden checks set it up -----------------

void ApplyGlobals()
{
    using namespace vt;
    VTModule::FeaturesLevel = FeaturesLevel::VTII_PT36;
    VTModule::DetectFeaturesLevel = true;
    VTModule::VortexModuleHeader = true;
    VTModule::DetectModuleHeader = true;
    VTModule::UnlimitedDelay = false;
    Main::NoteTableOnLoad = static_cast<NoteTableType>(0);
    Main::DefaultChipFreq = 1750000;
    Main::DefaultIntFreq = 48828;
    Main::ManualChipFreq = 0;
    Main::GlobalVolume = 56;
    Main::GlobalVolumeMax = 64;
    Main::ChanAllocIndex = 1;
    Main::Panoram = {64, 128, 192};
    Main::LoopAllAllowed = false;
    Main::VTExit = false;
    AY::RenderEngine = 2;
    AY::DCType = 1;
    AY::DCCutOff = 3;
    AY::LoopAllowed = false;
    WaveOutAPI::IsPlaying = false;
    WaveOutAPI::ExportLoops = 0;
}

struct Song {
    std::vector<std::unique_ptr<vt::VTM>> mods;
    exporters::Chips chips() const
    {
        exporters::Chips c;
        for (auto& m : mods)
            c.push_back(m.get());
        return c;
    }
};

bool Load(const std::string& path, Song& song)
{
    using namespace vt;
    ApplyGlobals();
    song.mods.clear();
    std::unique_ptr<VTM> vtm2, vtm3;
    int cnt = 0;
    for (int iter = 0; iter < 3; iter++) {
        auto c = std::make_unique<VTM>();
        if (!ModuleLoader::LoadTrackerModule(path, iter, cnt, c, vtm2, vtm3))
            return false;
        song.mods.push_back(std::move(c));
        if (iter + 1 >= cnt)
            break;
    }
    for (auto& m : song.mods) {
        for (int i = 1; i < 32; i++) {
            if (m->Samples[i]) {
                m->Samples[i]->Enabled = true;
                for (int j = m->Samples[i]->Length; j < MaxSampleLength; j++)
                    m->Samples[i]->Ticks[j] = SampleTick{};
            }
            if (m->Ornaments[i])
                for (int j = m->Ornaments[i]->Length; j < MaxOrnamentLength; j++)
                    m->Ornaments[i]->Offsets[j] = 0;
        }
    }
    // the state after the song was played once
    AY::ChipCount = MaxSoundChipCount;
    AY::SetDefault(AY::SampleRateDefault, 2, 16);
    AY::SetSampleRate(44100);
    AY::SetBitRate(16);
    AY::SetNChans(2);
    AY::SetBuffers(WaveOutAPI::BufferLengthMsDefault, WaveOutAPI::BufferCountDefault);
    AY::ChipCount = static_cast<int>(song.mods.size());
    AY::ActiveModule = song.mods[0].get();
    for (int i = 0; i < 3; i++)
        AY::PlayingModule[i] = i < static_cast<int>(song.mods.size()) ? song.mods[i].get() : nullptr;
    AY::SetAYFreq(song.mods[0]->ChipFreq);
    AY::SetIntFreq(song.mods[0]->IntFreq);
    return true;
}

// ---- tests ------------------------------------------------------------------

void TestNames()
{
    using exporters::YmFileNames;
    CHECK(YmFileNames("/a/song.ym", 1) == std::vector<std::string>{"/a/song.ym"});
    CHECK((YmFileNames("/a/song.ym", 2) == std::vector<std::string>{"/a/song.1.ym", "/a/song.2.ym"}));
    CHECK((exporters::PsgFileNames("/a/b.c/song", 3) ==
           std::vector<std::string>{"/a/b.c/song.1.psg", "/a/b.c/song.2.psg", "/a/b.c/song.3.psg"}));
    CHECK(std::strcmp(exporters::ZxExtension(exporters::ZxFormat::Scl), ".scl") == 0);
}

// The YM frames and the PSG register changes describe the same register
// stream; the YM header is the C#'s.
void CheckYmPsgAgree(const Bytes& ym, const Bytes& psg)
{
    CHECK(std::memcmp(ym.data(), "YM6!LeOnArD!", 12) == 0);
    CHECK_EQ(Be32(ym, 22), 1773400u);
    const size_t header = 34 + 5 + 7 + 8;
    const uint32_t frames = Be32(ym, 12);
    CHECK_EQ(ym.size(), header + frames * 16u);
    CHECK(std::memcmp(psg.data(), "PSG\x1a", 4) == 0);
    uint8_t regs[14] = {};
    size_t p = 16;
    uint32_t frame = 0;
    bool same = true;
    while (p < psg.size()) {
        same = same && psg[p] == 0xFF;
        p++;
        while (p < psg.size() && psg[p] != 0xFF) {
            regs[psg[p]] = psg[p + 1];
            p += 2;
        }
        same = same && frame < frames && std::memcmp(regs, &ym[header + frame * 16u], 14) == 0 &&
               ym[header + frame * 16u + 14] == 0 && ym[header + frame * 16u + 15] == 0;
        frame++;
    }
    CHECK(same);
    CHECK_EQ(frame, frames);
}

void TestRegisterDumps(const Song& song, const std::vector<uint64_t>& ymHashes, const std::vector<uint64_t>& psgHashes)
{
    const auto playing = vt::AY::PlayingModule;
    const int chipCount = vt::AY::ChipCount;
    const auto ym = exporters::RenderYm(song.chips());
    const auto psg = exporters::RenderPsg(song.chips());
    CHECK_EQ(ym.size(), song.mods.size());
    CHECK_EQ(psg.size(), song.mods.size());
    for (size_t i = 0; i < ym.size() && i < ymHashes.size(); i++)
        CHECK_EQ(Fnv1a(ym[i]), ymHashes[i]);
    for (size_t i = 0; i < psg.size() && i < psgHashes.size(); i++)
        CHECK_EQ(Fnv1a(psg[i]), psgHashes[i]);
    for (size_t i = 0; i < ym.size() && i < psg.size(); i++)
        CheckYmPsgAgree(ym[i], psg[i]);
    // the player state the host had is back
    CHECK(vt::AY::PlayingModule == playing);
    CHECK_EQ(vt::AY::ChipCount, chipCount);
    CHECK(!vt::WaveOutAPI::Exporting);
}

void TestSndh(const Song& song, uint64_t hash)
{
    exporters::SndhOptions o;
    o.year = "2024";
    Bytes s;
    std::string error;
    CHECK(exporters::BuildSndh(*song.mods[0], o, s, error));
    CHECK_EQ(Fnv1a(s), hash);
    CHECK(std::memcmp(&s[12], "SNDH", 4) == 0);
}

// The relocated player's first bytes, from the Delphi's players assembled at
// #C000 and #C201 (ZXAYHOBETA/C000.bin, C201.bin, C000TS.bin, C201TS.bin).
void TestZx(const Song& song, bool ts, const std::string& stem, const std::vector<uint64_t>& hashes, int hashAddress,
            bool hashLoop)
{
    using namespace exporters;
    std::string error;
    const uint8_t ay000[] = {0x21, 0x6e, 0xc8, 0x18, 0x3a, 0xc3, 0xb9, 0xc4, 0x18, 0x29, 0x00};
    const uint8_t ay201[] = {0x21, 0x6f, 0xca, 0x18, 0x3a, 0xc3, 0xba, 0xc6, 0x18, 0x29, 0x00};
    const uint8_t ts000[] = {0x21, 0x0c, 0xcc, 0x18, 0x56, 0xc3, 0x7e, 0xc8, 0x18, 0x3f, 0x10};
    const uint8_t ts201[] = {0x21, 0x0d, 0xce, 0x18, 0x56, 0xc3, 0x7f, 0xca, 0x18, 0x3f, 0x10};
    for (int address : {0xC000, 0xC201}) {
        ZxOptions o;
        o.address = address;
        Bytes f;
        CHECK(BuildZx(song.chips(), o, stem + ".$c", f, error));
        const uint8_t* want = ts ? (address == 0xC000 ? ts000 : ts201) : (address == 0xC000 ? ay000 : ay201);
        CHECK(f.size() > 28 && std::memcmp(&f[17], want, 11) == 0);
        // hobeta header checksum and sector padding
        unsigned k = 0;
        for (int j = 0; j < 15; j++)
            k += f[static_cast<size_t>(j)];
        CHECK_EQ(Le16(f, 15), (k * 257 + 105) & 0xFFFF);
        CHECK_EQ(f.size(), 17 + Le16(f, 13));
        CHECK_EQ(f[8], 'C');
    }
    // the dialog's numbers
    ZxOptions o;
    o.address = 0xFFFF;
    ZxLayout l;
    CHECK(ZxPrepare(song.chips(), o, l, error));
    CHECK_EQ(l.address, l.maxAddress);
    CHECK_EQ(l.maxAddress, 65536 - (l.moduleSize1 + l.moduleSize2 + l.playerSize + l.dataSize));
    CHECK_EQ(l.moduleAddress, l.address + l.playerSize + l.dataSize);
    CHECK_EQ(l.playCall, l.address + 5);
    CHECK_EQ(ts, l.moduleSize2 != 0);

    for (int fmt = 0; fmt < 5; fmt++) {
        ZxOptions h;
        h.format = static_cast<ZxFormat>(fmt);
        h.address = hashAddress;
        h.disableLoop = hashLoop;
        Bytes f;
        CHECK(BuildZx(song.chips(), h, stem + ZxExtension(h.format), f, error));
        CHECK_EQ(Fnv1a(f), hashes[static_cast<size_t>(fmt)]);
        if (fmt == 4) {
            // every TAP block XORs to 0
            size_t p = 0;
            int blocks = 0;
            while (p + 2 <= f.size()) {
                const size_t n = Le16(f, p);
                uint8_t x = 0;
                for (size_t j = 0; j < n && p + 2 + j < f.size(); j++)
                    x ^= f[p + 2 + j];
                CHECK_EQ(x, 0);
                p += 2 + n;
                blocks++;
            }
            CHECK_EQ(blocks, 4);
            CHECK_EQ(p, f.size());
        }
        if (fmt == 2)
            CHECK(std::memcmp(f.data(), "ZXAYEMUL", 8) == 0);
    }
}

void TestWav(const Song& song, const std::filesystem::path& dir)
{
    using namespace exporters;
    std::string error;
    auto read = [](const std::filesystem::path& p) {
        std::ifstream in(p, std::ios::binary);
        return Bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    auto le32 = [](const Bytes& b, size_t at) {
        return static_cast<uint32_t>(b[at] | b[at + 1] << 8 | b[at + 2] << 16 | static_cast<uint32_t>(b[at + 3]) << 24);
    };
    WavOptions o;
    o.sampleRate = 22050;
    o.bits = 24;
    o.channels = 1;
    o.ym = false;
    const auto whole = dir / "whole.wav";
    CHECK(ExportWav(song.chips(), o, whole.string(), error));
    Bytes w = read(whole);
    CHECK(w.size() > 44);
    CHECK_EQ(Le16(w, 22), 1u);       // channels
    CHECK_EQ(le32(w, 24), 22050u);   // rate
    CHECK_EQ(Le16(w, 34), 24u);      // bits
    // positions 1..2 only: shorter than the whole song
    o.exportSelected = false;
    o.fromPosition = 1;
    o.toPosition = 2;
    const auto part = dir / "part.wav";
    CHECK(ExportWav(song.chips(), o, part.string(), error));
    Bytes p = read(part);
    CHECK(p.size() > 44 && p.size() < w.size());
}

} // namespace

int main(int argc, char** argv)
{
    vt::AppEvents::IsOnUIThread = [] { return true; };
    vt::AppEvents::Dispatcher = [](vt::AppEventArgs& e) {
        if (vt::Headless::Dispatch(e))
            return;
        if (e.EventType == vt::EventType::MessageBox)
            e.Result = 6;
        e.Complete();
    };

    TestNames();

    const std::filesystem::path dir = argc > 1 ? argv[1] : VT_TEST_MODULES;
    const auto kristina = dir / "Vortex Tracker II" / "Kristina.pt3";
    const auto ballQuest = dir / "Turbo-Sound" / "BallQuest2.pt3";
    if (!std::filesystem::exists(kristina) || !std::filesystem::exists(ballQuest)) {
        std::printf("exporters_tests: modules not found in %s; module tests skipped\n", dir.string().c_str());
    } else {
        const auto tmp = std::filesystem::temp_directory_path() / "exporters_tests";
        std::filesystem::create_directories(tmp);
        Song song;
        CHECK(Load(kristina.string(), song));
        TestRegisterDumps(song, {0x44c91f477e897f4eull}, {0x18cdb38ba9ecc45eull});
        TestSndh(song, 0x2011a8b96bed7abdull);
        TestZx(song, false, "Vortex_Tracker_II_Kristina",
               {0x6092fd7ea6dcf354ull, 0x9c83999589d3dd90ull, 0x47a7573d81e5c74dull, 0x5d95470848174722ull,
                0xe2b82292bc0bda36ull},
               0xC000, false);
        TestWav(song, tmp);

        Song ts;
        CHECK(Load(ballQuest.string(), ts));
        CHECK_EQ(ts.mods.size(), 2u);
        TestRegisterDumps(ts, {0x51337f96cf717e95ull, 0x4b9406922cb3b380ull},
                          {0xcf712271fe3c20d3ull, 0xd85d8c1a983da359ull});
        TestSndh(ts, 0x52cd966ddaa31803ull);
        TestZx(ts, true, "Turbo-Sound_BallQuest2",
               {0xacfa02268c915b73ull, 0x6f8323d22829b7d0ull, 0xb0e9e514af13ce3eull, 0xc46ce198b7f345dfull,
                0x331e28fc9520c420ull},
               0xC201, true);
        std::error_code ec;
        std::filesystem::remove_all(tmp, ec);
    }

    std::printf("exporters_tests: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
