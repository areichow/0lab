static const char *const filters[] = {"Off", "LP", "HP", "BP", "Notch"};
static const char *const triggers[] = {"ONE-SHOT", "GATED"};
static const char *const modes[] = {"REPITCH", "STRETCH"};
static const char *const lfo_destinations[] = {"Off", "Pitch", "Level", "Pan", "Cutoff", "Resonance"};
static const char *const lfo_waves[] = {"Sine", "Triangle", "Saw up", "Saw down", "Square", "S&H"};
static const InstrumentVoice voices_pcm[] = {
    {36, "Pad 01", 0},
    {38, "Pad 02", 1},
    {42, "Pad 03", 2},
    {46, "Pad 04", 3},
    {45, "Pad 05", 4},
    {47, "Pad 06", 5},
    {50, "Pad 07", 6},
    {37, "Pad 08", 7},
    {39, "Pad 09", 8},
    {49, "Pad 10", 9},
    {51, "Pad 11", 10},
    {64, "Pad 12", 11},
    {63, "Pad 13", 12},
    {62, "Pad 14", 13},
    {75, "Pad 15", 14},
    {70, "Pad 16", 15},
};
#define PCM_PAD(note) \
    {"wav", "WAV", "", 0, 0, 0, NULL, note, false, 0}, \
    {"pan", "Pan", "%", 0, 100, 50, NULL, note, true, 1}, \
    {"start", "Start", "", 0, 0, 0, NULL, note, false, 2}, \
    {"coarse", "Coarse", "st", 0, 48, 24, NULL, note, true, 3}, \
    {"end", "End", "", 0, 0, 0, NULL, note, false, 4}, \
    {"fine", "Fine", "ct", 0, 200, 100, NULL, note, true, 5}, \
    {"level", "Level", "%", 0, 200, 100, NULL, note, true, 6}, \
    {"hold", "Hold", "ms", 0, 200, 200, NULL, note, true, 7}, \
    {"attack", "Attack", "ms", 0, 200, 0, NULL, note, true, 8}, \
    {"fattack", "F.Attack", "ms", 0, 200, 0, NULL, note, true, 9}, \
    {"decay", "Decay", "ms", 0, 200, 0, NULL, note, true, 10}, \
    {"fdecay", "F.Decay", "ms", 0, 200, 0, NULL, note, true, 11}, \
    {"sustain", "Sustain", "%", 0, 100, 100, NULL, note, true, 12}, \
    {"fsustain", "F.Sust", "%", 0, 100, 100, NULL, note, true, 13}, \
    {"release", "Release", "ms", 0, 200, 5, NULL, note, true, 14}, \
    {"frelease", "F.Rel", "ms", 0, 200, 5, NULL, note, true, 15}, \
    {"filter", "Filter", "", 0, 4, 0, filters, note, true, 16}, \
    {"fhold", "F.Hold", "ms", 0, 200, 200, NULL, note, true, 17}, \
    {"cutoff", "Cutoff", "Hz", 0, 200, 150, NULL, note, true, 18}, \
    {"drive", "Drive", "%", 0, 100, 0, NULL, note, true, 19}, \
    {"res", "Resonance", "%", 0, 100, 0, NULL, note, true, 20}, \
    {"crush", "Crush", "bit", 0, 15, 0, NULL, note, true, 21}, \
    {"amount", "Env", "%", 0, 200, 100, NULL, note, true, 22}, \
    {"mix", "FX.Mix", "%", 0, 100, 100, NULL, note, true, 23}, \
    {"trigger", "Trigger", "", 0, 1, 0, triggers, note, false, 24}, \
    {"mode", "Mode", "", 0, 1, 0, modes, note, false, 25}, \
    {"duration", "Duration", "%", 0, 150, 50, NULL, note, false, 26},

// Interleave the two columns so each row edits the same field.
#define PCM_LFO_PAIR(note, id, name, unit, lo, hi, init, labels, field) \
    {"lfo1_" id, "LFO1 " name, unit, lo, hi, init, labels, note, true, 2 * field}, \
    {"lfo2_" id, "LFO2 " name, unit, lo, hi, init, labels, note, true, 2 * field + 1},
#define PCM_LFOS(note) \
    PCM_LFO_PAIR(note, "dest", "Dest", "", 0, 5, 0, lfo_destinations, 0) \
    PCM_LFO_PAIR(note, "wave", "Wave", "", 0, 5, 0, lfo_waves, 1) \
    PCM_LFO_PAIR(note, "depth", "Depth", "%", 0, 100, 25, NULL, 2) \
    PCM_LFO_PAIR(note, "freq", "Freq", "Hz", 1, 200, 50, NULL, 3)

static const InstrumentParameter controls_pcm[] = {
    PCM_PAD(36)
    PCM_PAD(38)
    PCM_PAD(42)
    PCM_PAD(46)
    PCM_PAD(45)
    PCM_PAD(47)
    PCM_PAD(50)
    PCM_PAD(37)
    PCM_PAD(39)
    PCM_PAD(49)
    PCM_PAD(51)
    PCM_PAD(64)
    PCM_PAD(63)
    PCM_PAD(62)
    PCM_PAD(75)
    PCM_PAD(70)
    {"mix_level", "Track level", "%", 0, 100, 80, NULL, 0, true, MIX_NATIVE_LEVEL},
    {"pan", "Pan", "", 0, 100, 50, NULL, 0, true, MIX_NATIVE_PAN},
    PCM_LFOS(36)
    PCM_LFOS(38)
    PCM_LFOS(42)
    PCM_LFOS(46)
    PCM_LFOS(45)
    PCM_LFOS(47)
    PCM_LFOS(50)
    PCM_LFOS(37)
    PCM_LFOS(39)
    PCM_LFOS(49)
    PCM_LFOS(51)
    PCM_LFOS(64)
    PCM_LFOS(63)
    PCM_LFOS(62)
    PCM_LFOS(75)
    PCM_LFOS(70)
};
#undef PCM_LFO_PAIR
#undef PCM_LFOS
#undef PCM_PAD
