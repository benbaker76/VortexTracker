// OrGen, the ornament generator (port of the C# plugin, Plugins/OrGen:
// Shiru Otaku's idea, Ben Baker's C# form), built in through the plugin ABI.
//
// As the C# form: a toolbar (Back, Clear | Load, Save | Previous, Play,
// Next), a five-octave keyboard (C-1..B-5: the right button sets the base
// key, the left button appends "the key minus the base key" to the
// ornament), the 64 steps in an 8 x 8 grid, column by column (a click sets
// the loop; the loop's steps highlighted, the next step marked), and a
// legend with Length / Loop. It edits the module's ornament in place, as the
// C# did: each change is written at once, as one undo step.
//
// The ornament here may have no steps (after Clear, as the C#'s); the
// module's then holds one step of +00. When the module's ornament changes
// otherwise (loaded from a file, undone, edited), it is read again.
#include "../../../plugin-sdk/vt_plugin.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

constexpr int GridLength = 64;  // the C# form's 8x8 labels
constexpr int Octaves = 5;      // its keyboard: C-1..B-5
constexpr int KeyCount = Octaves * 12;
constexpr int DefaultKey = 24;  // C-3

// the C# legend's colours: Cyan, Lime (Plum is the host's "hi")
constexpr const char* BaseColour = "#00FFFF";
constexpr const char* OffsetColour = "#00FF00";

enum Param : uint32_t {
    PBack,
    PClear,
    PLoad,
    PSave,
    PPrevious,
    PPlay,
    PNext,
    PKeys,
    PGrid,
    PHelpLeft,
    PHelpRight,
    PBaseKey,
    POffsetTo,
    PLoop,
    PLength,
    ParamCount
};

std::string KeyName(int key)
{
    static const char* names[12] = {"C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"};
    return std::string(names[key % 12]) + std::to_string(key / 12 + 1);
}

// the C#'s "{i:X2}|{offset:+00;-00;+00}"
std::string Cell(int i, int offset)
{
    char b[16];
    std::snprintf(b, sizeof b, "%02X|%c%02d", i & 0xFF, offset < 0 ? '-' : '+', offset < 0 ? -offset : offset);
    return b;
}

std::string Hex2(int v)
{
    char b[16];
    std::snprintf(b, sizeof b, "%02X", v & 0xFF);
    return b;
}

bool Same(const VtOrnament& a, const VtOrnament& b)
{
    if (a.length != b.length || a.loop != b.loop)
        return false;
    for (int i = 0; i < a.length && i < VT_MAX_ORNAMENT_LENGTH; ++i)
        if (a.offsets[i] != b.offsets[i])
            return false;
    return true;
}

struct OrGen {
    const VtHost* host = nullptr;
    int chip = 0;
    int index = 1;          // the module's ornament this works on
    VtOrnament ornament{};  // its steps here (length 0 after Clear)
    VtOrnament written{};   // what the module holds, as last read or written
    int baseKey = DefaultKey;
    int offsetKey = DefaultKey;

    // what describe_ui hands out
    VtParam params[ParamCount]{};
    std::string keyMarks, cells, baseText, offsetText, lengthText, title;

    // C# MainForm.OnVisibleChanged / UpdateOrnament: the selected ornament
    void Load()
    {
        VtSelection sel{};
        host->get_selection(host, &sel);
        chip = sel.chip;
        index = std::clamp(sel.ornament > 0 ? sel.ornament : 1, 1, 15);
        Read();
    }

    void Read()
    {
        std::memset(&ornament, 0, sizeof ornament);
        if (!host->read_ornament(host, chip, index, &ornament))
            std::memset(&ornament, 0, sizeof ornament);
        written = ornament;
        if (ornament.length > GridLength) {
            ornament.length = GridLength;
            host->status(host, "OrGen: only the first 64 steps of the ornament are shown");
        }
        ornament.length = std::clamp(ornament.length, 0, GridLength);
        ornament.loop = std::clamp(ornament.loop, 0, std::max(0, ornament.length - 1));
    }

    // the module's ornament changed under us (a file, undo, the editor)
    void Follow()
    {
        VtOrnament now{};
        if (host->read_ornament(host, chip, index, &now) && !Same(now, written))
            Read();
    }

    // what the module holds: at least one step, the loop inside it
    VtOrnament Result() const
    {
        VtOrnament o = ornament;
        if (o.length < 1) {
            o.length = 1;
            o.offsets[0] = 0;
        }
        o.loop = std::clamp(o.loop, 0, o.length - 1);
        return o;
    }

