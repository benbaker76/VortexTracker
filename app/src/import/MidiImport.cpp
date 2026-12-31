#include "import/MidiImport.h"
#include "import/WavToSample.h"

#include <vt/Constants.h>
#include <vt/Ornament.h>
#include <vt/Pattern.h>
#include <vt/Sample.h>
#include <vt/VTModule.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <climits>
#include <set>
#include <sstream>

namespace midiimport {

namespace {

std::string Trim(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos)
        return "";
    const size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

// "C-3", "C#3" (VT's notation, C-1 = 0) or a number
int ParseNote(const std::string& text, int fallback)
{
    const std::string t = Trim(text);
    if (t.size() == 3 && t[0] >= 'A' && t[0] <= 'G' && (t[1] == '-' || t[1] == '#') && t[2] >= '1' && t[2] <= '8') {
        static const int semis[7] = {9, 11, 0, 2, 4, 5, 7};  // A..G
        const int n = (t[2] - '1') * 12 + semis[t[0] - 'A'] + (t[1] == '#' ? 1 : 0);
        return std::clamp(n, 0, vt::NoteCount - 1);
    }
    try {
        return std::clamp(std::stoi(t), 0, vt::NoteCount - 1);
    } catch (...) {
        return fallback;
    }
}

struct TempoMap {
    struct Point {
        uint64_t tick;
        int us;  // a quarter note
    };
    std::vector<Point> points;
    int ppq = 96;

    explicit TempoMap(const midi::File& f) : ppq(f.ppq)
    {
        for (const midi::Event& e : f.events)
            if (e.type == midi::EventType::Tempo) {
                if (!points.empty() && points.back().tick == e.tick)
                    points.back().us = e.value;
                else
                    points.push_back({e.tick, e.value});
            }
        if (points.empty() || points.front().tick != 0)
            points.insert(points.begin(), {0, 500000});
    }
    double Seconds(uint64_t tick) const
    {
        double s = 0;
        for (size_t i = 0; i < points.size(); i++) {
            const uint64_t from = points[i].tick;
            if (tick <= from)
                break;
            const uint64_t to = i + 1 < points.size() ? std::min(tick, points[i + 1].tick) : tick;
            s += static_cast<double>(to - from) * points[i].us / 1e6 / ppq;
        }
        return s;
    }
};

struct Note {
    uint64_t start = 0, end = 0;
    int key = 60;
    double velocity = 100;  // scaled by volume and expression
    int program = 0;
    int channel = 0;
    int modulation = 0;  // the mod wheel's highest while it sounds (CC1)
    int rawVelocity = 100;
};

// A controller's value over time: the last set at or before a tick.
struct Timeline {
    std::vector<std::pair<uint64_t, int>> v;
    int initial = 0;
    void Set(uint64_t tick, int value) { v.push_back({tick, value}); }
    int At(uint64_t tick) const
    {
        auto it = std::upper_bound(v.begin(), v.end(), tick, [](uint64_t t, const auto& p) { return t < p.first; });
        return it == v.begin() ? initial : std::prev(it)->second;
    }
};

// AY mode: the boards' MIDI state over time. Per channel the AY voice
// controls' mixer (CC 112) and level (CC 113) and the expression (CC 7 / 11);
// per chip (channel / 3) the noise period, envelope period and shape (CC
// 114-117, or the chip-wide CC 17, 74, 75 of the Pi3's own map).
struct AyState {
    std::array<Timeline, 16> mixer, level, expr;
    std::array<Timeline, 3> noise, envPeriod, envShape;

