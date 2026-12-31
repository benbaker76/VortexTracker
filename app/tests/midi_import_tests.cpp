// app/src/import: the MIDI file reader and File > Import MIDI's conversion,
// on MIDI files made here, with the real data/MidiImport.ini and samples.
#include "import/MidiFile.h"
#include "import/MidiImport.h"
#include "import/WavToSample.h"

#include <cmath>
#include <random>

#include <vt/VTM.h>
#include <vt/VTModule.h>
#include <vt/Ornament.h>

#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                         \
    do {                                                                 \
        g_checks++;                                                      \
        if (!(c)) {                                                      \
            g_failed++;                                                  \
            std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); \
        }                                                                \
    } while (0)
#define CHECK_EQ(a, b)                                                                          \
    do {                                                                                        \
        g_checks++;                                                                             \
        const long long va = static_cast<long long>(a), vb = static_cast<long long>(b);         \
        if (va != vb) {                                                                         \
            g_failed++;                                                                         \
            std::printf("%s:%d: CHECK_EQ failed: %s (%lld) != %s (%lld)\n", __FILE__, __LINE__, #a, va, #b, vb); \
        }                                                                                       \
    } while (0)

// ---- writing MIDI files --------------------------------------------------------------------

struct Track {
    std::vector<uint8_t> d;
    uint32_t now = 0, last = 0;
    bool running = false;  // use running status
    uint8_t status = 0;

    void delta(uint32_t at)
    {
        uint32_t v = at - last;
        last = at;
        uint8_t buf[5];
        int n = 0;
        buf[n++] = v & 0x7F;
        while (v >>= 7)
            buf[n++] = static_cast<uint8_t>(0x80 | (v & 0x7F));
        while (n)
            d.push_back(buf[--n]);
    }
    void ev(uint32_t at, uint8_t st, uint8_t a, int b = -1)
    {
        delta(at);
        if (!running || st != status)
            d.push_back(st);
        status = st;
        d.push_back(a);
        if (b >= 0)
            d.push_back(static_cast<uint8_t>(b));
    }
    void on(uint32_t at, int ch, int key, int vel = 100) { ev(at, static_cast<uint8_t>(0x90 | ch), static_cast<uint8_t>(key), vel); }
    void off(uint32_t at, int ch, int key) { ev(at, static_cast<uint8_t>(0x80 | ch), static_cast<uint8_t>(key), 0); }
    void note(uint32_t at, uint32_t len, int ch, int key, int vel = 100)
    {
        // callers give notes in time order and keep them from overlapping
        on(at, ch, key, vel);
        off(at + len, ch, key);
    }
    void program(uint32_t at, int ch, int p) { ev(at, static_cast<uint8_t>(0xC0 | ch), static_cast<uint8_t>(p)); }
    void meta(uint32_t at, uint8_t type, const std::vector<uint8_t>& data)
    {
        delta(at);
        d.push_back(0xFF);
        d.push_back(type);
        d.push_back(static_cast<uint8_t>(data.size()));
        d.insert(d.end(), data.begin(), data.end());
        status = 0;
    }
    void tempo(uint32_t at, int us) { meta(at, 0x51, {static_cast<uint8_t>(us >> 16), static_cast<uint8_t>(us >> 8), static_cast<uint8_t>(us)}); }
    void name(const std::string& s) { meta(last, 0x03, std::vector<uint8_t>(s.begin(), s.end())); }
};

std::vector<uint8_t> Smf(int format, int ppq, std::vector<Track> tracks)
{
    std::vector<uint8_t> f = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, static_cast<uint8_t>(format), 0,
                              static_cast<uint8_t>(tracks.size()), static_cast<uint8_t>(ppq >> 8), static_cast<uint8_t>(ppq)};
    for (Track& t : tracks) {
        t.meta(t.last, 0x2F, {});
        const uint32_t n = static_cast<uint32_t>(t.d.size());
        f.insert(f.end(), {'M', 'T', 'r', 'k', static_cast<uint8_t>(n >> 24), static_cast<uint8_t>(n >> 16),
                           static_cast<uint8_t>(n >> 8), static_cast<uint8_t>(n)});
        f.insert(f.end(), t.d.begin(), t.d.end());
    }
    return f;
}

midi::File Parsed(const std::vector<uint8_t>& bytes)
{
    midi::File f;
    std::string err;
    CHECK(midi::Parse(bytes.data(), bytes.size(), f, err));
    return f;
}

midiimport::Library TheLibrary()
{
    midiimport::Library lib;
    std::string err;
    if (!lib.Load(VT_DATA "/MidiImport.ini", VT_DATA "/Samples", err)) {
        std::printf("%s\n", err.c_str());
        std::exit(1);
    }
    return lib;
}

const vt::ChannelLine& At(const vt::VTM& m, int row, int ch, int length = 64)
{
    const int pos = row / length;
    return m.Patterns[static_cast<size_t>(m.Positions.Value[static_cast<size_t>(pos)])]->Lines[static_cast<size_t>(row % length)].Channel[static_cast<size_t>(ch)];
}

