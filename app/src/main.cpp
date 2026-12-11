// Vortex Tracker: the window, the loop, and the wiring between Slint, the
// GL pattern editor, the audio device and libvt.
//
//     VortexTracker [module] [--screenshot file.png [--frames N]] [--play] [--options] [--about] [--tab 0|1|2] [--plugin name]

#include "EditorHost.h"
#include "Dialogs.h"
#include "Settings.h"
#include "Song.h"
#include "audio/AudioDevice.h"
#include "editor/FileBrowser.h"
#include "editor/PatternView.h"
#include "export/Exporters.h"
#include "gfx/Gl.h"
#include "gfx/MsdfText.h"
#include "midi/HardwareOut.h"
#include "midi/HardwareTransport.h"
#include "midi/MidiService.h"
#include "serial/SerialPort.h"
#include "platform/SdlSlintPlatform.h"
#include "plugins/PluginManager.h"

#include "main.h"  // generated from ui/main.slint

#include "WindowIcon.h"  // the app icon (tools/icons/make_icons.py)

#include <vt/AY.h>
#include <vt/AppEvents.h>
#include <vt/FXM2VTM.h>
#include <vt/Headless.h>
#include <vt/Main.h>
#include <vt/VTModule.h>
#include <vt/WaveAyumi.h>
#include <vt/WaveOutAPI.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#ifdef __EMSCRIPTEN__
#include "platform/Web.h"
#include <emscripten.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int SampleRate = 44100;
constexpr int Channels = 2;

struct App {
    SDL_Window* window = nullptr;
    SDL_GLContext context = nullptr;
    platform::SdlSlintPlatform* platform = nullptr;  // owned by Slint
    std::optional<slint::ComponentHandle<MainWindow>> ui;  // made once Slint's platform is set
    gfx::MsdfText text;
    EditorHost editors;
    int playLine = -1;
    audio::AudioDevice audio;
    std::unique_ptr<midi::MidiService> midi;
    // YM2149Fx3 output: register stream over serial, or notes over MIDI
    std::unique_ptr<hw::DeviceTransport> hwTransport;
    std::unique_ptr<hw::HardwareOut> hwOut;
    // plugins: built-ins, and native libraries from the plugins folder
    std::unique_ptr<plugins::PluginManager> plugins;
    int pluginPanel = -1;
    std::shared_ptr<slint::VectorModel<PluginParam>> pluginParams;
    std::vector<plugins::UiParam> pluginLastUi;
    Song song;
    Settings settings;
    int position = 0;           // the position the editor shows
    bool followPlay = true;
    bool modified = false;      // unsaved changes
    bool caretPhase = true;
    // where song.slint put each GL view, in Slint's logical pixels
    std::array<std::array<gfx::Rect, static_cast<size_t>(EditorHost::View::Count)>, 3> views{};
    bool sized = false;         // the window has been fitted to the pattern editor
    std::array<std::array<float, 7>, 3> channelGeometry{};  // what each chip's header was last told
    // the song windows: C++'s copy of each chip's ChipView, and the model
    std::array<ChipView, 3> chipViews{};
    std::shared_ptr<slint::VectorModel<ChipView>> chipModel;
    bool chipRowsStale = false;
    bool running = true;
    bool dirty = true;          // the GL scene needs drawing again
    Uint64 start = 0;
    std::thread::id uiThread;
    // While a file loads, libvt's warnings are collected for the status bar
    // rather than shown as boxes that would stop the window from drawing.
    bool loading = false;
    // the Samples / Ornaments tabs' browsers, and the demo songs
    std::array<editor::FileBrowser, 2> browsers{editor::FileBrowser("vts"), editor::FileBrowser("vto")};
    std::vector<std::string> browserRoots[2];
    std::vector<std::string> demoSongs;
    bool exporting = false;  // a WAV export answers libvt through vt::Headless
    // what ApplySettings last opened, so a live Options change reopens only what changed
    std::string appliedFace, appliedAudioDevice, appliedMidiIn, appliedMidiOut;
    std::function<void()> afterFirstFrame;  // e.g. the file named on the command line
    std::vector<std::string> loadMessages;

    // --screenshot
    std::string screenshot;
    int screenshotFrames = 30;
    int frameCount = 0;
};

uint32_t KeyFor(uint32_t ground)
{
    // one step of blue from the editor's ground: invisible, and never what
    // anything else in the UI is painted with (down a step on a ground that
    // is already full blue, e.g. a white theme)
    const uint32_t blue = ground & 0xFF;
    return (ground & 0xFFFF00) | (blue == 0xFF ? blue - 1 : blue + 1);
}

// The editors' colours from the settings, and the colour key to match.
void ApplyTheme(App& app)
{
    // a C# theme by name; none set (an older settings file): the
    // screenshots' FruityLoops
    editor::PatternTheme theme =
        editor::PatternTheme::FromVT(app.settings.theme.empty() ? "FruityLoops" : app.settings.theme);
    theme.drawSeparators = !app.settings.disableSeparators;
    app.editors.SetTheme(theme);
    const uint32_t key = KeyFor(theme.ground);
    (*app.ui)->global<Theme>().set_key(
        slint::Color::from_rgb_uint8((key >> 16) & 0xFF, (key >> 8) & 0xFF, key & 0xFF));
    if (auto* adapter = app.platform->Adapter())
        adapter->SetKeyColor(key);
    auto rgb = [](uint32_t c) { return slint::Color::from_rgb_uint8((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF); };
    const Theme& t = (*app.ui)->global<Theme>();
    t.set_sam_orn_background(rgb(theme.ground));
    t.set_sam_orn_sel_background(rgb(theme.selLineBackground));
    t.set_sam_orn_text(rgb(theme.lineNum));
    t.set_sam_orn_sel_text(rgb(theme.selLineText));
    t.set_full_screen_background(rgb(theme.ground));
    app.dirty = true;
}


void UpdateRecent(App& app)
{
    std::vector<slint::SharedString> items;
    for (const std::string& f : app.settings.recentFiles)
        items.emplace_back(f);
    (*app.ui)->set_recent_files(std::make_shared<slint::VectorModel<slint::SharedString>>(items));
}

void SetStatus(App& app, const std::string& text) { (*app.ui)->set_status(slint::SharedString(text)); }

std::shared_ptr<slint::VectorModel<slint::SharedString>> Strings(const std::vector<std::string>& v);

// Where the original's data sits: beside the program (Resources on macOS),
// packed at /data on the web.
std::string DataDir()
{
#ifdef __EMSCRIPTEN__
    return "/data";
#else
    const char* base = SDL_GetBasePath();
    return std::string(base ? base : "") + "data";
#endif
}

// One browser's list and its drive box (C# DriveSelect: the library folder
// first, then the user's home and the roots).
void RefreshBrowser(App& app, int kind)
{
    editor::FileBrowser& b = app.browsers[static_cast<size_t>(kind)];
    std::vector<BrowserItem> items;
    for (const auto& it : b.items)
        items.push_back({slint::SharedString(it.text), it.isDir || it.isUp});
    const SamOrnTab& t = (*app.ui)->global<SamOrnTab>();
    auto model = std::make_shared<slint::VectorModel<BrowserItem>>(items);
    if (kind == 0)
        t.set_sample_files(model);
    else
        t.set_ornament_files(model);
    std::vector<std::string> drives;
    auto& roots = app.browserRoots[kind];
    roots.clear();
    roots.push_back(DataDir() + (kind == 0 ? "/Samples" : "/Ornaments"));
    drives.push_back(kind == 0 ? "Samples" : "Ornaments");
#ifdef _WIN32
    for (char d = 'C'; d <= 'Z'; d++) {
        const std::string root = std::string(1, d) + ":\\";
        if (std::filesystem::exists(root)) {
            roots.push_back(root);
            drives.push_back(std::string(1, d) + ":");
        }
    }
#elif !defined(__EMSCRIPTEN__)
    if (const char* home = SDL_getenv("HOME")) {
        roots.push_back(home);
        drives.push_back("Home");
    }
    roots.push_back("/");
    drives.push_back("/");
#endif
    std::vector<slint::SharedString> names;
    for (auto& d : drives)
        names.emplace_back(d);
    if (kind == 0)
        t.set_sample_drives(Strings(drives));
    else
        t.set_ornament_drives(Strings(drives));
}

void InitBrowsers(App& app)
{
    for (int k = 0; k < 2; k++) {
        app.browsers[static_cast<size_t>(k)].currentDir = DataDir() + (k == 0 ? "/Samples" : "/Ornaments");
        app.browsers[static_cast<size_t>(k)].InitDir();
        RefreshBrowser(app, k);
    }
    // File > Open Demo Song: the .vt2 files, by name
    app.demoSongs.clear();
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(DataDir() + "/DemoSongs", ec))
        if (e.path().extension() == ".vt2")
            app.demoSongs.push_back(e.path().string());
    std::sort(app.demoSongs.begin(), app.demoSongs.end());
    std::vector<std::string> names;
    for (auto& d : app.demoSongs)
        names.push_back(std::filesystem::path(d).stem().string());
    (*app.ui)->set_demo_songs(Strings(names));
}

// Speed/BPM as the original shows it: "2 / 366", no spaces past 4 digits.
std::string SpeedText(const vt::VTM* m, int speed)
{
    const int intFreq = m ? m->IntFreq : 48828;
    const int bpm = speed > 0 ? static_cast<int>(std::lround(intFreq * 60.0 / (speed * 4.0 * 1000.0))) : 0;
    const std::string a = std::to_string(speed), b = std::to_string(bpm);
    return a.size() + b.size() > 4 ? a + "/" + b : a + " / " + b;
}

// ---- the song windows ----------------------------------------------------------
// C++ keeps what each chip's window shows (ChipView, song.slint); the
// windows' controls report edits with their chip. FillChip writes a chip's
// row from the editors and the module; UI-only state (the tab, the toggles,
// the channel header's geometry) is kept in the row between fills.

std::shared_ptr<slint::VectorModel<bool>> Bools(std::initializer_list<bool> v)
{
    return std::make_shared<slint::VectorModel<bool>>(std::vector<bool>(v));
}
std::shared_ptr<slint::VectorModel<int>> Ints(std::initializer_list<int> v)
{
    return std::make_shared<slint::VectorModel<int>>(std::vector<int>(v));
}

ChipView NewChipView()
{
    ChipView v{};
    v.tab = 0;
    v.channel_x = std::make_shared<slint::VectorModel<float>>(std::vector<float>{96, 240, 384});
    v.channel_w = std::make_shared<slint::VectorModel<float>>(std::vector<float>{145, 145, 145});
    v.autohl_w = 97;
    v.channel_names = std::make_shared<slint::VectorModel<slint::SharedString>>(
        std::vector<slint::SharedString>{"A", "B", "C"});
    v.ch_mute = Bools({false, false, false});
    v.ch_solo = Bools({false, false, false});
    v.tone_off = Bools({false, false, false});
    v.noise_off = Bools({false, false, false});
    v.env_off = Bools({false, false, false});
    v.so_tone_shift = Bools({false, false});
    v.so_browser_visible = Bools({true, true});
    v.join_label = "-- - --";
    v.play_position = -1;
    return v;
}

