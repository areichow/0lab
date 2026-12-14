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

static const char *const ranges[] = {"16'", "8'", "4'"};
static const char *const hpfs[] = {"Bass Boost", "Flat", "Low Cut", "Strong Cut"};
static const char *const amp_modes[] = {"ENV", "Gate"};
static const char *const freq_modes[] = {"Ratio", "Fixed"};
static const char *const curves[] = {"-LIN", "-EXP", "+EXP", "+LIN"};
static const char *const shapes[] = {"Sine", "Triangle", "Saw Up", "Saw Down", "Pulse", "S&H"};

#define PARAM(id, label, unit, lo, hi, initial, choices, automatable) \
    {id, label, unit, lo, hi, initial, choices, 0, automatable, 0}
#define NUM(id, label, unit, lo, hi, initial) PARAM(id, label, unit, lo, hi, initial, NULL, true)
#define ENUM(id, label, choices, initial, automatable) \
    PARAM(id, label, "", 0, sizeof choices / sizeof *choices - 1, initial, choices, automatable)
#define TIME(id, label) NUM(id, label, "ms", 0, 60000, 0)
#define OP_LEVEL(id, label) NUM(id, label, "", 0, 99, 99)
#define PITCH(id, label) NUM(id, label, "st", -480, 480, 0)
#define DX_OPERATOR(op) \
    ENUM(op "_mode", "Freq Mode", freq_modes, 0, false), \
    NUM(op "_ratio", "Ratio", "x", 250, 64000, 1000), \
    NUM(op "_hz", "Fixed Hz", "Hz", 10, 200000, 4400), \
    OP_LEVEL(op "_level", "Op Level"), \
    NUM(op "_amp_lfo", "Amp LFO", "%", 0, 100, 0), \
    NUM(op "_vel", "Vel Sens", "", 0, 7, 0), \
    NUM(op "_rate", "Rate Scale", "", 0, 7, 0), \
    TIME(op "_t1", "T1"), OP_LEVEL(op "_l1", "L1"), \
    TIME(op "_t2", "T2"), OP_LEVEL(op "_l2", "L2"), \
    TIME(op "_t3", "T3"), OP_LEVEL(op "_l3", "L3"), \
    TIME(op "_t4", "T4"), OP_LEVEL(op "_l4", "L4"), \
    OP_LEVEL(op "_l0", "L0"), \
    NUM(op "_breakpoint", "Breakpoint", "", 0, 99, 39), \
    NUM(op "_left_depth", "Left Depth", "", 0, 99, 0), \
    NUM(op "_right_depth", "Right Depth", "", 0, 99, 0), \
    ENUM(op "_left_curve", "Left Curve", curves, 0, true), \
    ENUM(op "_right_curve", "Right Curve", curves, 0, true)