// ---- the tests -----------------------------------------------------------------------------

void testParser()
{
    Track t0;
    t0.name("Song Title");
    t0.tempo(0, 400000);  // 150 BPM
    Track t1;
    t1.running = true;
    t1.name("Lead");
    t1.program(0, 0, 80);
    t1.note(0, 96, 0, 60);
    t1.on(96, 0, 62, 90);
    t1.ev(192, 0x90, 62, 0);  // a note on with velocity 0 ends it (running status)
    const midi::File f = Parsed(Smf(1, 96, {t0, t1}));
    CHECK_EQ(f.format, 1);
    CHECK_EQ(f.tracks, 2);
    CHECK_EQ(f.ppq, 96);
    CHECK(f.trackNames[0] == "Song Title");
    CHECK(f.trackNames[1] == "Lead");
    int ons = 0, offs = 0, tempos = 0;
    for (const midi::Event& e : f.events) {
        ons += e.type == midi::EventType::NoteOn;
        offs += e.type == midi::EventType::NoteOff;
        if (e.type == midi::EventType::Tempo) {
            tempos++;
            CHECK_EQ(e.value, 400000);
        }
    }
    CHECK_EQ(ons, 2);
    CHECK_EQ(offs, 2);
    CHECK_EQ(tempos, 1);
    for (size_t i = 1; i < f.events.size(); i++)
        CHECK(f.events[i - 1].tick <= f.events[i].tick);  // the tracks merged in time order

    // not a MIDI file
    midi::File bad;
    std::string err;
    const uint8_t junk[] = "hello, world, not midi";
    CHECK(!midi::Parse(junk, sizeof junk, bad, err));
    CHECK(!err.empty());
}

void testVolume()
{
    CHECK_EQ(midiimport::VolumeFor(127), 15);
    CHECK_EQ(midiimport::VolumeFor(64), 11);
    CHECK_EQ(midiimport::VolumeFor(32), 6);
    CHECK_EQ(midiimport::VolumeFor(1), 1);
    CHECK_EQ(midiimport::VolumeFor(0), 1);
}

void testMelody(const midiimport::Library& lib)
{
    Track t;
    t.tempo(0, 500000);  // 120 BPM
    t.program(0, 0, 80);  // Square Lead: family 10
    t.note(0, 48, 0, 60, 127);    // C4, half a beat
    t.note(96, 96, 0, 64, 64);    // E4, a beat
    t.note(192, 192, 0, 67, 32);  // G4, two beats
    const midi::File f = Parsed(Smf(0, 96, {t}));
    const midiimport::Analysis a = midiimport::Analyse(f);
    CHECK_EQ(a.channels.size(), 1);
    CHECK_EQ(a.channels[0].notes, 3);
    CHECK_EQ(a.channels[0].program, 80);
    CHECK_EQ(a.channels[0].maxPolyphony, 1);
    CHECK_EQ(a.suggestedRowsPerBeat, 4);
    CHECK(std::abs(a.bpm - 120) < 0.01);
    CHECK(std::abs(a.seconds - 2.0) < 0.01);

    midiimport::Options o;
    o.source[0] = 0;
    midiimport::Result r;
    std::string err;
    CHECK(midiimport::Convert(f, o, lib, r, err));
    CHECK_EQ(r.modules.size(), 1);
    const vt::VTM& m = *r.modules[0];
    CHECK_EQ(r.rowsPerBeat, 4);
    CHECK_EQ(r.speed, 6);  // 48.828 Hz x 60 / (120 x 4) = 6.1
    CHECK_EQ(m.InitialDelay, 6);
    CHECK(m.NoteTable == vt::NoteTableType::ASM);
    // C4 is VT's C-4 (36), at rows 0, 4, 8
    CHECK_EQ(At(m, 0, 0).Note, 36);
    CHECK_EQ(At(m, 0, 0).Volume, 15);
    CHECK_EQ(At(m, 0, 0).Envelope, 15);
    CHECK_EQ(At(m, 0, 0).Sample, 1);
    CHECK_EQ(At(m, 2, 0).Note, -2);  // C4 ends half way: a sound off
    CHECK_EQ(At(m, 4, 0).Note, 40);
    CHECK_EQ(At(m, 4, 0).Volume, 11);
    CHECK_EQ(At(m, 8, 0).Note, 43);
    CHECK_EQ(At(m, 8, 0).Volume, 6);
    CHECK_EQ(At(m, 16, 0).Note, -2);
    CHECK_EQ(At(m, 3, 0).Note, -1);
    CHECK(m.Samples[1] != nullptr);
    CHECK(!m.Samples[2]);
    // the song is 17 rows: one pattern of 17
    CHECK_EQ(m.Positions.Length, 1);
    CHECK_EQ(m.Patterns[0]->Length, 17);
    // other channels empty
    CHECK_EQ(At(m, 0, 1).Note, -1);
    CHECK_EQ(At(m, 0, 2).Note, -1);

    // without velocity: all at 15
    o.velocity = false;
    CHECK(midiimport::Convert(f, o, lib, r, err));
    CHECK_EQ(At(*r.modules[0], 8, 0).Volume, 15);
}

