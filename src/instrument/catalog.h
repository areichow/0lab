// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef enum { TRACK_MELODIC = 1, TRACK_DRUM } TrackKind;
typedef enum { ENGINE_AMY = 1, ENGINE_6W6, ENGINE_8W8, ENGINE_9W9, ENGINE_MIDI, ENGINE_PCM } EngineId;
enum { MIX_NATIVE_LEVEL = -1000, MIX_NATIVE_PAN = -1001 };
// Preserve the original pad blocks and the two mix addresses in saved automation.
enum {
    DRUM_KITS = 4, DRUM_LANES = 17, PCM_PADS = 16, PCM_STRIDE = 27,
    PCM_MIX_LEVEL = PCM_PADS * PCM_STRIDE, PCM_MIX_PAN, PCM_LFO_BASE,
    PCM_LFO_STRIDE = 8, DRUM_CONTROLS = PCM_LFO_BASE + PCM_PADS * PCM_LFO_STRIDE
};

typedef struct { int id; const char *name; } InstrumentPatch;
typedef struct {
    const char *id, *name, *unit;
    int minimum, maximum, initial;
    const char *const *choices;
    int voice; /* Stable MIDI note, or zero for kit-wide controls. */
    bool automatable;
    int native_control;
} InstrumentParameter;

typedef struct {
    int note;
    const char *name;
    int native_voice;
} InstrumentVoice;

typedef struct {
    EngineId engine;
    const char *id, *name;
    TrackKind kind;
    const InstrumentPatch *patches;
    unsigned patch_count;
    const InstrumentParameter *parameters;
    unsigned parameter_count;
    const InstrumentVoice *voices;
    unsigned voice_count;
} InstrumentDescriptor;

static inline int drum_index(int engine) { return engine == ENGINE_PCM ? 3 : engine - ENGINE_6W6; }
static inline EngineId drum_engine(int index) { return (EngineId)(index == 3 ? ENGINE_PCM : ENGINE_6W6 + index); }
const InstrumentDescriptor *instrument_descriptor(EngineId);
const InstrumentDescriptor *instrument_by_id(const char *);
int instrument_parameter(const InstrumentDescriptor *, const char *id, int voice);
int instrument_voice(const InstrumentDescriptor *, int note);
int drum_lane(int note);
int drum_note(int lane);
#ifdef __cplusplus
}
#endif
