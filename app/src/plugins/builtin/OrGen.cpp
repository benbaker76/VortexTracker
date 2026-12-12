// OrGen, the ornament generator (port of the C# plugin, Plugins/OrGen:
// Shiru Otaku's idea, Ben Baker's C# form), built in through the plugin ABI.
//
// The C# form had a piano keyboard: right-click set the base key, left-click
// appended "the key minus the base key" to the ornament, Back took the last
// step off, Clear emptied it, clicking a step set the loop, and Previous /
// Play / Next walked the module's ornaments. It edited the ornament in
// place. Here the keys are two choices, the steps are built on a copy shown
// in the preview (the C# 8x8 grid), and Apply writes it to the module as one
// undo step.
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

enum Param : uint32_t {
    POrnament,
    PBase,
    POffsetTo,
    POffset,
    PLoop,
    PLength,
    PAdd,
    PBack,
    PClear,
    PPrevious,
    PPlay,
    PNext,
    PReload,
    PApply,
    ParamCount
};

std::string KeyName(int key)
{
    static const char* names[12] = {"C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"};
    return std::string(names[key % 12]) + std::to_string(key / 12 + 1);
}

std::string Signed(int v)
{
    char b[16];
    std::snprintf(b, sizeof b, "%c%02d", v < 0 ? '-' : '+', v < 0 ? -v : v);
    return b;
}

std::string Hex2(int v)
{
    char b[16];
    std::snprintf(b, sizeof b, "%02X", v & 0xFF);
    return b;
}

struct OrGen {
    const VtHost* host = nullptr;
    int chip = 0;
    int index = 1;  // the module's ornament this works on
    VtOrnament ornament{};
    int baseKey = DefaultKey;
    int offsetKey = DefaultKey;

    // what describe_ui hands out
    VtParam params[ParamCount]{};
    std::string keyOptions, ornamentText, offsetText, lengthText, preview, title;

    // C# MainForm.OnVisibleChanged / UpdateOrnament: the shown ornament
    void Load()
    {
        VtSelection sel{};
        host->get_selection(host, &sel);
        chip = sel.chip;
        index = sel.ornament > 0 ? sel.ornament : 1;
        std::memset(&ornament, 0, sizeof ornament);
        if (!host->read_ornament(host, chip, index, &ornament))
            std::memset(&ornament, 0, sizeof ornament);
        if (ornament.length > GridLength) {
            ornament.length = GridLength;
            host->status(host, "OrGen: only the first 64 steps of the ornament are shown");
        }
        ornament.length = std::clamp(ornament.length, 0, GridLength);
        ornament.loop = std::clamp(ornament.loop, 0, std::max(0, ornament.length - 1));
    }

    // KeyboardPictureBox_MouseUp: append offset-to minus base
    void Add()
    {
        const int noteOffset = offsetKey - baseKey;
        const int noteIndex = std::min(ornament.length, GridLength - 1);
        ornament.offsets[noteIndex] = static_cast<int8_t>(noteOffset);
        ornament.length = noteIndex;
        if (ornament.length < GridLength)
            ornament.length++;
    }

    // BackButton_Click
    void Back()
    {
        if (ornament.length > 0)
            ornament.length--;
        ornament.offsets[ornament.length] = 0;
        ornament.loop = std::min(ornament.loop, std::max(0, ornament.length - 1));
    }

    // ClearButton_Click
    void Clear()
    {
        baseKey = offsetKey = DefaultKey;
        std::memset(ornament.offsets, 0, sizeof ornament.offsets);
        ornament.length = 0;
        ornament.loop = 0;
    }

    // what Apply writes: at least one step, the loop inside it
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

    void Apply()
    {
        const VtOrnament o = Result();
        host->snapshot(host, VT_TARGET_ORNAMENT, chip, index);
        if (host->write_ornament(host, chip, index, &o))
            host->status(host, ("OrGen: ornament " + std::to_string(index) + " written").c_str());
        else
            host->status(host, "OrGen: the ornament couldn't be written");
    }

    void Play()
    {
        const VtOrnament o = Result();
        host->preview_ornament(host, &o, baseKey, 0);
    }

    void Step(int delta)
    {
        host->select(host, VT_TARGET_ORNAMENT, index + delta);
        Load();
    }

