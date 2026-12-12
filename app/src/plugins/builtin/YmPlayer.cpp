// YmPlayer (port of the C# plugin, Plugins/YmPlayer): streams the song's AY
// registers to a YM2149 board over a serial port while the tracker plays it,
// next to the tracker's own audio. Built in through the plugin ABI.
//
// The stream is the YM2149F Turbo Sound x3 / YM2149F-Pi3 serial player's:
// per chip and interrupt one 17-byte packet [chip, R0..R13, R14, R15], R13 =
// 0xFF when the envelope shape wasn't written (writing R13 restarts the
// envelope), R14 = R15 = 0 (no YM6 effects).
//
// What it does differently from the C# plugin, which queued a reference to
// the player's live register array (so a packet could mix two interrupts)
// and sent R13 every interrupt (restarting the envelope each time):
//  * the registers are copied into the packet as the event arrives;
//  * R13 goes out only when VtRegisterEvent.env_written says so;
//  * frames are sent at the player's own times (play_at_us) plus a delay,
//    from a thread of its own, not when the UI thread gets round to them;
//  * periods are retuned from the song's chip clock to the board's;
//  * the chips are silenced when playback stops or the frames stop coming;
//  * the port and options are kept in the tracker's settings.
//
// Timing: events reach plugins on the UI thread, a frame or so after the
// player made them, and ahead of the audio by the output's buffering. The
// first one after play starts anchors play_at_us to the clock; each packet
// is sent at anchor + play_at_us + Delay. Raise Delay until the board lines
// up with the speakers.
#include "YmPlayer.h"

#include "../../../plugin-sdk/vt_plugin.h"
#include "serial/SerialPort.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#endif

namespace ymplayer {
namespace {

class SerialLink : public Link {
public:
    std::vector<std::pair<std::string, std::string>> List() override
    {
        std::vector<std::pair<std::string, std::string>> out;
        for (const serial::PortInfo& p : serial::SerialPort::List())
            out.emplace_back(p.name, p.Label());
        return out;
    }
    bool Open(const std::string& name, int baud, std::string& error) override
    {
        if (port_.Open(name, baud))
            return true;
        error = port_.LastError();
        return false;
    }
    void Close() override { port_.Close(); }
    bool Write(const uint8_t* data, size_t size) override { return port_.Write(data, size, 100); }

private:
    serial::SerialPort port_;
};

std::function<std::unique_ptr<Link>()>& Factory()
{
    static std::function<std::unique_ptr<Link>()> f;
    return f;
}

} // namespace

void SetLinkFactory(std::function<std::unique_ptr<Link>()> factory) { Factory() = std::move(factory); }

} // namespace ymplayer

namespace {

using Clock = std::chrono::steady_clock;
using Packet = std::array<uint8_t, 17>;

// No 1200: on an Arduino-style board (the TS-x3's Pro Micro) opening the
// port at 1200 baud restarts it into its bootloader.
constexpr int Bauds[] = {9600, 19200, 38400, 57600, 115200, 230400, 250000, 500000, 1000000, 2000000};
constexpr int DefaultBaud = 2000000;
struct BoardClock {
    int hz;
    const char* label;
};
constexpr BoardClock BoardClocks[] = {
    {1000000, "1 MHz (Amstrad CPC)"},
    {1773400, "1.7734 MHz (ZX Spectrum)"},
    {2000000, "2 MHz (Atari ST, YM2149F boards)"},
};
constexpr int DefaultClock = 2000000;
constexpr int DefaultDelayMs = 40;
constexpr auto Quiet = std::chrono::milliseconds(300);  // no frames this long: silence the chips
constexpr auto Late = std::chrono::milliseconds(20);

enum Param : uint32_t { PPort, PBaud, PClock, PRetune, PDelay, PStatus, PConnect, PRefresh, ParamCount };

// Sleeps about `d` (under a millisecond late). Windows' waits run on its
// 15.6 ms system tick unless something raised the timer resolution for the
// whole system; a high-resolution waitable timer (Windows 10 1803+) doesn't
// need that.
class Sleeper {
public:
#if defined(_WIN32)
    Sleeper()
    {
        timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!timer_)
            timer_ = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    }
    ~Sleeper()
    {
        if (timer_)
            CloseHandle(timer_);
    }
    void Sleep(std::chrono::microseconds d)
    {
        LARGE_INTEGER due;
        due.QuadPart = -static_cast<LONGLONG>(d.count()) * 10;  // relative, in 100 ns
        if (timer_ && SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE))
            WaitForSingleObject(timer_, INFINITE);
        else
            std::this_thread::sleep_for(d);
    }

