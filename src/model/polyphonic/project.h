#ifndef AMY_PROJECT_H
#define AMY_PROJECT_H
#include "musical_time.h"
#include "../../instrument/catalog.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { LAB_SYNTHS = 2, LAB_TRACKS = 3, LAB_DRUM = 2, LAB_AUTOMATION = 128, LAB_STEPS = 16, LAB_BARS = 2, LAB_NOTES = 128,
       LAB_STEP = PHRASE_BEAT / 4, LAB_BAR = LAB_STEPS * LAB_STEP,
       LAB_VOICES = 4, LAB_OSCS = 128 };

typedef struct {
    uint32_t id; /* Zero denotes a vacant slot. */
    uint32_t start, duration;
    uint8_t pitch, velocity;
} LabNote;

typedef struct {
    uint8_t parameter; /* Catalog slot; the codec stores the stable key and voice. */
    uint8_t step;
    uint8_t value;
} LabAutomation;

typedef struct {
    uint8_t base[DRUM_CONTROLS]; /* Zero uses the exact factory value, otherwise value + 1. */
    uint16_t count;
    LabAutomation events[LAB_AUTOMATION];
} LabKit;

typedef struct {
    char name[13];
    TrackKind kind;
    EngineId engine;
    uint32_t lane_mutes;
    int patch, level, mute, channel, swing;
    LabNote notes[LAB_NOTES];
} LabTrack;

typedef struct {
    int bpm, swing, bars, midi;
    uint32_t next_id;
    LabTrack tracks[LAB_TRACKS];
    LabKit kits[DRUM_KITS]; /* The drum track retains one state per engine. */
} LabProject;

const InstrumentPatch *lab_patch(int id);
int lab_default_patch(int track);
bool lab_patches_fit(const int patches[LAB_SYNTHS]);
void lab_project_init(LabProject *);
void lab_project_demo(LabProject *);
void lab_project_groove(LabProject *);
int lab_automation_find(const LabKit *, int parameter, int step);
bool lab_automation_set(LabKit *, int parameter, int step, int value);
void lab_automation_values(const LabKit *, unsigned parameter_count, int step, int values[DRUM_CONTROLS]);
bool lab_project_valid(const LabProject *);
int lab_add(LabProject *, int track, LabNote);
int lab_clamp(int value, int min, int max);
#ifdef __cplusplus
}
#endif
#endif
