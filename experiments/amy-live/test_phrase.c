#include "phrase.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef struct { Event e; uint64_t frame; } Logged;
static Logged logbuf[4096]; static unsigned count; static uint64_t at;
static void out(void *ctx, Event e) { (void)ctx; assert(count<4096); logbuf[count++]=(Logged){e,at}; }
static void tick(Phrase *p,uint64_t frame) { at=frame; phrase_tick(p,frame); }
static uint64_t rounded(uint64_t n) { return (n+255)/256*256; }
int main(void) {
    Phrase p; phrase_init(&p,out,0);
    p.notes[0]=(PhraseNote){0,60,0,PHRASE_BEAT,false,false};
    p.notes[1]=(PhraseNote){0,64,0,PHRASE_BEAT,false,false};
    p.notes[2]=(PhraseNote){0,67,0,PHRASE_BEAT,false,false};
    p.notes[3]=(PhraseNote){0,72,PHRASE_LOOP-1000,2000,false,false};
    p.notes[4]=(PhraseNote){0,70,PHRASE_LOOP-1000,1000,false,false};
    p.notes[5]=(PhraseNote){0,70,0,1000,false,false}; p.count=6;
    phrase_event(&p,(Event){TRANSPORT,0,0});
    for(uint64_t f=0; f<100ull*PHRASE_LOOP+512; f+=PHRASE_BLOCK) tick(&p,f);
    unsigned maxerr=0, chord=0, wraps=0, seams=0;
    for(unsigned i=0;i<count;i++) {
        Logged x=logbuf[i]; uint64_t best=(uint64_t)-1;
        for(unsigned cycle=0;cycle<=100;cycle++) for(unsigned j=0;j<p.count;j++) {
            PhraseNote n=p.notes[j]; if(x.e.note!=n.note) continue;
            uint64_t target=(uint64_t)cycle*PHRASE_LOOP+n.start+(x.e.type==NOTE_OFF?n.duration:0);
            if(rounded(target)==x.frame) best=target;
        }
        assert(best!=(uint64_t)-1); unsigned err=(unsigned)(x.frame-best); if(err>maxerr) maxerr=err;
        if(x.e.note==60 && x.e.type==NOTE_ON) { chord++; assert(i+2<count && logbuf[i+1].frame==x.frame && logbuf[i+2].frame==x.frame); }
        if(x.e.note==72 && x.e.type==NOTE_OFF) wraps++;
        if(x.e.note==70 && x.e.type==NOTE_OFF) for(unsigned j=i+1;j<count && logbuf[j].frame==x.frame;j++) if(logbuf[j].e.note==70 && logbuf[j].e.type==NOTE_ON) { seams++; break; }
    }
    assert(chord==101 && wraps==99 && seams==100 && maxerr<=255);
    printf("100-loop trace: chord starts=%u wrap releases=%u seam retriggers=%u max dispatch error=%u frames\n",chord,wraps,seams,maxerr);
    count=0; phrase_init(&p,out,0); p.notes[0]=(PhraseNote){0,60,0,PHRASE_BEAT,false,false}; p.count=1;
    phrase_event(&p,(Event){TRANSPORT,0,0}); tick(&p,0); assert(count==1);
    phrase_event(&p,(Event){NOTE_ON,0,60}); assert(count==1);
    for(uint64_t f=256;f<=rounded(PHRASE_BEAT);f+=256) tick(&p,f);
    assert(count==1); phrase_event(&p,(Event){NOTE_OFF,0,60}); assert(count==2 && logbuf[1].e.type==NOTE_OFF);
    phrase_event(&p,(Event){NOTE_ON,1,72}); phrase_event(&p,(Event){TRANSPORT,0,0});
    assert(p.live[1][72] && !p.seq[0][60]); phrase_event(&p,(Event){PANIC,0,0}); assert(!p.live[1][72]);
    phrase_event(&p,(Event){TRANSPORT,0,0}); tick(&p,p.frame); assert(p.state==PH_PLAYING);
    phrase_event(&p,(Event){PANIC,0,0}); phrase_event(&p,(Event){ARM_RECORD,0,0}); phrase_event(&p,(Event){NOTE_ON,0,60}); assert(p.state==PH_RECORDING);
    for(uint64_t f=p.frame+256; f<=p.origin+rounded(PHRASE_LOOP); f+=256) tick(&p,f);
    assert(p.state==PH_PLAYING && !p.notes[0].pending && p.live[0][60] && p.seq[0][60]);
    phrase_event(&p,(Event){NOTE_OFF,0,60}); assert(p.seq[0][60]);
    count=0; phrase_init(&p,out,0); p.notes[0]=(PhraseNote){0,60,0,22050,false,false}; p.count=1;
    phrase_event(&p,(Event){TRANSPORT,0,0}); tick(&p,0); phrase_event(&p,(Event){NOTE_ON,1,72});
    phrase_event(&p,(Event){TRANSPORT,0,0}); assert(!p.seq[0][60] && p.live[1][72]);
    assert(logbuf[count-1].e.type==NOTE_OFF && logbuf[count-1].e.part==0);
    count=0; phrase_init(&p,out,0); phrase_event(&p,(Event){ARM_RECORD,0,0});
    tick(&p,0); phrase_event(&p,(Event){NOTE_ON,0,60}); phrase_event(&p,(Event){NOTE_OFF,0,60});
    assert(p.notes[0].duration==PHRASE_BLOCK);
    uint64_t late=rounded(PHRASE_LOOP-10000); tick(&p,late); phrase_event(&p,(Event){NOTE_ON,0,72});
    uint64_t after=rounded(PHRASE_LOOP+10000); tick(&p,rounded(PHRASE_LOOP)); tick(&p,after); phrase_event(&p,(Event){NOTE_OFF,0,72});
    assert(p.state==PH_PLAYING && p.notes[1].start==late && p.notes[1].duration==after-late && p.notes[1].duration>PHRASE_LOOP-late);
    count=0; phrase_init(&p,out,0); tick(&p,0); phrase_event(&p,(Event){ARM_RECORD,0,0});
    phrase_event(&p,(Event){NOTE_ON,0,60}); phrase_event(&p,(Event){NOTE_OFF,0,60});
    for(uint64_t f=256;f<=2ull*PHRASE_LOOP+512;f+=256) tick(&p,f);
    assert(count==6 && logbuf[2].e.type==NOTE_ON && logbuf[3].e.type==NOTE_OFF && logbuf[3].frame>logbuf[2].frame && logbuf[5].e.type==NOTE_OFF);
    puts("ownership, transport, panic and held-at-wrap checks passed");
}
