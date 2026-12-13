// Tests of the plugin manager, the built-in plugins (OrGen, Logger, YmPlayer) and the
// C example plugin, with a fake host (no SDL, Slint or GL).

#include "plugins/PluginManager.h"
#include "plugins/builtin/YmPlayer.h"

#include <vt/AY.h>
#include <vt/VTModule.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#if !defined(_WIN32)
#include <dlfcn.h>
#endif

extern "C" const VtPlugin* VT_PLUGIN_CALL vt_plugin_entry(const VtHost* host, uint32_t abi);  // hello_plugin.c

using namespace plugins;

namespace {

int failures = 0;
int checks = 0;

#define CHECK(...)                                                                 \
    do {                                                                           \
        checks++;                                                                  \
        if (!(__VA_ARGS__)) {                                                      \
            failures++;                                                            \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__);     \
        }                                                                          \
    } while (0)

// The tracker, faked: ornaments and samples by (chip, index), a selection,
// and a record of what the plugins asked for.
struct FakeTracker {
    std::map<std::pair<int, int>, vt::Ornament> ornaments;
    std::map<std::pair<int, int>, vt::Sample> samples;
    std::map<int, std::vector<vt::Line>> patterns;
    VtSelection sel{};
    std::vector<std::string> statuses;
    std::vector<int> uiChanges;
    std::vector<bool> undoableWrites;
    int previews = 0;
    vt::Ornament previewed;
    int previewNote = -1;
    std::vector<uint8_t> midiOut;
    std::map<std::string, std::map<std::string, std::string>> settings;

    FakeTracker()
    {
        sel.chip_count = 1;
        sel.ornament = 1;
        sel.sample = 1;
    }

    PluginHostServices Services()
    {
        PluginHostServices s;
        s.selection = [this] { return sel; };
        s.select = [this](VtEditTarget t, int i) {
            if (t == VT_TARGET_ORNAMENT)
                sel.ornament = std::clamp(i, 1, 15);
        };
        s.readOrnament = [this](int chip, int i, vt::Ornament& o) {
            auto it = ornaments.find({chip, i});
            o = it == ornaments.end() ? vt::Ornament{} : it->second;
            if (it == ornaments.end())
                o.Length = 1;
            return chip < sel.chip_count;
        };
        s.writeOrnament = [this](int chip, int i, const vt::Ornament& o, bool undoable) {
            ornaments[{chip, i}] = o;
            undoableWrites.push_back(undoable);
            return true;
        };
        s.readSample = [this](int chip, int i, vt::Sample& o) {
            o = samples[{chip, i}];
            return true;
        };
        s.writeSample = [this](int chip, int i, const vt::Sample& o, bool undoable) {
            samples[{chip, i}] = o;
            undoableWrites.push_back(undoable);
            return true;
        };
        s.patternLength = [this](int, int p) { return patterns.count(p) ? static_cast<int>(patterns[p].size()) : 0; };
        s.readPatternLine = [this](int, int p, int line, vt::Line& out) {
            if (!patterns.count(p) || line >= static_cast<int>(patterns[p].size()))
                return false;
            out = patterns[p][static_cast<size_t>(line)];
            return true;
        };
        s.writePatternLines = [this](int, int p, int first, const std::vector<vt::Line>& lines, bool undoable) {
            auto& pat = patterns[p];
            if (pat.size() < first + lines.size())
                pat.resize(first + lines.size());
            std::copy(lines.begin(), lines.end(), pat.begin() + first);
            undoableWrites.push_back(undoable);
            return true;
        };
        s.previewOrnament = [this](const vt::Ornament& o, int note, int) {
            previews++;
            previewed = o;
            previewNote = note;
        };
        s.status = [this](const std::string& m) { statuses.push_back(m); };
        s.midiSend = [this](const uint8_t* b, size_t n) { midiOut.insert(midiOut.end(), b, b + n); };
        s.uiChanged = [this](int i) { uiChanges.push_back(i); };
        s.getSetting = [this](const std::string& p, const std::string& k, std::string& v) {
            auto it = settings[p].find(k);
            if (it == settings[p].end())
                return false;
            v = it->second;
            return true;
        };
        s.setSetting = [this](const std::string& p, const std::string& k, const char* v) {
            if (v)
                settings[p][k] = v;
            else
                settings[p].erase(k);
        };
        return s;
    }
};

int ParamIndex(const PluginUi& ui, const std::string& label)
{
    for (size_t i = 0; i < ui.params.size(); ++i)
        if (ui.params[i].label == label)
            return static_cast<int>(i);
    return -1;
}

