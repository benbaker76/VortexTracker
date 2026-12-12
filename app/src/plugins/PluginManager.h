// Plugins (docs/PLAN.md, "Plugins"): the registry of built-in plugins, the
// native ones found in a plugins folder, the VtHost the plugins call, and the
// panels they describe.
//
// Everything here runs on the UI thread except the Post* functions, which
// the audio thread, libvt's event worker and the MIDI poll may call: events
// are queued and handed to the plugins in Pump().
//
// The tracker is reached only through PluginHostServices (filled in by the
// app), and native libraries only through NativeLoader (SDL_LoadObject in
// the app, a fake in the tests), so this builds without SDL, Slint or GL.
#pragma once

#include "../../plugin-sdk/vt_plugin.h"

#include <vt/Ornament.h>
#include <vt/Pattern.h>
#include <vt/Sample.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace vt {
struct PlaybackEventArgs;
class RegisterEventArgs;
} // namespace vt

namespace plugins {

// What the plugins may do to the tracker. Any member may be left empty: the
// host function then fails (returns 0) or does nothing.
struct PluginHostServices {
    std::function<VtSelection()> selection;
    std::function<void(VtEditTarget target, int index)> select;  // show it in its editor

    std::function<bool(int chip, int index, vt::Ornament& out)> readOrnament;
    // undoable: one step in the ornament editor's undo (the plugin asked
    // for a snapshot first).
    std::function<bool(int chip, int index, const vt::Ornament& value, bool undoable)> writeOrnament;
    std::function<bool(int chip, int index, vt::Sample& out)> readSample;
    std::function<bool(int chip, int index, const vt::Sample& value, bool undoable)> writeSample;
    std::function<int(int chip, int pattern)> patternLength;  // 0 = no such pattern
    std::function<bool(int chip, int pattern, int line, vt::Line& out)> readPatternLine;
    std::function<bool(int chip, int pattern, int first, const std::vector<vt::Line>& lines, bool undoable)>
        writePatternLines;

    std::function<void(const vt::Ornament& ornament, int note, int sample)> previewOrnament;
    std::function<void(const vt::Sample& sample, int note)> previewSample;
    std::function<void(int note, int sample, int ornament)> previewNote;
    std::function<void()> previewStop;

    std::function<void(const std::string& message)> status;
    std::function<void(const uint8_t* bytes, size_t count)> midiSend;

    // Plugin `index` has a new UI: Describe() it again and refresh its panel
    // if it is shown. Called after the plugin call that caused it returns.
    std::function<void(int index)> uiChanged;

    // A plugin's own settings, by plugin name: get returns false if `key`
    // isn't set; set with value null removes it.
    std::function<bool(const std::string& plugin, const std::string& key, std::string& value)> getSetting;
    std::function<void(const std::string& plugin, const std::string& key, const char* value)> setSetting;
    // VtHost.command: false if there's no such command
    std::function<bool(const std::string& name, int chip)> command;
};

// Shared libraries. open returns null on failure (error set).
struct NativeLoader {
    std::function<void*(const std::string& path, std::string& error)> open;
    std::function<void*(void* library, const char* symbol)> symbol;
    std::function<void(void* library)> close;
    explicit operator bool() const { return open && symbol && close; }
};

// SDL_LoadObject / SDL_LoadFunction / SDL_UnloadObject (SdlLoader.cpp);
// empty on Emscripten, where there are only built-ins.
NativeLoader SdlNativeLoader();
// The shared-library extension of this platform: ".dll", ".dylib", ".so".
const char* NativeExtension();

// A panel, described: what the plugin's VtUi said, copied.
struct UiParam {
    VtParamKind kind = VT_PARAM_LABEL;
    bool enabled = true;
    bool side = false;       // VT_PARAM_SIDE
    bool separator = false;  // VT_PARAM_SEPARATOR
    std::string label;
    double min = 0, max = 0, step = 1, value = 0;
    std::string text;
    std::vector<std::string> options;  // CHOICE; KEYBOARD marks; GRID cells; LABEL swatch

