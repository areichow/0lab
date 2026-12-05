#ifndef LIVE_PHRASE_H
#define LIVE_PHRASE_H
#include <stdint.h>
#include <stdbool.h>
#include "input.h"
#define PHRASE_LOOP 176400u
#define PHRASE_BLOCK 256u
#define PHRASE_BEAT 22050u
#define PHRASE_MAX 128

typedef enum { PH_STOPPED, PH_ARMED, PH_RECORDING, PH_PLAYING } PhraseState;
typedef struct { int part, note; uint32_t start, duration; bool pending, active; } PhraseNote;
typedef struct {
    PhraseState state; PhraseNote notes[PHRASE_MAX]; unsigned count, dropped;
    uint64_t frame, origin; unsigned first_cycle;
    unsigned char live[2][128], seq[2][128];
    Emit output; void *context;
} Phrase;
void phrase_init(Phrase *, Emit, void *);
void phrase_event(Phrase *, Event);
void phrase_tick(Phrase *, uint64_t frame);
#endif
