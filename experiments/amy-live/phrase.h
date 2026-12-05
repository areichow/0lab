#ifndef LIVE_PHRASE_H
#define LIVE_PHRASE_H
#include <stdint.h>
#include "input.h"

#define PHRASE_BLOCK 256u
#define PHRASE_BEAT 96000u
#define PHRASE_LOOP (8u * PHRASE_BEAT)
#define PHRASE_MAX 128

typedef enum { PH_STOPPED, PH_ARMED, PH_RECORDING, PH_PLAYING } PhraseState;
typedef struct {
    int part, note;
    uint32_t start, duration;
    bool pending, active;
    uint64_t next_cycle;
    double end, recorded_start;
    bool accent;
} PhraseNote;
typedef struct {
    PhraseNote notes[PHRASE_MAX];
    unsigned count, dropped;
    uint64_t frame, anchor_frame, take_cycle;
    double anchor, position;
    bool playing;
    int armed, recording, bpm, song_swing, swing[2];
    int effective[2];
    uint64_t swing_pair;
    unsigned char live[2][128], seq[2][128];
    Emit output;
    void *context;
} Phrase;

void phrase_demo_notes(Phrase *);
void phrase_init(Phrase *, Emit, void *);
void phrase_advance(Phrase *, uint64_t frame);
void phrase_event(Phrase *, Event);
void phrase_tick(Phrase *, uint64_t frame);
PhraseState phrase_state(const Phrase *, int part);
unsigned phrase_beat(const Phrase *);
double phrase_warp(double ticks, int swing);
double phrase_unwarp(double ticks, int swing);
#endif
