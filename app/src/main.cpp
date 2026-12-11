// Vortex Tracker: the window, the loop, and the wiring between Slint, the
// GL pattern editor, the audio device and libvt.
//
//     VortexTracker [module] [--screenshot file.png [--frames N]] [--play] [--options] [--about] [--tab 0|1|2]

#include "EditorHost.h"
#include "Settings.h"
#include "Song.h"
#include "audio/AudioDevice.h"
#include "editor/PatternView.h"
#include "gfx/Gl.h"
#include "gfx/MsdfText.h"
#include "midi/HardwareOut.h"
#include "midi/HardwareTransport.h"
#include "midi/MidiService.h"
#include "serial/SerialPort.h"
#include "platform/SdlSlintPlatform.h"

#include "main.h"  // generated from ui/main.slint

#include <vt/AppEvents.h>
#include <vt/FXM2VTM.h>
#include <vt/Headless.h>
#include <vt/Main.h>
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
    Song song;
    Settings settings;
    int position = 0;           // the position the editor shows
    bool followPlay = true;
    bool modified = false;      // unsaved changes
    bool caretPhase = true;
    gfx::Rect patternLogical;   // in Slint's logical pixels
    bool running = true;
    bool dirty = true;          // the GL scene needs drawing again
    Uint64 start = 0;
    std::thread::id uiThread;
    // While a file loads, libvt's warnings are collected for the status bar
    // rather than shown as boxes that would stop the window from drawing.
    bool loading = false;
    bool exporting = false;  // a WAV export answers libvt through vt::Headless
    std::vector<std::string> serialNames;  // the ports listed in Options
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
    editor::PatternTheme theme;  // the built-in dark one
    if (!app.settings.theme.empty())
        theme = editor::PatternTheme::FromVT(app.settings.theme);
    app.editors.SetTheme(theme);
    const uint32_t key = KeyFor(theme.ground);
    (*app.ui)->global<Theme>().set_key(
        slint::Color::from_rgb_uint8((key >> 16) & 0xFF, (key >> 8) & 0xFF, key & 0xFF));
    if (auto* adapter = app.platform->Adapter())
        adapter->SetKeyColor(key);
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

void SongChanged(App& app)
{
    MainWindow& ui = **app.ui;
    const vt::VTM* m = app.song.Module(0);
    ui.set_module_title(slint::SharedString(m ? m->Title : ""));
    ui.set_module_author(slint::SharedString(m ? m->Author : ""));
    ui.set_speed(m ? m->InitialDelay : 3);
    std::vector<PositionItem> items;
    if (m)
        for (int i = 0; i < m->Positions.Length; i++)
            items.push_back({m->Positions.Value[static_cast<size_t>(i)], i == m->Positions.Loop});
    ui.set_positions(std::make_shared<slint::VectorModel<PositionItem>>(items));
    app.position = 0;
    ui.set_current_position(0);
    app.editors.SetSong(app.song);
    ui.set_position_pattern(m && m->Positions.Length ? m->Positions.Value[0] : 0);
    app.dirty = true;
}

// Refreshes the position list (after an edit to it).
void PositionsChanged(App& app)
{
    const vt::VTM* m = app.song.Module(0);
    std::vector<PositionItem> items;
    if (m)
        for (int i = 0; i < m->Positions.Length; i++)
            items.push_back({m->Positions.Value[static_cast<size_t>(i)], i == m->Positions.Loop});
    (*app.ui)->set_positions(std::make_shared<slint::VectorModel<PositionItem>>(items));
}

// The sample/ornament number, length, loop and octave boxes.
void FieldsChanged(App& app)
{
    MainWindow& ui = **app.ui;
    editor::SampleEditor& se = app.editors.Samples();
    editor::OrnamentEditor& oe = app.editors.Ornaments();
    ui.set_sample_number(se.SampleIndex());
    if (const vt::Sample* smp = se.ShownSample()) {
        ui.set_sample_length(smp->Length);
        ui.set_sample_loop(smp->Loop);
    } else {
        ui.set_sample_length(1);
        ui.set_sample_loop(0);
    }
    ui.set_ornament_number(oe.OrnamentIndex());
    if (const vt::Ornament* orn = oe.ShownOrnament()) {
        ui.set_ornament_length(orn->Length);
        ui.set_ornament_loop(orn->Loop);
    } else {
        ui.set_ornament_length(1);
        ui.set_ornament_loop(0);
    }
    ui.set_edit_octave(app.editors.CurrentTab() == EditorHost::Tab::Ornaments ? oe.octave : se.octave);
}

// Slint's key event as the editors take it.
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

