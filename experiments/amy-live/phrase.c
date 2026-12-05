#include "phrase.h"
#include <string.h>

void phrase_init(Phrase *p, Emit out, void *ctx) { memset(p,0,sizeof(*p)); p->output=out; p->context=ctx; }
static void voice(Phrase *p, int part, int note, bool live, bool on) {
    unsigned char *owner=live ? &p->live[part][note] : &p->seq[part][note];
    int before=p->live[part][note]+p->seq[part][note];
    if(on) { if(*owner<255) ++*owner; } else if(*owner) --*owner;
    int after=p->live[part][note]+p->seq[part][note];
    if(!before && after) p->output(p->context,(Event){NOTE_ON,part,note});
    if(before && !after) p->output(p->context,(Event){NOTE_OFF,part,note});
}
static void clear_owner(Phrase *p, bool live, int part) {
    if(!live) for(unsigned i=0;i<p->count;i++) if(part<0 || p->notes[i].part==part) p->notes[i].active=false;
    for(int ch=0;ch<2;ch++) if(part<0 || ch==part) for(int n=0;n<128;n++) {
        unsigned char *owner=live ? &p->live[ch][n] : &p->seq[ch][n];
        int had=*owner; *owner=0;
        if(had && !p->live[ch][n] && !p->seq[ch][n]) p->output(p->context,(Event){NOTE_OFF,ch,n});
    }
}
static void finish_pending(Phrase *p, int part, int note) {
    for(unsigned i=0;i<p->count;i++) { PhraseNote *n=&p->notes[i];
        if(n->pending && (part<0 || (n->part==part && (note<0 || n->note==note)))) {
            uint64_t elapsed=p->frame-p->origin-n->start;
            n->duration=(uint32_t)(elapsed>PHRASE_LOOP ? PHRASE_LOOP : elapsed);
            if(n->duration<PHRASE_BLOCK) n->duration=PHRASE_BLOCK;
            n->pending=false;
            if(part>=0 && note>=0) break; /* FIFO for repeated same-pitch keys. */
        }
    }
}
void phrase_event(Phrase *p, Event e) {
    if(e.type==ARM_RECORD) {
        clear_owner(p,false,-1); p->count=0; p->dropped=0; p->state=PH_ARMED;
    } else if(e.type==TRANSPORT) {
        if(p->state==PH_PLAYING || p->state==PH_RECORDING || p->state==PH_ARMED) {
            finish_pending(p,-1,-1);
            clear_owner(p,false,-1); p->state=PH_STOPPED;
        } else if(p->count) { p->origin=p->frame; p->first_cycle=0; p->state=PH_PLAYING; }
    } else if(e.type==CLEAR_PHRASE) {
        clear_owner(p,false,-1); p->count=0; p->dropped=0; p->state=PH_STOPPED;
    } else if(e.type==PANIC) {
        finish_pending(p,-1,-1); clear_owner(p,false,-1); clear_owner(p,true,-1); p->output(p->context,(Event){PANIC,0,0}); p->state=PH_STOPPED;
    } else if(e.type==STOP_PART) {
        finish_pending(p,e.part,-1); clear_owner(p,true,e.part); clear_owner(p,false,e.part);
    } else if(e.type==NOTE_ON || e.type==NOTE_OFF) {
        if(e.part<0 || e.part>1 || e.note<0 || e.note>127) return;
        if(e.type==NOTE_ON) {
            if(p->state==PH_ARMED && e.part==0) { p->origin=p->frame; p->state=PH_RECORDING; }
            if(p->state==PH_RECORDING && e.part==0 && p->frame-p->origin<PHRASE_LOOP) {
                if(p->count<PHRASE_MAX) p->notes[p->count++]=(PhraseNote){e.part,e.note,(uint32_t)(p->frame-p->origin),PHRASE_LOOP,true,false};
                else p->dropped++;
            }
            voice(p,e.part,e.note,true,true);
        } else { finish_pending(p,e.part,e.note); voice(p,e.part,e.note,true,false); }
    }
}
/* An ideal event at T is dispatched at ceil(T / 256) * 256.  Compute each
   cycle from origin, never from the previous rounded boundary. */
static bool due(uint64_t frame, uint64_t origin, uint64_t offset, unsigned first_cycle) {
    uint64_t first=origin+offset+(uint64_t)first_cycle*PHRASE_LOOP;
    if(frame<first) return false;
    uint64_t cycle=(frame-first)/PHRASE_LOOP;
    uint64_t target=first+cycle*PHRASE_LOOP;
    return frame-target<PHRASE_BLOCK;
}
void phrase_tick(Phrase *p, uint64_t frame) {
    p->frame=frame;
    for(unsigned i=0;i<p->count;i++) if(p->notes[i].pending && frame-p->origin>=p->notes[i].start+PHRASE_LOOP) {
        p->notes[i].duration=PHRASE_LOOP; p->notes[i].pending=false;
    }
    if(p->state==PH_RECORDING && frame-p->origin>=PHRASE_LOOP) { p->state=PH_PLAYING; p->first_cycle=1; }
    if(p->state!=PH_PLAYING) return;
    /* Off before on: a release and retrigger at one boundary remains audible. */
    for(unsigned i=0;i<p->count;i++) { PhraseNote *n=&p->notes[i];
        if(n->active && !n->pending && due(frame,p->origin,(uint64_t)n->start+n->duration,p->first_cycle)) { voice(p,n->part,n->note,false,false); n->active=false; }
    }
    for(unsigned i=0;i<p->count;i++) { PhraseNote *n=&p->notes[i];
        if(!n->active && due(frame,p->origin,n->start,p->first_cycle)) { voice(p,n->part,n->note,false,true); n->active=true; }
    }
}
