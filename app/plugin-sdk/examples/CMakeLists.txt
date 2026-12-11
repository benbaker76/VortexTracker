# Builds hello_plugin as a native Vortex Tracker plugin:
#
#   cmake -S app/plugin-sdk/examples -B build-hello && cmake --build build-hello
#
# then copy the library (hello_plugin.dll / .so / .dylib) into the tracker's plugins folder. Any C compiler
# will do; the plugin needs nothing but vt_plugin.h.
cmake_minimum_required(VERSION 3.16)
project(hello_plugin C)

add_library(hello_plugin MODULE hello_plugin.c)
target_include_directories(hello_plugin PRIVATE ${CMAKE_CURRENT_LIST_DIR}/..)
# only vt_plugin_entry is exported
set_target_properties(hello_plugin PROPERTIES
    C_VISIBILITY_PRESET hidden
    PREFIX "")
if(APPLE)
    set_target_properties(hello_plugin PROPERTIES SUFFIX ".dylib")
    # a universal binary: the tracker on Apple silicon and Intel both load it
    set_target_properties(hello_plugin PROPERTIES OSX_ARCHITECTURES "arm64;x86_64")
endif()
