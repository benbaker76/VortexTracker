// Vortex Tracker: the window, the loop, and the wiring between Slint, the
// GL pattern editor, the audio device and libvt.
//
//     VortexTracker [module] [--screenshot file.png [--frames N]] [--play] [--options] [--about] [--tab 0|1|2] [--plugin name]

#include "EditorHost.h"
#include "platform/Priority.h"
#include "HotKeys.h"
#include "Dialogs.h"
#include "Settings.h"
#include "RichInfo.h"
#include "Song.h"
#include "audio/AudioDevice.h"
#include "editor/FileBrowser.h"
#include "editor/PatternView.h"
#include "export/Exporters.h"
#include "export/MidiExport.h"
#include "import/MidiImport.h"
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
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <atomic>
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
    // each chip's info (vtm.Info) as the Info tab shows it, redone when it changes
    struct InfoCache {
        std::string source;
        bool filled = false;
        slint::SharedString markup;
        slint::StyledText styled;
    };
    std::array<InfoCache, 3> infoCache{};
    std::shared_ptr<slint::VectorModel<ChipView>> chipModel;
    bool chipRowsStale = false;
    // the channel buttons of each chip's window (C# ChanButtons; _s the
    // states saved by the song Mute / Solo buttons)
    struct ChanButtons {
        int mute = 0, t = 0, n = 0, e = 0, solo = 0;  // 0 off, 1 on, 2 on by another's solo
    };
    std::array<std::array<ChanButtons, 3>, 3> chan{}, chanSaved{};
    // the position list's Shift selection anchor and the number being typed
    // into it (C# PositionsGrid.Selection, InputPNumber), per chip
    std::array<int, 3> posAnchor{-1, -1, -1};
    std::array<int, 3> inputPNumber{};
    // the open context menu's handler (an item's id)
    std::function<void(const std::string&)> menuHandler;
    bool running = true;
    bool dirty = true;          // the GL scene needs drawing again
    bool animatedText = false;  // a text effect that moves: draw every frame
    Uint64 start = 0;
    std::thread::id uiThread;
    // While a file loads, libvt's warnings are collected for the status bar
    // rather than shown as boxes that would stop the window from drawing.
    bool loading = false;
    // the Samples / Ornaments tabs' browsers, and the demo songs
    std::array<editor::FileBrowser, 2> browsers{editor::FileBrowser("vts"), editor::FileBrowser("vto")};
    std::vector<std::string> browserRoots[2];
    std::vector<std::string> demoSongs;
    // auto backups (C# BackupTimer / ChangeBackupVersion)
    uint64_t lastBackup = 0, lastBackupVersion = 0;
    int backupVersion = 1;
    bool exporting = false;  // a WAV export answers libvt through vt::Headless
    std::thread exportThread;  // the WAV export (desktop)
    std::atomic<bool> exportDone{false};
    // what ApplySettings last opened, so a live Options change reopens only what changed
    std::string appliedFace, appliedAudioDevice, appliedMidiIn, appliedMidiOut;
    std::array<int, 4> appliedAudioFormat{};  // rate, channels, bits, engine
    std::function<void()> afterFirstFrame;  // e.g. the file named on the command line
    std::vector<std::string> loadMessages;

    // --screenshot
    std::string screenshot;
    int screenshotFrames = 30;
    int frameCount = 0;
};

// Options' Window Theme: System (the desktop's light or dark, followed as
// it changes), Dark or Light. The Win global's colours (the widgets drawn
// here) and the style's palette (menu bar, default text) together.
bool WindowDark(const Settings& s)
{
    if (s.windowTheme == 1)
        return true;
    if (s.windowTheme == 2)
        return false;
    return SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK;
}