void TestRegistry()
{
    FakeTracker t;
    PluginManager pm(t.Services());
    pm.RegisterBuiltins();
    CHECK(pm.Count() == 3);
    const int orgen = pm.Find("OrGen");
    CHECK(orgen >= 0);
    CHECK(pm.Find("Logger") >= 0);
    CHECK(pm.Find("YmPlayer") >= 0);
    CHECK(pm.Find("Nope") == -1);
    CHECK(pm.Info(orgen).builtin);
    CHECK(pm.Info(orgen).type == VT_PLUGIN_ORNAMENT_EDITOR);
    CHECK(std::string(TypeName(pm.Info(orgen).type)) == "Ornament editor");
    CHECK(!pm.Info(orgen).version.empty());
    CHECK(!pm.Enabled(orgen));
    CHECK(!pm.HasPanel(orgen));  // not without an instance
    // the same name twice
    CHECK(!pm.RegisterBuiltin(vt_builtin_orgen_entry));
    CHECK(pm.Count() == 3);

    // enabled names: kept for plugins that aren't there
    pm.SetEnabledNames({"OrGen", "Missing"});
    CHECK(pm.Enabled(orgen));
    CHECK(!pm.Enabled(pm.Find("Logger")));
    CHECK(pm.HasPanel(orgen));
    auto names = pm.EnabledNames();
    CHECK(names.size() == 2 && names[0] == "OrGen" && names[1] == "Missing");
    pm.SetEnabled(orgen, false);
    CHECK(!pm.Enabled(orgen));
    names = pm.EnabledNames();
    CHECK(names.size() == 1 && names[0] == "Missing");
    pm.SetEnabled(pm.Find("Logger"), true);
    CHECK(PluginManager::JoinNames(pm.EnabledNames()) == "Missing;Logger");
    auto split = PluginManager::SplitNames("A;;B;");
    CHECK(split.size() == 2 && split[0] == "A" && split[1] == "B");
    CHECK(PluginManager::SplitNames("").empty());

    // enabled before registration: created as it is added
    FakeTracker t2;
    PluginManager pm2(t2.Services());
    pm2.SetEnabledNames({"Logger"});
    pm2.RegisterBuiltins();
    CHECK(pm2.Enabled(pm2.Find("Logger")));
    CHECK(!pm2.Enabled(pm2.Find("OrGen")));
}

const VtPlugin* VT_PLUGIN_CALL FutureEntry(const VtHost*, uint32_t)
{
    static VtPlugin p{};
    p.size = sizeof(VtPlugin);
    p.abi_version = VT_PLUGIN_ABI_VERSION + 1;
    p.name = "Future";
    return &p;
}

const VtPlugin* VT_PLUGIN_CALL RefusingEntry(const VtHost*, uint32_t) { return nullptr; }

void TestAbiChecks()
{
    FakeTracker t;
    PluginManager pm(t.Services());
    CHECK(!pm.RegisterBuiltin(FutureEntry));
    CHECK(!pm.RegisterBuiltin(RefusingEntry));
    CHECK(!pm.RegisterBuiltin(nullptr));
    CHECK(pm.Count() == 0);
    const VtHost* h = pm.Host();
    CHECK(h->size == sizeof(VtHost));
    CHECK(h->abi_version == VT_PLUGIN_ABI_VERSION);
    CHECK(VT_HOST_HAS(h, ui_changed));
    // a plugin's view of an older, smaller host
    VtHost old = *h;
    old.size = static_cast<uint32_t>(offsetof(VtHost, status));
    CHECK(VT_HOST_HAS(&old, read_ornament));
    CHECK(!VT_HOST_HAS(&old, midi_send));
    CHECK(vt_builtin_orgen_entry(&old, VT_PLUGIN_ABI_VERSION) == nullptr);
}

void TestConversions()
{
    vt::Ornament o;
    o.Length = 3;
    o.Loop = 1;
    o.Offsets[0] = -5;
    o.Offsets[2] = 12;
    VtOrnament c;
    ToC(o, c);
    CHECK(c.length == 3 && c.loop == 1 && c.offsets[0] == -5 && c.offsets[2] == 12);
    c.length = 0;  // out of range: clamped
    c.loop = 9;
    vt::Ornament back;
    FromC(c, back);
    CHECK(back.Length == 1 && back.Loop == 0 && back.Offsets[2] == 12);

    vt::Sample s;
    s.Length = 2;
    s.Loop = 1;
    s.Ticks[1].AddToTone = -300;
    s.Ticks[1].Amplitude = 13;
    s.Ticks[1].Mixer_Noise = true;
    s.Ticks[0].Add_to_Envelope_or_Noise = -3;
    VtSample cs;
    ToC(s, cs);
    vt::Sample s2;
    FromC(cs, s2);
    CHECK(s2.Length == 2 && s2.Loop == 1 && s2.Ticks[1].AddToTone == -300 && s2.Ticks[1].Amplitude == 13);
    CHECK(s2.Ticks[1].Mixer_Noise && !s2.Ticks[1].Mixer_Ton && s2.Ticks[0].Add_to_Envelope_or_Noise == -3);

    vt::Line l;
    l.Envelope = 0x1234;
    l.Noise = 7;
    l.Channel[1].Note = 48;
    l.Channel[1].Sample = 3;
    l.Channel[1].Ornament = 2;
    l.Channel[1].Volume = 15;
    l.Channel[1].AdditionalCommand = {1, 2, 3};
    l.Channel[2].Note = -2;
    VtPatternLine cl;
    ToC(l, cl);
    vt::Line l2;
    FromC(cl, l2);
    CHECK(l2.Envelope == 0x1234 && l2.Noise == 7 && l2.Channel[1].Note == 48 && l2.Channel[1].Sample == 3);
    CHECK(l2.Channel[1].AdditionalCommand.Number == 1 && l2.Channel[1].AdditionalCommand.Parameter == 3);
    CHECK(l2.Channel[2].Note == -2 && l2.Channel[0].Note == -1);
}