void ExportWavTo(App& app, std::string path)
{
    if (Extension(path) != ".wav")
        path += ".wav";
    SetStatus(app, "Exporting " + path + "…");
    std::string error;
    app.exporting = true;
    const bool ok = app.song.ExportWav(path, app.settings.ym, SampleRate, error);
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
    bool wav;
};

void SDLCALL SaveDialogDone(void* user, const char* const* files, int)
{
    std::unique_ptr<SaveDialog> d(static_cast<SaveDialog*>(user));
    if (!files || !files[0])
        return;
    std::string path = files[0];
    App* app = d->app;
    const bool wav = d->wav;
    slint::invoke_from_event_loop([app, path, wav] {
        if (wav)
            ExportWavTo(*app, path);
        else
            SaveTo(*app, path);
    });
}
#endif

void SaveAs(App& app, bool wav)
{
#ifdef __EMSCRIPTEN__
    // into the persistent songs folder, then offered as a download
    std::string name = app.song.Path().empty() ? "Untitled" : std::filesystem::path(app.song.Path()).stem().string();
    const std::string path = std::string(web::SongsDir()) + "/" + name + (wav ? ".wav" : ".vt2");
    if (wav) {
        ExportWavTo(app, path);
    } else {
        SaveTo(app, path);
        web::Download(path);
    }
#else
    static const SDL_DialogFileFilter songFilters[] = {
        {"Vortex Tracker text module", "vt2"},
        {"ProTracker 3 module", "pt3"},
    };
    static const SDL_DialogFileFilter wavFilters[] = {{"WAV audio", "wav"}};
    std::string start = app.song.Path().empty() ? app.settings.lastFolder : app.song.Path();
    if (wav && !app.song.Path().empty())
        start = std::filesystem::path(app.song.Path()).replace_extension(".wav").string();
    SDL_ShowSaveFileDialog(&SaveDialogDone, new SaveDialog{&app, wav}, app.window, wav ? wavFilters : songFilters,
                           wav ? 1 : 2, start.empty() ? nullptr : start.c_str());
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

// Lists that start with a "none"/"default" entry, so index 0 means unset.
std::vector<std::string> WithNone(const char* none, std::vector<std::string> list)
{
    list.insert(list.begin(), none);
    return list;
}

void ShowOptions(App& app)
{
    MainWindow& ui = **app.ui;
    const OptionsData& o = ui.global<OptionsData>();
    const Settings& s = app.settings;
    const auto audio = WithNone("Default", audio::AudioDevice::DeviceNames());
    std::vector<std::string> faces;
    for (const char* f : gfx::MsdfText::FaceNames())
        faces.emplace_back(f);
    const auto ins = WithNone("None", app.midi ? app.midi->InputNames() : std::vector<std::string>{});
    const auto outs = WithNone("None", app.midi ? app.midi->OutputNames() : std::vector<std::string>{});
    std::vector<std::string> serialLabels, serialNames;
    for (const serial::PortInfo& p : serial::SerialPort::List()) {
        serialLabels.push_back(p.Label());
        serialNames.push_back(p.name);
    }
    app.serialNames = serialNames;
    const auto serial = WithNone("None", serialLabels);
    o.set_audio_devices(Strings(audio));
    o.set_faces(Strings(faces));
    std::vector<std::string> themes = editor::PatternTheme::VTThemeNames();
    themes.insert(themes.begin(), "Dark (built in)");
    o.set_themes(Strings(themes));
    o.set_theme(s.theme.empty() ? 0 : IndexOf(themes, s.theme));
    o.set_midi_inputs(Strings(ins));
    o.set_midi_outputs(Strings(outs));
    o.set_serial_ports(Strings(serial));
    o.set_audio_device(s.audioDevice.empty() ? 0 : IndexOf(audio, s.audioDevice));
    o.set_ym(s.ym);
    o.set_allocation(s.channelAllocation);
    o.set_volume(s.globalVolume);
    o.set_face(IndexOf(faces, s.face));
    o.set_cell_height(static_cast<int>(s.cellHeight));
    o.set_follow_play(s.followPlay);
    o.set_midi_input(s.midiInput.empty() ? 0 : IndexOf(ins, s.midiInput));
    o.set_midi_output(s.midiOutput.empty() ? 0 : IndexOf(outs, s.midiOutput));
    o.set_hardware_mode(s.hardwareMode);
    o.set_serial_port(s.serialPort.empty() ? 0 : IndexOf(serialNames, s.serialPort, -1) + 1);
    o.set_device_clock(slint::SharedString(std::to_string(s.deviceClock)));
    ui.set_options_visible(true);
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

void AcceptOptions(App& app)
{
    MainWindow& ui = **app.ui;
    const OptionsData& o = ui.global<OptionsData>();
    Settings& s = app.settings;
    auto pick = [](const std::shared_ptr<slint::Model<slint::SharedString>>& model, int index) {
        if (index <= 0 || !model || index >= static_cast<int>(model->row_count()))
            return std::string();
        return std::string(*model->row_data(static_cast<size_t>(index)));
    };
    const std::string audioDevice = pick(o.get_audio_devices(), o.get_audio_device());
    const bool reopenAudio = audioDevice != s.audioDevice;
    s.audioDevice = audioDevice;
    s.ym = o.get_ym();
    s.channelAllocation = o.get_allocation();
    s.globalVolume = o.get_volume();
    auto faces = o.get_faces();
    const int face = o.get_face();
    const std::string newFace =
        faces && face >= 0 && face < static_cast<int>(faces->row_count()) ? std::string(*faces->row_data(face)) : s.face;
    const bool reloadFace = newFace != s.face;
    s.face = newFace;
    s.cellHeight = static_cast<float>(o.get_cell_height());
    s.theme = pick(o.get_themes(), o.get_theme());
    s.followPlay = o.get_follow_play();
    s.midiInput = pick(o.get_midi_inputs(), o.get_midi_input());
    s.midiOutput = pick(o.get_midi_outputs(), o.get_midi_output());
    s.hardwareMode = o.get_hardware_mode();
    const int serialIndex = o.get_serial_port() - 1;
    s.serialPort = serialIndex >= 0 && serialIndex < static_cast<int>(app.serialNames.size())
                       ? app.serialNames[static_cast<size_t>(serialIndex)]
                       : std::string();
    try {
        s.deviceClock = std::stoi(std::string(o.get_device_clock()));
    } catch (...) {
    }
    s.Save();

    s.ApplyToEngine();
    ApplyTheme(app);
    app.followPlay = s.followPlay;
    if (reloadFace)
        app.text.Init(s.face.c_str());
    if (reopenAudio) {
        app.audio.Open(s.audioDevice, SampleRate, Channels,
                       [](int16_t* samples, int frames) { Song::Render(samples, frames, Channels); });
    }
    if (app.midi) {
        if (s.midiInput.empty())
            app.midi->CloseInput();
        else if (!app.midi->OpenInput(s.midiInput))
            SetStatus(app, app.midi->LastError());
        if (s.midiOutput.empty())
            app.midi->CloseOutput();
        else if (!app.midi->OpenOutput(s.midiOutput))
            SetStatus(app, app.midi->LastError());
    }
    ConfigureHardware(app);
    ui.set_options_visible(false);
    ui.invoke_focus_pattern();
    app.dirty = true;
}

void WireUi(App& app)
{
    MainWindow& ui = **app.ui;
    ui.set_version(VT_VERSION);
    ui.set_status("Open a module (File > Open, or drop one on the window). F5 plays, F6 plays the pattern, "
                  "Esc stops.");

    ApplyTheme(app);

    ui.on_quit([&app] {
        if (ConfirmDiscard(app))
            app.running = false;
    });
    ui.on_title_edited([&app](const slint::SharedString& t) {
        if (vt::VTM* m = app.song.Module(0)) {
            m->Title = std::string(t).substr(0, 32);  // the VT2/PT3 limit
            app.modified = true;
        }
    });
    ui.on_author_edited([&app](const slint::SharedString& t) {
        if (vt::VTM* m = app.song.Module(0)) {
            m->Author = std::string(t).substr(0, 32);
            app.modified = true;
        }
    });
    ui.on_save_module([&app] {
        const std::string ext = Extension(app.song.Path());
        if (app.song.Path().empty() || (ext != ".vt2" && ext != ".pt3"))
            SaveAs(app, false);
        else
            SaveTo(app, app.song.Path());
    });
    ui.on_save_module_as([&app] { SaveAs(app, false); });
    ui.on_export_wav([&app] { SaveAs(app, true); });
    ui.on_options([&app] { ShowOptions(app); });
    ui.global<OptionsData>().on_accepted([&app] { AcceptOptions(app); });
    ui.global<OptionsData>().on_cancelled([&app] {
        (*app.ui)->set_options_visible(false);
        (*app.ui)->invoke_focus_pattern();
    });
    ui.on_open_recent([&app](int i) {
        if (i >= 0 && i < static_cast<int>(app.settings.recentFiles.size()))
            OpenFile(app, std::string(app.settings.recentFiles[static_cast<size_t>(i)]));
    });
    ui.on_new_module([&app] {
        if (!ConfirmDiscard(app))
            return;
        app.song.New();
        app.modified = false;
        SongChanged(app);
    });
    ui.on_open_module([&app] {
        (void)app;  // only the desktop's dialog needs it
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
    });
    ui.on_play_module([&app] {
        app.song.PlayModule();
        (*app.ui)->set_playing(app.song.Playing());
    });
    ui.on_play_pattern([&app] {
        if (!app.song.Empty())
            app.song.PlayPattern(app.editors.Patterns().PatternIndex());
        (*app.ui)->set_playing(app.song.Playing());
    });
    ui.on_stop([&app] {
        app.song.Stop();
        (*app.ui)->set_playing(false);
        app.editors.StopFollowing();
        app.dirty = true;
    });
    ui.on_position_clicked([&app](int i) {
        app.position = i;
        app.editors.Patterns().SelectPosition(i);
        if (const vt::VTM* m = app.song.Module(0); m && i < m->Positions.Length)
            (*app.ui)->set_position_pattern(m->Positions.Value[static_cast<size_t>(i)]);
        app.dirty = true;
    });
    ui.on_position_op([&app](int op) {
        app.editors.EditPosition(static_cast<EditorHost::PositionOp>(op), app.position);
        (*app.ui)->invoke_focus_pattern();
    });
    ui.on_position_pattern_edited([&app](int pattern) { app.editors.SetPositionPattern(app.position, pattern); });
    ui.on_tab_selected([&app](int tab) {
        app.editors.SetTab(static_cast<EditorHost::Tab>(tab));
        (*app.ui)->invoke_focus_pattern();
    });
    ui.on_item_number_edited([&app](int n) {
        if (app.editors.CurrentTab() == EditorHost::Tab::Ornaments)
            app.editors.Ornaments().SetOrnamentIndex(n);
        else
            app.editors.Samples().SetSampleIndex(n);
        FieldsChanged(app);
        app.dirty = true;
    });
    ui.on_item_length_edited([&app](int n) {
        if (app.editors.CurrentTab() == EditorHost::Tab::Ornaments)
            app.editors.Ornaments().SetLength(n);
        else
            app.editors.Samples().SetLength(n);
        FieldsChanged(app);
        app.dirty = true;
    });
    ui.on_item_loop_edited([&app](int n) {
        if (app.editors.CurrentTab() == EditorHost::Tab::Ornaments)
            app.editors.Ornaments().SetLoop(n);
        else
            app.editors.Samples().SetLoop(n);
        FieldsChanged(app);
        app.dirty = true;
    });
    ui.on_octave_edited([&app](int n) {
        app.editors.Samples().SetOctave(n);
        app.editors.Ornaments().SetOctave(n);
        app.dirty = true;
    });

    EditorHost& ed = app.editors;
    ed.onRedraw = [&app] { app.dirty = true; };
    ed.onModified = [&app] { app.modified = true; };
    ed.onPosition = [&app](int position) {
        app.position = position;
        (*app.ui)->set_current_position(position);
        if (const vt::VTM* m = app.song.Module(0); m && position < m->Positions.Length)
            (*app.ui)->set_position_pattern(m->Positions.Value[static_cast<size_t>(position)]);
    };
    ed.onPositionsChanged = [&app] { PositionsChanged(app); };
    ed.onPlayStop = [&app] {
        if (app.song.Playing())
            (*app.ui)->invoke_stop();
        else
            (*app.ui)->invoke_play_module();
    };
    ed.onTabChanged = [&app](EditorHost::Tab tab) {
        (*app.ui)->set_current_tab(static_cast<int>(tab));
        FieldsChanged(app);
    };
    ed.onMessage = [&app](const std::string& m) { SetStatus(app, m); };
    ed.onFieldsChanged = [&app] { FieldsChanged(app); };
    ui.on_pattern_geometry([&app](float x, float y, float w, float h) {
        app.patternLogical = {x, y, w, h};
        app.dirty = true;
    });
    ui.on_pattern_key_pressed([&app](const slint::private_api::KeyEvent& e) {
        const editor::KeyEvent k = ToEditorKey(e);
        // the window's own keys first
        if (k.key == editor::Key::F5) {
            (*app.ui)->invoke_play_module();
            return true;
        }
        if (k.key == editor::Key::F6) {
            (*app.ui)->invoke_play_pattern();
            return true;
        }
        if (k.key == editor::Key::F8 || (k.key == editor::Key::Escape && app.song.Playing())) {
            (*app.ui)->invoke_stop();
            return true;
        }
        if (k.key == editor::Key::None)
            return false;
        app.editors.KeyDown(k);
        return true;
    });
    ui.on_pattern_key_released([&app](const slint::private_api::KeyEvent& e) {
        const editor::KeyEvent k = ToEditorKey(e);
        if (k.key == editor::Key::None)
            return false;
        app.editors.KeyUp(k);
        return true;
    });
    ui.on_pattern_pointer([&app](const slint::private_api::PointerEvent& e, float x, float y) {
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
        app.editors.Mouse(m);
    });
    ui.on_pattern_scrolled([&app](float x, float y, float, float dy) {
        editor::MouseEvent m;
        m.type = editor::MouseEvent::Type::Wheel;
        const float scale = app.platform->Adapter() ? app.platform->Adapter()->ScaleFactor() : 1.0f;
        m.x = x * scale;
        m.y = y * scale;
        m.wheelDelta = dy / 40.0f;  // the platform sends 40 px a notch
        app.editors.Mouse(m);
        return true;
    });

    if (app.midi) {
        std::vector<slint::SharedString> ins, outs;
        for (auto& n : app.midi->InputNames())
            ins.emplace_back(n);
        for (auto& n : app.midi->OutputNames())
            outs.emplace_back(n);
        ui.set_midi_inputs(std::make_shared<slint::VectorModel<slint::SharedString>>(ins));
        ui.set_midi_outputs(std::make_shared<slint::VectorModel<slint::SharedString>>(outs));
    }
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
        if (where.position != app.position && app.followPlay) {
            app.position = where.position;
            (*app.ui)->set_current_position(where.position);
        }
        app.editors.FollowPlay(where.position, where.pattern, where.line, app.followPlay);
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
            const int note = m.Data1() - 24;
            if (m.Type() == 0x90 && m.Data2() > 0)
                app.editors.MidiNoteOn(note);
            else if (m.Type() == 0x80 || (m.Type() == 0x90 && m.Data2() == 0))
                app.editors.MidiNoteOff(note);
            else if (m.Status() == 0xFA)
                (*app.ui)->invoke_play_module();
            else if (m.Status() == 0xFC)
                (*app.ui)->invoke_stop();
        });
    FollowPlayback(app);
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
    app.editors.Layout({app.patternLogical.x * scale, app.patternLogical.y * scale, app.patternLogical.w * scale,
                        app.patternLogical.h * scale},
                       std::round(app.settings.cellHeight * scale));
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
        else if (arg == "--about")
            aboutAtStart = true;
        else
            openPath = arg;
    }

