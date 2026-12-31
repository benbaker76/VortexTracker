# midi_import_tests: app/src/import (the MIDI file reader and File > Import
# MIDI's conversion) with data/MidiImport.ini and the sample library. No SDL,
# Slint or GL.

set(_vt_mi_src ${CMAKE_CURRENT_LIST_DIR}/../src)
add_executable(midi_import_tests
    ${CMAKE_CURRENT_LIST_DIR}/midi_import_tests.cpp
    ${_vt_mi_src}/import/MidiFile.cpp
    ${_vt_mi_src}/import/MidiImport.cpp
    ${_vt_mi_src}/import/WavToSample.cpp)
target_include_directories(midi_import_tests PRIVATE ${_vt_mi_src})
target_link_libraries(midi_import_tests PRIVATE vt::vt)
target_compile_features(midi_import_tests PRIVATE cxx_std_20)
target_compile_definitions(midi_import_tests PRIVATE
    VT_DATA="${CMAKE_CURRENT_LIST_DIR}/../data")
if(MSVC)
    target_compile_options(midi_import_tests PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(midi_import_tests PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(midi_import_tests PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
add_test(NAME midi_import_tests COMMAND midi_import_tests)
unset(_vt_mi_src)
