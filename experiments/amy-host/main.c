#include "amy.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <sys/resource.h>

void delay_ms(uint32_t ms) { (void)ms; }
void amy_platform_init(void) {}
void amy_platform_deinit(void) {}
void amy_update_tasks(void) {}
size_t amy_i2s_write(const uint8_t *p, size_t n) { (void)p; (void)n; return 0; }
int16_t *amy_render_audio(void) { return NULL; }
/* The host never asks AMY to drive an audio device. */
static void send(const char *s) { amy_add_message((char *)s); }
static void start(int bvoices) {
    amy_config_t c = amy_default_config();
    c.features.chorus = c.features.reverb = c.features.echo = 0;
    c.platform.multicore = c.platform.multithread = 0;
    c.max_oscs = 128; c.max_voices = 16; c.max_synths = 4; c.max_buses = 1;
    amy_start(c);
    send("i0iv4K1Z"); send(bvoices == 2 ? "i1iv2K129Z" : "i1iv4K129Z");
    for (int i=0; i<16; ++i) amy_simple_fill_buffer();
}
static void put32(FILE *f, uint32_t x) { for(int i=0;i<4;i++) fputc((x>>(8*i))&255,f); }
static void put16(FILE *f, uint16_t x) { fputc(x&255,f); fputc(x>>8,f); }
static void header(FILE *f, unsigned frames) {
    fwrite("RIFF",1,4,f); put32(f,36+frames*4); fwrite("WAVEfmt ",1,8,f); put32(f,16); put16(f,1); put16(f,2); put32(f,44100); put32(f,176400); put16(f,4); put16(f,16); fwrite("data",1,4,f); put32(f,frames*4);
}
#define BLOCKS 1378
static int16_t *render(int mode) {
    int16_t *out = calloc((size_t)BLOCKS*256*2,sizeof(*out)); if(!out) exit(2);
    start(2);
    for(int b=0;b<BLOCKS;b++) {
        if (mode != 1 && b==20) { send("i0n48l0.5Z"); send("i0n52l0.5Z"); send("i0n55l0.5Z"); }
        if (mode != 0) {
            if(b==120) send("i1n72l0.5Z");
            if(b==200) send("i1n76l0.5Z");
            if(b==250 && mode != 3) send("i1n79l0.5Z"); /* third note steals at two voices */
            if(b==300) send("i1n76l0Z");
            if(b==350) send("i1l0Z");
            if(b==450) send("i1K130Z");
            if(b==550) send("i1n67l0.5Z");
            if(b==650) send("i1l0Z");
        }
        if(b==850 && mode != 1) send("i0l0Z");
        if(b==750 && mode == 2) send("S131072Z");
        memcpy(out+(size_t)b*512,amy_simple_fill_buffer(),512*sizeof(int16_t));
    }
    amy_stop(); return out;
}
static double rms(const int16_t *x,int from,int to) {
    double s=0; size_t n=0; for(int i=from*512;i<to*512;i++){ double v=x[i]; s+=v*v; n++; } return sqrt(s/n);
}
static double diff(const int16_t *a,const int16_t *b,int from,int to) {
    double s=0; size_t n=0; for(int i=from*512;i<to*512;i++){ double v=(double)a[i]-b[i]; s+=v*v; n++; } return sqrt(s/n);
}
static double now(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec+t.tv_nsec*1e-9; }
static void bench(int notes) {
    start(4); char msg[80];
    for(int n=0;n<notes;n++){ snprintf(msg,sizeof(msg),"i%dn%dl0.5Z",n%2,48+n*2); send(msg); }
    for(int i=0;i<256;i++) amy_simple_fill_buffer();
    double t=now(); for(int i=0;i<2000;i++) amy_simple_fill_buffer(); t=(now()-t)*1e6/2000;
    printf("requested %d notes: %.2f us/block (A four voices, B four voices)\n",notes,t); amy_stop();
}
int main(int argc,char **argv) {
    if(argc!=2) return 2;
    int16_t *a=render(0), *b=render(1), *both=render(2), *no_steal=render(3);
    printf("RMS A held %.1f; B notes %.1f; both %.1f\n",rms(a,500,530),rms(b,200,300),rms(both,200,300));
    printf("A vs combined after B patch change, before next B note: difference RMS %.3f (A RMS %.1f)\n",diff(a,both,500,530),rms(a,500,530));
    printf("A reference during global reset %.1f; combined after global reset RMS %.3f\n",rms(a,800,830),rms(both,800,830));
    printf("B stop before patch: A difference RMS %.3f; B residual RMS %.3f\n",diff(a,both,420,440),rms(b,420,440));
    printf("Third FM note changes audio vs two-note reference: difference RMS %.1f\n",diff(both,no_steal,260,290));
    printf("Steal window combined minus A RMS %.1f; B isolated RMS %.1f\n",diff(a,both,260,290),rms(b,260,290));
    for (int part=0; part<2; ++part) { const int16_t *x=part?b:a; int requested=(part?120:20)*256, first=-1; for(int i=requested;i<BLOCKS*256;i++) if(x[2*i] || x[2*i+1]) { first=i; break; } printf("%s requested frame %d, observed first nonzero frame %d (offset %d)\n",part?"B":"A",requested,first,first-requested); }
    FILE *f=fopen(argv[1],"wb"); if(!f) return 2; header(f,3*BLOCKS*256);
    fwrite(a,sizeof(*a),(size_t)BLOCKS*512,f); fwrite(b,sizeof(*b),(size_t)BLOCKS*512,f); fwrite(both,sizeof(*both),(size_t)BLOCKS*512,f); /* Standard cue points and labels make the three sections navigable in editors. */
    fwrite("cue ",1,4,f); put32(f,76); put32(f,3);
    for (unsigned i=0;i<3;i++) { put32(f,i+1); put32(f,i*BLOCKS*256); fwrite("data",1,4,f); put32(f,0); put32(f,0); put32(f,i*BLOCKS*256); }
    const char *labels[]={"A alone: Juno 1", "B alone: DX7 129 then 130", "A + B: global panic"};
    long list=ftell(f); fwrite("LIST",1,4,f); put32(f,0); fwrite("adtl",1,4,f);
    for(unsigned i=0;i<3;i++) { unsigned len=(unsigned)strlen(labels[i])+1; fwrite("labl",1,4,f); put32(f,4+len); put32(f,i+1); fwrite(labels[i],1,len,f); if ((4+len)&1) fputc(0,f); }
    long end=ftell(f); fseek(f,list+4,SEEK_SET); put32(f,(uint32_t)(end-list-8)); fseek(f,4,SEEK_SET); put32(f,(uint32_t)(end-8)); fclose(f);
    int ok=rms(a,500,530)>10 && rms(b,200,300)>10 && diff(a,both,500,530)<1 && rms(a,800,830)>10 && rms(both,800,830)<1 && diff(a,both,420,440)<1 && rms(b,260,290)>10 && diff(both,no_steal,260,290)>10;
    bench(0); bench(1); bench(4); bench(8);
    struct rusage usage; getrusage(RUSAGE_SELF,&usage); printf("peak RSS %ld KiB\n",usage.ru_maxrss);
    free(a); free(b); free(both); free(no_steal); if(!ok) { fprintf(stderr,"audio checks failed\n"); return 1; } return 0;
}