static const InstrumentParameter parameters[] = {
    {"level", "Level", "%", 0, 100, 100, NULL, 0, true, MIX_NATIVE_LEVEL},
    {"cutoff", "Cutoff offset", "st", 0, 96, 48, NULL, 0, true, AMY_PARAM_CUTOFF},
    {"resonance", "Resonance", "% ROM", 15, 125, 50, NULL, 0, true, AMY_PARAM_RESONANCE},
    {"attack", "Attack", "% ROM", 10, 125, 50, NULL, 0, true, AMY_PARAM_ATTACK},
    {"decay", "Decay", "% ROM", 10, 125, 50, NULL, 0, true, AMY_PARAM_DECAY},
    {"sustain", "Sustain", "%", 0, 100, 50, NULL, 0, true, AMY_PARAM_SUSTAIN},
    {"release", "Release", "% ROM", 10, 125, 50, NULL, 0, true, AMY_PARAM_RELEASE},
    {"wave", "Wave", "", 0, 2, 0, waves, 0, true, AMY_PARAM_WAVE},
    {"fm_feedback", "Feedback", "%", 0, 50, 16, NULL, 0, true, AMY_PARAM_FM_FEEDBACK},
    {"fm_envelope", "Op EG Time", "% ROM", 10, 125, 50, NULL, 0, true, AMY_PARAM_FM_ENVELOPE},
    {"pan", "Pan", "", 0, 100, 50, NULL, 0, true, MIX_NATIVE_PAN},

    ENUM("juno_range", "Range", ranges, 1, true),
    NUM("juno_pulse", "Pulse", "%", 0, 100, 100),
    NUM("juno_saw", "Saw", "%", 0, 100, 100),
    NUM("juno_sub", "Sub", "%", 0, 100, 0),
    NUM("juno_noise", "Noise", "%", 0, 100, 0),
    NUM("juno_width", "Pulse Width", "%", 5, 95, 50),
    NUM("juno_pwm", "PWM Depth", "%", 0, 50, 0),
    NUM("juno_key_follow", "Key Follow", "%", 0, 100, 100),
    NUM("juno_filter_env", "Env Depth", "oct", -120, 120, 0),
    NUM("juno_filter_lfo", "LFO Depth", "oct", 0, 20, 0),
    ENUM("juno_hpf", "HPF", hpfs, 1, true),
    NUM("juno_rate", "Rate", "Hz", 5, 2000, 500),
    NUM("juno_delay", "Delay", "ms", 0, 5000, 0),
    NUM("juno_pitch_lfo", "DCO Depth", "st", 0, 120, 0),
    ENUM("juno_amp_mode", "Amp Mode", amp_modes, 0, false),
    NUM("juno_gain", "Voice Gain", "%", 0, 100, 100),

    NUM("dx_algorithm", "Algorithm", "", 1, 32, 1),
    DX_OPERATOR("op1"), DX_OPERATOR("op2"), DX_OPERATOR("op3"),
    DX_OPERATOR("op4"), DX_OPERATOR("op5"), DX_OPERATOR("op6"),
    TIME("dx_t1", "T1"), PITCH("dx_l1", "L1"),
    TIME("dx_t2", "T2"), PITCH("dx_l2", "L2"),
    TIME("dx_t3", "T3"), PITCH("dx_l3", "L3"),
    TIME("dx_t4", "T4"), PITCH("dx_l4", "L4"), PITCH("dx_l0", "L0"),
    ENUM("dx_shape", "Shape", shapes, 0, true),
    NUM("dx_rate", "Rate", "Hz", 5, 5000, 500),
    NUM("dx_delay", "Delay", "ms", 0, 5000, 0),
    NUM("dx_pitch_lfo", "Pitch Depth", "st", 0, 120, 0),
};

_Static_assert(sizeof parameters / sizeof *parameters == AMY_PARAMS, "AMY descriptor addresses");

#define CARD(p) ((p) + 1)
#define OP(op, f) CARD(AMY_DX_OP1 + ((op) - 1) * AMY_OP_PARAMS + AMY_OP_##f)
#define OP_PANEL(op) {"OP" #op, 3, {"Tone", "EG", "Scaling"}, { \
    {OP(op, MODE), OP(op, RATIO), OP(op, FIXED), OP(op, LEVEL), OP(op, AMP_LFO), OP(op, VEL), OP(op, RATE)}, \
    {OP(op, T1), OP(op, L1), OP(op, T2), OP(op, L2), OP(op, T3), OP(op, L3), OP(op, T4), OP(op, L4)}, \
    {OP(op, L0), OP(op, BREAKPOINT), OP(op, LEFT_DEPTH), OP(op, RIGHT_DEPTH), OP(op, LEFT_CURVE), OP(op, RIGHT_CURVE)} }}

static const AmyPanel juno_panels[] = {
    {"DCO", 1, {NULL}, {{CARD(AMY_PARAM_WAVE), CARD(AMY_JUNO_RANGE), CARD(AMY_JUNO_PULSE), CARD(AMY_JUNO_SAW),
        CARD(AMY_JUNO_SUB), CARD(AMY_JUNO_NOISE), CARD(AMY_JUNO_WIDTH), CARD(AMY_JUNO_PWM)}}},
    {"VCF", 1, {NULL}, {{CARD(AMY_PARAM_CUTOFF), CARD(AMY_PARAM_RESONANCE), CARD(AMY_JUNO_KEY_FOLLOW),
        CARD(AMY_JUNO_FILTER_ENV), CARD(AMY_JUNO_FILTER_LFO), CARD(AMY_JUNO_HPF)}}},
    {"ENV", 1, {NULL}, {{CARD(AMY_PARAM_ATTACK), CARD(AMY_PARAM_DECAY), CARD(AMY_PARAM_SUSTAIN), CARD(AMY_PARAM_RELEASE)}}},
    {"LFO", 1, {NULL}, {{CARD(AMY_JUNO_RATE), CARD(AMY_JUNO_DELAY), CARD(AMY_JUNO_PITCH_LFO)}}},
    {"VCA/Output", 1, {NULL}, {{CARD(AMY_JUNO_AMP_MODE), CARD(AMY_JUNO_GAIN), CARD(AMY_PARAM_LEVEL), CARD(AMY_PARAM_PAN)}}},
};

