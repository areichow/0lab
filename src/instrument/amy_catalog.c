// SPDX-License-Identifier: MIT
#include "../model/polyphonic/project.h"
#include <stddef.h>
#include "amy_catalog.h"

static const InstrumentPatch patches[] = {
    {31,"Synth Bass I"}, {18,"Xylophone"}, {4,"Moving Strings"},
    {14,"Juno Elect Piano I"}, {129,"DX7 Brass 2"}, {135,"DX7 Piano 1"},
};
static const unsigned patch_count = sizeof patches / sizeof *patches;

const InstrumentDescriptor *amy_descriptor(void)
{
    static const InstrumentDescriptor d = {
        ENGINE_AMY, "amy", "AMY", TRACK_MELODIC, patches, sizeof patches / sizeof *patches,
        NULL, 0, NULL, 0
    };
    return &d;
}

const InstrumentPatch *lab_patch(int id)
{
    for (unsigned i = 0; i < patch_count; ++i)
        if (patches[i].id == id) return &patches[i];
    return NULL;
}

/* Counts come from patch_oscs in the pinned ROM. */
int amy_patch_oscs(int id)
{
    static const int costs[] = {6, 6, 6, 6, 8, 8};
    const InstrumentPatch *patch = lab_patch(id);
    return patch ? costs[patch - patches] : 0;
}

int lab_default_patch(int track) { return patches[track].id; }

bool lab_patches_fit(const int ids[LAB_SYNTHS])
{
    unsigned used = 0;
    for (int t = 0; t < LAB_SYNTHS; ++t) {
        int cost = amy_patch_oscs(ids[t]);
        if (!cost) return false;
        used += cost * LAB_VOICES;
    }
    return used <= LAB_OSCS;
}
