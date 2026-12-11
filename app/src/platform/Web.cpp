// The browser glue of the web build (see Web.h). The JavaScript side is
// Module.vortexWeb, in app/web/vortex_pre.js.
#ifdef __EMSCRIPTEN__

#include "platform/Web.h"

#include <SDL3/SDL.h>
#include <emscripten.h>

namespace web {

namespace {
Hooks g_hooks;
} // namespace

EM_JS(void, js_web_call, (const char* fn, const char* text, int flag), {
    var w = Module['vortexWeb'];
    var f = w && w[UTF8ToString(fn)];
    if (f) f(text ? UTF8ToString(text) : "", flag);
});

EM_JS(int, js_web_open_picker, (), {
    var w = Module['vortexWeb'];
    return w ? w.openPicker() | 0 : 0;
});

EM_JS(int, js_web_pick_file, (const char* accept), {
    var w = Module['vortexWeb'];
    return w ? w.pickFile(UTF8ToString(accept)) | 0 : 0;
});

std::function<void(const std::string&)> g_picked;

bool PickFile(const std::string& accept, std::function<void(const std::string& path)> done)
{
    g_picked = std::move(done);
    return js_web_pick_file(accept.c_str()) != 0;
}

const char* DataDir() { return "/vortex"; }
const char* SongsDir() { return "/vortex/Songs"; }

void Init()
{
    // keys from the focused canvas only: the page's buttons and file picker
    // keep the keyboard (SDL's default is the whole window)
    SDL_SetHint(SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT, "#canvas");
    js_web_call("started", "", 0);
}

void SetHooks(Hooks hooks) { g_hooks = std::move(hooks); }

bool ShowOpenDialog() { return js_web_open_picker() != 0; }
void Download(const std::string& path) { js_web_call("download", path.c_str(), 0); }
void SyncFS() { js_web_call("sync", "", 0); }
void SetModified(bool modified)
{
    static int last = -1;
    if (last == static_cast<int>(modified))
        return;
    last = modified;
    js_web_call("setModified", "", modified ? 1 : 0);
}

EM_JS(int, js_web_confirm, (const char* text), { return window.confirm(UTF8ToString(text)) ? 1 : 0; });

bool Confirm(const std::string& text) { return js_web_confirm(text.c_str()) != 0; }

void SetStatus(const std::string& text, bool error) { js_web_call("setStatus", text.c_str(), error ? 1 : 0); }
void Message(const std::string& text) { js_web_call("message", text.c_str(), 0); }

} // namespace web

// Called by the page (vortex_pre.js).

extern "C" EMSCRIPTEN_KEEPALIVE void vt_web_open_file(const char* path)
{
    if (path && *path && web::g_hooks.openFile)
        web::g_hooks.openFile(path);
}

extern "C" EMSCRIPTEN_KEEPALIVE void vt_web_picked_file(const char* path)
{
    if (path && *path && web::g_picked)
        web::g_picked(path);
}

extern "C" EMSCRIPTEN_KEEPALIVE const char* vt_web_song_path()
{
    static std::string path;
    path = web::g_hooks.songPath ? web::g_hooks.songPath() : std::string();
    return path.c_str();
}

extern "C" EMSCRIPTEN_KEEPALIVE void vt_web_midi_ready()
{
    if (web::g_hooks.midiReady)
        web::g_hooks.midiReady();
}

#endif // __EMSCRIPTEN__