    // the C# grid: 8 columns of 8, column-major; '*' marks the loop
    std::string Grid() const
    {
        std::string s;
        for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 8; ++x) {
                const int i = y + x * 8;
                s += Hex2(i) + "|";
                if (i < ornament.length) {
                    s += Signed(ornament.offsets[i]);
                    s += i >= ornament.loop ? '*' : ' ';
                } else {
                    s += i == ornament.length ? "<- " : "   ";
                    s += ' ';
                }
                if (x < 7)
                    s += ' ';
            }
            s += '\n';
        }
        s += "\n* loop   <- next step";
        return s;
    }

    void Describe(VtUi* ui)
    {
        if (keyOptions.empty()) {
            for (int k = 0; k < KeyCount; ++k) {
                if (k)
                    keyOptions += '\n';
                keyOptions += KeyName(k);
            }
        }
        ornamentText = "#" + Hex2(index) + (chip ? "  (chip " + std::to_string(chip + 1) + ")" : "");
        offsetText = Signed(offsetKey - baseKey);
        lengthText = "#" + Hex2(ornament.length) + "  Loop: #" + Hex2(ornament.loop);
        preview = Grid();
        title = "OrGen - ornament " + std::to_string(index);

        auto set = [&](Param i, VtParamKind kind, const char* label) -> VtParam& {
            VtParam& p = params[i];
            p = VtParam{};
            p.kind = kind;
            p.label = label;
            p.step = 1;
            return p;
        };
        set(POrnament, VT_PARAM_LABEL, "Ornament").text = ornamentText.c_str();
        VtParam& base = set(PBase, VT_PARAM_CHOICE, "Base key");
        base.options = keyOptions.c_str();
        base.max = KeyCount - 1;
        base.value = baseKey;
        VtParam& to = set(POffsetTo, VT_PARAM_CHOICE, "Offset to");
        to.options = keyOptions.c_str();
        to.max = KeyCount - 1;
        to.value = offsetKey;
        set(POffset, VT_PARAM_LABEL, "Offset").text = offsetText.c_str();
        VtParam& loop = set(PLoop, VT_PARAM_SPIN, "Loop");
        loop.max = std::max(0, ornament.length - 1);
        loop.value = ornament.loop;
        if (ornament.length < 2)
            loop.flags = VT_PARAM_DISABLED;
        set(PLength, VT_PARAM_LABEL, "Length").text = lengthText.c_str();
        set(PAdd, VT_PARAM_BUTTON, "Add step");
        set(PBack, VT_PARAM_BUTTON, "Back").flags = ornament.length ? 0 : VT_PARAM_DISABLED;
        set(PClear, VT_PARAM_BUTTON, "Clear");
        set(PPrevious, VT_PARAM_BUTTON, "< Prev");
        set(PPlay, VT_PARAM_BUTTON, "Play");
        set(PNext, VT_PARAM_BUTTON, "Next >");
        set(PReload, VT_PARAM_BUTTON, "Reload");
        set(PApply, VT_PARAM_BUTTON, "Apply");

        ui->title = title.c_str();
        ui->params = params;
        ui->param_count = ParamCount;
        ui->preview = preview.c_str();
    }

    bool Changed(uint32_t i, double value)
    {
        const int v = static_cast<int>(value + (value < 0 ? -0.5 : 0.5));
        switch (i) {
        case PBase:
            baseKey = std::clamp(v, 0, KeyCount - 1);
            return true;
        case POffsetTo:
            offsetKey = std::clamp(v, 0, KeyCount - 1);
            return true;
        case PLoop:
            ornament.loop = std::clamp(v, 0, std::max(0, ornament.length - 1));
            return true;
        default:
            return false;
        }
    }

    bool Pressed(uint32_t i)
    {
        switch (i) {
        case PAdd: Add(); break;
        case PBack: Back(); break;
        case PClear: Clear(); break;
        case PPrevious: Step(-1); break;
        case PPlay: Play(); return false;
        case PNext: Step(+1); break;
        case PReload: Load(); break;
        case PApply: Apply(); return false;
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

int32_t VT_PLUGIN_CALL OnParamChanged(VtInstance* i, uint32_t index, double value, const char*)
{
    return self(i)->Changed(index, value) ? 1 : 0;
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
    "1.00",
    "Shiru Otaku, Ben Baker",
    "Ornament generator: build an ornament from a base key and the keys it steps to",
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
