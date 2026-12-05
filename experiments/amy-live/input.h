#ifndef LIVE_INPUT_H
#define LIVE_INPUT_H
#include <stdbool.h>
typedef enum { NOTE_ON, NOTE_OFF, STOP_PART, PANIC, ARM_RECORD, TRANSPORT, CLEAR_PHRASE, TEMPO_STEP, SONG_SWING_STEP, TRACK_SWING_STEP, TRACK_INHERIT, LOAD_DEMO, NOTE_ACCENT } EventType;
typedef struct { EventType type; int part, note; } Event;
typedef void (*Emit)(void *, Event);
typedef struct { int part, octave; struct { bool down; int part, note; } keys[32]; Emit emit; void *context; } Input;
void input_init(Input *, Emit, void *);
void input_key(Input *, int key, bool down, bool repeat);
void input_stop(Input *, int part);
void input_panic(Input *);
#endif