#ifdef __EMSCRIPTEN__
    web::Init();
#endif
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

    try {
        app.midi = std::make_unique<midi::MidiService>();
    } catch (...) {
        app.midi.reset();
    }

    // libvt: answers on this thread, a queue from any other
    vt::AppEvents::IsOnUIThread = [] { return std::this_thread::get_id() == app.uiThread; };
    vt::AppEvents::Dispatcher = [](vt::AppEventArgs& e) { HandleAppEvent(app, e); };
    Song::InitEngine(SampleRate, Channels);
    app.settings.ApplyToEngine();
    // every play command resets the chip settings (AY::SetDefault): put ours back
    vt::WaveOutAPI::PlayContextApplied = [] { app.settings.ApplyToEngine(); };

    app.ui = MainWindow::create();
    WireUi(app);
    app.song.New();
    SongChanged(app);
    (*app.ui)->show();
    (*app.ui)->invoke_focus_pattern();

    UpdateRecent(app);
    if (app.midi) {
        if (!app.settings.midiInput.empty())
            app.midi->OpenInput(app.settings.midiInput);
        if (!app.settings.midiOutput.empty())
            app.midi->OpenOutput(app.settings.midiOutput);
    }
    const bool audioOk = app.audio.Open(app.settings.audioDevice, SampleRate, Channels,
                                        [](int16_t* samples, int frames) { Song::Render(samples, frames, Channels); });

    app.hwTransport = std::make_unique<hw::DeviceTransport>(app.midi.get());
    app.hwOut = std::make_unique<hw::HardwareOut>(*app.hwTransport);
    app.hwOut->AttachToPlayer();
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

    // after the first frame, so the window is drawn before anything can ask
    // a question
    app.afterFirstFrame = [openPath, playAtStart, startTab] {
        if (!openPath.empty())
            OpenFile(app, openPath);
        if (startTab > 0)
            app.editors.SetTab(static_cast<EditorHost::Tab>(std::clamp(startTab, 0, 2)));
        if (playAtStart)
            (*app.ui)->invoke_play_module();
    };
    if (optionsAtStart)
        ShowOptions(app);
    if (aboutAtStart)
        (*app.ui)->set_about_visible(true);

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