void TestHostTable()
{
    FakeTracker t;
    t.patterns[0].resize(4);
    t.patterns[0][2].Channel[0].Note = 30;
    PluginManager pm(t.Services());
    const VtHost* h = pm.Host();

    VtPatternLine lines[8];
    CHECK(h->pattern_length(h, 0, 0) == 4);
    CHECK(h->pattern_length(h, 0, 5) == 0);
    CHECK(h->read_pattern_lines(h, 0, 0, 1, 8, lines) == 3);  // stops at the end
    CHECK(lines[1].channel[0].note == 30);
    lines[0].channel[2].note = 40;
    h->snapshot(h, VT_TARGET_PATTERN, 0, 0);
    CHECK(h->write_pattern_lines(h, 0, 0, 3, 1, lines) == 1);
    CHECK(t.patterns[0][3].Channel[2].Note == 40);
    CHECK(t.undoableWrites.back());
    // a write without a snapshot isn't undoable; the snapshot is used once
    CHECK(h->write_pattern_lines(h, 0, 0, 3, 1, lines) == 1);
    CHECK(!t.undoableWrites.back());
    // a snapshot of another item doesn't count
    h->snapshot(h, VT_TARGET_ORNAMENT, 0, 2);
    VtOrnament o{};
    o.length = 2;
    o.offsets[1] = 3;
    CHECK(h->write_ornament(h, 0, 1, &o));
    CHECK(!t.undoableWrites.back());
    CHECK(h->write_ornament(h, 0, 2, &o));
    CHECK(t.undoableWrites.back());
    CHECK(t.ornaments[{0, 2}].Offsets[1] == 3);

    VtSample s{};
    CHECK(h->read_sample(h, 0, 4, &s));
    s.length = 5;
    s.ticks[4].amplitude = 9;
    CHECK(h->write_sample(h, 0, 4, &s));
    CHECK(t.samples[{0, 4}].Length == 5 && t.samples[{0, 4}].Ticks[4].Amplitude == 9);

    const uint8_t on[3] = {0x90, 60, 100};
    h->midi_send(h, on, 3);
    CHECK(t.midiOut.size() == 3 && t.midiOut[0] == 0x90);
    h->status(h, "hi");
    CHECK(t.statuses.size() == 1 && t.statuses[0] == "hi");

    VtSelection sel{};
    t.sel.ornament = 7;
    t.sel.chip_count = 2;
    h->get_selection(h, &sel);
    CHECK(sel.ornament == 7 && sel.chip_count == 2);

    // empty services: the calls fail quietly
    PluginManager none({});
    const VtHost* n = none.Host();
    CHECK(!n->read_ornament(n, 0, 1, &o));
    CHECK(!n->write_ornament(n, 0, 1, &o));
    CHECK(n->pattern_length(n, 0, 0) == 0);
    n->status(n, "x");
    n->preview_note(n, 1, 1, 1);
    n->get_selection(n, &sel);
    CHECK(sel.chip_count == 1 && sel.ornament == 1);
}

int KindIndex(const PluginUi& ui, VtParamKind kind)
{
    for (size_t i = 0; i < ui.params.size(); ++i)
        if (ui.params[i].kind == kind)
            return static_cast<int>(i);
    return -1;
}

// OrGen's grid cell of step i (8 x 8, column by column)
std::string GridCell(const PluginUi& ui, int step)
{
    const int g = KindIndex(ui, VT_PARAM_GRID);
    const size_t cell = static_cast<size_t>((step % 8) * 8 + step / 8);
    return g < 0 || cell >= ui.params[static_cast<size_t>(g)].options.size()
               ? std::string()
               : ui.params[static_cast<size_t>(g)].options[cell];
}

std::string SideText(const PluginUi& ui, const std::string& prefix)
{
    for (const auto& p : ui.params)
        if (p.side && p.text.rfind(prefix, 0) == 0)
            return p.text;
    return {};
}