void testChords(const midiimport::Library& lib)
{
    Track t;
    t.program(0, 0, 0);
    // a C major chord, a beat, then a G major one
    t.on(0, 0, 60);
    t.on(0, 0, 64);
    t.on(0, 0, 67);
    t.off(96, 0, 60);
    t.off(96, 0, 64);
    t.off(96, 0, 67);
    t.on(96, 0, 67);
    t.on(96, 0, 71);
    t.on(96, 0, 74);
    t.off(192, 0, 67);
    t.off(192, 0, 71);
    t.off(192, 0, 74);
    const midi::File f = Parsed(Smf(0, 96, {t}));
    CHECK_EQ(midiimport::Analyse(f).channels[0].maxPolyphony, 3);

    // one AY channel: an arpeggio ornament from the root
    midiimport::Options o;
    o.source[0] = 0;
    midiimport::Result r;
    std::string err;
    CHECK(midiimport::Convert(f, o, lib, r, err));
    const vt::VTM& m = *r.modules[0];
    CHECK_EQ(r.chords, 2);
    CHECK_EQ(At(m, 0, 0).Note, 36);
    CHECK_EQ(At(m, 0, 0).Ornament, 1);
    CHECK_EQ(At(m, 4, 0).Note, 43);
    CHECK_EQ(At(m, 4, 0).Ornament, 1);  // the same shape: the same ornament
    CHECK(m.Ornaments[1] != nullptr);
    CHECK_EQ(m.Ornaments[1]->Length, 3);
    CHECK_EQ(m.Ornaments[1]->Offsets[0], 0);
    CHECK_EQ(m.Ornaments[1]->Offsets[1], 4);
    CHECK_EQ(m.Ornaments[1]->Offsets[2], 7);
    CHECK(!m.Ornaments[2]);

    // without arpeggios: the top note
    o.chordsAsArpeggios = false;
    CHECK(midiimport::Convert(f, o, lib, r, err));
    CHECK_EQ(At(*r.modules[0], 0, 0).Note, 43);
    CHECK_EQ(At(*r.modules[0], 0, 0).Ornament, 0);
    CHECK_EQ(r.droppedNotes, 4);

    // three AY channels on it: a note each, high to low
    o.chordsAsArpeggios = true;
    o.source = {0, 0, 0, -1, -1, -1, -1, -1, -1};
    CHECK(midiimport::Convert(f, o, lib, r, err));
    const vt::VTM& s = *r.modules[0];
    CHECK_EQ(r.chords, 0);
    CHECK_EQ(At(s, 0, 0).Note, 43);
    CHECK_EQ(At(s, 0, 1).Note, 40);
    CHECK_EQ(At(s, 0, 2).Note, 36);
    CHECK_EQ(At(s, 4, 0).Note, 50);
    CHECK_EQ(At(s, 4, 1).Note, 47);
    CHECK_EQ(At(s, 4, 2).Note, 43);

    // two AY channels: the top note, then the other two as an arpeggio
    o.source = {0, 0, -1, -1, -1, -1, -1, -1, -1};
    CHECK(midiimport::Convert(f, o, lib, r, err));
    CHECK_EQ(At(*r.modules[0], 0, 0).Note, 43);
    CHECK_EQ(At(*r.modules[0], 0, 1).Note, 36);
    CHECK_EQ(At(*r.modules[0], 0, 1).Ornament, 1);
    CHECK_EQ(r.modules[0]->Ornaments[1]->Offsets[1], 4);
    CHECK_EQ(r.modules[0]->Ornaments[1]->Length, 2);
}

void testDrumsAndTempo(const midiimport::Library& lib)
{
    Track t;
    t.tempo(0, 500000);
    t.program(0, 1, 33);  // Fingered Bass
    for (int beat = 0; beat < 8; beat++) {
        const uint32_t at = static_cast<uint32_t>(beat * 96);
        if (beat == 4)
            t.tempo(at, 250000);  // 240 BPM from beat 4
        t.on(at, 9, 36);
        t.on(at, 9, 42);
        t.on(at, 1, 36);
        t.off(at + 48, 9, 36);
        t.off(at + 48, 9, 42);
        t.off(at + 48, 1, 36);
    }
    const midi::File f = Parsed(Smf(0, 96, {t}));
    const midiimport::Analysis a = midiimport::Analyse(f);
    CHECK_EQ(a.channels.size(), 2);
    // the suggestion: melody (none but the bass here), bass, drums
    const auto s = midiimport::Suggest(a, 1);
    CHECK_EQ(s[0], 1);
    CHECK_EQ(s[1], 9);
    CHECK_EQ(s[2], -1);

    midiimport::Options o;
    o.source = {1, 9, -1, -1, -1, -1, -1, -1, -1};
    midiimport::Result r;
    std::string err;
    CHECK(midiimport::Convert(f, o, lib, r, err));
    const vt::VTM& m = *r.modules[0];
    // the kick wins the drum channel; no sound offs for drums
    const int kick = At(m, 0, 1).Sample;
    CHECK_EQ(At(m, 0, 1).Note, 24);  // C-3, as MidiImport.ini says
    CHECK_EQ(At(m, 2, 1).Note, -1);
    CHECK(kick != At(m, 0, 0).Sample);
    CHECK_EQ(At(m, 4, 1).Sample, kick);
    // the bass: C2 is VT's C-2 (12), off after half a beat
    CHECK_EQ(At(m, 0, 0).Note, 12);
    CHECK_EQ(At(m, 2, 0).Note, -2);
    // 240 BPM from row 16: speed 3, a B command on channel A
    CHECK_EQ(r.speed, 6);
    CHECK_EQ(At(m, 16, 0).AdditionalCommand.Number, 0xB);
    CHECK_EQ(At(m, 16, 0).AdditionalCommand.Parameter, 3);
    CHECK_EQ(At(m, 12, 0).AdditionalCommand.Number, 0);
}

