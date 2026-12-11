# hardware_out_tests: hw::HardwareOut (register stream / MIDI notes) and
# serial::SerialPort, with a recording transport instead of the ports: no
# SDL, Slint, GL or RtMidi. Needs the vt::vt target.
#
# Its module tests play the C# repo's Data/TestModules (VT_TEST_MODULES);
# they are skipped when that directory isn't there.

set(VT_TEST_MODULES "/mnt/d/Projects/GitHub/VortexTracker-CSharp/Data/TestModules"
    CACHE PATH "Test modules (the C# repo's Data/TestModules)")

set(_vt_hw_src ${CMAKE_CURRENT_LIST_DIR}/../src)
add_executable(hardware_out_tests
    ${CMAKE_CURRENT_LIST_DIR}/hardware_out_tests.cpp
    ${_vt_hw_src}/midi/HardwareOut.cpp
    ${_vt_hw_src}/serial/SerialPort.cpp)
target_include_directories(hardware_out_tests PRIVATE ${_vt_hw_src})
target_link_libraries(hardware_out_tests PRIVATE vt::vt)
target_compile_definitions(hardware_out_tests PRIVATE VT_TEST_MODULES="${VT_TEST_MODULES}")
if(MSVC)
    target_compile_options(hardware_out_tests PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(hardware_out_tests PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(hardware_out_tests PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
add_test(NAME hardware_out_tests COMMAND hardware_out_tests)
unset(_vt_hw_src)
