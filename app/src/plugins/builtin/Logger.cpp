// Logger (port of the C# plugin, Plugins/Logger): shows the events the
// tracker hands plugins, while its panel is open. Built in through the
// plugin ABI; also a small example of events and ui_changed.
#include "../../../plugin-sdk/vt_plugin.h"

#include <chrono>
#include <cstdio>
#include <deque>
#include <string>

namespace {

constexpr size_t MaxLines = 200;

enum Param : uint32_t { PPlayback, PRegisters, PMidi, PTransport, PClear, ParamCount };

struct Logger {
    const VtHost* host = nullptr;
    bool open = false;
    bool playback = false, registers = false, midi = true, transport = true;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    std::deque<std::string> lines;
    std::string text;
    VtParam params[ParamCount]{};

    void Subscribe(VtInstance* self)
    {
        uint32_t m = 0;
        if (open) {
            if (playback)
                m |= VT_EVENT_BIT(VT_EVENT_PLAYBACK);
            if (registers)
                m |= VT_EVENT_BIT(VT_EVENT_REGISTERS);
            if (midi)
                m |= VT_EVENT_BIT(VT_EVENT_MIDI_IN);
            if (transport)
                m |= VT_EVENT_BIT(VT_EVENT_SONG_CHANGED) | VT_EVENT_BIT(VT_EVENT_PLAY_STARTED) |
                     VT_EVENT_BIT(VT_EVENT_PLAY_STOPPED);
        }
        host->set_event_mask(host, self, m);
    }

    void Log(const std::string& tag, const std::string& what)
    {
        const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        char stamp[32];
        std::snprintf(stamp, sizeof stamp, "[%9.3f] ", t);
        lines.push_back(stamp + tag + ": " + what);
        if (lines.size() > MaxLines)
            lines.pop_front();
    }

    static std::string Hex(const uint8_t* b, int n)
    {
        std::string s;
        char h[4];
        for (int i = 0; i < n; ++i) {
            std::snprintf(h, sizeof h, "%02X", b[i]);
            if (i)
                s += ' ';
            s += h;
        }
        return s;
    }

    bool Event(VtInstance* self, const VtEvent& e)
    {
        switch (e.type) {
        case VT_EVENT_PANEL_OPENED:
            open = true;
            Subscribe(self);
            return true;
        case VT_EVENT_PANEL_CLOSED:
            open = false;
            Subscribe(self);
            return false;
        case VT_EVENT_SONG_CHANGED: Log("AppEvent", "SongChanged"); break;
        case VT_EVENT_PLAY_STARTED: Log("AppEvent", "PlayStarted"); break;
        case VT_EVENT_PLAY_STOPPED: Log("AppEvent", "PlayStopped"); break;
        case VT_EVENT_PLAYBACK: {
            const VtPlaybackEvent& p = e.u.playback;
            char b[96];
            std::snprintf(b, sizeof b, "ChipIndex=%d Notes=%d,%d,%d Tones=%03X,%03X,%03X", p.chip, p.notes[0],
                          p.notes[1], p.notes[2], p.tones[0], p.tones[1], p.tones[2]);
            Log("PlaybackEvent", b);
            break;
        }
        case VT_EVENT_REGISTERS:
            Log("RegisterEvent", "ChipIndex=" + std::to_string(e.u.registers.chip) + " " +
                                     Hex(e.u.registers.registers, 14));
            break;
        case VT_EVENT_MIDI_IN: Log("MidiMessageEvent", Hex(e.u.midi.bytes, e.u.midi.length)); break;
        default: return false;
        }
        return true;
    }

    void Describe(VtUi* ui)
    {
        auto toggle = [&](Param i, const char* label, bool on) {
            params[i] = VtParam{};
            params[i].kind = VT_PARAM_TOGGLE;
            params[i].label = label;
            params[i].max = 1;
            params[i].step = 1;
            params[i].value = on ? 1 : 0;
        };
        toggle(PPlayback, "Playback events", playback);
        toggle(PRegisters, "Register events", registers);
        toggle(PMidi, "MIDI in", midi);
        toggle(PTransport, "Song / transport", transport);
        params[PClear] = VtParam{};
        params[PClear].kind = VT_PARAM_BUTTON;
        params[PClear].label = "Clear";
        text.clear();
        for (const auto& l : lines) {
            text += l;
            text += '\n';
        }
        ui->title = "Logger";
        ui->params = params;
        ui->param_count = ParamCount;
        ui->preview = text.c_str();
    }
};

Logger* self(VtInstance* i) { return reinterpret_cast<Logger*>(i); }

VtInstance* VT_PLUGIN_CALL Create(const VtHost* host)
{
    auto* l = new Logger;
    l->host = host;
    return reinterpret_cast<VtInstance*>(l);
}

void VT_PLUGIN_CALL Destroy(VtInstance* i) { delete self(i); }
void VT_PLUGIN_CALL DescribeUi(VtInstance* i, VtUi* ui) { self(i)->Describe(ui); }

int32_t VT_PLUGIN_CALL OnParamChanged(VtInstance* i, uint32_t index, double value, const char*)
{
    Logger& l = *self(i);
    const bool on = value >= 0.5;
    switch (index) {
    case PPlayback: l.playback = on; break;
    case PRegisters: l.registers = on; break;
    case PMidi: l.midi = on; break;
    case PTransport: l.transport = on; break;
    default: return 0;
    }
    l.Subscribe(i);
    return 1;
}

int32_t VT_PLUGIN_CALL OnButton(VtInstance* i, uint32_t index)
{
    if (index != PClear)
        return 0;
    self(i)->lines.clear();
    return 1;
}

int32_t VT_PLUGIN_CALL OnEvent(VtInstance* i, const VtEvent* e) { return self(i)->Event(i, *e) ? 1 : 0; }

const VtPlugin Table = {
    sizeof(VtPlugin),
    VT_PLUGIN_ABI_VERSION,
    "Logger",
    "1.00",
    "Ben Baker",
    "Shows the events the tracker sends plugins",
    VT_PLUGIN_UTILITY,
    Create,
    Destroy,
    DescribeUi,
    OnParamChanged,
    OnButton,
    OnEvent,
};

} // namespace

extern "C" const VtPlugin* VT_PLUGIN_CALL vt_builtin_logger_entry(const VtHost* host, uint32_t abi)
{
    if (abi < 1 || !host || host->size < VT_HOST_SIZE_V1)
        return nullptr;
    return &Table;
}