void TestOrGen()
{
    FakeTracker t;
    vt::Ornament start;
    start.Length = 2;
    start.Loop = 0;
    start.Offsets[0] = 0;
    start.Offsets[1] = 12;
    t.ornaments[{0, 3}] = start;
    t.sel.ornament = 3;

    PluginManager pm(t.Services());
    pm.RegisterBuiltins();
    const int g = pm.Find("OrGen");
    CHECK(pm.SetEnabled(g, true));
    pm.OpenPanel(g);
    CHECK(pm.Info(g).panelOpen);
    CHECK(!t.uiChanges.empty() && t.uiChanges.back() == g);

    PluginUi ui;
    CHECK(pm.Describe(g, ui));
    CHECK(ui.title.find("Ornament 3") != std::string::npos);
    CHECK(ui.preview.empty());
    // the C# toolbar: Back, Clear | Load, Save | Previous, Play, Next
    const int back = ParamIndex(ui, "Back"), clear = ParamIndex(ui, "Clear");
    const int load = ParamIndex(ui, "Load Ornament"), save = ParamIndex(ui, "Save Ornament");
    const int prev = ParamIndex(ui, "Previous Ornament"), play = ParamIndex(ui, "Play Ornament");
    const int next = ParamIndex(ui, "Next Ornament");
    CHECK(back >= 0 && clear >= 0 && load >= 0 && save >= 0 && prev >= 0 && play >= 0 && next >= 0);
    CHECK(ui.params[static_cast<size_t>(back)].kind == VT_PARAM_TOOL && ui.params[static_cast<size_t>(back)].text == "back");
    CHECK(ui.params[static_cast<size_t>(load)].separator && ui.params[static_cast<size_t>(prev)].separator);
    const int keys = KindIndex(ui, VT_PARAM_KEYBOARD);
    CHECK(keys >= 0 && ui.params[static_cast<size_t>(keys)].min == 0 && ui.params[static_cast<size_t>(keys)].max == 59);
    // C-3 is the base key: a cyan mark
    CHECK(std::find(ui.params[static_cast<size_t>(keys)].options.begin(), ui.params[static_cast<size_t>(keys)].options.end(),
                    "24 #00FFFF") != ui.params[static_cast<size_t>(keys)].options.end());
    const int grid = KindIndex(ui, VT_PARAM_GRID);
    CHECK(grid >= 0 && ui.params[static_cast<size_t>(grid)].options.size() == 64 && ui.params[static_cast<size_t>(grid)].step == 8);
    // the loaded ornament: both steps in the loop, step 2 the next one
    CHECK(GridCell(ui, 0) == "00|+00\thi");
    CHECK(GridCell(ui, 1) == "01|+12\thi");
    CHECK(GridCell(ui, 2) == "02|+00\tmark");
    CHECK(GridCell(ui, 3) == "03|+00");
    CHECK(SideText(ui, "Base key") == "Base key: C-3");
    CHECK(SideText(ui, "Length") == "Length: #02 Loop: #00");

    // Clear: written at once (one step of +00 in the module), one undo step
    pm.Button(g, clear);
    pm.Describe(g, ui);
    CHECK(GridCell(ui, 0) == "00|+00\tmark");
    CHECK(!ui.params[static_cast<size_t>(back)].enabled);
    CHECK(t.undoableWrites.size() == 1 && t.undoableWrites[0]);
    CHECK(t.ornaments[{0, 3}].Length == 1 && t.ornaments[{0, 3}].Offsets[0] == 0);

    // a major arpeggio from C-3 with the left button: C, E, G
    pm.ParamChanged(g, keys, 24, "left");
    pm.ParamChanged(g, keys, 28, "left");
    pm.ParamChanged(g, keys, 31, "left");
    pm.ParamChanged(g, keys, 13, "left");  // C#2: below the base
    pm.Describe(g, ui);
    CHECK(GridCell(ui, 3) == "03|-11\thi");
    CHECK(SideText(ui, "Offset to") == "Offset to: C#2");
    pm.Button(g, back);                    // ... taken off again
    pm.ParamChanged(g, grid, 8);           // the cell of step 1: the loop
    pm.Describe(g, ui);
    CHECK(GridCell(ui, 0) == "00|+00");    // before the loop
    CHECK(GridCell(ui, 1) == "01|+04\thi");
    CHECK(GridCell(ui, 2) == "02|+07\thi");
    CHECK(GridCell(ui, 3) == "03|+00\tmark");
    CHECK(SideText(ui, "Length") == "Length: #03 Loop: #01");
    // each change was written, an undo step each
    const vt::Ornament& w = t.ornaments[{0, 3}];
    CHECK(w.Length == 3 && w.Loop == 1);
    CHECK(w.Offsets[0] == 0 && w.Offsets[1] == 4 && w.Offsets[2] == 7);
    CHECK(t.undoableWrites.size() == 7);  // Clear, 4 keys, Back, the loop

    // the right button sets the base key: a step below it
    pm.ParamChanged(g, keys, 36, "right");
    pm.ParamChanged(g, keys, 29, "left");  // F-3
    pm.Describe(g, ui);
    CHECK(SideText(ui, "Base key") == "Base key: C-4");
    CHECK(GridCell(ui, 3) == "03|-07\thi");

    // Play previews it on the base key
    pm.Button(g, play);
    CHECK(t.previews == 1);
    CHECK(t.previewNote == 36);
    CHECK(t.previewed.Length == 4 && t.previewed.Offsets[3] == -7);

    // the module's ornament changed elsewhere (undo, a file): followed
    t.ornaments[{0, 3}].Length = 1;
    t.ornaments[{0, 3}].Offsets[0] = 9;
    pm.Describe(g, ui);
    CHECK(GridCell(ui, 0) == "00|+09\thi" && GridCell(ui, 1) == "01|+00\tmark");

    // Next / Previous show the module's ornaments
    t.ornaments[{0, 4}].Length = 1;
    t.ornaments[{0, 4}].Offsets[0] = 5;
    pm.Button(g, next);
    CHECK(t.sel.ornament == 4);
    pm.Describe(g, ui);
    CHECK(ui.title.find("Ornament 4") != std::string::npos);
    CHECK(GridCell(ui, 0) == "00|+05\thi");
    pm.Button(g, prev);
    CHECK(t.sel.ornament == 3);

    // 64 steps at most (the C# grid); the C# shows the length as #3F then
    for (int i = 0; i < 70; ++i)
        pm.ParamChanged(g, keys, 24, "left");
    pm.Describe(g, ui);
    CHECK(SideText(ui, "Length").rfind("Length: #3F", 0) == 0);
    CHECK(t.ornaments[{0, 3}].Length == 64);

    pm.ClosePanel(g);
    CHECK(!pm.Info(g).panelOpen);
    const size_t changes = t.uiChanges.size();
    pm.ParamChanged(g, keys, 10, "right");  // no refresh for a closed panel
    CHECK(t.uiChanges.size() == changes);
}

