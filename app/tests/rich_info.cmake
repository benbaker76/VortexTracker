# rich_info_tests: app/src/RichInfo (the Info tab's RTF <-> runs <-> Markdown
# and edit markup) on the demo songs' info texts. No SDL, Slint or GL.

set(_vt_ri_src ${CMAKE_CURRENT_LIST_DIR}/../src)
add_executable(rich_info_tests
    ${CMAKE_CURRENT_LIST_DIR}/rich_info_tests.cpp
    ${_vt_ri_src}/RichInfo.cpp)
target_include_directories(rich_info_tests PRIVATE ${_vt_ri_src})
target_compile_features(rich_info_tests PRIVATE cxx_std_20)
target_compile_definitions(rich_info_tests PRIVATE
    VT_DEMO_SONGS="${CMAKE_CURRENT_LIST_DIR}/../data/DemoSongs")
if(MSVC)
    target_compile_options(rich_info_tests PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(rich_info_tests PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(rich_info_tests PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
add_test(NAME rich_info_tests COMMAND rich_info_tests)
unset(_vt_ri_src)
