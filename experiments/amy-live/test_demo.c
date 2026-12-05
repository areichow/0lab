#include "phrase.h"
#include <assert.h>
#include <stdio.h>

static const int bass[32] = {
    48,0,0,48,0,0,55,0,0,46,0,48,0,0,43,0,
    48,0,0,51,0,55,0,0,60,0,0,46,0,0,0,43
};
typedef struct {
    unsigned frame, loads, count[2][2];
    bool edits, stopping;
} Trace;

static unsigned block_at(double frame)
{
    unsigned block = (unsigned)(frame / 256);
    return (block + (frame > block * 256.0)) * 256;
}

static void output(void *ctx, Event e)
{
    Trace *t = ctx;
    if (t->stopping) return;
    if (e.type == LOAD_DEMO) { ++t->loads; return; }
    if (e.type != NOTE_ON && e.type != NOTE_ACCENT && e.type != NOTE_OFF) return;
    assert(e.part == 0 || e.part == 1);
    unsigned off = e.type == NOTE_OFF;
    unsigned step = t->count[e.part][off]++;
    if (e.part == 0) {
        unsigned remaining = step % 12;
        unsigned bar_step = 0;
        while (!bass[bar_step] || remaining) {
            if (bass[bar_step]) --remaining;
            ++bar_step;
        }
        step = (step / 12) * 32 + bar_step;
        assert(e.note == bass[bar_step]);
    } else assert(e.note == 84);
    if (!off) {
        unsigned index=step%32;
        bool accent=e.part==1 ? index%4==0 : index==0 || index==11 || index==16 || index==24;
        assert((e.type==NOTE_ACCENT)==accent);
    }
    double gate = e.part == 1 ? 125.0/3 : step%16 == 0 ? 93.75 : 46.875;
    unsigned pair = step/2;
    int swing=50;
    if (t->edits) {
        if (e.part==0 && pair>=1 && pair<=3) swing=60;
        if (e.part==1 && (pair==2 || pair==3 || pair>=5)) swing=60;
    }
    /* All gates finish inside the sixteenth that owns the attack. */
    double first=250.0*swing/100;
    double within=(step%2 ? first : 0) +
        off*gate*(step%2 ? 250-first : first)/125;
    double ideal=(pair*250+within)*44.1;
    if (t->edits && ideal>60160) ideal=60160+(ideal-60160)*120/125;
    assert(t->frame == block_at(ideal));
}

static void check(bool edits)
{
    Phrase p;
    Trace t = {.edits=edits};
    phrase_init(&p,output,&t);
    phrase_event(&p,(Event){LOAD_DEMO,0,0});
    assert(p.count==44 && !p.playing && p.swing[0]==0 && p.swing[1]==50);
    phrase_event(&p,(Event){TRANSPORT,0,0});
    unsigned seam=block_at(edits ? 60160+(176400-60160)*120.0/125 : 176400);
    for (; t.frame <= seam; t.frame+=256) {
        phrase_advance(&p,t.frame);
        if (edits && t.frame==256) phrase_event(&p,(Event){SONG_SWING_STEP,0,10});
        if (edits && t.frame==11264) phrase_event(&p,(Event){TRACK_INHERIT,1,0});
        if (edits && t.frame==33280) phrase_event(&p,(Event){SONG_SWING_STEP,0,-10});
        if (edits && t.frame==44288) phrase_event(&p,(Event){TRACK_SWING_STEP,1,10});
        if (edits && t.frame==60160) phrase_event(&p,(Event){TEMPO_STEP,0,5});
        if (t.frame==256) {
            phrase_event(&p,(Event){LOAD_DEMO,0,0});
            assert(t.loads==1 && p.count==44 && p.playing);
        }
        phrase_tick(&p,t.frame);
    }
    assert(t.count[0][0]==13 && t.count[1][0]==33);
    assert(t.count[0][1]==12 && t.count[1][1]==32);
    assert(p.count==44 && t.loads==1);
    t.stopping=true;
    phrase_event(&p,(Event){TRANSPORT,0,0});
    assert(!p.playing && p.count==44 && !p.seq[0][48] && !p.seq[1][84]);
    t=(Trace){0};
    phrase_event(&p,(Event){TRANSPORT,0,0});
    phrase_tick(&p,p.frame);
    assert(p.playing && t.count[0][0]==1 && t.count[1][0]==1 && t.loads==0);
}

int main(void)
{
    assert(phrase_warp(24000,50)/192==125);
    assert(phrase_warp(24000,60)/192==150);
    assert(phrase_warp(48000,50)/192==250 && phrase_warp(48000,60)/192==250);
    check(false);
    check(true);
    puts("demo dispatch verified through the loop seam with live swing and tempo edits");
}
