// SPDX-License-Identifier: MIT
#include "../model/polyphonic/project.h"
#include <stddef.h>
#include "amy_catalog.h"

const LabPatch lab_patches[] = {
    {31,"Synth Bass I"}, {18,"Xylophone"}, {4,"Moving Strings"},
    {14,"Juno Elect Piano I"}, {129,"DX7 Brass 2"}, {135,"DX7 Piano 1"},
};
const unsigned lab_patch_count = sizeof lab_patches / sizeof *lab_patches;

const LabPatch *lab_patch(int id)
{
    for (unsigned i = 0; i < lab_patch_count; ++i)
        if (lab_patches[i].id == id) return &lab_patches[i];
    return NULL;
}

/* Counts come from patch_oscs in the pinned ROM. */
int amy_patch_oscs(int id)
{
    static const int costs[] = {6, 6, 6, 6, 8, 8};
    const LabPatch *patch = lab_patch(id);
    return patch ? costs[patch - lab_patches] : 0;
}

int lab_default_patch(int track) { return lab_patches[track].id; }

bool lab_patches_fit(const int patches[LAB_TRACKS])
{
    unsigned used = 0;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        int cost = amy_patch_oscs(patches[t]);
        if (!cost) return false;
        used += cost * LAB_VOICES;
    }
    return used <= LAB_OSCS;
}