    bool operator==(const UiParam&) const = default;
};

struct PluginUi {
    std::string title;
    std::vector<UiParam> params;
    std::string preview;
};

struct PluginInfo {
    std::string name, version, author, description;
    VtPluginType type = VT_PLUGIN_STANDARD;
    bool builtin = true;
    std::string path;     // native: the library
    bool enabled = false; // has an instance
    bool panelOpen = false;
};

// "Standard", "Sample editor", "Ornament editor", "Pattern editor", "Utility".
const char* TypeName(VtPluginType type);

// vt <-> C ABI copies.
void ToC(const vt::Ornament& in, VtOrnament& out);
void FromC(const VtOrnament& in, vt::Ornament& out);
void ToC(const vt::Sample& in, VtSample& out);
void FromC(const VtSample& in, vt::Sample& out);
void ToC(const vt::Line& in, VtPatternLine& out);
void FromC(const VtPatternLine& in, vt::Line& out);

class PluginManager {
public:
    explicit PluginManager(PluginHostServices services, NativeLoader loader = {});
    ~PluginManager();
    PluginManager(const PluginManager&) = delete;
    PluginManager& operator=(const PluginManager&) = delete;

    // A built-in: its entry is called now. false if it refused the ABI or
    // its name is taken.
    bool RegisterBuiltin(VtPluginEntryFn entry);
    // The bundled ones: OrGen, Logger and YmPlayer.
    void RegisterBuiltins();
    // Loads every native library in `folder` (not recursive) that exports
    // vt_plugin_entry. Returns how many were added; the failures are in
    // `errors` ("file: why"). Nothing without a loader.
    int Discover(const std::string& folder, std::vector<std::string>* errors = nullptr);
    // Adds one library (Discover's step).
    bool LoadNative(const std::string& path, std::string& error);

    int Count() const { return static_cast<int>(plugins_.size()); }
    const PluginInfo& Info(int index) const { return plugins_[static_cast<size_t>(index)]->info; }
    int Find(const std::string& name) const;  // -1 if none

    // Enabled = has an instance (create / destroy).
    bool SetEnabled(int index, bool on);
    bool Enabled(int index) const { return Info(index).enabled; }
    // For the settings: the names of the enabled plugins, and setting them
    // (names that aren't there are kept in the list for a later session).
    std::vector<std::string> EnabledNames() const;
    void SetEnabledNames(const std::vector<std::string>& names);
    static std::string JoinNames(const std::vector<std::string>& names);  // "a;b"
    static std::vector<std::string> SplitNames(const std::string& joined);

    // The panel (enabled plugins that describe one).
    bool HasPanel(int index) const;
    void OpenPanel(int index);   // PANEL_OPENED, then uiChanged
    void ClosePanel(int index);  // PANEL_CLOSED
    bool Describe(int index, PluginUi& out);
    void ParamChanged(int index, int param, double value, const std::string& text = {});
    void Button(int index, int param);

    // Events. The Post* functions are thread-safe and cheap when no plugin
    // wants the event (WantedEvents()).
    uint32_t WantedEvents() const { return wanted_.load(std::memory_order_relaxed); }
    void PostPlayback(const vt::PlaybackEventArgs& e);
    void PostRegisters(const vt::RegisterEventArgs& e);
    void PostMidi(const uint8_t* bytes, size_t count, double timestamp);
    void Post(VtEventType type);  // SONG_CHANGED, PLAY_STARTED, PLAY_STOPPED
    // UI thread, once a frame: hands the queued events to the plugins.
    void Pump();

    // The table the plugins get (exposed for the tests).
    const VtHost* Host() const { return &host_; }

private:
    struct Plugin {
        PluginInfo info;
        const VtPlugin* table = nullptr;
        void* library = nullptr;
        VtInstance* instance = nullptr;
        uint32_t mask = 0;
        bool dirty = false;
    };
    struct PendingSnapshot {
        uint32_t target;
        int chip, index;
    };

