#define _POSIX_C_SOURCE 200809L
#include "adapter.h"
#include "phrase.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define WARMUP 512u
#define MEASURE 2048u
#define NANOSECONDS_PER_BLOCK (256.0 * 1e9 / 44100.0)
typedef struct { unsigned on[2], off[2]; } Counter;
static void output(void *ctx, Event e) {
    Counter *c=ctx;
    if(e.type==NOTE_ON) c->on[e.part]++;
    if(e.type==NOTE_OFF) c->off[e.part]++;
    adapter_event(e);
}
static uint64_t timestamp(void) { struct timespec t; if(clock_gettime(CLOCK_MONOTONIC,&t)) { perror("clock_gettime"); exit(2); } return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec; }
static int compare(const void *a,const void *b) { uint64_t x=*(const uint64_t *)a, y=*(const uint64_t *)b; return (x>y)-(x<y); }
static void run(const char *name, int a, int b) {
    static const int chords[8][4]={{48,52,55,60},{50,53,57,62},{45,48,52,57},{43,47,50,55},{48,52,55,60},{53,57,60,65},{50,53,57,62},{43,47,50,55}};
    uint64_t times[MEASURE], sumsq=0, nonzero=0; unsigned over=0, max_held[2]={0}, full_blocks[2]={0}; Counter counts={0}; Phrase phrase;
    adapter_start(); phrase_init(&phrase,output,&counts);
    if(a) for(unsigned beat=0;beat<8;beat++) for(int n=0;n<4;n++)
        phrase.notes[phrase.count++]=(PhraseNote){.part=0,.note=chords[beat][n],.start=beat*PHRASE_BEAT,.duration=PHRASE_BEAT*3/4};
    if(a) phrase_event(&phrase,(Event){TRANSPORT,0,0});
    uint64_t next_on=0, next_off=0; int active=0, notes[2]={0}; unsigned step=0;
    for(unsigned block=0;block<WARMUP+MEASURE;block++) {
        uint64_t start=timestamp(), frame=(uint64_t)block*PHRASE_BLOCK;
        phrase_advance(&phrase,frame);
        if(b && active && frame>=next_off) { for(int n=0;n<2;n++) phrase_event(&phrase,(Event){NOTE_OFF,1,notes[n]}); active=0; }
        if(b && frame>=next_on) { notes[0]=72+(int)(step%4)*2; notes[1]=notes[0]+4; for(int n=0;n<2;n++) phrase_event(&phrase,(Event){NOTE_ON,1,notes[n]}); active=1; next_off=(uint64_t)step*22050+22050*3/4; next_on=(uint64_t)(++step)*22050; }
        phrase_tick(&phrase,frame);
        const int16_t *pcm=adapter_block();
        uint64_t elapsed=timestamp()-start;
        if(block>=WARMUP) {
            times[block-WARMUP]=elapsed; if((double)elapsed>NANOSECONDS_PER_BLOCK) over++;
            for(int part=0;part<2;part++) { unsigned held=0; for(int note=0;note<128;note++) held+=!!(phrase.live[part][note] || phrase.seq[part][note]);
                if(held>max_held[part]) max_held[part]=held;
                if(held==(part?2u:4u)) full_blocks[part]++;
            }
            for(int s=0;s<512;s++) { int v=pcm[s]; sumsq+=(uint64_t)(v*v); if(v) nonzero++; }
        }
    }
    struct rusage usage; getrusage(RUSAGE_SELF,&usage);
    qsort(times,MEASURE,sizeof(times[0]),compare);
    double rms=sqrt((double)sumsq/(MEASURE*512.0));
    printf("%s blocks=%u median_us=%.2f p95_us=%.2f p99_us=%.2f max_us=%.2f over_budget=%u peak_rss_kib=%ld rms=%.1f nonzero_samples=%llu A_on=%u A_off=%u B_on=%u B_off=%u A_max=%u B_max=%u A_full_blocks=%u B_full_blocks=%u\n",name,MEASURE,times[MEASURE/2]/1000.,times[(MEASURE*95+99)/100-1]/1000.,times[(MEASURE*99+99)/100-1]/1000.,times[MEASURE-1]/1000.,over,usage.ru_maxrss,rms,(unsigned long long)nonzero,counts.on[0],counts.off[0],counts.on[1],counts.off[1],max_held[0],max_held[1],full_blocks[0],full_blocks[1]);
    fflush(stdout);
    int ok=(!a&&!b) ? !nonzero : (rms>10 && nonzero>MEASURE && (!a || (counts.on[0]>32 && max_held[0]==4 && full_blocks[0]>1000)) && (!b || (counts.on[1]>16 && max_held[1]==2 && full_blocks[1]>1000)));
    adapter_stop(); if(!ok) { fprintf(stderr,"workload check failed: %s\n",name); exit(1); }
}
int main(int argc, char **argv) {
    const char *names[]={"silence","juno","dx7","both"};
    printf("AMY offline compute benchmark: 44100 Hz, 256 frames, budget %.2f us; warmup %u, measured %u blocks per workload\n",NANOSECONDS_PER_BLOCK/1000.,WARMUP,MEASURE); fflush(stdout);
    int first=0, end=4;
    if(argc==2) { first=-1; for(int i=0;i<4;i++) if(!strcmp(argv[1],names[i])) first=i;
        if(first<0) { fprintf(stderr,"usage: %s [silence|juno|dx7|both]\n",argv[0]); return 2; }
        end=first+1;
    } else if(argc!=1) return 2;
    for(int i=first;i<end;i++) { pid_t pid=fork(); if(pid<0) { perror("fork"); return 1; } if(!pid) { run(names[i],i==1 || i==3,i==2 || i==3); return 0; }
        int status; if(waitpid(pid,&status,0)<0 || !WIFEXITED(status) || WEXITSTATUS(status)) return 1;
    }
    return 0;
}