void testPatternsAndChips(const midiimport::Library& lib)
{
    // the same bar 16 times: 4 rows a beat, 16 a bar, 64 a pattern; patterns 0..3 the same
    Track t;
    for (int bar = 0; bar < 16; bar++)
        for (int beat = 0; beat < 4; beat++)
            t.note(static_cast<uint32_t>((bar * 4 + beat) * 96), 48, 2, 60 + beat);
    Track t2;  // a track of its own, after the first (format 1 stores parts so)
    for (int i = 0; i < 16; i++)
        t2.note(static_cast<uint32_t>(i * 384), 96, 3, 48);
    const midi::File f = Parsed(Smf(1, 96, {t, t2}));
    midiimport::Options o;
    o.source = {2, -1, -1, 3, -1, -1, -1, -1, -1};  // the second chip's channel A
    midiimport::Result r;
    std::string err;
    CHECK(midiimport::Convert(f, o, lib, r, err));
    CHECK_EQ(r.modules.size(), 2);
    for (const auto& m : r.modules) {
        CHECK_EQ(m->Positions.Length, 4);
        CHECK_EQ(m->Positions.Value[0], 0);
        CHECK_EQ(m->Positions.Value[1], 0);  // shared
        CHECK_EQ(m->Positions.Value[2], 0);
        CHECK(m->Patterns[0] != nullptr);
    }
    // the last pattern ends the notes: 4 x 64 rows + the last sound off
    CHECK_EQ(At(*r.modules[1], 0, 0).Note, 24);
    CHECK_EQ(At(*r.modules[0], 0, 0).Note, 36);

    // saved as .vt2 (the app's writer) and read back: the loader takes it
    std::ostringstream out;
    for (size_t i = 0; i < r.modules.size(); i++)
        vt::VTModule::VTM2TextFile(out, *r.modules[i], i > 0, 3);
    std::istringstream in(out.str());
    vt::VTM back;
    std::unique_ptr<vt::VTM> b2, b3;
    CHECK_EQ(vt::VTM::LoadModuleFromText(in, back, b2, b3), 0);
    CHECK(back.Patterns[0] != nullptr && back.Patterns[0]->Lines[0].Channel[0].Note == 36);
    CHECK(b2 != nullptr && b2->Patterns[0]->Lines[0].Channel[0].Note == 24);
    CHECK_EQ(back.InitialDelay, r.speed);
    CHECK(back.Samples[1] != nullptr);

    // no channels chosen
    midiimport::Options none;
    CHECK(!midiimport::Convert(f, none, lib, r, err));
}

void testSuggest()
{
    midiimport::Analysis a;
    auto add = [&](int ch, int notes, int poly, double avg, int program, bool drums = false) {
        midiimport::ChannelInfo c;
        c.channel = ch;
        c.notes = notes;
        c.maxPolyphony = poly;
        c.averageKey = avg;
        c.program = program;
        c.drums = drums;
        a.channels.push_back(c);
    };
    add(0, 300, 1, 72, 80);   // lead
    add(1, 200, 1, 36, 33);   // bass
    add(2, 400, 3, 60, 0);    // piano chords
    add(9, 900, 2, 40, 0, true);
    const auto one = midiimport::Suggest(a, 1);
    // the busiest non-drum, non-bass part, then the bass, then the drums
    CHECK_EQ(one[0], 2);
    CHECK_EQ(one[1], 1);
    CHECK_EQ(one[2], 9);
    const auto two = midiimport::Suggest(a, 2);
    CHECK_EQ(two[3], 0);
    // spare channels: the piano's other voices
    CHECK_EQ(two[4], 2);
    CHECK_EQ(two[5], 2);
}