void FillChip(App& app, int c, ChipView& v)
{
    editor::PatternEditor& pe = app.editors.Patterns();
    const vt::VTM* m = app.song.Module(c);
    // Patterns tab
    v.pattern = c < pe.ChipCount() ? pe.PatternIndex(c) : 0;
    v.length = c < pe.ChipCount() ? pe.ShownPatternLength(c) : 64;
    const int speed = m ? m->InitialDelay : 3;
    v.speed = speed;
    v.speed_text = slint::SharedString(SpeedText(m, speed));
    v.octave = pe.Octave();
    v.auto_step = pe.autoStep;
    v.auto_step_value = pe.autoStepValue;
    v.auto_env = pe.autoEnv;
    v.tone_table = m ? static_cast<int>(m->NoteTable) : 2;
    v.title = slint::SharedString(m ? m->Title : "");
    v.author = slint::SharedString(m ? m->Author : "");
    std::vector<PositionCell> cells;
    if (m)
        for (int i = 0; i < m->Positions.Length; i++)
            cells.push_back({m->Positions.Value[static_cast<size_t>(i)], m->Positions.Colors[static_cast<size_t>(i)],
                             i == m->Positions.Loop});
    v.positions = std::make_shared<slint::VectorModel<PositionCell>>(cells);
    v.position = c < pe.ChipCount() ? pe.PositionIndex(c) : 0;
    v.hl_step = pe.hlStep;
    v.auto_hl = pe.autoHL;
    v.envelope_as_note = vt::Main::EnvelopeAsNote;
    v.use_last_note_params = pe.useLastNoteParams;
    v.move_between_patterns = vt::Main::MoveBetweenPatterns;
    v.join_enabled = false;
    // Samples / Ornaments tabs
    editor::SampleEditor& se = app.editors.Samples(c);
    editor::OrnamentEditor& oe = app.editors.Ornaments(c);
    const vt::Sample* smp = se.ShownSample();
    const vt::Ornament* orn = oe.ShownOrnament();
    v.so_number = Ints({se.SampleIndex(), oe.OrnamentIndex()});
    v.so_length = Ints({smp ? smp->Length : 1, orn ? orn->Length : 1});
    v.so_loop = Ints({smp ? smp->Loop : 0, orn ? orn->Loop : 0});
    v.so_octave = Ints({se.octave, oe.octave});
    // Options tab
    static const int chipFreqs[] = {894887, 831303, 1773400, 1750000, 1000000, 1500000, 2000000, 3500000,
                                    1520640, 1594560, 1690000, 1789773, 1898000, 2010000, 2128640, 2255040,
                                    2389760, 2531840, 2681600, 2841600, 3041280};
    static const int intFreqs[] = {48828, 50000, 60000, 100000, 200000, 48000};
    int ci = 21, ii = 6;
    for (int k = 0; m && k < 21; k++)
        if (chipFreqs[k] == m->ChipFreq)
            ci = k;
    for (int k = 0; m && k < 6; k++)
        if (intFreqs[k] == m->IntFreq)
            ii = k;
    v.chip_freq = ci;
    v.chip_freq_manual = slint::SharedString(m ? std::to_string(m->ChipFreq) : "");
    v.int_freq = ii;
    v.int_freq_manual = slint::SharedString(m ? std::to_string(m->IntFreq) : "");
    v.features_level = m ? static_cast<int>(m->FeaturesLevel) : 1;
    v.save_header = m && m->HasHeader ? 0 : 1;
    // Info tab
    v.info = slint::SharedString(m ? m->Info : "");
    v.show_info = m && m->ShowInfo;
}

// Every chip's window from the state; rows only where something changed.
void RefreshChips(App& app)
{
    if (!app.chipModel)
        return;
    for (int c = 0; c < static_cast<int>(app.chipModel->row_count()); c++) {
        ChipView v = app.chipViews[static_cast<size_t>(c)];
        FillChip(app, c, v);
        if (!(v == app.chipViews[static_cast<size_t>(c)]) || app.chipRowsStale) {
            app.chipViews[static_cast<size_t>(c)] = v;
            app.chipModel->set_row_data(static_cast<size_t>(c), v);
        }
    }
    app.chipRowsStale = false;
    (*app.ui)->global<SongWindows>().set_current(app.editors.CurrentChip());
    app.dirty = true;
}

// A chip's UI-only state changed: push its row.
void PushChip(App& app, int c)
{
    (*app.ui)->global<SongWindows>().set_current(app.editors.CurrentChip());
    if (app.chipModel && c >= 0 && c < static_cast<int>(app.chipModel->row_count()))
        app.chipModel->set_row_data(static_cast<size_t>(c), app.chipViews[static_cast<size_t>(c)]);
    app.dirty = true;
}

// A new song: a window a chip, made afresh.
void RebuildChips(App& app)
{
    const int n = std::max(1, app.song.ChipCount());
    std::vector<ChipView> rows;
    for (int c = 0; c < n; c++) {
        ChipView v = NewChipView();
        FillChip(app, c, v);
        app.chipViews[static_cast<size_t>(c)] = v;
        rows.push_back(v);
    }
    app.chipModel = std::make_shared<slint::VectorModel<ChipView>>(rows);
    (*app.ui)->global<SongWindows>().set_current(app.editors.CurrentChip());
    (*app.ui)->global<SongWindows>().set_chips(app.chipModel);
    app.channelGeometry = {};
    app.sized = false;
    app.dirty = true;
}

void PositionsChanged(App& app)
{
    RefreshChips(app);
    dialogs::PositionsChanged();
}

void PatternFieldsChanged(App& app)
{
    RefreshChips(app);
    dialogs::PatternShown(app.editors.Patterns().PatternIndex());
}

void SongChanged(App& app)
{
    MainWindow& ui = **app.ui;
    ui.set_song_name(slint::SharedString(app.song.Path().empty() ? "" : std::filesystem::path(app.song.Path()).filename().string()));
    app.position = 0;
    app.editors.SetSong(app.song);
    if (app.plugins)
        app.plugins->Post(VT_EVENT_SONG_CHANGED);
    RebuildChips(app);
    dialogs::PositionsChanged();
    dialogs::PatternShown(app.editors.Patterns().PatternIndex());
    dialogs::SongChanged();
    app.dirty = true;
}

// The sample/ornament number, length, loop and octave boxes.
void FieldsChanged(App& app) { RefreshChips(app); }

editor::KeyEvent ToEditorKey(const slint::private_api::KeyEvent& e)
{
    namespace kc = slint::platform::key_codes;
    editor::KeyEvent k;
    k.mods.shift = e.modifiers.shift;
    k.mods.control = e.modifiers.control || e.modifiers.meta;
    k.mods.alt = e.modifiers.alt;
    k.repeat = e.repeat;
    const std::string_view t(e.text.data(), e.text.size());
    auto is = [&](std::u8string_view code) {
        return t == std::string_view(reinterpret_cast<const char*>(code.data()), code.size());
    };
    using K = editor::Key;
    static const std::pair<std::u8string_view, K> special[] = {
        {kc::UpArrow, K::Up}, {kc::DownArrow, K::Down}, {kc::LeftArrow, K::Left}, {kc::RightArrow, K::Right},
        {kc::PageUp, K::PageUp}, {kc::PageDown, K::PageDown}, {kc::Home, K::Home}, {kc::End, K::End},
        {kc::Insert, K::Insert}, {kc::Delete, K::Delete}, {kc::Backspace, K::Backspace}, {kc::Return, K::Return},
        {kc::Tab, K::Tab}, {kc::Backtab, K::Tab}, {kc::Escape, K::Escape}, {kc::F1, K::F1}, {kc::F2, K::F2},
        {kc::F3, K::F3}, {kc::F4, K::F4}, {kc::F5, K::F5}, {kc::F6, K::F6}, {kc::F7, K::F7}, {kc::F8, K::F8},
        {kc::F9, K::F9}, {kc::F10, K::F10}, {kc::F11, K::F11}, {kc::F12, K::F12}, {kc::CapsLock, K::CapsLock},
    };
    for (const auto& [code, key] : special)
        if (is(code)) {
            k.key = key;
            if (is(kc::Backtab))
                k.mods.shift = true;
            return k;
        }
    if (t == " ") {
        k.key = K::Space;
        k.text = " ";
        return k;
    }
    if (!t.empty() && static_cast<unsigned char>(t[0]) >= 0x20 && t[0] != 0x7F &&
        !(static_cast<unsigned char>(t[0]) == 0xEF)) {  // not a private-use key code
        k.key = K::Character;
        k.text = std::string(t);
    }
    return k;
}


std::string Extension(const std::string& path);

// Unsaved changes: save them, drop them, or stay. true: go on.
bool ConfirmDiscard(App& app)
{
    if (!app.modified)
        return true;
#ifdef __EMSCRIPTEN__
    return true;  // the page asks before it is closed (beforeunload)
#else
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Save"},
        {0, 2, "Don't save"},
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel"},
    };
    const SDL_MessageBoxData data{SDL_MESSAGEBOX_WARNING, app.window, "Vortex Tracker",
                                  "The song has changes that aren't saved.", 3, buttons, nullptr};
    int choice = 0;
    if (!SDL_ShowMessageBox(&data, &choice))
        return true;
    if (choice == 0)
        return false;
    if (choice == 1) {
        const std::string ext = Extension(app.song.Path());
        if (app.song.Path().empty() || (ext != ".vt2" && ext != ".pt3"))
            return false;  // needs a name: Save As first
        std::string error;
        if (!app.song.Save(app.song.Path(), ext == ".vt2", error)) {
            SetStatus(app, "Not saved: " + error);
            return false;
        }
    }
    return true;
#endif
}

void OpenFile(App& app, const std::string& path)
{
    if (!ConfirmDiscard(app))
        return;
    std::string error;
    app.loading = true;
    app.loadMessages.clear();
    const bool ok = app.song.Load(path, error);
    app.loading = false;
    if (!ok) {
        std::string why = error;
        for (const std::string& m : app.loadMessages)
            why += (why.empty() ? "" : " ") + m;
        SetStatus(app, "Could not open " + path + (why.empty() ? "" : ": " + why));
        return;
    }
    SongChanged(app);
    app.modified = false;
    app.settings.AddRecent(path);
    app.settings.Save();
    UpdateRecent(app);
    const char* name = std::strrchr(path.c_str(), '/');
    SetStatus(app, std::string("Opened ") + (name ? name + 1 : path.c_str()) + " (" +
                       std::to_string(app.song.ChipCount()) + (app.song.ChipCount() > 1 ? " chips)" : " chip)"));
    dialogs::AfterLoad(path);
}

#ifndef __EMSCRIPTEN__
void SDLCALL OpenDialogDone(void* user, const char* const* files, int)
{
    // may be on another thread: hand the path to the UI thread
    if (!files || !files[0])
        return;
    std::string path = files[0];
    auto* app = static_cast<App*>(user);
    slint::invoke_from_event_loop([app, path] { OpenFile(*app, path); });
}
#endif