    explicit AyState(const midi::File& f)
    {
        for (int ch = 0; ch < 16; ch++) {
            mixer[static_cast<size_t>(ch)].initial = 1;
            expr[static_cast<size_t>(ch)].initial = 127;
        }
        for (auto& t : envShape)
            t.initial = 8;
        std::array<int, 3> msb{};
        for (const midi::Event& e : f.events) {
            if (e.type != midi::EventType::Controller)
                continue;
            const size_t ch = e.channel, chip = std::min<size_t>(ch / 3, 2);
            switch (e.a) {
            case 112: mixer[ch].Set(e.tick, e.b & 7); break;
            case 113: level[ch].Set(e.tick, std::min<int>(e.b, 15)); break;
            case 7:
            case 11: expr[ch].Set(e.tick, e.b); break;
            case 121:
                mixer[ch].Set(e.tick, 1);
                level[ch].Set(e.tick, 0);
                expr[ch].Set(e.tick, 127);
                break;
            case 114:
                if (ch < 9)
                    noise[chip].Set(e.tick, std::min<int>(e.b, 31));
                break;
            case 115:
                if (ch < 9)
                    msb[chip] = e.b;
                break;
            case 116:
                if (ch < 9)
                    envPeriod[chip].Set(e.tick, (msb[chip] << 7) | e.b);
                break;
            case 117:
                if (ch < 9)
                    envShape[chip].Set(e.tick, e.b & 15);
                break;
            case 17:  // the Pi3's: all chips, value x 31 / 127
                for (auto& t : noise)
                    t.Set(e.tick, e.b * 31 / 127);
                break;
            case 74:  // the Pi3's envelope mode: R11 = 127 - value, R12 = 0
                for (auto& t : envPeriod)
                    t.Set(e.tick, 127 - e.b);
                break;
            case 75:  // the Pi3's: 4 shapes by quarter
                for (auto& t : envShape)
                    t.Set(e.tick, e.b < 32 ? 8 : e.b < 64 ? 10 : e.b < 96 ? 12 : 14);
                break;
            default: break;
            }
        }
    }
};

// a period on the boards' 2 MHz chips as one at the song's clock
int FromDevicePeriod(int period, int chipFreq) { return static_cast<int>(std::lround(period * (chipFreq / 2000000.0))); }

// R13 in the envelope column (1..14): 0..3 sound as 9, 15 as 4..7
int EnvelopeColumn(int shape)
{
    shape &= 15;
    return shape < 4 ? 9 : shape == 15 ? 4 : shape;
}

// Every note, its program and loudness when it starts.
std::vector<Note> Notes(const midi::File& f)
{
    std::vector<Note> notes;
    std::array<int, 16> program{};
    std::array<int, 16> volume, expression;
    volume.fill(100);
    expression.fill(127);
    // open notes by channel and key: indices into `notes`
    std::map<std::pair<int, int>, std::vector<size_t>> open;
    uint64_t last = 0;
    for (const midi::Event& e : f.events) {
        last = std::max(last, e.tick);
        const int ch = e.channel;
        switch (e.type) {
        case midi::EventType::Program: program[ch] = e.a; break;
        case midi::EventType::Controller:
            if (e.a == 7)
                volume[ch] = e.b;
            else if (e.a == 11)
                expression[ch] = e.b;
            else if (e.a == 121) {  // reset all controllers
                volume[ch] = 100;
                expression[ch] = 127;
            } else if (e.a == 123 || e.a == 120) {  // all notes / sound off
                for (auto& [k, list] : open)
                    if (k.first == ch) {
                        for (size_t i : list)
                            notes[i].end = e.tick;
                        list.clear();
                    }
            }
            break;
        case midi::EventType::NoteOn: {
            auto& list = open[{ch, e.a}];
            for (size_t i : list)  // the same key again: the earlier one ends
                notes[i].end = e.tick;
            list.clear();
            Note n;
            n.start = e.tick;
            n.end = e.tick;
            n.key = e.a;
            n.velocity = std::min(127.0, e.b * (volume[ch] / 100.0) * (expression[ch] / 127.0));
            n.program = program[ch];
            n.channel = ch;
            n.rawVelocity = e.b;
            list.push_back(notes.size());
            notes.push_back(n);
            break;
        }
        case midi::EventType::NoteOff: {
            auto it = open.find({ch, e.a});
            if (it != open.end() && !it->second.empty()) {
                notes[it->second.front()].end = e.tick;
                it->second.erase(it->second.begin());
            }
            break;
        }
        default: break;
        }
    }
    for (auto& [k, list] : open)
        for (size_t i : list)
            notes[i].end = std::max(last, notes[i].start);
    // the mod wheel while each note sounds (it is often moved after the note starts)
    std::array<std::vector<std::pair<uint64_t, int>>, 16> wheel;
    for (const midi::Event& e : f.events)
        if (e.type == midi::EventType::Controller && e.a == 1)
            wheel[e.channel].push_back({e.tick, e.b});
    for (Note& n : notes) {
        int at = 0;
        for (const auto& [tick, v] : wheel[static_cast<size_t>(n.channel)]) {
            if (tick <= n.start)
                at = v;
            else if (tick < n.end)
                at = std::max(at, v);
            else
                break;
        }
        n.modulation = at;
    }
    std::stable_sort(notes.begin(), notes.end(), [](const Note& a, const Note& b) { return a.start < b.start; });
    return notes;
}

double IntHz() { return vt::VTM().IntFreq / 1000.0; }

int SpeedFor(int us, int rowsPerBeat)
{
    const double bpm = 60e6 / us;
    return std::clamp(static_cast<int>(std::lround(IntHz() * 60.0 / (bpm * rowsPerBeat))), 1, 255);
}

// How far the speed's rounding puts `rowsPerBeat` off the tempo (0.05: 5%).
double TempoError(int us, int rowsPerBeat)
{
    const double exact = IntHz() * us / 1e6 / rowsPerBeat;
    return std::abs(std::max(1.0, std::round(exact)) - exact) / exact;
}

// The share of the note starts that fall on a row at `rowsPerBeat`.
double Fit(const std::vector<Note>& notes, int ppq, int rowsPerBeat)
{
    if (notes.empty())
        return 1.0;
    const double rowTicks = static_cast<double>(ppq) / rowsPerBeat;
    int on = 0;
    for (const Note& n : notes) {
        const double x = n.start / rowTicks;
        if (std::abs(x - std::round(x)) <= 0.15)
            on++;
    }
    return static_cast<double>(on) / notes.size();
}

// The fewest rows a beat (4 at least) that put the note starts on rows, at
// a speed within 6% of the tempo (a fast tune at 8 rows a beat can only be
// speed 2 or 3: 148 BPM would play at 183).
int SuggestRowsPerBeat(const std::vector<Note>& notes, int ppq, int mainUs)
{
    int best = 4;
    double bestFit = -1;
    for (int r : {4, 6, 8, 12, 16}) {
        if (r > 4 && TempoError(mainUs, r) > 0.06)
            continue;
        const double fit = Fit(notes, ppq, r);
        if (fit >= 0.95)
            return r;
        if (fit > bestFit + 0.02) {
            bestFit = fit;
            best = r;
        }
    }
    // 4 off the tempo too: fewer rows, if the notes still fall on them
    if (best == 4 && TempoError(mainUs, 4) > 0.06)
        for (int r : {3, 2})
            if (TempoError(mainUs, r) <= 0.06 && Fit(notes, ppq, r) >= bestFit - 0.02)
                return r;
    return best;
}

bool IsBassChannel(const ChannelInfo& c) { return !c.drums && (c.program / 8 == 4 || c.averageKey < 48); }

int DrumPriority(int key)
{
    if (key == 35 || key == 36)
        return 3;
    if (key == 38 || key == 40 || key == 37 || key == 39)
        return 2;
    return 1;
}

int VtNote(int key, int transpose)
{
    int n = key - 24 + transpose;  // MIDI's C1 is the ASM table's C-1
    while (n < 0)
        n += 12;
    while (n >= vt::NoteCount)
        n -= 12;
    return n;
}

// a sample name's mark for its vibrato variant (the mod wheel)
const std::string VibratoSuffix = "#vibrato";

struct Cell {
    int row = 0;
    int note = 0;  // VT note, or -2 for R--
    std::string sample;
    std::vector<int8_t> chord;  // the ornament's offsets ({} none)
    std::vector<int8_t> attack;  // an attack ornament: a tick each, then the note
    int volume = 15;
    std::vector<std::pair<int, vt::AdditionalCommand>> slides;  // pitch bend: row, tone slide
    std::vector<std::pair<int, int>> volumes;  // AY mode: row, a new volume while it sounds
    int noise = -1;      // AY mode: the line's noise period (-1: none)
    int envShape = 0;    // AY mode: the envelope column (1..14; 0 none)
    int envPeriod = 0;   // AY mode: the line's envelope period
};

// Pitch bend by channel: (tick, semitones), the bend range as RPN 0 sets it
// (2 semitones until then).
struct Bends {
    std::array<std::vector<std::pair<uint64_t, double>>, 16> at;

