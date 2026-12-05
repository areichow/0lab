#include "phrase.h"
#include <assert.h>
#include <stdio.h>

static const int bass[32] = {
    48,0,0,48,0,0,55,0,0,46,0,48,0,0,43,0,
    48,0,0,51,0,55,0,0,60,0,0,46,0,0,0,43
};
typedef struct {
    unsigned frame, loads, count[2][2];
} Trace;

static unsigned block_at(double frame)
{
    unsigned block = (unsigned)(frame / 256);
    return (block + (frame > block * 256.0)) * 256;
}

static void output(void *ctx, Event e)
{
    Trace *t = ctx;
    if (e.type == LOAD_DEMO) { ++t->loads; return; }
    if (e.type != NOTE_ON && e.type != NOTE_OFF) return;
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
    double gate = e.part == 1 ? 125.0/3 : step%16 == 0 ? 93.75 : 46.875;
    assert(t->frame == block_at((step*125 + off*gate)*44.1));
}

int main(void)
{
    Phrase p;
    Trace t = {0};
    phrase_init(&p,output,&t);
    phrase_event(&p,(Event){LOAD_DEMO,0,0});
    assert(p.count==44 && !p.playing && p.swing[0]==0 && p.swing[1]==50);
    phrase_event(&p,(Event){TRANSPORT,0,0});
    for (; t.frame <= block_at(176400); t.frame+=256) {
        if (t.frame==256) {
            phrase_event(&p,(Event){LOAD_DEMO,0,0});
            assert(t.loads==1 && p.count==44 && p.playing);
        }
        phrase_tick(&p,t.frame);
    }
    assert(t.count[0][0]==13 && t.count[1][0]==33);
    assert(t.count[0][1]==12 && t.count[1][1]==32);
    assert(p.count==44 && t.loads==1);
    puts("demo dispatch verified through the loop seam");
}