void TestLoggerEvents()
{
    FakeTracker t;
    PluginManager pm(t.Services());
    pm.RegisterBuiltins();
    const int l = pm.Find("Logger");
    pm.SetEnabled(l, true);
    // nothing subscribed while its panel is closed: events are dropped
    CHECK(pm.WantedEvents() == 0);
    const uint8_t on[3] = {0x90, 0x3C, 0x64};
    pm.PostMidi(on, 3, 0.0);
    pm.OpenPanel(l);
    CHECK((pm.WantedEvents() & VT_EVENT_BIT(VT_EVENT_MIDI_IN)) != 0);
    CHECK((pm.WantedEvents() & VT_EVENT_BIT(VT_EVENT_REGISTERS)) == 0);
    pm.Pump();
    PluginUi ui;
    pm.Describe(l, ui);
    CHECK(ui.preview.empty());

    t.uiChanges.clear();
    pm.PostMidi(on, 3, 0.5);
    std::array<uint8_t, 14> regs{};
    regs[7] = 0x38;
    pm.PostRegisters(vt::RegisterEventArgs(0, regs, 20000, 0));  // not subscribed
    pm.Post(VT_EVENT_PLAY_STARTED);
    CHECK(t.uiChanges.empty());  // only in Pump
    pm.Pump();
    CHECK(t.uiChanges.size() == 1 && t.uiChanges[0] == l);
    pm.Describe(l, ui);
    CHECK(ui.preview.find("MidiMessageEvent: 90 3C 64") != std::string::npos);
    CHECK(ui.preview.find("PlayStarted") != std::string::npos);
    CHECK(ui.preview.find("RegisterEvent") == std::string::npos);

    // subscribe to registers
    pm.ParamChanged(l, ParamIndex(ui, "Register events"), 1);
    CHECK((pm.WantedEvents() & VT_EVENT_BIT(VT_EVENT_REGISTERS)) != 0);
    pm.PostRegisters(vt::RegisterEventArgs(1, regs, 20000, 0));
    vt::PlaybackEventArgs pb;
    pb.ChipIndex = 1;
    pm.PostPlayback(pb);  // not subscribed
    pm.Pump();
    pm.Describe(l, ui);
    CHECK(ui.preview.find("RegisterEvent: ChipIndex=1 00 00 00 00 00 00 00 38") != std::string::npos);
    CHECK(ui.preview.find("PlaybackEvent") == std::string::npos);
    pm.ParamChanged(l, ParamIndex(ui, "Playback events"), 1);
    pm.PostPlayback(pb);
    pm.Pump();
    pm.Describe(l, ui);
    CHECK(ui.preview.find("PlaybackEvent: ChipIndex=1") != std::string::npos);

    pm.Button(l, ParamIndex(ui, "Clear"));
    pm.Describe(l, ui);
    CHECK(ui.preview.empty());

    // a flood is bounded
    for (int i = 0; i < 10000; ++i)
        pm.PostMidi(on, 3, 0);
    pm.Pump();
    pm.Describe(l, ui);
    CHECK(std::count(ui.preview.begin(), ui.preview.end(), '\n') == 200);

    pm.ClosePanel(l);
    CHECK(pm.WantedEvents() == 0);
    // disabling drops the subscription too
    pm.OpenPanel(l);
    CHECK(pm.WantedEvents() != 0);
    pm.SetEnabled(l, false);
    CHECK(pm.WantedEvents() == 0);
    CHECK(!pm.Info(l).panelOpen);
}

