cmake_minimum_required(VERSION 3.24)

# A macOS build runs back to Big Sur. It is for the building Mac's own
# architecture: Slint's Rust half is built by Corrosion, which makes one
# target only, so a universal build (CMAKE_OSX_ARCHITECTURES "arm64;x86_64")
# needs a prebuilt universal Slint (CMAKE_PREFIX_PATH).
if(CMAKE_HOST_APPLE AND NOT CMAKE_SYSTEM_NAME AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET 11.0 CACHE STRING "Minimum macOS")
endif()

project(VortexTracker VERSION 3.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

if(EMSCRIPTEN)
    # Emscripten's default throws but compiles every catch away, so a
    # try/catch (the MIDI import's ini parsing, the module loaders) ends in an
    # uncaught WebAssembly.Exception. Wasm exceptions, as Slint's library uses.
    add_compile_options(-fwasm-exceptions)
    add_link_options(-fwasm-exceptions)
endif()

option(VT_BUILD_APP "Build the tracker (SDL3, OpenGL, Slint, RtMidi)" ON)
option(VT_BUILD_TESTS "Build libvt's tests and the golden checks" ${PROJECT_IS_TOP_LEVEL})

# ---------------------------------------------------------------------------
# libvt: the player, the chip emulation and the module formats. No UI, no
# audio device; the app links it like any other library.
if(VT_BUILD_TESTS)
    enable_testing()
endif()

add_subdirectory(libvt)

if(VT_BUILD_APP)
    add_subdirectory(app)
endif()