private:
    HANDLE timer_ = nullptr;
#else
    void Sleep(std::chrono::microseconds d) { std::this_thread::sleep_for(d); }
#endif
};

Packet Silence(int chip)
{
    Packet p{};
    p[0] = static_cast<uint8_t>(chip);
    p[8] = 0x3F;   // R7: tones and noise off
    p[14] = 0xFF;  // R13: shape unchanged
    return p;
}

int Scale(int period, double ratio, int max)
{
    const long v = std::lround(period * ratio);
    return static_cast<int>(std::clamp<long>(v, period ? 1 : 0, max));
}

struct YmPlayer {
    const VtHost* host = nullptr;
    VtInstance* self = nullptr;
    std::unique_ptr<ymplayer::Link> link;

    // settings
    std::string portName;
    int baud = DefaultBaud;
    int boardClock = DefaultClock;
    bool retune = true;
    int delayMs = DefaultDelayMs;

    // connection, owned by the UI thread
    bool connected = false;
    std::string status = "Not connected";
    std::vector<std::pair<std::string, std::string>> ports;  // name, label

    // timing (UI thread)
    bool anchored = false;
    Clock::time_point anchor;
    int64_t lastPlayAt = 0;
    Clock::time_point lastRefresh;

    // the send thread
    std::thread thread;
    std::mutex mutex;
    std::condition_variable wake;
    struct Frame {
        Clock::time_point due;
        Packet bytes;
    };
    std::deque<Frame> queue;
    bool stop = false;
    std::atomic<uint64_t> sent{0}, late{0};
    std::atomic<bool> writeFailed{false};
    std::atomic<uint8_t> chipsSeen{0};

    // describe_ui's strings
    VtParam params[ParamCount]{};
    std::string portOptions, baudOptions, clockOptions, connectLabel, preview;
    std::vector<std::string> portChoice;  // the Port choice's names, by index

    // -- settings ----------------------------------------------------------
    std::string Get(const char* key, const std::string& def) const
    {
        if (!VT_HOST_HAS(host, get_setting))
            return def;
        char buf[256];
        return host->get_setting(host, self, key, buf, sizeof buf) < 0 ? def : std::string(buf);
    }
    int GetInt(const char* key, int def) const
    {
        const std::string s = Get(key, {});
        return s.empty() ? def : std::atoi(s.c_str());
    }
    void Set(const char* key, const std::string& value) const
    {
        if (VT_HOST_HAS(host, set_setting))
            host->set_setting(host, self, key, value.c_str());
    }
    void Load()
    {
        portName = Get("Port", {});
        baud = GetInt("Baud", DefaultBaud);
        if (std::find(std::begin(Bauds), std::end(Bauds), baud) == std::end(Bauds))
            baud = DefaultBaud;
        boardClock = GetInt("BoardClock", DefaultClock);
        retune = GetInt("Retune", 1) != 0;
        delayMs = std::clamp(GetInt("DelayMs", DefaultDelayMs), 0, 1000);
    }

    // -- connection ----------------------------------------------------------
    void Subscribe()
    {
        host->set_event_mask(host, self,
                             connected ? VT_EVENT_BIT(VT_EVENT_REGISTERS) | VT_EVENT_BIT(VT_EVENT_PLAY_STARTED) |
                                             VT_EVENT_BIT(VT_EVENT_PLAY_STOPPED)
                                       : 0);
    }

    void RefreshPorts() { ports = link->List(); }

    bool Connect()
    {
        Disconnect();
        if (portName.empty()) {
            status = "Choose a port";
            return false;
        }
        std::string error;
        if (!link->Open(portName, baud, error)) {
            status = "Can't open " + portName + (error.empty() ? "" : ": " + error);
            return false;
        }
        connected = true;
        anchored = false;
        writeFailed = false;
        sent = 0;
        late = 0;
        chipsSeen = 0;
        {
            std::lock_guard<std::mutex> l(mutex);
            stop = false;
            queue.clear();
            for (int c = 0; c < 3; c++)
                queue.push_back({Clock::now(), Silence(c)});
        }
        thread = std::thread([this] { Run(); });
        status = "Connected to " + portName;
        Subscribe();
        return true;
    }