void testWavToSample()
{
    // a C-4 sine decaying 30 dB a second, with a 5 Hz vibrato of 20 cents
    wavsample::Audio a;
    a.rate = 44100;
    const double f0 = wavsample::NoteFrequency(36);
    double phase = 0;
    for (int i = 0; i < a.rate * 2; i++) {
        const double t = static_cast<double>(i) / a.rate;
        const double f = f0 * std::pow(2.0, 0.2 / 12 * std::sin(2 * 3.14159265 * 5 * t));
        phase += 2 * 3.14159265 * f / a.rate;
        a.mono.push_back(static_cast<float>(0.8 * std::pow(10.0, -30 * t / 20) * std::sin(phase)));
    }
    wavsample::Options o;
    wavsample::Result r;
    std::string err;
    CHECK(wavsample::Convert(a, o, r, err));
    CHECK_EQ(r.note, 36);  // detected
    CHECK(std::abs(r.frequency - f0) < 2);
    const vt::Sample& s = r.sample;
    CHECK_EQ(s.Length, 64);
    CHECK_EQ(s.Ticks[0].Amplitude, 15);
    // 30 dB a second: 15 dB down after half a second, YM's level 10 (-13.5) or 9 (-16.6)
    CHECK(s.Ticks[24].Amplitude == 9 || s.Ticks[24].Amplitude == 10);
    CHECK(s.Ticks[10].Mixer_Ton && !s.Ticks[10].Mixer_Noise);
    // the vibrato: offsets both ways, a few periods (20 cents of 418)
    int lo = 0, hi = 0;
    for (int i = 0; i < 48; i++) {
        lo = std::min<int>(lo, s.Ticks[static_cast<size_t>(i)].AddToTone);
        hi = std::max<int>(hi, s.Ticks[static_cast<size_t>(i)].AddToTone);
    }
    CHECK(lo <= -2 && lo >= -8);
    CHECK(hi >= 2 && hi <= 8);
    // still decaying at the end: the loop's first tick slides the volume down
    CHECK(s.Ticks[s.Loop].Amplitude_Sliding && !s.Ticks[s.Loop].Amplitude_Slide_Up);
    CHECK(s.Loop < s.Length - 1);

    // a short noise burst as a drum: noise, then silence, looped
    wavsample::Audio n;
    std::mt19937 rng(1);
    std::uniform_real_distribution<float> u(-0.7f, 0.7f);
    for (int i = 0; i < 44100 / 5; i++)
        n.mono.push_back(u(rng) * static_cast<float>(1.0 - i / (44100.0 / 5)));
    n.mono.resize(44100, 0.0f);
    o.drum = true;
    CHECK(wavsample::Convert(n, o, r, err));
    CHECK(r.sample.Ticks[0].Mixer_Noise && !r.sample.Ticks[0].Mixer_Ton);
    CHECK(r.sample.Ticks[0].Add_to_Envelope_or_Noise <= 3);  // white noise at 44.1 kHz: the brightest periods
    CHECK(r.sample.Length < 14);
    CHECK_EQ(r.sample.Ticks[r.sample.Length - 1].Amplitude, 0);
    CHECK_EQ(r.sample.Loop, r.sample.Length - 1);
    // the .vts text reads back
    const std::string text = wavsample::ToVts(r.sample);
    CHECK(text.rfind("[Sample]\n", 0) == 0);

    // silence: an error
    wavsample::Audio quiet;
    quiet.mono.assign(1000, 0.0f);
    CHECK(!wavsample::Convert(quiet, o, r, err));
}

void testVibrato(const midiimport::Library& lib)
{
    // a sustained sample, its loop the last tick: the vibrato makes the loop a whole cycle
    vt::Sample s;
    std::vector<std::string> lines;
    for (int i = 0; i < 12; i++)
        lines.push_back(std::string("T.. +000_ +00_ ") + "FEDCBAAAAAAA"[i] + "_" + (i == 11 ? " L" : ""));
    CHECK_EQ(vt::Sample::LoadSampleDataTxt(lines, s, false), 0);
    CHECK(!wavsample::HasVibrato(s));
    wavsample::AddVibrato(s, 6, 8, 2);
    CHECK(wavsample::HasVibrato(s));
    CHECK_EQ(s.Length - s.Loop, 8);
    CHECK_EQ(s.Loop, 11);
    CHECK_EQ(s.Ticks[0].AddToTone, 0);  // before the onset
    CHECK_EQ(s.Ticks[1].AddToTone, 0);
    int lo = 0, hi = 0;
    for (int i = s.Loop; i < s.Length; i++) {
        lo = std::min<int>(lo, s.Ticks[static_cast<size_t>(i)].AddToTone);
        hi = std::max<int>(hi, s.Ticks[static_cast<size_t>(i)].AddToTone);
        CHECK_EQ(s.Ticks[static_cast<size_t>(i)].Amplitude, 10);
    }
    CHECK_EQ(hi, 6);
    CHECK_EQ(lo, -6);
    // the cycle is continuous across the loop: the tick after the last is the loop's first
    const int step = s.Ticks[static_cast<size_t>(s.Loop)].AddToTone - s.Ticks[static_cast<size_t>(s.Length - 1)].AddToTone;
    CHECK(std::abs(step) <= 5);

    // the mod wheel: notes played with it get the vibrato variant, a sample of its own
    Track t;
    t.program(0, 0, 0);
    t.note(0, 384, 0, 60);
    t.ev(400, 0xB0, 1, 64);  // the wheel up during the second note
    t.note(480, 384, 0, 62);
    t.ev(900, 0xB0, 1, 0);
    t.note(960, 384, 0, 64);
    const midi::File f = Parsed(Smf(0, 96, {t}));
    midiimport::Options o;
    o.source[0] = 0;
    midiimport::Result r;
    std::string err;
    CHECK(midiimport::Convert(f, o, lib, r, err));
    const vt::VTM& m = *r.modules[0];
    const int plain = At(m, 0, 0).Sample, wobbly = At(m, 20, 0).Sample;
    CHECK(plain != wobbly);
    CHECK_EQ(At(m, 40, 0).Sample, plain);
    CHECK(!wavsample::HasVibrato(*m.Samples[static_cast<size_t>(plain)]));
    CHECK(wavsample::HasVibrato(*m.Samples[static_cast<size_t>(wobbly)]));
}