    explicit Bends(const midi::File& f, double fixedRange = 0)
    {
        std::array<int, 16> msb, lsb;
        std::array<double, 16> range;
        msb.fill(127);
        lsb.fill(127);
        range.fill(2.0);
        for (const midi::Event& e : f.events) {
            const size_t ch = e.channel;
            if (e.type == midi::EventType::Controller) {
                if (e.a == 101)
                    msb[ch] = e.b;
                else if (e.a == 100)
                    lsb[ch] = e.b;
                else if (e.a == 6 && msb[ch] == 0 && lsb[ch] == 0)
                    range[ch] = std::clamp<int>(e.b, 1, 24);
            } else if (e.type == midi::EventType::PitchBend) {
                at[ch].push_back({e.tick, e.value / 8192.0 * (fixedRange > 0 ? fixedRange : range[ch])});
            }
        }
    }
    double At(int channel, uint64_t tick) const
    {
        const auto& v = at[static_cast<size_t>(channel)];
        auto it = std::upper_bound(v.begin(), v.end(), tick, [](uint64_t t, const auto& p) { return t < p.first; });
        return it == v.begin() ? 0.0 : std::prev(it)->second;
    }
    bool Moves(int channel, uint64_t from, uint64_t to) const
    {
        for (const auto& [t, b] : at[static_cast<size_t>(channel)])
            if (t > from && t < to)
                return true;
        return false;
    }
};

}  // namespace

std::string ChannelInfo::Describe() const
{
    std::string what;
    if (ay)
        what = channel < 9 ? std::string("Chip ") + static_cast<char>('1' + channel / 3) + " " + static_cast<char>('A' + channel % 3) : "";
    else
        what = drums ? "Drums" : midi::ProgramName(program);
    std::string s = "Ch " + std::to_string(channel + 1) + " " + what;
    if (!trackName.empty() && trackName != what)
        s += " (" + trackName + ")";
    s += ", " + std::to_string(notes) + " notes";
    if (maxPolyphony > 1)
        s += ", " + std::to_string(maxPolyphony) + " at once";
    return s;
}

int VolumeFor(double velocity)
{
    if (velocity <= 0)
        return 1;
    // General MIDI's curve, then the YM level nearest (the volume column
    // scales a sample's level 15 to itself: PT3VolumeTable[v][15] = v)
    const double db = 40.0 * std::log10(std::min(velocity, 127.0) / 127.0);
    return std::max(1, wavsample::NearestLevel(db, true));
}

bool Library::Load(const std::string& iniPath, const std::string& dir, std::string& error)
{
    std::ifstream in(iniPath);
    if (!in) {
        error = "Could not read " + iniPath;
        return false;
    }
    samplesDir = dir;
    std::string section, line;
    while (std::getline(in, line)) {
        const size_t semi = line.find(';');
        if (semi != std::string::npos)
            line.resize(semi);
        line = Trim(line);
        if (line.empty())
            continue;
        if (line.front() == '[') {
            section = line;
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string key = Trim(line.substr(0, eq)), value = Trim(line.substr(eq + 1));
        int n = -1;
        try {
            n = std::stoi(key);
        } catch (...) {
        }
        // "path" or "path,12 19": a sample and its attack ornament
        auto pathOf = [](const std::string& v) { return Trim(v.substr(0, v.find(','))); };
        auto attackOf = [](const std::string& v) {
            std::vector<int8_t> a;
            const size_t comma = v.find(',');
            if (comma == std::string::npos)
                return a;
            std::istringstream in(v.substr(comma + 1));
            int x;
            while (in >> x && a.size() < 8)
                a.push_back(static_cast<int8_t>(std::clamp(x, -36, 36)));
            return a;
        };
        if (section == "[Families]" && n >= 0 && n < 16) {
            families[static_cast<size_t>(n)] = pathOf(value);
            familyAttacks[static_cast<size_t>(n)] = attackOf(value);
        } else if (section == "[Programs]" && n >= 0 && n < 128) {
            programs[n] = pathOf(value);
            programAttacks[n] = attackOf(value);
        } else if (section == "[Drums]") {
            Drum d;
            const size_t comma = value.find(',');
            d.sample = Trim(value.substr(0, comma));
            d.note = comma == std::string::npos ? 36 : ParseNote(value.substr(comma + 1), 36);
            if (key == "Default")
                drumDefault = d;
            else if (n >= 0 && n < 128)
                drums[n] = d;
        }
    }
    for (const std::string& f : families)
        if (f.empty()) {
            error = iniPath + " names no sample for some program families.";
            return false;
        }
    return true;
}

const std::vector<int8_t>& Library::AttackFor(int program) const
{
    auto it = programAttacks.find(program);
    if (it != programAttacks.end())
        return it->second;
    return familyAttacks[static_cast<size_t>(std::clamp(program, 0, 127) / 8)];
}

const std::string& Library::ForProgram(int program) const
{
    auto it = programs.find(program);
    return it != programs.end() ? it->second : families[static_cast<size_t>(std::clamp(program, 0, 127) / 8)];
}

const Library::Drum& Library::ForDrum(int key) const
{
    auto it = drums.find(key);
    return it != drums.end() ? it->second : drumDefault;
}

Analysis Analyse(const midi::File& file, int drumChannel)
{
    Analysis a;
    a.ppq = file.ppq;
    const TempoMap tempo(file);
    a.bpm = 60e6 / tempo.points.front().us;
    for (const std::string& n : file.trackNames)
        if (!Trim(n).empty()) {
            a.title = Trim(n);
            break;
        }
    for (const midi::Event& e : file.events)
        if (e.type == midi::EventType::TimeSignature) {
            a.beatsPerBar = e.a;
            a.beatUnit = 1 << e.b;
            break;
        }
    const std::vector<Note> notes = Notes(file);
    uint64_t last = 0;
    std::array<ChannelInfo, 16> ch{};
    std::array<double, 16> keySum{};
    std::array<bool, 16> named{};
    for (int i = 0; i < 16; i++) {
        ch[static_cast<size_t>(i)].channel = i;
        ch[static_cast<size_t>(i)].drums = i == drumChannel;
    }
    // the track that first plays on a channel names it
    for (const midi::Event& e : file.events)
        if (e.type == midi::EventType::NoteOn && !named[e.channel]) {
            named[e.channel] = true;
            if (e.track < file.trackNames.size())
                ch[e.channel].trackName = Trim(file.trackNames[e.track]);
        }
    for (const Note& n : notes) {
        ChannelInfo& c = ch[static_cast<size_t>(n.channel)];
        if (c.notes == 0)
            c.program = n.program;
        c.notes++;
        c.lowest = std::min(c.lowest, n.key);
        c.highest = std::max(c.highest, n.key);
        keySum[static_cast<size_t>(n.channel)] += n.key;
        last = std::max(last, n.end);
    }
    a.suggestedRowsPerBeat = SuggestRowsPerBeat(notes, file.ppq, tempo.points.front().us);
    // notes at once, on the rows they will be on
    const double rowTicks = static_cast<double>(file.ppq) / a.suggestedRowsPerBeat;
    for (int c = 0; c < 16; c++) {
        std::vector<std::pair<long long, int>> edges;
        for (const Note& n : notes)
            if (n.channel == c) {
                const long long s = std::llround(n.start / rowTicks);
                const long long e = std::max(s + 1, std::llround(n.end / rowTicks));
                edges.push_back({s, 1});
                edges.push_back({e, -1});
            }
        std::sort(edges.begin(), edges.end());  // ends (-1) before starts at a row
        int at = 0;
        for (const auto& [row, d] : edges)
            ch[static_cast<size_t>(c)].maxPolyphony = std::max(ch[static_cast<size_t>(c)].maxPolyphony, at += d);
    }
    for (int i = 0; i < 16; i++) {
        ChannelInfo& c = ch[static_cast<size_t>(i)];
        if (c.notes == 0)
            continue;
        c.averageKey = keySum[static_cast<size_t>(i)] / c.notes;
        a.channels.push_back(c);
    }
    a.seconds = tempo.Seconds(last);
    // the boards' MIDI: CC 70 (MONO) or the AY voice controls, channels 1-9 only
    bool boardCCs = false, high = false;
    for (const midi::Event& e : file.events) {
        if (e.type == midi::EventType::Controller && (e.a == 70 || (e.a >= 112 && e.a <= 117)))
            boardCCs = true;
        if ((e.type == midi::EventType::NoteOn) && e.channel >= 9)
            high = true;
    }
    a.ayMidi = boardCCs && !high;
    if (a.ayMidi) {
        // a row a quarter of a beat, as the export writes them (the song's own speed)
        a.suggestedRowsPerBeat = 4;
        for (ChannelInfo& c : a.channels) {
            c.drums = false;
            c.ay = true;
        }
    }
    return a;
}

int DeviceVolume(int velocity, int expression)
{
    // voice_manager.cpp noteOn(): 2 + pow(vel / 127, 0.15) * 13; effects.cpp:
    // expr' = 127 - (127 - expr) * 0.3, volume * expr' / 127
    const double curve = std::pow(std::clamp(velocity, 0, 127) / 127.0, 0.15);
    const int volume = static_cast<int>(2.0 + curve * 13.0 + 0.5);
    const int effective = 127 - static_cast<int>((127 - std::clamp(expression, 0, 127)) * 0.3f);
    return (volume * effective + 63) / 127;
}

std::array<int, Slots> SuggestAy(const Analysis& analysis)
{
    std::array<int, Slots> slots;
    slots.fill(-1);
    for (const ChannelInfo& c : analysis.channels)
        if (c.channel < Slots)
            slots[static_cast<size_t>(c.channel)] = c.channel;
    return slots;
}

int BarPatternLength(const Analysis& a, int rowsPerBeat)
{
    // a bar's rows: its beats in quarter notes, times the rows a quarter
    const int bar = std::max(1, static_cast<int>(std::lround(a.beatsPerBar * 4.0 / std::max(1, a.beatUnit) * rowsPerBeat)));
    if (bar >= 64)
        return std::min(bar, vt::MaxPatternLength);
    return bar * (64 / bar);
}

std::array<int, Slots> Suggest(const Analysis& analysis, int chips)
{
    std::array<int, Slots> slots;
    slots.fill(-1);
    const int n = std::clamp(chips, 1, 3) * 3;
    // drums, then the bass, then by notes
    std::vector<const ChannelInfo*> order;
    for (const ChannelInfo& c : analysis.channels)
        order.push_back(&c);
    std::stable_sort(order.begin(), order.end(), [](const ChannelInfo* x, const ChannelInfo* y) { return x->notes > y->notes; });
    std::vector<const ChannelInfo*> picked;
    auto drums = std::find_if(order.begin(), order.end(), [](const ChannelInfo* c) { return c->drums; });
    const ChannelInfo* bass = nullptr;
    for (const ChannelInfo* c : order)
        if (IsBassChannel(*c) && (!bass || c->averageKey < bass->averageKey))
            bass = c;
    // the melody: the busiest of the rest
    const ChannelInfo* melody = nullptr;
    for (const ChannelInfo* c : order)
        if (!c->drums && c != bass) {
            melody = c;
            break;
        }
    if (melody)
        picked.push_back(melody);
    if (bass)
        picked.push_back(bass);
    if (drums != order.end())
        picked.push_back(*drums);
    for (const ChannelInfo* c : order)
        if (std::find(picked.begin(), picked.end(), c) == picked.end())
            picked.push_back(c);
    int used = 0;
    for (const ChannelInfo* c : picked) {
        if (used == n)
            break;
        slots[static_cast<size_t>(used++)] = c->channel;
    }
    // spare channels: the parts that play the most notes at once, a voice each
    while (used < n) {
        const ChannelInfo* best = nullptr;
        int bestSpare = 0;
        for (const ChannelInfo* c : picked) {
            if (c->drums)
                continue;
            const int have = static_cast<int>(std::count(slots.begin(), slots.begin() + used, c->channel));
            const int spare = std::min(c->maxPolyphony, 3) - have;
            if (spare > bestSpare) {
                bestSpare = spare;
                best = c;
            }
        }
        if (!best)
            break;
        slots[static_cast<size_t>(used++)] = best->channel;
    }
    return slots;
}

bool Convert(const midi::File& file, const Options& options, const Library& library, Result& result,
             std::string& error)
{
    result = Result{};
    const TempoMap tempo(file);
    const std::vector<Note> notes = Notes(file);
    const Analysis analysis = Analyse(file, options.drumChannel);
    const int rpb = options.rowsPerBeat > 0 ? options.rowsPerBeat : analysis.suggestedRowsPerBeat;
    result.rowsPerBeat = rpb;
    const double rowTicks = static_cast<double>(file.ppq) / rpb;
    auto rowOf = [rowTicks](uint64_t tick) { return static_cast<int>(std::llround(tick / rowTicks)); };

    int lastSlot = -1;
    for (int s = 0; s < Slots; s++)
        if (options.source[static_cast<size_t>(s)] >= 0)
            lastSlot = s;
    if (lastSlot < 0) {
        error = "No channels chosen.";
        return false;
    }
    const int chips = lastSlot / 3 + 1;

    std::map<int, const ChannelInfo*> info;
    for (const ChannelInfo& c : analysis.channels)
        info[c.channel] = &c;

    // speeds: the first tempo's, then a B command where it changes
    std::vector<std::pair<int, int>> speeds;  // row, speed
    for (const TempoMap::Point& p : tempo.points) {
        const int s = SpeedFor(p.us, rpb);
        const int row = rowOf(p.tick);
        if (!speeds.empty() && speeds.back().first == row)
            speeds.back().second = s;
        else if (speeds.empty() || speeds.back().second != s)
            speeds.push_back({row, s});
        if (!options.tempoChanges)
            break;  // the first tempo throughout
    }
    result.speed = speeds.front().second;

    auto speedAt = [&speeds](int row) {
        int sp = speeds.front().second;
        for (const auto& [r, v] : speeds)
            if (r <= row)
                sp = v;
        return sp;
    };
    const bool ay = options.mode == 1;
    const AyState ayState(file);
    const Bends bends(file, ay ? 2.0 : 0.0);  // the boards' bend range is fixed
    const int chipFreq = vt::VTM().ChipFreq;
    int droppedSlides = 0;

    // the notes of each AY channel
    std::array<std::vector<Cell>, Slots> cells;
    std::map<int, std::vector<int>> groups;  // MIDI channel -> its AY channels
    for (int s = 0; s <= lastSlot; s++)
        if (options.source[static_cast<size_t>(s)] >= 0)
            groups[options.source[static_cast<size_t>(s)]].push_back(s);
    // General MIDI mode's roles: the melody (the busiest part that isn't the
    // bass or drums), pads (strings, ensembles, choirs, synth pads), the bass
    int leadChannel = -1, leadNotes = -1;
    for (const ChannelInfo& c : analysis.channels)
        if (groups.count(c.channel) && !c.drums && c.channel != options.drumChannel && !IsBassChannel(c) && c.notes > leadNotes) {
            leadChannel = c.channel;
            leadNotes = c.notes;
        }
    auto levelCap = [&](int channel, int program) {
        if (ay || !options.balanceLevels)
            return 15;
        auto it = info.find(channel);
        if (channel == options.drumChannel || channel == leadChannel || (it != info.end() && IsBassChannel(*it->second)))
            return 15;
        const int family = program / 8;
        if (family == 5 || family == 6 || family == 11)
            return 11;
        return 13;
    };
    // each chip's buzz bass: its first AY channel playing the bass
    std::array<int, 3> buzzSlot{-1, -1, -1};
    if (!ay && options.buzzBass)
        for (int s = 0; s <= lastSlot; s++) {
            const int ch = options.source[static_cast<size_t>(s)];
            auto it = info.find(ch);
            if (ch >= 0 && ch != options.drumChannel && it != info.end() && IsBassChannel(*it->second) && buzzSlot[static_cast<size_t>(s / 3)] < 0)
                buzzSlot[static_cast<size_t>(s / 3)] = s;
        }
    int maxRow = 0;
    for (const auto& [channel, slots] : groups) {
        const bool drums = !ay && channel == options.drumChannel;
        auto it = info.find(channel);
        const bool bass = it != info.end() && IsBassChannel(*it->second);
        struct Voice {
            int start = -1, end = -1;
        };
        std::vector<Voice> voices(slots.size());
        struct Placed {
            int slot;
            Cell cell;
            int end;
        };
        std::vector<Placed> placed;
        // the channel's notes, a row at a time
        std::vector<const Note*> mine;
        for (const Note& n : notes)
            if (n.channel == channel)
                mine.push_back(&n);
        for (size_t i = 0; i < mine.size();) {
            const int row = rowOf(mine[i]->start);
            std::vector<const Note*> group;
            while (i < mine.size() && rowOf(mine[i]->start) == row)
                group.push_back(mine[i++]);
            if (ay) {
                // MONO: the voice plays one note; a row's first is its note (the
                // rest are its ornament's steps, which a row can't hold)
                group.resize(1);
            }
            // a key once a row (the loudest)
            std::stable_sort(group.begin(), group.end(), [&](const Note* a, const Note* b) {
                if (drums && DrumPriority(a->key) != DrumPriority(b->key))
                    return DrumPriority(a->key) > DrumPriority(b->key);
                return a->key > b->key;
            });
            group.erase(std::unique(group.begin(), group.end(), [](const Note* a, const Note* b) { return a->key == b->key; }),
                        group.end());
            if (bass && !options.chordsAsArpeggios)
                std::reverse(group.begin(), group.end());  // a bass keeps its lowest notes
            // the free voices first, then the oldest
            std::vector<size_t> order(slots.size());
            for (size_t v = 0; v < order.size(); v++)
                order[v] = v;
            std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
                const bool fa = voices[a].end <= row, fb = voices[b].end <= row;
                if (fa != fb)
                    return fa;
                return voices[a].start < voices[b].start;
            });
            const size_t k = slots.size();
            for (size_t g = 0; g < group.size(); g++) {
                const Note& n = *group[g];
                const bool last = g + 1 == k && group.size() > k;
                if (g >= k) {
                    if (!options.chordsAsArpeggios || drums)
                        result.droppedNotes++;
                    continue;
                }
                Cell c;
                c.row = row;
                c.volume = options.velocity ? VolumeFor(n.velocity) : 15;
                int end = std::max(row + 1, rowOf(n.end));
                if (ay) {
                    // the boards' MIDI: the mixer and level as CC 112 and 113
                    // say, the chip's noise and envelope with them
                    const size_t ch = static_cast<size_t>(n.channel), chip = std::min<size_t>(ch / 3, 2);
                    const int mixer = ayState.mixer[ch].At(n.start);
                    auto volumeAt = [&](uint64_t t) {
                        const int level = ayState.level[ch].At(t);
                        return level ? level : options.velocity ? std::max(1, DeviceVolume(n.rawVelocity, ayState.expr[ch].At(t))) : 15;
                    };
                    c.volume = volumeAt(n.start);
                    c.sample = std::string("#ay:") + static_cast<char>('0' + mixer);
                    if (mixer & 2)
                        c.noise = std::clamp(FromDevicePeriod(ayState.noise[chip].At(n.start), chipFreq), 0, 31);
                    if (mixer & 4) {
                        c.envShape = EnvelopeColumn(ayState.envShape[chip].At(n.start));
                        c.envPeriod = std::clamp(FromDevicePeriod(ayState.envPeriod[chip].At(n.start), chipFreq), 0, 0xFFFF);
                    }
                    for (int j = row + 1; j < end; j++) {
                        const int v = volumeAt(static_cast<uint64_t>(j * rowTicks));
                        if (v != (c.volumes.empty() ? c.volume : c.volumes.back().second))
                            c.volumes.push_back({j, v});
                    }
                    if (options.modWheel && n.modulation > 0)
                        c.sample += VibratoSuffix;
                    c.note = VtNote(n.key, options.transpose);
                } else if (drums) {
                    const Library::Drum& d = library.ForDrum(n.key);
                    c.note = d.note;
                    c.sample = d.sample;
                    end = row + 1;
                } else {
                    c.sample = library.ForProgram(n.program);
                    c.attack = library.AttackFor(n.program);
                    const int cap = levelCap(channel, n.program);
                    if (cap < 15)
                        c.volume = std::max(1, static_cast<int>(std::lround(c.volume * cap / 15.0)));
                    if (options.modWheel && n.modulation > 0)  // the mod wheel up: the sample with a vibrato
                        c.sample += VibratoSuffix;
                    if (last && options.chordsAsArpeggios) {
                        // this voice plays the rest as an arpeggio, from the lowest
                        std::vector<const Note*> rest(group.begin() + static_cast<long>(g), group.end());
                        std::sort(rest.begin(), rest.end(), [](const Note* a, const Note* b) { return a->key < b->key; });
                        const int root = rest.front()->key;
                        c.note = VtNote(root, options.transpose);
                        // within an octave, so a chord's voicings share an
                        // ornament: C E G, E G C and C E G C are 0 4 7
                        std::set<int> shape;
                        for (const Note* r : rest) {
                            shape.insert((r->key - root) % 12);
                            end = std::max(end, rowOf(r->end));
                        }
                        for (int off : shape)
                            if (c.chord.size() < 4)
                                c.chord.push_back(static_cast<int8_t>(off));
                        if (c.chord.size() < 2)
                            c.chord.clear();
                        else
                            result.chords++;
                    } else {
                        c.note = VtNote(n.key, options.transpose);
                    }
                }
                if (!drums) {
                    // pitch bend: the note on the semitone nearest where it
                    // starts, then tone slides (1xx down, 2xx up, a tick
                    // apart) to each row's bent pitch, 1 00 where it stops
                    const int key = c.chord.empty() ? n.key : c.note + 24 - options.transpose;
                    const double bend0 = options.pitchBend ? bends.At(channel, n.start) : 0.0;
                    if (options.pitchBend && (std::abs(bend0) >= 0.05 || bends.Moves(channel, n.start, n.end))) {
                        const int startKey = key + static_cast<int>(std::lround(bend0));
                        c.note = VtNote(startKey, options.transpose);
                        const double p0 = chipFreq / 16.0 / wavsample::NoteFrequency(c.note);
                        double actual = 0;
                        int lastStep = 0;
                        for (int j = row; j < end; j++) {
                            const uint64_t at = std::min<uint64_t>(n.end, static_cast<uint64_t>((j + 1) * rowTicks));
                            const double semis = key + bends.At(channel, at) - startKey;
                            const double desired = p0 * std::pow(2.0, -semis / 12) - p0;  // in periods
                            const int ticks = speedAt(j);
                            const int step = std::clamp(static_cast<int>(std::lround((desired - actual) / ticks)), -255, 255);
                            if (step != lastStep) {
                                vt::AdditionalCommand cmd;
                                cmd.Number = step >= 0 ? 1 : 2;
                                cmd.Delay = 1;
                                cmd.Parameter = static_cast<uint8_t>(std::abs(step));
                                c.slides.push_back({j, cmd});
                                lastStep = step;
                            }
                            actual += static_cast<double>(step) * ticks;
                        }
                    }
                }
                const size_t v = order[g];
                voices[v] = {row, end};
                placed.push_back({slots[v], c, end});
            }
        }
        // the cells, and a sound off where a note ends before the next
        std::map<int, std::vector<Placed*>> bySlot;
        for (Placed& p : placed)
            bySlot[p.slot].push_back(&p);
        for (auto& [slot, list] : bySlot) {
            std::stable_sort(list.begin(), list.end(), [](const Placed* a, const Placed* b) { return a->cell.row < b->cell.row; });
            for (size_t j = 0; j < list.size(); j++) {
                // the chip's buzz bass: a note below 150 Hz as the envelope's
                // sawtooth (period = the tone's / 16: the same pitch)
                Cell& bc = list[j]->cell;
                if (buzzSlot[static_cast<size_t>(slot / 3)] == slot && bc.note >= 0 && bc.chord.empty() &&
                    wavsample::NoteFrequency(bc.note) < 150.0) {
                    bc.sample = "#buzz";
                    bc.attack.clear();
                    bc.envShape = 8;
                    bc.envPeriod = std::max(1, static_cast<int>(std::lround(vt::VTModule::GetNoteFreq(vt::NoteTableType::ASM, bc.note) / 16.0)));
                }
                cells[static_cast<size_t>(slot)].push_back(list[j]->cell);
                maxRow = std::max(maxRow, list[j]->cell.row);
                if (drums || !options.noteOffs)
                    continue;
                const int next = j + 1 < list.size() ? list[j + 1]->cell.row : INT_MAX;
                if (list[j]->end < next) {
                    Cell off;
                    off.row = list[j]->end;
                    off.note = -2;
                    cells[static_cast<size_t>(slot)].push_back(off);
                    maxRow = std::max(maxRow, off.row);
                }
            }
        }
    }

