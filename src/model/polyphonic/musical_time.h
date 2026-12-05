// SPDX-License-Identifier: MIT
#ifndef ZEROACID_MUSICAL_TIME_H
#define ZEROACID_MUSICAL_TIME_H
#include <stdint.h>

#define PHRASE_BLOCK 256u
#define PHRASE_BEAT 96000u
#define PHRASE_LOOP (8u * PHRASE_BEAT)

static inline double phrase_map_pair(double ticks, double from, double to)
{
    const unsigned pair = PHRASE_BEAT / 2u;
    double base = (uint64_t)(ticks / pair) * (double)pair;
    double x = (ticks - base) / pair;
    double y = x <= from ? x * to / from : to + (x - from) * (1 - to) / (1 - from);
    return base + y * pair;
}
static inline double phrase_warp(double ticks, int swing)
{
    return phrase_map_pair(ticks, 0.5, swing / 100.0);
}
static inline double phrase_unwarp(double ticks, int swing)
{
    return phrase_map_pair(ticks, swing / 100.0, 0.5);
}
#endif
