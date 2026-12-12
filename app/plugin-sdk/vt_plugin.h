/*
 * vt_plugin.h -- the Vortex Tracker plugin ABI.
 *
 * Plain C (C89-compatible declarations, fixed-width integers), so a plugin
 * built with another compiler, or in another language that speaks the C ABI
 * (Rust, Zig, ...), loads in any build of the tracker.
 *
 * A plugin is either
 *   - native: a shared library (.dll / .so / .dylib) in the plugins folder
 *     that exports
 *         const VtPlugin* vt_plugin_entry(const VtHost* host, uint32_t abi);
 *   - built in: compiled into the tracker, its entry function (same
 *     signature, any name) registered at start-up. The web build has only
 *     these.
 *
 * The host calls the entry once, after loading. `abi` is the host's
 * VT_PLUGIN_ABI_VERSION; return NULL if you can't work with it. The
 * returned table, and every string in it, must stay valid until the library
 * is unloaded (a static const VtPlugin is the usual way).
 *
 * Threads: the host calls the plugin only on its UI thread, and the plugin
 * may call the host only from inside one of those calls (events from the
 * audio and MIDI threads are queued and delivered on the UI thread).
 *
 * Memory: nothing is freed across the boundary. Pointers the plugin hands
 * the host (strings, the UI description) are the plugin's and must stay
 * valid until the next call into that plugin instance; pointers the host
 * hands the plugin are valid only for the duration of the call.
 *
 * Versioning: VT_PLUGIN_ABI_VERSION goes up when something changes
 * incompatibly. Compatible additions are appended to the end of VtHost and
 * VtPlugin, whose `size` fields say how much of the table the other side
 * has: check `host->size` before calling a function added after version 1
 * (VT_HOST_HAS(host, field)).
 *
 * Strings are UTF-8 and NUL-terminated. Booleans are int32_t (0 / 1).
 */
#ifndef VT_PLUGIN_H
#define VT_PLUGIN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VT_PLUGIN_ABI_VERSION 1u

#if defined(_WIN32)
#define VT_PLUGIN_EXPORT __declspec(dllexport)
#define VT_PLUGIN_CALL __cdecl
#else
#define VT_PLUGIN_EXPORT __attribute__((visibility("default")))
#define VT_PLUGIN_CALL
#endif

/* The limits of the module format. */
#define VT_MAX_ORNAMENT_LENGTH 255
#define VT_MAX_SAMPLE_LENGTH 64
#define VT_MAX_PATTERN_LENGTH 256

/* ---------------------------------------------------------------------- */
/* Module data, copied in and out (the host never exposes its own objects) */

typedef struct VtOrnament {
    int32_t length; /* 1..VT_MAX_ORNAMENT_LENGTH */
    int32_t loop;   /* 0..length-1 */
    int8_t offsets[VT_MAX_ORNAMENT_LENGTH]; /* semitones */
} VtOrnament;

typedef struct VtSampleTick {
    int16_t add_to_tone;
    int8_t add_to_envelope_or_noise;
    uint8_t amplitude; /* 0..15 */
    uint8_t tone_accumulation;
    uint8_t amplitude_sliding;
    uint8_t amplitude_slide_up;
    uint8_t envelope_enabled;
    uint8_t envelope_or_noise_accumulation;
    uint8_t mixer_tone;
    uint8_t mixer_noise;
    uint8_t reserved;
} VtSampleTick;

typedef struct VtSample {
    int32_t length; /* 1..VT_MAX_SAMPLE_LENGTH */
    int32_t loop;   /* 0..length-1 */
    int32_t enabled;
    VtSampleTick ticks[VT_MAX_SAMPLE_LENGTH];
} VtSample;

typedef struct VtChannelLine {
    int8_t note;      /* 0..95 (C-1..B-8), -2 sound off (R--), -1 none (---) */
    uint8_t sample;   /* 0 = unchanged */
    uint8_t ornament; /* 0 = none / unchanged */
    int8_t volume;    /* 1..15, 0 = unchanged */
    uint8_t envelope; /* 1..14 R13 shape, 15 envelope off, 0 unchanged */
    uint8_t command;  /* the additional command: number, delay, parameter */
    uint8_t command_delay;
    uint8_t command_parameter;
} VtChannelLine;

typedef struct VtPatternLine {
    uint16_t envelope; /* envelope period */
    uint8_t noise;
    uint8_t reserved;
    VtChannelLine channel[3];
} VtPatternLine;

