#include "import/MidiFile.h"

#include <algorithm>
#include <fstream>
#include <iterator>

namespace midi {

namespace {

struct Reader {
    const uint8_t* p;
    const uint8_t* end;
    bool ok = true;

    size_t left() const { return static_cast<size_t>(end - p); }
    uint8_t u8()
    {
        if (p >= end) {
            ok = false;
            return 0;
        }
        return *p++;
    }
    uint32_t be(int bytes)
    {
        uint32_t v = 0;
        for (int i = 0; i < bytes; i++)
            v = (v << 8) | u8();
        return v;
    }
    uint32_t vlq()
    {
        uint32_t v = 0;
        for (int i = 0; i < 4; i++) {
            const uint8_t c = u8();
            v = (v << 7) | (c & 0x7F);
            if (!(c & 0x80))
                return v;
        }
        ok = false;  // longer than the 4 bytes the standard allows
        return v;
    }
};

// One track chunk's events (with running status) into `out`.
void ReadTrack(Reader r, uint16_t track, File& file)
{
    uint64_t tick = 0;
    uint8_t status = 0;
    while (r.ok && r.left() > 0) {
        tick += r.vlq();
        if (!r.ok)
            break;
        uint8_t first = r.u8();
        if (first == 0xFF) {  // meta
            const uint8_t type = r.u8();
            const uint32_t len = r.vlq();
            if (!r.ok || len > r.left())
                break;
            const uint8_t* d = r.p;
            r.p += len;
            if (type == 0x2F)  // end of track
                break;
            Event e;
            e.tick = tick;
            e.track = track;
            if (type == 0x51 && len == 3) {
                e.type = EventType::Tempo;
                e.value = static_cast<int32_t>((d[0] << 16) | (d[1] << 8) | d[2]);
                if (e.value > 0)
                    file.events.push_back(e);
            } else if (type == 0x58 && len >= 2) {
                e.type = EventType::TimeSignature;
                e.a = d[0];
                e.b = d[1];
                if (e.a > 0 && e.b < 8)
                    file.events.push_back(e);
            } else if (type == 0x03 || type == 0x06) {
                e.type = type == 0x03 ? EventType::TrackName : EventType::Marker;
                e.text.assign(reinterpret_cast<const char*>(d), len);
                if (type == 0x03 && file.trackNames[track].empty())
                    file.trackNames[track] = e.text;
                file.events.push_back(std::move(e));
            }
            continue;
        }
        if (first == 0xF0 || first == 0xF7) {  // sysex: skipped
            const uint32_t len = r.vlq();
            if (!r.ok || len > r.left())
                break;
            r.p += len;
            continue;
        }
        uint8_t a;
        if (first & 0x80) {
            status = first;
            a = r.u8();
        } else {
            if (!status)  // data with no status before it
                break;
            a = first;
        }
        const uint8_t kind = status & 0xF0;
        uint8_t b = 0;
        if (kind != 0xC0 && kind != 0xD0)
            b = r.u8();
        if (!r.ok)
            break;
        Event e;
        e.tick = tick;
        e.track = track;
        e.channel = status & 0x0F;
        e.a = a & 0x7F;
        e.b = b & 0x7F;
        switch (kind) {
        case 0x80: e.type = EventType::NoteOff; break;
        case 0x90: e.type = e.b ? EventType::NoteOn : EventType::NoteOff; break;
        case 0xB0: e.type = EventType::Controller; break;
        case 0xC0: e.type = EventType::Program; break;
        case 0xE0:
            e.type = EventType::PitchBend;
            e.value = ((e.b << 7) | e.a) - 8192;
            break;
        default: continue;  // aftertouch: not imported
        }
        file.events.push_back(std::move(e));
    }
}

}  // namespace

bool Parse(const uint8_t* data, size_t size, File& file, std::string& error)
{
    file = File{};
    Reader r{data, data + size};
    // a RIFF RMID wraps the SMF in a "data" chunk
    if (size >= 20 && std::equal(data, data + 4, "RIFF") && std::equal(data + 8, data + 12, "RMID")) {
        r.p = data + 12;
        while (r.left() >= 8) {
            const bool isData = std::equal(r.p, r.p + 4, "data");
            r.p += 4;
            const uint32_t len = r.u8() | (r.u8() << 8) | (r.u8() << 16) | (static_cast<uint32_t>(r.u8()) << 24);
            if (isData) {
                r.end = r.p + std::min<size_t>(len, r.left());
                break;
            }
            r.p += std::min<size_t>(len + (len & 1), r.left());
        }
    }
    if (r.left() < 14 || !std::equal(r.p, r.p + 4, "MThd")) {
        error = "Not a MIDI file.";
        return false;
    }
    r.p += 4;
    const uint32_t hlen = r.be(4);
    if (hlen < 6 || hlen > r.left()) {
        error = "Not a MIDI file.";
        return false;
    }
    const uint8_t* afterHeader = r.p + hlen;
    file.format = static_cast<int>(r.be(2));
    const int tracks = static_cast<int>(r.be(2));
    const uint16_t division = static_cast<uint16_t>(r.be(2));
    r.p = afterHeader;
    if (division & 0x8000) {
        // SMPTE: frames a second x ticks a frame; read at 120 BPM, a tempo
        // event can't change it
        const int fps = 256 - (division >> 8);
        const int tpf = division & 0xFF;
        file.ppq = std::max(1, fps * tpf / 2);
    } else {
        file.ppq = division ? division : 96;
    }
    file.trackNames.assign(static_cast<size_t>(tracks), "");
    int found = 0;
    while (found < tracks && r.left() >= 8) {
        const bool isTrack = std::equal(r.p, r.p + 4, "MTrk");
        r.p += 4;
        uint32_t len = r.be(4);
        len = static_cast<uint32_t>(std::min<size_t>(len, r.left()));  // a cut-short last track
        if (isTrack) {
            ReadTrack(Reader{r.p, r.p + len}, static_cast<uint16_t>(found), file);
            found++;
        }
        r.p += len;
    }
    file.tracks = found;
    file.trackNames.resize(static_cast<size_t>(found));
    if (found == 0) {
        error = "The MIDI file has no tracks.";
        return false;
    }
    if (division & 0x8000)
        std::erase_if(file.events, [](const Event& e) { return e.type == EventType::Tempo; });
    // format 2's tracks are songs of their own, one after another
    if (file.format == 2) {
        uint64_t offset = 0;
        for (int t = 0; t < found; t++) {
            uint64_t last = 0;
            for (Event& e : file.events)
                if (e.track == t) {
                    e.tick += offset;
                    last = std::max(last, e.tick);
                }
            offset = last;
        }
    }
    std::stable_sort(file.events.begin(), file.events.end(),
                     [](const Event& x, const Event& y) { return x.tick < y.tick; });
    return true;
}

bool Load(const std::string& path, File& file, std::string& error)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "Could not open the file.";
        return false;
    }
    const std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return Parse(data.data(), data.size(), file, error);
}

