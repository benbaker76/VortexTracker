// Integration guard: this file needs main.slint to import and export the
// dialogs' globals (OptionsForm, ...) and Settings.h to have the Options
// fields. Until both are in, it compiles to nothing. Remove these lines
// (and the #endif at the end) when integrating.


#include "Dialogs.h"
#include "RichInfo.h"
#include "platform/FileAssociations.h"

#include "Settings.h"
#include "Song.h"
#include "Tools.h"
#include "editor/PatternEditor.h"
#include "editor/PatternView.h"
#include "main.h"

#include <SDL3/SDL_misc.h>

#include <vt/FXM2VTM.h>
#include <vt/VTM.h>
#include <vt/VTModule.h>
#include <vt/WaveAyumi.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace dialogs {

// (defined below, outside the file's anonymous namespace)
void AskText(const std::string& prompt, const std::string& initial, std::function<void(const std::string&)> done);

namespace {

const MainWindow* g_ui = nullptr;
DialogHost g_host;

// Options: the settings when it opened (Cancel puts them back), the lists shown
Settings g_saved;
std::vector<std::string> g_fonts, g_themes, g_devices, g_midiInputs, g_midiOutputs, g_serialNames;
std::shared_ptr<slint::VectorModel<WinListRow>> g_fileAssoc;
std::shared_ptr<slint::VectorModel<slint::Color>> g_colors;

// the per-use dialogs' continuations
std::function<void(int)> g_turboChosen;
std::function<void(const exporters::WavOptions&, bool)> g_wavExported;
std::function<void(const exporters::ZxOptions&)> g_zxAccepted;
std::function<void(int, bool)> g_unloopAccepted;
// Import MIDI: the file's analysis (again when the drum channel changes),
// the AY channels' picks
std::function<void(const midiimport::Options&)> g_midiAccepted;
std::function<midiimport::Analysis(int)> g_midiAnalyse;
midiimport::Analysis g_midiAnalysis;
std::shared_ptr<slint::VectorModel<int>> g_midiSlots;
const int g_midiRows[] = {0, 2, 3, 4, 6, 8, 12, 16};  // the quantise choices: 0 Auto

// MainForm.Export*: the export options, kept while the app runs (as the C# statics)
struct {
    // MainForm.ReadConfig's defaults: 44100 Hz, 16 bit, stereo, YM
    int sampleRate = 1, bitRate = 0, channels = 1, chip = 1, repeats = 0;
} g_wav;
// ExportZXForm.ZXCompAddr and the dialog's last choices
int g_zxAddress = 0xC000;
int g_zxTyped = 0xC000;
int g_zxFormat = 0;
bool g_zxDisableLoop = false;

// FXM: what the converter found on the last load, and the values to use on the next
std::optional<vt::FxmParamsEventArgs> g_fxmFound;
std::optional<vt::FxmParamsEventArgs> g_fxmUse;
std::string g_fxmPath;

const MainWindow& Ui() { return *g_ui; }

slint::SharedString S(const std::string& s) { return slint::SharedString(s); }

std::shared_ptr<slint::VectorModel<slint::SharedString>> Strings(const std::vector<std::string>& v)
{
    std::vector<slint::SharedString> out;
    out.reserve(v.size());
    for (const std::string& s : v)
        out.emplace_back(s);
    return std::make_shared<slint::VectorModel<slint::SharedString>>(out);
}

template <class T>
int IndexOf(const std::vector<T>& list, const T& value, int otherwise = 0)
{
    auto it = std::find(list.begin(), list.end(), value);
    return it == list.end() ? otherwise : static_cast<int>(it - list.begin());
}

void Status(const std::string& s)
{
    if (g_host.status)
        g_host.status(s);
}

void Changed()
{
    if (g_host.songChanged)
        g_host.songChanged();
}

std::string Hex(int v)
{
    char b[16];
    std::snprintf(b, sizeof b, "%X", v);
    return b;
}

bool ParseInt(const std::string& s, int& out, int base = 10)
{
    const char* b = s.c_str();
    while (*b == ' ')
        b++;
    if (!*b)
        return false;
    char* end = nullptr;
    const long v = std::strtol(b, &end, base);
    while (end && *end == ' ')
        end++;
    if (!end || *end)
        return false;
    out = static_cast<int>(v);
    return true;
}

// ---- Options ------------------------------------------------------------------

constexpr std::array<int, 6> IntFreqs = {48828, 50000, 60000, 100000, 200000, 48000};
constexpr std::array<int, 21> ChipFreqs = {894887,  831303,  1773400, 1750000, 1000000, 1500000, 2000000,
                                           3500000, 1520640, 1611062, 1706861, 1808356, 1915886, 2029811,
                                           2150510, 2278386, 2413866, 2557401, 2709472, 2870586, 3041280};
constexpr std::array<int, 7> SampleRates = {11025, 22050, 44100, 48000, 88200, 96000, 192000};
constexpr std::array<int, 4> SampleBits = {8, 16, 24, 32};

// HotKeys.AllHotKeys: name and default shortcut

// MainForm.FileAssociations: extension, ProgID, type (checked: the settings'
// fileAssociations string, "1" / "0" each, the C#'s)
constexpr const char* FileAssociations[][3] = {
    {".vt2", "VortexTracker2", "VortexTracker 2 Module"}, {".vtt", "VortexTracker2Theme", "VortexTracker Color Theme"},
    {".pt1", "ProTracker1", "ProTracker 1 Module"},       {".pt2", "ProTracker2", "ProTracker 2 Module"},
    {".pt3", "ProTracker3", "ProTracker 3 Module"},       {".ftc", "FastTracker", "Fast Tracker Module"},
    {".stc", "SoundTracker1", "SoundTracker 1.X Module"}, {".stp", "SoundTrackerPro", "SoundTracker Pro Module"},
    {".asc", "ASCSoundMaster", "ASC Sound Master Module"}, {".fls", "FlashTracker", "Flash Tracker Module"},
    {".gtr", "GlobalTracker", "Global Tracker Module"},   {".psc", "ProSoundCreator", "Pro Sound Creator Module"},
    {".psm", "ProSoundMaker", "Pro Sound Maker Module"},  {".sqt", "SQTracker", "SQ-Tracker Module"},
};

WinListRow Row(std::vector<std::string> cells, bool checked)
{
    WinListRow r;
    r.cells = Strings(cells);
    r.checked = checked;
    return r;
}

slint::Color Rgb(uint32_t c)
{
    return slint::Color::from_rgb_uint8((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
}

// options_form.slint's swatch index -> the theme's role (C# SetupColorBars)
constexpr themes::Role SwatchRole[36] = {
    themes::Background,       themes::SelLineBackground, themes::HighlBackground,    themes::OutBackground,
    themes::OutHlBackground,  themes::SamOrnBackground,  themes::SamOrnSelBackground, themes::Text,
    themes::SelLineText,      themes::HighlText,         themes::OutText,            themes::SamOrnText,
    themes::SamOrnSelText,    themes::LineNum,           themes::SelLineNum,         themes::HighlLineNum,
    themes::SamOrnLineNum,    themes::SamOrnSelLineNum,  themes::Envelope,           themes::SelEnvelope,
    themes::Noise,            themes::SelNoise,          themes::SamNoise,           themes::SamSelNoise,
    themes::Note,             themes::SelNote,           themes::NoteParams,         themes::SelNoteParams,
    themes::NoteCommands,     themes::SelNoteCommands,   themes::Separators,         themes::OutSeparators,
    themes::SamOrnSeparators, themes::SamOrnTone,        themes::SamOrnSelTone,      themes::FullScreenBackground,
};

// The swatches from the theme (C# SetupColorBars).
void FillColors(const std::string& themeName)
{
    const themes::ColorTheme& t = g_host.settings->themeList.Get(themeName);
    std::vector<slint::Color> v;
    for (themes::Role r : SwatchRole)
        v.push_back(Rgb(t.c[static_cast<size_t>(r)]));
    g_colors = std::make_shared<slint::VectorModel<slint::Color>>(v);
    Ui().global<OptionsForm>().set_colors(g_colors);
}

// The theme list (C# FillColorThemesList), the current one selected.
void FillThemes()
{
    const Settings& s = *g_host.settings;
    g_themes = s.themeList.Names();
    const OptionsForm& o = Ui().global<OptionsForm>();
    o.set_themes(Strings(g_themes));
    o.set_theme(IndexOf(g_themes, s.themeList.Get(s.theme).name, 0));
    FillColors(s.theme);
}

std::string Pick(const std::vector<std::string>& list, int index)
{
    return index > 0 && index < static_cast<int>(list.size()) ? list[static_cast<size_t>(index)] : std::string();
}

// The dialog's values into the settings (the C# handlers, all at once).
void ReadOptions()
{
    const OptionsForm& o = Ui().global<OptionsForm>();
    Settings& s = *g_host.settings;
    // Main
    s.decLines = o.get_dec_lines();
    s.decNoise = o.get_dec_noise();
    s.highlightSpeed = o.get_highlight_speed();
    s.disableSeparators = o.get_disable_separators();
    s.disableHints = o.get_disable_hints();
    s.disableCtrlClick = o.get_disable_ctrl_click();
    s.disableInfoWindow = o.get_disable_info_window();
    s.startupAction = o.get_startup_action();
    s.templateSong = std::string(o.get_template_song());
    s.autoBackups = o.get_auto_backups();
    s.backupMinutes = o.get_backup_minutes();
    s.defaultTable = o.get_default_table();
    s.priority = o.get_priority();
    // Visualizations
    s.barsSpectrum = o.get_bars_spectrum();
    s.barsVu = o.get_bars_vu();
    s.barsOpacity = o.get_bars_opacity();
    s.barsHeight = o.get_bars_height();
    s.barsColours = o.get_bars_colours();
    s.textEffect = o.get_text_effect();
    s.textGlow = o.get_text_glow();
    s.textGlowWidth = o.get_text_glow_width();
    s.textGlowStroke = o.get_text_glow_stroke();
    s.rainbowSpeed = o.get_rainbow_speed();
    // Appearance
    const int theme = o.get_theme();
    if (theme >= 0 && theme < static_cast<int>(g_themes.size()) && g_themes[static_cast<size_t>(theme)] != s.theme) {
        s.theme = g_themes[static_cast<size_t>(theme)];
        FillColors(s.theme);
    }
    const int font = o.get_font();
    if (font >= 0 && font < static_cast<int>(g_fonts.size()))
        s.face = g_fonts[static_cast<size_t>(font)];
    s.fontSize = o.get_font_size();
    s.fontBold = o.get_font_bold();
    s.positionSize = o.get_position_size();
    s.windowTheme = o.get_window_theme();
    // Chip Emulation
    s.channelAllocation = o.get_channel_map();
    s.panA = o.get_pan_a();
    s.panB = o.get_pan_b();
    s.panC = o.get_pan_c();
    s.ym = o.get_sound_chip() == 1;
    s.engine = o.get_engine();
    s.firFilter = o.get_fir_filter();
    s.filterLength = 1 << std::clamp(o.get_filter_bits(), 4, 9);
    s.dcType = o.get_dc_type();
    s.dcCutOff = o.get_dc_cutoff();
    const int intIndex = o.get_int_freq();
    if (intIndex >= 0 && intIndex < static_cast<int>(IntFreqs.size()))
        s.intFreq = IntFreqs[static_cast<size_t>(intIndex)];
    else {
        // "Manual (Hz)": Hz with decimals, kept in mHz
        const std::string t(o.get_int_freq_manual());
        char* end = nullptr;
        const double hz = std::strtod(t.c_str(), &end);
        if (end != t.c_str() && hz > 0)
            s.intFreq = static_cast<int>(hz * 1000 + 0.5);
    }
    const int chipIndex = o.get_chip_freq();
    if (chipIndex >= 0 && chipIndex < static_cast<int>(ChipFreqs.size()))
        s.chipFreq = ChipFreqs[static_cast<size_t>(chipIndex)];
    else {
        int hz = 0;
        if (ParseInt(std::string(o.get_chip_freq_manual()), hz) && hz > 0)
            s.chipFreq = hz;
    }
    // Audio. A VT engine plays at most 96000 Hz and 16 bits; Ayumi not 8 bits
    // (OptionsForm.UpdateAudioSettings).
    int rate = o.get_sample_rate(), bits = o.get_bit_rate();
    if (s.engine < 2) {
        rate = std::min(rate, 5);
        bits = std::min(bits, 1);
    } else if (bits == 0)
        bits = 1;
    if (rate != o.get_sample_rate())
        o.set_sample_rate(rate);
    if (bits != o.get_bit_rate())
        o.set_bit_rate(bits);
    s.sampleRate = SampleRates[static_cast<size_t>(std::clamp(rate, 0, 6))];
    s.sampleBits = SampleBits[static_cast<size_t>(std::clamp(bits, 0, 3))];
    s.audioChannels = o.get_audio_channels() + 1;
    s.bufferLengthMs = o.get_buffer_length();
    s.bufferCount = o.get_buffer_count();
    s.hardwareMode = o.get_hardware_mode();
    const int serial = o.get_serial_port() - 1;
    s.serialPort = serial >= 0 && serial < static_cast<int>(g_serialNames.size()) ? g_serialNames[static_cast<size_t>(serial)]
                                                                                  : std::string();
    s.midiOutput = Pick(g_midiOutputs, o.get_midi_output());
    int clock = 0;
    if (ParseInt(std::string(o.get_device_clock()), clock) && clock > 0)
        s.deviceClock = clock;
    // Compatibility
    s.saveHeader = o.get_save_header();
    s.featuresLevel = o.get_features_level();
}

void ApplyOptions()
{
    ReadOptions();
    if (g_host.applySettings)
        g_host.applySettings();
}

// The HotKeys tab's list from the settings (C# InitOptionsHotKeys).
void FillHotKeys()
{
    std::vector<WinListRow> keys;
    const auto& all = hotkeys::All();
    for (size_t i = 0; i < all.size(); i++)
        keys.push_back(Row({all[i].name, g_host.settings->hotKeys.Shortcut(i)}, false));
    Ui().global<OptionsForm>().set_hotkeys(std::make_shared<slint::VectorModel<WinListRow>>(keys));
}

void FillOptions()
{
    const OptionsForm& o = Ui().global<OptionsForm>();
    const Settings& s = *g_host.settings;
    // Main
    o.set_dec_lines(s.decLines);
    o.set_dec_noise(s.decNoise);
    o.set_highlight_speed(s.highlightSpeed);
    o.set_disable_separators(s.disableSeparators);
    o.set_disable_hints(s.disableHints);
    o.set_disable_ctrl_click(s.disableCtrlClick);
    o.set_disable_info_window(s.disableInfoWindow);
    o.set_startup_action(s.startupAction);
    o.set_template_song(S(s.templateSong));
    o.set_auto_backups(s.autoBackups);
    o.set_backup_minutes(s.backupMinutes);
    o.set_default_table(s.defaultTable);
    o.set_table_name(S(vt::VTModule::NoteTableNames[static_cast<size_t>(std::clamp(s.defaultTable, 0, 5))]));
    o.set_priority(s.priority);
    // Appearance
    FillThemes();
    g_fonts = g_host.fontFaces ? g_host.fontFaces() : std::vector<std::string>{};
    o.set_fonts(Strings(g_fonts));
    o.set_font(IndexOf(g_fonts, s.face, -1));
    o.set_font_size(std::clamp(s.fontSize, 12, 30));
    o.set_font_bold(s.fontBold);
    o.set_position_size(s.positionSize);
    FillColors(s.theme);
    o.set_window_theme(s.windowTheme);
    // Chip Emulation
    o.set_channel_map(s.channelAllocation);
    o.set_pan_a(s.panA);
    o.set_pan_b(s.panB);
    o.set_pan_c(s.panC);
    o.set_sound_chip(s.ym ? 1 : 0);
    o.set_engine(s.engine);
    o.set_fir_filter(s.firFilter);
    int bitsN = 0;
    while ((1 << (bitsN + 1)) <= s.filterLength)
        bitsN++;
    o.set_filter_bits(std::clamp(bitsN, 4, 9));
    o.set_dc_type(s.dcType);
    o.set_dc_cutoff(s.dcCutOff);
    const int intIndex = IndexOf(std::vector<int>(IntFreqs.begin(), IntFreqs.end()), s.intFreq, 6);
    o.set_int_freq(intIndex);
    if (intIndex == 6) {
        char b[32];
        std::snprintf(b, sizeof b, "%g", s.intFreq / 1000.0);
        o.set_int_freq_manual(b);
    }
    const int chipIndex = IndexOf(std::vector<int>(ChipFreqs.begin(), ChipFreqs.end()), s.chipFreq, 21);
    o.set_chip_freq(chipIndex);
    if (chipIndex == 21)
        o.set_chip_freq_manual(S(std::to_string(s.chipFreq)));
    // Audio
    o.set_sample_rate(IndexOf(std::vector<int>(SampleRates.begin(), SampleRates.end()), s.sampleRate, 2));
    o.set_bit_rate(IndexOf(std::vector<int>(SampleBits.begin(), SampleBits.end()), s.sampleBits, 1));
    o.set_audio_channels(s.audioChannels == 1 ? 0 : 1);
    o.set_buffer_length(std::clamp(s.bufferLengthMs, 5, 2000));
    o.set_buffer_count(std::clamp(s.bufferCount, 2, 10));
    o.set_wave_out_device(S(s.audioDevice.empty() ? "Default Device" : s.audioDevice));
    o.set_device_list_shown(false);
    o.set_midi_device(S(s.midiInput.empty() ? "(None)" : s.midiInput));
    g_midiOutputs = g_host.midiOutputs ? g_host.midiOutputs() : std::vector<std::string>{};
    g_midiOutputs.insert(g_midiOutputs.begin(), "None");
    o.set_midi_outputs(Strings(g_midiOutputs));
    o.set_midi_output(s.midiOutput.empty() ? 0 : IndexOf(g_midiOutputs, s.midiOutput));
    std::vector<std::string> serialLabels{"None"};
    g_serialNames.clear();
    if (g_host.serialPorts)
        for (const auto& [name, label] : g_host.serialPorts()) {
            g_serialNames.push_back(name);
            serialLabels.push_back(label);
        }
    o.set_serial_ports(Strings(serialLabels));
    o.set_serial_port(s.serialPort.empty() ? 0 : IndexOf(g_serialNames, s.serialPort, -1) + 1);
    o.set_hardware_mode(s.hardwareMode);
    o.set_device_clock(S(std::to_string(s.deviceClock)));
    o.set_playing(g_host.playing && g_host.playing());
    // HotKeys
    FillHotKeys();
    o.set_hotkey(-1);
    // Compatibility
    {
        g_fileAssoc = std::make_shared<slint::VectorModel<WinListRow>>();
        const std::string& on = s.fileAssociations;
        size_t i = 0;
        for (const auto& f : FileAssociations) {
            g_fileAssoc->push_back(Row({f[0], f[2]}, i < on.size() && on[i] == '1'));
            i++;
        }
    }
    o.set_file_associations(g_fileAssoc);
    o.set_save_header(s.saveHeader);
    o.set_features_level(s.featuresLevel);
    // Visualizations
    o.set_bars_spectrum(s.barsSpectrum);
    o.set_bars_vu(s.barsVu);
    o.set_bars_opacity(std::clamp(s.barsOpacity, 10, 100));
    o.set_bars_height(s.barsHeight);
    o.set_bars_colours(s.barsColours);
    o.set_text_effect(s.textEffect);
    o.set_text_glow(s.textGlow);
    o.set_text_glow_width(std::clamp(s.textGlowWidth, 10, 50));
    o.set_text_glow_stroke(s.textGlowStroke);
    o.set_rainbow_speed(std::clamp(s.rainbowSpeed, 1, 50));
}

void WireOptions()
{
    const OptionsForm& o = Ui().global<OptionsForm>();
    o.on_changed([] { ApplyOptions(); });
    o.on_accepted([] {
        // OK: ApplyFileAssociations, WriteConfig, hide
        ApplyOptions();
        if (g_fileAssoc) {
            std::string on;
            std::vector<platform::FileAssociation> list;
            for (size_t i = 0; i < g_fileAssoc->row_count() && i < std::size(FileAssociations); i++) {
                const bool c = g_fileAssoc->row_data(i)->checked;
                on += c ? '1' : '0';
                list.push_back({FileAssociations[i][0], FileAssociations[i][1], FileAssociations[i][2], c});
            }
            g_host.settings->fileAssociations = on;
            platform::ApplyFileAssociations(list);
        }
        g_host.settings->Save();
        Ui().global<OptionsForm>().set_shown(false);
    });
    o.on_cancelled([] {
        // Cancel: every saved value back
        *g_host.settings = g_saved;
        if (g_host.applySettings)
            g_host.applySettings();
        Ui().global<OptionsForm>().set_shown(false);
    });
    o.on_browse_template([] {
        if (!g_host.browseFile)
            return;
        g_host.browseFile([](const std::string& path) {
            Ui().global<OptionsForm>().set_template_song(S(path));
            ApplyOptions();
        });
    });
    // C# Load/Save/Rename/Delete/Copy ThemeButton_Click (ColorThemes)
    o.on_theme_button([](const slint::SharedString& what) {
        Settings& s = *g_host.settings;
        const std::string cur = s.themeList.Get(s.theme).name;
        auto use = [](const std::string& name) {
            g_host.settings->theme = name;
            FillThemes();
            if (g_host.applySettings)
                g_host.applySettings();
        };
        const std::string w(what);
        if (w == "save") {
            if (g_host.pickSave)
                g_host.pickSave({{"Vortex Tracker Theme", "vtt"}, {"All Files", "*"}}, cur + ".vtt",
                                [cur](const std::string& path, std::string& error) {
                                    if (themes::ThemeList::SaveVtt(path, g_host.settings->themeList.Get(cur)))
                                        return true;
                                    error = "Can't write " + path;
                                    return false;
                                });
        } else if (w == "load") {
            if (g_host.pickOpen)
                g_host.pickOpen({{"Vortex Tracker Theme", "vtt"}, {"All Files", "*"}}, [use](const std::string& path) {
                    const std::string name = g_host.settings->themeList.LoadVtt(path);
                    if (name.empty())
                        Status("Not a Vortex Tracker theme: " + path);
                    else
                        use(name);
                });
        } else if (w == "duplicate" || w == "rename") {
            const bool rename = w == "rename";
            AskText(rename ? "Enter a new name" : "Enter new theme name", rename ? cur : "",
                    [rename, cur, use](const std::string& name) {
                        themes::ThemeList& list = g_host.settings->themeList;
                        if (!list.ValidName(name)) {
                            Status("A theme needs a name of its own.");
                            return;
                        }
                        if (rename ? list.Rename(cur, name) : list.Clone(cur, name))
                            use(list.Get(name).name);
                    });
        } else if (w == "delete") {
            if (s.themeList.All().size() <= 1 || !g_host.confirm || !g_host.confirm("Are you sure?"))
                return;
            s.themeList.Remove(cur);
            use(s.themeList.All().front().name);
        }
    });
    o.on_color_chosen([](int index, slint::Color c) {
        if (index < 0 || index >= 36)
            return;
        if (g_colors && index < static_cast<int>(g_colors->row_count()))
            g_colors->set_row_data(static_cast<size_t>(index), c);
        // the current theme changes (C# UpdateCurrentTheme)
        Settings& s = *g_host.settings;
        s.themeList.Get(s.theme).c[static_cast<size_t>(SwatchRole[index])] =
            (unsigned(c.red()) << 16) | (unsigned(c.green()) << 8) | c.blue();
        if (g_host.applySettings)
            g_host.applySettings();
    });
    // C# HotKeyList_KeyDown / ReAssignHotKey
    o.on_hotkey_pressed([](const slint::private_api::KeyEvent& e) {
        const int row = Ui().global<OptionsForm>().get_hotkey();
        const auto& all = hotkeys::All();
        if (row < 0 || row >= static_cast<int>(all.size()) || !g_host.keyText)
            return false;
        const std::string text =
            g_host.keyText(std::string(e.text), e.modifiers.control || e.modifiers.meta, e.modifiers.shift, e.modifiers.alt);
        if (text.empty())
            return false;  // a lone modifier: wait for the key
        const size_t i = static_cast<size_t>(row);
        if (hotkeys::IsSystem(text)) {
            Status("Error: " + std::string(all[i].name) + " Key " + text + " is a system key.");
            return true;
        }
        // the jumps take no Shift (it extends the selection)
        const std::string type = all[i].type;
        if (type.rfind("Jump", 0) == 0 && text.rfind("Shift", 0) == 0)
            return true;
        hotkeys::Table& t = g_host.settings->hotKeys;
        const int owner = t.Owner(text, i);
        if (owner >= 0) {
            if (!g_host.confirm || !g_host.confirm(std::string(all[i].name) + " Key " + text + " already assigned to " +
                                                   all[static_cast<size_t>(owner)].name + ". Assign anyway?"))
                return true;
            t.Assign(static_cast<size_t>(owner), "");
        }
        t.Assign(i, text);
        FillHotKeys();
        return true;
    });
    o.on_get_device_list([] {
        // "Default Device" and the output devices
        g_devices = g_host.audioDevices ? g_host.audioDevices() : std::vector<std::string>{};
        g_devices.insert(g_devices.begin(), "Default Device");
        const OptionsForm& f = Ui().global<OptionsForm>();
        f.set_devices(Strings(g_devices));
        const std::string& cur = g_host.settings->audioDevice;
        const int i = cur.empty() ? 0 : IndexOf(g_devices, cur, -1);
        if (i < 0)
            g_host.settings->audioDevice.clear();  // gone: the default
        f.set_device(std::max(0, i));
        f.set_device_list_shown(true);
    });
    o.on_device_selected([](int i) {
        g_host.settings->audioDevice = Pick(g_devices, i);
        Ui().global<OptionsForm>().set_wave_out_device(
            S(g_host.settings->audioDevice.empty() ? "Default Device" : g_host.settings->audioDevice));
        if (g_host.applySettings)
            g_host.applySettings();
    });
    o.on_midi_device_step([](int step) {
        // MIDINextDeviceButton / MIDIPrevDeviceButton: the next input in the list, "(None)" before the first
        g_midiInputs = g_host.midiInputs ? g_host.midiInputs() : std::vector<std::string>{};
        g_midiInputs.insert(g_midiInputs.begin(), "");
        const int cur = IndexOf(g_midiInputs, g_host.settings->midiInput, 0);
        const int next = std::clamp(cur + step, 0, static_cast<int>(g_midiInputs.size()) - 1);
        g_host.settings->midiInput = g_midiInputs[static_cast<size_t>(next)];
        Ui().global<OptionsForm>().set_midi_device(
            S(g_host.settings->midiInput.empty() ? "(None)" : g_host.settings->midiInput));
        if (g_host.applySettings)
            g_host.applySettings();
    });
    o.on_file_association_toggled([](int i, bool on) {
        if (!g_fileAssoc || i < 0 || i >= static_cast<int>(g_fileAssoc->row_count()))
            return;
        WinListRow r = *g_fileAssoc->row_data(static_cast<size_t>(i));
        r.checked = on;
        g_fileAssoc->set_row_data(static_cast<size_t>(i), r);
    });
    o.on_file_associations_all([](bool on) {
        if (!g_fileAssoc)
            return;
        for (size_t i = 0; i < g_fileAssoc->row_count(); i++) {
            WinListRow r = *g_fileAssoc->row_data(i);
            r.checked = on;
            g_fileAssoc->set_row_data(i, r);
        }
    });
}

// ---- Tracks Manager / Global Transposition / Toggle Samples ---------------------

vt::VTM* Module() { return g_host.patterns ? g_host.patterns->Module() : nullptr; }

void WireTools()
{
    const TracksManagerForm& tm = Ui().global<TracksManagerForm>();
    tm.on_operation([](int op, bool toRight) {
        vt::VTM* m = Module();
        if (!m)
            return;
        const TracksManagerForm& f = Ui().global<TracksManagerForm>();
        int l[2][3] = {{f.get_l1_pattern(), f.get_l1_line(), f.get_l1_channel()},
                       {f.get_l2_pattern(), f.get_l2_line(), f.get_l2_channel()}};
        const int* from = toRight ? l[0] : l[1];
        const int* to = toRight ? l[1] : l[0];
        if (!m->Patterns[static_cast<size_t>(std::clamp(from[0], 0, vt::MaxPatternIndex))] &&
            !m->Patterns[static_cast<size_t>(std::clamp(to[0], 0, vt::MaxPatternIndex))])
            return;
        if (op != 0 && g_host.confirm &&
            !g_host.confirm("This Operation Cannot be Undone. Are You Sure to Continue?"))
            return;
        tools::TrackArea area;
        area.lines = f.get_lines();
        area.envelope = f.get_envelope();
        area.noise = f.get_noise();
        if (tools::TracksOp(*g_host.patterns, from[0], from[1], from[2], to[0], to[1], to[2],
                            static_cast<tools::TrackOp>(op), area))
            Changed();
    });
    tm.on_transpose([](int location) {
        if (!Module())
            return;
        const TracksManagerForm& f = Ui().global<TracksManagerForm>();
        const int pat = location == 1 ? f.get_l1_pattern() : f.get_l2_pattern();
        const int line = location == 1 ? f.get_l1_line() : f.get_l2_line();
        const int chan = std::clamp(location == 1 ? f.get_l1_channel() : f.get_l2_channel(), 0, 2);
        std::array<bool, 3> chans{};
        chans[static_cast<size_t>(chan)] = true;
        if (tools::TransposeColumns(*g_host.patterns, pat, f.get_envelope(), chans, line, line + f.get_lines() - 1,
                                    f.get_semitones(), true))
            Changed();
    });

    const GlobalTransForm& gt = Ui().global<GlobalTransForm>();
    gt.on_transpose([] {
        if (!Module())
            return;
        const GlobalTransForm& f = Ui().global<GlobalTransForm>();
        const std::array<bool, 3> chans{f.get_channel_a(), f.get_channel_b(), f.get_channel_c()};
        if (!chans[0] && !chans[1] && !chans[2] && !f.get_envelope())
            return;
        if (f.get_semitones() == 0)
            return;
        if (f.get_whole_module()) {
            if (g_host.confirm &&
                !g_host.confirm("This Operation Cannot be Undone. Are You Sure You Want to Continue?"))
                return;
            tools::TransposeModule(*g_host.patterns, f.get_envelope(), chans, f.get_semitones());
            Changed();
        } else if (tools::TransposeColumns(*g_host.patterns, f.get_pattern(), f.get_envelope(), chans, 0,
                                           vt::MaxPatternLength - 1, f.get_semitones(), true))
            Changed();
    });

    const ToggleSamplesForm& ts = Ui().global<ToggleSamplesForm>();
    ts.on_toggled([](int i, bool on) {
        vt::VTM* m = Module();
        if (!m || i < 1 || i > 31)
            return;
        vt::VTModule::ValidateSample(i, *m);
        m->Samples[static_cast<size_t>(i)]->Enabled = on;
    });
}

void RefreshToggleSamples()
{
    const ToggleSamplesForm& f = Ui().global<ToggleSamplesForm>();
    std::vector<bool> checked(32, true), used(32, false);
    if (const vt::VTM* m = Module()) {
        const auto u = tools::UsedSamples(*m);
        for (size_t i = 1; i < 32; i++) {
            used[i] = u[i];
            checked[i] = !m->Samples[i] || m->Samples[i]->Enabled;
        }
    }
    f.set_checked(std::make_shared<slint::VectorModel<bool>>(checked));
    f.set_used(std::make_shared<slint::VectorModel<bool>>(used));
}

// ---- Export ZX ----------------------------------------------------------------------

exporters::Chips Chips()
{
    exporters::Chips chips;
    if (g_host.song)
        for (int i = 0; i < g_host.song->ChipCount(); i++)
            chips.push_back(g_host.song->Module(i));
    return chips;
}

// ExportZXForm.ShowZXStat
void ShowZxStat()
{
    const ExportZXForm& f = Ui().global<ExportZXForm>();
    exporters::ZxOptions o;
    o.format = static_cast<exporters::ZxFormat>(std::clamp(f.get_format(), 0, 4));
    o.address = g_zxTyped;
    o.disableLoop = f.get_disable_loop();
    exporters::ZxLayout z;
    std::string error;
    const exporters::Chips chips = Chips();
    if (chips.empty() || !exporters::ZxPrepare(chips, o, z, error)) {
        if (!error.empty())
            Status(error);
        return;
    }
    g_zxAddress = z.address;
    auto hex = [](int v) { return v < 0 ? std::string("----") : Hex(v); };
    auto paren = [&](int v) { return "(" + hex(v) + ")"; };
    f.set_max_address(S(Hex(z.maxAddress) + "):"));
    f.set_init_call(S(hex(z.initCall)));
    f.set_play_call(S(hex(z.playCall)));
    f.set_mute_call(S(hex(z.muteCall)));
    f.set_setup_byte(S(paren(z.setupByte)));
    f.set_current_position(S(paren(z.currentPosition)));
    f.set_player_length(S(hex(z.playerLength)));
    f.set_variables_address(S(hex(z.variablesAddress)));
    f.set_variables_length(S(hex(z.variablesLength)));
    f.set_module_address(S(hex(z.moduleAddress)));
    f.set_module_length(S(hex(z.moduleLength)));
    f.set_module2_address(S(hex(z.module2Address)));
    f.set_module2_length(S(hex(z.module2Length)));
}

void WireExports()
{
    const ExportWavOptionsForm& w = Ui().global<ExportWavOptionsForm>();
    w.on_exported([] {
        const ExportWavOptionsForm& f = Ui().global<ExportWavOptionsForm>();
        g_wav.sampleRate = std::clamp(f.get_sample_rate(), 0, 5);
        g_wav.bitRate = std::clamp(f.get_bit_rate(), 0, 2);
        g_wav.channels = std::clamp(f.get_channels(), 0, 1);
        g_wav.chip = std::clamp(f.get_chip(), 0, 1);
        g_wav.repeats = f.get_repeats();
        exporters::WavOptions o;
        o.sampleRate = exporters::WavSampleRates[static_cast<size_t>(g_wav.sampleRate)];
        o.bits = exporters::WavBitDepths[static_cast<size_t>(g_wav.bitRate)];
        o.channels = g_wav.channels + 1;
        o.ym = g_wav.chip == 1;
        o.repeats = g_wav.repeats;
        o.exportSelected = f.get_export_selected();
        o.separate = f.get_export_separate();
        if (auto cb = std::move(g_wavExported))
            cb(o, f.get_open_folder());
    });
    w.on_cancelled([] { g_wavExported = nullptr; });

    const ExportZXForm& z = Ui().global<ExportZXForm>();
    z.on_address_edited([](bool hex) {
        const ExportZXForm& f = Ui().global<ExportZXForm>();
        int a = 0;
        if (hex) {
            if (!ParseInt(std::string(f.get_hex_address()), a, 16))
                return;
            f.set_dec_address(S(std::to_string(a)));
        } else {
            if (!ParseInt(std::string(f.get_dec_address()), a))
                return;
            f.set_hex_address(S(Hex(a)));
        }
        g_zxTyped = a;
        ShowZxStat();
    });
    z.on_format_changed([] { ShowZxStat(); });
    z.on_accepted([] {
        const ExportZXForm& f = Ui().global<ExportZXForm>();
        g_zxFormat = f.get_format();
        g_zxDisableLoop = f.get_disable_loop();
        exporters::ZxOptions o;
        o.format = static_cast<exporters::ZxFormat>(std::clamp(g_zxFormat, 0, 4));
        o.address = g_zxAddress;
        o.disableLoop = g_zxDisableLoop;
        if (auto cb = std::move(g_zxAccepted))
            cb(o);
    });
    z.on_cancelled([] { g_zxAccepted = nullptr; });
}

// ---- Turbo Sound, Unloop, FXM, Track Info ------------------------------------------------

// Import MIDI: the rows a beat chosen (Auto: the analysis's)
int MidiRows()
{
    const int k = std::clamp(Ui().global<MidiImportForm>().get_rows_index(), 0, 7);
    return g_midiRows[k] ? g_midiRows[k] : g_midiAnalysis.suggestedRowsPerBeat;
}

// the length whole bars give, for the label by the check box
void MidiBarText()
{
    const midiimport::Analysis& a = g_midiAnalysis;
    const int len = midiimport::BarPatternLength(a, MidiRows());
    const int bar = std::max(1, static_cast<int>(std::lround(a.beatsPerBar * 4.0 / std::max(1, a.beatUnit) * MidiRows())));
    const int bars = std::max(1, len / bar);
    Ui().global<MidiImportForm>().set_bar_length_text(S(std::to_string(len) + " rows: " + std::to_string(bars) +
                                                        (bars == 1 ? " bar of " : " bars of ") + std::to_string(a.beatsPerBar) +
                                                        "/" + std::to_string(a.beatUnit)));
}

// the summary, the channel list and the quantise choices from the analysis
void MidiFill()
{
    const midiimport::Analysis& a = g_midiAnalysis;
    const MidiImportForm& f = Ui().global<MidiImportForm>();
    const int secs = static_cast<int>(a.seconds + 0.5);
    char summary[200];
    std::snprintf(summary, sizeof summary, "%.0f BPM, %d/%d, %d:%02d, PPQ %d, %d channel%s with notes", a.bpm,
                  a.beatsPerBar, a.beatUnit, secs / 60, secs % 60, a.ppq, static_cast<int>(a.channels.size()),
                  a.channels.size() == 1 ? "" : "s");
    f.set_summary(S(summary));
    std::vector<std::string> items{"None"};
    for (const midiimport::ChannelInfo& c : a.channels)
        items.push_back(c.Describe());
    f.set_channel_items(Strings(items));
    // a choice is the import's PPQ (the file's over the rows a beat) and its rows
    auto ppq = [&a](int r) {
        char t[48];
        if (a.ppq % r == 0)
            std::snprintf(t, sizeof t, "PPQ %d, %d rows a beat", a.ppq / r, r);
        else
            std::snprintf(t, sizeof t, "PPQ %.1f, %d rows a beat", static_cast<double>(a.ppq) / r, r);
        return std::string(t);
    };
    std::vector<std::string> rows{"Auto: " + ppq(a.suggestedRowsPerBeat)};
    for (int i = 1; i < 8; i++)
        rows.push_back(ppq(g_midiRows[i]));
    f.set_rows_items(Strings(rows));
    MidiBarText();
}

// AY mode: the chips channels 1-9 need
int MidiAyChips()
{
    int top = 0;
    for (const midiimport::ChannelInfo& c : g_midiAnalysis.channels)
        if (c.channel < midiimport::Slots)
            top = std::max(top, c.channel);
    return top / 3 + 1;
}

// the suggestion for `chips` chips into the AY channels' picks
void MidiSuggest(int chips)
{
    const auto slots = Ui().global<MidiImportForm>().get_mode() == 1 ? midiimport::SuggestAy(g_midiAnalysis)
                                                                      : midiimport::Suggest(g_midiAnalysis, chips);
    for (int s = 0; s < midiimport::Slots; s++) {
        int item = 0;
        for (size_t c = 0; c < g_midiAnalysis.channels.size(); c++)
            if (g_midiAnalysis.channels[c].channel == slots[static_cast<size_t>(s)])
                item = static_cast<int>(c) + 1;
        g_midiSlots->set_row_data(static_cast<size_t>(s), item);
    }
}

void WireOthers()
{
    const TurboSoundForm& t = Ui().global<TurboSoundForm>();
    t.on_accepted([](int i) {
        if (auto cb = std::move(g_turboChosen))
            cb(i);
    });
    t.on_cancelled([] { g_turboChosen = nullptr; });

    const UnloopForm& u = Ui().global<UnloopForm>();
    u.on_accepted([] {
        const UnloopForm& f = Ui().global<UnloopForm>();
        if (auto cb = std::move(g_unloopAccepted))
            cb(f.get_count(), f.get_calc_slides());
    });
    u.on_cancelled([] { g_unloopAccepted = nullptr; });

    const MidiImportForm& mi = Ui().global<MidiImportForm>();
    mi.on_chips_edited([](int chips) { MidiSuggest(chips); });
    mi.on_mode_chosen([](int k) {
        const MidiImportForm& f = Ui().global<MidiImportForm>();
        f.set_mode(k);
        if (k == 1)  // the boards' MIDI: as many chips as its channels need
            f.set_chips(MidiAyChips());
        MidiSuggest(f.get_chips());
    });
    mi.on_slot_chosen([](int slot, int item) { g_midiSlots->set_row_data(static_cast<size_t>(slot), item); });
    mi.on_rows_chosen([](int k) {
        Ui().global<MidiImportForm>().set_rows_index(k);
        MidiBarText();
    });
    mi.on_drum_channel_chosen([](int k) {
        // what counts as drums changes the analysis and the suggestion
        const MidiImportForm& f = Ui().global<MidiImportForm>();
        f.set_drum_channel(k);
        g_midiAnalysis = g_midiAnalyse(k - 1);
        MidiFill();
        MidiSuggest(f.get_chips());
    });
    mi.on_accepted([] {
        const MidiImportForm& f = Ui().global<MidiImportForm>();
        midiimport::Options o;
        o.source.fill(-1);
        for (int s = 0; s < f.get_chips() * 3; s++) {
            const int item = g_midiSlots->row_data(static_cast<size_t>(s)).value_or(0);
            if (item > 0 && item <= static_cast<int>(g_midiAnalysis.channels.size()))
                o.source[static_cast<size_t>(s)] = g_midiAnalysis.channels[static_cast<size_t>(item - 1)].channel;
        }
        o.rowsPerBeat = g_midiRows[std::clamp(f.get_rows_index(), 0, 7)];
        o.patternLength = f.get_bar_patterns() ? 0 : f.get_pattern_length();
        o.tempoChanges = f.get_tempo_changes();
        o.velocity = f.get_velocity();
        o.noteOffs = f.get_note_offs();
        o.transpose = f.get_transpose();
        o.chordsAsArpeggios = f.get_arpeggios();
        o.arpeggioSpeed = f.get_arpeggio_speed();
        o.pitchBend = f.get_pitch_bend();
        o.modWheel = f.get_mod_wheel();
        o.balanceLevels = f.get_balance_levels();
        o.buzzBass = f.get_buzz_bass();
        o.instruments = f.get_instruments();
        o.drumChannel = f.get_drum_channel() - 1;
        o.mode = f.get_mode();
        // kept for the next import (the host saves the settings)
        if (Settings* st = g_host.settings) {
            auto& m = st->midiImport;
            m.chips = f.get_chips();
            m.rowsPerBeat = o.rowsPerBeat;
            m.patternLength = o.patternLength;
            m.tempoChanges = o.tempoChanges;
            m.velocity = o.velocity;
            m.noteOffs = o.noteOffs;
            m.transpose = o.transpose;
            m.arpeggios = o.chordsAsArpeggios;
            m.arpeggioSpeed = o.arpeggioSpeed;
            m.pitchBend = o.pitchBend;
            m.modWheel = o.modWheel;
            m.balanceLevels = o.balanceLevels;
            m.buzzBass = o.buzzBass;
            m.instruments = o.instruments;
            m.drumChannel = f.get_drum_channel();
        }
        if (auto cb = std::move(g_midiAccepted))
            cb(o);
    });
    mi.on_cancelled([] { g_midiAccepted = nullptr; });

    const FxmParamsForm& x = Ui().global<FxmParamsForm>();
    x.on_start([] {
        const FxmParamsForm& f = Ui().global<FxmParamsForm>();
        vt::FxmParamsEventArgs e;
        if (!ParseInt(std::string(f.get_length()), e.Length) ||
            !ParseInt(std::string(f.get_loop_interrupt()), e.LoopInterrupt) ||
            !ParseInt(std::string(f.get_initial_tempo()), e.InitialTempo) ||
            !ParseInt(std::string(f.get_pattern_size()), e.PatternSize) ||
            !ParseInt(std::string(f.get_global_transpose()), e.GlobalTranspose) ||
            !ParseInt(std::string(f.get_amad_and_six()), e.AmadAndSix))
            return;
        if (e.InitialTempo <= 0 || e.PatternSize <= 0)
            return;
        g_fxmUse = e;
        const std::string path = g_fxmPath;
        if (g_host.reopen)
            g_host.reopen(path);
        g_fxmUse.reset();
    });
    // Cancel keeps the module as converted with the values found
    x.on_cancelled([] {});
}

} // namespace

// ---- public ----------------------------------------------------------------------------

void Init(const MainWindow& ui, DialogHost host)
{
    g_ui = &ui;
    g_host = std::move(host);
    const int maxLen = vt::MaxPatternLength;
    ui.global<TracksManagerForm>().set_max_pattern_length(maxLen);
    ui.global<TracksManagerForm>().set_max_pattern_index(vt::MaxPatternIndex);
    ui.global<GlobalTransForm>().set_max_pattern_index(vt::MaxPatternIndex);
    ui.global<FxmParamsForm>().set_max_pattern_length(maxLen);
    WireOptions();
    WireTools();
    WireExports();
    WireOthers();
}

DialogHost& Host() { return g_host; }

// Delphi's InputQuery (input_query.slint); `done` only on OK.
void AskText(const std::string& prompt, const std::string& initial, std::function<void(const std::string&)> done)
{
    const InputQueryForm& f = Ui().global<InputQueryForm>();
    f.set_title("Vortex Tracker");
    f.set_prompt(S(prompt));
    f.set_text(S(initial));
    f.on_done([done](bool ok) {
        if (ok && done)
            done(std::string(Ui().global<InputQueryForm>().get_text()));
    });
    f.set_shown(true);
}



void ShowOptions()
{
    const OptionsForm& o = Ui().global<OptionsForm>();
    if (o.get_shown())
        return;
    g_saved = *g_host.settings;
    FillOptions();
    o.set_shown(true);
}

void PlayingChanged(bool playing) { Ui().global<OptionsForm>().set_playing(playing); }

void ToggleTracksManager()
{
    const TracksManagerForm& f = Ui().global<TracksManagerForm>();
    if (f.get_shown()) {
        f.set_shown(false);
        return;
    }
    // OnVisibleChanged: Lines = MaxPatternLength, the line boxes up to one less
    f.set_lines(vt::MaxPatternLength);
    f.set_shown(true);
}

void ToggleGlobalTransposition()
{
    const GlobalTransForm& f = Ui().global<GlobalTransForm>();
    if (f.get_shown()) {
        f.set_shown(false);
        return;
    }
    if (g_host.patterns && Module())
        f.set_pattern(g_host.patterns->PatternIndex());
    f.set_shown(true);
}

void ToggleSamples()
{
    const ToggleSamplesForm& f = Ui().global<ToggleSamplesForm>();
    if (f.get_shown()) {
        f.set_shown(false);
        return;
    }
    RefreshToggleSamples();
    f.set_shown(true);
}

void SongChanged()
{
    if (!Module()) {
        Ui().global<TracksManagerForm>().set_shown(false);
        Ui().global<GlobalTransForm>().set_shown(false);
        Ui().global<ToggleSamplesForm>().set_shown(false);
        return;
    }
    if (Ui().global<ToggleSamplesForm>().get_shown())
        RefreshToggleSamples();
    if (g_host.patterns)
        Ui().global<GlobalTransForm>().set_pattern(g_host.patterns->PatternIndex());
}

void PatternShown(int pattern) { Ui().global<GlobalTransForm>().set_pattern(pattern); }

void PositionsChanged()
{
    if (Ui().global<ToggleSamplesForm>().get_shown())
        RefreshToggleSamples();
}

void ShowTrackInfo(const vt::VTM& vtm)
{
    auto trim = [](const std::string& s) {
        const size_t b = s.find_first_not_of(" \t\r\n");
        return b == std::string::npos ? std::string() : s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
    };
    std::string title = "Track Info";
    if (!trim(vtm.Title).empty())
        title = vtm.Title;
    if (!trim(vtm.Author).empty())
        title += " by " + vtm.Author;
    const TrackInfoForm& f = Ui().global<TrackInfoForm>();
    f.set_title(S(title));
    const richinfo::Runs runs = richinfo::FromInfo(vtm.Info);
    auto styled = slint::StyledText::from_markdown(richinfo::ToMarkdown(runs));
    f.set_info(styled ? *styled : slint::StyledText::from_plain_text(richinfo::ToText(runs)));
    f.on_link_clicked([](const slint::SharedString& url) {
        const std::string u(url);
        if (u.rfind("http://", 0) == 0 || u.rfind("https://", 0) == 0)
            SDL_OpenURL(u.c_str());
    });
    f.set_shown(true);
}

void ShowTurboSound(const std::vector<std::string>& items, std::function<void(int)> chosen)
{
    if (items.empty())
        return;
    g_turboChosen = std::move(chosen);
    const TurboSoundForm& f = Ui().global<TurboSoundForm>();
    f.set_items(Strings(items));
    f.set_current(-1);
    f.set_shown(true);
}

void ShowExportWav(bool selection, std::function<void(const exporters::WavOptions&, bool)> exported)
{
    g_wavExported = std::move(exported);
    const ExportWavOptionsForm& f = Ui().global<ExportWavOptionsForm>();
    f.set_sample_rate(g_wav.sampleRate);
    f.set_bit_rate(g_wav.bitRate);
    f.set_channels(g_wav.channels);
    f.set_chip(g_wav.chip);
    f.set_repeats(g_wav.repeats);
    if (selection)
        f.set_export_selected(true);
    f.set_shown(true);
}

void ShowExportZx(std::function<void(const exporters::ZxOptions&)> accepted)
{
    g_zxAccepted = std::move(accepted);
    const ExportZXForm& f = Ui().global<ExportZXForm>();
    f.set_hex_address(S(Hex(g_zxAddress)));
    f.set_dec_address(S(std::to_string(g_zxAddress)));
    f.set_format(g_zxFormat);
    f.set_disable_loop(g_zxDisableLoop);
    g_zxTyped = g_zxAddress;
    ShowZxStat();
    f.set_shown(true);
}

void ShowUnloop(std::function<void(int, bool)> accepted)
{
    // a new form each time: Count 0, Calculate Slides off
    g_unloopAccepted = std::move(accepted);
    const UnloopForm& f = Ui().global<UnloopForm>();
    f.set_count(0);
    f.set_calc_slides(false);
    f.set_shown(true);
}

void ShowMidiImport(const std::string& fileName, std::function<midiimport::Analysis(int)> analyse,
                    std::function<void(const midiimport::Options&)> accepted)
{
    g_midiAccepted = std::move(accepted);
    g_midiAnalyse = std::move(analyse);
    const MidiImportForm& f = Ui().global<MidiImportForm>();
    static const Settings defaults;
    const auto& m = g_host.settings ? g_host.settings->midiImport : defaults.midiImport;
    f.set_file_name(S(fileName));
    f.set_drum_channel(m.drumChannel);
    g_midiAnalysis = g_midiAnalyse(m.drumChannel - 1);
    int rows = 0;
    for (int i = 0; i < 8; i++)
        if (g_midiRows[i] == m.rowsPerBeat)
            rows = i;
    f.set_rows_index(rows);
    MidiFill();
    // the boards' MIDI is imported as such; the chips: what its channels need,
    // else the last import's, else enough for the channels (at most 3)
    f.set_mode(g_midiAnalysis.ayMidi ? 1 : 0);
    const int chips = g_midiAnalysis.ayMidi ? MidiAyChips()
                      : m.chips             ? m.chips
                                            : std::clamp((static_cast<int>(g_midiAnalysis.channels.size()) + 2) / 3, 1, 3);
    f.set_chips(chips);
    g_midiSlots = std::make_shared<slint::VectorModel<int>>(std::vector<int>(midiimport::Slots, 0));
    f.set_slots(g_midiSlots);
    MidiSuggest(chips);
    f.set_bar_patterns(m.patternLength == 0);
    f.set_pattern_length(m.patternLength ? m.patternLength : 64);
    f.set_tempo_changes(m.tempoChanges);
    f.set_velocity(m.velocity);
    f.set_note_offs(m.noteOffs);
    f.set_transpose(m.transpose);
    f.set_arpeggios(m.arpeggios);
    f.set_arpeggio_speed(m.arpeggioSpeed);
    f.set_pitch_bend(m.pitchBend);
    f.set_mod_wheel(m.modWheel);
    f.set_balance_levels(m.balanceLevels);
    f.set_buzz_bass(m.buzzBass);
    f.set_instruments(m.instruments);
    f.set_shown(true);
}

void ShowAbout(const std::string& version)
{
    // __DATE__ is "Mmm dd yyyy"
    static const char* months = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const char* d = __DATE__;
    const int month = static_cast<int>((std::strstr(months, std::string(d, 3).c_str()) - months) / 3) + 1;
    char date[64];
    std::snprintf(date, sizeof date, "Date of build: %02d/%02d/%s %s UTC", std::atoi(d + 4), month, d + 7, __TIME__);
    const AboutForm& f = Ui().global<AboutForm>();
    f.set_product_name("Vortex Tracker");
    f.set_version(S("Version " + version));
    f.set_build_date(date);
    f.set_shown(true);
}

void InstallFxmHook()
{
    vt::FXM2VTM::FXMDialog = [](vt::FxmParamsEventArgs& e) {
        if (g_fxmUse) {
            e = *g_fxmUse;
            return;
        }
        g_fxmFound = e;
    };
}

void AfterLoad(const std::string& path)
{
    if (g_fxmFound) {
        const vt::FxmParamsEventArgs e = *g_fxmFound;
        g_fxmFound.reset();
        g_fxmPath = path;
        const FxmParamsForm& f = Ui().global<FxmParamsForm>();
        f.set_length(S(std::to_string(e.Length)));
        f.set_loop_interrupt(S(std::to_string(e.LoopInterrupt)));
        f.set_initial_tempo(S(std::to_string(e.InitialTempo)));
        f.set_pattern_size(S(std::to_string(e.PatternSize)));
        f.set_global_transpose(S(std::to_string(e.GlobalTranspose)));
        f.set_amad_and_six(S(std::to_string(e.AmadAndSix)));
        f.set_shown(true);
        return;
    }
    const vt::VTM* m = g_host.song ? g_host.song->Module(0) : nullptr;
    if (m && m->ShowInfo && !g_host.settings->disableInfoWindow)
        ShowTrackInfo(*m);
}

void Progress(const vt::ProgressBarEventArgs& e)
{
    const vt::ProgressType type = e.Type;
    const std::string text = e.Text;
    const int minimum = e.Minimum, maximum = e.Maximum, value = e.Value;
    slint::invoke_from_event_loop([=] {
        const ProgressBarForm& f = Ui().global<ProgressBarForm>();
        switch (type) {
        case vt::ProgressType::Initialize:
            f.set_text(S(text));
            f.set_minimum(minimum);
            f.set_maximum(maximum);
            f.set_value(value);
            f.set_shown(true);
            break;
        case vt::ProgressType::Update: f.set_value(value); break;
        default: f.set_shown(false); break;
        }
    });
}

} // namespace dialogs


