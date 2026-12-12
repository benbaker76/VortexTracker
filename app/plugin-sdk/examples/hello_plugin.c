/*
 * hello_plugin.c -- a minimal native Vortex Tracker plugin, in C.
 *
 * A panel with a slider and a button: "Transpose" shifts every step of the
 * ornament shown in the ornament editor by the slider's semitones, as one
 * undo step. The preview shows the ornament as it would come out.
 *
 * Build it as a shared library (see CMakeLists.txt beside this file) and put
 * the .dll / .so / .dylib in the tracker's plugins folder.
 */
#include "vt_plugin.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { P_SEMITONES, P_TRANSPOSE, P_COUNT };

typedef struct Hello {
    const VtHost* host;
    int semitones;
    VtParam params[P_COUNT];
    char preview[1024];
} Hello;

static VtInstance* VT_PLUGIN_CALL hello_create(const VtHost* host)
{
    Hello* h = (Hello*)calloc(1, sizeof(Hello));
    if (h)
        h->host = host;
    return (VtInstance*)h;
}

static void VT_PLUGIN_CALL hello_destroy(VtInstance* instance) { free(instance); }

/* the shown ornament, transposed */
static int transposed(Hello* h, VtSelection* sel, VtOrnament* o)
{
    int i;
    h->host->get_selection(h->host, sel);
    if (!h->host->read_ornament(h->host, sel->chip, sel->ornament, o))
        return 0;
    for (i = 0; i < o->length; ++i) {
        int v = o->offsets[i] + h->semitones;
        o->offsets[i] = (int8_t)(v < -96 ? -96 : v > 96 ? 96 : v);
    }
    return 1;
}

static void VT_PLUGIN_CALL hello_describe_ui(VtInstance* instance, VtUi* ui)
{
    Hello* h = (Hello*)instance;
    VtSelection sel;
    VtOrnament o;
    size_t n = 0;
    int i;

    memset(h->params, 0, sizeof h->params);
    h->params[P_SEMITONES].kind = VT_PARAM_SLIDER;
    h->params[P_SEMITONES].label = "Semitones";
    h->params[P_SEMITONES].min = -12;
    h->params[P_SEMITONES].max = 12;
    h->params[P_SEMITONES].step = 1;
    h->params[P_SEMITONES].value = h->semitones;
    h->params[P_TRANSPOSE].kind = VT_PARAM_BUTTON;
    h->params[P_TRANSPOSE].label = "Transpose";

    h->preview[0] = 0;
    if (transposed(h, &sel, &o)) {
        n += (size_t)snprintf(h->preview, sizeof h->preview, "Ornament %d:", (int)sel.ornament);
        for (i = 0; i < o.length && n + 8 < sizeof h->preview; ++i)
            n += (size_t)snprintf(h->preview + n, sizeof h->preview - n, " %+d", o.offsets[i]);
    }

    ui->title = "Hello";
    ui->params = h->params;
    ui->param_count = P_COUNT;
    ui->preview = h->preview;
}

static int32_t VT_PLUGIN_CALL hello_on_param_changed(VtInstance* instance, uint32_t index, double value,
                                                     const char* text)
{
    Hello* h = (Hello*)instance;
    (void)text;
    if (index != P_SEMITONES)
        return 0;
    h->semitones = (int)(value < 0 ? value - 0.5 : value + 0.5);
    return 1;
}

static int32_t VT_PLUGIN_CALL hello_on_button(VtInstance* instance, uint32_t index)
{
    Hello* h = (Hello*)instance;
    VtSelection sel;
    VtOrnament o;
    if (index != P_TRANSPOSE || !transposed(h, &sel, &o))
        return 0;
    h->host->snapshot(h->host, VT_TARGET_ORNAMENT, sel.chip, sel.ornament);
    if (h->host->write_ornament(h->host, sel.chip, sel.ornament, &o))
        h->host->status(h->host, "Hello: ornament transposed");
    return 1;
}

static int32_t VT_PLUGIN_CALL hello_on_event(VtInstance* instance, const VtEvent* event)
{
    (void)instance;
    return event->type == VT_EVENT_PANEL_OPENED;
}

static const VtPlugin hello_plugin = {
    sizeof(VtPlugin),
    VT_PLUGIN_ABI_VERSION,
    "Hello",
    "1.0",
    "Example",
    "Transposes the shown ornament (an example plugin in C)",
    VT_PLUGIN_ORNAMENT_EDITOR,
    hello_create,
    hello_destroy,
    hello_describe_ui,
    hello_on_param_changed,
    hello_on_button,
    hello_on_event,
};

VT_PLUGIN_EXPORT const VtPlugin* VT_PLUGIN_CALL vt_plugin_entry(const VtHost* host, uint32_t abi)
{
    /* version 1 is all this needs; refuse a host too old to have it */
    if (abi < 1 || !host || host->size < VT_HOST_SIZE_V1)
        return NULL;
    return &hello_plugin;
}