const char* ProgramName(int program)
{
    static const char* const names[128] = {
        "Acoustic Grand Piano", "Bright Acoustic Piano", "Electric Grand Piano", "Honky-tonk Piano",
        "Electric Piano 1", "Electric Piano 2", "Harpsichord", "Clavinet",
        "Celesta", "Glockenspiel", "Music Box", "Vibraphone", "Marimba", "Xylophone", "Tubular Bells", "Dulcimer",
        "Drawbar Organ", "Percussive Organ", "Rock Organ", "Church Organ", "Reed Organ", "Accordion", "Harmonica",
        "Tango Accordion",
        "Nylon Guitar", "Steel Guitar", "Jazz Guitar", "Clean Guitar", "Muted Guitar", "Overdriven Guitar",
        "Distortion Guitar", "Guitar Harmonics",
        "Acoustic Bass", "Fingered Bass", "Picked Bass", "Fretless Bass", "Slap Bass 1", "Slap Bass 2",
        "Synth Bass 1", "Synth Bass 2",
        "Violin", "Viola", "Cello", "Contrabass", "Tremolo Strings", "Pizzicato Strings", "Orchestral Harp",
        "Timpani",
        "String Ensemble 1", "String Ensemble 2", "Synth Strings 1", "Synth Strings 2", "Choir Aahs", "Voice Oohs",
        "Synth Voice", "Orchestra Hit",
        "Trumpet", "Trombone", "Tuba", "Muted Trumpet", "French Horn", "Brass Section", "Synth Brass 1",
        "Synth Brass 2",
        "Soprano Sax", "Alto Sax", "Tenor Sax", "Baritone Sax", "Oboe", "English Horn", "Bassoon", "Clarinet",
        "Piccolo", "Flute", "Recorder", "Pan Flute", "Blown Bottle", "Shakuhachi", "Whistle", "Ocarina",
        "Square Lead", "Sawtooth Lead", "Calliope Lead", "Chiff Lead", "Charang Lead", "Voice Lead", "Fifths Lead",
        "Bass + Lead",
        "New Age Pad", "Warm Pad", "Polysynth Pad", "Choir Pad", "Bowed Pad", "Metallic Pad", "Halo Pad",
        "Sweep Pad",
        "Rain", "Soundtrack", "Crystal", "Atmosphere", "Brightness", "Goblins", "Echoes", "Sci-fi",
        "Sitar", "Banjo", "Shamisen", "Koto", "Kalimba", "Bagpipe", "Fiddle", "Shanai",
        "Tinkle Bell", "Agogo", "Steel Drums", "Woodblock", "Taiko Drum", "Melodic Tom", "Synth Drum",
        "Reverse Cymbal",
        "Guitar Fret Noise", "Breath Noise", "Seashore", "Bird Tweet", "Telephone Ring", "Helicopter", "Applause",
        "Gunshot",
    };
    return program >= 0 && program < 128 ? names[program] : "";
}

