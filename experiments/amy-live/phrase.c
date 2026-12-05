#include "phrase.h"
#include <string.h>

#define PAIR (PHRASE_BEAT / 2u)
#define FRAMES_PER_MINUTE (44100.0 * 60)

static double map_pair(double ticks, double from, double to)
{
    double base = (uint64_t)(ticks / PAIR) * (double)PAIR;
    double x = (ticks - base) / PAIR;
    double y = x <= from ? x * to / from : to + (x - from) * (1 - to) / (1 - from);
    return base + y * PAIR;
}

double phrase_warp(double ticks, int swing) { return map_pair(ticks, 0.5, swing / 100.0); }
double phrase_unwarp(double ticks, int swing) { return map_pair(ticks, swing / 100.0, 0.5); }

void phrase_init(Phrase *p, Emit out, void *ctx)
{
    memset(p, 0, sizeof(*p));
    p->armed = p->recording = -1;
    p->bpm = 120;
    p->song_swing = p->effective[0] = p->effective[1] = 50;
    p->output = out;
    p->context = ctx;
}

static void voice(Phrase *p, int part, int note, bool live, bool on, bool accent)
{
    unsigned char *owner = live ? &p->live[part][note] : &p->seq[part][note];
    int before = p->live[part][note] + p->seq[part][note];
    if (on) ++*owner;
    else if (*owner) --*owner;
    int after = p->live[part][note] + p->seq[part][note];
    if (!before && after) p->output(p->context, (Event){accent ? NOTE_ACCENT : NOTE_ON,part,note});
    if (before && !after) p->output(p->context, (Event){NOTE_OFF,part,note});
}

static void release_sequence(Phrase *p, int part)
{
    for (unsigned i = 0; i < p->count; ++i) {
        PhraseNote *n = &p->notes[i];
        if (n->active && (part < 0 || n->part == part)) {
            voice(p,n->part,n->note,false,false,false);
            n->active = false;
        }
    }
}

static void clear_track(Phrase *p, int part)
{
    release_sequence(p,part);
    unsigned kept = 0;
    for (unsigned i = 0; i < p->count; ++i)
        if (p->notes[i].part != part) p->notes[kept++] = p->notes[i];
    p->count = kept;
}

static uint64_t cycle(const Phrase *p) { return (uint64_t)(p->position / PHRASE_LOOP); }

static void finish_note(Phrase *p, PhraseNote *n)
{
    double end = phrase_unwarp(p->position,p->effective[n->part]);
    double length = end - n->recorded_start;
    if (length < 1) length = 1;
    if (length > PHRASE_LOOP) length = PHRASE_LOOP;
    n->duration = (uint32_t)(length + 0.5);
    n->pending = false;
}

static void finish_take(Phrase *p)
{
    for (unsigned i = 0; i < p->count; ++i)
        if (p->notes[i].pending) finish_note(p,&p->notes[i]);
    p->recording = -1;
}

static void update_swing(Phrase *p)
{
    for (int part = 0; part < 2; ++part)
        p->effective[part] = p->swing[part] ? p->swing[part] : p->song_swing;
}

static void start(Phrase *p)
{
    p->playing = true;
    p->anchor_frame = p->frame;
    p->anchor = p->position = 0;
    p->swing_pair = 0;
    update_swing(p);
    for (unsigned i = 0; i < p->count; ++i) p->notes[i].next_cycle = 0;
}

static void begin_take(Phrase *p)
{
    p->recording = p->armed;
    p->armed = -1;
    p->take_cycle = cycle(p);
}

void phrase_advance(Phrase *p, uint64_t frame)
{
    p->frame = frame;
    if (!p->playing) return;
    uint64_t last_cycle = cycle(p);
    p->position = p->anchor + (frame - p->anchor_frame) * (p->bpm * (double)PHRASE_BEAT / FRAMES_PER_MINUTE);
    uint64_t pair = (uint64_t)(p->position / PAIR);
    if (pair != p->swing_pair) {
        p->swing_pair = pair;
        update_swing(p);
    }
    if (cycle(p) != last_cycle) {
        p->recording = -1;
        if (p->armed >= 0) begin_take(p);
    }
}

static int clamp(int x, int low, int high) { return x < low ? low : x > high ? high : x; }

void phrase_demo_notes(Phrase *p)
{
    static const unsigned steps[] = {0,3,6,9,11,14,16,19,21,24,27,31};
    static const int pitches[] = {48,48,55,46,48,43,48,51,55,60,46,43};
    p->count = p->dropped = 0; p->armed = p->recording = -1;
    p->bpm = 120; p->song_swing = 50; p->swing[0] = 0; p->swing[1] = 50;
    update_swing(p);
    for (unsigned i=0; i<12; ++i)
        p->notes[p->count++] = (PhraseNote){.part=0,.note=pitches[i],.start=steps[i]*24000u,.duration=(i==0 || i==6)?18000u:9000u,.accent=i==0 || i==4 || i==6 || i==9};
    for (unsigned i=0; i<32; ++i)
        p->notes[p->count++] = (PhraseNote){.part=1,.note=84,.start=i*24000u,.duration=8000u,.accent=i%4==0};
}

