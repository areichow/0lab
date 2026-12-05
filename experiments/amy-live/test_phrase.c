#include "phrase.h"
#include <assert.h>
#include <stdio.h>

typedef struct { Event e; uint64_t frame; } Logged;
static Logged logbuf[4096];
static unsigned count;
static uint64_t at;
static void out(void *ctx, Event e) { (void)ctx; assert(count<4096); logbuf[count++]=(Logged){e,at}; }
static void tick(Phrase *p,uint64_t f) { at=f; phrase_tick(p,f); }
static void event(Phrase *p,EventType type,int part,int value) { phrase_event(p,(Event){type,part,value}); }
static void reset(Phrase *p) { count=0; at=0; phrase_init(p,out,0); }
static void note(Phrase *p,int part,int pitch,unsigned start,unsigned duration)
{
    p->notes[p->count++]=(PhraseNote){.part=part,.note=pitch,.start=start,.duration=duration};
}
static void timing(void)
{
    Phrase p; reset(&p);
    assert(phrase_warp(24000,50)/192==125);
    assert(phrase_warp(24000,60)/192==150);
    assert(phrase_warp(48000,50)/192==250 && phrase_warp(48000,60)/192==250);
    for(int part=0;part<2;part++) {
        note(&p,part,60,24000,1000);
        note(&p,part,61,48000,1000);
    }
    event(&p,TRACK_SWING_STEP,1,10);
    event(&p,TRANSPORT,0,0);
    for(unsigned f=0;f<12000;f+=256) tick(&p,f);
    unsigned attacks=0;
    const unsigned expected[]={5632,6656,11008+256,11008+256};
    for(unsigned i=0;i<count;i++) if(logbuf[i].e.type==NOTE_ON) {
        assert(attacks<4 && logbuf[i].frame==expected[attacks]); attacks++;
    }
    assert(attacks==4);
    event(&p,SONG_SWING_STEP,0,5);
    assert(p.effective[0]==50 && p.effective[1]==60);
    tick(&p,23040);
    assert(p.effective[0]==55 && p.effective[1]==60);
    double pos=p.position;
    event(&p,TEMPO_STEP,0,60);
    assert(p.position==pos);
    tick(&p,23296);
    assert(p.position>pos+1600 && p.position<pos+1700);
    event(&p,TRACK_SWING_STEP,1,-10);
    tick(&p,31000);
    assert(p.swing[1]==50 && p.effective[1]==50 && p.effective[0]==55);
}

static void record(void)
{
    Phrase p; reset(&p);
    event(&p,SONG_SWING_STEP,0,10);
    event(&p,ARM_RECORD,0,0);
    event(&p,NOTE_ON,0,60);
    tick(&p,6615);
    event(&p,NOTE_ON,0,64);
    tick(&p,9923);
    event(&p,NOTE_OFF,0,64);
    event(&p,NOTE_OFF,0,60);
    assert(p.count==2 && p.notes[1].start==24000);
    assert(phrase_warp(p.notes[1].start+p.notes[1].duration,60)>p.position-2 &&
           phrase_warp(p.notes[1].start+p.notes[1].duration,60)<p.position+2);
    tick(&p,176400);
    assert(p.seq[0][60]);
    tick(&p,183015);
    assert(p.seq[0][64]);
    tick(&p,186324);
    assert(!p.seq[0][64]);
    event(&p,ARM_RECORD,1,0);
    assert(phrase_state(&p,1)==PH_ARMED);
    tick(&p,352800);
    assert(p.recording==1 && p.seq[0][60]);
    event(&p,NOTE_ON,1,72);
    tick(&p,353824); event(&p,NOTE_OFF,1,72);
    tick(&p,529200);
    assert(p.seq[0][60] && p.seq[1][72] && p.count==3);
    event(&p,NOTE_ON,0,60);
    event(&p,CLEAR_PHRASE,1,0);
    assert(p.count==2 && !p.seq[1][72] && p.live[0][60]);
    event(&p,TRANSPORT,0,0);
    assert(!p.seq[0][60] && p.live[0][60]);
    event(&p,PANIC,0,0);
    assert(!p.live[0][60]);
}

static void held_through_edit(void)
{
    Phrase p; reset(&p);
    note(&p,0,67,PHRASE_LOOP-24000,48000);
    event(&p,TRANSPORT,0,0);
    for (uint64_t f=0; f<=181000; f+=256) {
        tick(&p,f);
        if (f==175104) event(&p,SONG_SWING_STEP,0,10);
    }
    assert(p.effective[0]==60 && p.seq[0][67] && count==1);
    event(&p,TEMPO_STEP,0,-30);
    for (uint64_t f=181248; f<=187000; f+=256) tick(&p,f);
    assert(!p.seq[0][67] && count==2 && logbuf[1].e.type==NOTE_OFF);
}

static void trace(void)
{
    Phrase p; reset(&p);
    note(&p,0,60,0,PHRASE_BEAT);
    note(&p,0,64,0,PHRASE_BEAT);
    note(&p,1,72,PHRASE_LOOP-24000,48000);
    event(&p,TRANSPORT,0,0);
    for(uint64_t f=0;f<=100ull*176400;f+=256) tick(&p,f);
    uint64_t worst=0;
    unsigned occurrences[128][2]={{0}};
    for(unsigned i=0;i<count;i++) {
        Event e=logbuf[i].e;
        unsigned off=e.type==NOTE_OFF;
        unsigned occurrence=occurrences[e.note][off]++;
        uint64_t ideal=176400ull*occurrence;
        if(e.note==72) ideal+=off ? 181913 : 170888;
        else if(off) ideal+=22050;
        assert(logbuf[i].frame>=ideal && logbuf[i].frame-ideal<256);
        if(logbuf[i].frame-ideal>worst) worst=logbuf[i].frame-ideal;
        if(e.note==60 && !off) assert(logbuf[i+1].e.note==64 && logbuf[i+1].frame==logbuf[i].frame);
    }
    assert(occurrences[60][0]>=100 && occurrences[72][1]==99);
    printf("100 loops, maximum dispatch delay %llu frames\n",(unsigned long long)worst);
}

int main(void) { timing(); record(); held_through_edit(); trace(); puts("phrase timing and ownership passed"); }