const char* FamilyName(int family)
{
    static const char* const names[16] = {
        "Piano", "Chromatic Percussion", "Organ", "Guitar", "Bass", "Strings", "Ensemble", "Brass",
        "Reed", "Pipe", "Synth Lead", "Synth Pad", "Synth Effects", "Ethnic", "Percussive", "Sound Effects",
    };
    return family >= 0 && family < 16 ? names[family] : "";
}

const char* DrumName(int key)
{
    static const char* const names[] = {
        "Acoustic Bass Drum", "Bass Drum", "Side Stick", "Acoustic Snare", "Hand Clap", "Electric Snare",
        "Low Floor Tom", "Closed Hi-Hat", "High Floor Tom", "Pedal Hi-Hat", "Low Tom", "Open Hi-Hat",
        "Low-Mid Tom", "Hi-Mid Tom", "Crash Cymbal 1", "High Tom", "Ride Cymbal 1", "Chinese Cymbal",
        "Ride Bell", "Tambourine", "Splash Cymbal", "Cowbell", "Crash Cymbal 2", "Vibraslap",
        "Ride Cymbal 2", "Hi Bongo", "Low Bongo", "Mute Hi Conga", "Open Hi Conga", "Low Conga",
        "High Timbale", "Low Timbale", "High Agogo", "Low Agogo", "Cabasa", "Maracas",
        "Short Whistle", "Long Whistle", "Short Guiro", "Long Guiro", "Claves", "Hi Wood Block",
        "Low Wood Block", "Mute Cuica", "Open Cuica", "Mute Triangle", "Open Triangle",
    };
    return key >= 35 && key <= 81 ? names[key - 35] : "Drum";
}

}  // namespace midi