// libvt asks for UI through AppEvents. On the UI thread it is answered at
// once; from the audio thread it is queued and drained once a frame.
void HandleAppEvent(App& app, vt::AppEventArgs& e)
{
    using vt::EventType;
    if (app.exporting && vt::Headless::Dispatch(e))
        return;
    switch (e.EventType) {
    case EventType::MessageBox: {
        // libvt's (text, caption): some callers put the detail in the caption
        std::string text = std::any_cast<std::string>(e.Params.at(0));
        const std::string caption = std::any_cast<std::string>(e.Params.at(1));
        if (!caption.empty() && caption != vt::Main::ProductName)
            text += text.empty() ? caption : " (" + caption + ")";
        const auto buttons = std::any_cast<vt::MyMessageBoxButtons>(e.Params.at(2));
        const bool yesNo =
            buttons == vt::MyMessageBoxButtons::YesNo || buttons == vt::MyMessageBoxButtons::YesNoCancel;
        if (!yesNo && app.loading) {
            app.loadMessages.push_back(text);
            e.Result = 1;
            break;
        }
        if (yesNo) {
            const SDL_MessageBoxButtonData b[] = {
                {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 6, "Yes"},
                {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 7, "No"},
            };
            const SDL_MessageBoxData data{SDL_MESSAGEBOX_INFORMATION, app.window, "Vortex Tracker", text.c_str(), 2,
                                          b, nullptr};
            int pressed = 6;
            SDL_ShowMessageBox(&data, &pressed);
            e.Result = pressed;
        } else {
#ifdef __EMSCRIPTEN__
            web::Message(text);  // never a blocking alert()
#else
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Vortex Tracker", text.c_str(), app.window);
#endif
            e.Result = 1;
        }
        break;
    }
    case EventType::PlayingOff:
    case EventType::FinalizeWO:
        (*app.ui)->set_playing(false);
        app.editors.StopFollowing();
        app.dirty = true;
        break;
    default:  // FXMDialog keeps the converter's values; the rest is the C# UI's
        break;
    }
    e.Complete();
}

