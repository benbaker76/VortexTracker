# The plugin manager, the built-in plugins and the C example plugin, tested
# with a fake host: no SDL, Slint or GL. Included from
# app/tests/CMakeLists.txt (needs the vt::vt target).

set(VT_PLUG_SRC ${CMAKE_CURRENT_LIST_DIR}/../src)
set(VT_PLUG_SDK ${CMAKE_CURRENT_LIST_DIR}/../plugin-sdk)

enable_language(C)

# the example, as a real shared library (loaded with dlopen on POSIX)
add_library(hello_plugin MODULE ${VT_PLUG_SDK}/examples/hello_plugin.c)
target_include_directories(hello_plugin PRIVATE ${VT_PLUG_SDK})
set_target_properties(hello_plugin PROPERTIES C_VISIBILITY_PRESET hidden PREFIX "")

add_executable(plugins_tests
    ${CMAKE_CURRENT_LIST_DIR}/plugins_tests.cpp
    ${VT_PLUG_SRC}/plugins/PluginManager.cpp
    ${VT_PLUG_SRC}/plugins/builtin/OrGen.cpp
    ${VT_PLUG_SRC}/plugins/builtin/Logger.cpp
    ${VT_PLUG_SRC}/plugins/builtin/YmPlayer.cpp
    ${VT_PLUG_SRC}/serial/SerialPort.cpp
    # the example linked in too, behind a fake loader
    ${VT_PLUG_SDK}/examples/hello_plugin.c)
target_include_directories(plugins_tests PRIVATE ${VT_PLUG_SRC} ${VT_PLUG_SDK})
target_link_libraries(plugins_tests PRIVATE vt::vt ${CMAKE_DL_LIBS})
target_compile_features(plugins_tests PRIVATE cxx_std_20)
add_dependencies(plugins_tests hello_plugin)
target_compile_definitions(plugins_tests PRIVATE HELLO_PLUGIN_PATH="$<TARGET_FILE:hello_plugin>")
if(MSVC)
    target_compile_options(plugins_tests PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(plugins_tests PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(plugins_tests PRIVATE -Wall -Wextra -Wno-unused-parameter)
    target_compile_options(hello_plugin PRIVATE -Wall -Wextra -pedantic)
endif()

add_test(NAME plugins_tests COMMAND plugins_tests)