// The C example through a fake loader (its entry is linked in).
void TestNativeFake()
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "vt_plugins_test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const std::string ext = NativeExtension();
    std::ofstream(dir / ("hello" + ext)) << "x";
    std::ofstream(dir / ("broken" + ext)) << "x";
    std::ofstream(dir / ("nosymbol" + ext)) << "x";
    std::ofstream(dir / "readme.txt") << "x";

    static int token = 0;
    int opened = 0, closed = 0;
    NativeLoader loader;
    loader.open = [&](const std::string& path, std::string& error) -> void* {
        if (path.find("broken") != std::string::npos) {
            error = "bad file";
            return nullptr;
        }
        opened++;
        return path.find("hello") != std::string::npos ? static_cast<void*>(&token) : static_cast<void*>(&opened);
    };
    loader.symbol = [&](void* lib, const char* name) -> void* {
        if (lib == &token && std::string(name) == VT_PLUGIN_ENTRY_NAME)
            return reinterpret_cast<void*>(&vt_plugin_entry);
        return nullptr;
    };
    loader.close = [&](void*) { closed++; };

    FakeTracker t;
    t.ornaments[{0, 1}].Length = 2;
    t.ornaments[{0, 1}].Offsets[1] = 3;
    {
        PluginManager pm(t.Services(), loader);
        pm.RegisterBuiltins();
        std::vector<std::string> errors;
        CHECK(pm.Discover(dir.string(), &errors) == 1);
        CHECK(errors.size() == 2);
        CHECK(opened == 2 && closed == 1);  // nosymbol closed again
        const int h = pm.Find("Hello");
        CHECK(h >= 0);
        CHECK(!pm.Info(h).builtin);
        CHECK(pm.Info(h).path.find("hello") != std::string::npos);
        // again: the name is taken
        CHECK(pm.Discover(dir.string(), &errors) == 0);

        pm.SetEnabled(h, true);
        pm.OpenPanel(h);
        PluginUi ui;
        CHECK(pm.Describe(h, ui));
        CHECK(ui.title == "Hello");
        CHECK(ui.params.size() == 2 && ui.params[0].kind == VT_PARAM_SLIDER);
        CHECK(ui.preview == "Ornament 1: +0 +3");
        const PluginUi before = ui;
        pm.ParamChanged(h, 0, 2.2);
        pm.Describe(h, ui);
        CHECK(!(ui.params[0] == before.params[0]) && ui.params[1] == before.params[1]);
        CHECK(ui.params[0].value == 2);
        CHECK(ui.preview == "Ornament 1: +2 +5");
        pm.Button(h, 1);
        CHECK(t.ornaments[{0, 1}].Offsets[1] == 5);
        CHECK(t.undoableWrites.size() == 1 && t.undoableWrites[0]);
    }
    CHECK(opened == 4 && closed == 4);  // all unloaded: the duplicates at once, Hello with the manager
    fs::remove_all(dir);

    // no loader: no native plugins (the web)
    PluginManager web(t.Services());
    std::string error;
    CHECK(!web.LoadNative("x", error) && !error.empty());
    CHECK(web.Discover(".") == 0);
}

// The C example as a real shared library.
void TestNativeReal()
{
#if !defined(_WIN32)
    NativeLoader loader;
    loader.open = [](const std::string& path, std::string& error) -> void* {
        void* h = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!h)
            error = dlerror();
        return h;
    };
    loader.symbol = [](void* lib, const char* name) { return dlsym(lib, name); };
    loader.close = [](void* lib) { dlclose(lib); };

    FakeTracker t;
    t.ornaments[{0, 2}].Length = 1;
    t.sel.ornament = 2;
    PluginManager pm(t.Services(), loader);
    std::string error;
    CHECK(pm.LoadNative(HELLO_PLUGIN_PATH, error));
    if (!error.empty())
        std::printf("  %s\n", error.c_str());
    const int h = pm.Find("Hello");
    CHECK(h == 0);
    if (h < 0)
        return;
    pm.SetEnabled(h, true);
    pm.OpenPanel(h);
    pm.ParamChanged(h, 0, -3);
    pm.Button(h, 1);
    CHECK(t.ornaments[{0, 2}].Offsets[0] == -3);
    CHECK(!t.statuses.empty() && t.statuses.back() == "Hello: ornament transposed");
#endif
}