void testPitchBend(const midiimport::Library& lib)
{
    // a scoop: D4 bent a semitone down (range 2: -4096), rising to pitch over
    // a beat in 8 steps, held two beats more; then a plain note
    Track t;
    t.program(0, 0, 80);
    t.ev(0, 0xE0, 0, 32);  // -4096: lsb 0, msb 32
    t.on(0, 0, 62);
    for (int k = 1; k <= 8; k++) {
        const int v = 8192 - 4096 + 4096 * k / 8;
        t.ev(static_cast<uint32_t>(k * 12), 0xE0, static_cast<uint8_t>(v & 0x7F), v >> 7);
    }
    t.off(288, 0, 62);
    t.note(288, 96, 0, 64);
    const midi::File f = Parsed(Smf(0, 96, {t}));
    midiimport::Options o;
    o.source[0] = 0;
    midiimport::Result r;
    std::string err;
    CHECK(midiimport::Convert(f, o, lib, r, err));
    const vt::VTM& m = *r.modules[0];
    // starts on C#4 (VT 37), the semitone below
    CHECK_EQ(At(m, 0, 0).Note, 37);
    // slides up (2xx) while the bend rises, then 1 00 to stop
    CHECK_EQ(At(m, 0, 0).AdditionalCommand.Number, 2);
    CHECK(At(m, 0, 0).AdditionalCommand.Parameter > 0);
    CHECK_EQ(At(m, 0, 0).AdditionalCommand.Delay, 1);
    int stopRow = -1;
    double total = 0;
    int step = 0;
    for (int row = 0; row < 12; row++) {
        const vt::AdditionalCommand& c = At(m, row, 0).AdditionalCommand;
        if (c.Number == 1 || c.Number == 2)
            step = c.Number == 2 ? -c.Parameter : c.Parameter;
        if (c.Number == 1 && c.Parameter == 0 && stopRow < 0)
            stopRow = row;
        total += step * r.speed;
    }
    CHECK(stopRow >= 3 && stopRow <= 5);
    // the slides add up to the semitone: C#4 to D4 is about 23 periods at 1.75 MHz
    CHECK(std::abs(total + 23) <= 3);
    // the next note: no bend, no slide
    CHECK_EQ(At(m, 12, 0).Note, 40);
    CHECK_EQ(At(m, 12, 0).AdditionalCommand.Number, 0);
}