void ApplyWindowTheme(App& app)
{
    const bool dark = WindowDark(app.settings);
    auto c = [](uint32_t rgb) { return slint::Color::from_rgb_uint8((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF); };
    auto ca = [](uint32_t rgb, uint8_t a) {
        return slint::Color::from_argb_uint8(a, (rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
    };
    // light: Windows 10/11's (WinForms with visual styles); dark: Windows 11's dark mode
    struct Palette {
        uint32_t face, window, text, disabledText, button, buttonBorder, hover, hoverBorder, pressed, pressedBorder,
            fieldBorder, highlight, etchDark, etchLight, infoBack, infoText, glyph, line, itemHover, itemSelected,
            header, frame, disabledBorder, menuBack, menuBorder, menuHover, menuHoverBorder, track, trackBack, thumb,
            thumbHover, arrow, link, stripeA, stripeB, accent, accentPressed;
        uint8_t shadow, backdrop;
    };
    static const Palette light = {
        0xF0F0F0, 0xFFFFFF, 0x000000, 0xA0A0A0, 0xE1E1E1, 0xADADAD, 0xE5F1FB, 0x0078D7, 0xCCE4F7, 0x005499,
        0x7A7A7A, 0x0078D7, 0xD5DFE5, 0xFFFFFF, 0xFFFFE1, 0x000000, 0x333333, 0xD9D9D9, 0xE5F3FF, 0xCCE8FF,
        0xF0F0F0, 0x828790, 0xBCBCBC, 0xF2F2F2, 0xA0A0A0, 0x91C9F7, 0x6CB2EC, 0xC4C4C4, 0xE7EAEA, 0xCDCDCD,
        0xA6A6A6, 0x606060, 0x0046D5, 0xEBEBEB, 0xE0E0E0, 0x0078D7, 0x005499, 0x40, 0x28};
    static const Palette darkP = {
        0x202020, 0x2B2B2B, 0xF0F0F0, 0x7A7A7A, 0x2D2D2D, 0x4A4A4A, 0x343F4A, 0x4CC2FF, 0x2A4A66, 0x2A8BD4,
        0x6A6A6A, 0x0078D7, 0x3A3A3A, 0x2B2B2B, 0x2B2B2B, 0xE6E6E6, 0xD0D0D0, 0x3A3A3A, 0x2D3A46, 0x1F4E7A,
        0x2B2B2B, 0x5A5A5A, 0x444444, 0x2C2C2C, 0x454545, 0x3D4C5C, 0x4C6A88, 0x505050, 0x383838, 0x5A5A5A,
        0x7A7A7A, 0xA0A0A0, 0x6CB8FF, 0x262626, 0x2E2E2E, 0x4CC2FF, 0x2A8BD4, 0x80, 0x60};
    const Palette& p = dark ? darkP : light;
    const Win& w = (*app.ui)->global<Win>();
    w.set_face(c(p.face));
    w.set_window(c(p.window));
    w.set_text(c(p.text));
    w.set_disabled_text(c(p.disabledText));
    w.set_button(c(p.button));
    w.set_button_border(c(p.buttonBorder));
    w.set_hover(c(p.hover));
    w.set_hover_border(c(p.hoverBorder));
    w.set_pressed(c(p.pressed));
    w.set_pressed_border(c(p.pressedBorder));
    w.set_field_border(c(p.fieldBorder));
    w.set_highlight(c(p.highlight));
    w.set_etch_dark(c(p.etchDark));
    w.set_etch_light(c(p.etchLight));
    w.set_info_back(c(p.infoBack));
    w.set_info_text(c(p.infoText));
    w.set_glyph(c(p.glyph));
    w.set_line(c(p.line));
    w.set_item_hover(c(p.itemHover));
    w.set_item_selected(c(p.itemSelected));
    w.set_header(c(p.header));
    w.set_frame(c(p.frame));
    w.set_disabled_border(c(p.disabledBorder));
    w.set_menu_back(c(p.menuBack));
    w.set_menu_border(c(p.menuBorder));
    w.set_menu_hover(c(p.menuHover));
    w.set_menu_hover_border(c(p.menuHoverBorder));
    w.set_track(c(p.track));
    w.set_track_back(c(p.trackBack));
    w.set_thumb(c(p.thumb));
    w.set_thumb_hover(c(p.thumbHover));
    w.set_arrow(c(p.arrow));
    w.set_link(c(p.link));
    w.set_stripe_a(c(p.stripeA));
    w.set_stripe_b(c(p.stripeB));
    w.set_accent(c(p.accent));
    w.set_accent_pressed(c(p.accentPressed));
    w.set_shadow(ca(0x000000, p.shadow));
    w.set_backdrop(ca(0x000000, p.backdrop));
    w.set_dark(dark);
    (*app.ui)->set_dark(dark);
    // the sample / ornament strips (GL): light keeps the original's greys
    if (dark)
        app.editors.SetChrome(p.face, p.line, p.text, p.thumb, p.window, p.text);
    else
        app.editors.SetChrome(0xF0F0F0, 0xC0C0C0, 0x000000, 0xC1C1C1, 0xFFFFFF, 0x000000);
    app.dirty = true;
}

void Play(App& app, const std::string& how);

// The audio device in Options' format (device, rate, channels, bits; the
// engine decides which bits it can make), opened again when one changes.
// Playing stops first, as the C# allowed the change only when stopped.
bool OpenAudio(App& app)
{
    const Settings& s = app.settings;
#ifdef __EMSCRIPTEN__
    const int bits = 16;
#else
    const int bits = s.sampleBits;
#endif
    const std::array<int, 4> format{s.sampleRate, std::clamp(s.audioChannels, 1, 2), bits, s.engine};
    if (app.audio.IsOpen() && format == app.appliedAudioFormat && s.audioDevice == app.appliedAudioDevice)
        return true;
    if (app.song.Playing())
        Play(app, "stop");
    const int rendered = Song::SetOutputFormat(format[0], format[1], format[2]);
    app.appliedAudioFormat = format;
    app.appliedAudioDevice = s.audioDevice;
    return app.audio.Open(s.audioDevice, format[0], format[1], rendered,
                          [](uint8_t* samples, int frames) { Song::Render(samples, frames); });
}

// The editors' face: Options' font, its bold cut when Font Bold is on and
// the face has one (C# TrackFontBold).
std::string EditorFace(const Settings& s)
{
    if (s.fontBold && s.face.find("bold") == std::string::npos)
        for (const char* f : gfx::MsdfText::FaceNames())
            if (s.face + "bold" == f)
                return s.face + "bold";
    return s.face;
}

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
    // the theme by name (unknown: the list's first)
    const themes::ColorTheme& ct = app.settings.themeList.Get(app.settings.theme);
    editor::PatternTheme theme = themes::ToPatternTheme(ct);
    theme.drawSeparators = !app.settings.disableSeparators;
    app.editors.SetTheme(theme, themes::ToSamOrnTheme(ct));
    const uint32_t key = KeyFor(theme.ground);
    (*app.ui)->global<Theme>().set_key(
        slint::Color::from_rgb_uint8((key >> 16) & 0xFF, (key >> 8) & 0xFF, key & 0xFF));
    if (auto* adapter = app.platform->Adapter())
        adapter->SetKeyColor(key);
    auto rgb = [](uint32_t c) { return slint::Color::from_rgb_uint8((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF); };
    const Theme& t = (*app.ui)->global<Theme>();
    auto role = [&](themes::Role r) { return rgb(ct.c[static_cast<size_t>(r)]); };
    t.set_sam_orn_background(role(themes::SamOrnBackground));
    t.set_sam_orn_sel_background(role(themes::SamOrnSelBackground));
    t.set_sam_orn_text(role(themes::SamOrnText));
    t.set_sam_orn_sel_text(role(themes::SamOrnSelText));
    t.set_full_screen_background(role(themes::FullScreenBackground));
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
    // the user folder (Set as User Folder)
    const std::string& user = kind == 0 ? app.settings.samplesUserDir : app.settings.ornamentsUserDir;
    if (!user.empty() && std::filesystem::is_directory(user)) {
        roots.push_back(user);
        drives.push_back("User: " + std::filesystem::path(user).filename().string());
    }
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
    v.ch_mute = Ints({0, 0, 0});
    v.ch_solo = Ints({0, 0, 0});
    v.tone_off = Ints({0, 0, 0});
    v.noise_off = Ints({0, 0, 0});
    v.env_off = Ints({0, 0, 0});
    v.so_tone_shift = Bools({false, false});
    v.so_browser_visible = Bools({true, true});
    v.join_label = "-- - --";
    v.play_position = -1;
    v.pos_sel_from = v.pos_sel_to = -1;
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
    v.auto_env_a = pe.autoEnv0;
    v.auto_env_b = pe.autoEnv1;
    v.lowlight = pe.llTemplate[static_cast<size_t>(std::clamp(c, 0, 2))];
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
    v.position_size = std::clamp(app.settings.positionSize, 0, 5);
    v.hl_step = pe.hlStep;
    v.auto_hl = pe.autoHL;
    v.envelope_as_note = vt::Main::EnvelopeAsNote;
    v.use_last_note_params = pe.useLastNoteParams;
    v.move_between_patterns = vt::Main::MoveBetweenPatterns;
    // C# JoinTracks_Update: the other chips' numbers ("T2 - T3")
    {
        std::string others[2] = {"--", "--"};
        int k = 0;
        for (int o = 0; o < app.song.ChipCount() && k < 2; o++)
            if (o != c)
                others[k++] = "T" + std::to_string(o + 1);
        v.join_label = slint::SharedString(others[0] + " - " + others[1]);
    }
    v.join_enabled = app.song.ChipCount() < 3 && !app.exporting;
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
    App::InfoCache& ic = app.infoCache[static_cast<size_t>(std::clamp(c, 0, 2))];
    const std::string& info = m ? m->Info : std::string();
    if (!ic.filled || ic.source != info) {
        const richinfo::Runs runs = richinfo::FromInfo(info);
        ic.source = info;
        ic.filled = true;
        ic.markup = slint::SharedString(richinfo::ToMarkup(runs));
        // the Markdown is all escaped, so it parses; plain text if it doesn't
        if (auto styled = slint::StyledText::from_markdown(richinfo::ToMarkdown(runs)))
            ic.styled = *styled;
        else
            ic.styled = slint::StyledText::from_plain_text(richinfo::ToText(runs));
    }
    v.info = ic.markup;
    v.info_styled = ic.styled;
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

// ---- the channel buttons (C# ChildForm channel handlers) ----------------------
// Mute / T / N / E / Solo for each channel of each chip; a solo mutes (state
// 2) every other channel of every chip. The player hears them through the
// modules' ChannelStates; the pattern view greys muted channels.

int ChipsShown(const App& app) { return std::max(1, std::min(3, app.song.ChipCount())); }

bool CheckMute(const App& app)
{
    for (int c = 0; c < ChipsShown(app); c++)
        for (const auto& b : app.chan[static_cast<size_t>(c)])
            if (b.mute == 1 || b.t == 1 || b.n == 1 || b.e == 1)
                return true;
    return false;
}

bool CheckSolo(const App& app)
{
    for (int c = 0; c < ChipsShown(app); c++)
        for (const auto& b : app.chan[static_cast<size_t>(c)])
            if (b.solo != 0)
                return true;
    return false;
}

void ApplySolo(App& app)
{
    const bool solo = CheckSolo(app);
    for (int c = 0; c < ChipsShown(app); c++)
        for (auto& b : app.chan[static_cast<size_t>(c)]) {
            if (solo) {
                if (b.mute == 0 && b.solo == 0)
                    b.mute = b.t = b.n = b.e = 2;
            } else {
                for (int* v : {&b.mute, &b.t, &b.n, &b.e})
                    if (*v == 2)
                        *v = 0;
            }
        }
}

// C# UpdateChannelsState / ApplyChannelsButtons, for every chip.
void ApplyChannels(App& app)
{
    const bool mute = CheckMute(app), solo = CheckSolo(app);
    for (int c = 0; c < 3; c++) {
        const size_t ci = static_cast<size_t>(c);
        vt::VTM* m = app.song.Module(c);
        ChipView& v = app.chipViews[ci];
        std::vector<int> ms, ss, ts, ns, es;
        for (int i = 0; i < 3; i++) {
            const auto& b = app.chan[ci][static_cast<size_t>(i)];
            if (m) {
                m->ChannelStates[static_cast<size_t>(i)].GlobalTone = b.t == 0;
                m->ChannelStates[static_cast<size_t>(i)].GlobalNoise = b.n == 0;
                m->ChannelStates[static_cast<size_t>(i)].GlobalEnvelope = b.e == 0;
            }
            app.editors.Patterns().muted[ci][static_cast<size_t>(i)] = b.mute != 0;
            ms.push_back(b.mute);
            ss.push_back(b.solo);
            ts.push_back(b.t);
            ns.push_back(b.n);
            es.push_back(b.e);
        }
        v.ch_mute = std::make_shared<slint::VectorModel<int>>(ms);
        v.ch_solo = std::make_shared<slint::VectorModel<int>>(ss);
        v.tone_off = std::make_shared<slint::VectorModel<int>>(ts);
        v.noise_off = std::make_shared<slint::VectorModel<int>>(ns);
        v.env_off = std::make_shared<slint::VectorModel<int>>(es);
        v.mute = mute;
        v.solo = solo;
        PushChip(app, c);
    }
}

// what: 0 mute, 1 solo, 2 tone, 3 noise, 4 envelope
void ChannelToggle(App& app, int chip, int ch, int what)
{
    if (chip < 0 || chip >= 3 || ch < 0 || ch >= 3)
        return;
    auto& b = app.chan[static_cast<size_t>(chip)][static_cast<size_t>(ch)];
    switch (what) {
    case 0:  // C# MuteOn_Click
        b.mute = b.mute == 0 ? 1 : 0;
        b.t = b.n = b.e = b.mute;
        b.solo = 0;
        if (b.mute == 0 && CheckSolo(app))
            b.solo = 1;
        break;
    case 1:  // C# SoloOn_Click
        b.solo = b.solo == 0 ? 1 : 0;
        b.mute = b.t = b.n = b.e = 0;
        break;
    default: {  // C# TNEOn_Click
        int& v = what == 2 ? b.t : what == 3 ? b.n : b.e;
        v = v == 0 ? 1 : 0;
        b.mute = b.t != 0 && b.n != 0 && b.e != 0 ? b.t : 0;
        if (b.mute != 0)
            b.solo = 0;
        else if (CheckSolo(app) && v == 0)
            b.solo = 1;
        break;
    }
    }
    ApplySolo(app);
    ApplyChannels(app);
}

// C# AllMute_Click / AllSolo_Click: the song buttons clear every chip's
// mutes (solos), or bring back what they cleared.
void AllMuteSolo(App& app, bool solo)
{
    const bool on = solo ? CheckSolo(app) : CheckMute(app);
    for (int c = 0; c < ChipsShown(app); c++)
        for (int i = 0; i < 3; i++) {
            auto& b = app.chan[static_cast<size_t>(c)][static_cast<size_t>(i)];
            auto& s = app.chanSaved[static_cast<size_t>(c)][static_cast<size_t>(i)];
            if (solo) {
                if (on) {
                    s.solo = b.solo;
                    b.solo = 0;
                } else {
                    b.solo = s.solo;
                }
            } else if (on) {
                s.mute = b.mute;
                s.t = b.t;
                s.n = b.n;
                s.e = b.e;
                b.mute = b.t = b.n = b.e = 0;
            } else {
                b.mute = s.mute;
                b.t = s.t;
                b.n = s.n;
                b.e = s.e;
            }
        }
    ApplySolo(app);
    ApplyChannels(app);
}

// C# TracksKeyDown_DoMuteDismuteChannels: Caps Lock / Numpad * solos the
// channel under the cursor, or ends every solo.
void SoloChannelKey(App& app, int chip, int ch)
{
    if (CheckSolo(app)) {
        for (auto& chipButtons : app.chan)
            for (auto& b : chipButtons)
                b.solo = 0;
    } else if (chip >= 0 && chip < 3 && ch >= 0 && ch < 3) {
        app.chan[static_cast<size_t>(chip)][static_cast<size_t>(ch)].solo = 1;
    }
    ApplySolo(app);
    ApplyChannels(app);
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
    app.chan = {};
    app.chanSaved = {};
    ApplyChannels(app);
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
    // loading, New and the like stop the player: the Play button, the
    // following cursor and the plugins hear of it
    if ((*app.ui)->get_playing() && !app.song.Playing()) {
        ui.set_playing(false);
        app.editors.StopFollowing();
        if (app.plugins)
            app.plugins->Post(VT_EVENT_PLAY_STOPPED);
    }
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
void ShowMessage(App& app, const std::string& text)
{
#ifdef __EMSCRIPTEN__
    (void)app;
    web::Message(text);
#else
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Vortex Tracker", text.c_str(), app.window);
#endif
}

bool AskYesNo(App& app, const std::string& text)
{
    const SDL_MessageBoxButtonData b[] = {
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Yes"},
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "No"},
    };
    const SDL_MessageBoxData data{SDL_MESSAGEBOX_INFORMATION, app.window, "Vortex Tracker", text.c_str(), 2, b, nullptr};
    int pressed = 0;
    if (!SDL_ShowMessageBox(&data, &pressed))
        return false;
    return pressed == 1;
}

bool ConfirmDiscard(App& app)
{
    if (!app.modified)
        return true;
#ifdef __EMSCRIPTEN__
    // (the page itself asks before it is closed: web::SetModified)
    return web::Confirm("The song has changes that aren't saved. Discard them?");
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

bool IsMidiFile(const std::string& path)
{
    const std::string ext = Extension(path);
    return ext == ".mid" || ext == ".midi" || ext == ".kar" || ext == ".rmi";
}

// File > Import MIDI (and a MIDI file opened): the import dialog, then the
// song it makes, untitled.
void ImportMidi(App& app, const std::string& path)
{
    auto file = std::make_shared<midi::File>();
    std::string error;
    if (!midi::Load(path, *file, error)) {
        SetStatus(app, "Could not import " + path + ": " + error);
        return;
    }
    if (midiimport::Analyse(*file).channels.empty()) {
        SetStatus(app, "Could not import " + path + ": it plays no notes.");
        return;
    }
    const std::string name = std::filesystem::path(path).filename().string();
    dialogs::ShowMidiImport(
        name, [file](int drumChannel) { return midiimport::Analyse(*file, drumChannel); },
        [&app, file, path, name](const midiimport::Options& chosen) {
        midiimport::Options o = chosen;
        o.title = std::filesystem::path(path).stem().string();
        midiimport::Library library;
        std::string err;
        const std::string ini = o.instruments == 1 ? "/MidiImportGM.ini" : o.instruments == 2 ? "/MidiImportAY.ini" : "/MidiImport.ini";
        if (!library.Load(DataDir() + ini, DataDir() + "/Samples", err)) {
            SetStatus(app, "Could not import " + name + ": " + err);
            return;
        }
        midiimport::Result r;
        if (!midiimport::Convert(*file, o, library, r, err)) {
            SetStatus(app, "Could not import " + name + ": " + err);
            return;
        }
        if (!ConfirmDiscard(app))
            return;
        const int positions = r.modules[0]->Positions.Length;
        const int chips = static_cast<int>(r.modules.size());
        const double bpm = vt::VTM().IntFreq / 1000.0 * 60.0 / (r.speed * r.rowsPerBeat);
        app.song.Replace(std::move(r.modules));
        SongChanged(app);
        app.modified = true;
        app.settings.AddRecent(path);
        app.settings.Save();
        UpdateRecent(app);
        std::string status = "Imported " + name + ": " + std::to_string(chips) + (chips > 1 ? " chips, " : " chip, ") +
                             std::to_string(positions) + " positions, " + std::to_string(r.rowsPerBeat) +
                             " rows a beat, patterns of " + std::to_string(r.patternLength) + ", speed " + std::to_string(r.speed) + " (" +
                             std::to_string(static_cast<int>(std::lround(bpm))) + " BPM)";
        if (r.droppedNotes)
            status += "; " + std::to_string(r.droppedNotes) + " notes left out (more at once than channels)";
        for (const std::string& w : r.warnings)
            status += "; " + w;
        SetStatus(app, status);
    });
}

void OpenFile(App& app, const std::string& path)
{
    if (IsMidiFile(path))
        return ImportMidi(app, path);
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
enum class Output { Song = 0, Wav, Ym, Psg, ZxTap, ZxAy, ZxHobeta, Sndh, Zx, Midi };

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
    case Output::Midi: return ".mid";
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
#ifndef __EMSCRIPTEN__
        // on a thread of its own, so the progress window (WaveAyumi's
        // ProgressBar events) is drawn; libvt's events reach the UI through
        // the queue, answered by vt::Headless while app.exporting
        if (app.exportThread.joinable())
            app.exportThread.join();
        const exporters::WavOptions options = g_wavOptions;
        app.exportDone = false;
        app.exportThread = std::thread([&app, chips, options, path] {
            std::string err;
            const bool done = exporters::ExportWav(chips, options, path, err);
            app.exportDone = true;
            slint::invoke_from_event_loop([&app, done, err, path] {
                if (app.exportThread.joinable())
                    app.exportThread.join();
                app.exporting = false;
                (*app.ui)->set_playing(false);
                SetStatus(app, done ? "Exported " + path : "Export failed: " + err);
            });
        });
        return;
#else
        ok = exporters::ExportWav(chips, g_wavOptions, path, error);
        break;
#endif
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
    case Output::Midi: ok = exporters::ExportMidi(chips, exporters::MidiOptions{}, path, error); break;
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

// ---- file dialogs for the Load / Save buttons ----------------------------------
// filters: {description, "ext;ext"}; `done` runs on the UI thread with the
// chosen path. On the web a load picks a browser file (copied into the
// persistent folder); a save writes into it and downloads the file.
struct FileFilter {
    std::string name, pattern;
};

#ifndef __EMSCRIPTEN__
struct PendingDialog {
    std::vector<FileFilter> filters;
    std::vector<SDL_DialogFileFilter> sdl;
    std::function<void(const std::string&)> done;
};

void SDLCALL PendingDialogDone(void* user, const char* const* files, int)
{
    std::unique_ptr<PendingDialog> d(static_cast<PendingDialog*>(user));
    if (!files || !files[0])
        return;
    std::string path = files[0];
    auto done = std::move(d->done);
    slint::invoke_from_event_loop([done, path] { done(path); });
}

PendingDialog* MakeDialog(const std::vector<FileFilter>& filters, std::function<void(const std::string&)> done)
{
    auto* d = new PendingDialog{filters, {}, std::move(done)};
    for (const FileFilter& f : d->filters)
        d->sdl.push_back({f.name.c_str(), f.pattern.c_str()});
    return d;
}
#endif

void PickOpen(App& app, const std::vector<FileFilter>& filters, std::function<void(const std::string&)> done)
{
#ifdef __EMSCRIPTEN__
    std::string accept;
    for (const FileFilter& f : filters) {
        std::stringstream ss(f.pattern);
        std::string ext;
        while (std::getline(ss, ext, ';'))
            if (ext != "*")
                accept += (accept.empty() ? "." : ",.") + ext;
    }
    web::PickFile(accept, [&app, done](const std::string& path) {
        slint::invoke_from_event_loop([done, path] { done(path); });
        app.dirty = true;
    });
#else
    PendingDialog* d = MakeDialog(filters, std::move(done));
    const std::string start = app.settings.lastFolder;
    SDL_ShowOpenFileDialog(&PendingDialogDone, d, app.window, d->sdl.data(), static_cast<int>(d->sdl.size()),
                           start.empty() ? nullptr : start.c_str(), false);
#endif
}

// `write` makes the file at the path it is given; false and a message on failure.
void PickSave(App& app, const std::vector<FileFilter>& filters, const std::string& fileName,
              std::function<bool(const std::string&, std::string&)> write)
{
    auto finish = [&app, write](const std::string& path) {
        std::string error;
        if (!write(path, error)) {
            SetStatus(app, error.empty() ? "Can't write " + path : error);
            return false;
        }
        SetStatus(app, "Saved " + std::filesystem::path(path).filename().string());
        return true;
    };
#ifdef __EMSCRIPTEN__
    std::error_code ec;
    const std::string dir = std::string(web::DataDir()) + "/Files";
    std::filesystem::create_directories(dir, ec);
    const std::string path = dir + "/" + fileName;
    if (finish(path)) {
        web::SyncFS();
        web::Download(path);
    }
#else
    PendingDialog* d = MakeDialog(filters, [finish](const std::string& path) { finish(path); });
    std::string start = app.settings.lastFolder.empty() ? fileName
                                                         : (std::filesystem::path(app.settings.lastFolder) / fileName).string();
    SDL_ShowSaveFileDialog(&PendingDialogDone, d, app.window, d->sdl.data(), static_cast<int>(d->sdl.size()),
                           start.c_str());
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

// The YmPlayer plugin streams registers to the board over serial too: with
// the hardware output on as well, the board switches between the two inputs
// (its firmware follows whichever spoke last) and the music breaks up.
bool HardwareClash(const App& app)
{
    if (!app.plugins || app.settings.hardwareMode == 0)
        return false;
    for (const std::string& n : app.plugins->EnabledNames())
        if (n == "YmPlayer")
            return true;
    return false;
}

const char* const HardwareClashText =
    "The YmPlayer plugin and Options > Hardware both drive the YM2149 board: it switches between them. "
    "Turn one off (Plugins, or Options > Hardware).";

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
    if (HardwareClash(app))
        SetStatus(app, HardwareClashText);
}

// The interface's settings: at start-up and with every other change.
void ApplyInterfaceSettings(App& app)
{
    (*app.ui)->set_bar_file(app.settings.toolBars[0]);
    (*app.ui)->set_bar_play(app.settings.toolBars[1]);
    (*app.ui)->set_bar_tools(app.settings.toolBars[2]);
    ApplyWindowTheme(app);
    platform::ApplyPriority(app.settings.priority);
    if (app.chipModel)
        RefreshChips(app);  // Position Size
    app.editors.Patterns().ctrlClickOpens = !app.settings.disableCtrlClick;
}

// The settings put to work: after a live change in Options, its Cancel, or OK.
// Options' Visualizations: the pattern bars and the editors' text effects.
void ApplyVisualizations(App& app)
{
    const Settings& s = app.settings;
    editor::PatternView::BarsOptions bars;
    bars.spectrum = s.barsSpectrum;
    bars.vu = s.barsVu;
    bars.opacity = std::clamp(s.barsOpacity, 10, 100) / 100.0f;
    bars.fullHeight = s.barsHeight == 1;
    bars.themeColour = s.barsColours == 1;
    app.editors.SetBars(bars);

    gfx::MsdfText::TextFx fx;
    fx.effect = std::clamp(s.textEffect, 0, 2);
    fx.glowStrength = std::clamp(s.textGlow, 0, 100) / 100.0f;
    fx.glowWidth = std::clamp(s.textGlowWidth, 10, 50) / 100.0f;
    fx.glowHard = s.textGlowStroke ? 1.0f : 0.0f;
    fx.rainbowRate = std::clamp(s.rainbowSpeed, 1, 50) / 100.0f;
    app.text.SetEffects(fx);
    // the rainbow moves; the breathing glow moves when there is a glow
    app.animatedText = fx.effect == 1 || (fx.effect == 2 && fx.glowStrength > 0);
    app.dirty = true;
}

// The Loop and Loop All buttons to the player. This app has one song open, so
// Loop All loops it, as the original did with one window (MDIChildCount 1).
void ApplyLoopMode(App& app)
{
    auto lock = vt::WaveOutAPI::LockAudio();
    vt::AY::LoopAllowed = (*app.ui)->get_looping();
    vt::Main::LoopAllAllowed = (*app.ui)->get_looping_all();
    vt::AY::PlayingModuleCount = 1;
}

void ApplySettings(App& app)
{
    ApplyInterfaceSettings(app);
    ApplyVisualizations(app);
    Settings& s = app.settings;
    s.ApplyToEngine();
    ApplyTheme(app);
    app.followPlay = s.followPlay;
    const std::string face = EditorFace(s);
    if (face != app.appliedFace && app.text.Init(face.c_str()))
        app.appliedFace = face;
    OpenAudio(app);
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
    auto filters = [](const dialogs::DialogHost::Filters& f) {
        std::vector<FileFilter> out;
        for (const auto& [name, pattern] : f)
            out.push_back({name, pattern});
        return out;
    };
    h.keyText = [](const std::string& text, bool control, bool shift, bool alt) {
        slint::private_api::KeyEvent e{};
        e.text = slint::SharedString(text);
        e.modifiers.control = control;
        e.modifiers.shift = shift;
        e.modifiers.alt = alt;
        return hotkeys::ToText(ToEditorKey(e));
    };
    h.pickOpen = [&app, filters](const dialogs::DialogHost::Filters& f, std::function<void(const std::string&)> done) {
        PickOpen(app, filters(f), std::move(done));
    };
    h.pickSave = [&app, filters](const dialogs::DialogHost::Filters& f, const std::string& name,
                                 std::function<bool(const std::string&, std::string&)> write) {
        PickSave(app, filters(f), name, std::move(write));
    };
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

// A plugin's colour or style (vt_plugin.h): "hi" 1, "mark" 2, "#RRGGBB" 3
// (with the colour), anything else 0.
int PluginStyle(const std::string& s, slint::Color& color)
{
    if (s == "hi")
        return 1;
    if (s == "mark")
        return 2;
    if (s.size() == 7 && s[0] == '#') {
        char* end = nullptr;
        const unsigned long rgb = std::strtoul(s.c_str() + 1, &end, 16);
        if (end && *end == '\0') {
            color = slint::Color::from_rgb_uint8((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
            return 3;
        }
    }
    return 0;
}

PluginParam ToSlint(const plugins::UiParam& p)
{
    PluginParam s{};  // Slint's structs have no initialisers: every field set
    s.kind = p.kind;
    s.label = slint::SharedString(p.label);
    s.enabled = p.enabled;
    s.side = p.side;
    s.separator = p.separator;
    s.minimum = static_cast<float>(p.min);
    s.maximum = static_cast<float>(p.max);
    s.step = static_cast<float>(p.step);
    s.value = static_cast<float>(p.value);
    s.text = slint::SharedString(p.text);
    auto opts = std::make_shared<slint::VectorModel<slint::SharedString>>();
    for (const auto& o : p.options)
        opts->push_back(slint::SharedString(o));
    s.options = opts;
    // a keyboard's marks ("<key> <colour>", "held <colour>"), a grid's cells
    // ("<text>\t<style>"), a label's swatch
    auto marks = std::make_shared<slint::VectorModel<PluginMark>>();
    auto cells = std::make_shared<slint::VectorModel<PluginCell>>();
    s.held = slint::Color::from_rgb_uint8(0x00, 0xFF, 0x00);
    if (p.kind == VT_PARAM_KEYBOARD) {
        for (const auto& o : p.options) {
            const size_t sp = o.find(' ');
            if (sp == std::string::npos)
                continue;
            slint::Color c;
            if (PluginStyle(o.substr(sp + 1), c) != 3)
                continue;
            if (o.compare(0, sp, "held") == 0)
                s.held = c;
            else
                marks->push_back(PluginMark{std::atoi(o.c_str()), c});
        }
    } else if (p.kind == VT_PARAM_GRID) {
        for (const auto& o : p.options) {
            const size_t tab = o.find('\t');
            slint::Color c;
            const int style = tab == std::string::npos ? 0 : PluginStyle(o.substr(tab + 1), c);
            cells->push_back(PluginCell{slint::SharedString(o.substr(0, tab)), style, c});
        }
    } else if (p.kind == VT_PARAM_LABEL && !p.options.empty()) {
        slint::Color c;
        s.swatch_style = PluginStyle(p.options.front(), c);
        s.swatch = c;
    }
    s.marks = marks;
    s.cells = cells;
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
    bool tools = false;
    float wide = 0;
    for (const auto& p : ui.params) {
        tools = tools || p.kind == VT_PARAM_TOOL;
        if (p.kind == VT_PARAM_KEYBOARD) {
            const int octaves = std::max(1, (static_cast<int>(p.max - p.min) + 12) / 12);
            wide = std::max(wide, octaves * 7 * 16.0f);
        }
    }
    w.set_plugin_has_tools(tools);
    w.set_plugin_wide_width(wide);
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

// C# Load/Save Sample / Ornament buttons (and the plugins' "ornament-load" etc.)
void LoadSamOrn(App& app, int chip, bool orn)
{
    app.editors.SetCurrentChip(chip);
    PickOpen(app,
             {{orn ? "Ornament Files" : "Sample Files", orn ? "vto" : "vts"}, {"Text Files", "txt"}, {"All Files", "*"}},
             [&app, chip, orn](const std::string& path) {
                 app.editors.SetCurrentChip(chip);
                 std::string error;
                 if (!app.editors.LoadFile(orn, path, error))
                     SetStatus(app, error);
                 FieldsChanged(app);
                 if (app.pluginPanel >= 0)
                     RefreshPluginPanel(app);  // a plugin showing it (OrGen)
             });
}

void SaveSamOrn(App& app, int chip, bool orn)
{
    app.editors.SetCurrentChip(chip);
    const int n = orn ? app.editors.Ornaments(chip).OrnamentIndex() : app.editors.Samples(chip).SampleIndex();
    PickSave(app,
             {{orn ? "Ornament Files" : "Sample Files", orn ? "vto" : "vts"}, {"Text Files", "txt"}, {"All Files", "*"}},
             (orn ? "Ornament " : "Sample ") + std::to_string(n) + (orn ? ".vto" : ".vts"),
             [&app, chip, orn, n](const std::string& path, std::string& error) {
                 const vt::VTM* m = app.song.Module(chip);
                 std::ofstream out(path, std::ios::binary | std::ios::trunc);
                 if (!m || !out) {
                     error = "Can't write " + path;
                     return false;
                 }
                 out << (orn ? "[Ornament]\r\n" : "[Sample]\r\n");
                 if (orn)
                     vt::VTM::SaveOrnament(out, *m, n);
                 else
                     vt::VTM::SaveSample(out, *m, n);
                 // into the shown browser folder: list it again
                 for (int k = 0; k < 2; k++)
                     if (std::filesystem::path(path).parent_path() ==
                         std::filesystem::path(app.browsers[static_cast<size_t>(k)].currentDir)) {
                         app.browsers[static_cast<size_t>(k)].InitDir();
                         RefreshBrowser(app, k);
                     }
                 return static_cast<bool>(out);
             });
}

plugins::PluginHostServices PluginServices(App& app)
{
    plugins::PluginHostServices s;
    s.previewSample = [&app](const vt::Sample& smp, int note) { app.editors.PreviewSample(smp, note); };
    s.previewOrnament = [&app](const vt::Ornament& o, int note, int sample) {
        app.editors.PreviewOrnament(o, note, sample);
    };
    s.previewNote = [&app](int note, int sample, int ornament) { app.editors.PreviewNote(note, sample, ornament); };
    s.previewStop = [&app] { app.editors.PreviewStop(); };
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
    s.getSetting = [&app](const std::string& plugin, const std::string& key, std::string& value) {
        const auto p = app.settings.pluginSettings.find(plugin);
        if (p == app.settings.pluginSettings.end())
            return false;
        const auto k = p->second.find(key);
        if (k == p->second.end())
            return false;
        value = k->second;
        return true;
    };
    s.setSetting = [&app](const std::string& plugin, const std::string& key, const char* value) {
        auto& section = app.settings.pluginSettings[plugin];
        if (value)
            section[key] = value;
        else
            section.erase(key);
        app.settings.Save();
    };
    s.command = [&app](const std::string& name, int chip) {
        if (chip < 0 || chip >= app.song.ChipCount())
            chip = app.editors.CurrentChip();
        if (name == "ornament-load" || name == "sample-load")
            LoadSamOrn(app, chip, name[0] == 'o');
        else if (name == "ornament-save" || name == "sample-save")
            SaveSamOrn(app, chip, name[0] == 'o');
        else
            return false;
        return true;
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
        static const std::pair<const char*, int> transposes[] = {
            {"transpose+1", 1},   {"transpose-1", -1},   {"transpose+3", 3},  {"transpose-3", -3},
            {"transpose+5", 5},   {"transpose-5", -5},   {"transpose+12", 12}, {"transpose-12", -12}};
        editor::EditorRequests r;
        if (what == "undo") r = pe.Undo();
        else if (what == "redo") r = pe.Redo();
        else if (what == "cut") r = pe.Cut();
        else if (what == "copy") r = pe.Copy();
        else if (what == "paste") r = pe.Paste();
        else if (what == "merge") r = pe.Paste(true);
        else if (what == "copy-openmpt") r = pe.CopyToModPlug();
        else if (what == "copy-renoise") r = pe.CopyToRenoise();
        else if (what == "copy-famitracker") r = pe.CopyToFamiTracker();
        else if (what == "expand-pattern") r = pe.ExpandPattern();
        else if (what == "shrink-pattern") r = pe.CompressPattern();
        else if (what == "split-pattern") r = pe.SplitPattern();
        else if (what == "pack-pattern") r = pe.PackPattern();
        else if (what == "swap-channels-left") r = pe.SwapChannels(false);
        else if (what == "swap-channels-right") r = pe.SwapChannels(true);
        for (const auto& [name, n] : transposes)
            if (what == name)
                r = pe.TransposeSelection(n);
        ed.Handle(r);
        break;
    }
    case EditorHost::Tab::Samples: {
        editor::SampleEditor& se = ed.Samples();
        if (what == "undo") ed.Handle(se.Undo());
        else if (what == "redo") ed.Handle(se.Redo());
        else if (what == "cut") ed.Handle(se.Cut());
        else if (what == "copy") ed.Handle(se.Copy());
        else if (what == "paste") ed.Handle(se.Paste());
        break;
    }
    case EditorHost::Tab::Ornaments: {
        editor::OrnamentEditor& oe = ed.Ornaments();
        if (what == "undo") ed.Handle(oe.Undo());
        else if (what == "redo") ed.Handle(oe.Redo());
        else if (what == "cut") ed.Handle(oe.Cut());
        else if (what == "copy") ed.Handle(oe.Copy());
        else if (what == "paste") ed.Handle(oe.Paste());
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
    if (app.exporting)
        return;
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
    if (how != "stop" && app.song.Playing() && HardwareClash(app))
        SetStatus(app, HardwareClashText);
    (*app.ui)->set_playing(app.song.Playing());
    app.dirty = true;
}

// C# Samples.DoHint: the sample editor's column `x`.
std::string SampleHint(int x)
{
    std::string s;
    switch (x) {
    case 0: s = "Tone Mask:\n[T] - On\n[.] - Off\n\nMouse Click to Toggle."; break;
    case 1: s = "Noise Mask:\n\n[N] - On\n[.] - Off\n\nMouse Click to Toggle."; break;
    case 2: s = "Envelope Mask:\n\n[E] - On\n[.] - Off\n\nMouse Click to Toggle."; break;
    case 4: s = "+/- Tone Shift Sign.\n\n[-] - Frequency Up\n[+] - Frequency Down"; break;
    case 5:
    case 6:
    case 7: s = "Tone Shift Value 000-FFF."; break;
    case 8: s = "Tone Shift Accumulation:\n\n[^] - On\n[.] - Off\n\nMouse Click to Toggle."; break;
    case 10: s = "Noise Frequency Shift Sign (Envelope On/Off). \n\n[+] - Frequency Up\n[-] - Frequency Down"; break;
    case 11:
    case 12: s = "Noise Frequency Shift Value (Envelope Frequency)."; break;
    case 14:
    case 15: s = "Absolute Noise Frequency Value (Envelope Frequency)."; break;
    case 17: s = "Noise Shift Accumulation:\n\n[^] - On\n[.] - Off"; break;
    case 19: s = "Volume: 0-F"; break;
    case 20: s = "Volume Shift:\n\n[^] - Volume Up\n[v] - Volume Down\n[.] - No Volume Shift"; break;
    default: return "";
    }
    return s + "\n\nSelect Lines: Shift + Up/Down\nSelect Lines: Shift + Drag Mouse\n"
               "Select Columns: Ctrl + Drag Mouse\n\nChange Loop and Length: Drag Right Mouse Button\n"
               "CTRL+C, CTRL+V - to Copy/Paste";
}

// C# Ornaments.DoHint: on a column's first character.
std::string OrnamentHint(int x)
{
    if (x != 0 && x != 9 && x != 18 && x != 27)
        return "";
    return "Half Shift Tone.\n\nRight Mouse Button for -/+\nShift + Cursor Up/Down - Select Lines\n"
           "Shift + Drag Mouse - Select Lines\n\nCTRL+C, CTRL+V - To Copy/Paste\n"
           "Drag Right Mouse Button for Length & Loop";
}

// C# Tracks / Samples / Ornaments DoHint: what the field under the caret
// takes, in the status bar and (unless Options' Disable Hints) as the
// editor's tooltip.
void ShowEditorHint(App& app, EditorHost::View view)
{
    std::string hint;
    GlView glView = GlView::Pattern;
    switch (view) {
    case EditorHost::View::Pattern: hint = app.editors.Patterns().Hint(); break;
    case EditorHost::View::SampleEditor:
        hint = SampleHint(app.editors.Samples().cursorX);
        glView = GlView::SampleEditor;
        break;
    case EditorHost::View::OrnamentEditor:
        hint = OrnamentHint(app.editors.Ornaments().cursorX);
        glView = GlView::OrnamentEditor;
        break;
    default: return;
    }
    std::string line = hint;
    std::replace(line.begin(), line.end(), '\n', ' ');
    if (!hint.empty())
        SetStatus(app, line);
    const GlInput& g = (*app.ui)->global<GlInput>();
    g.set_hint_view(glView);
    g.set_hint(slint::SharedString(app.settings.disableHints ? "" : hint));
}

// ---- context menus (the original's ContextMenuStrips) ----------------------------
struct MenuItem {
    std::string id, text, shortcut;
    bool enabled = true, checked = false, separator = false, submenu = false;
};
MenuItem Item(std::string id, std::string text, std::string shortcut = "", bool enabled = true)
{
    return {std::move(id), std::move(text), std::move(shortcut), enabled};
}
MenuItem Separator()
{
    MenuItem m;
    m.separator = true;
    return m;
}
MenuItem Submenu(std::string text)
{
    MenuItem m;
    m.text = std::move(text);
    m.submenu = true;
    return m;
}

// x, y: logical window pixels.
void ShowMenu(App& app, float x, float y, const std::vector<MenuItem>& items, const std::vector<MenuItem>& sub,
              std::function<void(const std::string&)> handler)
{
    auto model = [](const std::vector<MenuItem>& v) {
        std::vector<MenuEntry> out;
        for (const MenuItem& m : v)
            out.push_back({slint::SharedString(m.id), slint::SharedString(m.text), slint::SharedString(m.shortcut),
                           m.enabled, m.checked, m.separator, m.submenu});
        return std::make_shared<slint::VectorModel<MenuEntry>>(out);
    };
    // the check column, the text, a gap and the shortcut, at ~7 px a character
    auto width = [](const std::vector<MenuItem>& v) {
        size_t text = 0, keys = 0;
        for (const MenuItem& m : v) {
            text = std::max(text, m.text.size());
            keys = std::max(keys, m.submenu ? size_t{1} : m.shortcut.size());
        }
        return std::max(120.0f, 6.0f + 28.0f + 7.0f * static_cast<float>(text) + 28.0f + 7.0f * static_cast<float>(keys) + 14.0f);
    };
    const ContextMenu& cm = (*app.ui)->global<ContextMenu>();
    cm.set_width(width(items));
    cm.set_sub_width(width(sub));
    cm.set_items(model(items));
    cm.set_sub_items(model(sub));
    cm.set_x(x);
    cm.set_y(y);
    app.menuHandler = std::move(handler);
    cm.set_visible(true);
    app.dirty = true;
}

void Action(App& app, const std::string& a);
// C# JoinTracks_Execute: another module (picked from a file here: the
// original listed its other open windows) joins as the next chip.
void JoinChip(App& app)
{
    if (app.song.ChipCount() >= 3)
        return;
    PickOpen(app, {{"Modules", "vt2;pt3;pt2;pt1;stc;stp;sqt;asc;psc;psm;fls;ftc;gtr;fxm;ay;txt"}, {"All files", "*"}},
             [&app](const std::string& path) {
                 Song other;
                 std::string error;
                 if (!other.Load(path, error)) {
                     SetStatus(app, error);
                     return;
                 }
                 int added = 0;
                 for (auto& m : other.TakeModules())
                     if (app.song.AddChip(std::move(m)))
                         added++;
                 if (!added)
                     return;
                 const std::string keep = app.song.Path();
                 SongChanged(app);
                 app.song.SetPath(keep);
                 app.modified = true;
                 SetStatus(app, "Joined " + std::filesystem::path(path).filename().string() + " (" +
                                    std::to_string(app.song.ChipCount()) + " chips)");
             });
}

// C# LoadPattern: a .vtp's [Pattern] section into the shown pattern of `chip`.
void LoadPatternFile(App& app, int chip, const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    std::vector<std::string> lines;
    for (std::string l; std::getline(in, l);) {
        if (!l.empty() && l.back() == '\r')
            l.pop_back();
        lines.push_back(l);
    }
    auto equalsNoCase = [](const std::string& a, const char* b) {
        return a.size() == std::strlen(b) &&
               std::equal(a.begin(), a.end(), b, [](char x, char y) { return std::toupper(x) == std::toupper(y); });
    };
    size_t i = 0;
    while (i < lines.size() && !equalsNoCase(lines[i], "[PATTERN]"))
        i++;
    if (i == lines.size()) {
        SetStatus(app, "Pattern Data Not Found");
        return;
    }
    size_t k = i + 1;
    while (k < lines.size() && !equalsNoCase(lines[k], "DECNOISE") && !equalsNoCase(lines[k], "HEXNOISE"))
        k++;
    if (k == lines.size()) {
        SetStatus(app, "Noise Mode (DECNOISE/HEXNOISE) Not Specified");
        return;
    }
    const bool decNoise = equalsNoCase(lines[k], "DECNOISE");
    std::vector<std::string> data(lines.begin() + static_cast<std::ptrdiff_t>(k + 1), lines.end());
    auto pattern = std::make_unique<vt::Pattern>();
    if (vt::Pattern::LoadPatternDataTxt(data, *pattern, decNoise) != 0) {
        SetStatus(app, "Bad File Structure");
        return;
    }
    app.editors.SetCurrentChip(chip);
    editor::PatternEditor& pe = app.editors.Patterns();
    vt::VTM* m = app.song.Module(chip);
    if (!m)
        return;
    pe.SavePatternUndo();
    {
        auto lock = vt::WaveOutAPI::LockAudio();
        m->Patterns[static_cast<size_t>(pe.PatternIndex())] = std::move(pattern);
    }
    pe.SavePatternRedo();
    pe.SelectPattern(pe.PatternIndex());
    app.modified = true;
    PatternFieldsChanged(app);
}

void SetLowLight(App& app, int chip, int n)
{
    if (chip < 0 || chip >= 3)
        return;
    app.editors.Patterns().llTemplate[static_cast<size_t>(chip)] = std::clamp(n, 0, 9);
    RefreshChips(app);
}

void PositionCommand(App& app, int chip, int pos, const std::string& id);
void Play(App& app, const std::string& what);

// The reassignable shortcuts (C# HotKeys.HandleHotKey) in the tracks or the
// position list. The position ones only act in the position list; the
// editor's own (jumps, the two toggles) are the editor's keys, so a
// reassigned one is handed to the editor as its default key.
bool RunHotKey(App& app, int chip, const editor::KeyEvent& k, bool positionList)
{
    const hotkeys::HotKey* h = app.settings.hotKeys.Match(k);
    if (!h)
        return false;
    const std::string a = h->action;
    if (a.rfind("pos-", 0) == 0) {
        if (!positionList)
            return false;
        PositionCommand(app, chip, app.chipViews[static_cast<size_t>(chip)].position, a);
        return true;
    }
    if (a.rfind("jump-", 0) == 0 || a == "use-last-note-params" || a == "move-between-patterns") {
        editor::KeyEvent d;
        std::string ch;
        if (!hotkeys::Parse(h->shortcut, d.key, ch, d.mods))
            return false;
        d.text = ch.empty() ? "" : std::string(1, static_cast<char>(std::tolower(static_cast<unsigned char>(ch[0]))));
        const bool same = d.key == k.key && d.mods.control == k.mods.control && d.mods.shift == k.mods.shift &&
                          d.mods.alt == k.mods.alt;
        if (same || positionList)
            return false;  // the editor's own key
        app.editors.KeyDown(chip, EditorHost::View::Pattern, d);
        PatternFieldsChanged(app);
        return true;
    }
    if (a.rfind("play", 0) == 0 || a == "stop") {
        Play(app, a);
        return true;
    }
    MainWindow& ui = **app.ui;
    if (a == "hotkey-toggle-looping") {
        ui.set_looping(!ui.get_looping());
        Action(app, "toggle-looping");
    } else if (a == "hotkey-toggle-looping-all") {
        ui.set_looping_all(!ui.get_looping_all());
        Action(app, "toggle-looping-all");
    } else {
        Action(app, a);
    }
    return true;
}

// The position list's selection: `pos` alone, or from the anchor with
// Shift (C# PositionsGrid.Selection). The shown position follows it.
void SelectPositionCell(App& app, int chip, int pos, bool shift)
{
    if (chip < 0 || chip >= 3)
        return;
    app.editors.SetCurrentChip(chip);
    const vt::VTM* m = app.song.Module(chip);
    if (!m)
        return;
    pos = std::clamp(pos, 0, std::min(m->Positions.Length, 255));
    ChipView& v = app.chipViews[static_cast<size_t>(chip)];
    int& anchor = app.posAnchor[static_cast<size_t>(chip)];
    if (shift && anchor >= 0) {
        v.pos_sel_from = anchor;
        v.pos_sel_to = std::min(pos, m->Positions.Length - 1);
    } else {
        anchor = pos;
        v.pos_sel_from = v.pos_sel_to = -1;
    }
    app.inputPNumber[static_cast<size_t>(chip)] = 0;
    if (pos < m->Positions.Length) {
        app.position = pos;
        app.editors.Patterns().SelectPosition(pos);
    } else {
        v.position = pos;  // the empty cell after the list: a number typed adds a position
    }
    PushChip(app, chip);
    PatternFieldsChanged(app);
}

// The selected range (from <= to), or the one position.
std::pair<int, int> PositionRange(const App& app, int chip, int pos)
{
    const ChipView& v = app.chipViews[static_cast<size_t>(chip)];
    if (v.pos_sel_from >= 0 && v.pos_sel_to >= 0 && pos >= std::min(v.pos_sel_from, v.pos_sel_to) &&
        pos <= std::max(v.pos_sel_from, v.pos_sel_to))
        return {std::min(v.pos_sel_from, v.pos_sel_to), std::max(v.pos_sel_from, v.pos_sel_to)};
    return {pos, pos};
}

void PositionCommand(App& app, int chip, int pos, const std::string& id);

// Keys in the position list (C# PositionsGrid_KeyDown / KeyPress and the
// position hotkeys: Ins, Del, Ctrl+D, Ctrl+Shift+D, L).
bool PositionKey(App& app, int chip, const editor::KeyEvent& k, const std::string& text)
{
    if (chip < 0 || chip >= 3)
        return false;
    const vt::VTM* m = app.song.Module(chip);
    if (!m)
        return false;
    ChipView& v = app.chipViews[static_cast<size_t>(chip)];
    const int pos = v.position;
    int& number = app.inputPNumber[static_cast<size_t>(chip)];
    const bool none = !k.mods.control && !k.mods.alt && !k.mods.shift;
    // digits type the pattern number (not while this song's module plays)
    if (!k.mods.control && !k.mods.alt && text.size() == 1 && text[0] >= '0' && text[0] <= '9') {
        const bool modulePlays = app.song.Playing() && vt::AY::PlayMode == vt::PlayModes::PlayModule;
        if (!modulePlays && pos <= m->Positions.Length) {
            number = number * 10 + (text[0] - '0');
            if (number > vt::MaxPatternIndex)
                number = text[0] - '0';
            app.editors.SetCurrentChip(chip);
            app.editors.SetPositionPattern(pos, number);
            app.position = pos;
            PositionsChanged(app);
            PatternFieldsChanged(app);
            return true;
        }
        number = 0;
        return false;
    }
    number = 0;
    using K = editor::Key;
    if (k.key == K::Left || k.key == K::Right) {
        SelectPositionCell(app, chip, pos + (k.key == K::Left ? -1 : 1), k.mods.shift);
        return true;
    }
    if (k.key == K::Home || k.key == K::End) {
        SelectPositionCell(app, chip, k.key == K::Home ? 0 : m->Positions.Length - 1, k.mods.shift);
        return true;
    }
    auto ch = [&](char c) {
        return k.key == K::Character && k.text.size() == 1 && std::tolower(static_cast<unsigned char>(k.text[0])) == c;
    };
    if (ch('`') && none) {
        v.focus_tracks++;
        PushChip(app, chip);
        return true;
    }
    if (RunHotKey(app, chip, k, true))
        return true;
    return false;
}

// The position list's menu items on position `pos` of `chip` (C# MainForm
// PopupMenu1 handlers; the selection is the one position here).
void PositionCommand(App& app, int chip, int pos, const std::string& id)
{
    EditorHost& ed = app.editors;
    ed.SetCurrentChip(chip);
    editor::PatternEditor& pe = ed.Patterns();
    using Op = EditorHost::PositionOp;
    auto done = [&app](const editor::EditorRequests& r) {
        app.editors.Handle(r);
        app.modified = true;
        PositionsChanged(app);
        PatternFieldsChanged(app);
    };
    // the menu's order: Light5..Light1, Default, Red, Green, Blue, Maroon, Purple, Gray, Teal
    static const editor::PositionColor colors[] = {
        editor::PositionColor::Light5, editor::PositionColor::Light4, editor::PositionColor::Light3,
        editor::PositionColor::Light2, editor::PositionColor::Light1, editor::PositionColor::Default,
        editor::PositionColor::Red,    editor::PositionColor::Green,  editor::PositionColor::Blue,
        editor::PositionColor::Maroon, editor::PositionColor::Purple, editor::PositionColor::Gray,
        editor::PositionColor::Teal};
    // C#: Renumber and Clean are off while the whole module plays
    const bool modulePlays = app.song.Playing() && vt::AY::PlayMode == vt::PlayModes::PlayModule;
    const auto [from, to] = PositionRange(app, chip, pos);
    if (id.rfind("pos-color:", 0) == 0) {
        const int i = std::atoi(id.c_str() + 10);
        if (i >= 0 && i < 13)
            done(pe.SetPositionColor(from, to, colors[i]));
    } else if (id == "pos-reset-colors") {
        if (AskYesNo(app, "Delete All Colors?"))
            done(pe.ResetPositionColors());
    } else if (id == "pos-insert") {
        ed.EditPosition(Op::Insert, pos);
        done({});
    } else if (id == "pos-delete") {
        ed.EditPosition(Op::Delete, pos);
        done({});
    } else if (id == "pos-duplicate") {
        ed.EditPosition(Op::Duplicate, pos);
        done({});
    } else if (id == "pos-clone") {
        ed.EditPosition(Op::Clone, pos);
        done({});
    } else if (id == "pos-set-loop") {
        ed.EditPosition(Op::SetLoop, pos);
        done({});
    } else if (id == "pos-renumber") {
        if (!modulePlays)
            done(pe.RenumberPatterns());
    } else if (id == "pos-clean") {
        if (!modulePlays)
            done(pe.CleanPatterns(from, to));
    } else if (id == "pos-fill-empty") {
        done(pe.AutoNumeratePatterns(pos));
    } else if (id == "pos-patterns-length") {
        // C# ChangePatternsLength1_Click: InputQuery until a number 1..256
        dialogs::AskText("Enter New Length For Selected Patterns From 1 to 256", "",
                         [&app, chip, pos, from, to, done](const std::string& text) {
                             char* end = nullptr;
                             const long n = std::strtol(text.c_str(), &end, 10);
                             if (text.empty() || *end != 0 || n < 1 || n > 256) {
                                 PositionCommand(app, chip, pos, "pos-patterns-length");
                                 return;
                             }
                             app.editors.SetCurrentChip(chip);
                             done(app.editors.Patterns().ChangePatternsLength(static_cast<int>(n), from, to));
                         });
    }
}

// C# SamplesMenu / OrnamentsMenu: the strip's right-click menu (the cell
// under the pointer is selected first).
void ShowStripMenu(App& app, int chip, bool orn, float x, float y)
{
    EditorHost& ed = app.editors;
    editor::SampleEditor& se = ed.Samples(chip);
    editor::OrnamentEditor& oe = ed.Ornaments(chip);
    const int shown = orn ? oe.OrnamentIndex() : se.SampleIndex();
    const int copied = orn ? oe.copiedOrnament : se.copiedSample;
    // the strips' labels: 1..9 then A..V
    auto cell = [](int n) {
        return n < 10 ? std::string(1, static_cast<char>('0' + n)) : std::string(1, static_cast<char>('A' + n - 10));
    };
    const std::string what = orn ? "Ornament" : "Sample";
    const bool canSwap = copied >= 1 && copied != shown;
    const std::string swap = "Swap " + what + "s " + (canSwap ? cell(copied) + "<>" + cell(shown) : std::string("..."));
    ShowMenu(app, x, y,
             {Item("cut", "Cut " + what), Item("copy", "Copy " + what), Item("paste", "Paste " + what), Separator(),
              Item("clear", "Clear " + what), Separator(), Item("swap", swap, "", canSwap),
              Item("pack", "Pack " + what + "s")},
             {}, [&app, chip, orn](const std::string& id) {
                 EditorHost& ed = app.editors;
                 ed.SetCurrentChip(chip);
                 editor::SamOrnRequests r;
                 if (orn) {
                     editor::OrnamentEditor& oe = ed.Ornaments(chip);
                     if (id == "cut") r = oe.CutAll();
                     else if (id == "copy") r = oe.CopyAll();
                     else if (id == "paste") r = oe.PasteWhole();
                     else if (id == "clear") r = oe.Clear();
                     else if (id == "swap") r = oe.SwapWithCopied();
                     else if (id == "pack") r = oe.Pack();
                 } else {
                     editor::SampleEditor& se = ed.Samples(chip);
                     if (id == "cut") r = se.Cut();
                     else if (id == "copy") r = se.CopyAll();
                     else if (id == "paste") r = se.PasteWhole();
                     else if (id == "clear") r = se.Clear();
                     else if (id == "swap") r = se.SwapWithCopied();
                     else if (id == "pack") r = se.Pack();
                 }
                 ed.Handle(r);
                 if (r.modified)
                     app.modified = true;
                 FieldsChanged(app);
                 dialogs::PositionsChanged();  // Toggle Samples' used list
             });
}

// A name for a file or folder (C# ValidFileName): not empty, no path or
// reserved characters.
bool ValidFileName(const std::string& name)
{
    if (name.empty() || name == "." || name == "..")
        return false;
    for (char c : name)
        if (std::strchr("\\/:*?\"<>|", c) || static_cast<unsigned char>(c) < 32)
            return false;
    return true;
}

// The browser's right-click menu (C# FileBrowserPopup: FBSaveInstrument,
// FBRename, FBDelete, FBNewFolder, FBSetQuickAccess) on row `row`.
void ShowBrowserMenu(App& app, int chip, int kind, int row, float x, float y)
{
    editor::FileBrowser& b = app.browsers[static_cast<size_t>(kind)];
    // the row under the pointer is selected first
    const SamOrnTab& t = (*app.ui)->global<SamOrnTab>();
    auto sel = std::make_shared<slint::VectorModel<int>>(std::vector<int>{
        t.get_file_selected()->row_data(0).value_or(-1), t.get_file_selected()->row_data(1).value_or(-1)});
    sel->set_row_data(static_cast<size_t>(kind), row);
    t.set_file_selected(sel);
    const bool inFolder = !b.currentDir.empty();
    const bool onItem = row >= 0 && row < static_cast<int>(b.items.size()) && !b.items[static_cast<size_t>(row)].isUp;
    const bool onFile = onItem && !b.items[static_cast<size_t>(row)].isDir;
    const bool onFolder = onItem && b.items[static_cast<size_t>(row)].isDir;
    const std::string what = kind == 0 ? "sample" : "ornament";
    ShowMenu(app, x, y,
             {Item("save-here", "Save " + what + " here", "", inFolder), Separator(),
              Item("rename", "Rename", "", onFile), Item("delete", "Delete", "", onFile),
              Item("new-folder", "New Folder", "", inFolder),
              Item("user-folder", "Set as User Folder", "", onFolder)},
             {}, [&app, chip, kind, row](const std::string& id) {
                 editor::FileBrowser& b = app.browsers[static_cast<size_t>(kind)];
                 const std::string dir = b.currentDir;
                 const std::string path =
                     row >= 0 && row < static_cast<int>(b.items.size()) ? b.items[static_cast<size_t>(row)].path : "";
                 auto relist = [&app, kind](const std::string& select) {
                     editor::FileBrowser& b = app.browsers[static_cast<size_t>(kind)];
                     b.ReadDir();
                     RefreshBrowser(app, kind);
                     const int i = b.IndexOf(select);
                     if (i >= 0)
                         (*app.ui)->global<SamOrnTab>().invoke_file_clicked(app.editors.CurrentChip(), kind, i);
                 };
                 const std::string ext = "." + b.fileExt;
                 if (id == "save-here") {
                     dialogs::AskText(kind == 0 ? "Enter Sample Name" : "Enter Ornament Name", "",
                                      [&app, chip, kind, dir, ext, relist](const std::string& name) {
                                          if (!ValidFileName(name)) {
                                              SetStatus(app, "Not a file name: " + name);
                                              return;
                                          }
                                          std::string file = name.substr(0, 100);
                                          if (std::filesystem::path(file).extension() != ext)
                                              file += ext;
                                          const std::string out = (std::filesystem::path(dir) / file).string();
                                          const vt::VTM* m = app.song.Module(chip);
                                          std::ofstream f(out, std::ios::binary | std::ios::trunc);
                                          if (!m || !f) {
                                              SetStatus(app, "Folder \"" + dir + "\" Is Not Writeable.");
                                              return;
                                          }
                                          if (kind == 0) {
                                              f << "[Sample]\r\n";
                                              vt::VTM::SaveSample(f, *m, app.editors.Samples(chip).SampleIndex());
                                          } else {
                                              f << "[Ornament]\r\n";
                                              vt::VTM::SaveOrnament(f, *m, app.editors.Ornaments(chip).OrnamentIndex());
                                          }
                                          f.close();
                                          relist(file);
                                      });
                 } else if (id == "rename") {
                     const std::string old = std::filesystem::path(path).filename().string();
                     dialogs::AskText("Enter a New File Name", std::filesystem::path(path).stem().string(),
                                      [&app, path, ext, relist](const std::string& name) {
                                          if (!ValidFileName(name)) {
                                              SetStatus(app, "Not a file name: " + name);
                                              return;
                                          }
                                          std::string file = name.substr(0, 100);
                                          if (std::filesystem::path(file).extension() != ext)
                                              file += ext;
                                          const auto target = std::filesystem::path(path).parent_path() / file;
                                          if (std::filesystem::exists(target)) {
                                              ShowMessage(app, "File \"" + file + "\" Already Exists.");
                                              return;
                                          }
                                          std::error_code ec;
                                          std::filesystem::rename(path, target, ec);
                                          if (ec)
                                              SetStatus(app, "Can't rename: " + ec.message());
                                          relist(file);
                                      });
                     (void)old;
                 } else if (id == "delete") {
                     const std::string name = std::filesystem::path(path).filename().string();
                     if (!AskYesNo(app, "Are You Sure You Want to Delete \"" + name + "\"?"))
                         return;
                     std::error_code ec;
                     std::filesystem::remove(path, ec);
                     if (ec)
                         SetStatus(app, "Can't delete: " + ec.message());
                     relist("");
                 } else if (id == "new-folder") {
                     dialogs::AskText("Enter Folder Name", "", [&app, dir, relist](const std::string& name) {
                         if (!ValidFileName(name)) {
                             SetStatus(app, "Not a folder name: " + name);
                             return;
                         }
                         const std::string folder = name.substr(0, 100);
                         const auto target = std::filesystem::path(dir) / folder;
                         if (std::filesystem::exists(target)) {
                             ShowMessage(app, "Folder \"" + folder + "\" Already Exists.");
                             return;
                         }
                         std::error_code ec;
                         std::filesystem::create_directory(target, ec);
                         if (ec) {
                             ShowMessage(app, "Cannot Create New Folder. Error: " + ec.message());
                             return;
                         }
                         relist("[" + folder + "]");
                     });
                 } else if (id == "user-folder") {
                     (kind == 0 ? app.settings.samplesUserDir : app.settings.ornamentsUserDir) = path;
                     app.settings.Save();
                     RefreshBrowser(app, kind);
                 }
             });
}

// C# MainForm.PopupMenu2: the tracks' right-click menu.
void ShowTracksMenu(App& app, float x, float y)
{
    editor::PatternEditor& pe = app.editors.Patterns();
    ShowMenu(app, x, y,
             {Item("undo", "Undo", "Ctrl+Z", pe.CanUndo()), Item("redo", "Redo", "Ctrl+Shift+Z", pe.CanRedo()),
              Separator(), Item("copy", "Copy", "Ctrl+C"), Item("cut", "Cut", "Ctrl+X"),
              Item("paste", "Paste", "Ctrl+V"), Item("merge", "Merge"), Separator(), Submenu("Copy To..."),
              Separator(), Item("transpose+1", "Transpose +1"), Item("transpose-1", "Transpose -1"),
              Item("transpose+3", "Transpose +3"), Item("transpose-3", "Transpose -3"),
              Item("transpose+5", "Transpose +5"), Item("transpose-5", "Transpose -5"),
              Item("transpose+12", "Transpose +12"), Item("transpose-12", "Transpose -12"), Separator(),
              Item("expand-pattern", "Expand Pattern"), Item("shrink-pattern", "Shrink Pattern"),
              Item("split-pattern", "Split Pattern"), Item("pack-pattern", "Pattern Packer"), Separator(),
              Item("swap-channels-left", "Swap Channels Left"), Item("swap-channels-right", "Swap Channels Right")},
             {Item("copy-openmpt", "OpenMPT", "Ctrl+Shift+M"), Item("copy-renoise", "Renoise", "Ctrl+Shift+R"),
              Item("copy-famitracker", "FamiTracker", "Ctrl+Shift+F")},
             [&app](const std::string& id) { Action(app, id); });
}

// C# MainForm.PopupMenu1: the position list's menu, on position `pos`.
void ShowPositionMenu(App& app, int chip, int pos, float x, float y)
{
    static const char* colors[] = {"Light5", "Light4", "Light3", "Light2", "Light1", "Default", "Red",
                                   "Green",  "Blue",   "Maroon", "Purple", "Gray",   "Teal"};
    std::vector<MenuItem> sub;
    for (int i = 0; i < 13; i++)
        sub.push_back(Item("pos-color:" + std::to_string(i), colors[i]));
    ShowMenu(app, x, y,
             {Submenu("Set Color"), Item("pos-reset-colors", "Reset Color"), Separator(),
              Item("pos-set-loop", "Set Loop Position"), Separator(), Item("pos-insert", "Insert Position", "Ins"),
              Item("pos-delete", "Delete Position", "Del"), Item("pos-duplicate", "Duplicate Position"),
              Item("pos-clone", "Clone Position"), Separator(), Item("pos-patterns-length", "Change Patterns Length..."),
              Separator(), Item("pos-renumber", "Renumber Patterns"), Item("pos-fill-empty", "Fill Empty Positions"),
              Item("pos-clean", "Clean Selected Pattern(s)")},
             sub, [&app, chip, pos](const std::string& id) { PositionCommand(app, chip, pos, id); });
}

// C# ChildForm.LowLightMenu1 (AutoLL).
void ShowLowLightMenu(App& app, int chip, float x, float y)
{
    static const char* names[] = {"0: Disabled",     "1: [x][ ]",       "2: [ ][x]",       "3: [x][ ][ ]",
                                  "4: [ ][x][ ]",    "5: [ ][ ][x]",    "6: [x][ ][ ][ ]", "7: [ ][x][ ][ ]",
                                  "8: [ ][ ][x][ ]", "9: [ ][ ][ ][x]"};
    std::vector<MenuItem> items;
    const int cur = app.editors.Patterns().llTemplate[static_cast<size_t>(chip)];
    for (int i = 0; i < 10; i++) {
        MenuItem m = Item(std::to_string(i), names[i]);
        m.checked = i == cur;
        items.push_back(m);
    }
    ShowMenu(app, x, y, items, {}, [&app, chip](const std::string& id) {
        SetLowLight(app, chip, std::atoi(id.c_str()));
    });
}

void Action(App& app, const std::string& a)
{
    MainWindow& ui = **app.ui;
    // C# DisableControlsForExport: the song is the export's until it ends
    if (app.exporting && a != "about" && a != "maximize" && a != "normal") {
        SetStatus(app, "Exporting: wait for it to finish.");
        return;
    }
    if (a == "new" || a == "new-ts" || a == "new-ts3") {
        if (ConfirmDiscard(app)) {
            app.song.New(a == "new-ts3" ? 3 : a == "new-ts" ? 2 : 1);
            app.modified = false;
            SongChanged(app);
        }
    } else if (a == "join") {
        JoinChip(app);
    } else if (a == "save-template") {
        // C# SaveAsTemplate_Execute: the song becomes the startup template
        const std::string path =
            (std::filesystem::path(Settings::FilePath()).parent_path() / "template.vt2").string();
        std::string error;
        const std::string keep = app.song.Path();
        if (app.song.Save(path, true, error)) {
            app.song.SetPath(keep);
            app.settings.templateSong = path;
            app.settings.startupAction = 0;
            app.settings.Save();
            ShowMessage(app, "Done. Song Is Successfully Saved as a Startup Template.");
        } else {
            SetStatus(app, error);
        }
    } else if (a == "save-as-modules") {
        // C# SaveAsTwoModules_Execute: each chip a module of its own
        // (NAME.1.vt2, NAME.2.vt2...; C# asked for each file in turn)
        if (app.song.ChipCount() < 2) {
            SetStatus(app, "Not a TurboSound song.");
            return;
        }
        const std::string stem =
            app.song.Path().empty() ? "Untitled" : std::filesystem::path(app.song.Path()).stem().string();
        PickSave(app, {{"Vortex Tracker text module", "vt2"}}, stem + ".vt2",
                 [&app](const std::string& path, std::string& error) {
                     const std::filesystem::path p(path);
                     std::string names;
                     for (int c = 0; c < app.song.ChipCount(); c++) {
                         std::filesystem::path out = p.parent_path() / (p.stem().string() + "." +
                                                                         std::to_string(c + 1) + ".vt2");
                         std::ofstream f(out, std::ios::binary | std::ios::trunc);
                         if (!f) {
                             error = "Can't write " + out.string();
                             return false;
                         }
                         vt::VTModule::VTM2TextFile(f, *app.song.Module(c), false, 3);
                         names += (names.empty() ? "" : ", ") + out.filename().string();
                     }
                     SetStatus(app, "Saved " + names);
                     return true;
                 });
    } else if (a == "open" || a == "import-midi") {
        static const SDL_DialogFileFilter filters[] = {
            {"Modules", "vt2;pt3;pt2;pt1;stc;stp;sqt;asc;psc;psm;fls;ftc;gtr;fxm;ay;txt;mid;midi;kar;rmi"},
            {"All files", "*"},
        };
        static const SDL_DialogFileFilter midiFilters[] = {
            {"MIDI files", "mid;midi;kar;rmi"},
            {"All files", "*"},
        };
#ifdef __EMSCRIPTEN__
        (void)filters;
        (void)midiFilters;
        web::ShowOpenDialog();
#else
        SDL_ShowOpenFileDialog(&OpenDialogDone, &app, app.window, a == "open" ? filters : midiFilters, 2,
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
    } else if (a == "export-midi") {
        SaveAs(app, Output::Midi);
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
    } else if (a == "menu-toggle-looping" || a == "menu-toggle-looping-all") {
        // a checkable menu item flips only its own check: flip the setting
        if (a == "menu-toggle-looping")
            ui.set_looping(!ui.get_looping());
        else
            ui.set_looping_all(!ui.get_looping_all());
        Action(app, a.substr(5));
    } else if (a == "toggle-looping" || a == "toggle-looping-all") {
        // one or the other, as the original (TMainForm.ToggleLooping/AllExecute)
        if (a == "toggle-looping" && ui.get_looping())
            ui.set_looping_all(false);
        if (a == "toggle-looping-all" && ui.get_looping_all())
            ui.set_looping(false);
        ApplyLoopMode(app);
        app.settings.loopMode = ui.get_looping() ? 1 : ui.get_looping_all() ? 2 : 0;
        app.settings.Save();
    } else if (a == "undo" || a == "redo" || a == "cut" || a == "copy" || a == "paste" || a == "merge" ||
               a.rfind("copy-", 0) == 0 || a.rfind("transpose", 0) == 0 || a == "expand-pattern" ||
               a == "shrink-pattern" || a == "split-pattern" || a == "pack-pattern" || a == "swap-channels-left" ||
               a == "swap-channels-right") {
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
    } else if (a.rfind("export-wav-to:", 0) == 0) {  // scripted export (the dialog's defaults)
        ExportTo(app, Output::Wav, a.substr(14));
    } else if (a == "menu:tracks") {  // for scripted screenshots
        ShowTracksMenu(app, 200, 300);
    } else if (a == "menu:positions") {
        ShowPositionMenu(app, app.editors.CurrentChip(), 0, 100, 200);
    } else if (a == "menu:lowlight") {
        ShowLowLightMenu(app, app.editors.CurrentChip(), 8, 250);
    } else if (a.rfind("lowlight:", 0) == 0) {
        SetLowLight(app, app.editors.CurrentChip(), std::atoi(a.c_str() + 9));
    } else if (a.rfind("channel:", 0) == 0) {
        // channel:CHIP:CHANNEL:WHAT (0 mute 1 solo 2 tone 3 noise 4 envelope)
        int chip = 0, ch = 0, what = 0;
        if (std::sscanf(a.c_str(), "channel:%d:%d:%d", &chip, &ch, &what) == 3)
            ChannelToggle(app, chip, ch, what);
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
    ApplyInterfaceSettings(app);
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
    // C# PopupMenu3 / SetBar: the toolbar's bars
    ui.on_toolbar_menu([&app](float x, float y) {
        static const char* names[] = {"File", "Play", "Track Tools"};
        std::vector<MenuItem> items;
        for (int i = 0; i < 3; i++) {
            MenuItem m = Item(std::to_string(i), names[i]);
            m.checked = app.settings.toolBars[i];
            items.push_back(m);
        }
        ShowMenu(app, x, y, items, {}, [&app](const std::string& id) {
            const int i = std::atoi(id.c_str());
            app.settings.toolBars[i] = !app.settings.toolBars[i];
            app.settings.Save();
            ApplySettings(app);
        });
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
    song.on_mute_toggled([&app](int, bool) {
        AllMuteSolo(app, false);
    });
    song.on_solo_toggled([&app](int, bool) {
        AllMuteSolo(app, true);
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
            // RTF as the original and the C# port write it; plain text stays
            // plain until something in it is styled
            const std::string info = richinfo::ToInfo(std::string_view(text), richinfo::IsRtf(m->Info));
            if (info != m->Info) {
                m->Info = info;
                app.modified = true;
                RefreshChips(app);
            }
        }
    });
    si.on_toggle([](const slint::SharedString& text, int anchor, int cursor, const slint::SharedString& tag) {
        const richinfo::Edit e = richinfo::Toggle(std::string_view(text), anchor, cursor, std::string_view(tag));
        return InfoEdit{slint::SharedString(e.text), e.anchor, e.cursor};
    });
    si.on_link_clicked([](const slint::SharedString& url) {
        const std::string u(url);
        if (u.rfind("http://", 0) == 0 || u.rfind("https://", 0) == 0)
            SDL_OpenURL(u.c_str());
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
    // C# LoadPatternButton_Click / SavePatternButton_Click: the shown pattern
    // from / to a .vtp text file
    pt.on_load([&app](int chip) {
        app.editors.SetCurrentChip(chip);
        PickOpen(app, {{"Pattern Files", "vtp"}, {"Text Files", "txt"}, {"All Files", "*"}},
                 [&app, chip](const std::string& path) { LoadPatternFile(app, chip, path); });
    });
    pt.on_save([&app](int chip) {
        app.editors.SetCurrentChip(chip);
        const int p = app.editors.Patterns().PatternIndex(chip);
        PickSave(app, {{"Pattern Files", "vtp"}, {"Text Files", "txt"}, {"All Files", "*"}},
                 "Pattern " + std::to_string(p) + ".vtp", [&app, chip, p](const std::string& path, std::string& error) {
                     const vt::VTM* m = app.song.Module(chip);
                     std::ofstream out(path, std::ios::binary | std::ios::trunc);
                     if (!m || !out) {
                         error = "Can't write " + path;
                         return false;
                     }
                     out << "[Pattern]\r\n" << (vt::Main::DecBaseNoiseOn ? "DecNoise" : "HexNoise") << "\r\n";
                     vt::VTM::SavePattern(out, *m, p, editor::PatternEditor::TracksCursorXLeft());
                     return static_cast<bool>(out);
                 });
    });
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
    pt.on_position_clicked([&app](int chip, int i, bool shift) {
        SelectPositionCell(app, chip, i, shift);
    });
    // C# PositionsGrid_DragDrop: the selection (or the dragged cell) dropped on
    // a cell; Ctrl copies, Shift clones (new patterns), else it moves
    pt.on_position_drop([&app](int chip, int cell, int dest, bool ctrl, bool shift) {
        app.editors.SetCurrentChip(chip);
        const bool modulePlays = app.song.Playing() &&
                                 (vt::AY::PlayMode == vt::PlayModes::PlayModule || vt::AY::PlayMode == vt::PlayModes::PlayPattern);
        if (modulePlays)
            return;
        const auto [from, to] = PositionRange(app, chip, cell);
        const editor::PositionDrop op = shift && !ctrl ? editor::PositionDrop::Clone
                                        : ctrl         ? editor::PositionDrop::Copy
                                                       : editor::PositionDrop::Move;
        const editor::EditorRequests r = app.editors.Patterns().DropPositions(from, to, dest, op);
        app.editors.Handle(r);
        if (r.modified)
            app.modified = true;
        ChipView& v = app.chipViews[static_cast<size_t>(chip)];
        v.pos_sel_from = v.pos_sel_to = -1;
        app.posAnchor[static_cast<size_t>(chip)] = -1;
        PositionsChanged(app);
        PatternFieldsChanged(app);
    });
    pt.on_position_key([&app](int chip, const slint::private_api::KeyEvent& e) {
        return PositionKey(app, chip, ToEditorKey(e), std::string(e.text));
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
    st.on_load([&app](int chip, int kind) { LoadSamOrn(app, chip, kind == 1); });
    st.on_save([&app](int chip, int kind) { SaveSamOrn(app, chip, kind == 1); });
    st.on_recalc_tones([&app](int chip, bool on) {
        app.editors.Samples(chip).recalcTones = on;
        app.chipViews[static_cast<size_t>(chip)].recalc_tones = on;
        PushChip(app, chip);
    });
    st.on_browser_menu([&app](int chip, int kind, int row, float x, float y) {
        app.editors.SetCurrentChip(chip);
        ShowBrowserMenu(app, chip, kind, row, x, y);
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
    ed.onSoloChannel = [&app](int chip, int ch) { SoloChannelKey(app, chip, ch); };
    pt.on_channel_toggle([&app](int chip, int ch, int what) { ChannelToggle(app, chip, ch, what); });
    pt.on_join([&app](int chip) {
        app.editors.SetCurrentChip(chip);
        JoinChip(app);
    });
    // C# DisconnectButton_Click: the chip leaves the TurboSound song
    pt.on_disconnect([&app](int chip) {
        if (app.song.ChipCount() < 2 || !AskYesNo(app, "Are You Sure You Want to Disconnect the Track?"))
            return;
        const std::string keep = app.song.Path();
        app.song.RemoveChip(chip);
        SongChanged(app);
        app.song.SetPath(keep);
        app.modified = true;
    });
    pt.on_position_menu([&app](int chip, int pos, float x, float y) {
        app.editors.SetCurrentChip(chip);
        ShowPositionMenu(app, chip, pos, x, y);
    });
    pt.on_lowlight_menu([&app](int chip, float x, float y) { ShowLowLightMenu(app, chip, x, y); });
    // C# AutoEnv0Button / AutoEnv1Button / AutoEnvToggleButton
    pt.on_auto_env_clicked([&app](int chip, int which) {
        app.editors.SetCurrentChip(chip);
        editor::PatternEditor& pe = app.editors.Patterns();
        if (which == 1) {
            pe.ToggleStdAutoEnv();
        } else {
            pe.autoEnv = true;
            pe.stdAutoEnvIndex = -1;
            int& v = which == 0 ? pe.autoEnv0 : pe.autoEnv1;
            v = v == 9 ? 1 : v + 1;
        }
        RefreshChips(app);
    });
    (*app.ui)->global<ContextMenu>().on_activated([&app](const slint::SharedString& id) {
        auto handler = std::move(app.menuHandler);
        app.menuHandler = nullptr;
        if (handler)
            handler(std::string(id));
        app.dirty = true;
    });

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
        if (app.exporting)
            return true;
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
        if (ToView(v) == EditorHost::View::Pattern && RunHotKey(app, chip, k, false))
            return true;
        app.editors.KeyDown(chip, ToView(v), k);
        PatternFieldsChanged(app);
        ShowEditorHint(app, ToView(v));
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
        if (app.exporting)
            return;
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
        if (m.type == editor::MouseEvent::Type::Press)
            ShowEditorHint(app, ToView(v));
        // the original's ContextMenuStrips open on the right button's release
        if (m.type == editor::MouseEvent::Type::Release && m.button == editor::MouseButton::Right && chip >= 0 &&
            chip < 3) {
            const gfx::Rect& r = app.views[static_cast<size_t>(chip)][static_cast<size_t>(v)];
            if (ToView(v) == EditorHost::View::Pattern)
                ShowTracksMenu(app, r.x + x, r.y + y);
            else if (ToView(v) == EditorHost::View::SampleStrip || ToView(v) == EditorHost::View::OrnamentStrip)
                ShowStripMenu(app, chip, ToView(v) == EditorHost::View::OrnamentStrip, r.x + x, r.y + y);
        }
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
    // any chip's pattern view gives the width
    gfx::Rect p{};
    for (int c = 0; c < chips && p.w <= 0; c++)
        if (app.editors.TabOf(c) == EditorHost::Tab::Patterns)
            p = app.views[static_cast<size_t>(c)][0];
    // the window as wide as the pattern editor, once
    if (!app.sized && p.w > 0) {
        app.sized = true;
        // the pattern's width, but at least the toolbox row's (C#: JoinTracksBox.Right + 6)
        const float songW = std::max(app.editors.PatternWidth() / scale, 626.0f);
        (*app.ui)->set_song_width(songW);
#ifndef __EMSCRIPTEN__  // the page sizes the canvas: a window size there only resizes its backing store, stretching the frame
        int w = 0, h = 0;
        SDL_GetWindowSize(app.window, &w, &h);
        if (!(SDL_GetWindowFlags(app.window) & SDL_WINDOW_MAXIMIZED))
            SDL_SetWindowSize(app.window, static_cast<int>((songW + 8) * chips), h);
#endif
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

// C# BackupTimer_Tick / SaveModuleBackup: every AutoBackupsMins minutes an
// edited song with a file of its own (not a demo song) is saved beside it
// as "NAME ver 001.vt2"; the version goes up every 25 minutes of editing
// (ChangeBackupVersion).
void AutoBackup(App& app)
{
    const uint64_t now = SDL_GetTicks();
    if (app.lastBackup == 0)
        app.lastBackup = app.lastBackupVersion = now;
    if (app.modified && now - app.lastBackupVersion >= 1500000) {
        app.backupVersion++;
        app.lastBackupVersion = now;
    }
    if (!app.settings.autoBackups || now - app.lastBackup < static_cast<uint64_t>(std::max(1, app.settings.backupMinutes)) * 60000)
        return;
    app.lastBackup = now;
    const std::string& path = app.song.Path();
    if (!app.modified || path.empty() || app.song.Empty() || app.exporting ||
        std::find(app.demoSongs.begin(), app.demoSongs.end(), path) != app.demoSongs.end())
        return;
    std::filesystem::path p(path);
    std::string stem = p.stem().string();
    const size_t ver = stem.find(" ver ");  // a backup was opened: its song's name
    if (ver != std::string::npos)
        stem.resize(ver);
    char suffix[24];
    std::snprintf(suffix, sizeof suffix, " ver %03d.vt2", app.backupVersion);
    const std::string backup = (p.parent_path() / (stem + suffix)).string();
    const std::string keep = app.song.Path();
    std::string error;
    if (!app.song.Save(backup, true, error))
        SetStatus(app, "Backup not saved: " + error);
    app.song.SetPath(keep);
}

// The editor follows the sound being heard.
void FollowPlayback(App& app)
{
    if (!app.song.Playing() || app.exporting)  // an export plays the song through libvt too
        return;
    app.dirty = true;  // the spectrum and VU bars move every frame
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
    if (event.type == SDL_EVENT_SYSTEM_THEME_CHANGED && app.settings.windowTheme == 0)
        ApplyWindowTheme(app);  // System: follow the desktop
}

void Frame(App& app)
{
    // Wait when nothing moves, so an idle tracker costs nothing.
    SDL_Event event;
    auto* adapter = app.platform->Adapter();
#ifndef __EMSCRIPTEN__
    const bool busy = app.dirty || app.animatedText || app.song.Playing() || (adapter && adapter->NeedsRedraw()) ||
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
    AutoBackup(app);
#ifdef __EMSCRIPTEN__
    web::SetModified(app.modified);
#endif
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
    if (!slintChanged && !app.dirty && !app.animatedText && app.screenshot.empty())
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
#ifdef __EMSCRIPTEN__
        // say so on the page, not only in the console (it stayed blank)
        web::SetStatus("WebGL 2 is not available: Vortex Tracker can't draw.", true);
        web::Message("This browser couldn't create a WebGL 2 context, which Vortex Tracker draws with. "
                     "This happens without a usable GPU, e.g. over Remote Desktop. Try: hardware "
                     "acceleration on in the browser's settings; in Firefox, about:config webgl.force-enabled = "
                     "true; Chrome / Edge started with --enable-unsafe-swiftshader; or the browser on the "
                     "computer itself.");
#endif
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
    if (!app.text.Init(EditorFace(app.settings).c_str()))
        SDL_Log("MSDF text: no shader or atlas; the pattern editor will be blank");
    app.appliedFace = EditorFace(app.settings);
    ApplyVisualizations(app);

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
    (*app.ui)->set_looping(app.settings.loopMode == 1);
    (*app.ui)->set_looping_all(app.settings.loopMode == 2);
    ApplyLoopMode(app);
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
    const bool audioOk = OpenAudio(app);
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
        if (!openPath.empty()) {
            OpenFile(app, openPath);
        } else if (app.settings.startupAction == 0 && !app.settings.templateSong.empty() &&
                   std::filesystem::exists(app.settings.templateSong)) {
            // C# StartupAction 0: the template, as a new untitled song
            std::string error;
            if (app.song.Load(app.settings.templateSong, error)) {
                app.song.SetPath("");
                SongChanged(app);
                app.modified = false;
            }
        }
        for (const std::string& a : startActions)
            Action(app, a);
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
    if (app.exportThread.joinable()) {
        // closing during an export cancels it (WaveAyumi stops on VTExit);
        // its events still need answers until it does
        vt::Main::VTExit = true;
        while (!app.exportDone) {
            std::shared_ptr<vt::AppEventArgs> pending;
            while (vt::AppEvents::TryDequeue(pending))
                HandleAppEvent(app, *pending);
            SDL_Delay(5);
        }
        app.exportThread.join();
    }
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