    // the length: whole patterns, at most 256 positions
    const int length = std::clamp(options.patternLength > 0 ? options.patternLength : BarPatternLength(analysis, rpb), 1,
                                  vt::MaxPatternLength);
    result.patternLength = length;
    int rows = maxRow + 1;
    int positions = (rows + length - 1) / length;
    if (positions > vt::MaxPositionCount) {
        positions = vt::MaxPositionCount;
        result.warnings.push_back("The song is cut after 256 patterns; longer patterns or fewer rows a beat would fit more.");
    }
    rows = std::min(rows, positions * length);

    // samples and ornaments, numbered as first used
    std::vector<std::string> sampleFiles;
    // ornaments: a chord (looped, each note held arpeggioSpeed ticks) or an
    // attack (a tick each, then the note held: a leading 127 marks it)
    std::vector<std::vector<int8_t>> chordShapes;
    int lostChords = 0;
    auto sampleIndex = [&](const std::string& f) {
        auto it = std::find(sampleFiles.begin(), sampleFiles.end(), f);
        if (it != sampleFiles.end())
            return static_cast<int>(it - sampleFiles.begin()) + 1;
        if (sampleFiles.size() == 31) {
            // full: a vibrato variant plays its plain sample if that is there
            if (f.ends_with(VibratoSuffix)) {
                auto plain = std::find(sampleFiles.begin(), sampleFiles.end(), f.substr(0, f.size() - VibratoSuffix.size()));
                if (plain != sampleFiles.end())
                    return static_cast<int>(plain - sampleFiles.begin()) + 1;
            }
            return 1;
        }
        sampleFiles.push_back(f);
        return static_cast<int>(sampleFiles.size());
    };
    auto ornamentIndex = [&](const std::vector<int8_t>& shape) {
        if (shape.empty())
            return 0;
        auto it = std::find(chordShapes.begin(), chordShapes.end(), shape);
        if (it != chordShapes.end())
            return static_cast<int>(it - chordShapes.begin()) + 1;
        if (chordShapes.size() == 15 && shape[0] == 127)
            return 0;  // an attack goes without (chords keep the ornaments)
        if (chordShapes.size() == 15) {
            // the ornament sharing the most notes with it, if two or more
            int best = 0, bestCommon = 1;
            for (size_t i = 0; i < chordShapes.size(); i++) {
                int common = 0;
                for (int8_t o : shape)
                    common += static_cast<int>(std::count(chordShapes[i].begin(), chordShapes[i].end(), o));
                if (common > bestCommon) {
                    bestCommon = common;
                    best = static_cast<int>(i) + 1;
                }
            }
            if (!best)
                lostChords++;
            return best;
        }
        chordShapes.push_back(shape);
        return static_cast<int>(chordShapes.size());
    };

