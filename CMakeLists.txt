cmake_minimum_required(VERSION 3.24)

# A macOS build runs back to Big Sur; universal unless told otherwise.
if(CMAKE_HOST_APPLE AND NOT CMAKE_SYSTEM_NAME AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET 11.0 CACHE STRING "Minimum macOS")
endif()
if(CMAKE_HOST_APPLE AND NOT CMAKE_SYSTEM_NAME AND NOT CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "macOS architectures")
endif()

project(VortexTracker VERSION 3.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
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