static const AmyPanel dx_panels[] = {
    {"Algorithm", 1, {NULL}, {{CARD(AMY_DX_ALGORITHM), CARD(AMY_PARAM_FM_FEEDBACK), CARD(AMY_PARAM_FM_ENVELOPE)}}},
    OP_PANEL(1), OP_PANEL(2), OP_PANEL(3), OP_PANEL(4), OP_PANEL(5), OP_PANEL(6),
    {"Pitch EG", 2, {"Segments", "Initial"}, {
        {CARD(AMY_DX_PITCH_EG), CARD(AMY_DX_PITCH_EG + 1), CARD(AMY_DX_PITCH_EG + 2), CARD(AMY_DX_PITCH_EG + 3),
         CARD(AMY_DX_PITCH_EG + 4), CARD(AMY_DX_PITCH_EG + 5), CARD(AMY_DX_PITCH_EG + 6), CARD(AMY_DX_PITCH_EG + 7)},
        {CARD(AMY_DX_PITCH_EG + 8)}}},
    {"LFO", 1, {NULL}, {{CARD(AMY_DX_SHAPE), CARD(AMY_DX_RATE), CARD(AMY_DX_DELAY), CARD(AMY_DX_PITCH_LFO)}}},
    {"Output", 1, {NULL}, {{CARD(AMY_PARAM_LEVEL), CARD(AMY_PARAM_PAN)}}},
};

const AmyPanel *amy_panels(int patch, unsigned *count)
{
    *count = patch < 128 ? sizeof juno_panels / sizeof *juno_panels : sizeof dx_panels / sizeof *dx_panels;
    return patch < 128 ? juno_panels : dx_panels;
}

int amy_parameter_precision(int parameter)
{
    if (parameter == AMY_JUNO_RATE || parameter == AMY_DX_RATE) return 100;
    if (parameter >= AMY_DX_OP1 && parameter < AMY_DX_PITCH_EG) {
        const int field = (parameter - AMY_DX_OP1) % AMY_OP_PARAMS;
        if (field == AMY_OP_RATIO) return 1000;
        if (field == AMY_OP_FIXED) return 10;
    }
    if (parameter == AMY_JUNO_FILTER_ENV || parameter == AMY_JUNO_FILTER_LFO ||
        parameter == AMY_JUNO_PITCH_LFO || parameter == AMY_DX_PITCH_LFO ||
        (parameter >= AMY_DX_PITCH_EG && parameter < AMY_DX_SHAPE &&
            ((parameter - AMY_DX_PITCH_EG) % 2 || parameter == AMY_DX_SHAPE - 1))) return 10;
    return 1;
}

int amy_parameter_default(int patch, int parameter)
{
    if (parameter == AMY_PARAM_FM_FEEDBACK && patch == 135) return 8;
    return parameters[parameter].initial;
}

bool amy_parameter_available(int patch, int parameter)
{
    if (parameter == AMY_PARAM_LEVEL || parameter == AMY_PARAM_PAN) return true;
    if (patch < 128) return (parameter >= AMY_PARAM_CUTOFF && parameter <= AMY_PARAM_WAVE) ||
        (parameter >= AMY_JUNO_RANGE && parameter < AMY_DX_ALGORITHM);
    return (parameter >= AMY_PARAM_FM_FEEDBACK && parameter <= AMY_PARAM_FM_ENVELOPE) ||
        (parameter >= AMY_DX_ALGORITHM && parameter < AMY_PARAMS);
}

const char *amy_parameter_group(int parameter)
{
    if (parameter == AMY_PARAM_LEVEL || parameter == AMY_PARAM_PAN) return "Output";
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