// YmPlayer's serial port, faked: every write with its time.
struct FakeLink : ymplayer::Link {
    struct Shared {
        std::mutex m;
        std::vector<std::pair<std::chrono::steady_clock::time_point, std::vector<uint8_t>>> writes;
        std::string opened;
        int baud = 0;
        bool open = false;
    };
    std::shared_ptr<Shared> s;
    explicit FakeLink(std::shared_ptr<Shared> shared) : s(std::move(shared)) {}
    std::vector<std::pair<std::string, std::string>> List() override
    {
        return {{"COM3", "COM3 (Arduino Micro)"}, {"COM5", "COM5"}};
    }
    bool Open(const std::string& name, int baud, std::string& error) override
    {
        std::lock_guard<std::mutex> l(s->m);
        if (name == "COM5") {
            error = "busy";
            return false;
        }
        s->opened = name;
        s->baud = baud;
        s->open = true;
        return true;
    }
    void Close() override
    {
        std::lock_guard<std::mutex> l(s->m);
        s->open = false;
    }
    bool Write(const uint8_t* d, size_t n) override
    {
        std::lock_guard<std::mutex> l(s->m);
        s->writes.emplace_back(std::chrono::steady_clock::now(), std::vector<uint8_t>(d, d + n));
        return true;
    }
    std::vector<std::vector<uint8_t>> Packets()
    {
        std::lock_guard<std::mutex> l(s->m);
        std::vector<std::vector<uint8_t>> out;
        for (auto& w : s->writes)
            out.push_back(w.second);
        return out;
    }
};

bool IsSilence(const std::vector<uint8_t>& p)
{
    return p.size() == 17 && p[8] == 0x3F && p[9] == 0 && p[10] == 0 && p[11] == 0 && p[14] == 0xFF;
}

