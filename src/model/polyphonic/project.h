#ifndef AMY_PROJECT_H
#define AMY_PROJECT_H
#include "musical_time.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { LAB_TRACKS = 2, LAB_STEPS = 16, LAB_BARS = 2, LAB_NOTES = 128,
       LAB_STEP = PHRASE_BEAT / 4, LAB_BAR = LAB_STEPS * LAB_STEP,
       LAB_VOICES = 4, LAB_OSCS = 128 };

typedef struct {
    uint32_t id; /* Zero denotes a vacant slot. */
    uint32_t start, duration;
    uint8_t pitch, velocity;
} LabNote;

typedef struct {
    char name[13];
    int patch, level, mute, channel, swing;
    LabNote notes[LAB_NOTES];
} LabTrack;

typedef struct {
    int bpm, swing, bars, midi;
    uint32_t next_id;
    LabTrack tracks[LAB_TRACKS];
} LabProject;

typedef struct { int id; const char *name; } LabPatch;
extern const LabPatch lab_patches[];
extern const unsigned lab_patch_count;
const LabPatch *lab_patch(int id);
int lab_default_patch(int track);
bool lab_patches_fit(const int patches[LAB_TRACKS]);
void lab_project_init(LabProject *);
void lab_project_demo(LabProject *);
bool lab_project_valid(const LabProject *);
int lab_add(LabProject *, int track, LabNote);
int lab_clamp(int value, int min, int max);
#ifdef __cplusplus
}
#endif
#endif