void testOptions(const midiimport::Library& lib)
{
    // 3/4: patterns of whole bars, 60 rows at 4 rows a beat (5 bars of 12)
    Track t;
    t.meta(0, 0x58, {3, 2, 24, 8});
    t.tempo(0, 500000);
    t.note(0, 48, 0, 60);
    t.on(96, 0, 60);
    t.on(96, 0, 64);
    t.on(96, 0, 67);
    t.off(192, 0, 60);
    t.off(192, 0, 64);
    t.off(192, 0, 67);
    t.tempo(384, 250000);
    t.note(384, 96, 0, 62);
    t.note(2880, 96, 0, 60);  // 30 beats in: past the first pattern
    const midi::File f = Parsed(Smf(0, 96, {t}));
    const midiimport::Analysis a = midiimport::Analyse(f);
    CHECK_EQ(a.beatsPerBar, 3);
    CHECK_EQ(a.beatUnit, 4);
    CHECK_EQ(midiimport::BarPatternLength(a, 4), 60);
    CHECK_EQ(midiimport::BarPatternLength(a, 8), 48);  // bars of 24: two
    midiimport::Analysis six = a;
    six.beatsPerBar = 6;
    six.beatUnit = 8;
    CHECK_EQ(midiimport::BarPatternLength(six, 4), 60);
    midiimport::Options o;
    o.source[0] = 0;
    midiimport::Result r;
    std::string err;
    CHECK(midiimport::Convert(f, o, lib, r, err));
    CHECK_EQ(r.patternLength, 60);
    CHECK_EQ(r.modules[0]->Patterns[0]->Length, 60);
    CHECK_EQ(At(*r.modules[0], 2, 0, 60).Note, -2);
    CHECK_EQ(At(*r.modules[0], 16, 0, 60).AdditionalCommand.Number, 0xB);
    CHECK_EQ(At(*r.modules[0], 120, 0, 60).Note, 36);
    CHECK_EQ(r.modules[0]->Ornaments[1]->Length, 3);

    // each off: no sound offs, no speed change, slower arpeggio, a set length
    o.noteOffs = false;
    o.tempoChanges = false;
    o.arpeggioSpeed = 2;
    o.patternLength = 32;
    CHECK(midiimport::Convert(f, o, lib, r, err));
    const vt::VTM& m = *r.modules[0];
    CHECK_EQ(r.patternLength, 32);
    CHECK_EQ(At(m, 2, 0, 32).Note, -1);
    CHECK_EQ(At(m, 16, 0, 32).AdditionalCommand.Number, 0);
    CHECK_EQ(m.Ornaments[1]->Length, 6);
    CHECK_EQ(m.Ornaments[1]->Offsets[1], 0);
    CHECK_EQ(m.Ornaments[1]->Offsets[2], 4);

    // chords off: the top note
    o.chordsAsArpeggios = false;
    CHECK(midiimport::Convert(f, o, lib, r, err));
    CHECK_EQ(At(*r.modules[0], 4, 0, 32).Note, 43);
    CHECK_EQ(At(*r.modules[0], 4, 0, 32).Ornament, 0);
}

void testBendAndWheelOff(const midiimport::Library& lib)
{
    Track t;
    t.program(0, 0, 80);
    t.ev(0, 0xE0, 0, 32);  // a semitone down
    t.on(0, 0, 62);
    t.ev(48, 0xE0, 0, 64);  // back
    t.ev(48, 0xB0, 1, 64);  // the mod wheel up
    t.off(192, 0, 62);
    const midi::File f = Parsed(Smf(0, 96, {t}));
    midiimport::Options o;
    o.source[0] = 0;
    o.pitchBend = false;
    o.modWheel = false;
    midiimport::Result r;
    std::string err;
    CHECK(midiimport::Convert(f, o, lib, r, err));
    CHECK_EQ(At(*r.modules[0], 0, 0).Note, 38);  // the real note
    CHECK_EQ(At(*r.modules[0], 0, 0).AdditionalCommand.Number, 0);
    CHECK(!r.modules[0]->Samples[2]);  // no vibrato variant
}

void testAyMode(const midiimport::Library& lib)
{
    // the boards' MIDI: CC 70 MONO, chip 1 A a tone+noise note at level 3 with
    // noise period 16 (2 MHz), chip 2 C (channel 6) an envelope note, then a
    // level change mid-note
    Track t;
    t.tempo(0, 500000);
    t.ev(0, 0xB0, 70, 80);
    t.ev(0, 0xB0, 112, 3);
    t.ev(0, 0xB0, 113, 3);
    t.ev(0, 0xB0, 114, 16);
    t.on(0, 0, 60, 127);
    t.ev(48, 0xB0, 113, 9);   // row 2: level 9
    t.off(96, 0, 60);
    t.ev(96, 0xB5, 112, 5);   // tone + envelope
    t.ev(96, 0xB5, 115, 2);
    t.ev(96, 0xB5, 116, 0);   // envelope period 256
    t.ev(96, 0xB5, 117, 12);
    t.on(96, 5, 48, 100);
    t.off(192, 5, 48);
    const midi::File f = Parsed(Smf(0, 96, {t}));
    const midiimport::Analysis a = midiimport::Analyse(f);
    CHECK(a.ayMidi);
    CHECK_EQ(a.suggestedRowsPerBeat, 4);
    const auto slots = midiimport::SuggestAy(a);
    CHECK_EQ(slots[0], 0);
    CHECK_EQ(slots[5], 5);
    CHECK_EQ(slots[1], -1);
    midiimport::Options o;
    o.mode = 1;
    o.source = slots;
    midiimport::Result r;
    std::string err;
    CHECK(midiimport::Convert(f, o, lib, r, err));
    CHECK_EQ(r.modules.size(), 2);
    const vt::VTM& m0 = *r.modules[0];
    const vt::ChannelLine& c = At(m0, 0, 0);
    CHECK_EQ(c.Note, 36);
    CHECK_EQ(c.Volume, 3);  // exactly CC 113
    const vt::Sample& s0 = *m0.Samples[c.Sample];
    CHECK(s0.Ticks[0].Mixer_Ton && s0.Ticks[0].Mixer_Noise && !s0.Ticks[0].Envelope_Enabled);
    CHECK_EQ(m0.Patterns[0]->Lines[0].Noise, 14);  // 16 at 2 MHz is 14 at 1.75
    CHECK_EQ(At(m0, 2, 0).Volume, 9);              // the level change
    CHECK_EQ(At(m0, 2, 0).Note, -1);
    // chip 2 C: the envelope note, its period and shape
    const vt::VTM& m1 = *r.modules[1];
    const vt::ChannelLine& e = At(m1, 4, 2);
    CHECK_EQ(e.Note, 24);
    CHECK_EQ(e.Envelope, 12);
    CHECK_EQ(m1.Patterns[0]->Lines[4].Envelope, 224);  // 256 at 2 MHz is 224 at 1.75
    CHECK(m1.Samples[e.Sample]->Ticks[0].Envelope_Enabled && m1.Samples[e.Sample]->Ticks[0].Mixer_Ton);
    CHECK_EQ(e.Volume, midiimport::DeviceVolume(100, 127));
    // the boards' volume curve
    CHECK_EQ(midiimport::DeviceVolume(127, 127), 15);
    CHECK_EQ(midiimport::DeviceVolume(1, 127), 8);
    CHECK_EQ(midiimport::DeviceVolume(127, 0), 11);

    // a General MIDI file isn't AY
    Track g;
    g.note(0, 96, 9, 36);
    CHECK(!midiimport::Analyse(Parsed(Smf(0, 96, {g}))).ayMidi);
}

