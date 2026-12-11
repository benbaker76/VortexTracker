# The web (Emscripten) build of the tracker, included by app/CMakeLists.txt
# inside if(EMSCRIPTEN).
#
#   source ~/emsdk/emsdk_env.sh
#   emcmake cmake -G Ninja -B build-web -DCMAKE_BUILD_TYPE=Release
#   cmake --build build-web   -> build-web/app/VortexTracker.html + .js + .wasm
#
# Serve the three files from any static web server (python3 -m http.server):
# no special headers are needed. Single-threaded (no pthreads, so no
# COOP/COEP), no ASYNCIFY: main hands the frame to emscripten_set_main_loop.
# WebGL 2 is OpenGL ES 3.0 and the page's canvas is the window. The page is
# web/shell.html; its script, web/vortex_pre.js, mounts the persistent
# IndexedDB folder (/vortex) before main, makes the AudioWorklet output and
# asks for Web MIDI on the first user gesture (src/platform/Web.h).

set(VT_WEB_DIR ${CMAKE_CURRENT_LIST_DIR})

set(VT_WEB_EXPORTS
    _main _malloc _free
    _vt_web_audio_render _vt_web_open_file _vt_web_picked_file _vt_web_song_path _vt_web_midi_ready
    _rtmidi_onMidiMessageProc)      # RtMidi's Web MIDI input calls it through ccall
list(JOIN VT_WEB_EXPORTS "," _vt_web_exports)

set(VT_WEB_RUNTIME
    FS IDBFS ENV ccall cwrap HEAPF32 HEAPU8 UTF8ToString stringToUTF8 lengthBytesUTF8
    addRunDependency removeRunDependency)
list(JOIN VT_WEB_RUNTIME "," _vt_web_runtime)

target_link_options(VortexTracker PRIVATE
    -sMAX_WEBGL_VERSION=2 -sMIN_WEBGL_VERSION=2
    -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=64MB -sSTACK_SIZE=2MB
    -sFORCE_FILESYSTEM=1 -lidbfs.js
    -sENVIRONMENT=web
    "-sEXPORTED_FUNCTIONS=${_vt_web_exports}"
    "-sEXPORTED_RUNTIME_METHODS=${_vt_web_runtime}"
    --shell-file ${VT_WEB_DIR}/shell.html
    --pre-js ${VT_WEB_DIR}/vortex_pre.js)
set_property(TARGET VortexTracker APPEND PROPERTY LINK_DEPENDS
    ${VT_WEB_DIR}/shell.html ${VT_WEB_DIR}/vortex_pre.js)
set_target_properties(VortexTracker PROPERTIES SUFFIX ".html")