/* What the user has selected in the editors. */
typedef struct VtSelection {
    int32_t chip;     /* 0.., the TurboSound chip shown */
    int32_t chip_count;
    int32_t position; /* in the position list */
    int32_t pattern;
    int32_t line;     /* pattern editor cursor */
    int32_t channel;  /* 0..2 */
    int32_t sample;   /* the sample editor's (1..) */
    int32_t ornament; /* the ornament editor's (1..) */
    int32_t tab;      /* VtEditTarget of the editor shown */
} VtSelection;

typedef enum VtEditTarget {
    VT_TARGET_PATTERN = 0,
    VT_TARGET_SAMPLE = 1,
    VT_TARGET_ORNAMENT = 2
} VtEditTarget;

/* ---------------------------------------------------------------------- */
/* Events (subscribe with VtHost.set_event_mask)                           */

typedef enum VtEventType {
    VT_EVENT_PANEL_OPENED = 0,  /* the host is showing the plugin's panel */
    VT_EVENT_PANEL_CLOSED = 1,
    VT_EVENT_SONG_CHANGED = 2,  /* a new or loaded song */
    VT_EVENT_PLAYBACK = 3,      /* the player advanced one interrupt (per chip) */
    VT_EVENT_REGISTERS = 4,     /* AY registers of one interrupt (per chip) */
    VT_EVENT_MIDI_IN = 5,       /* a MIDI message arrived */
    VT_EVENT_PLAY_STARTED = 6,
    VT_EVENT_PLAY_STOPPED = 7
} VtEventType;

#define VT_EVENT_BIT(type) (1u << (type))
/* PANEL_OPENED/CLOSED are always delivered. */

typedef struct VtPlaybackEvent {
    int32_t chip;
    uint8_t notes[3];        /* the channels' notes */
    uint8_t sound_enabled[3];
    uint16_t tones[3];       /* tone periods */
    uint8_t registers[14];   /* R0..R13 */
} VtPlaybackEvent;

typedef struct VtRegisterEvent {
    int32_t chip;
    uint8_t registers[14]; /* R0..R13; R13 is the current envelope shape */
    /* 1: the player wrote R13 this interrupt (a real chip restarts its
       envelope when R13 is written); 0: R13 is unchanged and must not be
       written again (send 0xFF in YM-style streams). In what was padding,
       so hosts from before it give 0. */
    uint8_t env_written;
    uint8_t reserved;
    int32_t slot_us;      /* one interrupt, in microseconds */
    int64_t play_at_us;   /* when a real chip should get them (since play started) */
    /* Added later (the event grew; plugins only read it through a pointer):
       the song's chip clock in Hz, e.g. 1773400 for a ZX Spectrum's AY;
       0 from older hosts. */
    int32_t clock_hz;
} VtRegisterEvent;

typedef struct VtMidiEvent {
    uint8_t bytes[3];
    uint8_t length;
    double timestamp; /* seconds since the previous message */
} VtMidiEvent;

typedef struct VtEvent {
    uint32_t type; /* VtEventType */
    union {
        VtPlaybackEvent playback;
        VtRegisterEvent registers;
        VtMidiEvent midi;
    } u;
} VtEvent;

/* ---------------------------------------------------------------------- */
/* The plugin's panel, described: the host lays it out with its own widgets */

typedef enum VtParamKind {
    VT_PARAM_LABEL = 0,  /* text only (label + text) */
    VT_PARAM_SLIDER = 1, /* value in [min, max], step 1 for whole numbers */
    VT_PARAM_SPIN = 2,   /* whole number in [min, max] */
    VT_PARAM_CHOICE = 3, /* value = index into options */
    VT_PARAM_TOGGLE = 4, /* value 0 / 1 */
    VT_PARAM_BUTTON = 5, /* label is the caption; on_button(index) */
    VT_PARAM_TEXT = 6,   /* an editable line, in `text` */
    /* Added after version 1 (a host from before shows them as labels):
       TOOL     a button in a toolbar across the top of the panel. `text` names
                an icon of the host's set (see below); `label` is its tooltip.
                on_button(index). Without a known icon it shows `label`.
       KEYBOARD a piano: keys `min`..`max` (0 = C-1, a semitone each; whole
                octaves look best). `options` marks keys, one per line:
                "<key> <colour>", or "held <colour>" for the key under the
                pressed left button. on_param_changed(index, key, "left") when
                the left button is released on a key, (index, key, "right")
                when the right button is pressed on one.
       GRID     cells of text, `step` columns, row by row. `options` holds a
                cell a line: "<text>" or "<text>\t<style>".
                on_param_changed(index, cell) on a click.
       Colours: "#RRGGBB", or a style the host draws in its theme: "hi" (a
       highlighted cell, e.g. a loop), "mark" (a marked one, e.g. the next
       step). A LABEL's `options` may hold one: a swatch before its text.
       Icon names: back, clear, open, save, previous, play, next, stop, new,
       undo, redo, loop, options. */
    VT_PARAM_TOOL = 7,
    VT_PARAM_KEYBOARD = 8,
    VT_PARAM_GRID = 9
} VtParamKind;