    void Disconnect()
    {
        if (thread.joinable()) {
            {
                std::lock_guard<std::mutex> l(mutex);
                stop = true;
            }
            wake.notify_all();
            thread.join();  // it silences the chips on the way out
        }
        if (connected)
            link->Close();
        connected = false;
        status = "Not connected";
        if (host && self)
            Subscribe();
    }

    // -- the send thread -----------------------------------------------------
    void Write(const Packet& p)
    {
        if (!link->Write(p.data(), p.size()))
            writeFailed = true;
    }

    void Run()
    {
        Sleeper sleeper;
        std::unique_lock<std::mutex> l(mutex);
        Clock::time_point lastFrame = Clock::now();
        bool silent = true;
        while (!stop) {
            if (queue.empty()) {
                if (!silent && Clock::now() - lastFrame > Quiet) {
                    // playback ended (or stalled): no chip keeps a note hanging
                    l.unlock();
                    for (int c = 0; c < 3; c++)
                        Write(Silence(c));
                    l.lock();
                    silent = true;
                    continue;
                }
                wake.wait_for(l, std::chrono::milliseconds(50));
                continue;
            }
            const Clock::time_point due = queue.front().due;
            const auto now = Clock::now();
            if (now < due) {
                // sleep to within a millisecond (in steps of at most 5 ms, so
                // stop and new frames are seen), then yield until it's time
                l.unlock();
                const auto left = std::chrono::duration_cast<std::chrono::microseconds>(due - now);
                if (left > std::chrono::milliseconds(1))
                    sleeper.Sleep(std::min<std::chrono::microseconds>(left - std::chrono::milliseconds(1),
                                                                      std::chrono::milliseconds(5)));
                else
                    while (Clock::now() < due)
                        std::this_thread::yield();
                l.lock();
                continue;
            }
            if (queue.empty())
                continue;
            const Frame f = queue.front();
            queue.pop_front();
            l.unlock();
            if (Clock::now() - f.due > Late)
                ++late;
            Write(f.bytes);
            ++sent;
            l.lock();
            lastFrame = Clock::now();
            silent = false;
        }
        l.unlock();
        for (int c = 0; c < 3; c++)
            Write(Silence(c));
    }

    void Enqueue(Clock::time_point due, const Packet& p)
    {
        {
            std::lock_guard<std::mutex> l(mutex);
            queue.push_back({due, p});
        }
        wake.notify_all();
    }

    void ClearQueue(bool silence)
    {
        {
            std::lock_guard<std::mutex> l(mutex);
            queue.clear();
            if (silence)
                for (int c = 0; c < 3; c++)
                    queue.push_back({Clock::now(), Silence(c)});
        }
        wake.notify_all();
    }

    // -- events ----------------------------------------------------------------
    Packet Build(const VtRegisterEvent& r) const
    {
        Packet p{};
        p[0] = static_cast<uint8_t>(r.chip);
        std::copy(r.registers, r.registers + 14, p.begin() + 1);
        if (!r.env_written)
            p[14] = 0xFF;
        if (retune && r.clock_hz > 0 && std::abs(r.clock_hz - boardClock) > boardClock / 200) {
            // the same pitch on the board's clock: periods x board / song
            const double k = static_cast<double>(boardClock) / r.clock_hz;
            for (int v = 0; v < 3; v++) {
                const int t = Scale(r.registers[2 * v] | (r.registers[2 * v + 1] & 0x0F) << 8, k, 0xFFF);
                p[1 + 2 * v] = static_cast<uint8_t>(t & 0xFF);
                p[2 + 2 * v] = static_cast<uint8_t>(t >> 8);
            }
            p[7] = static_cast<uint8_t>(Scale(r.registers[6] & 0x1F, k, 0x1F));
            const int e = Scale(r.registers[11] | r.registers[12] << 8, k, 0xFFFF);
            p[12] = static_cast<uint8_t>(e & 0xFF);
            p[13] = static_cast<uint8_t>(e >> 8);
        }
        return p;
    }