std::string Lower(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string Extension(const std::string& path) { return Lower(std::filesystem::path(path).extension().string()); }

void SaveTo(App& app, std::string path)
{
    std::string ext = Extension(path);
    if (ext != ".vt2" && ext != ".pt3") {
        path += ".vt2";
        ext = ".vt2";
    }
    std::string error;
    if (!app.song.Save(path, ext == ".vt2", error)) {
        SetStatus(app, "Not saved: " + error);
        return;
    }
#ifdef __EMSCRIPTEN__
    web::SyncFS();
#endif
    app.modified = false;
    app.settings.AddRecent(path);
    app.settings.Save();
    UpdateRecent(app);
    SetStatus(app, "Saved " + path);
}

// What File > Save As / Export writes.
enum class Output { Song = 0, Wav, Ym, Psg, ZxTap, ZxAy, ZxHobeta, Sndh, Zx };

// what ExportWavOptionsForm / ExportZXForm chose for the export under way
exporters::WavOptions g_wavOptions;
exporters::ZxOptions g_zxOptions;

const char* OutputExtension(Output o)
{
    switch (o) {
    case Output::Song: return ".vt2";
    case Output::Wav: return ".wav";
    case Output::Ym: return ".ym";
    case Output::Psg: return ".psg";
    case Output::ZxTap: return ".tap";
    case Output::ZxAy: return ".ay";
    case Output::ZxHobeta: return ".$c";
    case Output::Sndh: return ".sndh";
    case Output::Zx: return exporters::ZxExtension(g_zxOptions.format);
    }
    return "";
}

void ExportTo(App& app, Output kind, std::string path)
{
    if (kind == Output::Song) {
        SaveTo(app, path);
        return;
    }
    if (Extension(path) != OutputExtension(kind))
        path += OutputExtension(kind);
    exporters::Chips chips;
    for (int i = 0; i < app.song.ChipCount(); i++)
        chips.push_back(app.song.Module(i));
    if (chips.empty())
        return;
    SetStatus(app, "Exporting " + path + "…");
    std::string error;
    bool ok = false;
    app.exporting = true;
    switch (kind) {
    case Output::Wav: {
        ok = exporters::ExportWav(chips, g_wavOptions, path, error);
        break;
    }
    case Output::Ym: ok = exporters::ExportYm(chips, path, error); break;
    case Output::Psg: ok = exporters::ExportPsg(chips, path, error); break;
    case Output::ZxTap:
    case Output::ZxAy:
    case Output::ZxHobeta: {
        exporters::ZxOptions o;
        o.format = kind == Output::ZxTap  ? exporters::ZxFormat::Tap
                   : kind == Output::ZxAy ? exporters::ZxFormat::AyFile
                                          : exporters::ZxFormat::HobetaWithPlayer;
        ok = exporters::ExportZx(chips, o, path, error);
        break;
    }
    case Output::Sndh: ok = exporters::ExportSndh(*chips[0], exporters::SndhOptions{}, path, error); break;
    case Output::Zx: ok = exporters::ExportZx(chips, g_zxOptions, path, error); break;
    default: break;
    }
    app.exporting = false;
    (*app.ui)->set_playing(false);
    SetStatus(app, ok ? "Exported " + path : "Export failed: " + error);
#ifdef __EMSCRIPTEN__
    if (ok) {
        web::SyncFS();
        web::Download(path);
    }
#endif
}

#ifndef __EMSCRIPTEN__
struct SaveDialog {
    App* app;
    Output kind;
};

void SDLCALL SaveDialogDone(void* user, const char* const* files, int)
{
    std::unique_ptr<SaveDialog> d(static_cast<SaveDialog*>(user));
    if (!files || !files[0])
        return;
    std::string path = files[0];
    App* app = d->app;
    const Output kind = d->kind;
    slint::invoke_from_event_loop([app, path, kind] { ExportTo(*app, kind, path); });
}
#endif

void SaveAs(App& app, Output kind)
{
    const std::string stem =
        app.song.Path().empty() ? "Untitled" : std::filesystem::path(app.song.Path()).stem().string();
#ifdef __EMSCRIPTEN__
    // into the persistent songs folder, then offered as a download
    const std::string path = std::string(web::SongsDir()) + "/" + stem + OutputExtension(kind);
    ExportTo(app, kind, path);
    if (kind == Output::Song)
        web::Download(path);
#else
    static const SDL_DialogFileFilter songFilters[] = {
        {"Vortex Tracker text module", "vt2"},
        {"ProTracker 3 module", "pt3"},
    };
    SDL_DialogFileFilter one[1];
    std::string pattern = std::string(OutputExtension(kind)).substr(1);
    one[0] = {"Export", pattern.c_str()};
    std::string start;
    if (!app.song.Path().empty())
        start = std::filesystem::path(app.song.Path())
                    .replace_extension(kind == Output::Song ? ".vt2" : OutputExtension(kind))
                    .string();
    else if (!app.settings.lastFolder.empty())
        start = app.settings.lastFolder;
    SDL_ShowSaveFileDialog(&SaveDialogDone, new SaveDialog{&app, kind}, app.window,
                           kind == Output::Song ? songFilters : one, kind == Output::Song ? 2 : 1,
                           start.empty() ? nullptr : start.c_str());
#endif
}

template <class T>
int IndexOf(const std::vector<T>& list, const T& value, int otherwise = 0)
{
    auto it = std::find(list.begin(), list.end(), value);
    return it == list.end() ? otherwise : static_cast<int>(it - list.begin());
}

std::shared_ptr<slint::VectorModel<slint::SharedString>> Strings(const std::vector<std::string>& v)
{
    std::vector<slint::SharedString> out;
    for (const std::string& s : v)
        out.emplace_back(s);
    return std::make_shared<slint::VectorModel<slint::SharedString>>(out);
}

void ConfigureHardware(App& app)
{
    if (!app.hwOut)
        return;
    const Settings& s = app.settings;
    hw::HardwareConfig cfg;
    cfg.mode = s.hardwareMode == 1   ? hw::OutputMode::RegisterStream
               : s.hardwareMode == 2 ? hw::OutputMode::Notes
                                     : hw::OutputMode::Off;
    cfg.serialPort = s.serialPort;
    cfg.deviceClockHz = s.deviceClock;
    cfg.midiPort = s.midiOutput;
    std::string err;
    if (!app.hwOut->Configure(cfg, err))
        SetStatus(app, "YM2149Fx3 output: " + err);
    app.hwOut->SetEnabled(cfg.mode != hw::OutputMode::Off);
}

// The settings put to work: after a live change in Options, its Cancel, or OK.
void ApplySettings(App& app)
{
    Settings& s = app.settings;
    s.ApplyToEngine();
    ApplyTheme(app);
    app.followPlay = s.followPlay;
    if (s.face != app.appliedFace && app.text.Init(s.face.c_str()))
        app.appliedFace = s.face;
    if (s.audioDevice != app.appliedAudioDevice) {
        app.appliedAudioDevice = s.audioDevice;
        app.audio.Open(s.audioDevice, SampleRate, Channels,
                       [](int16_t* samples, int frames) { Song::Render(samples, frames, Channels); });
    }
    if (app.midi && s.midiInput != app.appliedMidiIn) {
        app.appliedMidiIn = s.midiInput;
        if (s.midiInput.empty())
            app.midi->CloseInput();
        else if (!app.midi->OpenInput(s.midiInput))
            SetStatus(app, app.midi->LastError());
    }
    if (app.midi && s.midiOutput != app.appliedMidiOut) {
        app.appliedMidiOut = s.midiOutput;
        if (s.midiOutput.empty())
            app.midi->CloseOutput();
        else if (!app.midi->OpenOutput(s.midiOutput))
            SetStatus(app, app.midi->LastError());
    }
    ConfigureHardware(app);
    app.dirty = true;
}

dialogs::DialogHost MakeDialogHost(App& app)
{
    dialogs::DialogHost h;
    h.settings = &app.settings;
    h.song = &app.song;
    h.patterns = &app.editors.Patterns();
    h.status = [&app](const std::string& t) { SetStatus(app, t); };
    h.confirm = [&app](const std::string& question) {
        const SDL_MessageBoxButtonData b[] = {
            {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Yes"},
            {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "No"},
        };
        const SDL_MessageBoxData data{SDL_MESSAGEBOX_INFORMATION, app.window, "Vortex Tracker", question.c_str(), 2,
                                      b, nullptr};
        int pressed = 0;
        SDL_ShowMessageBox(&data, &pressed);
        return pressed == 1;
    };
    h.songChanged = [&app] {
        app.modified = true;
        app.editors.Patterns().CalcHLStep();
        PositionsChanged(app);
        PatternFieldsChanged(app);
        app.dirty = true;
    };
    h.applySettings = [&app] { ApplySettings(app); };
    h.playing = [&app] { return app.song.Playing(); };
    h.audioDevices = [] { return audio::AudioDevice::DeviceNames(); };
    h.midiInputs = [&app] { return app.midi ? app.midi->InputNames() : std::vector<std::string>{}; };
    h.midiOutputs = [&app] { return app.midi ? app.midi->OutputNames() : std::vector<std::string>{}; };
    h.serialPorts = [] {
        std::vector<std::pair<std::string, std::string>> ports;
        for (const serial::PortInfo& p : serial::SerialPort::List())
            ports.emplace_back(p.name, p.Label());
        return ports;
    };
    h.fontFaces = [] {
        std::vector<std::string> faces;
        for (const char* f : gfx::MsdfText::FaceNames())
            faces.emplace_back(f);
        return faces;
    };
    h.themeNames = [] { return editor::PatternTheme::VTThemeNames(); };
    h.reopen = [&app](const std::string& path) { OpenFile(app, path); };
#ifndef __EMSCRIPTEN__
    h.browseFile = [&app](std::function<void(const std::string&)> done) {
        static const SDL_DialogFileFilter filters[] = {
            {"VortexTracker 2.0 Module (*.vt2)", "vt2"},
            {"VortexTracker 1.0 Module (*.txt)", "txt"},
        };
        auto* cb = new std::function<void(const std::string&)>(std::move(done));
        SDL_ShowOpenFileDialog(
            [](void* user, const char* const* files, int) {
                std::unique_ptr<std::function<void(const std::string&)>> f(
                    static_cast<std::function<void(const std::string&)>*>(user));
                if (!files || !files[0])
                    return;
                std::string path = files[0];
                auto fn = *f;
                slint::invoke_from_event_loop([fn, path] { fn(path); });
            },
            cb, app.window, filters, 2, nullptr, false);
    };
#endif
    return h;
}

// ---- plugins --------------------------------------------------------------

PluginParam ToSlint(const plugins::UiParam& p)
{
    PluginParam s;
    s.kind = p.kind;
    s.label = slint::SharedString(p.label);
    s.enabled = p.enabled;
    s.minimum = static_cast<float>(p.min);
    s.maximum = static_cast<float>(p.max);
    s.step = static_cast<float>(p.step);
    s.value = static_cast<float>(p.value);
    s.text = slint::SharedString(p.text);
    auto opts = std::make_shared<slint::VectorModel<slint::SharedString>>();
    for (const auto& o : p.options)
        opts->push_back(slint::SharedString(o));
    s.options = opts;
    return s;
}

void RefreshPluginPanel(App& app)
{
    plugins::PluginUi ui;
    if (app.pluginPanel < 0 || !app.plugins->Describe(app.pluginPanel, ui)) {
        (*app.ui)->set_plugin_panel_visible(false);
        app.pluginPanel = -1;
        return;
    }
    MainWindow& w = **app.ui;
    w.set_plugin_title(slint::SharedString(ui.title));
    w.set_plugin_preview(slint::SharedString(ui.preview));
    // rows are updated in place, so a slider being dragged isn't reset
    if (!app.pluginParams || app.pluginLastUi.size() != ui.params.size()) {
        app.pluginParams = std::make_shared<slint::VectorModel<PluginParam>>();
        for (const auto& p : ui.params)
            app.pluginParams->push_back(ToSlint(p));
        w.set_plugin_params(app.pluginParams);
    } else {
        for (size_t i = 0; i < ui.params.size(); ++i)
            if (!(ui.params[i] == app.pluginLastUi[i]))
                app.pluginParams->set_row_data(i, ToSlint(ui.params[i]));
    }
    app.pluginLastUi = ui.params;
}

void RefreshPluginList(App& app)
{
    auto rows = std::make_shared<slint::VectorModel<PluginEntry>>();
    for (int i = 0; i < app.plugins->Count(); ++i) {
        const auto& f = app.plugins->Info(i);
        rows->push_back(PluginEntry{slint::SharedString(f.name), slint::SharedString(f.version),
                                    slint::SharedString(f.author), slint::SharedString(f.description),
                                    slint::SharedString(plugins::TypeName(f.type)), f.builtin, f.enabled,
                                    app.plugins->HasPanel(i)});
    }
    (*app.ui)->set_plugin_entries(rows);
}

plugins::PluginHostServices PluginServices(App& app)
{
    plugins::PluginHostServices s;
    s.selection = [&app] {
        VtSelection v{};
        EditorHost& ed = app.editors;
        v.chip = ed.Patterns().Chip();
        v.chip_count = app.song.ChipCount();
        v.position = app.position;
        v.pattern = ed.Patterns().PatternIndex();
        v.channel = ed.Patterns().CurrentChannel();
        v.sample = ed.Samples().SampleIndex();
        v.ornament = ed.Ornaments().OrnamentIndex();
        v.tab = static_cast<int>(ed.CurrentTab());
        return v;
    };
    s.select = [&app](VtEditTarget t, int i) {
        if (t == VT_TARGET_ORNAMENT)
            app.editors.Ornaments().SetOrnamentIndex(std::max(1, i));
        else if (t == VT_TARGET_SAMPLE)
            app.editors.Samples().SetSampleIndex(std::max(1, i));
        FieldsChanged(app);
        app.dirty = true;
    };
    s.readOrnament = [&app](int chip, int i, vt::Ornament& o) {
        auto lock = vt::WaveOutAPI::LockAudio();
        vt::VTM* m = app.song.Module(chip);
        if (!m || i < 1 || i >= vt::VTM::OrnamentSlots)
            return false;
        o = m->Ornaments[static_cast<size_t>(i)] ? *m->Ornaments[static_cast<size_t>(i)] : vt::Ornament{};
        if (!m->Ornaments[static_cast<size_t>(i)])
            o.Length = 1;
        return true;
    };
    s.writeOrnament = [&app](int chip, int i, const vt::Ornament& o, bool undoable) {
        if (chip == app.editors.Patterns().Chip())
            return app.editors.ReplaceOrnament(i, o, undoable);
        auto lock = vt::WaveOutAPI::LockAudio();
        vt::VTM* m = app.song.Module(chip);
        if (!m || i < 1 || i >= vt::VTM::OrnamentSlots)
            return false;
        m->Ornaments[static_cast<size_t>(i)] = std::make_unique<vt::Ornament>(o);
        app.modified = true;
        return true;
    };
    s.readSample = [&app](int chip, int i, vt::Sample& out) {
        auto lock = vt::WaveOutAPI::LockAudio();
        vt::VTM* m = app.song.Module(chip);
        if (!m || i < 1 || i >= vt::VTM::SampleSlots)
            return false;
        out = m->Samples[static_cast<size_t>(i)] ? *m->Samples[static_cast<size_t>(i)] : vt::Sample{};
        return true;
    };
    s.writeSample = [&app](int chip, int i, const vt::Sample& smp, bool undoable) {
        if (chip == app.editors.Patterns().Chip())
            return app.editors.ReplaceSample(i, smp, undoable);
        auto lock = vt::WaveOutAPI::LockAudio();
        vt::VTM* m = app.song.Module(chip);
        if (!m || i < 1 || i >= vt::VTM::SampleSlots)
            return false;
        m->Samples[static_cast<size_t>(i)] = std::make_unique<vt::Sample>(smp);
        app.modified = true;
        return true;
    };
    s.patternLength = [&app](int chip, int pattern) {
        auto lock = vt::WaveOutAPI::LockAudio();
        vt::VTM* m = app.song.Module(chip);
        if (!m || pattern < 0 || pattern > vt::MaxPatternIndex || !m->Patterns[static_cast<size_t>(pattern)])
            return 0;
        return m->Patterns[static_cast<size_t>(pattern)]->Length;
    };
    s.readPatternLine = [&app](int chip, int pattern, int line, vt::Line& out) {
        auto lock = vt::WaveOutAPI::LockAudio();
        vt::VTM* m = app.song.Module(chip);
        if (!m || pattern < 0 || pattern > vt::MaxPatternIndex || !m->Patterns[static_cast<size_t>(pattern)] ||
            line < 0 || line >= vt::MaxPatternLength)
            return false;
        out = m->Patterns[static_cast<size_t>(pattern)]->Lines[static_cast<size_t>(line)];
        return true;
    };
    s.writePatternLines = [&app](int chip, int pattern, int first, const std::vector<vt::Line>& lines, bool undoable) {
        vt::VTM* m = app.song.Module(chip);
        if (!m || pattern < 0 || pattern > vt::MaxPatternIndex || first < 0)
            return false;
        const bool shown = chip == app.editors.Patterns().Chip() && pattern == app.editors.Patterns().PatternIndex();
        if (undoable && shown)
            app.editors.Patterns().SavePatternUndo();
        {
            auto lock = vt::WaveOutAPI::LockAudio();
            auto& p = m->Patterns[static_cast<size_t>(pattern)];
            if (!p)
                p = std::make_unique<vt::Pattern>();
            for (size_t i = 0; i < lines.size() && first + static_cast<int>(i) < vt::MaxPatternLength; i++)
                p->Lines[static_cast<size_t>(first) + i] = lines[i];
        }
        if (undoable && shown)
            app.editors.Patterns().SavePatternRedo();
        app.modified = true;
        app.dirty = true;
        return true;
    };
    s.status = [&app](const std::string& m) { SetStatus(app, m); };
    s.midiSend = [&app](const uint8_t* b, size_t n) {
        if (app.midi)
            app.midi->Send(b, n);
    };
    s.uiChanged = [&app](int i) {
        if (i == app.pluginPanel)
            RefreshPluginPanel(app);
    };
    return s;
}

EditorHost::View ToView(GlView v) { return static_cast<EditorHost::View>(static_cast<int>(v)); }

// The Edit menu's clipboard items for the focused editor.
void EditCommand(App& app, const std::string& what)
{
    EditorHost& ed = app.editors;
    switch (ed.CurrentTab()) {
    case EditorHost::Tab::Patterns: {
        editor::PatternEditor& pe = ed.Patterns();
        if (what == "undo") pe.Undo();
        else if (what == "redo") pe.Redo();
        else if (what == "cut") pe.Cut();
        else if (what == "copy") pe.Copy();
        else if (what == "paste") pe.Paste();
        else if (what == "copy-openmpt") pe.CopyToModPlug();
        else if (what == "copy-renoise") pe.CopyToRenoise();
        else if (what == "copy-famitracker") pe.CopyToFamiTracker();
        break;
    }
    case EditorHost::Tab::Samples: {
        editor::SampleEditor& se = ed.Samples();
        if (what == "undo") se.Undo();
        else if (what == "redo") se.Redo();
        else if (what == "cut") se.Cut();
        else if (what == "copy") se.Copy();
        else if (what == "paste") se.Paste();
        break;
    }
    case EditorHost::Tab::Ornaments: {
        editor::OrnamentEditor& oe = ed.Ornaments();
        if (what == "undo") oe.Undo();
        else if (what == "redo") oe.Redo();
        else if (what == "cut") oe.Cut();
        else if (what == "copy") oe.Copy();
        else if (what == "paste") oe.Paste();
        break;
    }
    default:
        break;
    }
    FieldsChanged(app);
    PatternFieldsChanged(app);
    app.dirty = true;
}

void Play(App& app, const std::string& how)
{
    editor::PatternEditor& pe = app.editors.Patterns();
    if (how == "stop") {
        app.song.Stop();
        app.editors.StopFollowing();
        if (app.plugins)
            app.plugins->Post(VT_EVENT_PLAY_STOPPED);
    } else if (how == "play-stop") {
        if (app.song.Playing())
            return Play(app, "stop");
        return Play(app, "play-from-line");
    } else if (how == "play-from-start") {
        app.song.PlayModule((*app.ui)->get_looping());
    } else if (how == "play-from-line") {
        // the original starts from the cursor's position; libvt's play
        // command starts a position from its first line
        app.song.PlayModule((*app.ui)->get_looping());
    } else if (how == "play-pattern" || how == "play-pattern-from-start") {
        if (!app.song.Empty())
            app.song.PlayPattern(pe.PatternIndex(), true);
    }
    if (how != "stop" && app.plugins && app.song.Playing())
        app.plugins->Post(VT_EVENT_PLAY_STARTED);
    (*app.ui)->set_playing(app.song.Playing());
    app.dirty = true;
}

void Action(App& app, const std::string& a)
{
    MainWindow& ui = **app.ui;
    if (a == "new") {
        if (ConfirmDiscard(app)) {
            app.song.New();
            app.modified = false;
            SongChanged(app);
        }
    } else if (a == "open") {
        static const SDL_DialogFileFilter filters[] = {
            {"Modules", "vt2;pt3;pt2;pt1;stc;stp;sqt;asc;psc;psm;fls;ftc;gtr;fxm;ay;txt"},
            {"All files", "*"},
        };
#ifdef __EMSCRIPTEN__
        (void)filters;
        web::ShowOpenDialog();
#else
        SDL_ShowOpenFileDialog(&OpenDialogDone, &app, app.window, filters, 2,
                               app.settings.lastFolder.empty() ? nullptr : app.settings.lastFolder.c_str(), false);
#endif
    } else if (a == "save") {
        const std::string ext = Extension(app.song.Path());
        if (app.song.Path().empty() || (ext != ".vt2" && ext != ".pt3"))
            SaveAs(app, Output::Song);
        else
            SaveTo(app, app.song.Path());
    } else if (a == "save-as") {
        SaveAs(app, Output::Song);
    } else if (a == "export-wav") {
        dialogs::ShowExportWav(false, [&app](const exporters::WavOptions& o, bool) {
            g_wavOptions = o;
            // unchecked "Export Selected Positions": the position shown
            g_wavOptions.fromPosition = g_wavOptions.toPosition = app.position;
            SaveAs(app, Output::Wav);
        });
    } else if (a == "export-psg") {
        SaveAs(app, Output::Psg);
    } else if (a == "export-ym") {
        SaveAs(app, Output::Ym);
    } else if (a == "export-sndh") {
        SaveAs(app, Output::Sndh);
    } else if (a == "export-zx") {
        dialogs::ShowExportZx([&app](const exporters::ZxOptions& o) {
            g_zxOptions = o;
            SaveAs(app, Output::Zx);
        });
    } else if (a == "options") {
        dialogs::ShowOptions();
    } else if (a == "about") {
        dialogs::ShowAbout(VT_VERSION);
    } else if (a == "tracks-manager") {
        dialogs::ToggleTracksManager();
    } else if (a == "global-transposition") {
        dialogs::ToggleGlobalTransposition();
    } else if (a == "toggle-samples") {
        dialogs::ToggleSamples();
    } else if (a == "exit" || a == "close") {
        if (a == "exit" && ConfirmDiscard(app))
            app.running = false;
    } else if (a.rfind("play", 0) == 0 || a == "stop") {
        Play(app, a);
    } else if (a == "toggle-looping") {
        vt::AY::LoopAllowed = ui.get_looping();
    } else if (a == "toggle-looping-all") {
        vt::Main::LoopAllAllowed = ui.get_looping_all();
    } else if (a == "undo" || a == "redo" || a == "cut" || a == "copy" || a == "paste" || a.rfind("copy-", 0) == 0) {
        EditCommand(app, a);
    } else if (a == "plugin-manager") {
        RefreshPluginList(app);
        ui.set_plugin_manager_visible(true);
    } else if (a == "toggle-chip") {
        app.settings.ym = !app.settings.ym;
        app.settings.ApplyToEngine();
        app.settings.Save();
        ui.set_chip_text(app.settings.ym ? "YM" : "AY");
    } else if (a == "toggle-channels") {
        static const char* names[] = {"Mono", "ABC", "ACB", "BAC", "BCA", "CAB", "CBA"};
        app.settings.channelAllocation = (app.settings.channelAllocation + 1) % 7;
        app.settings.ApplyToEngine();
        app.settings.Save();
        ui.set_channels_text(names[app.settings.channelAllocation]);
    } else if (a == "maximize") {
        SDL_MaximizeWindow(app.window);
    } else if (a == "normal") {
        SDL_RestoreWindow(app.window);
    } else {
        SetStatus(app, "Not implemented yet: " + a);
    }
}

void WireUi(App& app)
{
    MainWindow& ui = **app.ui;
    ui.set_version(VT_VERSION);
    ui.set_chip_text(app.settings.ym ? "YM" : "AY");
    {
        static const char* names[] = {"Mono", "ABC", "ACB", "BAC", "BCA", "CAB", "CBA"};
        ui.set_channels_text(names[std::clamp(app.settings.channelAllocation, 0, 6)]);
    }
    ui.set_volume(app.settings.globalVolume);
    ApplyTheme(app);
    InitBrowsers(app);

    ui.on_action([&app](const slint::SharedString& a) { Action(app, std::string(a)); });
    dialogs::Init(ui, MakeDialogHost(app));
    ui.on_open_recent([&app](int i) {
        if (i >= 0 && i < static_cast<int>(app.settings.recentFiles.size()))
            OpenFile(app, std::string(app.settings.recentFiles[static_cast<size_t>(i)]));
    });
    ui.on_volume_changed([&app](int v) {
        app.settings.globalVolume = v;
        vt::Main::GlobalVolume = v;
    });
    // ---- the song windows ----
    const SongWindows& song = ui.global<SongWindows>();
    song.on_tab_selected([&app](int chip, int tab) {
        app.chipViews[static_cast<size_t>(chip)].tab = tab;
        if (tab <= 2)
            app.editors.SetTab(chip, static_cast<EditorHost::Tab>(tab));
        else
            app.editors.SetCurrentChip(chip);
        PushChip(app, chip);
        FieldsChanged(app);
    });
    song.on_mute_toggled([&app](int chip, bool on) {
        app.chipViews[static_cast<size_t>(chip)].mute = on;
        PushChip(app, chip);
        SetStatus(app, "Not implemented yet: mute a song");
    });
    song.on_solo_toggled([&app](int chip, bool on) {
        app.chipViews[static_cast<size_t>(chip)].solo = on;
        PushChip(app, chip);
        SetStatus(app, "Not implemented yet: solo a song");
    });
    // the Options and Info tabs: straight into the chip's module
    const SongOptions& so = ui.global<SongOptions>();
    so.on_selected([&app](int chip, int group, int i) {
        vt::VTM* m = app.song.Module(chip);
        if (!m)
            return;
        static const int chipFreqs[] = {894887, 831303, 1773400, 1750000, 1000000, 1500000, 2000000, 3500000,
                                        1520640, 1594560, 1690000, 1789773, 1898000, 2010000, 2128640, 2255040,
                                        2389760, 2531840, 2681600, 2841600, 3041280};
        static const int intFreqs[] = {48828, 50000, 60000, 100000, 200000, 48000};
        if (group == 0 && i >= 0 && i < 21)
            m->ChipFreq = chipFreqs[i];
        else if (group == 1 && i >= 0 && i < 6)
            m->IntFreq = intFreqs[i];
        else if (group == 2)
            m->FeaturesLevel = static_cast<decltype(m->FeaturesLevel)>(std::clamp(i, 0, 2));
        else if (group == 3)
            m->HasHeader = i == 0;
        app.modified = true;
        RefreshChips(app);
    });
    so.on_manual([&app](int chip, int which, const slint::SharedString& text) {
        vt::VTM* m = app.song.Module(chip);
        if (!m)
            return;
        const int v = std::atoi(std::string(text).c_str());
        if (which == 0 && v >= 700000 && v <= 3546800)
            m->ChipFreq = v;
        else if (which == 1 && v >= 1000 && v <= 2000000)
            m->IntFreq = v;
        app.modified = true;
        RefreshChips(app);
    });
    const SongInfo& si = ui.global<SongInfo>();
    si.on_changed([&app](int chip, const slint::SharedString& text) {
        if (vt::VTM* m = app.song.Module(chip)) {
            m->Info = std::string(text);
            app.modified = true;
        }
    });
    si.on_show_toggled([&app](int chip, bool on) {
        if (vt::VTM* m = app.song.Module(chip)) {
            m->ShowInfo = on;
            app.modified = true;
        }
        RefreshChips(app);
    });
    ui.on_status_copied([&app] { SDL_SetClipboardText(std::string((*app.ui)->get_status_ints()).c_str()); });

    // plugins
    ui.on_plugin_toggled([&app](int i, bool on) {
        if (!on && i == app.pluginPanel) {
            app.plugins->ClosePanel(i);
            app.pluginPanel = -1;
            (*app.ui)->set_plugin_panel_visible(false);
        }
        app.plugins->SetEnabled(i, on);
        app.settings.plugins = plugins::PluginManager::JoinNames(app.plugins->EnabledNames());
        app.settings.Save();
        RefreshPluginList(app);
    });
    ui.on_plugin_open([&app](int i) {
        app.pluginPanel = i;
        app.pluginParams.reset();
        app.pluginLastUi.clear();
        app.plugins->OpenPanel(i);
        RefreshPluginPanel(app);
        (*app.ui)->set_plugin_manager_visible(false);
        (*app.ui)->set_plugin_panel_visible(true);
    });
    ui.on_plugin_param_changed([&app](int i, float v, const slint::SharedString& t) {
        app.plugins->ParamChanged(app.pluginPanel, i, v, std::string(t));
    });
    ui.on_plugin_button([&app](int i) {
        app.plugins->Button(app.pluginPanel, i);
        app.dirty = true;
    });
    ui.on_plugin_panel_closed([&app] {
        app.plugins->ClosePanel(app.pluginPanel);
        app.pluginPanel = -1;
        (*app.ui)->set_plugin_panel_visible(false);
    });

    // ---- the Patterns tab ----
    const PatternsTab& pt = ui.global<PatternsTab>();
    pt.on_load([&app](int chip) { app.editors.SetCurrentChip(chip); Action(app, "open"); });
    pt.on_save([&app](int chip) { app.editors.SetCurrentChip(chip); Action(app, "save"); });
    pt.on_pattern_edited([&app](int chip, int p) { app.editors.SetCurrentChip(chip);
        app.editors.Patterns().SelectPattern(p);
        PatternFieldsChanged(app);
        app.dirty = true;
    });
    pt.on_length_edited([&app](int chip, int len) { app.editors.SetCurrentChip(chip);
        editor::PatternEditor& pe = app.editors.Patterns();
        vt::VTM* m = pe.Module();
        if (!m)
            return;
        pe.SavePatternUndo();
        {
            auto lock = vt::WaveOutAPI::LockAudio();
            auto& pat = m->Patterns[static_cast<size_t>(pe.PatternIndex())];
            if (!pat)
                pat = std::make_unique<vt::Pattern>();
            pat->Length = std::clamp(len, 1, vt::MaxPatternLength);
        }
        pe.SavePatternRedo();
        app.modified = true;
        app.dirty = true;
    });
    pt.on_speed_edited([&app](int chip, int sp) { app.editors.SetCurrentChip(chip);
        if (vt::VTM* m = app.editors.Patterns().Module()) {
            m->InitialDelay = static_cast<uint8_t>(std::clamp(sp, 1, 255));
            app.modified = true;
        }
        PatternFieldsChanged(app);
    });
    pt.on_octave_edited([&app](int chip, int o) { app.editors.SetCurrentChip(chip); app.editors.Patterns().SetOctave(o); });
    pt.on_auto_step_toggled([&app](int chip, bool on) { app.editors.SetCurrentChip(chip); app.editors.Patterns().autoStep = on; });
    pt.on_auto_step_edited([&app](int chip, int v) { app.editors.SetCurrentChip(chip); app.editors.Patterns().autoStepValue = v; });
    pt.on_auto_env_toggled([&app](int chip, bool on) { app.editors.SetCurrentChip(chip); app.editors.Patterns().autoEnv = on; });
    pt.on_tone_table_edited([&app](int chip, int t) { app.editors.SetCurrentChip(chip);
        if (vt::VTM* m = app.editors.Patterns().Module()) {
            m->NoteTable = static_cast<vt::NoteTableType>(std::clamp(t, 0, 4));
            app.modified = true;
        }
    });
    pt.on_title_edited([&app](int chip, const slint::SharedString& t) { app.editors.SetCurrentChip(chip);
        if (vt::VTM* m = app.song.Module(chip)) {
            m->Title = std::string(t).substr(0, 32);
            app.modified = true;
        }
    });
    pt.on_author_edited([&app](int chip, const slint::SharedString& t) { app.editors.SetCurrentChip(chip);
        if (vt::VTM* m = app.song.Module(chip)) {
            m->Author = std::string(t).substr(0, 32);
            app.modified = true;
        }
    });
    pt.on_position_clicked([&app](int chip, int i) { app.editors.SetCurrentChip(chip);
        app.position = i;
        app.editors.Patterns().SelectPosition(i);
        PatternFieldsChanged(app);
        app.dirty = true;
    });
    pt.on_hl_step_edited([&app](int chip, int v) { app.editors.SetCurrentChip(chip);
        app.editors.Patterns().hlStep = v;
        app.dirty = true;
    });
    pt.on_auto_hl_toggled([&app](int chip, bool on) { app.editors.SetCurrentChip(chip);
        app.editors.Patterns().autoHL = on;
        app.dirty = true;
    });
    pt.on_option_toggled([&app](int chip, int which, bool on) { app.editors.SetCurrentChip(chip);
        if (which == 0)
            vt::Main::EnvelopeAsNote = on;
        else if (which == 1)
            app.editors.Patterns().useLastNoteParams = on;
        else
            vt::Main::MoveBetweenPatterns = on;
        app.dirty = true;
    });

    // ---- the Samples and Ornaments tabs ----
    const SamOrnTab& st = ui.global<SamOrnTab>();
    st.on_number_edited([&app](int chip, int kind, int n) { app.editors.SetCurrentChip(chip);
        if (kind == 1)
            app.editors.Ornaments().SetOrnamentIndex(n);
        else
            app.editors.Samples().SetSampleIndex(n);
        FieldsChanged(app);
    });
    st.on_length_edited([&app](int chip, int kind, int n) { app.editors.SetCurrentChip(chip);
        if (kind == 1)
            app.editors.Ornaments().SetLength(n);
        else
            app.editors.Samples().SetLength(n);
        FieldsChanged(app);
    });
    st.on_loop_edited([&app](int chip, int kind, int n) { app.editors.SetCurrentChip(chip);
        if (kind == 1)
            app.editors.Ornaments().SetLoop(n);
        else
            app.editors.Samples().SetLoop(n);
        FieldsChanged(app);
    });
    st.on_octave_edited([&app](int chip, int kind, int n) { app.editors.SetCurrentChip(chip);
        if (kind == 1)
            app.editors.Ornaments().SetOctave(n);
        else
            app.editors.Samples().SetOctave(n);
    });
    st.on_tone_shift_toggled([&app](int chip, int kind, bool on) { app.editors.SetCurrentChip(chip);
        if (kind == 1)
            app.editors.Ornaments().SetToneShiftAsNote(on);
        else
            app.editors.Samples().SetToneShiftAsNote(on);
        app.chipViews[static_cast<size_t>(chip)].so_tone_shift->set_row_data(static_cast<size_t>(kind), on);
        PushChip(app, chip);
        app.dirty = true;
    });
    auto step = [&app](int kind, int d) {
        if (kind == 1)
            app.editors.Ornaments().SetOrnamentIndex(std::clamp(app.editors.Ornaments().OrnamentIndex() + d, 1, 15));
        else
            app.editors.Samples().SetSampleIndex(std::clamp(app.editors.Samples().SampleIndex() + d, 1, 31));
        FieldsChanged(app);
    };
    st.on_prev([step, &app](int chip, int kind) { app.editors.SetCurrentChip(chip); step(kind, -1); });
    st.on_next([step, &app](int chip, int kind) { app.editors.SetCurrentChip(chip); step(kind, 1); });
    st.on_copy([&app](int chip, int kind) { app.editors.SetCurrentChip(chip);
        if (kind == 1)
            app.editors.Ornaments().CopyAll();
        else
            app.editors.Samples().CopyAll();
    });
    st.on_paste([&app](int chip, int kind) { app.editors.SetCurrentChip(chip);
        if (kind == 1)
            app.editors.Ornaments().PasteWhole();
        else
            app.editors.Samples().PasteWhole();
        FieldsChanged(app);
    });
    st.on_drive_selected([&app](int chip, int kind, int i) { app.editors.SetCurrentChip(chip);
        auto& roots = app.browserRoots[kind];
        if (i < 0 || i >= static_cast<int>(roots.size()))
            return;
        editor::FileBrowser& b = app.browsers[static_cast<size_t>(kind)];
        b.currentDir = roots[static_cast<size_t>(i)];
        b.InitDir();
        RefreshBrowser(app, kind);
    });
    st.on_file_clicked([&app](int chip, int kind, int i) { app.editors.SetCurrentChip(chip);
        const SamOrnTab& t = (*app.ui)->global<SamOrnTab>();
        auto sel = std::make_shared<slint::VectorModel<int>>(std::vector<int>{
            t.get_file_selected()->row_data(0).value_or(-1), t.get_file_selected()->row_data(1).value_or(-1)});
        sel->set_row_data(static_cast<size_t>(kind), i);
        t.set_file_selected(sel);
        editor::FileBrowser& b = app.browsers[static_cast<size_t>(kind)];
        if (i >= 0 && i < static_cast<int>(b.items.size()) && !b.items[static_cast<size_t>(i)].isDir &&
            !b.items[static_cast<size_t>(i)].isUp) {
            std::string error;
            if (!app.editors.PreviewFile(kind == 1, b.items[static_cast<size_t>(i)].path, error))
                SetStatus(app, error);
        }
    });
    st.on_file_activated([&app](int chip, int kind, int i) { app.editors.SetCurrentChip(chip);
        editor::FileBrowser& b = app.browsers[static_cast<size_t>(kind)];
        const auto r = b.Open(i);
        if (r.navigated) {
            RefreshBrowser(app, kind);
            return;
        }
        if (!r.file.empty()) {
            std::string error;
            if (!app.editors.LoadFile(kind == 1, r.file, error))
                SetStatus(app, error);
            FieldsChanged(app);
        }
    });
    st.on_browser_toggle([&app](int chip, int kind) { app.editors.SetCurrentChip(chip);
        auto& vis = app.chipViews[static_cast<size_t>(chip)].so_browser_visible;
        vis->set_row_data(static_cast<size_t>(kind), !vis->row_data(static_cast<size_t>(kind)).value_or(true));
        PushChip(app, chip);
    });
    ui.on_open_demo([&app](int i) {
        if (i >= 0 && i < static_cast<int>(app.demoSongs.size()))
            OpenFile(app, app.demoSongs[static_cast<size_t>(i)]);
    });
    st.on_unloop([&app](int chip, int) { app.editors.SetCurrentChip(chip);
        dialogs::ShowUnloop([&app](int count, bool calcSlides) {
            app.editors.Samples().Unloop(count, calcSlides);
            FieldsChanged(app);
        });
    });
    st.on_clear([&app](int chip, int kind) { app.editors.SetCurrentChip(chip);
        if (kind == 1)
            app.editors.Ornaments().Clear();
        else
            app.editors.Samples().Clear();
        FieldsChanged(app);
    });

    // ---- the editors ----
    EditorHost& ed = app.editors;
    ed.onRedraw = [&app] { app.dirty = true; };
    ed.onModified = [&app] { app.modified = true; };
    ed.onPosition = [&app](int position) {
        app.position = position;
        PatternFieldsChanged(app);
    };
    ed.onPositionsChanged = [&app] { PositionsChanged(app); };
    ed.onPlayStop = [&app] { Play(app, "play-stop"); };
    ed.onTabChanged = [&app](int chip, EditorHost::Tab tab) {
        app.chipViews[static_cast<size_t>(chip)].tab = static_cast<int>(tab);
        PushChip(app, chip);
        FieldsChanged(app);
    };
    ed.onMessage = [&app](const std::string& m) { SetStatus(app, m); };
    ed.onFieldsChanged = [&app] { FieldsChanged(app); };

    // ---- the GL views ----
    const GlInput& gl = ui.global<GlInput>();
    gl.on_geometry([&app](int chip, GlView v, float x, float y, float w, float h) {
        if (chip < 0 || chip >= 3)
            return;
        app.views[static_cast<size_t>(chip)][static_cast<size_t>(v)] = {x, y, w, h};
        app.dirty = true;
    });
    gl.on_focused([&app](int chip, GlView v) { app.editors.SetFocus(chip, ToView(v)); });
    gl.on_key_pressed([&app](int chip, GlView v, const slint::private_api::KeyEvent& e) {
        const editor::KeyEvent k = ToEditorKey(e);
        if (k.key == editor::Key::F5 || k.key == editor::Key::F6 || k.key == editor::Key::F7 ||
            k.key == editor::Key::F8 || (k.key == editor::Key::Escape && app.song.Playing())) {
            Play(app, k.key == editor::Key::F5   ? "play-from-line"
                      : k.key == editor::Key::F6 ? "play-from-start"
                      : k.key == editor::Key::F7 ? "play-pattern"
                      : k.key == editor::Key::F8 ? "play-pattern-from-start"
                                                 : "stop");
            return true;
        }
        if (k.key == editor::Key::None)
            return false;
        app.editors.KeyDown(chip, ToView(v), k);
        PatternFieldsChanged(app);
        return true;
    });
    gl.on_key_released([&app](int chip, GlView v, const slint::private_api::KeyEvent& e) {
        const editor::KeyEvent k = ToEditorKey(e);
        if (k.key == editor::Key::None)
            return false;
        app.editors.KeyUp(chip, ToView(v), k);
        return true;
    });
    gl.on_pointer([&app](int chip, GlView v, const slint::private_api::PointerEvent& e, float x, float y) {
        editor::MouseEvent m;
        switch (e.kind) {
        case slint::private_api::PointerEventKind::Down: m.type = editor::MouseEvent::Type::Press; break;
        case slint::private_api::PointerEventKind::Up: m.type = editor::MouseEvent::Type::Release; break;
        case slint::private_api::PointerEventKind::Move: m.type = editor::MouseEvent::Type::Move; break;
        default: return;
        }
        switch (e.button) {
        case slint::PointerEventButton::Left: m.button = editor::MouseButton::Left; break;
        case slint::PointerEventButton::Right: m.button = editor::MouseButton::Right; break;
        case slint::PointerEventButton::Middle: m.button = editor::MouseButton::Middle; break;
        default: m.button = editor::MouseButton::None; break;
        }
        m.mods = {e.modifiers.shift, e.modifiers.control || e.modifiers.meta, e.modifiers.alt};
        const float scale = app.platform->Adapter() ? app.platform->Adapter()->ScaleFactor() : 1.0f;
        m.x = x * scale;
        m.y = y * scale;
        app.editors.Mouse(chip, ToView(v), m);
        PatternFieldsChanged(app);
    });
    gl.on_scrolled([&app](int chip, GlView v, float x, float y, float, float dy) {
        editor::MouseEvent m;
        m.type = editor::MouseEvent::Type::Wheel;
        const float scale = app.platform->Adapter() ? app.platform->Adapter()->ScaleFactor() : 1.0f;
        m.x = x * scale;
        m.y = y * scale;
        m.wheelDelta = dy / 40.0f;  // the platform sends 40 px a notch
        app.editors.Mouse(chip, ToView(v), m);
        return true;
    });
}

// The GL views where Slint put them, and what the Slint side needs back
// from them: the channel header's boxes over the pattern's columns, the
// window's width from the pattern's.
void LayoutViews(App& app, float scale)
{
    // the original's editor font: points at 96 DPI, cells from the face's
    // own advance and line height
    const float em = app.settings.fontSize * 96.0f / 72.0f * scale;
    app.text.SetNaturalSize(em);
    // rows as Consolas spaces them (24 px at 16 pt in the original's
    // screenshots), whatever the face's own line gap
    app.editors.SetMetrics(std::round(app.text.FaceAdvance() * em), std::round(em * 1.125f), scale);
    const int chips = app.editors.ChipCount();
    for (int c = 0; c < 3; c++) {
        const int tab = static_cast<int>(app.editors.TabOf(c));
        for (int v = 0; v < static_cast<int>(EditorHost::View::Count); v++) {
            const bool shown = c < chips && (v == 0 ? tab == 0 : v <= 3 ? tab == 1 : tab == 2) &&
                               app.chipViews[static_cast<size_t>(c)].tab == tab;
            const gfx::Rect& r = app.views[static_cast<size_t>(c)][static_cast<size_t>(v)];
            app.editors.SetArea(c, static_cast<EditorHost::View>(v),
                                shown ? gfx::Rect{r.x * scale, r.y * scale, r.w * scale, r.h * scale} : gfx::Rect{});
        }
        if (c >= chips || tab != 0)
            continue;
        // the channel header (C# ResizeChannelsBox): each box over its column,
        // the highlight box up to the envelope/noise separator
        const gfx::Rect& p = app.views[static_cast<size_t>(c)][0];
        std::array<float, 7> g{};
        g[0] = (app.editors.SeparatorX(c, 2) / scale) - p.x;
        for (int i = 0; i < 3; i++) {
            const float x0 = app.editors.SeparatorX(c, i + 2) / scale - p.x + 4;
            const float x1 = app.editors.SeparatorX(c, i + 3) / scale - p.x;
            g[static_cast<size_t>(1 + i * 2)] = x0;
            g[static_cast<size_t>(2 + i * 2)] = x1 - x0;
        }
        if (g != app.channelGeometry[static_cast<size_t>(c)]) {
            app.channelGeometry[static_cast<size_t>(c)] = g;
            ChipView& cv = app.chipViews[static_cast<size_t>(c)];
            cv.autohl_w = g[0];
            cv.channel_x = std::make_shared<slint::VectorModel<float>>(std::vector<float>{g[1], g[3], g[5]});
            cv.channel_w = std::make_shared<slint::VectorModel<float>>(std::vector<float>{g[2], g[4], g[6]});
            PushChip(app, c);
        }
    }
    const gfx::Rect& p = app.views[0][0];
    // the window as wide as the pattern editor, once
    if (!app.sized && p.w > 0) {
        app.sized = true;
        // the pattern's width, but at least the toolbox row's (C#: JoinTracksBox.Right + 6)
        const float songW = std::max(app.editors.PatternWidth() / scale, 626.0f);
        (*app.ui)->set_song_width(songW);
        int w = 0, h = 0;
        SDL_GetWindowSize(app.window, &w, &h);
        if (!(SDL_GetWindowFlags(app.window) & SDL_WINDOW_MAXIMIZED))
            SDL_SetWindowSize(app.window, static_cast<int>((songW + 8) * chips), h);
    }
}

// The status bar's interrupts and times (C# UpdateIntsInfo, ReCalcTimes).
void UpdateTimes(App& app)
{
    const vt::VTM* m = app.editors.Patterns().Module();
    MainWindow& ui = **app.ui;
    if (!m || m->Positions.Length == 0) {
        ui.set_status_ints("0:0:0");
        ui.set_status_time("0:00 / 0:00");
        return;
    }
    const int pos = std::clamp(app.position, 0, m->Positions.Length - 1);
    int delay = 0, delay2 = 0;
    const int total = vt::VTModule::GetModuleTime(*m);
    const int begin = vt::VTModule::GetPositionTime(*m, pos, delay);
    const int line = vt::VTModule::GetPositionTimeEx(*m, pos, delay2, app.editors.Patterns().CurrentPatternLine());
    const std::string ints = std::to_string(begin) + ":" + std::to_string(line) + ":" + std::to_string(total);
    const std::string time = vt::VTModule::IntsToTime(begin + line) + " / " + vt::VTModule::IntsToTime(total);
    if (std::string(ui.get_status_ints()) != ints)
        ui.set_status_ints(slint::SharedString(ints));
    if (std::string(ui.get_status_time()) != time)
        ui.set_status_time(slint::SharedString(time));
}

// The editor follows the sound being heard.
void FollowPlayback(App& app)
{
    if (!app.song.Playing())
        return;
    Song::PlayPosition where;
    if (!app.song.AudiblePosition(app.audio.QueuedBytes(), where))
        return;
    if (where.line != app.playLine || where.position != app.position) {
        app.playLine = where.line;
        if (where.position != app.position && app.followPlay)
            app.position = where.position;
        // every chip's window follows its own position list
        for (size_t c = 0; app.chipModel && c < app.chipModel->row_count(); c++) {
            const auto& w = where.chips[c];
            app.editors.FollowPlay(static_cast<int>(c), w[0], w[1], w[2], app.followPlay);
            if (app.chipViews[c].play_position != w[0]) {
                app.chipViews[c].play_position = w[0];
                PushChip(app, static_cast<int>(c));
            }
        }
        if (app.followPlay)
            RefreshChips(app);
        app.dirty = true;
    }
}

bool SaveScreenshot(const std::string& path, int w, int h)
{
    std::vector<uint8_t> pixels(static_cast<size_t>(w) * h * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    SDL_Surface* s = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
    if (!s)
        return false;
    for (int y = 0; y < h; y++)  // GL's rows run bottom up
        std::memcpy(static_cast<uint8_t*>(s->pixels) + static_cast<size_t>(y) * s->pitch,
                    pixels.data() + static_cast<size_t>(h - 1 - y) * w * 4, static_cast<size_t>(w) * 4);
    const bool ok = SDL_SavePNG(s, path.c_str());
    SDL_DestroySurface(s);
    return ok;
}

void HandleSdlEvent(App& app, const SDL_Event& event)
{
    if (event.type == SDL_EVENT_QUIT) {
        if (ConfirmDiscard(app))
            app.running = false;
    }
    else if (event.type == SDL_EVENT_DROP_FILE && event.drop.data)
        OpenFile(app, event.drop.data);
    else if (event.type != app.platform->WakeEventType())
        app.platform->HandleEvent(event);
    if (event.type == SDL_EVENT_WINDOW_RESIZED || event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
        app.dirty = true;
}

void Frame(App& app)
{
    // Wait when nothing moves, so an idle tracker costs nothing.
    SDL_Event event;
    auto* adapter = app.platform->Adapter();
#ifndef __EMSCRIPTEN__
    const bool busy = app.dirty || app.song.Playing() || (adapter && adapter->NeedsRedraw()) ||
                      !app.screenshot.empty();
    if (!busy && SDL_WaitEventTimeout(&event, 16))
        HandleSdlEvent(app, event);
#endif
    while (SDL_PollEvent(&event))
        HandleSdlEvent(app, event);
    app.platform->RunPendingTasks();
    std::shared_ptr<vt::AppEventArgs> appEvent;
    while (vt::AppEvents::TryDequeue(appEvent))
        HandleAppEvent(app, *appEvent);
    if (app.platform->QuitRequested())
        app.running = false;
    if (app.midi)
        app.midi->Poll([&app](const midi::Message& m) {
            // MIDI 24 (C1) is the tracker's C-1, as the MIDI out maps it (the
            // C# took 21 off on the way in, a minor third from its own out)
            if (app.plugins)
                app.plugins->PostMidi(m.bytes.data(), m.bytes.size(), m.timestamp);
            const int note = m.Data1() - 24;
            if (m.Type() == 0x90 && m.Data2() > 0)
                app.editors.MidiNoteOn(note);
            else if (m.Type() == 0x80 || (m.Type() == 0x90 && m.Data2() == 0))
                app.editors.MidiNoteOff(note);
            else if (m.Status() == 0xFA)
                Play(app, "play-from-start");
            else if (m.Status() == 0xFC)
                Play(app, "stop");
        });
    FollowPlayback(app);
    if (app.plugins)
        app.plugins->Pump();
    // the caret blinks every half second
    const bool caretPhase = ((SDL_GetTicks() - app.start) / 500) % 2 == 0;
    if (caretPhase != app.caretPhase) {
        app.caretPhase = caretPhase;
        app.dirty = true;
    }
#ifdef __EMSCRIPTEN__
    // no release thread on the web: hardware output is sent from the frame loop
    if (app.hwOut) {
        const uint64_t rendered = vt::WaveOutAPI::TotalSamplesRendered();
        const uint64_t queued = app.audio.QueuedBytes() / static_cast<uint64_t>(vt::WaveOutAPI::FrameBytes());
        app.hwOut->Pump(rendered > queued ? rendered - queued : 0);
    }
#endif

    adapter = app.platform->Adapter();
    if (!adapter)
        return;
    if (app.dirty)
        UpdateTimes(app);
    const bool slintChanged = adapter->RenderIfNeeded();
    if (!slintChanged && !app.dirty && app.screenshot.empty())
        return;
    app.dirty = false;

    int fbW = 0, fbH = 0;
    SDL_GetWindowSizeInPixels(app.window, &fbW, &fbH);
    const float scale = adapter->ScaleFactor();

    glViewport(0, 0, fbW, fbH);
    const gfx::Color ground = gfx::Color::Rgb(app.editors.Ground());
    glClearColor(ground.r, ground.g, ground.b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    const float seconds = static_cast<float>(SDL_GetTicks() - app.start) / 1000.0f;
    LayoutViews(app, scale);
    app.text.SetTime(seconds);
    app.text.SetGround(ground);
    app.text.Begin(fbW, fbH);
    app.editors.Draw(app.text, seconds);
    app.text.End();

    adapter->Composite(fbW, fbH);

    if (!app.screenshot.empty() && ++app.frameCount >= app.screenshotFrames) {
        SDL_Log(SaveScreenshot(app.screenshot, fbW, fbH) ? "saved %s" : "could not save %s", app.screenshot.c_str());
        app.screenshot.clear();
        app.running = false;
    }
    SDL_GL_SwapWindow(app.window);
    if (app.afterFirstFrame) {
        auto action = std::move(app.afterFirstFrame);
        app.afterFirstFrame = nullptr;
        action();
    }
}

#ifdef __EMSCRIPTEN__
void FrameThunk(void* user) { Frame(*static_cast<App*>(user)); }
#endif

} // namespace

int main(int argc, char** argv)
{
    static App app;  // static: on the web, main returns while the loop runs on
    std::string openPath;
    bool playAtStart = false;
    bool optionsAtStart = false;
    bool aboutAtStart = false;
    int startTab = 0;
    std::string startPlugin;
    std::vector<std::string> startActions;  // --action NAME: a menu action after the first frame
    for (int i = 1; i < argc; i++) {
        const std::string arg = argv[i];
        if (arg == "--screenshot" && i + 1 < argc)
            app.screenshot = argv[++i];
        else if (arg == "--frames" && i + 1 < argc)
            app.screenshotFrames = std::max(1, std::atoi(argv[++i]));
        else if (arg == "--play")
            playAtStart = true;
        else if (arg == "--options")
            optionsAtStart = true;
        else if (arg == "--tab" && i + 1 < argc)
            startTab = std::atoi(argv[++i]);
        else if (arg == "--action" && i + 1 < argc)
            startActions.push_back(argv[++i]);
        else if (arg == "--plugin" && i + 1 < argc)
            startPlugin = argv[++i];
        else if (arg == "--about")
            aboutAtStart = true;
        else
            openPath = arg;
    }

#ifdef __EMSCRIPTEN__
    web::Init();
#endif
    // the name and id the desktop shows, matching the launcher
    // (platform/linux/vortextracker.desktop; Wayland's app id)
    SDL_SetAppMetadata("Vortex Tracker", VT_VERSION, "vortextracker");
    SDL_SetHint(SDL_HINT_APP_ID, "vortextracker");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_EVENTS)) {
        SDL_Log("SDL_Init: %s", SDL_GetError());
        return 1;
    }

#ifdef __EMSCRIPTEN__
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
#ifdef __APPLE__
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
#endif
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    app.start = SDL_GetTicks();
    app.uiThread = std::this_thread::get_id();
    app.window = SDL_CreateWindow("Vortex Tracker", 1280, 800,
                                  SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                      SDL_WINDOW_HIDDEN);
    if (!app.window) {
        SDL_Log("SDL_CreateWindow: %s", SDL_GetError());
        return 1;
    }
#if !defined(__EMSCRIPTEN__) && !defined(__APPLE__)
    // the title bar's and taskbar's icon (Windows takes the exe's for its
    // shell; X11 and Wayland only know this one). macOS uses the bundle's.
    if (SDL_IOStream* io = SDL_IOFromConstMem(kWindowIconPng, sizeof kWindowIconPng)) {
        if (SDL_Surface* icon = SDL_LoadPNG_IO(io, true)) {
            if (!SDL_SetWindowIcon(app.window, icon))
                SDL_Log("window icon: %s", SDL_GetError());
            SDL_DestroySurface(icon);
        } else {
            SDL_Log("window icon: %s", SDL_GetError());
        }
    }
#endif
    app.context = SDL_GL_CreateContext(app.window);
    if (!app.context) {
        SDL_Log("SDL_GL_CreateContext: %s", SDL_GetError());
        return 1;
    }
    SDL_GL_MakeCurrent(app.window, app.context);
    SDL_GL_SetSwapInterval(1);
    const char* missing = nullptr;
    if (!gl::Load(&missing)) {
        SDL_Log("OpenGL 3.3 is missing %s", missing ? missing : "?");
        return 1;
    }
    SDL_StartTextInput(app.window);

    auto platform = std::make_unique<platform::SdlSlintPlatform>(app.window);
    app.platform = platform.get();
    slint::platform::set_platform(std::move(platform));

    app.settings.Load();
    app.followPlay = app.settings.followPlay;
    if (!app.text.Init(app.settings.face.c_str()))
        SDL_Log("MSDF text: no shader or atlas; the pattern editor will be blank");
    app.appliedFace = app.settings.face;

    try {
        app.midi = std::make_unique<midi::MidiService>();
    } catch (...) {
        app.midi.reset();
    }

    // libvt: answers on this thread, a queue from any other
    vt::AppEvents::IsOnUIThread = [] { return std::this_thread::get_id() == app.uiThread; };
    vt::AppEvents::Dispatcher = [](vt::AppEventArgs& e) { HandleAppEvent(app, e); };
    dialogs::InstallFxmHook();
    vt::WaveAyumi::Progress = [](const vt::ProgressBarEventArgs& e) { dialogs::Progress(e); };
    Song::InitEngine(SampleRate, Channels);
    app.settings.ApplyToEngine();
    // every play command resets the chip settings (AY::SetDefault): put ours back
    vt::WaveOutAPI::PlayContextApplied = [] { app.settings.ApplyToEngine(); };

    app.ui = MainWindow::create();
    WireUi(app);
    app.song.New();
    SongChanged(app);
    (*app.ui)->show();

    UpdateRecent(app);
    if (app.midi) {
        if (!app.settings.midiInput.empty())
            app.midi->OpenInput(app.settings.midiInput);
        if (!app.settings.midiOutput.empty())
            app.midi->OpenOutput(app.settings.midiOutput);
    }
    const bool audioOk = app.audio.Open(app.settings.audioDevice, SampleRate, Channels,
                                        [](int16_t* samples, int frames) { Song::Render(samples, frames, Channels); });
    app.appliedAudioDevice = app.settings.audioDevice;
    app.appliedMidiIn = app.settings.midiInput;
    app.appliedMidiOut = app.settings.midiOutput;

    app.hwTransport = std::make_unique<hw::DeviceTransport>(app.midi.get());
    app.hwOut = std::make_unique<hw::HardwareOut>(*app.hwTransport);
    // One register dispatcher for the hardware output and the plugins
    // (AY::RegisterEvent is a single function).
    {
        auto lock = vt::WaveOutAPI::LockAudio();
        vt::AY::RegisterEvent = [](const vt::RegisterEventArgs& e) {
            if (app.hwOut)
                app.hwOut->Capture(e);
            if (app.plugins)
                app.plugins->PostRegisters(e);
        };
    }
    vt::WaveOutAPI::PlaybackEnded = [] {
        if (app.hwOut)
            app.hwOut->PlaybackEnded();
    };
    if (audioOk) {
        // the frame being heard: rendered, less what the device still holds
        app.hwOut->SetAudioClock([] {
            const uint64_t rendered = vt::WaveOutAPI::TotalSamplesRendered();
            const uint64_t queued = app.audio.QueuedBytes() / static_cast<uint64_t>(vt::WaveOutAPI::FrameBytes());
            return rendered > queued ? rendered - queued : 0;
        });
    } else {
        app.hwOut->UseWallClock();
    }
    ConfigureHardware(app);

    app.plugins = std::make_unique<plugins::PluginManager>(PluginServices(app), plugins::SdlNativeLoader());
    app.plugins->SetEnabledNames(plugins::PluginManager::SplitNames(app.settings.plugins));
    app.plugins->RegisterBuiltins();
#ifndef __EMSCRIPTEN__
    {
        std::vector<std::string> errors;
        const char* base = SDL_GetBasePath();
        const std::string folder = std::string(base ? base : "") + "plugins";
        app.plugins->Discover(folder, &errors);
        (*app.ui)->set_plugin_folder(slint::SharedString(folder));
        if (!errors.empty())
            (*app.ui)->set_plugin_message(slint::SharedString(errors.front()));
    }
    // (not on the web: the playback event worker is a thread)
    vt::VTModule::PlaybackEvent = [](const vt::PlaybackEventArgs& e) {
        if (app.plugins)
            app.plugins->PostPlayback(e);
    };
#endif

    // after the first frame, so the window is drawn before anything can ask
    // a question
    app.afterFirstFrame = [openPath, playAtStart, startTab, startPlugin, startActions] {
        for (const std::string& a : startActions)
            Action(app, a);
        if (!openPath.empty())
            OpenFile(app, openPath);
        if (!startPlugin.empty() && app.plugins) {
            const int i = app.plugins->Find(startPlugin);
            if (i >= 0) {
                app.plugins->SetEnabled(i, true);
                (*app.ui)->invoke_plugin_open(i);
            }
        }
        if (startTab > 0)
            (*app.ui)->global<SongWindows>().invoke_tab_selected(0, std::clamp(startTab, 0, 4));
        if (playAtStart)
            Play(app, "play-from-start");
    };
    if (optionsAtStart)
        dialogs::ShowOptions();
    if (aboutAtStart)
        dialogs::ShowAbout(VT_VERSION);

#ifdef __EMSCRIPTEN__
    web::SetHooks({
        [](const std::string& path) { slint::invoke_from_event_loop([path] { OpenFile(app, path); }); },
        [] { return app.song.Path(); },
        [] {
            slint::invoke_from_event_loop([] {
                if (!app.midi)
                    return;
                if (!app.settings.midiInput.empty() && !app.midi->InputOpen())
                    app.midi->OpenInput(app.settings.midiInput);
                if (!app.settings.midiOutput.empty() && !app.midi->OutputOpen())
                    app.midi->OpenOutput(app.settings.midiOutput);
            });
        },
    });
    emscripten_set_main_loop_arg(FrameThunk, &app, 0, true);
#else
    while (app.running)
        Frame(app);
    app.song.Stop();
    vt::WaveOutAPI::PlaybackEnded = nullptr;
    vt::VTModule::PlaybackEvent = nullptr;
    {
        auto lock = vt::WaveOutAPI::LockAudio();
        vt::AY::RegisterEvent = nullptr;
    }
    app.plugins.reset();
    app.hwOut.reset();  // detaches from the player and mutes the device
    app.audio.Close();
    (*app.ui)->hide();
    app.ui.reset();
    app.text.Release();
    SDL_GL_DestroyContext(app.context);
    SDL_DestroyWindow(app.window);
    SDL_Quit();
#endif
    return 0;
}
