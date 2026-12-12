#include "plugins/PluginManager.h"

#include <vt/AY.h>
#include <vt/VTModule.h>

#include <algorithm>
#include <cstring>
#include <filesystem>

namespace plugins {

namespace {

constexpr size_t MaxQueuedEvents = 4096;

template <typename T>
T clampTo(int v, int lo, int hi)
{
    return static_cast<T>(std::clamp(v, lo, hi));
}

std::vector<std::string> splitLines(const char* s)
{
    std::vector<std::string> out;
    if (!s || !*s)
        return out;
    std::string cur;
    for (const char* p = s; *p; ++p) {
        if (*p == '\n') {
            out.push_back(cur);
            cur.clear();
        } else {
            cur += *p;
        }
    }
    out.push_back(cur);
    return out;
}

std::string str(const char* s) { return s ? s : ""; }

} // namespace

const char* NativeExtension()
{
#if defined(_WIN32)
    return ".dll";
#elif defined(__APPLE__)
    return ".dylib";
#else
    return ".so";
#endif
}

const char* TypeName(VtPluginType type)
{
    switch (type) {
    case VT_PLUGIN_SAMPLE_EDITOR: return "Sample editor";
    case VT_PLUGIN_ORNAMENT_EDITOR: return "Ornament editor";
    case VT_PLUGIN_PATTERN_EDITOR: return "Pattern editor";
    case VT_PLUGIN_UTILITY: return "Utility";
    default: return "Standard";
    }
}

// ---------------------------------------------------------------------------
// vt <-> C

void ToC(const vt::Ornament& in, VtOrnament& out)
{
    std::memset(&out, 0, sizeof out);
    out.length = in.Length;
    out.loop = in.Loop;
    std::copy(in.Offsets.begin(), in.Offsets.end(), out.offsets);
}

void FromC(const VtOrnament& in, vt::Ornament& out)
{
    out.Length = std::clamp<int>(in.length, 1, VT_MAX_ORNAMENT_LENGTH);
    out.Loop = std::clamp<int>(in.loop, 0, out.Length - 1);
    std::copy(in.offsets, in.offsets + VT_MAX_ORNAMENT_LENGTH, out.Offsets.begin());
}

void ToC(const vt::Sample& in, VtSample& out)
{
    std::memset(&out, 0, sizeof out);
    out.length = in.Length;
    out.loop = in.Loop;
    out.enabled = in.Enabled ? 1 : 0;
    for (size_t i = 0; i < in.Ticks.size(); ++i) {
        const vt::SampleTick& t = in.Ticks[i];
        VtSampleTick& c = out.ticks[i];
        c.add_to_tone = t.AddToTone;
        c.add_to_envelope_or_noise = t.Add_to_Envelope_or_Noise;
        c.amplitude = t.Amplitude;
        c.tone_accumulation = t.Ton_Accumulation;
        c.amplitude_sliding = t.Amplitude_Sliding;
        c.amplitude_slide_up = t.Amplitude_Slide_Up;
        c.envelope_enabled = t.Envelope_Enabled;
        c.envelope_or_noise_accumulation = t.Envelope_or_Noise_Accumulation;
        c.mixer_tone = t.Mixer_Ton;
        c.mixer_noise = t.Mixer_Noise;
    }
}

void FromC(const VtSample& in, vt::Sample& out)
{
    out.Length = clampTo<uint8_t>(in.length, 1, VT_MAX_SAMPLE_LENGTH);
    out.Loop = clampTo<uint8_t>(in.loop, 0, out.Length - 1);
    out.Enabled = in.enabled != 0;
    for (size_t i = 0; i < out.Ticks.size(); ++i) {
        const VtSampleTick& c = in.ticks[i];
        vt::SampleTick& t = out.Ticks[i];
        t.AddToTone = c.add_to_tone;
        t.Add_to_Envelope_or_Noise = c.add_to_envelope_or_noise;
        t.Amplitude = static_cast<uint8_t>(c.amplitude & 15);
        t.Ton_Accumulation = c.tone_accumulation != 0;
        t.Amplitude_Sliding = c.amplitude_sliding != 0;
        t.Amplitude_Slide_Up = c.amplitude_slide_up != 0;
        t.Envelope_Enabled = c.envelope_enabled != 0;
        t.Envelope_or_Noise_Accumulation = c.envelope_or_noise_accumulation != 0;
        t.Mixer_Ton = c.mixer_tone != 0;
        t.Mixer_Noise = c.mixer_noise != 0;
    }
}

void ToC(const vt::Line& in, VtPatternLine& out)
{
    std::memset(&out, 0, sizeof out);
    out.envelope = in.Envelope;
    out.noise = in.Noise;
    for (int c = 0; c < 3; ++c) {
        const vt::ChannelLine& l = in.Channel[static_cast<size_t>(c)];
        VtChannelLine& o = out.channel[c];
        o.note = l.Note;
        o.sample = l.Sample;
        o.ornament = l.Ornament;
        o.volume = l.Volume;
        o.envelope = l.Envelope;
        o.command = l.AdditionalCommand.Number;
        o.command_delay = l.AdditionalCommand.Delay;
        o.command_parameter = l.AdditionalCommand.Parameter;
    }
}

void FromC(const VtPatternLine& in, vt::Line& out)
{
    out.Envelope = in.envelope;
    out.Noise = static_cast<uint8_t>(in.noise & 31);
    for (int c = 0; c < 3; ++c) {
        const VtChannelLine& o = in.channel[c];
        vt::ChannelLine& l = out.Channel[static_cast<size_t>(c)];
        l.Note = clampTo<int8_t>(o.note, -2, 95);
        l.Sample = clampTo<uint8_t>(o.sample, 0, 31);
        l.Ornament = clampTo<uint8_t>(o.ornament, 0, 15);
        l.Volume = clampTo<int8_t>(o.volume, 0, 15);
        l.Envelope = clampTo<uint8_t>(o.envelope, 0, 15);
        l.AdditionalCommand.Number = static_cast<uint8_t>(o.command & 15);
        l.AdditionalCommand.Delay = o.command_delay;
        l.AdditionalCommand.Parameter = o.command_parameter;
    }
}

// ---------------------------------------------------------------------------

PluginManager::PluginManager(PluginHostServices services, NativeLoader loader)
    : services_(std::move(services)), loader_(std::move(loader))
{
    host_.size = sizeof(VtHost);
    host_.abi_version = VT_PLUGIN_ABI_VERSION;
    host_.host_data = this;
    host_.get_selection = hGetSelection;
    host_.select = hSelect;
    host_.read_ornament = hReadOrnament;
    host_.write_ornament = hWriteOrnament;
    host_.read_sample = hReadSample;
    host_.write_sample = hWriteSample;
    host_.pattern_length = hPatternLength;
    host_.read_pattern_lines = hReadPatternLines;
    host_.write_pattern_lines = hWritePatternLines;
    host_.snapshot = hSnapshot;
    host_.preview_ornament = hPreviewOrnament;
    host_.preview_sample = hPreviewSample;
    host_.preview_note = hPreviewNote;
    host_.preview_stop = hPreviewStop;
    host_.status = hStatus;
    host_.midi_send = hMidiSend;
    host_.set_event_mask = hSetEventMask;
    host_.ui_changed = hUiChanged;
    host_.get_setting = hGetSetting;
    host_.set_setting = hSetSetting;
    host_.command = hCommand;
}

PluginManager::~PluginManager()
{
    for (auto& p : plugins_)
        destroy(*p);
    if (loader_) {
        for (auto& p : plugins_)
            if (p->library)
                loader_.close(p->library);
    }
}

bool PluginManager::add(const VtPlugin* t, bool builtin, const std::string& path, void* library, std::string& error)
{
    if (!t) {
        error = "the plugin refused this version of the tracker";
        return false;
    }
    // the fields of version 1 must be there
    if (t->size < offsetof(VtPlugin, on_event) + sizeof(t->on_event) || t->abi_version == 0 ||
        t->abi_version > VT_PLUGIN_ABI_VERSION) {
        error = "incompatible plugin ABI";
        return false;
    }
    if (!t->name || !*t->name || !t->create || !t->destroy) {
        error = "the plugin has no name or no create/destroy";
        return false;
    }
    if (Find(t->name) >= 0) {
        error = std::string("a plugin named \"") + t->name + "\" is already there";
        return false;
    }
    auto p = std::make_unique<Plugin>();
    p->table = t;
    p->library = library;
    p->info.name = t->name;
    p->info.version = str(t->version);
    p->info.author = str(t->author);
    p->info.description = str(t->description);
    p->info.type = t->type <= VT_PLUGIN_UTILITY ? static_cast<VtPluginType>(t->type) : VT_PLUGIN_STANDARD;
    p->info.builtin = builtin;
    p->info.path = path;
    plugins_.push_back(std::move(p));
    // enabled in the settings already?
    if (std::find(enabledNames_.begin(), enabledNames_.end(), t->name) != enabledNames_.end())
        SetEnabled(Count() - 1, true);
    return true;
}

bool PluginManager::RegisterBuiltin(VtPluginEntryFn entry)
{
    std::string error;
    return entry && add(entry(&host_, VT_PLUGIN_ABI_VERSION), true, {}, nullptr, error);
}

void PluginManager::RegisterBuiltins()
{
    RegisterBuiltin(vt_builtin_orgen_entry);
    RegisterBuiltin(vt_builtin_logger_entry);
    RegisterBuiltin(vt_builtin_ymplayer_entry);
}

bool PluginManager::LoadNative(const std::string& path, std::string& error)
{
    if (!loader_) {
        error = "native plugins aren't supported here";
        return false;
    }
    void* lib = loader_.open(path, error);
    if (!lib) {
        if (error.empty())
            error = "can't load the library";
        return false;
    }
    auto entry = reinterpret_cast<VtPluginEntryFn>(loader_.symbol(lib, VT_PLUGIN_ENTRY_NAME));
    if (!entry) {
        error = "no " VT_PLUGIN_ENTRY_NAME;
        loader_.close(lib);
        return false;
    }
    if (!add(entry(&host_, VT_PLUGIN_ABI_VERSION), false, path, lib, error)) {
        loader_.close(lib);
        return false;
    }
    return true;
}

int PluginManager::Discover(const std::string& folder, std::vector<std::string>* errors)
{
    if (!loader_ || folder.empty())
        return 0;
    namespace fs = std::filesystem;
    // UTF-8 in and out (on Windows a plain std::string path is the ANSI code page)
    auto utf8 = [](const fs::path& p) {
        const std::u8string s = p.u8string();
        return std::string(s.begin(), s.end());
    };
    const fs::path dir(std::u8string(folder.begin(), folder.end()));
    std::error_code ec;
    if (!fs::is_directory(dir, ec))
        return 0;
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (entry.is_regular_file(ec) && entry.path().extension() == NativeExtension())
            files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    int added = 0;
    for (const auto& f : files) {
        std::string error;
        if (LoadNative(utf8(f), error))
            ++added;
        else if (errors)
            errors->push_back(utf8(f.filename()) + ": " + error);
    }
    return added;
}

int PluginManager::Find(const std::string& name) const
{
    for (size_t i = 0; i < plugins_.size(); ++i)
        if (plugins_[i]->info.name == name)
            return static_cast<int>(i);
    return -1;
}

void PluginManager::destroy(Plugin& p)
{
    if (!p.instance)
        return;
    if (p.info.panelOpen) {
        VtEvent e{};
        e.type = VT_EVENT_PANEL_CLOSED;
        deliver(p, e);
        p.info.panelOpen = false;
    }
    p.table->destroy(p.instance);
    p.instance = nullptr;
    p.mask = 0;
    p.dirty = false;
    p.info.enabled = false;
}

bool PluginManager::SetEnabled(int index, bool on)
{
    if (index < 0 || index >= Count())
        return false;
    Plugin& p = *plugins_[static_cast<size_t>(index)];
    auto it = std::find(enabledNames_.begin(), enabledNames_.end(), p.info.name);
    if (on) {
        if (!p.instance) {
            creating_ = &p;
            p.instance = p.table->create(&host_);
            creating_ = nullptr;
            p.info.enabled = p.instance != nullptr;
        }
        if (p.info.enabled && it == enabledNames_.end())
            enabledNames_.push_back(p.info.name);
    } else {
        destroy(p);
        if (it != enabledNames_.end())
            enabledNames_.erase(it);
    }
    updateWanted();
    flushDirty();
    return p.info.enabled == on;
}

std::vector<std::string> PluginManager::EnabledNames() const { return enabledNames_; }

void PluginManager::SetEnabledNames(const std::vector<std::string>& names)
{
    for (int i = 0; i < Count(); ++i) {
        const bool on = std::find(names.begin(), names.end(), Info(i).name) != names.end();
        SetEnabled(i, on);
    }
    enabledNames_ = names;
}

std::string PluginManager::JoinNames(const std::vector<std::string>& names)
{
    std::string out;
    for (const auto& n : names) {
        if (!out.empty())
            out += ';';
        out += n;
    }
    return out;
}

std::vector<std::string> PluginManager::SplitNames(const std::string& joined)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : joined + ";") {
        if (c == ';') {
            if (!cur.empty())
                out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// panels

bool PluginManager::HasPanel(int index) const
{
    if (index < 0 || index >= Count())
        return false;
    const Plugin& p = *plugins_[static_cast<size_t>(index)];
    return p.instance && p.table->describe_ui;
}

void PluginManager::OpenPanel(int index)
{
    if (!HasPanel(index))
        return;
    Plugin& p = *plugins_[static_cast<size_t>(index)];
    p.info.panelOpen = true;
    VtEvent e{};
    e.type = VT_EVENT_PANEL_OPENED;
    deliver(p, e);
    p.dirty = true;
    flushDirty();
}

void PluginManager::ClosePanel(int index)
{
    if (!HasPanel(index))
        return;
    Plugin& p = *plugins_[static_cast<size_t>(index)];
    if (!p.info.panelOpen)
        return;
    p.info.panelOpen = false;
    VtEvent e{};
    e.type = VT_EVENT_PANEL_CLOSED;
    deliver(p, e);
    p.dirty = false;
    flushDirty();
}

bool PluginManager::Describe(int index, PluginUi& out)
{
    out = {};
    if (!HasPanel(index))
        return false;
    Plugin& p = *plugins_[static_cast<size_t>(index)];
    VtUi ui{};
    p.table->describe_ui(p.instance, &ui);
    out.title = ui.title ? ui.title : p.info.name;
    out.preview = str(ui.preview);
    if (ui.params) {
        for (uint32_t i = 0; i < ui.param_count; ++i) {
            const VtParam& s = ui.params[i];
            UiParam d;
            d.kind = s.kind <= VT_PARAM_GRID ? static_cast<VtParamKind>(s.kind) : VT_PARAM_LABEL;
            d.enabled = (s.flags & VT_PARAM_DISABLED) == 0;
            d.side = (s.flags & VT_PARAM_SIDE) != 0;
            d.separator = (s.flags & VT_PARAM_SEPARATOR) != 0;
            d.label = str(s.label);
            d.min = s.min;
            d.max = s.max;
            d.step = s.step;
            d.value = s.value;
            d.text = str(s.text);
            d.options = splitLines(s.options);
            out.params.push_back(std::move(d));
        }
    }
    return true;
}

void PluginManager::ParamChanged(int index, int param, double value, const std::string& text)
{
    if (!HasPanel(index) || param < 0)
        return;
    Plugin& p = *plugins_[static_cast<size_t>(index)];
    if (p.table->on_param_changed &&
        p.table->on_param_changed(p.instance, static_cast<uint32_t>(param), value, text.c_str()))
        p.dirty = true;
    flushDirty();
}

void PluginManager::Button(int index, int param)
{
    if (!HasPanel(index) || param < 0)
        return;
    Plugin& p = *plugins_[static_cast<size_t>(index)];
    if (p.table->on_button && p.table->on_button(p.instance, static_cast<uint32_t>(param)))
        p.dirty = true;
    flushDirty();
}

void PluginManager::flushDirty()
{
    for (size_t i = 0; i < plugins_.size(); ++i) {
        Plugin& p = *plugins_[i];
        if (!p.dirty)
            continue;
        p.dirty = false;
        if (p.instance && p.info.panelOpen && services_.uiChanged)
            services_.uiChanged(static_cast<int>(i));
    }
}

// ---------------------------------------------------------------------------
// events

void PluginManager::updateWanted()
{
    uint32_t m = 0;
    for (const auto& p : plugins_)
        if (p->instance)
            m |= p->mask;
    wanted_.store(m, std::memory_order_relaxed);
}

void PluginManager::post(const VtEvent& e)
{
    std::lock_guard lock(queueMutex_);
    if (queue_.size() >= MaxQueuedEvents)
        queue_.pop_front();
    queue_.push_back(e);
}

void PluginManager::PostPlayback(const vt::PlaybackEventArgs& a)
{
    if (!(WantedEvents() & VT_EVENT_BIT(VT_EVENT_PLAYBACK)))
        return;
    VtEvent e{};
    e.type = VT_EVENT_PLAYBACK;
    e.u.playback.chip = a.ChipIndex;
    const auto regs = a.AYRegisters.Bytes();
    std::copy(regs.begin(), regs.end(), e.u.playback.registers);
    for (int c = 0; c < 3; ++c) {
        e.u.playback.notes[c] = a.ChannelNotes[static_cast<size_t>(c)];
        e.u.playback.tones[c] = a.ChannelTones[static_cast<size_t>(c)];
        e.u.playback.sound_enabled[c] = a.ChannelSoundEnabled[static_cast<size_t>(c)] ? 1 : 0;
    }
    post(e);
}

void PluginManager::PostRegisters(const vt::RegisterEventArgs& a)
{
    if (!(WantedEvents() & VT_EVENT_BIT(VT_EVENT_REGISTERS)))
        return;
    VtEvent e{};
    e.type = VT_EVENT_REGISTERS;
    e.u.registers.chip = a.ChipIndex;
    std::copy(a.Registers.begin(), a.Registers.end(), e.u.registers.registers);
    e.u.registers.env_written = a.EnvWritten ? 1 : 0;
    e.u.registers.slot_us = a.SlotUs;
    e.u.registers.play_at_us = a.PlayAtUs;
    e.u.registers.clock_hz = vt::AY::AYFreq > 0 ? vt::AY::AYFreq : vt::AY::AYFreqDefault;
    post(e);
}

void PluginManager::PostMidi(const uint8_t* bytes, size_t count, double timestamp)
{
    if (!(WantedEvents() & VT_EVENT_BIT(VT_EVENT_MIDI_IN)) || !bytes || count == 0)
        return;
    VtEvent e{};
    e.type = VT_EVENT_MIDI_IN;
    e.u.midi.length = static_cast<uint8_t>(std::min<size_t>(count, 3));
    std::copy(bytes, bytes + e.u.midi.length, e.u.midi.bytes);
    e.u.midi.timestamp = timestamp;
    post(e);
}

void PluginManager::Post(VtEventType type)
{
    if (!(WantedEvents() & VT_EVENT_BIT(type)))
        return;
    VtEvent e{};
    e.type = type;
    post(e);
}

void PluginManager::deliver(Plugin& p, const VtEvent& e)
{
    if (p.instance && p.table->on_event && p.table->on_event(p.instance, &e))
        p.dirty = true;
}

void PluginManager::Pump()
{
    std::deque<VtEvent> events;
    {
        std::lock_guard lock(queueMutex_);
        events.swap(queue_);
    }
    for (const VtEvent& e : events) {
        // by index: a plugin may disable itself, never remove an entry
        for (size_t i = 0; i < plugins_.size(); ++i) {
            Plugin& p = *plugins_[i];
            if (p.mask & VT_EVENT_BIT(e.type))
                deliver(p, e);
        }
    }
    flushDirty();
}

// ---------------------------------------------------------------------------
// the host table

PluginManager& PluginManager::self(const VtHost* host) { return *static_cast<PluginManager*>(host->host_data); }

PluginManager::Plugin* PluginManager::byInstance(VtInstance* instance)
{
    if (!instance)
        return nullptr;
    for (auto& p : plugins_)
        if (p->instance == instance)
            return p.get();
    return creating_;  // called from create(), before it returned the instance
}

bool PluginManager::takeSnapshot(uint32_t target, int chip, int index)
{
    for (auto it = snapshots_.begin(); it != snapshots_.end(); ++it) {
        if (it->target == target && it->chip == chip && it->index == index) {
            snapshots_.erase(it);
            return true;
        }
    }
    return false;
}

void PluginManager::hGetSelection(const VtHost* host, VtSelection* out)
{
    if (!out)
        return;
    auto& m = self(host);
    *out = VtSelection{};
    out->chip_count = 1;
    out->sample = 1;
    out->ornament = 1;
    if (m.services_.selection)
        *out = m.services_.selection();
}

void PluginManager::hSelect(const VtHost* host, uint32_t target, int32_t index)
{
    auto& m = self(host);
    if (m.services_.select && target <= VT_TARGET_ORNAMENT)
        m.services_.select(static_cast<VtEditTarget>(target), index);
}

int32_t PluginManager::hReadOrnament(const VtHost* host, int32_t chip, int32_t index, VtOrnament* out)
{
    auto& m = self(host);
    vt::Ornament o;
    if (!out || !m.services_.readOrnament || !m.services_.readOrnament(chip, index, o))
        return 0;
    ToC(o, *out);
    return 1;
}

int32_t PluginManager::hWriteOrnament(const VtHost* host, int32_t chip, int32_t index, const VtOrnament* in)
{
    auto& m = self(host);
    if (!in || !m.services_.writeOrnament)
        return 0;
    vt::Ornament o;
    FromC(*in, o);
    const bool undoable = m.takeSnapshot(VT_TARGET_ORNAMENT, chip, index);
    return m.services_.writeOrnament(chip, index, o, undoable) ? 1 : 0;
}

int32_t PluginManager::hReadSample(const VtHost* host, int32_t chip, int32_t index, VtSample* out)
{
    auto& m = self(host);
    vt::Sample s;
    if (!out || !m.services_.readSample || !m.services_.readSample(chip, index, s))
        return 0;
    ToC(s, *out);
    return 1;
}

int32_t PluginManager::hWriteSample(const VtHost* host, int32_t chip, int32_t index, const VtSample* in)
{
    auto& m = self(host);
    if (!in || !m.services_.writeSample)
        return 0;
    vt::Sample s;
    FromC(*in, s);
    const bool undoable = m.takeSnapshot(VT_TARGET_SAMPLE, chip, index);
    return m.services_.writeSample(chip, index, s, undoable) ? 1 : 0;
}

int32_t PluginManager::hPatternLength(const VtHost* host, int32_t chip, int32_t pattern)
{
    auto& m = self(host);
    return m.services_.patternLength ? m.services_.patternLength(chip, pattern) : 0;
}

int32_t PluginManager::hReadPatternLines(const VtHost* host, int32_t chip, int32_t pattern, int32_t first,
                                         int32_t count, VtPatternLine* out)
{
    auto& m = self(host);
    if (!out || count <= 0 || first < 0 || !m.services_.readPatternLine)
        return 0;
    int n = 0;
    for (; n < count; ++n) {
        vt::Line l;
        if (!m.services_.readPatternLine(chip, pattern, first + n, l))
            break;
        ToC(l, out[n]);
    }
    return n;
}

int32_t PluginManager::hWritePatternLines(const VtHost* host, int32_t chip, int32_t pattern, int32_t first,
                                          int32_t count, const VtPatternLine* in)
{
    auto& m = self(host);
    if (!in || count <= 0 || first < 0 || first + count > VT_MAX_PATTERN_LENGTH || !m.services_.writePatternLines)
        return 0;
    std::vector<vt::Line> lines(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i)
        FromC(in[i], lines[static_cast<size_t>(i)]);
    const bool undoable = m.takeSnapshot(VT_TARGET_PATTERN, chip, pattern);
    return m.services_.writePatternLines(chip, pattern, first, lines, undoable) ? count : 0;
}

void PluginManager::hSnapshot(const VtHost* host, uint32_t target, int32_t chip, int32_t index)
{
    auto& m = self(host);
    if (target > VT_TARGET_ORNAMENT)
        return;
    m.takeSnapshot(target, chip, index);  // at most one pending per item
    m.snapshots_.push_back({target, chip, index});
}

void PluginManager::hPreviewOrnament(const VtHost* host, const VtOrnament* ornament, int32_t note, int32_t sample)
{
    auto& m = self(host);
    if (!ornament || !m.services_.previewOrnament)
        return;
    vt::Ornament o;
    FromC(*ornament, o);
    m.services_.previewOrnament(o, std::clamp(note, 0, 95), sample);
}

void PluginManager::hPreviewSample(const VtHost* host, const VtSample* sample, int32_t note)
{
    auto& m = self(host);
    if (!sample || !m.services_.previewSample)
        return;
    vt::Sample s;
    FromC(*sample, s);
    m.services_.previewSample(s, std::clamp(note, 0, 95));
}

void PluginManager::hPreviewNote(const VtHost* host, int32_t note, int32_t sample, int32_t ornament)
{
    auto& m = self(host);
    if (m.services_.previewNote)
        m.services_.previewNote(std::clamp(note, 0, 95), sample, ornament);
}

void PluginManager::hPreviewStop(const VtHost* host)
{
    auto& m = self(host);
    if (m.services_.previewStop)
        m.services_.previewStop();
}

void PluginManager::hStatus(const VtHost* host, const char* message)
{
    auto& m = self(host);
    if (message && m.services_.status)
        m.services_.status(message);
}

void PluginManager::hMidiSend(const VtHost* host, const uint8_t* bytes, uint32_t count)
{
    auto& m = self(host);
    if (bytes && count && m.services_.midiSend)
        m.services_.midiSend(bytes, count);
}

void PluginManager::hSetEventMask(const VtHost* host, VtInstance* instance, uint32_t mask)
{
    auto& m = self(host);
    if (Plugin* p = m.byInstance(instance)) {
        p->mask = mask;
        m.updateWanted();
    }
}

void PluginManager::hUiChanged(const VtHost* host, VtInstance* instance)
{
    auto& m = self(host);
    if (Plugin* p = m.byInstance(instance))
        p->dirty = true;  // flushed after the call into the plugin returns
}

int32_t PluginManager::hGetSetting(const VtHost* host, VtInstance* instance, const char* key, char* out,
                                   uint32_t size)
{
    auto& m = self(host);
    if (out && size)
        out[0] = '\0';
    Plugin* p = m.byInstance(instance);
    std::string value;
    if (!p || !key || !m.services_.getSetting || !m.services_.getSetting(p->info.name, key, value))
        return -1;
    if (out && size) {
        const size_t n = std::min<size_t>(value.size(), size - 1);
        std::copy(value.begin(), value.begin() + static_cast<std::ptrdiff_t>(n), out);
        out[n] = '\0';
    }
    return static_cast<int32_t>(value.size());
}

int32_t PluginManager::hCommand(const VtHost* host, const char* name, int32_t chip)
{
    auto& m = self(host);
    return name && m.services_.command && m.services_.command(name, chip) ? 1 : 0;
}

void PluginManager::hSetSetting(const VtHost* host, VtInstance* instance, const char* key, const char* value)
{
    auto& m = self(host);
    Plugin* p = m.byInstance(instance);
    if (p && key && *key && m.services_.setSetting)
        m.services_.setSetting(p->info.name, key, value);
}

} // namespace plugins