    bool Event(const VtEvent& e)
    {
        bool refresh = false;
        switch (e.type) {
        case VT_EVENT_PANEL_OPENED:
            RefreshPorts();
            return true;
        case VT_EVENT_PLAY_STARTED:
            anchored = false;
            ClearQueue(false);
            return false;
        case VT_EVENT_PLAY_STOPPED:
            anchored = false;
            ClearQueue(true);
            return true;
        case VT_EVENT_REGISTERS: {
            const VtRegisterEvent& r = e.u.registers;
            if (!connected || r.chip < 0 || r.chip > 2)
                break;
            const auto now = Clock::now();
            const auto at = std::chrono::microseconds(r.play_at_us);
            // a new play (the times started again), or the events fell far
            // behind (the UI stalled): anchor again
            if (!anchored || r.play_at_us + 500000 < lastPlayAt || anchor + at < now - std::chrono::milliseconds(250)) {
                anchor = now - at;
                anchored = true;
            }
            lastPlayAt = r.play_at_us;
            chipsSeen = static_cast<uint8_t>(chipsSeen | (1u << r.chip));
            Enqueue(anchor + at + std::chrono::milliseconds(delayMs), Build(r));
            break;
        }
        default: break;
        }
        if (writeFailed.exchange(false) && connected) {
            status = "Write to " + portName + " failed (unplugged?)";
            refresh = true;
        }
        // the counters on the panel, about once a second
        if (connected && Clock::now() - lastRefresh > std::chrono::seconds(1)) {
            lastRefresh = Clock::now();
            refresh = true;
        }
        return refresh;
    }

    // -- the panel ---------------------------------------------------------------
    VtParam& Param(uint32_t i, uint32_t kind, const char* label)
    {
        VtParam& p = params[i];
        p = VtParam{};
        p.kind = kind;
        p.label = label;
        return p;
    }

    void Describe(VtUi* ui)
    {
        portChoice.clear();
        portOptions.clear();
        int portIndex = -1;
        for (const auto& [name, label] : ports) {
            if (name == portName)
                portIndex = static_cast<int>(portChoice.size());
            portChoice.push_back(name);
            portOptions += (portOptions.empty() ? "" : "\n") + label;
        }
        if (portIndex < 0 && !portName.empty()) {
            portIndex = static_cast<int>(portChoice.size());
            portChoice.push_back(portName);
            portOptions += (portOptions.empty() ? "" : "\n") + portName + " (not found)";
        }
        if (portChoice.empty())
            portOptions = "(no serial ports)";

        VtParam& port = Param(PPort, VT_PARAM_CHOICE, "Port");
        port.options = portOptions.c_str();
        port.value = std::max(portIndex, 0);
        port.flags = connected || portChoice.empty() ? VT_PARAM_DISABLED : 0;

        baudOptions.clear();
        int baudIndex = 0;
        for (size_t i = 0; i < std::size(Bauds); i++) {
            baudOptions += (i ? "\n" : "") + std::to_string(Bauds[i]);
            if (Bauds[i] == baud)
                baudIndex = static_cast<int>(i);
        }
        VtParam& b = Param(PBaud, VT_PARAM_CHOICE, "Baud rate");
        b.options = baudOptions.c_str();
        b.value = baudIndex;
        b.flags = connected ? VT_PARAM_DISABLED : 0;

        clockOptions.clear();
        int clockIndex = -1;
        for (size_t i = 0; i < std::size(BoardClocks); i++) {
            clockOptions += (i ? "\n" : "") + std::string(BoardClocks[i].label);
            if (BoardClocks[i].hz == boardClock)
                clockIndex = static_cast<int>(i);
        }
        VtParam& c = Param(PClock, VT_PARAM_CHOICE, "Board clock");
        c.options = clockOptions.c_str();
        c.value = clockIndex < 0 ? 2 : clockIndex;

        Param(PRetune, VT_PARAM_TOGGLE, "Retune to the board's clock").value = retune ? 1 : 0;
        VtParam& d = Param(PDelay, VT_PARAM_SPIN, "Delay (ms)");
        d.min = 0;
        d.max = 1000;
        d.step = 10;
        d.value = delayMs;
        Param(PStatus, VT_PARAM_LABEL, "Status").text = status.c_str();
        connectLabel = connected ? "Disconnect" : "Connect";
        Param(PConnect, VT_PARAM_BUTTON, connectLabel.c_str()).flags =
            !connected && portChoice.empty() ? VT_PARAM_DISABLED : 0;
        Param(PRefresh, VT_PARAM_BUTTON, "Refresh ports").flags = connected ? VT_PARAM_DISABLED : 0;

        char buf[256];
        std::string chips;
        for (int i = 0; i < 3; i++)
            if (chipsSeen & (1u << i))
                chips += (chips.empty() ? "" : ", ") + std::to_string(i + 1);
        std::snprintf(buf, sizeof buf,
                      "Frames sent  %llu\n"
                      "Late (>%d ms) %llu\n"
                      "Chips        %s\n\n"
                      "Packets: [chip, R0..R13, 0, 0], R13 = 0xFF when\n"
                      "the envelope shape is unchanged.",
                      static_cast<unsigned long long>(sent.load()), static_cast<int>(Late.count()),
                      static_cast<unsigned long long>(late.load()), chips.empty() ? "-" : chips.c_str());
        preview = buf;

        ui->title = "YmPlayer";
        ui->params = params;
        ui->param_count = ParamCount;
        ui->preview = preview.c_str();
    }

