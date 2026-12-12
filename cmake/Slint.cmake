# Slint, the UI toolkit.
#
# A prebuilt Slint is used when one is found (find_package honours
# CMAKE_PREFIX_PATH and Slint_DIR), e.g.
#
#     cmake -B build -DCMAKE_PREFIX_PATH=/path/to/slint/install/v1.19.0/linux-x86_64-static
#
# Otherwise Slint is fetched and built from source (needs Rust/cargo), with
# only what the app uses: the software renderer, no winit/Qt backends (the
# window is SDL's), and embedded resources so nothing is read from the build
# machine at run time.

set(VT_SLINT_VERSION "1.19.0" CACHE STRING "Slint release to fetch when none is installed")

find_package(Slint ${VT_SLINT_VERSION} QUIET)
if(Slint_FOUND)
    message(STATUS "Slint: using the installed package (${Slint_DIR})")
else()
    message(STATUS "Slint: not installed; fetching v${VT_SLINT_VERSION} and building it (cargo)")
    include(FetchContent)
    set(SLINT_FEATURE_RENDERER_SOFTWARE ON CACHE BOOL "" FORCE)
    set(SLINT_FEATURE_RENDERER_FEMTOVG OFF CACHE BOOL "" FORCE)
    set(SLINT_FEATURE_BACKEND_WINIT OFF CACHE BOOL "" FORCE)
    set(SLINT_FEATURE_BACKEND_QT OFF CACHE BOOL "" FORCE)
    set(SLINT_FEATURE_INTERPRETER OFF CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(Slint
        GIT_REPOSITORY https://github.com/slint-ui/slint.git
        GIT_TAG v${VT_SLINT_VERSION}
        GIT_SHALLOW TRUE
        PATCH_COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_LIST_DIR}/SlintPatch.cmake
        UPDATE_DISCONNECTED TRUE
        SOURCE_SUBDIR api/cpp)
    FetchContent_MakeAvailable(Slint)
endif()

get_target_property(_vt_slint_features Slint::Slint SLINT_ENABLED_FEATURES)
if(NOT "RENDERER_SOFTWARE" IN_LIST _vt_slint_features)
    message(FATAL_ERROR "This Slint has no software renderer (features: ${_vt_slint_features}). "
                        "The tracker draws Slint into an SDL/OpenGL window with it.")
endif()

# Fonts and images go into the binary: the web build has no files to read,
# and a desktop install has nothing beside the program to find.
set(DEFAULT_SLINT_EMBED_RESOURCES "embed-files" CACHE STRING "" FORCE)

# A static Slint finds the system's fonts through fontconfig on Linux, and
# says nothing of it: hang it on Slint's own target so it links after it.
if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    # GLOBAL: a fetched Slint's target lives in another directory scope
    find_package(Fontconfig REQUIRED GLOBAL)
    foreach(_t Slint::slint_cpp Slint::Slint)
        if(TARGET ${_t})
            get_target_property(_real ${_t} ALIASED_TARGET)
            if(NOT _real)
                set(_real ${_t})
            endif()
            set_property(TARGET ${_real} APPEND PROPERTY INTERFACE_LINK_LIBRARIES Fontconfig::Fontconfig)
            break()
        endif()
    endforeach()
endif()

# Rust's standard library calls ntdll directly (NtReadFile etc.) since
# Rust 1.80; a static Slint doesn't say so.
if(WIN32)
    foreach(_t Slint::slint_cpp Slint::Slint)
        if(TARGET ${_t})
            get_target_property(_real ${_t} ALIASED_TARGET)
            if(NOT _real)
                set(_real ${_t})
            endif()
            set_property(TARGET ${_real} APPEND PROPERTY INTERFACE_LINK_LIBRARIES ntdll)
            break()
        endif()
    endforeach()
endif()