    // in place, one undo step a change
    void Write()
    {
        const VtOrnament o = Result();
        host->snapshot(host, VT_TARGET_ORNAMENT, chip, index);
        if (host->write_ornament(host, chip, index, &o))
            written = o;
        else
            host->status(host, "OrGen: the ornament couldn't be written");
    }

    // KeyboardPictureBox_MouseUp: append offset-to minus base
    void Add(int key)
    {
        offsetKey = key;
        const int noteIndex = std::min(ornament.length, GridLength - 1);
        ornament.offsets[noteIndex] = static_cast<int8_t>(offsetKey - baseKey);
        ornament.length = std::min(noteIndex + 1, GridLength);
        Write();
    }

    // BackButton_Click
    void Back()
    {
        if (ornament.length > 0)
            ornament.length--;
        ornament.offsets[ornament.length] = 0;
        ornament.loop = std::min(ornament.loop, ornament.length);
        Write();
    }

    // ClearButton_Click
    void Clear()
    {
        baseKey = offsetKey = DefaultKey;
        std::memset(ornament.offsets, 0, sizeof ornament.offsets);
        ornament.length = 0;
        ornament.loop = 0;
        Write();
    }

    // NoteLabel_Click: steps up to the next one may be the loop
    void SetLoop(int step)
    {
        if (step > ornament.length)
            return;
        ornament.loop = step;
        Write();
    }

    void Play()
    {
        const VtOrnament o = Result();
        host->preview_ornament(host, &o, baseKey, 0);
    }

    void Step(int delta)
    {
        const int to = std::clamp(index + delta, 1, 15);
        if (to == index)
            return;
        host->select(host, VT_TARGET_ORNAMENT, to);
        Load();
    }

    void File(const char* command)
    {
        if (VT_HOST_HAS(host, command))
            host->command(host, command, chip);
        else
            host->status(host, "OrGen: this version of the tracker can't load or save from a plugin");
    }

