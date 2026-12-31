# vtimport: the MIDI and WAV importers from the command line (tools/make_gm_samples.py
# uses it to make the General MIDI sample set and the comparison WAVs). No
# SDL, Slint or GL.

set(_vt_imp_src ${CMAKE_CURRENT_LIST_DIR}/../src)
add_executable(vtimport
    ${CMAKE_CURRENT_LIST_DIR}/vtimport.cpp
    ${_vt_imp_src}/import/MidiFile.cpp
    ${_vt_imp_src}/import/MidiImport.cpp
    ${_vt_imp_src}/import/WavToSample.cpp
    ${_vt_imp_src}/export/Exporters.cpp
    ${_vt_imp_src}/export/MidiExport.cpp
    ${_vt_imp_src}/midi/HardwareOut.cpp
    ${_vt_imp_src}/serial/SerialPort.cpp)
target_include_directories(vtimport PRIVATE ${_vt_imp_src})
target_link_libraries(vtimport PRIVATE vt::vt)
target_compile_features(vtimport PRIVATE cxx_std_20)
if(MSVC)
    target_compile_options(vtimport PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(vtimport PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(vtimport PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
unset(_vt_imp_src)
