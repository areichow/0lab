#include "adapter.h"
#include "amy.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void warm(void) { for(int i=0;i<16;i++) adapter_block(); }
static int onset(int part, int offset_ms) {
    adapter_start(); warm(); uint32_t base=amy_sysclock();
    amy_event e=amy_default_event(); e.synth=part; e.midi_note=part?72:60; e.velocity=0.7f; e.time=base+offset_ms; amy_add_event(&e);
    int first=-1;
    for(int b=0;b<8;b++) { const int16_t *p=adapter_block(); for(int n=0;n<256;n++) if(first<0 && (p[2*n] || p[2*n+1])) first=b*256+n; }
    adapter_stop(); return first;
}
#define CAPTURE_BLOCKS 80
static void steal_audio(int release, int16_t *out) {
    adapter_start(); warm();
    for(int b=0;b<CAPTURE_BLOCKS;b++) {
        if(b==0) adapter_event((Event){NOTE_ON,1,72});
        if(b==10) adapter_event((Event){NOTE_ON,1,76});
        if(b==20) adapter_event((Event){NOTE_ON,1,79});
        if(b==30 && release) adapter_event((Event){NOTE_OFF,1,72});
        memcpy(out+b*512,adapter_block(),512*sizeof(int16_t));
    }
    adapter_stop();
}
int main(void) {
    adapter_start(); warm(); bool stolen=false;
    uint16_t v1=instrument_voice_for_note_event(1,72,false,&stolen);
    uint16_t v2=instrument_voice_for_note_event(1,76,false,&stolen);
    uint16_t v3=instrument_voice_for_note_event(1,79,false,&stolen);
    uint16_t oldoff=instrument_voice_for_note_event(1,72,true,NULL);
    uint16_t newoff=instrument_voice_for_note_event(1,79,true,NULL);
    printf("allocator notes 72/76/79 -> voices %u/%u/%u; stole=%d; old off=%u; replacement off=%u\n",v1,v2,v3,stolen,oldoff,newoff);
    if(!stolen || v1!=v3 || v1==v2 || newoff!=v3 || oldoff==v3) return 1;
    adapter_stop();
    int16_t *a=calloc(CAPTURE_BLOCKS*512,sizeof(int16_t)), *b=calloc(CAPTURE_BLOCKS*512,sizeof(int16_t)); if(!a || !b) return 1;
    steal_audio(0,a); steal_audio(1,b);
    long long energy=0; int changed=0;
    for(int n=35*512;n<60*512;n++) { energy+=(long long)b[n]*b[n]; if(a[n]!=b[n]) changed++; }
    printf("release stolen 72: differing samples=%d; replacement window energy=%lld\n",changed,energy);
    if(changed || !energy) return 1;
    free(a); free(b);
    for(int part=0;part<2;part++) { int base=onset(part,0); printf("patch %d: block-start first nonzero=%d samples\n",part?129:1,base);
        for(int ms=1;ms<=5;ms++) { int frame=onset(part,ms); printf("  requested +%d ms: first=%d, relative=%d samples\n",ms,frame,frame-base); if(frame-base!=256) return 1; }
    }
    return 0;
}
