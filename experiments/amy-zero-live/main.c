#define _POSIX_C_SOURCE 200809L
#define MA_ENABLE_ONLY_SPECIFIC_BACKENDS
#define MA_ENABLE_PULSEAUDIO
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_NODE_GRAPH
#define MA_NO_GENERATION
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#include "keys.h"
#include "phrase.h"
#include "adapter.h"
#include <linux/fb.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <dirent.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define QCAP 128
static volatile sig_atomic_t quit;
static void signal_quit(int sig) { (void)sig; quit=1; }
typedef struct { pthread_mutex_t lock; ZeroKeys keys; Phrase phrase; Event q[QCAP]; unsigned rd,wr,over; uint64_t frame,blocks,callbacks,nonzero,loop_nonzero,layer_nonzero,render_max_ns,delivery_max_ns; int16_t pcm[512]; unsigned pos; int smoke, stage; } App;
static uint64_t now(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec; }
static void synth(void *ctx,Event e){ (void)ctx; adapter_event(e); }
/* Caller holds lock. Overflow discards pending events and clears the key state. */
static void emit(void *ctx,Event e){ App *a=ctx; if(a->wr-a->rd==QCAP) { a->rd=a->wr=0; a->over++; memset(a->keys.input.keys,0,sizeof(a->keys.input.keys)); a->q[a->wr++]=(Event){PANIC,0,0}; } else a->q[a->wr++%QCAP]=e; }
static void simulated(App *a){ uint64_t f=a->frame;
 if(a->stage==0 && f>=22050){ zero_keys_event(&a->keys,EV_KEY,KEY_5,1); zero_keys_event(&a->keys,EV_KEY,KEY_Z,1); zero_keys_event(&a->keys,EV_KEY,KEY_B,1); zero_keys_event(&a->keys,EV_KEY,KEY_Q,1); zero_keys_event(&a->keys,EV_KEY,KEY_E,1); a->stage++; }
 if(a->stage==1 && f>=44100){ zero_keys_event(&a->keys,EV_KEY,KEY_Z,0); zero_keys_event(&a->keys,EV_KEY,KEY_B,0); zero_keys_event(&a->keys,EV_KEY,KEY_Q,0); zero_keys_event(&a->keys,EV_KEY,KEY_E,0); a->stage++; }
 if(a->stage==2 && f>=66150){ zero_keys_event(&a->keys,EV_KEY,KEY_X,1); zero_keys_event(&a->keys,EV_KEY,KEY_N,1); zero_keys_event(&a->keys,EV_KEY,KEY_W,1); zero_keys_event(&a->keys,EV_KEY,KEY_R,1); a->stage++; }
 if(a->stage==3 && f>=88200){ zero_keys_event(&a->keys,EV_KEY,KEY_X,0); zero_keys_event(&a->keys,EV_KEY,KEY_N,0); zero_keys_event(&a->keys,EV_KEY,KEY_W,0); zero_keys_event(&a->keys,EV_KEY,KEY_R,0); a->stage++; }
 if(a->stage==4 && f>=209475){ zero_keys_event(&a->keys,EV_KEY,KEY_2,1); zero_keys_event(&a->keys,EV_KEY,KEY_W,1); zero_keys_event(&a->keys,EV_KEY,KEY_E,1); a->stage++; }
 if(a->stage==5 && f>=220500){ zero_keys_event(&a->keys,EV_KEY,KEY_8,1); a->stage++; }
 if(a->stage==6 && f>=308700){ zero_keys_event(&a->keys,EV_KEY,KEY_5,1); a->stage++; }
 if(a->stage==7 && f>=386000){ zero_keys_event(&a->keys,EV_KEY,KEY_W,1); zero_keys_event(&a->keys,EV_KEY,KEY_E,1); a->stage++; }
 if(a->stage==8 && f>=397000){ zero_keys_event(&a->keys,EV_KEY,KEY_W,0); zero_keys_event(&a->keys,EV_KEY,KEY_E,0); a->stage++; }
 if(a->stage==9 && a->phrase.seq[0][60] && a->phrase.seq[1][68]){
    zero_keys_event(&a->keys,EV_KEY,KEY_ENTER,1);
    zero_keys_event(&a->keys,EV_KEY,KEY_4,1);
    zero_keys_event(&a->keys,EV_KEY,KEY_8,1);
    a->stage++;
 }
 if(a->stage==10 && f>=600000 && a->phrase.bpm==125 && a->phrase.effective[1]==55){
    zero_keys_event(&a->keys,EV_KEY,KEY_0,1);
    a->stage++;
 }
}
static void demo_smoke(App *a)
{
    if (a->stage==0) {
        zero_keys_event(&a->keys,EV_KEY,KEY_ENTER,1);
        zero_keys_event(&a->keys,EV_KEY,KEY_SPACE,1);
        zero_keys_event(&a->keys,EV_KEY,KEY_SPACE,0);
        zero_keys_event(&a->keys,EV_KEY,KEY_SPACE,1);
        zero_keys_event(&a->keys,EV_KEY,KEY_SPACE,0);
        zero_keys_event(&a->keys,EV_KEY,KEY_ENTER,1);
        zero_keys_event(&a->keys,EV_KEY,KEY_6,1);
        ++a->stage;
    } else if (a->stage==1 && a->frame>=44100 && a->phrase.playing && a->phrase.count==44) {
        zero_keys_event(&a->keys,EV_KEY,KEY_ENTER,1);
        zero_keys_event(&a->keys,EV_KEY,KEY_6,1);
        zero_keys_event(&a->keys,EV_KEY,KEY_6,1);
        ++a->stage;
    } else if (a->stage==2 && a->frame>=88200 &&
               a->phrase.effective[0]==60 && a->phrase.effective[1]==50) {
        zero_keys_event(&a->keys,EV_KEY,KEY_2,1);
        zero_keys_event(&a->keys,EV_KEY,KEY_9,1);
        ++a->stage;
    } else if (a->stage==3 && a->frame>=220500 && a->phrase.effective[1]==60) {
        zero_keys_event(&a->keys,EV_KEY,KEY_0,1);
        ++a->stage;
    }
}
static void audio(ma_device *d,void *output,const void *input,ma_uint32 frames){ (void)input; App *a=d->pUserData; int16_t *out=output; uint64_t t=now();
 pthread_mutex_lock(&a->lock);
 for(unsigned i=0;i<frames;i++) { if(a->pos==256){ uint64_t begin=now(); phrase_advance(&a->phrase,a->frame); if(a->smoke==2) demo_smoke(a); else if(a->smoke) simulated(a); while(a->rd!=a->wr) phrase_event(&a->phrase,a->q[a->rd++%QCAP]); phrase_tick(&a->phrase,a->frame); memcpy(a->pcm,adapter_block(),sizeof(a->pcm)); a->frame+=256; a->blocks++; a->pos=0; uint64_t elapsed=now()-begin; if(elapsed>a->render_max_ns)a->render_max_ns=elapsed; }
  out[2*i]=a->pcm[2*a->pos]; out[2*i+1]=a->pcm[2*a->pos+1]; if(out[2*i]||out[2*i+1]) { a->nonzero++; if(a->frame>=198450 && a->frame<209475) a->loop_nonzero++; if(a->frame>=209475 && a->frame<220500) a->layer_nonzero++; } a->pos++; }
 a->callbacks++; uint64_t elapsed=now()-t; if(elapsed>a->delivery_max_ns)a->delivery_max_ns=elapsed; pthread_mutex_unlock(&a->lock);
}
static int keyboard(void){ DIR *dir=opendir("/dev/input"); if(!dir)return -1; struct dirent *e; int fd=-1; while((e=readdir(dir))){ if(strncmp(e->d_name,"event",5))continue; char path[256],name[128]={0}; snprintf(path,sizeof(path),"/dev/input/%.200s",e->d_name); int f=open(path,O_RDONLY|O_NONBLOCK|O_CLOEXEC); if(f<0)continue; if(ioctl(f,EVIOCGNAME(sizeof(name)),name)>=0 && strstr(name,"tca8418")){ fd=f; fprintf(stderr,"keyboard %s %s\n",path,name); break; } close(f); } closedir(dir); return fd; }
typedef struct { int fd; struct fb_var_screeninfo v; struct fb_fix_screeninfo f; unsigned char *map; size_t size; } Screen;
static int screen_open(Screen *s){ s->fd=open("/dev/fb0",O_RDWR|O_CLOEXEC); if(s->fd<0)return -1; if(ioctl(s->fd,FBIOGET_VSCREENINFO,&s->v)||ioctl(s->fd,FBIOGET_FSCREENINFO,&s->f))return -1; s->size=s->f.smem_len; s->map=mmap(0,s->size,PROT_READ|PROT_WRITE,MAP_SHARED,s->fd,0); if(s->map==MAP_FAILED)return -1; if(s->v.bits_per_pixel!=16 && s->v.bits_per_pixel!=32)return -1; return 0; }
/* Five columns, seven rows, uppercase ASCII. */
static const char *glyph(char c){ switch(c){
#define G(C,S) case C:return S
G('A',"01110100011000111111100011000110001"); G('B',"11110100011000111110100011000111110"); G('C',"01111100001000010000100001000001111"); G('D',"11110100011000110001100011000111110"); G('E',"11111100001000011110100001000011111"); G('F',"11111100001000011110100001000010000"); G('G',"01111100001000010111100011000101111"); G('H',"10001100011000111111100011000110001"); G('I',"11111001000010000100001000010011111"); G('J',"00111000100001000010100101001001100"); G('K',"10001100101010011000101001001010001"); G('L',"10000100001000010000100001000011111"); G('M',"10001110111010110101100011000110001"); G('N',"10001110011010110011100011000110001"); G('O',"01110100011000110001100011000101110"); G('P',"11110100011000111110100001000010000"); G('Q',"01110100011000110001101011001001101"); G('R',"11110100011000111110101001001010001"); G('S',"01111100001000001110000010000111110"); G('T',"11111001000010000100001000010000100"); G('U',"10001100011000110001100011000101110"); G('V',"10001100011000110001100010101000100"); G('W',"10001100011000110101101011101110001"); G('X',"10001100010101000100010101000110001"); G('Y',"10001100010101000100001000010000100"); G('Z',"11111000010001000100010001000011111");
G('0',"01110100011001110101110011000101110"); G('1',"00100011000010000100001000010001110"); G('2',"01110100010000100010001000100011111"); G('3',"11110000010000101110000010000111110"); G('4',"00010001100101010010111110001000010"); G('5',"11111100001000011110000010000111110"); G('6',"01110100001000011110100011000101110"); G('7',"11111000010001000100010000100001000"); G('8',"01110100011000101110100011000101110"); G('9',"01110100011000101111000010000101110"); G('-',"00000000000000011111000000000000000"); G(':',"00000001000010000000001000010000000"); G('/',"00001000100001000100010001000010000"); default:return "00000000000000000000000000000000000";
#undef G
} }
static void pixel(Screen *s,int x,int y,int on){ if(x<0||y<0||x>=(int)s->v.xres||y>=(int)s->v.yres)return; unsigned bytes=s->v.bits_per_pixel/8; size_t off=(size_t)(y+s->v.yoffset)*s->f.line_length+(x+s->v.xoffset)*bytes; if(off+bytes>s->size)return; unsigned val=on?(((1u<<s->v.red.length)-1)<<s->v.red.offset)|(((1u<<s->v.green.length)-1)<<s->v.green.offset)|(((1u<<s->v.blue.length)-1)<<s->v.blue.offset):0; memcpy(s->map+off,&val,bytes); }
static void line(Screen *s,int y,const char *str){ for(int x=0;*str;str++,x+=12){ const char *g=glyph(*str); for(int j=0;j<7;j++)for(int i=0;i<5;i++)for(int dy=0;dy<2;dy++)for(int dx=0;dx<2;dx++)pixel(s,x+i*2+dx,y+j*2+dy,g[j*5+i]=='1'); } }
static void screen_draw(Screen *s, App *a)
{
    static const char *states[] = {"STOP","ARMED","RECORD","PLAY"};
    char text[40];
    pthread_mutex_lock(&a->lock);
    int part = a->keys.input.part, octave = a->keys.input.octave;
    int bpm = a->phrase.bpm, song = a->phrase.song_swing;
    int setting = a->phrase.swing[part], swing = a->phrase.effective[part];
    unsigned beat = phrase_beat(&a->phrase);
    PhraseState status = phrase_state(&a->phrase,part);
    bool timing = a->keys.timing, confirm = a->keys.demo_confirm;
    bool playing = a->phrase.playing;
    pthread_mutex_unlock(&a->lock);
    memset(s->map,0,s->size);
    snprintf(text,sizeof text,"AMY LAB %c OCT %d BPM %d",'A'+part,octave,bpm);
    line(s,0,text);
    snprintf(text,sizeof text,"%s BAR %u BEAT %u",states[status],beat/4+1,beat%4+1);
    line(s,21,text);
    snprintf(text,sizeof text,"%s %d SONG %d",setting ? "OVERRIDE" : "INHERIT",swing,song);
    line(s,42,text);
    if (timing) {
        line(s,63,"1/2 TRACK 3/4 BPM");
        line(s,84,"5/6 SONG SWING");
        line(s,105,"7/8 TRACK SWING");
        line(s,126,playing ? "STOP FOR TIMING DEMO" : confirm ? "SPACE REPLACE TAKE" : "SPACE TIMING DEMO");
        line(s,147,"9 INHERIT 0 QUIT ENTER");
    } else {
        line(s,63,"1/2 TRACK 3/4 OCT");
        line(s,84,"5 ARM 6 PLAY 7 CLEAR");
        line(s,105,"8 STOP 9 PANIC 0 QUIT");
        line(s,126,"NOTES ZXCVBNMQWERTYUIOP");
        line(s,147,"ENTER TIMING CONTROLS");
    }
}
int main(int argc,char **argv){ App a={0}; a.pos=256; a.smoke=argc>1&&!strcmp(argv[1],"--demo-smoke") ? 2 : argc>1&&!strcmp(argv[1],"--smoke"); int startup=argc>1&&!strcmp(argv[1],"--startup-test"); pthread_mutex_init(&a.lock,0); zero_keys_init(&a.keys,emit,&a); phrase_init(&a.phrase,synth,0); signal(SIGINT,signal_quit); signal(SIGTERM,signal_quit);
 int kb=keyboard(); if(kb<0){perror("tca8418 keyboard");return 1;} Screen screen={.fd=-1}; if(screen_open(&screen)){perror("framebuffer");close(kb);return 1;}
 adapter_start(); ma_context context; ma_backend backend=ma_backend_pulseaudio; ma_context_config cc=ma_context_config_init(); cc.pulse.pApplicationName="AMY Lab"; ma_result result=ma_context_init(&backend,1,&cc,&context); if(result!=MA_SUCCESS){fprintf(stderr,"context %s\n",ma_result_description(result));return 1;}
 ma_device_config config=ma_device_config_init(ma_device_type_playback); config.sampleRate=44100; config.playback.format=ma_format_s16; config.playback.channels=2; config.periodSizeInFrames=256; config.periods=3; config.dataCallback=audio; config.pUserData=&a; ma_device device; result=ma_device_init(&context,&config,&device); if(result!=MA_SUCCESS){fprintf(stderr,"device %s\n",ma_result_description(result));return 1;}
 fprintf(stderr,"audio backend=pulseaudio default_sink internal_rate=%u internal_channels=%u period=%u periods=%u AMY_block=256\n",device.playback.internalSampleRate,device.playback.internalChannels,device.playback.internalPeriodSizeInFrames,device.playback.internalPeriods);
 if(ma_device_start(&device)!=MA_SUCCESS){fprintf(stderr,"audio start failed\n");return 1;} uint64_t begin=now(); while(!quit){ struct input_event ev; while(read(kb,&ev,sizeof ev)==sizeof ev){ pthread_mutex_lock(&a.lock); zero_keys_event(&a.keys,ev.type,ev.code,ev.value); pthread_mutex_unlock(&a.lock); } screen_draw(&screen,&a); pthread_mutex_lock(&a.lock); int done=a.keys.quit; pthread_mutex_unlock(&a.lock); if(done || (startup && now()-begin>2000000000ull))break; struct timespec delay={0,50000000}; nanosleep(&delay,0); }
 ma_device_uninit(&device); struct rusage ru; getrusage(RUSAGE_SELF,&ru); fprintf(stderr,"callbacks=%llu blocks=%llu frames=%llu nonzero_frames=%llu loop_nonzero=%llu layer_nonzero=%llu render_max_us=%.2f callback_max_us=%.2f queue_overflows=%u rss_kib=%ld cpu_user_s=%.3f cpu_system_s=%.3f backend_underruns=unavailable smoke_stage=%d bpm=%d track_B_swing=%d\n",(unsigned long long)a.callbacks,(unsigned long long)a.blocks,(unsigned long long)a.frame,(unsigned long long)a.nonzero,(unsigned long long)a.loop_nonzero,(unsigned long long)a.layer_nonzero,a.render_max_ns/1000.,a.delivery_max_ns/1000.,a.over,ru.ru_maxrss,ru.ru_utime.tv_sec+ru.ru_utime.tv_usec/1e6,ru.ru_stime.tv_sec+ru.ru_stime.tv_usec/1e6,a.stage,a.phrase.bpm,a.phrase.effective[1]); adapter_stop(); ma_context_uninit(&context); munmap(screen.map,screen.size); close(screen.fd); close(kb); return a.smoke && (!a.loop_nonzero || !a.layer_nonzero || a.stage<(a.smoke==2 ? 4 : 11) || a.over) ? 1:0; }
