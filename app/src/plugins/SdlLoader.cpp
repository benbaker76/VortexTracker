// The native-plugin loader of the app: SDL's shared-object functions. Kept
// apart from PluginManager.cpp so the tests build without SDL. None on the
// web: there are only the built-in plugins there.
#include "plugins/PluginManager.h"

#ifndef __EMSCRIPTEN__
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_loadso.h>
#endif

namespace plugins {

NativeLoader SdlNativeLoader()
{
    NativeLoader l;
#ifndef __EMSCRIPTEN__
    l.open = [](const std::string& path, std::string& error) -> void* {
        SDL_SharedObject* so = SDL_LoadObject(path.c_str());
        if (!so)
            error = SDL_GetError();
        return so;
    };
    l.symbol = [](void* lib, const char* name) -> void* {
        return reinterpret_cast<void*>(SDL_LoadFunction(static_cast<SDL_SharedObject*>(lib), name));
    };
    l.close = [](void* lib) { SDL_UnloadObject(static_cast<SDL_SharedObject*>(lib)); };
#endif
    return l;
}

} // namespace plugins