void testRolesAndBuzz(const midiimport::Library& lib)
{
    // a bass (Fingered Bass, C2 and C4), a lead and a pad
    Track t;
    t.program(0, 0, 33);
    t.program(0, 1, 80);
    t.program(0, 2, 89);
    t.on(0, 0, 36, 127);
    t.on(0, 1, 72, 127);
    t.on(0, 2, 60, 127);
    t.off(96, 0, 36);
    t.off(96, 1, 72);
    t.off(96, 2, 60);
    t.note(96, 96, 0, 60, 127);
    const midi::File f = Parsed(Smf(0, 96, {t}));
    midiimport::Options o;
    o.source = {1, 0, 2, -1, -1, -1, -1, -1, -1};
    midiimport::Result r;
    std::string err;
    CHECK(midiimport::Convert(f, o, lib, r, err));
    const vt::VTM& m = *r.modules[0];
    // the bass's C2 buzzes: the envelope's sawtooth at its pitch
    const vt::ChannelLine& b = At(m, 0, 1);
    CHECK_EQ(b.Note, 12);
    CHECK_EQ(b.Envelope, 8);
    CHECK_EQ(m.Patterns[0]->Lines[0].Envelope, std::lround(vt::VTModule::GetNoteFreq(vt::NoteTableType::ASM, 12) / 16.0));
    CHECK(m.Samples[b.Sample]->Ticks[0].Envelope_Enabled);
    // its C4 (above 150 Hz) doesn't
    CHECK_EQ(At(m, 4, 1).Envelope, 15);
    // lead at 15, the pad at 11
    CHECK_EQ(At(m, 0, 0).Volume, 15);
    CHECK_EQ(At(m, 0, 2).Volume, 11);
    // off: no buzz, the pad at 15
    o.buzzBass = false;
    o.balanceLevels = false;
    CHECK(midiimport::Convert(f, o, lib, r, err));
    CHECK_EQ(At(*r.modules[0], 0, 1).Envelope, 15);
    CHECK_EQ(At(*r.modules[0], 0, 2).Volume, 15);

    // the AY templates: their .ini loads; a pluck has its octave-up attack ornament
    midiimport::Library ayLib;
    CHECK(ayLib.Load(VT_DATA "/MidiImportAY.ini", VT_DATA "/Samples", err));
    CHECK(ayLib.AttackFor(24).size() == 1 && ayLib.AttackFor(24)[0] == 12);
    Track g;
    g.program(0, 0, 24);
    g.note(0, 96, 0, 64, 127);
    const midi::File gf = Parsed(Smf(0, 96, {g}));
    midiimport::Options go;
    go.source[0] = 0;
    CHECK(midiimport::Convert(gf, go, ayLib, r, err));
    const vt::ChannelLine& p = At(*r.modules[0], 0, 0);
    CHECK(p.Ornament > 0);
    const vt::Ornament& orn = *r.modules[0]->Ornaments[p.Ornament];
    CHECK_EQ(orn.Length, 2);
    CHECK_EQ(orn.Offsets[0], 12);
    CHECK_EQ(orn.Offsets[1], 0);
    CHECK_EQ(orn.Loop, 1);
    CHECK(r.warnings.empty());
}

int main()
{
    const midiimport::Library lib = TheLibrary();
    testParser();
    testVolume();
    testMelody(lib);
    testChords(lib);
    testDrumsAndTempo(lib);
    testPatternsAndChips(lib);
    testSuggest();
    testWavToSample();
    testVibrato(lib);
    testPitchBend(lib);
    testOptions(lib);
    testBendAndWheelOff(lib);
    testAyMode(lib);
    testRolesAndBuzz(lib);
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