    bool add(const VtPlugin* table, bool builtin, const std::string& path, void* library, std::string& error);
    void destroy(Plugin& p);
    void deliver(Plugin& p, const VtEvent& e);
    void flushDirty();
    void updateWanted();
    void post(const VtEvent& e);
    Plugin* byInstance(VtInstance* instance);
    bool takeSnapshot(uint32_t target, int chip, int index);

    // the VtHost functions
    static PluginManager& self(const VtHost* host);
    static void VT_PLUGIN_CALL hGetSelection(const VtHost*, VtSelection*);
    static void VT_PLUGIN_CALL hSelect(const VtHost*, uint32_t, int32_t);
    static int32_t VT_PLUGIN_CALL hReadOrnament(const VtHost*, int32_t, int32_t, VtOrnament*);
    static int32_t VT_PLUGIN_CALL hWriteOrnament(const VtHost*, int32_t, int32_t, const VtOrnament*);
    static int32_t VT_PLUGIN_CALL hReadSample(const VtHost*, int32_t, int32_t, VtSample*);
    static int32_t VT_PLUGIN_CALL hWriteSample(const VtHost*, int32_t, int32_t, const VtSample*);
    static int32_t VT_PLUGIN_CALL hPatternLength(const VtHost*, int32_t, int32_t);
    static int32_t VT_PLUGIN_CALL hReadPatternLines(const VtHost*, int32_t, int32_t, int32_t, int32_t, VtPatternLine*);
    static int32_t VT_PLUGIN_CALL hWritePatternLines(const VtHost*, int32_t, int32_t, int32_t, int32_t,
                                                     const VtPatternLine*);
    static void VT_PLUGIN_CALL hSnapshot(const VtHost*, uint32_t, int32_t, int32_t);
    static void VT_PLUGIN_CALL hPreviewOrnament(const VtHost*, const VtOrnament*, int32_t, int32_t);
    static void VT_PLUGIN_CALL hPreviewSample(const VtHost*, const VtSample*, int32_t);
    static void VT_PLUGIN_CALL hPreviewNote(const VtHost*, int32_t, int32_t, int32_t);
    static void VT_PLUGIN_CALL hPreviewStop(const VtHost*);
    static void VT_PLUGIN_CALL hStatus(const VtHost*, const char*);
    static void VT_PLUGIN_CALL hMidiSend(const VtHost*, const uint8_t*, uint32_t);
    static void VT_PLUGIN_CALL hSetEventMask(const VtHost*, VtInstance*, uint32_t);
    static void VT_PLUGIN_CALL hUiChanged(const VtHost*, VtInstance*);
    static int32_t VT_PLUGIN_CALL hGetSetting(const VtHost*, VtInstance*, const char*, char*, uint32_t);
    static void VT_PLUGIN_CALL hSetSetting(const VtHost*, VtInstance*, const char*, const char*);
    static int32_t VT_PLUGIN_CALL hCommand(const VtHost*, const char*, int32_t);

    PluginHostServices services_;
    NativeLoader loader_;
    VtHost host_{};
    std::vector<std::unique_ptr<Plugin>> plugins_;
    std::vector<std::string> enabledNames_;  // incl. names not (yet) present
    std::vector<PendingSnapshot> snapshots_;
    Plugin* creating_ = nullptr;  // inside its create(): its instance isn't known yet
    std::atomic<uint32_t> wanted_{0};
    std::mutex queueMutex_;
    std::deque<VtEvent> queue_;
};

} // namespace plugins

// The bundled plugins' entries (plugins/builtin).
extern "C" {
const VtPlugin* VT_PLUGIN_CALL vt_builtin_orgen_entry(const VtHost* host, uint32_t abi);
const VtPlugin* VT_PLUGIN_CALL vt_builtin_logger_entry(const VtHost* host, uint32_t abi);
const VtPlugin* VT_PLUGIN_CALL vt_builtin_ymplayer_entry(const VtHost* host, uint32_t abi);
}