#define VT_PARAM_DISABLED 1u  /* greyed out */
/* Added after version 1: */
#define VT_PARAM_SIDE 2u      /* in a column right of the others (a legend) */
#define VT_PARAM_SEPARATOR 4u /* a TOOL: a separator before it */

typedef struct VtParam {
    uint32_t kind;  /* VtParamKind */
    uint32_t flags; /* VT_PARAM_DISABLED */
    const char* label;
    double min, max, step;
    double value;
    const char* text;    /* LABEL / TEXT; may be NULL */
    const char* options; /* CHOICE: the options separated by '\n' */
} VtParam;

typedef struct VtUi {
    const char* title;     /* the panel's title; NULL = the plugin's name */
    const VtParam* params; /* laid out top to bottom; buttons in a row below */
    uint32_t param_count;
    const char* preview;   /* monospaced text, e.g. what Apply would write; may be NULL */
} VtUi;

/* ---------------------------------------------------------------------- */
/* The host                                                                */

typedef struct VtHost VtHost;
typedef struct VtInstance VtInstance; /* opaque: whatever the plugin's create returns */

struct VtHost {
    uint32_t size;        /* sizeof(VtHost) of the host's build */
    uint32_t abi_version; /* VT_PLUGIN_ABI_VERSION of the host's build */
    void* host_data;      /* the host's; don't touch */

    /* Selection and navigation. */
    void(VT_PLUGIN_CALL* get_selection)(const VtHost* host, VtSelection* out);
    /* Shows ornament/sample `index` (or pattern) in its editor. */
    void(VT_PLUGIN_CALL* select)(const VtHost* host, uint32_t target, int32_t index);

    /* Module data. chip < VtSelection.chip_count. Return 1 on success, 0 if
       there is no such item or chip. Reading an item the module doesn't
       have yet gives the empty default (and returns 1). */
    int32_t(VT_PLUGIN_CALL* read_ornament)(const VtHost* host, int32_t chip, int32_t index, VtOrnament* out);
    int32_t(VT_PLUGIN_CALL* write_ornament)(const VtHost* host, int32_t chip, int32_t index, const VtOrnament* in);
    int32_t(VT_PLUGIN_CALL* read_sample)(const VtHost* host, int32_t chip, int32_t index, VtSample* out);
    int32_t(VT_PLUGIN_CALL* write_sample)(const VtHost* host, int32_t chip, int32_t index, const VtSample* in);
    /* The pattern's length in lines, 0 if the pattern doesn't exist. */
    int32_t(VT_PLUGIN_CALL* pattern_length)(const VtHost* host, int32_t chip, int32_t pattern);
    /* Copy `count` lines from `first`; returns the number copied. */
    int32_t(VT_PLUGIN_CALL* read_pattern_lines)(const VtHost* host, int32_t chip, int32_t pattern, int32_t first,
                                                int32_t count, VtPatternLine* out);
    int32_t(VT_PLUGIN_CALL* write_pattern_lines)(const VtHost* host, int32_t chip, int32_t pattern, int32_t first,
                                                 int32_t count, const VtPatternLine* in);

    /* Undo: the next write to this item becomes one step in its editor's
       undo history (before = the item now, after = what is written). Writes
       without a snapshot are not undoable. */
    void(VT_PLUGIN_CALL* snapshot)(const VtHost* host, uint32_t target, int32_t chip, int32_t index);

    /* Previews through the audio output (not while the song plays). note is
       0..95; sample 1.. (0 = the sample editor's). */
    void(VT_PLUGIN_CALL* preview_ornament)(const VtHost* host, const VtOrnament* ornament, int32_t note,
                                           int32_t sample);
    void(VT_PLUGIN_CALL* preview_sample)(const VtHost* host, const VtSample* sample, int32_t note);
    void(VT_PLUGIN_CALL* preview_note)(const VtHost* host, int32_t note, int32_t sample, int32_t ornament);
    void(VT_PLUGIN_CALL* preview_stop)(const VtHost* host);

