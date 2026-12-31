// File > Exports > MIDI: the song as a Standard MIDI File in the YM2149F-Pi3's
// MIDI (its MIDI_CC_MAP.md, the TS-x3 firmware's the same): what the hardware
// output's notes mode would send the board, written down. The player runs
// every chip interrupt by interrupt; each interrupt's registers and row
// notes go through hw::NotesMapper, and its messages are timed by the
// interrupt.
//
// Format 1: a conductor track (tempo, time signature, title) and a track a
// voice used, MIDI channel = chip * 3 + voice (channels 1..9, the device's
// MONO mode), named "Chip 1 A" .. "Chip 3 C". 4 rows a beat, each row 840
// ticks (PPQ 3360); the tempo is each row's speed (a tempo event where the
// speed changes, so a DAW shows the song's own beats and an import gets its
// speeds back); a row's interrupts are spread evenly over its ticks.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace vt {
class VTM;
}

namespace exporters {

struct MidiOptions {
    bool sendNoise = true;      // CC 17 where a voice uses noise
    bool sendEnvelope = false;  // CC 74/75 where a voice uses the hardware envelope
    int octaveOffset = 0;       // the hardware output's Octave setting
};

bool BuildMidi(const std::vector<vt::VTM*>& chips, const MidiOptions& options, std::vector<uint8_t>& out,
               std::string& error);
bool ExportMidi(const std::vector<vt::VTM*>& chips, const MidiOptions& options, const std::string& path,
                std::string& error);

}  // namespace exporters
