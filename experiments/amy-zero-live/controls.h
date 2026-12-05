#ifndef AMY_LAB_CONTROLS_H
#define AMY_LAB_CONTROLS_H
#include "editor.h"
#include "midi_route.h"

typedef enum { CARD_EDIT, CARD_LIVE, CARD_MIX, CARD_TIMING, CARD_FILES, CARD_HELP } LabCard;
typedef enum { FILE_IDLE, FILE_SAVE, FILE_SAVE_AS, FILE_LOAD, FILE_DEMO } LabFileAction;

typedef struct {
    LabEditor editor;
    LabCard card;
    int field, mix_field, help;
    bool shift, syncing, quit, confirm_quit, confirm_load;
    LabFileAction naming, request;
    int keyboard_track[17], keyboard_pitch[17];
    char name[21], active_name[21];
    const char *notice;
    unsigned saved_revision;
} LabControls;

void lab_controls_init(LabControls *);
void lab_controls_release(LabControls *, LabSequencer *);
void lab_controls_key(LabControls *, LabSequencer *, MidiBytesParser *,
                      unsigned type, unsigned code, int value);
#endif