    // the lines of every chip
    std::vector<std::vector<vt::Line>> lines(static_cast<size_t>(chips), std::vector<vt::Line>(static_cast<size_t>(rows)));
    for (int s = 0; s <= lastSlot; s++) {
        auto& list = cells[static_cast<size_t>(s)];
        std::stable_sort(list.begin(), list.end(), [](const Cell& a, const Cell& b) { return a.row < b.row; });
        for (size_t ci = 0; ci < list.size(); ci++) {
            const Cell& c = list[ci];
            if (c.row >= rows)
                break;
            vt::ChannelLine& l = lines[static_cast<size_t>(s / 3)][static_cast<size_t>(c.row)].Channel[static_cast<size_t>(s % 3)];
            if (c.note == -2) {
                if (l.Note == -1)
                    l.Note = -2;
                continue;
            }
            // its slides, up to the channel's next note or sound off
            const int next = ci + 1 < list.size() ? list[ci + 1].row : rows;
            for (const auto& [r, cmd] : c.slides)
                if (r < std::min(next, rows))
                    lines[static_cast<size_t>(s / 3)][static_cast<size_t>(r)].Channel[static_cast<size_t>(s % 3)].AdditionalCommand = cmd;
            l.Note = static_cast<int8_t>(c.note);
            l.Sample = static_cast<uint8_t>(sampleIndex(c.sample));
            l.Envelope = 15;  // off, which also lets ornament 0 be set
            if (!c.chord.empty()) {
                l.Ornament = static_cast<uint8_t>(ornamentIndex(c.chord));
            } else if (!c.attack.empty()) {
                std::vector<int8_t> shape{127};
                shape.insert(shape.end(), c.attack.begin(), c.attack.end());
                l.Ornament = static_cast<uint8_t>(ornamentIndex(shape));
            } else {
                l.Ornament = 0;
            }
            l.Volume = static_cast<int8_t>(c.volume);
            // AY mode: the chip's noise and envelope on the note's line, its
            // volume changes on the rows after
            vt::Line& line = lines[static_cast<size_t>(s / 3)][static_cast<size_t>(c.row)];
            if (c.noise >= 0)
                line.Noise = static_cast<uint8_t>(c.noise);
            if (c.envShape > 0) {
                l.Envelope = static_cast<uint8_t>(c.envShape);
                line.Envelope = static_cast<uint16_t>(c.envPeriod);
            }
            for (const auto& [r, v] : c.volumes)
                if (r < std::min(next, rows))
                    lines[static_cast<size_t>(s / 3)][static_cast<size_t>(r)].Channel[static_cast<size_t>(s % 3)].Volume =
                        static_cast<int8_t>(v);
        }
    }
    for (int chip = 0; chip < chips; chip++)
        for (size_t i = 1; i < speeds.size(); i++)
            if (speeds[i].first < rows) {
                // on a channel whose command column is free, else over a slide
                vt::Line& line = lines[static_cast<size_t>(chip)][static_cast<size_t>(speeds[i].first)];
                int ch = 0;
                while (ch < 3 && line.Channel[static_cast<size_t>(ch)].AdditionalCommand.Number != 0)
                    ch++;
                if (ch == 3) {
                    ch = 0;
                    droppedSlides++;
                }
                vt::AdditionalCommand& cmd = line.Channel[static_cast<size_t>(ch)].AdditionalCommand;
                cmd.Number = 0xB;
                cmd.Delay = 0;
                cmd.Parameter = static_cast<uint8_t>(speeds[i].second);
            }
    if (droppedSlides)
        result.warnings.push_back(std::to_string(droppedSlides) + " pitch bend slides gave way to speed changes.");
    if (lostChords)
        result.warnings.push_back(std::to_string(lostChords) + " chords play their lowest note only: a song has 15 ornaments, and no ornament had two of their notes.");
    if (sampleFiles.size() == 31)
        result.warnings.push_back("More instruments than a song's 31 samples: the rest play sample 1.");

