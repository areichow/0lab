#include "input.h"
#include "adapter.h"
#include "phrase.h"
#include <SDL.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CAPACITY 128
#define BLOCK 256
typedef struct {
    SDL_AudioDeviceID device; Input input; Phrase phrase;
    Event queue[CAPACITY]; unsigned read, write, overflows;
    int16_t block[BLOCK*2]; unsigned pos;
    unsigned long callbacks, late, frames, capture_errors;
    int16_t *capture; size_t capture_len, capture_capacity;
    uint64_t rendered; int test_phrase, test_reference, test_stage;
} App;
static void emit(void *ctx, Event event) {
    App *a=ctx; SDL_LockAudioDevice(a->device);
    if(a->write-a->read == CAPACITY) {
        a->read=a->write=0; a->overflows++;
        for(int k=0;k<24;k++) a->input.keys[k].down=false;
        a->queue[a->write++]=(Event){PANIC,0,0};
    } else a->queue[a->write++ % CAPACITY]=event;
    SDL_UnlockAudioDevice(a->device);
}
static void synth_event(void *ctx, Event e) { (void)ctx; adapter_event(e); }
static void test_events(App *a) {
    Phrase *p=&a->phrase; uint64_t f=a->rendered;
    if(a->test_stage==0) {
        phrase_event(p,(Event){ARM_RECORD,0,0});
        phrase_event(p,(Event){NOTE_ON,0,60}); phrase_event(p,(Event){NOTE_ON,0,64}); phrase_event(p,(Event){NOTE_ON,0,67}); a->test_stage++;
    }
    if(a->test_stage==1 && f>=PHRASE_BEAT) {
        phrase_event(p,(Event){NOTE_OFF,0,60}); phrase_event(p,(Event){NOTE_OFF,0,64}); phrase_event(p,(Event){NOTE_OFF,0,67}); a->test_stage++;
    }
    if(a->test_stage==2 && f>=PHRASE_LOOP+11025) { if(!a->test_reference) phrase_event(p,(Event){NOTE_ON,1,72}); a->test_stage++; }
    if(a->test_stage==3 && f>=PHRASE_LOOP+20000) { if(!a->test_reference) phrase_event(p,(Event){NOTE_OFF,1,72}); a->test_stage++; }
}
static void callback(void *ctx, Uint8 *stream, int len) {
    App *a=ctx; Uint64 begin=SDL_GetPerformanceCounter(); int16_t *out=(int16_t *)stream; int frames=len/4;
    for(int n=0;n<frames;n++) {
        if(a->pos==BLOCK) {
            a->phrase.frame=a->rendered;
            while(a->read!=a->write) phrase_event(&a->phrase,a->queue[a->read++ % CAPACITY]);
            if(a->test_phrase) test_events(a);
            phrase_tick(&a->phrase,a->rendered);
            memcpy(a->block,adapter_block(),sizeof a->block); a->pos=0; a->rendered+=BLOCK;
        }
        out[n*2]=a->block[a->pos*2]; out[n*2+1]=a->block[a->pos*2+1]; a->pos++;
    }
    if(a->capture) {
        size_t bytes=(size_t)len;
        if(a->capture_len+bytes<=a->capture_capacity) { memcpy((char *)a->capture+a->capture_len,stream,bytes); a->capture_len+=bytes; }
        else a->capture_errors++;
    }
    a->callbacks++; a->frames+=(unsigned)frames;
    double elapsed=(double)(SDL_GetPerformanceCounter()-begin)/SDL_GetPerformanceFrequency();
    if(elapsed>(double)frames/44100.0) a->late++;
}
static int key_index(SDL_Scancode s) {
    static const SDL_Scancode keys[]={SDL_SCANCODE_Z,SDL_SCANCODE_X,SDL_SCANCODE_C,SDL_SCANCODE_V,SDL_SCANCODE_B,SDL_SCANCODE_N,SDL_SCANCODE_M,SDL_SCANCODE_COMMA,SDL_SCANCODE_PERIOD,SDL_SCANCODE_SLASH,SDL_SCANCODE_Q,SDL_SCANCODE_W,SDL_SCANCODE_E,SDL_SCANCODE_R,SDL_SCANCODE_T,SDL_SCANCODE_Y,SDL_SCANCODE_U,SDL_SCANCODE_I,SDL_SCANCODE_O,SDL_SCANCODE_P};
    for(int i=0;i<20;i++) if(keys[i]==s) return i;
    return -1;
}
static void text(SDL_Renderer *r, FT_Face face, int x, int y, const char *s) {
    for(;*s;s++) { if(FT_Load_Char(face,(unsigned char)*s,FT_LOAD_RENDER)) continue; FT_GlyphSlot g=face->glyph;
        SDL_SetRenderDrawColor(r,225,235,225,255);
        for(unsigned row=0;row<g->bitmap.rows;row++) for(unsigned col=0;col<g->bitmap.width;col++) if(g->bitmap.buffer[row*g->bitmap.pitch+col]>100) SDL_RenderDrawPoint(r,x+g->bitmap_left+(int)col,y-g->bitmap_top+(int)row);
        x+=(int)(g->advance.x>>6);
    }
}
static void display(SDL_Renderer *r, FT_Face font, Input *in, PhraseState state, unsigned beat, unsigned dropped) {
    SDL_SetRenderDrawColor(r,17,26,26,255); SDL_RenderClear(r); char line[512];
    text(r,font,20,35,"ZEROACID / AMY LIVE");
    snprintf(line,sizeof line,"PART %c   PATCH %s   OCTAVE %d",'A'+in->part,in->part?"129 DX7":"1 JUNO",in->octave); text(r,font,20,70,line);
    text(r,font,20,105,"1 / 2: PART     UP / DOWN: OCTAVE");
    text(r,font,20,135,"SPACE: STOP PART     ESC: PANIC");
    text(r,font,20,175,"CHROMATIC KEYS (LEFT TO RIGHT):");
    const char *keys="ZXCVBNM,./QWERTYUIOP";
    for(int row=0;row<2;row++) { size_t at=0; line[0]=0;
        for(int col=0;col<10;col++) { int index=row*10+col, note=12*(in->octave+1)+index;
            at+=(size_t)snprintf(line+at,sizeof line-at,"%c:%d ",keys[index],note); }
        text(r,font,20,205+row*30,line);
    }
    const char *names[]={"STOPPED","ARMED","RECORDING","PLAYING"};
    snprintf(line,sizeof line,"F1: RECORD   ENTER: PLAY/STOP   BACKSPACE: CLEAR"); text(r,font,20,270,line);
    snprintf(line,sizeof line,"%s   BAR %u BEAT %u   DROPPED %u",names[state],beat/4+1,beat%4+1,dropped); text(r,font,20,300,line);
    strcpy(line,"HELD: "); size_t used=strlen(line);
    for(int k=0;k<20;k++) if(in->keys[k].down && used<sizeof line-24) used+=(size_t)snprintf(line+used,sizeof line-used,"%c:%d ",'A'+in->keys[k].part,in->keys[k].note);
    text(r,font,20,335,line); text(r,font,20,370,"CLOSE WINDOW TO QUIT"); SDL_RenderPresent(r);
}
int main(int argc,char **argv) {
    int test=argc==3 && (!strcmp(argv[1],"--capture-test") || !strcmp(argv[1],"--phrase-test") || !strcmp(argv[1],"--phrase-reference"));
    App a={0}; a.pos=BLOCK; a.test_phrase=test && strcmp(argv[1],"--capture-test"); a.test_reference=test && !strcmp(argv[1],"--phrase-reference");
    if(SDL_Init(SDL_INIT_AUDIO | (test?SDL_INIT_TIMER:SDL_INIT_VIDEO))<0) { fprintf(stderr,"SDL init: %s\n",SDL_GetError()); return 1; }
    adapter_start(); input_init(&a.input,emit,&a); phrase_init(&a.phrase,synth_event,NULL);
    SDL_AudioSpec want={0},got={0}; want.freq=44100; want.format=AUDIO_S16SYS; want.channels=2; want.samples=256; want.callback=callback; want.userdata=&a;
    a.device=SDL_OpenAudioDevice(NULL,0,&want,&got,0);
    if(!a.device) { fprintf(stderr,"audio open: %s\n",SDL_GetError()); adapter_stop(); SDL_Quit(); return 1; }
    if(test) { a.capture_capacity=44100u*4u*14u; a.capture=malloc(a.capture_capacity);
        if(!a.capture) { SDL_CloseAudioDevice(a.device); adapter_stop(); SDL_Quit(); return 1; }
    }
    SDL_Window *window=NULL; SDL_Renderer *renderer=NULL; FT_Library ft=NULL; FT_Face face=NULL;
    if(!test) {
        const char *font=getenv("AMY_LIVE_FONT"); if(!font) font="/usr/share/fonts/noto/NotoSansMono-Regular.ttf";
        if(FT_Init_FreeType(&ft) || FT_New_Face(ft,font,0,&face)) { fprintf(stderr,"Cannot load font %s; set AMY_LIVE_FONT\n",font); goto fail; }
        FT_Set_Pixel_Sizes(face,0,18);
        window=SDL_CreateWindow("ZeroAcid AMY Live",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,850,390,0);
        if(!window || !(renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_SOFTWARE))) { fprintf(stderr,"window: %s\n",SDL_GetError()); goto fail; }
    }
    printf("SDL audio %s: %d Hz, %u frames\n",SDL_GetCurrentAudioDriver(),got.freq,got.samples);
    SDL_PauseAudioDevice(a.device,0);
    if(test) {
        if(a.test_phrase) SDL_Delay(6000);
        else { for(int n=0;n<100;n++) { input_key(&a.input,n%3,true,false); a.input.part=1; input_key(&a.input,10+n%2,true,false); SDL_Delay(50); input_key(&a.input,10+n%2,false,false); a.input.part=0; input_key(&a.input,n%3,false,false); SDL_Delay(50); } input_panic(&a.input); SDL_Delay(100); }
    } else {
        int running=1; while(running) { SDL_Event e; while(SDL_PollEvent(&e)) {
            if(e.type==SDL_QUIT) running=0;
            if(e.type==SDL_WINDOWEVENT && e.window.event==SDL_WINDOWEVENT_FOCUS_LOST) input_panic(&a.input);
            if(e.type==SDL_KEYDOWN || e.type==SDL_KEYUP) { int down=e.type==SDL_KEYDOWN; SDL_Scancode k=e.key.keysym.scancode; int idx=key_index(k);
                if(idx>=0) input_key(&a.input,idx,down,e.key.repeat);
                else if(down && !e.key.repeat) { if(k==SDL_SCANCODE_1) a.input.part=0; else if(k==SDL_SCANCODE_2) a.input.part=1; else if(k==SDL_SCANCODE_UP && a.input.octave<8) a.input.octave++; else if(k==SDL_SCANCODE_DOWN && a.input.octave>0) a.input.octave--; else if(k==SDL_SCANCODE_SPACE) input_stop(&a.input,a.input.part); else if(k==SDL_SCANCODE_ESCAPE) input_panic(&a.input); else if(k==SDL_SCANCODE_F1) emit(&a,(Event){ARM_RECORD,0,0}); else if(k==SDL_SCANCODE_RETURN) emit(&a,(Event){TRANSPORT,0,0}); else if(k==SDL_SCANCODE_BACKSPACE) emit(&a,(Event){CLEAR_PHRASE,0,0}); }
            }
        } SDL_LockAudioDevice(a.device);
            PhraseState state=a.phrase.state; unsigned beat=(state==PH_PLAYING || state==PH_RECORDING)?(unsigned)(((a.phrase.frame-a.phrase.origin)%PHRASE_LOOP)/PHRASE_BEAT):0; unsigned dropped=a.phrase.dropped;
            SDL_UnlockAudioDevice(a.device);
            display(renderer,face,&a.input,state,beat,dropped); SDL_Delay(16); }
        input_panic(&a.input); SDL_Delay(30);
    }
    SDL_CloseAudioDevice(a.device);
    if(a.capture) { FILE *f=fopen(argv[2],"wb"); if(!f) { perror("capture"); a.capture_errors++; }
        else { if(fwrite(a.capture,1,a.capture_len,f)!=a.capture_len) a.capture_errors++; if(fclose(f)) a.capture_errors++; }
        free(a.capture);
    }
    printf("callbacks=%lu frames=%lu callback_deadline_overruns=%lu input_queue_overflows=%u capture_errors=%lu\n",a.callbacks,a.frames,a.late,a.overflows,a.capture_errors);
    if(renderer) SDL_DestroyRenderer(renderer);
    if(window) SDL_DestroyWindow(window);
    if(face) FT_Done_Face(face);
    if(ft) FT_Done_FreeType(ft);
    adapter_stop(); SDL_Quit(); return a.capture_errors ? 1 : 0;
fail:
    if(renderer) SDL_DestroyRenderer(renderer);
    if(window) SDL_DestroyWindow(window);
    if(face) FT_Done_Face(face);
    if(ft) FT_Done_FreeType(ft);
    SDL_CloseAudioDevice(a.device); free(a.capture); adapter_stop(); SDL_Quit(); return 1;
}