void WaitFor(const std::function<bool()>& done, int ms = 2000)
{
    for (int i = 0; i < ms && !done(); i++)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

void TestYmPlayer()
{
    // the SDK: env_written sits in what was padding (the layout didn't move)
    static_assert(offsetof(VtRegisterEvent, env_written) == 18);
    static_assert(offsetof(VtRegisterEvent, slot_us) == 20);
    static_assert(offsetof(VtRegisterEvent, play_at_us) == 24);
    static_assert(offsetof(VtRegisterEvent, clock_hz) == 32);
    static_assert(VT_HOST_SIZE_V1 == offsetof(VtHost, ui_changed) + sizeof(void*));

    auto shared = std::make_shared<FakeLink::Shared>();
    FakeLink probe(shared);
    ymplayer::SetLinkFactory([shared] { return std::make_unique<FakeLink>(shared); });

    FakeTracker t;
    {
        PluginManager pm(t.Services());
        pm.RegisterBuiltins();
        const int y = pm.Find("YmPlayer");
        CHECK(y >= 0);
        pm.SetEnabled(y, true);
        CHECK(pm.WantedEvents() == 0);  // not connected
        pm.OpenPanel(y);
        PluginUi ui;
        pm.Describe(y, ui);
        const int port = ParamIndex(ui, "Port"), baud = ParamIndex(ui, "Baud rate");
        const int connect = ParamIndex(ui, "Connect"), delay = ParamIndex(ui, "Delay (ms)");
        CHECK(port >= 0 && baud >= 0 && connect >= 0 && delay >= 0);
        const auto& portOptions = ui.params[static_cast<size_t>(port)].options;
        const auto& baudOptions = ui.params[static_cast<size_t>(baud)].options;
        CHECK(std::find(portOptions.begin(), portOptions.end(), "COM3 (Arduino Micro)") != portOptions.end());
        CHECK(std::find(baudOptions.begin(), baudOptions.end(), "1200") == baudOptions.end());  // the bootloader rate

        // a port that won't open: a status, no connection
        pm.ParamChanged(y, port, 1);
        pm.Button(y, connect);
        pm.Describe(y, ui);
        CHECK(!shared->open);
        CHECK(ui.params[static_cast<size_t>(ParamIndex(ui, "Status"))].text.find("busy") != std::string::npos);

        pm.ParamChanged(y, port, 0);
        pm.ParamChanged(y, delay, 30);
        pm.Button(y, connect);
        CHECK(shared->open && shared->opened == "COM3" && shared->baud == 2000000);
        CHECK(t.settings["YmPlayer"]["Port"] == "COM3");
        CHECK(t.settings["YmPlayer"]["Connected"] == "1");
        CHECK(t.settings["YmPlayer"]["DelayMs"] == "30");
        CHECK((pm.WantedEvents() & VT_EVENT_BIT(VT_EVENT_REGISTERS)) != 0);
        WaitFor([&] { return probe.Packets().size() >= 3; });
        auto pk = probe.Packets();
        CHECK(pk.size() == 3 && IsSilence(pk[0]) && pk[1][0] == 1 && pk[2][0] == 2);  // silenced on connect

        // two interrupts of a two-chip song at 1.7734 MHz: chip 0 writes
        // the envelope shape in the first one only
        vt::AY::AYFreq = 1773400;
        std::array<uint8_t, 14> a{}, b{};
        a[0] = 0x1C; a[1] = 0x01;  // tone A 284
        a[6] = 20; a[7] = 0x38; a[8] = 15; a[11] = 0x00; a[12] = 0x10; a[13] = 0x0A;
        b = a;
        b[8] = 14;
        pm.Post(VT_EVENT_PLAY_STARTED);
        pm.PostRegisters(vt::RegisterEventArgs(0, a, 20000, 0, true));
        pm.PostRegisters(vt::RegisterEventArgs(1, b, 20000, 0, false));
        pm.PostRegisters(vt::RegisterEventArgs(0, b, 20000, 20000, false));
        pm.PostRegisters(vt::RegisterEventArgs(1, b, 20000, 20000, false));
        const auto posted = std::chrono::steady_clock::now();
        pm.Pump();
        WaitFor([&] { return probe.Packets().size() >= 7; });
        pk = probe.Packets();
        CHECK(pk.size() == 7);
        if (pk.size() == 7) {
            CHECK(pk[3][0] == 0 && pk[4][0] == 1 && pk[5][0] == 0 && pk[6][0] == 1);
            CHECK(pk[3][14] == 0x0A);                     // written: sent
            CHECK(pk[4][14] == 0xFF && pk[5][14] == 0xFF);  // not written: 0xFF
            // retuned for the 2 MHz board: 284 x 2000000 / 1773400 = 320
            CHECK((pk[3][1] | pk[3][2] << 8) == 320);
            CHECK(pk[3][7] == 23);                          // noise 20 -> 22.6
            CHECK((pk[3][12] | pk[3][13] << 8) == 0x120B);  // envelope 4096 -> 4619
            CHECK(pk[3][8] == 0x38 && pk[3][9] == 15 && pk[4][9] == 14);
            CHECK(pk[3][15] == 0 && pk[3][16] == 0);
            // the times: the first at the delay, the second interrupt 20 ms on
            std::lock_guard<std::mutex> l(shared->m);
            const auto& w = shared->writes;
            const auto t0 = std::chrono::duration<double, std::milli>(w[3].first - posted).count();
            const auto step = std::chrono::duration<double, std::milli>(w[5].first - w[3].first).count();
            const auto same = std::chrono::duration<double, std::milli>(w[4].first - w[3].first).count();
            // CI's virtual machines (GitHub's macOS runners above all) can
            // oversleep by 15 ms or more now and then: there, only that the
            // times are in order and roughly right; at a desk, the real bounds
            const bool ci = std::getenv("CI") != nullptr;
            std::printf("  YmPlayer timing: first %.1f ms, step %.1f ms, same interrupt %.2f ms%s\n", t0, step, same,
                        ci ? " (CI: loose bounds)" : "");
            CHECK(t0 >= 28 && t0 < (ci ? 100 : 45));
            CHECK(step > 18 && step < (ci ? 80 : 23));
            CHECK(same < (ci ? 20 : 2));
        }
        // stop: silence at once
        pm.Post(VT_EVENT_PLAY_STOPPED);
        pm.Pump();
        WaitFor([&] { return probe.Packets().size() >= 10; });
        pk = probe.Packets();
        CHECK(pk.size() >= 10 && IsSilence(pk[7]) && IsSilence(pk[9]));

        // retune off: periods as they are
        pm.Describe(y, ui);
        pm.ParamChanged(y, ParamIndex(ui, "Retune to the board's clock"), 0);
        const size_t before = probe.Packets().size();
        pm.Post(VT_EVENT_PLAY_STARTED);
        pm.PostRegisters(vt::RegisterEventArgs(0, a, 20000, 0, true));
        pm.Pump();
        WaitFor([&] { return probe.Packets().size() > before; });
        pk = probe.Packets();
        CHECK(pk.size() > before && (pk[before][1] | pk[before][2] << 8) == 284);
        // the frames stop coming (the song ended): silenced after a while
        WaitFor([&] { return probe.Packets().size() >= before + 4; });
        pk = probe.Packets();
        CHECK(pk.size() >= before + 4 && IsSilence(pk[before + 1]));
    }  // the plugin goes: the chips silenced, the port closed
    CHECK(!shared->open);
    CHECK(IsSilence(probe.Packets().back()));

    // connected last time: connects again on start
    {
        const size_t before = probe.Packets().size();
        PluginManager pm(t.Services());
        pm.RegisterBuiltins();
        pm.SetEnabled(pm.Find("YmPlayer"), true);
        CHECK(shared->open && shared->opened == "COM3");
        CHECK((pm.WantedEvents() & VT_EVENT_BIT(VT_EVENT_REGISTERS)) != 0);
        WaitFor([&] { return probe.Packets().size() >= before + 3; });
    }
    vt::AY::AYFreq = 0;
    ymplayer::SetLinkFactory(nullptr);
}

} // namespace

int main()
{
    TestRegistry();
    TestAbiChecks();
    TestConversions();
    TestHostTable();
    TestOrGen();
    TestLoggerEvents();
    TestYmPlayer();
    TestNativeFake();
    TestNativeReal();
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
