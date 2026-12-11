# exporters_tests: app/src/export (YM, PSG, ZX player + module, SNDH, WAV
# options) on the C# repo's Data/TestModules: no SDL, Slint or GL. Needs the
# vt::vt target. The module tests are skipped when VT_TEST_MODULES isn't
# there.

set(VT_TEST_MODULES "/mnt/d/Projects/GitHub/VortexTracker-CSharp/Data/TestModules"
    CACHE PATH "Test modules (the C# repo's Data/TestModules)")

set(_vt_exp_src ${CMAKE_CURRENT_LIST_DIR}/../src)
add_executable(exporters_tests
    ${CMAKE_CURRENT_LIST_DIR}/exporters_tests.cpp
    ${_vt_exp_src}/export/Exporters.cpp)
target_include_directories(exporters_tests PRIVATE ${_vt_exp_src})
target_link_libraries(exporters_tests PRIVATE vt::vt)
target_compile_features(exporters_tests PRIVATE cxx_std_20)
target_compile_definitions(exporters_tests PRIVATE VT_TEST_MODULES="${VT_TEST_MODULES}")
if(MSVC)
    target_compile_options(exporters_tests PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(exporters_tests PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(exporters_tests PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
add_test(NAME exporters_tests COMMAND exporters_tests)
unset(_vt_exp_src)
