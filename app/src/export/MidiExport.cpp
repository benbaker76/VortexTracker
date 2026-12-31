#include "export/MidiExport.h"

#include "midi/HardwareOut.h"

#include <vt/AY.h>
#include <vt/Pattern.h>
#include <vt/SoundChip.h>
#include <vt/VTM.h>
#include <vt/VTModule.h>
#include <vt/WaveOutAPI.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>

namespace exporters {

namespace {

// A row is RowTicks ticks whatever its speed (840 = 2^3 x 3 x 5 x 7: an
// interrupt falls on a tick at speeds 1-8, 10, 12, 14, 15...), 4 rows a beat;
// the tempo follows the speed, a tempo event where it changes.
constexpr int RowTicks = 840;

void Vlq(std::vector<uint8_t>& out, uint32_t v)
{
    uint8_t buf[5];
    int n = 0;
    buf[n++] = v & 0x7F;
    while (v >>= 7)
        buf[n++] = static_cast<uint8_t>(0x80 | (v & 0x7F));
    while (n)
        out.push_back(buf[--n]);
}

void Be32(std::vector<uint8_t>& out, uint32_t v)
{
    for (int s = 24; s >= 0; s -= 8)
        out.push_back(static_cast<uint8_t>(v >> s));
}

struct Event {
    uint32_t tick;
    std::vector<uint8_t> bytes;  // a channel message, or FF type len data
};

std::vector<uint8_t> Track(std::vector<Event> events, uint32_t endTick)
{
    std::stable_sort(events.begin(), events.end(), [](const Event& a, const Event& b) { return a.tick < b.tick; });
    std::vector<uint8_t> body;
    uint32_t now = 0;
    for (const Event& e : events) {
        Vlq(body, e.tick - now);
        now = e.tick;
        body.insert(body.end(), e.bytes.begin(), e.bytes.end());
    }
    Vlq(body, endTick > now ? endTick - now : 0);
    body.insert(body.end(), {0xFF, 0x2F, 0x00});
    std::vector<uint8_t> t = {'M', 'T', 'r', 'k'};
    Be32(t, static_cast<uint32_t>(body.size()));
    t.insert(t.end(), body.begin(), body.end());
    return t;
}

Event Meta(uint32_t tick, uint8_t type, const std::string& data)
{
    Event e{tick, {0xFF, type}};
    Vlq(e.bytes, static_cast<uint32_t>(data.size()));
    e.bytes.insert(e.bytes.end(), data.begin(), data.end());
    return e;
}

// the player as an export uses it (Exporters' PlayerSession), put back after
class Session {
public:
    explicit Session(const std::vector<vt::VTM*>& chips, int n)
    {
        if (vt::WaveOutAPI::IsPlaying)
            vt::WaveOutAPI::StopPlaying();
        lock_ = vt::WaveOutAPI::LockAudio();
        vt::WaveOutAPI::Exporting = true;
        loopAllowed_ = vt::AY::LoopAllowed;
        chipCount_ = vt::AY::ChipCount;
        playing_ = vt::AY::PlayingModule;
        for (int i = 0; i < vt::MaxSoundChipCount; i++)
            vt::AY::PlayingModule[static_cast<size_t>(i)] = i < n ? chips[static_cast<size_t>(i)] : nullptr;
        vt::AY::ChipCount = n;
    }
    ~Session()
    {
        vt::AY::ClearRegisters();
        vt::WaveOutAPI::ExportStarted = false;
        vt::WaveOutAPI::ExportFinished = true;
        vt::AY::PlayingModule = playing_;
        vt::AY::ChipCount = chipCount_;
        vt::AY::LoopAllowed = loopAllowed_;
        vt::WaveOutAPI::Exporting = false;
    }
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

private:
    decltype(vt::WaveOutAPI::LockAudio()) lock_;
    bool loopAllowed_ = false;
    int chipCount_ = 1;
    std::array<vt::VTM*, vt::MaxSoundChipCount> playing_{};
};

}  // namespace

bool BuildMidi(const std::vector<vt::VTM*>& chips, const MidiOptions& options, std::vector<uint8_t>& out,
               std::string& error)
{
    out.clear();
    if (chips.empty() || !chips[0] || chips[0]->Positions.Length == 0) {
        error = "The song has no positions.";
        return false;
    }
    // the TurboSound chips that have positions (as the WAV export)
    int n = 1;
    while (n < static_cast<int>(chips.size()) && n < vt::MaxSoundChipCount && chips[static_cast<size_t>(n)] &&
           chips[static_cast<size_t>(n)]->Positions.Length != 0)
        n++;
    vt::VTM& lead = *chips[0];
    const int ppq = RowTicks * 4;
    const double intHz = lead.IntFreq / 1000.0;
    auto usPerBeat = [intHz](int speed) { return static_cast<uint32_t>(std::lround(std::max(speed, 1) * 4 * 1e6 / intHz)); };
    std::vector<std::pair<uint32_t, uint32_t>> tempos;  // tick, microseconds a beat

    std::map<int, std::vector<Event>> channels;  // MIDI channel -> its events
    uint32_t tick = 0;
    auto send = [&](const uint8_t* bytes, size_t size) {
        if (size == 0 || bytes[0] >= 0xF0)  // Start, Stop: real-time, no place in a file
            return;
        const int ch = bytes[0] & 0x0F;
        channels[ch].push_back({tick, std::vector<uint8_t>(bytes, bytes + size)});
    };

    {
        Session session(chips, n);
        hw::NotesMapper mapper;
        mapper.SetOptions(2000000, options.octaveOffset, true, options.sendNoise, options.sendEnvelope);
        mapper.Start(send);

        vt::AY::PlayMode = vt::PlayModes::PlayModule;
        vt::WaveOutAPI::InitForAllTypes(true);
        for (int i = 0; i < n; i++) {
            vt::VTModule::Module_SetPointer(chips[static_cast<size_t>(i)], i);
            vt::VTModule::Module_SetDelay(static_cast<int8_t>(chips[static_cast<size_t>(i)]->InitialDelay));
            vt::VTModule::Module_SetCurrentPosition(0);
        }
        vt::WaveOutAPI::ExportLoops = 1;
        vt::AY::LoopAllowed = false;
        vt::WaveOutAPI::ExportStarted = true;
        vt::WaveOutAPI::ExportFinished = false;

        std::array<std::array<int, 3>, 3> lastLine{};
        for (auto& l : lastLine)
            l = {-1, -1, -1};
        // the rows of chip 0 (the lead): where each starts, its speed
        int64_t row = -1;
        int interruptInRow = 0, rowSpeed = std::max<int>(lead.InitialDelay, 1);
        constexpr uint32_t MaxInterrupts = 50u * 60 * 60;  // an hour: a song that never ends
        for (uint32_t frame = 0; frame < MaxInterrupts; frame++) {
            bool ended = false;
            for (int i = 0; i < n; i++) {
                vt::VTM* m = chips[static_cast<size_t>(i)];
                vt::VTModule::Module_SetPointer(m, i);
                const vt::PlayLineResult r = vt::VTModule::Module_PlayCurrentLine();
                if (i == 0 && r == vt::PlayLineResult::AllPatternsEnded)
                    ended = true;
                vt::AYRegisters& regs = vt::AY::SoundChip[static_cast<size_t>(i)]->AYRegisters;
                hw::ChipFrame f;
                f.chip = static_cast<uint8_t>(i);
                f.chipCount = static_cast<uint8_t>(n);
                f.regs = regs.Bytes();
                f.envWritten = regs.GetEnvType() != 0xFF;
                if (f.envWritten)
                    regs.SetEnvType(0xFF);
                f.moduleClockHz = lead.ChipFreq;
                // the row's notes, as the live capture finds them (HardwareOut::Capture)
                const vt::PlayArgs& pa = vt::VTModule::PlayArgs[static_cast<size_t>(i)];
                const std::array<int, 3> line{pa.PositionIndex, pa.PatternIndex, pa.LineIndex};
                const bool moved = line != lastLine[static_cast<size_t>(i)];
                lastLine[static_cast<size_t>(i)] = line;
                const bool processed = moved || (pa.DelayCount == pa.Delay && !vt::VTModule::UnlimitedDelay);
                if (i == 0) {
                    // a new row of the lead: its ticks and its speed (a tempo event where it changes)
                    if (processed || row < 0) {
                        row++;
                        interruptInRow = 0;
                        const int speed = std::max<int>(pa.Delay, 1);
                        if (tempos.empty() || speed != rowSpeed)
                            tempos.push_back({static_cast<uint32_t>(row * RowTicks), usPerBeat(speed)});
                        rowSpeed = speed;
                    } else {
                        interruptInRow++;
                    }
                    tick = static_cast<uint32_t>(row * RowTicks +
                                                 std::min(interruptInRow * RowTicks / rowSpeed, RowTicks - 1));
                }
                if (processed && pa.PatternIndex >= 0 && pa.LineIndex > 0 &&
                    static_cast<size_t>(pa.PatternIndex) < m->Patterns.size() && m->Patterns[static_cast<size_t>(pa.PatternIndex)]) {
                    const vt::Pattern& p = *m->Patterns[static_cast<size_t>(pa.PatternIndex)];
                    if (pa.LineIndex - 1 < static_cast<int>(p.Lines.size())) {
                        const vt::Line& l = p.Lines[static_cast<size_t>(pa.LineIndex - 1)];
                        for (int k = 0; k < 3; k++) {
                            const vt::ChannelLine& c = l.Channel[static_cast<size_t>(k)];
                            f.trigger[static_cast<size_t>(k)] = c.Note >= 0 && c.AdditionalCommand.Number != 3;
                            f.release[static_cast<size_t>(k)] = c.Note == -2;
                        }
                    }
                }
                if (!ended)
                    mapper.Process(f, send);
            }
            if (ended)
                break;
        }
        mapper.Stop(send);
    }

    // the file: a conductor track, then a track a channel used
    const uint32_t end = tick + RowTicks / 4;
    std::vector<Event> conductor;
    conductor.push_back(Meta(0, 0x03, lead.Title.empty() ? std::string("Vortex Tracker") : lead.Title));
    if (!lead.Author.empty())
        conductor.push_back(Meta(0, 0x02, lead.Author));
    if (tempos.empty())
        tempos.push_back({0, usPerBeat(lead.InitialDelay)});
    for (const auto& [at, us] : tempos)
        conductor.push_back(Meta(at, 0x51, std::string{static_cast<char>(us >> 16), static_cast<char>(us >> 8), static_cast<char>(us)}));
    conductor.push_back(Meta(0, 0x58, std::string{4, 2, 24, 8}));
    std::vector<std::vector<uint8_t>> tracks{Track(conductor, end)};
    for (auto& [ch, events] : channels) {
        std::string name = ch < 9 ? "Chip " + std::to_string(ch / 3 + 1) + " " + static_cast<char>('A' + ch % 3)
                                  : "Channel " + std::to_string(ch + 1);
        events.insert(events.begin(), Meta(0, 0x03, name));
        tracks.push_back(Track(events, end));
    }
    out = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1};
    out.push_back(static_cast<uint8_t>(tracks.size() >> 8));
    out.push_back(static_cast<uint8_t>(tracks.size()));
    out.push_back(static_cast<uint8_t>(ppq >> 8));
    out.push_back(static_cast<uint8_t>(ppq));
    for (const auto& t : tracks)
        out.insert(out.end(), t.begin(), t.end());
    return true;
}

bool ExportMidi(const std::vector<vt::VTM*>& chips, const MidiOptions& options, const std::string& path,
                std::string& error)
{
    std::vector<uint8_t> data;
    if (!BuildMidi(chips, options, data, error))
        return false;
    std::ofstream f(std::filesystem::path(reinterpret_cast<const char8_t*>(path.c_str())), std::ios::binary | std::ios::trunc);
    if (!f) {
        error = "Can't write " + path;
        return false;
    }
    f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    return static_cast<bool>(f);
}

}  // namespace exporters