    void Describe(VtUi* ui)
    {
        Follow();
        title = "OrGen - Ornament " + std::to_string(index) + (chip ? " (chip " + std::to_string(chip + 1) + ")" : "");

        auto set = [&](Param i, VtParamKind kind, const char* label, uint32_t flags = 0) -> VtParam& {
            VtParam& p = params[i];
            p = VtParam{};
            p.kind = kind;
            p.flags = flags;
            p.label = label;
            p.step = 1;
            return p;
        };
        const bool files = VT_HOST_HAS(host, command);
        set(PBack, VT_PARAM_TOOL, "Back", ornament.length ? 0 : VT_PARAM_DISABLED).text = "back";
        set(PClear, VT_PARAM_TOOL, "Clear").text = "clear";
        set(PLoad, VT_PARAM_TOOL, "Load Ornament", VT_PARAM_SEPARATOR | (files ? 0 : VT_PARAM_DISABLED)).text = "open";
        set(PSave, VT_PARAM_TOOL, "Save Ornament", files ? 0 : VT_PARAM_DISABLED).text = "save";
        set(PPrevious, VT_PARAM_TOOL, "Previous Ornament", VT_PARAM_SEPARATOR | (index > 1 ? 0 : VT_PARAM_DISABLED))
            .text = "previous";
        set(PPlay, VT_PARAM_TOOL, "Play Ornament").text = "play";
        set(PNext, VT_PARAM_TOOL, "Next Ornament", index < 15 ? 0 : VT_PARAM_DISABLED).text = "next";

        keyMarks = std::to_string(baseKey) + " " + BaseColour + "\nheld " + OffsetColour;
        VtParam& keys = set(PKeys, VT_PARAM_KEYBOARD, "");
        keys.min = 0;
        keys.max = KeyCount - 1;
        keys.options = keyMarks.c_str();

        // the C# labels: column x, row y is step y + x * 8
        cells.clear();
        for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 8; ++x) {
                const int i = y + x * 8;
                if (y || x)
                    cells += '\n';
                cells += Cell(i, i < ornament.length ? ornament.offsets[i] : 0);
                if (i == ornament.length)
                    cells += "\tmark";
                else if (i < ornament.length && i >= ornament.loop)
                    cells += "\thi";
            }
        }
        VtParam& grid = set(PGrid, VT_PARAM_GRID, "");
        grid.step = 8;
        grid.options = cells.c_str();

        set(PHelpLeft, VT_PARAM_LABEL, "", VT_PARAM_SIDE).text = "LMB: Set Offset Note";
        set(PHelpRight, VT_PARAM_LABEL, "", VT_PARAM_SIDE).text = "RMB: Set Base Note";
        baseText = "Base key: " + KeyName(baseKey);
        offsetText = "Offset to: " + KeyName(offsetKey);
        lengthText = "Length: #" + Hex2(std::min(ornament.length, GridLength - 1)) + " Loop: #" + Hex2(ornament.loop);
        VtParam& b = set(PBaseKey, VT_PARAM_LABEL, "", VT_PARAM_SIDE);
        b.text = baseText.c_str();
        b.options = BaseColour;
        VtParam& o = set(POffsetTo, VT_PARAM_LABEL, "", VT_PARAM_SIDE);
        o.text = offsetText.c_str();
        o.options = OffsetColour;
        VtParam& l = set(PLoop, VT_PARAM_LABEL, "", VT_PARAM_SIDE);
        l.text = "Loop";
        l.options = "hi";
        set(PLength, VT_PARAM_LABEL, "", VT_PARAM_SIDE).text = lengthText.c_str();

        ui->title = title.c_str();
        ui->params = params;
        ui->param_count = ParamCount;
        ui->preview = nullptr;
    }

    bool Changed(uint32_t i, double value, const char* text)
    {
        const int v = static_cast<int>(value + (value < 0 ? -0.5 : 0.5));
        switch (i) {
        case PKeys:
            if (v < 0 || v >= KeyCount)
                return false;
            if (text && std::strcmp(text, "right") == 0)
                baseKey = v;  // MouseDown, right button
            else
                Add(v);       // MouseUp, left button
            return true;
        case PGrid: {
            if (v < 0 || v >= GridLength)
                return false;
            SetLoop((v / 8) + (v % 8) * 8);  // the cell's step: row + column * 8
            return true;
        }
        default:
            return false;
        }
    }

    bool Pressed(uint32_t i)
    {
        switch (i) {
        case PBack: Back(); break;
        case PClear: Clear(); break;
        case PLoad: File("ornament-load"); return false;  // its panel is described again after the load
        case PSave: File("ornament-save"); return false;
        case PPrevious: Step(-1); break;
        case PPlay: Play(); return false;
        case PNext: Step(+1); break;
        default: return false;
        }
        return true;
    }
};

OrGen* self(VtInstance* i) { return reinterpret_cast<OrGen*>(i); }

VtInstance* VT_PLUGIN_CALL Create(const VtHost* host)
{
    auto* g = new OrGen;
    g->host = host;
    return reinterpret_cast<VtInstance*>(g);
}

void VT_PLUGIN_CALL Destroy(VtInstance* i) { delete self(i); }

void VT_PLUGIN_CALL DescribeUi(VtInstance* i, VtUi* ui) { self(i)->Describe(ui); }

int32_t VT_PLUGIN_CALL OnParamChanged(VtInstance* i, uint32_t index, double value, const char* text)
{
    return self(i)->Changed(index, value, text) ? 1 : 0;
}

int32_t VT_PLUGIN_CALL OnButton(VtInstance* i, uint32_t index) { return self(i)->Pressed(index) ? 1 : 0; }

int32_t VT_PLUGIN_CALL OnEvent(VtInstance* i, const VtEvent* e)
{
    if (e->type == VT_EVENT_PANEL_OPENED || e->type == VT_EVENT_SONG_CHANGED) {
        self(i)->Load();
        return 1;
    }
    return 0;
}

const VtPlugin Table = {
    sizeof(VtPlugin),
    VT_PLUGIN_ABI_VERSION,
    "OrGen",
    "2.00",
    "Shiru Otaku, Ben Baker",
    "Ornament Chords Generator",
    VT_PLUGIN_ORNAMENT_EDITOR,
    Create,
    Destroy,
    DescribeUi,
    OnParamChanged,
    OnButton,
    OnEvent,
};

} // namespace

extern "C" const VtPlugin* VT_PLUGIN_CALL vt_builtin_orgen_entry(const VtHost* host, uint32_t abi)
{
    if (abi < 1 || !host || host->size < VT_HOST_SIZE_V1)
        return nullptr;
    return &Table;
}