void phrase_event(Phrase *p, Event e)
{
    int part = e.part;
    if (part < 0 || part > 1) return;
    switch (e.type) {
    case LOAD_DEMO: {
        if (p->playing) return;
        memset(p->live,0,sizeof(p->live));
        p->output(p->context,(Event){PANIC,0,0});
        phrase_demo_notes(p);
        p->output(p->context,e);
        return;
    }
    case TEMPO_STEP:
        p->anchor = p->position;
        p->anchor_frame = p->frame;
        p->bpm = clamp(p->bpm + e.note,40,240);
        return;
    case SONG_SWING_STEP: p->song_swing = clamp(p->song_swing + e.note,50,75); break;
    case TRACK_SWING_STEP:
        p->swing[part] = clamp((p->swing[part] ? p->swing[part] : p->song_swing) + e.note,50,75);
        break;
    case TRACK_INHERIT: p->swing[part] = 0; break;
    case ARM_RECORD:
    case CLEAR_PHRASE:
        if (p->recording == part) finish_take(p);
        if (p->armed == part) p->armed = -1;
        clear_track(p,part);
        if (e.type == ARM_RECORD) {
            if (p->recording >= 0) finish_take(p);
            p->armed = part;
            if (!p->playing && p->count) start(p);
        }
        return;
    case TRANSPORT:
        if (!p->playing) {
            if (p->count) start(p);
            else p->armed = -1;
            return;
        }
        finish_take(p);
        release_sequence(p,-1);
        p->playing = false;
        p->armed = -1;
        return;
    case PANIC:
        finish_take(p);
        release_sequence(p,-1);
        memset(p->live,0,sizeof(p->live));
        p->output(p->context,e);
        p->playing = false;
        p->armed = -1;
        return;
    case STOP_PART:
        if (p->recording == part) finish_take(p);
        if (p->armed == part) p->armed = -1;
        release_sequence(p,part);
        for (int note = 0; note < 128; ++note)
            while (p->live[part][note]) voice(p,part,note,true,false,false);
        return;
    case NOTE_ACCENT: return; /* Synth output only. */
    case NOTE_ON:
    case NOTE_OFF:
        if (e.note < 0 || e.note > 127) return;
        if (e.type == NOTE_ON) {
            if (!p->playing && p->armed == part) { start(p); begin_take(p); }
            if (p->recording == part) {
                double straight = phrase_unwarp(p->position,p->effective[part]);
                if (p->count == PHRASE_MAX) ++p->dropped;
                else p->notes[p->count++] = (PhraseNote){
                    .part=part, .note=e.note, .pending=true, .recorded_start=straight,
                    .start=(uint32_t) (straight - p->take_cycle * (double)PHRASE_LOOP),
                    .next_cycle=p->take_cycle + 1
                };
            }
        } else for (unsigned i = 0; i < p->count; ++i)
            if (p->notes[i].pending && p->notes[i].part == part && p->notes[i].note == e.note) {
                finish_note(p,&p->notes[i]);
                break;
            }
        voice(p,part,e.note,true,e.type == NOTE_ON,false);
        return;
    }
    if (!p->playing) update_swing(p);
}

void phrase_tick(Phrase *p, uint64_t frame)
{
    phrase_advance(p,frame);
    if (!p->playing) return;
    /* Releases use the current map, including edits in the pair containing the end. */
    for (unsigned i = 0; i < p->count; ++i) {
        PhraseNote *n = &p->notes[i];
        if (n->active && p->position >= phrase_warp(n->end,p->effective[n->part])) {
            voice(p,n->part,n->note,false,false,false);
            n->active = false;
        }
    }
    for (unsigned i = 0; i < p->count; ++i) {
        PhraseNote *n = &p->notes[i];
        double start_tick = n->next_cycle * (double)PHRASE_LOOP + n->start;
        if (!n->active && p->position >= phrase_warp(start_tick,p->effective[n->part])) {
            if (n->pending) finish_note(p,n);
            voice(p,n->part,n->note,false,true,n->accent);
            n->active = true;
            n->end = start_tick + n->duration;
            ++n->next_cycle;
        }
    }
}

PhraseState phrase_state(const Phrase *p, int part)
{
    if (p->armed == part) return PH_ARMED;
    if (p->recording == part) return PH_RECORDING;
    return p->playing ? PH_PLAYING : PH_STOPPED;
}
unsigned phrase_beat(const Phrase *p) { return p->playing ? (unsigned)((uint64_t)p->position / PHRASE_BEAT % 8) : 0; }
