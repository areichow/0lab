#ifndef AMY_EDITOR_H
#define AMY_EDITOR_H
#include "sequencer.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int track, bar, step, tone, octave;
    int lane; /* MIDI identity of the selected drum lane. */
    TrackKind clip_kind;
    unsigned clip_count;
    LabNote clipboard[LAB_NOTES];
} LabEditor;

typedef enum {
    ED_ADD, ED_DELETE, ED_PITCH, ED_VELOCITY, ED_DURATION,
    ED_COPY, ED_PASTE, ED_TRANSPOSE
} LabEdit;

int lab_tones(const LabEditor *, const LabPattern *, TrackKind, int slots[LAB_NOTES]);
const char *lab_edit(LabEditor *, LabSequencer *, LabEdit, int value);
#ifdef __cplusplus
}
#endif
#endif