    // the samples, from the library
    std::vector<std::unique_ptr<vt::Sample>> samples;
    for (const std::string& name : sampleFiles) {
        auto smp = std::make_unique<vt::Sample>();
        const bool vibrato = name.size() > VibratoSuffix.size() && name.ends_with(VibratoSuffix);
        const std::string f = vibrato ? name.substr(0, name.size() - VibratoSuffix.size()) : name;
        if (f == "#buzz") {
            // the buzz bass: tone and the envelope together (the envelope sets the level)
            vt::SampleTick& t = smp->Ticks[0];
            t.Mixer_Ton = true;
            t.Envelope_Enabled = true;
            t.Amplitude = 15;
            smp->Length = 1;
            smp->Loop = 0;
            smp->Enabled = true;
            samples.push_back(std::move(smp));
            continue;
        }
        if (f.rfind("#ay:", 0) == 0) {
            // AY mode: a held level 15 with the mixer's tone, noise and envelope
            const int mixer = f.size() > 4 ? f[4] - '0' : 1;
            vt::SampleTick& t = smp->Ticks[0];
            t.Mixer_Ton = (mixer & 1) != 0;
            t.Mixer_Noise = (mixer & 2) != 0;
            t.Envelope_Enabled = (mixer & 4) != 0;
            t.Amplitude = 15;
            smp->Length = 1;
            smp->Loop = 0;
            smp->Enabled = true;
            if (vibrato)
                wavsample::AddVibrato(*smp, 5, 8, 4);
            samples.push_back(std::move(smp));
            continue;
        }
        std::ifstream in(library.samplesDir + "/" + f);
        std::vector<std::string> sampleLines;
        std::string line;
        while (in && std::getline(in, line)) {
            line = Trim(line);
            if (!line.empty() && line.front() != '[')
                sampleLines.push_back(line);
        }
        if (sampleLines.empty() || vt::Sample::LoadSampleDataTxt(sampleLines, *smp, false) != 0) {
            result.warnings.push_back("Could not read the sample " + f + "; a plain tone plays instead.");
            vt::Sample::LoadSampleDataTxt({"T.. +000_ +00_ F_ L"}, *smp, false);
        }
        // the mod wheel's vibrato, as a synth plays it: 5 periods (about 20
        // cents at C-4), 6 Hz, from the fourth tick; none added to a vibrato
        if (vibrato && !wavsample::HasVibrato(*smp))
            wavsample::AddVibrato(*smp, 5, 8, 4);
        samples.push_back(std::move(smp));
    }

