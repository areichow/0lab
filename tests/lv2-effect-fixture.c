// SPDX-License-Identifier: MIT
#include <lv2/core/lv2.h>
#include <lv2/atom/atom.h>
#include <lv2/time/time.h>
#include <lv2/urid/urid.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const float *left, *right;
    float *out_left, *out_right;
    const LV2_Atom_Sequence *events;
    LV2_URID position;
    int stereo;
} Effect;

static LV2_Handle open_effect(const LV2_Descriptor *d, double rate, const char *path,
                              const LV2_Feature *const *features)
{
    (void)rate;
    (void)path;
    Effect *fx = calloc(1, sizeof *fx);
    if (!fx) return NULL;
    fx->stereo = strcmp(d->URI, "urn:zeroacid:test:mono-effect") != 0;
    for (; *features; ++features) {
        if (!strcmp((*features)->URI, LV2_URID__map)) {
            const LV2_URID_Map *map = (*features)->data;
            fx->position = map->map(map->handle, LV2_TIME__Position);
        }
    }
    return fx;
}

static void connect(LV2_Handle handle, uint32_t port, void *buffer)
{
    Effect *fx = handle;
    if (fx->stereo) {
        switch (port) {
            case 0: fx->left = buffer; break;
            case 1: fx->right = buffer; break;
            case 2: fx->out_left = buffer; break;
            case 3: fx->out_right = buffer; break;
            case 4: fx->events = buffer; break;
        }
    } else if (port == 0) fx->left = buffer;
    else if (port == 1) fx->out_left = buffer;
}

static void render_effect(LV2_Handle handle, uint32_t size)
{
    Effect *fx = handle;
    float scale = .5f;
    if (fx->events && fx->events->atom.size >= sizeof(LV2_Atom_Sequence_Body) + sizeof(LV2_Atom_Event) + sizeof(LV2_Atom_Object_Body)) {
        const LV2_Atom_Event *event = (const LV2_Atom_Event *)(&fx->events->body + 1);
        const LV2_Atom_Object *object = (const LV2_Atom_Object *)&event->body;
        if (object->body.otype == fx->position) scale = 2.f;
    }
    for (uint32_t i = 0; i < size; ++i) {
        fx->out_left[i] = scale * fx->left[i];
        if (fx->stereo) fx->out_right[i] = i == 0 ? NAN : -scale * fx->right[i];
    }
}

static void connect_instrument(LV2_Handle handle, uint32_t port, void *buffer)
{
    Effect *fx = handle;
    if (port == 1) fx->out_left = buffer;
}

static void render_instrument(LV2_Handle handle, uint32_t size)
{
    Effect *fx = handle;
    for (uint32_t i = 0; i < size; ++i) fx->out_left[i] = i % 2 ? .125f : -.125f;
}

static const LV2_Descriptor descriptors[] = {
    {"urn:zeroacid:test:mono-effect", open_effect, connect, NULL, render_effect, NULL, free, NULL},
    {"urn:zeroacid:test:stereo-effect", open_effect, connect, NULL, render_effect, NULL, free, NULL},
    {"urn:zeroacid:test:instrument", open_effect, connect_instrument, NULL, render_instrument, NULL, free, NULL},
};

LV2_SYMBOL_EXPORT const LV2_Descriptor *lv2_descriptor(uint32_t index)
{
    return index < sizeof descriptors / sizeof descriptors[0] ? &descriptors[index] : NULL;
}
