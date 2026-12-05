// SPDX-License-Identifier: MIT
#include "../model/polyphonic/project.h"
#include <stddef.h>
#include "amy_catalog.h"

static const InstrumentPatch patches[] = {
    {31,"Synth Bass I"}, {18,"Xylophone"}, {4,"Moving Strings"},
    {14,"Juno Elect Piano I"}, {129,"DX7 Brass 2"}, {135,"DX7 Piano 1"},
};
static const unsigned patch_count = sizeof patches / sizeof *patches;

static const char *const waves[] = {"ROM blend", "Pulse", "Saw"};

static const InstrumentParameter parameters[] = {
    {"level", "Level", "%", 0, 100, 100, NULL, 0, true, AMY_PARAM_LEVEL},
    {"cutoff", "Cutoff offset", "st", 0, 96, 48, NULL, 0, true, AMY_PARAM_CUTOFF},
    {"resonance", "Resonance", "% ROM", 15, 125, 50, NULL, 0, true, AMY_PARAM_RESONANCE},
    {"attack", "Attack", "% ROM", 10, 125, 50, NULL, 0, true, AMY_PARAM_ATTACK},
    {"decay", "Decay", "% ROM", 10, 125, 50, NULL, 0, true, AMY_PARAM_DECAY},
    {"sustain", "Sustain trim", "%", 0, 100, 50, NULL, 0, true, AMY_PARAM_SUSTAIN},
    {"release", "Release", "% ROM", 10, 125, 50, NULL, 0, true, AMY_PARAM_RELEASE},
    {"wave", "Main waveform", "", 0, 2, 0, waves, 0, true, AMY_PARAM_WAVE},
    {"fm_feedback", "FM feedback", "%", 0, 50, 16, NULL, 0, true, AMY_PARAM_FM_FEEDBACK},
    {"fm_envelope", "Operator EG time", "% ROM", 10, 125, 50, NULL, 0, true, AMY_PARAM_FM_ENVELOPE},
};

int amy_parameter_default(int patch, int parameter)
{
    if (parameter == AMY_PARAM_FM_FEEDBACK && patch == 135) return 8;
    return parameters[parameter].initial;
}

bool amy_parameter_available(int patch, int parameter)
{
    return parameter == AMY_PARAM_LEVEL || (patch < 128 ?
        parameter >= AMY_PARAM_CUTOFF && parameter <= AMY_PARAM_WAVE :
        parameter >= AMY_PARAM_FM_FEEDBACK && parameter < AMY_PARAMS);
}

const char *amy_parameter_group(int parameter)
{
    if (parameter == AMY_PARAM_LEVEL) return "Output";
    if (parameter <= AMY_PARAM_RESONANCE) return "Filter";
    if (parameter <= AMY_PARAM_RELEASE) return "Envelope";
    if (parameter == AMY_PARAM_WAVE) return "Oscillator";
    return "FM";
}

const InstrumentDescriptor *amy_descriptor(void)
{
    static const InstrumentDescriptor d = {
        ENGINE_AMY, "amy", "AMY", TRACK_MELODIC, patches, sizeof patches / sizeof *patches,
        parameters, AMY_PARAMS, NULL, 0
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
