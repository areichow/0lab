// SPDX-License-Identifier: MIT
#define _POSIX_C_SOURCE 200809L
#include <lv2/core/lv2.h>
#include <lv2/atom/atom.h>
#include <lv2/state/state.h>
#include <lv2/time/time.h>
#include <lv2/urid/urid.h>
#include <math.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <time.h>
#include <string.h>

typedef struct {
    const float *left, *right;
    float *out_left, *out_right;
    const LV2_Atom_Sequence *events;
    LV2_Atom *notify, *events_out;
    LV2_URID position, state_key, state_type;
    _Atomic int32_t blocks;
    int stereo;
} Effect;

static void simulate_slow_plugin(void)
{
    if (getenv("ZEROACID_TEST_FX_SLOW")) {
        const struct timespec delay = {0, 180000000};
        nanosleep(&delay, NULL);
    }
}

static LV2_Handle open_effect(const LV2_Descriptor *d, double rate, const char *path,
                              const LV2_Feature *const *features)
{
    (void)rate;
    (void)path;
    simulate_slow_plugin();
    Effect *fx = calloc(1, sizeof *fx);
    if (!fx) return NULL;
    atomic_init(&fx->blocks, 0);
    fx->stereo = strcmp(d->URI, "urn:zeroacid:test:mono-effect") != 0;
    for (; *features; ++features) {
        if (!strcmp((*features)->URI, LV2_URID__map)) {
            const LV2_URID_Map *map = (*features)->data;
            fx->position = map->map(map->handle, LV2_TIME__Position);
            fx->state_key = map->map(map->handle, "urn:zeroacid:test:effect-blocks");
            fx->state_type = map->map(map->handle, LV2_ATOM__Int);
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
            case 5: fx->notify = buffer; break;
            case 6: fx->events_out = buffer; break;
        }
    } else if (port == 0) fx->left = buffer;
    else if (port == 1) fx->out_left = buffer;
}

static void render_effect(LV2_Handle handle, uint32_t size)
{
    Effect *fx = handle;
    atomic_fetch_add_explicit(&fx->blocks, 1, memory_order_relaxed);
    float scale = .5f;
    if (fx->events && fx->events->atom.size >= sizeof(LV2_Atom_Sequence_Body) + sizeof(LV2_Atom_Event) + sizeof(LV2_Atom_Object_Body)) {
        const LV2_Atom_Event *event = (const LV2_Atom_Event *)(&fx->events->body + 1);
        const LV2_Atom_Object *object = (const LV2_Atom_Object *)&event->body;
        if (object->body.otype == fx->position) scale = 2.f;
    }
    if (fx->stereo) {
        if (!fx->notify || fx->notify->size + sizeof(LV2_Atom) != 2100232 ||
            !fx->events_out || fx->events_out->size + sizeof(LV2_Atom) != 32768) scale = 0;
        if (fx->notify) fx->notify->size = 0;
        if (fx->events_out) fx->events_out->size = 0;
    }
    for (uint32_t i = 0; i < size; ++i) {
        fx->out_left[i] = scale * fx->left[i];
        if (fx->stereo) fx->out_right[i] = i == 0 ? NAN : -scale * fx->right[i];
    }
}

static LV2_State_Status save(LV2_Handle handle, LV2_State_Store_Function store, LV2_State_Handle state,
                             uint32_t flags, const LV2_Feature *const *features)
{
    (void)flags;
    (void)features;
    const Effect *fx = handle;
    simulate_slow_plugin();
    const int32_t blocks = atomic_load_explicit(&fx->blocks, memory_order_relaxed);
    return store(state, fx->state_key, &blocks, sizeof blocks, fx->state_type,
                 LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE);
}

static LV2_State_Status restore(LV2_Handle handle, LV2_State_Retrieve_Function retrieve, LV2_State_Handle state,
                                uint32_t flags, const LV2_Feature *const *features)
{
    (void)flags;
    (void)features;
    Effect *fx = handle;
    size_t size = 0;
    uint32_t type = 0;
    const void *value = retrieve(state, fx->state_key, &size, &type, NULL);
    if (value && size == sizeof(int32_t) && type == fx->state_type) {
        int32_t blocks;
        memcpy(&blocks, value, size);
        atomic_store_explicit(&fx->blocks, blocks, memory_order_relaxed);
    }
    return LV2_STATE_SUCCESS;
}

static const void *extension(const char *uri)
{
    static const LV2_State_Interface state = {save, restore};
    return !strcmp(uri, LV2_STATE__interface) ? &state : NULL;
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
    {"urn:zeroacid:test:stereo-effect", open_effect, connect, NULL, render_effect, NULL, free, extension},
    {"urn:zeroacid:test:instrument", open_effect, connect_instrument, NULL, render_instrument, NULL, free, NULL},
};

LV2_SYMBOL_EXPORT const LV2_Descriptor *lv2_descriptor(uint32_t index)
{
    return index < sizeof descriptors / sizeof descriptors[0] ? &descriptors[index] : NULL;
}
