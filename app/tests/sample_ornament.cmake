# The sample and ornament editors' models, tested without SDL, Slint or GL.
# Included from app/tests/CMakeLists.txt (needs the vt::vt target).

set(VT_SO_SRC ${CMAKE_CURRENT_LIST_DIR}/../src)

add_executable(sample_ornament_tests
    ${CMAKE_CURRENT_LIST_DIR}/sample_ornament_tests.cpp
    ${VT_SO_SRC}/editor/SamOrnCommon.cpp
    ${VT_SO_SRC}/editor/TestLine.cpp
    ${VT_SO_SRC}/editor/SampleEditor.cpp
    ${VT_SO_SRC}/editor/OrnamentEditor.cpp
    ${VT_SO_SRC}/editor/FileBrowser.cpp)
target_include_directories(sample_ornament_tests PRIVATE ${VT_SO_SRC})
target_link_libraries(sample_ornament_tests PRIVATE vt::vt)
target_compile_features(sample_ornament_tests PRIVATE cxx_std_20)
if(MSVC)
    target_compile_options(sample_ornament_tests PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(sample_ornament_tests PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(sample_ornament_tests PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_test(NAME sample_ornament_tests COMMAND sample_ornament_tests)
