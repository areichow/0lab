// SPDX-License-Identifier: MIT
#include "catalog.h"
#include "amy_catalog.h"
#include <stddef.h>
#include <string.h>

#include "drum_catalog.inc"
#include "pcm_catalog.inc"

#define COUNT(table) (sizeof(table) / sizeof(*(table)))
static const InstrumentPatch external_patches[] = {{0, "External MIDI"}};
static const InstrumentParameter external_controls[] = {
    {"cc1", "MIDI CC 1", "", 0, 127, 0, NULL, 0, true, 0},
    {"cc2", "MIDI CC 2", "", 0, 127, 0, NULL, 0, true, 1},
    {"cc3", "MIDI CC 3", "", 0, 127, 0, NULL, 0, true, 2},
    {"cc4", "MIDI CC 4", "", 0, 127, 0, NULL, 0, true, 3},
};
static const InstrumentPatch factory[] = {{0, "Factory kit"}};
#define KIT(engine, key, name, controls, voices) \
    {engine, key, name, TRACK_DRUM, factory, COUNT(factory), controls, COUNT(controls), voices, COUNT(voices)}

const InstrumentDescriptor *instrument_descriptor(EngineId id)
{
    static const InstrumentDescriptor drums[] = {
        KIT(ENGINE_6W6, "6w6", "6W6", controls_6w6, voices_6w6),
        KIT(ENGINE_8W8, "8w8", "8W8", controls_8w8, voices_8w8),
        KIT(ENGINE_9W9, "9w9", "9W9", controls_9w9, voices_9w9),
        KIT(ENGINE_PCM, "pcm", "Sample Drums", controls_pcm, voices_pcm),
    };
    static const InstrumentDescriptor external = {
        ENGINE_MIDI, "midi", "MIDI", TRACK_MELODIC, external_patches, COUNT(external_patches),
        external_controls, COUNT(external_controls), NULL, 0
    };
    if (id == ENGINE_MIDI) return &external;
    if (id == ENGINE_AMY) return amy_descriptor();
    if (id == ENGINE_PCM) return &drums[3];
    return id >= ENGINE_6W6 && id <= ENGINE_9W9 ? &drums[id - ENGINE_6W6] : NULL;
}

const InstrumentDescriptor *instrument_by_id(const char *id)
{
    for (int i = ENGINE_AMY; i <= ENGINE_PCM; ++i) {
        const InstrumentDescriptor *d = instrument_descriptor(i);
        if (!strcmp(d->id, id)) return d;
    }
    return NULL;
}

int instrument_parameter(const InstrumentDescriptor *d, const char *id, int voice)
{
    for (unsigned i = 0; i < d->parameter_count; ++i)
        if (d->parameters[i].voice == voice && !strcmp(d->parameters[i].id, id)) return i;
    return -1;
}

int instrument_voice(const InstrumentDescriptor *d, int note)
{
    for (unsigned i = 0; i < d->voice_count; ++i)
        if (d->voices[i].note == note) return i;
    return -1;
}

int drum_lane(int note)
{
    for (int i = 0; i < DRUM_LANES; ++i)
        if (lane_notes[i] == note) return i;
    return -1;
}

int drum_note(int lane)
{
    return lane >= 0 && lane < DRUM_LANES ? lane_notes[lane] : -1;
}

_Static_assert(COUNT(controls_pcm) == DRUM_CONTROLS, "inconsistent Sample Drums controls");
_Static_assert(COUNT(lane_notes) == DRUM_LANES, "inconsistent drum lane catalog");
_Static_assert(COUNT(controls_6w6) <= DRUM_CONTROLS && COUNT(controls_8w8) <= DRUM_CONTROLS &&
               COUNT(controls_9w9) <= DRUM_CONTROLS, "insufficient parameter storage");
