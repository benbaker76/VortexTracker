# The tracker: an SDL3 window with an OpenGL context, Slint drawn into it
# with Slint's software renderer, the pattern editor drawn with OpenGL
# (MSDF text), audio through SDL3 and MIDI through RtMidi.

set(VT_ROOT ${PROJECT_SOURCE_DIR})

# ---------------------------------------------------------------------------
# SDL3, from the submodule, linked in statically.
if(NOT EXISTS ${VT_ROOT}/third_party/SDL/CMakeLists.txt)
    message(FATAL_ERROR "third_party/SDL is empty -- run: git submodule update --init --recursive")
endif()
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
set(SDL_X11_XTEST OFF CACHE BOOL "" FORCE)
add_subdirectory(${VT_ROOT}/third_party/SDL ${CMAKE_BINARY_DIR}/third_party/SDL EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------------------
# RtMidi, from the submodule: WinMM, CoreMIDI, ALSA (and JACK if present),
# and Web MIDI under Emscripten.
set(RTMIDI_BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
set(RTMIDI_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(RTMIDI_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(RTMIDI_API_JACK OFF CACHE BOOL "" FORCE)
add_subdirectory(${VT_ROOT}/third_party/rtmidi ${CMAKE_BINARY_DIR}/third_party/rtmidi EXCLUDE_FROM_ALL)
if(EMSCRIPTEN)
    # RtMidi's CMake knows no Emscripten; its Web MIDI backend is behind this
    target_compile_definitions(rtmidi PRIVATE __WEB_MIDI_API__)
endif()

# ---------------------------------------------------------------------------
# Slint (cmake/Slint.cmake: an installed package, or fetched and built).
include(${VT_ROOT}/cmake/Slint.cmake)

# ---------------------------------------------------------------------------
# The program.
file(GLOB_RECURSE VT_APP_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.h)

add_executable(VortexTracker WIN32 MACOSX_BUNDLE ${VT_APP_SOURCES})
target_include_directories(VortexTracker PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/resources)
target_compile_definitions(VortexTracker PRIVATE
    VT_VERSION="${PROJECT_VERSION}")

# the light style, as the original (WinForms on Windows): the editors are dark
# fluent, light or dark as Options' Window Theme says (MainWindow.dark sets
# Palette.color-scheme): the menu bar and default text follow it
set_property(GLOBAL PROPERTY SLINT_STYLE fluent)
slint_target_sources(VortexTracker ui/main.slint)

target_link_libraries(VortexTracker PRIVATE
    vt::vt
    SDL3::SDL3-static
    rtmidi
    Slint::Slint)

if(MSVC)
    target_compile_options(VortexTracker PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(VortexTracker PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(VortexTracker PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

if(EMSCRIPTEN)
    # WebGL 2, the page (shell, IndexedDB, AudioWorklet, Web MIDI): app/web
    include(${CMAKE_CURRENT_SOURCE_DIR}/web/VortexWeb.cmake)
elseif(APPLE)
    set_target_properties(VortexTracker PROPERTIES
        MACOSX_BUNDLE_GUI_IDENTIFIER uk.rustypixels.vortextracker
        MACOSX_BUNDLE_BUNDLE_NAME "Vortex Tracker"
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION})
elseif(MINGW)
    # the C++ runtime goes into the exe, so it runs with nothing beside it
    target_link_options(VortexTracker PRIVATE -static)
endif()

# ---------------------------------------------------------------------------
# The executable's icon, as each system wants it (tools/icons/make_icons.py
# makes them from the original's artwork). The window icon at run time is
# app/resources/WindowIcon.h, set with SDL_SetWindowIcon.
if(WIN32)
    set(VT_ICO "${CMAKE_CURRENT_SOURCE_DIR}/platform/windows/VortexTracker.ico")
    configure_file(platform/windows/VortexTracker.rc.in "${CMAKE_CURRENT_BINARY_DIR}/VortexTracker.rc" @ONLY)
    target_sources(VortexTracker PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/VortexTracker.rc")
    # CMake doesn't scan .rc files: the icon in the build graph, or it's never rebuilt
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/VortexTracker.rc" PROPERTIES OBJECT_DEPENDS "${VT_ICO}")
elseif(APPLE AND NOT EMSCRIPTEN)
    set(VT_ICNS "${CMAKE_CURRENT_SOURCE_DIR}/platform/macos/VortexTracker.icns")
    target_sources(VortexTracker PRIVATE "${VT_ICNS}")
    set_source_files_properties("${VT_ICNS}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(VortexTracker PROPERTIES MACOSX_BUNDLE_ICON_FILE VortexTracker.icns)
elseif(UNIX AND NOT EMSCRIPTEN)
    # the launcher and its icon, for `cmake --install`
    include(GNUInstallDirs)
    install(TARGETS VortexTracker RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    # the program finds its data beside itself
    install(DIRECTORY data/ DESTINATION ${CMAKE_INSTALL_BINDIR}/data)
    install(FILES platform/linux/vortextracker.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    foreach(size 16 32 48 64 128 256 512)
        install(FILES platform/linux/icons/${size}x${size}.png
                DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps
                RENAME vortextracker.png)
    endforeach()
endif()

# The original's sample/ornament library and demo songs, beside the program
# (in the bundle's Resources on macOS; packed into the page on the web).
if(EMSCRIPTEN)
    target_link_options(VortexTracker PRIVATE "SHELL:--preload-file \"${CMAKE_CURRENT_SOURCE_DIR}/data@/data\"")
elseif(APPLE)
    add_custom_command(TARGET VortexTracker POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${CMAKE_CURRENT_SOURCE_DIR}/data"
                "$<TARGET_BUNDLE_CONTENT_DIR:VortexTracker>/Resources/data" VERBATIM)
else()
    add_custom_command(TARGET VortexTracker POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${CMAKE_CURRENT_SOURCE_DIR}/data"
                "$<TARGET_FILE_DIR:VortexTracker>/data" VERBATIM)
endif()

# ---------------------------------------------------------------------------
# The editors' tests: their models build without SDL, Slint or GL.
if(VT_BUILD_TESTS AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt AND NOT EMSCRIPTEN)
    add_subdirectory(tests)
    include(${CMAKE_CURRENT_SOURCE_DIR}/tools/vtimport.cmake)
endif()

# ---- packages (cpack): the program with its data folder and the notices --------
# Windows: a ZIP of VortexTracker.exe beside data/; Linux: a TGZ of the
# install tree (bin/, share/applications, the icons); macOS: a DMG of the
# bundle (its data is inside it). Not for the web, whose page is the package.
if(NOT EMSCRIPTEN)
    if(WIN32)
        install(TARGETS VortexTracker RUNTIME DESTINATION .)
        install(DIRECTORY data/ DESTINATION data)
        install(FILES ../README.md ../THIRD-PARTY.md DESTINATION .)
        set(CPACK_GENERATOR ZIP)
    elseif(APPLE)
        install(TARGETS VortexTracker BUNDLE DESTINATION .)
        install(FILES ../README.md ../THIRD-PARTY.md DESTINATION .)
        set(CPACK_GENERATOR DragNDrop)
    else()
        install(FILES ../README.md ../THIRD-PARTY.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
        set(CPACK_GENERATOR TGZ)
    endif()
    set(CPACK_PACKAGE_NAME "VortexTracker")
    set(CPACK_PACKAGE_VENDOR "Vortex Tracker")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Vortex Tracker: an AY-3-8910 / YM2149 music tracker")
    set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
    if(APPLE)
        if(CMAKE_OSX_ARCHITECTURES MATCHES ";")
            set(CPACK_SYSTEM_NAME macos-universal)
        elseif(CMAKE_OSX_ARCHITECTURES)
            set(CPACK_SYSTEM_NAME macos-${CMAKE_OSX_ARCHITECTURES})
        else()
            set(CPACK_SYSTEM_NAME macos-${CMAKE_SYSTEM_PROCESSOR})
        endif()
    elseif(WIN32)
        set(CPACK_SYSTEM_NAME windows-x64)
    else()
        set(CPACK_SYSTEM_NAME linux-${CMAKE_SYSTEM_PROCESSOR})
    endif()
    set(CPACK_PACKAGE_FILE_NAME "VortexTracker-${PROJECT_VERSION}-${CPACK_SYSTEM_NAME}")
    set(CPACK_STRIP_FILES ON)
    include(CPack)
endif()
