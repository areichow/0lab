// SPDX-License-Identifier: MIT
#ifndef ZEROACID_TIMING_DEMO_H
#define ZEROACID_TIMING_DEMO_H
#include "musical_time.h"
#include <stdbool.h>

typedef void (*TimingDemoNote)(void *, int track, int pitch, unsigned start, unsigned duration, bool accent);

static inline void timing_demo_notes(TimingDemoNote note, void *context)
{
    static const unsigned steps[] = {0,3,6,9,11,14,16,19,21,24,27,31};
    static const int pitches[] = {48,48,55,46,48,43,48,51,55,60,46,43};
    for (unsigned i = 0; i < sizeof steps / sizeof *steps; ++i)
        note(context, 0, pitches[i], steps[i] * (PHRASE_BEAT / 4),
             i == 0 || i == 6 ? 18000 : 9000, i == 0 || i == 4 || i == 6 || i == 9);
    for (unsigned i = 0; i < 32; ++i)
        note(context, 1, 84, i * (PHRASE_BEAT / 4), 8000, i % 4 == 0);
}
#endif