    bool ParamChanged(uint32_t index, double value)
    {
        const int v = static_cast<int>(std::lround(value));
        switch (index) {
        case PPort:
            if (v >= 0 && v < static_cast<int>(portChoice.size())) {
                portName = portChoice[static_cast<size_t>(v)];
                Set("Port", portName);
            }
            return true;
        case PBaud:
            if (v >= 0 && v < static_cast<int>(std::size(Bauds))) {
                baud = Bauds[v];
                Set("Baud", std::to_string(baud));
            }
            return true;
        case PClock:
            if (v >= 0 && v < static_cast<int>(std::size(BoardClocks))) {
                boardClock = BoardClocks[v].hz;
                Set("BoardClock", std::to_string(boardClock));
            }
            return true;
        case PRetune:
            retune = v != 0;
            Set("Retune", retune ? "1" : "0");
            return true;
        case PDelay:
            delayMs = std::clamp(v, 0, 1000);
            Set("DelayMs", std::to_string(delayMs));
            return true;
        default: return false;
        }
    }

    bool Button(uint32_t index)
    {
        if (index == PConnect) {
            if (connected) {
                Disconnect();
                Set("Connected", "0");
            } else {
                if (portName.empty() && !portChoice.empty()) {
                    portName = portChoice.front();
                    Set("Port", portName);
                }
                if (Connect())
                    Set("Connected", "1");
            }
            return true;
        }
        if (index == PRefresh) {
            RefreshPorts();
            return true;
        }
        return false;
    }
};

YmPlayer* self(VtInstance* i) { return reinterpret_cast<YmPlayer*>(i); }

VtInstance* VT_PLUGIN_CALL Create(const VtHost* host)
{
    auto* p = new YmPlayer;
    p->host = host;
    p->self = reinterpret_cast<VtInstance*>(p);
    auto& factory = ymplayer::Factory();
    p->link = factory ? factory() : std::make_unique<ymplayer::SerialLink>();
    p->Load();
    p->RefreshPorts();
    // connected when the tracker last closed: connect again (quietly: the
    // board may not be plugged in)
    if (p->GetInt("Connected", 0) && !p->portName.empty())
        p->Connect();
    else
        p->Subscribe();
    return p->self;
}

void VT_PLUGIN_CALL Destroy(VtInstance* i)
{
    YmPlayer* p = self(i);
    p->host = nullptr;  // no calls back into the host from here
    p->Disconnect();
    delete p;
}

void VT_PLUGIN_CALL DescribeUi(VtInstance* i, VtUi* ui) { self(i)->Describe(ui); }
int32_t VT_PLUGIN_CALL OnParamChanged(VtInstance* i, uint32_t index, double value, const char*)
{
    return self(i)->ParamChanged(index, value) ? 1 : 0;
}
int32_t VT_PLUGIN_CALL OnButton(VtInstance* i, uint32_t index) { return self(i)->Button(index) ? 1 : 0; }
int32_t VT_PLUGIN_CALL OnEvent(VtInstance* i, const VtEvent* e) { return self(i)->Event(*e) ? 1 : 0; }

const VtPlugin Table = {
    sizeof(VtPlugin),
    VT_PLUGIN_ABI_VERSION,
    "YmPlayer",
    "2.00",
    "Ben Baker",
    "Streams the song's registers to a YM2149 board (YM2149F Turbo Sound x3, YM2149F-Pi3) over a serial port",
    VT_PLUGIN_STANDARD,
    Create,
    Destroy,
    DescribeUi,
    OnParamChanged,
    OnButton,
    OnEvent,
};

} // namespace

extern "C" const VtPlugin* VT_PLUGIN_CALL vt_builtin_ymplayer_entry(const VtHost* host, uint32_t abi)
{
    if (abi < 1 || !host || host->size < VT_HOST_SIZE_V1)
        return nullptr;
    return &Table;
}
