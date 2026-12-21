// SPDX-License-Identifier: MIT
#include "../model/polyphonic/project.h"
#include <stddef.h>
#include "amy_catalog.h"

static const InstrumentPatch patches[AMY_PATCH_COUNT] = {
    {0, "A11 Brass Set 1"}, {1, "A12 Brass Swell"}, {2, "A13 Trumpet"},
    {3, "A14 Flutes"}, {4, "A15 Moving Strings"}, {5, "A16 Brass & Strings"},
    {6, "A17 Choir"}, {7, "A18 Piano I"}, {8, "A21 Organ I"},
    {9, "A22 Organ II"}, {10, "A23 Combo Organ"}, {11, "A24 Calliope"},
    {12, "A25 Donald Pluck"}, {13, "A26 Celeste* (1 oct.up)"}, {14, "A27 Elect. Piano I"},
    {15, "A28 Elect. Piano II"}, {16, "A31 Clock Chimes* (1 oct. up)"}, {17, "A32 Steel Drums"},
    {18, "A33 Xylophone"}, {19, "A34 Brass III"}, {20, "A35 Fanfare"},
    {21, "A36 String III"}, {22, "A37 Pizzicato"}, {23, "A38 High Strings"},
    {24, "A41 Bass clarinet"}, {25, "A42 English Horn"}, {26, "A43 Brass Ensemble"},
    {27, "A44 Guitar"}, {28, "A45 Koto"}, {29, "A46 Dark Pluck"},
    {30, "A47 Funky I"}, {31, "A48 Synth Bass I (unison)"}, {32, "A51 Lead I"},
    {33, "A52 Lead II"}, {34, "A53 Lead III"}, {35, "A54 Funky II"},
    {36, "A55 Synth Bass II"}, {37, "A56 Funky III"}, {38, "A57 Thud Wah"},
    {39, "A58 Going Up"}, {40, "A61 Piano II"}, {41, "A62 Clav"},
    {42, "A63 Frontier Organ"}, {43, "A64 Snare Drum (unison)"}, {44, "A65 Tom Toms (unison)"},
    {45, "A66 Timpani (unison)"}, {46, "A67 Shaker"}, {47, "A68 Synth Pad"},
    {48, "A71 Sweep I"}, {49, "A72 Pluck Sweep"}, {50, "A73 Repeater"},
    {51, "A74 Sweep II"}, {52, "A75 Pluck Bell"}, {53, "A76 Dark Synth Piano"},
    {54, "A77 Sustainer"}, {55, "A78 Wah Release"}, {56, "A81 Gong (play low chords)"},
    {57, "A82 Resonance Funk"}, {58, "A83 Drum Booms* (1 oct. down)"}, {59, "A84 Dust Storm"},
    {60, "A85 Rocket Men"}, {61, "A86 Hand Claps"}, {62, "A87 FX Sweep"},
    {63, "A88 Caverns"}, {64, "B11 Strings"}, {65, "B12 Violin"},
    {66, "B13 Chorus Vibes"}, {67, "B14 Organ 1"}, {68, "B15 Harpsichord 1"},
    {69, "B16 Recorder"}, {70, "B17 Perc. Pluck"}, {71, "B18 Noise Sweep"},
    {72, "B21 Space Chimes"}, {73, "B22 Nylon Guitar"}, {74, "B23 Orchestral Pad"},
    {75, "B24 Bright Pluck"}, {76, "B25 Organ Bell"}, {77, "B26 Accordion"},
    {78, "B27 FX Rise 1"}, {79, "B28 FX Rise 2"}, {80, "B31 Brass"},
    {81, "B32 Helicopter"}, {82, "B33 Lute"}, {83, "B34 Chorus Funk"},
    {84, "B35 Tomita"}, {85, "B36 FX Sweep 1"}, {86, "B37 Sharp Reed"},
    {87, "B38 Bass Pluck"}, {88, "B41 Resonant Rise"}, {89, "B42 Harpsichord 2"},
    {90, "B43 Dark Ensemble"}, {91, "B44 Contact Wah"}, {92, "B45 Noise Sweep 2"},
    {93, "B46 Glassy Wah"}, {94, "B47 Phase Ensemble"}, {95, "B48 Chorused Bell"},
    {96, "B51 Clav"}, {97, "B52 Organ 2"}, {98, "B53 Bassoon"},
    {99, "B54 Auto Release Noise Sweep"}, {100, "B55 Brass Ensemble"}, {101, "B56 Ethereal"},
    {102, "B57 Chorus Bell 2"}, {103, "B58 Blizzard"}, {104, "B61 E. Piano with Tremolo"},
    {105, "B62 Clarinet"}, {106, "B63 Thunder"}, {107, "B64 Reedy Organ"},
    {108, "B65 Flute / Horn"}, {109, "B66 Toy Rhodes"}, {110, "B67 Surf's Up"},
    {111, "B68 OW Bass"}, {112, "B71 Piccolo"}, {113, "B72 Melodic Taps"},
    {114, "B73 Meow Brass"}, {115, "B74 Violin (high)"}, {116, "B75 High Bells"},
    {117, "B76 Rolling Wah"}, {118, "B77 Ping Bell"}, {119, "B78 Brassy Organ"},
    {120, "B81 Low Dark Strings"}, {121, "B82 Piccolo Trumpet"}, {122, "B83 Cello"},
    {123, "B84 High Strings"}, {124, "B85 Rocket Men"}, {125, "B86 Forbidden Planet"},
    {126, "B87 Froggy"}, {127, "B88 Owgan"}, {128, "DX7 BRASS 1"},
    {129, "DX7 BRASS 2"}, {130, "DX7 BRASS 3"}, {131, "DX7 STRINGS 1"},
    {132, "DX7 STRINGS 2"}, {133, "DX7 STRINGS 3"}, {134, "DX7 ORCHESTRA"},
    {135, "DX7 PIANO 1"}, {136, "DX7 PIANO 2"}, {137, "DX7 PIANO 3"},
    {138, "DX7 E.PIANO 1"}, {139, "DX7 GUITAR 1"}, {140, "DX7 GUITAR 2"},
    {141, "DX7 SYN-LEAD 1"}, {142, "DX7 BASS 1"}, {143, "DX7 BASS 2"},
    {144, "DX7 E.ORGAN 1"}, {145, "DX7 PIPES 1"}, {146, "DX7 HARPSICH 1"},
    {147, "DX7 CLAV 1"}, {148, "DX7 VIBE 1"}, {149, "DX7 MARIMBA"},
    {150, "DX7 KOTO"}, {151, "DX7 FLUTE 1"}, {152, "DX7 ORCH-CHIME"},
    {153, "DX7 TUB BELLS"}, {154, "DX7 STEEL DRUM"}, {155, "DX7 TIMPANI"},
    {156, "DX7 REFS WHISL"}, {157, "DX7 VOICE 1"}, {158, "DX7 TRAIN"},
    {159, "DX7 TAKE OFF"}, {160, "DX7 PIANO 4"}, {161, "DX7 PIANO 5"},
    {162, "DX7 E.PIANO 2"}, {163, "DX7 E.PIANO 3"}, {164, "DX7 E.PIANO 4"},
    {165, "DX7 PIANO 5THS"}, {166, "DX7 CELESTE"}, {167, "DX7 TOY PIANO"},
    {168, "DX7 HARPSICH 2"}, {169, "DX7 HARPSICH 3"}, {170, "DX7 CLAV 2"},
    {171, "DX7 CLAV 3"}, {172, "DX7 E.ORGAN 2"}, {173, "DX7 E.ORGAN 3"},
    {174, "DX7 E.ORGAN 4"}, {175, "DX7 E.ORGAN 5"}, {176, "DX7 PIPES 2"},
    {177, "DX7 PIPES 3"}, {178, "DX7 PIPES 4"}, {179, "DX7 CALIOPE"},
    {180, "DX7 ACCORDION"}, {181, "DX7 SITAR"}, {182, "DX7 GUITAR 3"},
    {183, "DX7 GUITAR 4"}, {184, "DX7 GUITAR 5"}, {185, "DX7 GUITAR 6"},
    {186, "DX7 LUTE"}, {187, "DX7 BANJO"}, {188, "DX7 HARP 1"},
    {189, "DX7 HARP 2"}, {190, "DX7 BASS 3"}, {191, "DX7 BASS 4"},
    {192, "DX7 PICCOLO"}, {193, "DX7 FLUTE 2"}, {194, "DX7 OBOE"},
    {195, "DX7 CLARINET"}, {196, "DX7 SAX BC"}, {197, "DX7 BASSOON"},
    {198, "DX7 STRINGS 4"}, {199, "DX7 STRINGS 5"}, {200, "DX7 STRINGS 6"},
    {201, "DX7 STRINGS 7"}, {202, "DX7 STRINGS 8"}, {203, "DX7 BRASS 4"},
    {204, "DX7 BRASS 5"}, {205, "DX7 BRASS 6 BC"}, {206, "DX7 BRASS 7"},
    {207, "DX7 BRASS 8"}, {208, "DX7 RECORDER"}, {209, "DX7 HARMONICA1"},
    {210, "DX7 HRMNCA2 BC"}, {211, "DX7 VOICE 2"}, {212, "DX7 VOICE 3"},
    {213, "DX7 GLOKENSPL"}, {214, "DX7 VIBE 2"}, {215, "DX7 XYLOPHONE"},
    {216, "DX7 CHIMES"}, {217, "DX7 GONG 1"}, {218, "DX7 GONG 2"},
    {219, "DX7 BELLS"}, {220, "DX7 COW BELL"}, {221, "DX7 BLOCK"},
    {222, "DX7 FLEXATONE"}, {223, "DX7 LOG DRUM"}, {224, "DX7 SYN-LEAD 2"},
    {225, "DX7 SYN-LEAD 3"}, {226, "DX7 SYN-LEAD 4"}, {227, "DX7 SYN-LEAD 5"},
    {228, "DX7 SYN-CLAV 1"}, {229, "DX7 SYN-CLAV 2"}, {230, "DX7 SYN-CLAV 3"},
    {231, "DX7 SYN-PIANO"}, {232, "DX7 SYNBRASS 1"}, {233, "DX7 SYNBRASS 2"},
    {234, "DX7 SYNORGAN 1"}, {235, "DX7 SYNORGAN 2"}, {236, "DX7 SYN-VOX"},
    {237, "DX7 SYN-ORCH"}, {238, "DX7 SYN-BASS 1"}, {239, "DX7 SYN-BASS 2"},
    {240, "DX7 HARP-FLUTE"}, {241, "DX7 BELL-FLUTE"}, {242, "DX7 E.P-BRS BC"},
    {243, "DX7 T.BL-EXPA"}, {244, "DX7 CHIME-STRG"}, {245, "DX7 B.DRM-SNAR"},
    {246, "DX7 SHIMMER"}, {247, "DX7 EVOLUTION"}, {248, "DX7 WATER GDN"},
    {249, "DX7 WASP STING"}, {250, "DX7 LASER GUN"}, {251, "DX7 DESCENT"},
    {252, "DX7 OCTAVE WAR"}, {253, "DX7 GRAND PRIX"}, {254, "DX7 ST.HELENS"},
    {255, "DX7 EXPLOSION"}, {256, "DPWE Piano"}, {257, "AMYBoard Default"},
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

static const AmyPanel amyboard_panels[] = {
    {"DCO", 1, {NULL}, {{CARD(AMY_PARAM_WAVE), CARD(AMY_JUNO_RANGE), CARD(AMY_JUNO_PULSE), CARD(AMY_JUNO_SAW),
        CARD(AMY_JUNO_WIDTH), CARD(AMY_JUNO_PWM)}}},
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

static const AmyPanel piano_panels[] = {
    {"Output", 1, {NULL}, {{CARD(AMY_PARAM_LEVEL), CARD(AMY_PARAM_PAN)}}},
};

AmyFamily amy_patch_family(int patch)
{
    if (patch >= 128 && patch < 256) return AMY_FAMILY_DX7;
    if (patch == 256) return AMY_FAMILY_PIANO;
    if (patch == 257) return AMY_FAMILY_AMYBOARD;
    return AMY_FAMILY_JUNO;
}

const AmyPanel *amy_panels(int patch, unsigned *count)
{
    switch (amy_patch_family(patch)) {
    case AMY_FAMILY_DX7:
        *count = sizeof dx_panels / sizeof *dx_panels;
        return dx_panels;
    case AMY_FAMILY_PIANO:
        *count = sizeof piano_panels / sizeof *piano_panels;
        return piano_panels;
    case AMY_FAMILY_AMYBOARD:
        *count = sizeof amyboard_panels / sizeof *amyboard_panels;
        return amyboard_panels;
    case AMY_FAMILY_JUNO:
    default:
        *count = sizeof juno_panels / sizeof *juno_panels;
        return juno_panels;
    }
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
    switch (amy_patch_family(patch)) {
    case AMY_FAMILY_JUNO:
        return (parameter >= AMY_PARAM_CUTOFF && parameter <= AMY_PARAM_WAVE) ||
            (parameter >= AMY_JUNO_RANGE && parameter < AMY_DX_ALGORITHM);
    case AMY_FAMILY_AMYBOARD:
        return ((parameter >= AMY_PARAM_CUTOFF && parameter <= AMY_PARAM_WAVE) ||
            (parameter >= AMY_JUNO_RANGE && parameter < AMY_DX_ALGORITHM)) &&
            parameter != AMY_JUNO_SUB && parameter != AMY_JUNO_NOISE;
    case AMY_FAMILY_DX7:
        return (parameter >= AMY_PARAM_FM_FEEDBACK && parameter <= AMY_PARAM_FM_ENVELOPE) ||
            (parameter >= AMY_DX_ALGORITHM && parameter < AMY_PARAMS);
    case AMY_FAMILY_PIANO:
    default:
        return false;
    }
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
    return id >= 0 && (unsigned)id < patch_count ? &patches[id] : NULL;
}

/* Counts come from patch_oscs in the pinned AMY ROM. */
int amy_patch_oscs(int id)
{
    if (id >= 0 && id < 128) return 6;
    if (id >= 128 && id < 256) return 8;
    if (id == 256) return 25;
    if (id == 257) return 4;
    return 0;
}

int lab_default_patch(int track)
{
    static const int defaults[] = {31, 18, 4, 14, 129, 135};
    return defaults[track >= 0 && track < (int)(sizeof defaults / sizeof *defaults) ? track : 0];
}
