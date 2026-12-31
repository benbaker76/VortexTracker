# The editors' models, tested without SDL, Slint or GL.
#
# app/CMakeLists.txt adds this directory (add_subdirectory(tests)); a build
# of libvt and this directory alone works too.

set(VT_APP_SRC ${CMAKE_CURRENT_SOURCE_DIR}/../src)

add_executable(pattern_editor_tests
    pattern_editor_tests.cpp
    ${VT_APP_SRC}/editor/PatternEditor.cpp
    ${VT_APP_SRC}/editor/SamOrnCommon.cpp)
target_include_directories(pattern_editor_tests PRIVATE ${VT_APP_SRC})
target_link_libraries(pattern_editor_tests PRIVATE vt::vt)
target_compile_features(pattern_editor_tests PRIVATE cxx_std_20)
if(MSVC)
    target_compile_options(pattern_editor_tests PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(pattern_editor_tests PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(pattern_editor_tests PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_test(NAME pattern_editor_tests COMMAND pattern_editor_tests)

# the sample/ornament editors' and the hardware output's suites
include(${CMAKE_CURRENT_SOURCE_DIR}/sample_ornament.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/hardware_out.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/plugins.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/exporters.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/rich_info.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/midi_import.cmake)
