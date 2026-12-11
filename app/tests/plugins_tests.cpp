// Tests of the plugin manager, the built-in plugins (OrGen, Logger) and the
// C example plugin, with a fake host (no SDL, Slint or GL).

#include "plugins/PluginManager.h"

#include <vt/AY.h>
#include <vt/VTModule.h>

#include <algorithm>
#include <array>
#include <cstdio>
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
    CHECK(pm.Count() == 2);
    const int orgen = pm.Find("OrGen");
    CHECK(orgen >= 0);
    CHECK(pm.Find("Logger") >= 0);
    CHECK(pm.Find("Nope") == -1);
    CHECK(pm.Info(orgen).builtin);
    CHECK(pm.Info(orgen).type == VT_PLUGIN_ORNAMENT_EDITOR);
    CHECK(std::string(TypeName(pm.Info(orgen).type)) == "Ornament editor");
    CHECK(!pm.Info(orgen).version.empty());
    CHECK(!pm.Enabled(orgen));
    CHECK(!pm.HasPanel(orgen));  // not without an instance
    // the same name twice
    CHECK(!pm.RegisterBuiltin(vt_builtin_orgen_entry));
    CHECK(pm.Count() == 2);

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
    CHECK(ui.title.find("ornament 3") != std::string::npos);
    const int base = ParamIndex(ui, "Base key");
    const int to = ParamIndex(ui, "Offset to");
    const int loop = ParamIndex(ui, "Loop");
    const int add = ParamIndex(ui, "Add step");
    const int back = ParamIndex(ui, "Back");
    const int clear = ParamIndex(ui, "Clear");
    const int next = ParamIndex(ui, "Next >");
    const int prev = ParamIndex(ui, "< Prev");
    const int play = ParamIndex(ui, "Play");
    const int apply = ParamIndex(ui, "Apply");
    CHECK(base >= 0 && to >= 0 && loop >= 0 && add >= 0 && back >= 0 && clear >= 0);
    CHECK(next >= 0 && prev >= 0 && play >= 0 && apply >= 0);
    CHECK(ui.params[static_cast<size_t>(base)].kind == VT_PARAM_CHOICE);
    CHECK(ui.params[static_cast<size_t>(base)].options.size() == 60);
    CHECK(ui.params[static_cast<size_t>(base)].options[24] == "C-3");
    CHECK(ui.params[static_cast<size_t>(base)].value == 24);
    CHECK(ui.params[static_cast<size_t>(add)].kind == VT_PARAM_BUTTON);
    // the loaded ornament in the grid: step 1 is +12, in the loop
    CHECK(ui.preview.find("00|+00*") != std::string::npos);
    CHECK(ui.preview.find("01|+12*") != std::string::npos);
    CHECK(ui.preview.find("02|<-") != std::string::npos);

    // Clear, then a major arpeggio from C-3: C, E, G
    pm.Button(g, clear);
    pm.Describe(g, ui);
    CHECK(ui.preview.find("00|<-") != std::string::npos);
    CHECK(!ui.params[static_cast<size_t>(back)].enabled);
    pm.Button(g, add);  // +00
    pm.ParamChanged(g, to, 28);  // E-3
    pm.Describe(g, ui);
    CHECK(ui.params[static_cast<size_t>(ParamIndex(ui, "Offset"))].text == "+04");
    pm.Button(g, add);
    pm.ParamChanged(g, to, 31);  // G-3
    pm.Button(g, add);
    pm.ParamChanged(g, to, 13);  // C#2: below the base
    pm.Button(g, add);
    pm.Button(g, back);          // ... taken off again
    pm.ParamChanged(g, loop, 1);
    pm.Describe(g, ui);
    CHECK(ui.preview.find("00|+00 ") != std::string::npos);  // before the loop
    CHECK(ui.preview.find("01|+04*") != std::string::npos);
    CHECK(ui.preview.find("02|+07*") != std::string::npos);
    CHECK(ui.preview.find("03|<-") != std::string::npos);
    CHECK(ui.params[static_cast<size_t>(ParamIndex(ui, "Length"))].text == "#03  Loop: #01");
    CHECK(ui.params[static_cast<size_t>(loop)].max == 2);

    // the module is untouched until Apply, which is one undo step
    CHECK(t.ornaments[{0, 3}].Offsets[1] == 12);
    CHECK(t.undoableWrites.empty());
    pm.Button(g, apply);
    CHECK(t.undoableWrites.size() == 1 && t.undoableWrites[0]);
    const vt::Ornament& w = t.ornaments[{0, 3}];
    CHECK(w.Length == 3 && w.Loop == 1);
    CHECK(w.Offsets[0] == 0 && w.Offsets[1] == 4 && w.Offsets[2] == 7);
    CHECK(!t.statuses.empty() && t.statuses.back().find("written") != std::string::npos);

    // a step below the base
    pm.ParamChanged(g, base, 36);  // C-4
    pm.ParamChanged(g, to, 29);    // F-3
    pm.Button(g, add);
    pm.Describe(g, ui);
    CHECK(ui.preview.find("03|-07*") != std::string::npos);

    // Play previews the copy on the base key
    pm.Button(g, play);
    CHECK(t.previews == 1);
    CHECK(t.previewNote == 36);
    CHECK(t.previewed.Length == 4 && t.previewed.Offsets[3] == -7);

    // Next / Previous show the module's ornaments
    t.ornaments[{0, 4}].Length = 1;
    t.ornaments[{0, 4}].Offsets[0] = 5;
    pm.Button(g, next);
    CHECK(t.sel.ornament == 4);
    pm.Describe(g, ui);
    CHECK(ui.title.find("ornament 4") != std::string::npos);
    CHECK(ui.preview.find("00|+05*") != std::string::npos);
    pm.Button(g, prev);
    CHECK(t.sel.ornament == 3);
    pm.Describe(g, ui);
    CHECK(ui.preview.find("01|+04*") != std::string::npos);  // what Apply wrote

    // Clear, then Apply: an empty ornament is written as one step of 0
    pm.Button(g, clear);
    pm.Button(g, apply);
    CHECK(t.ornaments[{0, 3}].Length == 1 && t.ornaments[{0, 3}].Offsets[0] == 0);

    // 64 steps at most (the C# grid)
    for (int i = 0; i < 70; ++i)
        pm.Button(g, add);
    pm.Describe(g, ui);
    CHECK(ui.params[static_cast<size_t>(ParamIndex(ui, "Length"))].text.rfind("#40", 0) == 0);

    pm.ClosePanel(g);
    CHECK(!pm.Info(g).panelOpen);
    const size_t changes = t.uiChanges.size();
    pm.ParamChanged(g, base, 10);  // no refresh for a closed panel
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

} // namespace

int main()
{
    TestRegistry();
    TestAbiChecks();
    TestConversions();
    TestHostTable();
    TestOrGen();
    TestLoggerEvents();
    TestNativeFake();
    TestNativeReal();
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