    /* A message in the status bar. */
    void(VT_PLUGIN_CALL* status)(const VtHost* host, const char* message);
    /* Raw MIDI out to the selected output (1..3 bytes, or a SysEx). */
    void(VT_PLUGIN_CALL* midi_send)(const VtHost* host, const uint8_t* bytes, uint32_t count);

    /* Which events this instance gets in on_event: VT_EVENT_BIT()s. */
    void(VT_PLUGIN_CALL* set_event_mask)(const VtHost* host, VtInstance* instance, uint32_t mask);
    /* The instance's UI changed outside a param/button call (e.g. on an
       event): the host calls describe_ui again. */
    void(VT_PLUGIN_CALL* ui_changed)(const VtHost* host, VtInstance* instance);

    /* Added after version 1 (check with VT_HOST_HAS). The plugin's own
       settings, kept with the tracker's ([Plugin.<name>] in its settings
       file). get_setting copies the value of `key` (NUL-terminated, cut to
       fit) into out[size] and returns its full length in bytes, or -1 if the
       key isn't set (out then holds ""). set_setting stores it; value NULL
       removes the key. May be called from create(). */
    int32_t(VT_PLUGIN_CALL* get_setting)(const VtHost* host, VtInstance* instance, const char* key, char* out,
                                         uint32_t size);
    void(VT_PLUGIN_CALL* set_setting)(const VtHost* host, VtInstance* instance, const char* key, const char* value);

    /* Added after version 1 (VT_HOST_HAS). Runs one of the tracker's own
       commands on chip `chip`: "ornament-load" / "ornament-save" and
       "sample-load" / "sample-save" (the editors' Load / Save of the current
       ornament or sample, with the tracker's file dialog; the plugin hears of
       the change when its panel is described again). Returns 0 if there is
       no such command. */
    int32_t(VT_PLUGIN_CALL* command)(const VtHost* host, const char* name, int32_t chip);
};

/* The size of a version 1 host table: what every host has. Check
   host->size >= VT_HOST_SIZE_V1 in the entry (not sizeof(VtHost), which grows
   with each addition and would refuse older hosts), and VT_HOST_HAS for
   anything added later. */
#define VT_HOST_SIZE_V1 offsetof(VtHost, get_setting)

#define VT_HOST_HAS(host, field) \
    ((host)->size >= offsetof(VtHost, field) + sizeof((host)->field) && (host)->field != NULL)

/* ---------------------------------------------------------------------- */
/* The plugin                                                              */

typedef enum VtPluginType { /* the C# PluginType */
    VT_PLUGIN_STANDARD = 0,
    VT_PLUGIN_SAMPLE_EDITOR = 1,
    VT_PLUGIN_ORNAMENT_EDITOR = 2,
    VT_PLUGIN_PATTERN_EDITOR = 3,
    VT_PLUGIN_UTILITY = 4
} VtPluginType;

typedef struct VtPlugin {
    uint32_t size;        /* sizeof(VtPlugin) */
    uint32_t abi_version; /* VT_PLUGIN_ABI_VERSION the plugin was built with */

    const char* name; /* unique; the key in the enabled list */
    const char* version;
    const char* author;
    const char* description;
    uint32_t type; /* VtPluginType */

    /* One instance per enabled plugin. NULL = failed. */
    VtInstance*(VT_PLUGIN_CALL* create)(const VtHost* host);
    void(VT_PLUGIN_CALL* destroy)(VtInstance* instance);

    /* Describe the panel into *ui (the plugin's memory, valid until the next
       call into this instance). NULL = the plugin has no panel. */
    void(VT_PLUGIN_CALL* describe_ui)(VtInstance* instance, VtUi* ui);
    /* The user changed param `index`: value (and, for TEXT, text). Return
       nonzero if the panel must be described again. May be NULL. */
    int32_t(VT_PLUGIN_CALL* on_param_changed)(VtInstance* instance, uint32_t index, double value, const char* text);
    /* A BUTTON param was pressed. Return nonzero to describe again. */
    int32_t(VT_PLUGIN_CALL* on_button)(VtInstance* instance, uint32_t index);
    /* An event (only the subscribed ones, and PANEL_OPENED/CLOSED). Return
       nonzero to describe again. May be NULL. */
    int32_t(VT_PLUGIN_CALL* on_event)(VtInstance* instance, const VtEvent* event);
} VtPlugin;

typedef const VtPlugin*(VT_PLUGIN_CALL* VtPluginEntryFn)(const VtHost* host, uint32_t abi);

#define VT_PLUGIN_ENTRY_NAME "vt_plugin_entry"

#ifdef __cplusplus
}
#endif

#endif /* VT_PLUGIN_H */
