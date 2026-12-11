# libvt: the Vortex Tracker player, AY/YM emulation and module formats.
#
# No windowing, no audio device and no UI: the application pulls rendered
# samples from it (see vt/WaveOutAPI.h) and drives MIDI and plugins through
# its callbacks. Builds alone, so the tests and the golden checks need
# nothing else.

cmake_minimum_required(VERSION 3.24)
project(libvt LANGUAGES CXX)

file(GLOB_RECURSE LIBVT_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)
file(GLOB_RECURSE LIBVT_HEADERS CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/include/vt/*.h)

add_library(vt STATIC ${LIBVT_SOURCES} ${LIBVT_HEADERS})
add_library(vt::vt ALIAS vt)
target_include_directories(vt PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
                              PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(vt PUBLIC cxx_std_20)
set_target_properties(vt PROPERTIES CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)
target_link_libraries(vt PUBLIC Threads::Threads)

if(MSVC)
    target_compile_options(vt PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(vt PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(vt PRIVATE -Wall -Wextra -Wno-unused-parameter)
    # The synthesis is checked sample for sample against the C# library.
    # Keep the compiler from fusing a*b+c into one FMA, which rounds
    # differently (Clang does it by default on ARM64).
    target_compile_options(vt PRIVATE -ffp-contract=off)
endif()

# ---------------------------------------------------------------------------
# vtcli: loads a module, renders it to WAV and dumps it as .vt2 text. The
# golden checks (tools/golden) compare its output with the C# library's.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tools/vtcli.cpp)
    add_executable(vtcli tools/vtcli.cpp)
    target_link_libraries(vtcli PRIVATE vt::vt)
endif()
