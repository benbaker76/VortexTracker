// vtimport: the importers from the command line.
//
//   vtimport wav2vts <in.wav> <out.vts> [--note C-4|36] [--drum] [--vibrato cents:cycle:onset]
//       A recording of one note as a sample (app/src/import/WavToSample).
//       Prints the reference note it used.
//   vtimport vt2mid <song> <out.mid>
//       File > Exports > MIDI File: what the hardware output's notes mode sends.
//   vtimport vt2wav <song> <out.wav>
//       File > Export to WAV (16-bit stereo, 44100 Hz, YM).
//   vtimport midi2wav <in.mid> <out.wav> --ini <MidiImport.ini> --samples <dir> [--chips N] [--only 4,9] [--vt2 out.vt2]
//       File > Import MIDI with the dialog's suggestions, rendered to WAV
//       (16-bit stereo, 44100 Hz, YM, as File > Export to WAV).
#include "export/Exporters.h"
#include "export/MidiExport.h"
#include "import/MidiImport.h"
#include "import/WavToSample.h"

#include <vt/AY.h>
#include <vt/AppEvents.h>
#include <vt/ModuleLoader.h>
#include <vt/Headless.h>
#include <vt/VTModule.h>
#include <vt/WaveOutAPI.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>

namespace {

int ParseNote(const std::string& t)
{
    if (t.size() == 3 && t[0] >= 'A' && t[0] <= 'G' && (t[1] == '-' || t[1] == '#') && t[2] >= '1' && t[2] <= '8') {
        static const int semis[7] = {9, 11, 0, 2, 4, 5, 7};
        return (t[2] - '1') * 12 + semis[t[0] - 'A'] + (t[1] == '#');
    }
    return std::atoi(t.c_str());
}

std::string NoteName(int n)
{
    static const char* names[12] = {"C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"};
    return std::string(names[n % 12]) + static_cast<char>('1' + n / 12);
}

int Wav2Vts(int argc, char** argv)
{
    if (argc < 4)
        return 2;
    wavsample::Options o;
    std::string vibrato;  // cents:cycle:onset
    for (int i = 4; i < argc; i++) {
        if (!std::strcmp(argv[i], "--note") && i + 1 < argc)
            o.note = ParseNote(argv[++i]);
        else if (!std::strcmp(argv[i], "--drum"))
            o.drum = true;
        else if (!std::strcmp(argv[i], "--vibrato") && i + 1 < argc)
            vibrato = argv[++i];
    }
    wavsample::Audio audio;
    wavsample::Result r;
    std::string err;
    if (!wavsample::ReadWav(argv[2], audio, err) || !wavsample::Convert(audio, o, r, err)) {
        std::fprintf(stderr, "%s: %s\n", argv[2], err.c_str());
        return 1;
    }
    // a vibrato for an instrument played with one, if the recording has none
    if (!vibrato.empty() && !wavsample::HasVibrato(r.sample)) {
        double cents = 20;
        int cycle = 8, onset = 0;
        std::sscanf(vibrato.c_str(), "%lf:%d:%d", &cents, &cycle, &onset);
        const double period = o.chipFreq / 16.0 / wavsample::NoteFrequency(r.note);
        const int depth = std::max(1, static_cast<int>(std::lround(period * (std::pow(2.0, cents / 1200) - 1))));
        wavsample::AddVibrato(r.sample, depth, cycle, onset);
    }
    std::ofstream out(argv[3], std::ios::binary);
    out << wavsample::ToVts(r.sample);
    std::printf("%s %.1f\n", NoteName(r.note).c_str(), r.frequency);
    return out ? 0 : 1;
}

int Midi2Wav(int argc, char** argv)
{
    if (argc < 4)
        return 2;
    std::string ini, samples, vt2, only;  // only: MIDI channels (1-based, "4,9") to import
    int chips = 0;
    for (int i = 4; i < argc; i++) {
        if (!std::strcmp(argv[i], "--ini") && i + 1 < argc)
            ini = argv[++i];
        else if (!std::strcmp(argv[i], "--samples") && i + 1 < argc)
            samples = argv[++i];
        else if (!std::strcmp(argv[i], "--chips") && i + 1 < argc)
            chips = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--vt2") && i + 1 < argc)
            vt2 = argv[++i];
        else if (!std::strcmp(argv[i], "--only") && i + 1 < argc)
            only = argv[++i];
    }
    midi::File file;
    midiimport::Library lib;
    std::string err;
    if (!midi::Load(argv[2], file, err) || !lib.Load(ini, samples, err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    midiimport::Analysis a = midiimport::Analyse(file);
    if (!only.empty()) {
        // just those channels, with AY channels enough for their chords
        std::vector<midiimport::ChannelInfo> kept;
        int voices = 0;
        for (const midiimport::ChannelInfo& c : a.channels)
            if (("," + only + ",").find("," + std::to_string(c.channel + 1) + ",") != std::string::npos) {
                kept.push_back(c);
                voices += c.drums ? 1 : std::min(std::max(c.maxPolyphony, 1), 3);
            }
        a.channels = kept;
        if (chips <= 0)
            chips = std::clamp((voices + 2) / 3, 1, 3);
    }
    if (chips <= 0)  // the dialog's first suggestion
        chips = std::clamp((static_cast<int>(a.channels.size()) + 2) / 3, 1, 3);
    midiimport::Options o;
    o.source = midiimport::Suggest(a, chips);
    if (a.ayMidi) {  // the boards' MIDI: channels straight onto the voices
        o.mode = 1;
        o.source = midiimport::SuggestAy(a);
    }
    midiimport::Result r;
    if (!midiimport::Convert(file, o, lib, r, err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    if (!vt2.empty()) {
        std::ofstream out(vt2, std::ios::binary);
        for (size_t i = 0; i < r.modules.size(); i++)
            vt::VTModule::VTM2TextFile(out, *r.modules[i], i > 0, 3);
    }
    // the engine as the app sets it up, then File > Export to WAV
    vt::AppEvents::IsOnUIThread = [] { return true; };
    vt::AppEvents::Dispatcher = [](vt::AppEventArgs& e) { vt::Headless::Dispatch(e); };
    vt::AY::ChipCount = vt::MaxSoundChipCount;
    vt::AY::SetDefault(44100, 2, 16);
    vt::AY::SetSampleRate(44100);
    vt::AY::SetBitRate(16);
    vt::AY::SetNChans(2);
    vt::AY::SetBuffers(vt::WaveOutAPI::BufferLengthMsDefault, vt::WaveOutAPI::BufferCountDefault);
    exporters::Chips list;
    for (auto& m : r.modules)
        list.push_back(m.get());
    exporters::WavOptions w;
    if (!exporters::ExportWav(list, w, argv[3], err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    std::printf("%s: %d chips, speed %d, %d rows a beat, %d notes left out\n", argv[2], static_cast<int>(r.modules.size()),
                r.speed, r.rowsPerBeat, r.droppedNotes);
    return 0;
}

// vt2mid <song> <out.mid>: File > Exports > MIDI File; vt2wav <song> <out.wav>: File > Export to WAV
int Vt2Mid(int argc, char** argv)
{
    if (argc < 4)
        return 2;
    const bool wav = std::string(argv[1]) == "vt2wav";
    std::vector<std::unique_ptr<vt::VTM>> mods;
    std::unique_ptr<vt::VTM> v2, v3;
    int count = 0;
    for (int it = 0; it < 3; it++) {
        auto m = std::make_unique<vt::VTM>();
        if (!vt::ModuleLoader::LoadTrackerModule(argv[2], it, count, m, v2, v3)) {
            std::fprintf(stderr, "%s: not a module\n", argv[2]);
            return 1;
        }
        mods.push_back(std::move(m));
        if (it + 1 >= count)
            break;
    }
    vt::AppEvents::IsOnUIThread = [] { return true; };
    vt::AppEvents::Dispatcher = [](vt::AppEventArgs& e) { vt::Headless::Dispatch(e); };
    vt::AY::ChipCount = vt::MaxSoundChipCount;
    vt::AY::SetDefault(44100, 2, 16);
    vt::AY::SetSampleRate(44100);
    vt::AY::SetBitRate(16);
    vt::AY::SetNChans(2);
    vt::AY::SetBuffers(vt::WaveOutAPI::BufferLengthMsDefault, vt::WaveOutAPI::BufferCountDefault);
    std::vector<vt::VTM*> chips;
    for (auto& m : mods)
        chips.push_back(m.get());
    std::string err;
    if (wav ? !exporters::ExportWav(chips, exporters::WavOptions{}, argv[3], err)
            : !exporters::ExportMidi(chips, exporters::MidiOptions{}, argv[3], err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv)
{
    const std::string cmd = argc > 1 ? argv[1] : "";
    int rc = 2;
    if (cmd == "wav2vts")
        rc = Wav2Vts(argc, argv);
    else if (cmd == "midi2wav")
        rc = Midi2Wav(argc, argv);
    else if (cmd == "vt2mid" || cmd == "vt2wav")
        rc = Vt2Mid(argc, argv);
    if (rc == 2)
        std::fprintf(stderr,
                     "usage: vtimport wav2vts <in.wav> <out.vts> [--note C-4] [--drum] [--vibrato cents:cycle:onset]\n"
                     "       vtimport midi2wav <in.mid> <out.wav> --ini <ini> --samples <dir> [--chips N] [--only 4,9] [--vt2 out.vt2]\n"
                     "       vtimport vt2mid <song> <out.mid>\n"
                     "       vtimport vt2wav <song> <out.wav>\n");
    return rc;
}