    // the modules: patterns cut from the lines, identical ones shared
    const std::string title = (options.title.empty() ? analysis.title : options.title).substr(0, 32);
    for (int chip = 0; chip < chips; chip++) {
        auto m = std::make_unique<vt::VTM>();
        m->Title = title;
        m->NoteTable = vt::NoteTableType::ASM;
        m->InitialDelay = static_cast<uint8_t>(result.speed);
        for (size_t i = 0; i < samples.size(); i++)
            m->Samples[i + 1] = std::make_unique<vt::Sample>(*samples[i]);
        for (size_t i = 0; i < chordShapes.size(); i++) {
            auto o = std::make_unique<vt::Ornament>();
            const std::vector<int8_t>& sh = chordShapes[i];
            int len = 0;
            if (!sh.empty() && sh[0] == 127) {
                // an attack: its steps a tick each, then 0 held
                for (size_t j = 1; j < sh.size(); j++)
                    o->Offsets[static_cast<size_t>(len++)] = sh[j];
                o->Offsets[static_cast<size_t>(len++)] = 0;
                o->Length = len;
                o->Loop = len - 1;
            } else {
                const int hold = std::clamp(options.arpeggioSpeed, 1, 8);
                for (int8_t off : sh)
                    for (int h = 0; h < hold; h++)
                        o->Offsets[static_cast<size_t>(len++)] = off;
                o->Length = len;
                o->Loop = 0;
            }
            m->Ornaments[i + 1] = std::move(o);
        }
        std::vector<std::string> keys;  // each pattern's text, to share identical ones
        int pos = 0;
        for (; pos < positions; pos++) {
            vt::Pattern p;
            p.Length = std::min(length, rows - pos * length);
            for (int r = 0; r < p.Length; r++)
                p.Lines[static_cast<size_t>(r)] = lines[static_cast<size_t>(chip)][static_cast<size_t>(pos * length + r)];
            const std::string key = std::to_string(p.Length) + p.ToString();
            auto it = std::find(keys.begin(), keys.end(), key);
            int index;
            if (it != keys.end()) {
                index = static_cast<int>(it - keys.begin());
            } else {
                if (static_cast<int>(keys.size()) == vt::MaxPatternCount) {
                    result.warnings.push_back("The song is cut after " + std::to_string(pos) +
                                              " positions: a chip holds 85 different patterns.");
                    break;
                }
                index = static_cast<int>(keys.size());
                keys.push_back(key);
                m->Patterns[static_cast<size_t>(index)] = std::make_unique<vt::Pattern>(p);
            }
            m->Positions.Value[static_cast<size_t>(pos)] = index;
        }
        m->Positions.Length = std::max(1, pos);
        m->Positions.Loop = 0;
        if (!m->Patterns[0])
            m->Patterns[0] = std::make_unique<vt::Pattern>();
        result.modules.push_back(std::move(m));
    }
    // the chips play in step: all as long as the shortest
    int shortest = vt::MaxPositionCount;
    for (const auto& m : result.modules)
        shortest = std::min(shortest, m->Positions.Length);
    for (auto& m : result.modules)
        m->Positions.Length = shortest;
    return true;
}

}  // namespace midiimport
