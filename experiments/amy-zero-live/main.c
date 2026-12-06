#define _POSIX_C_SOURCE 200809L
#define MA_ENABLE_ONLY_SPECIFIC_BACKENDS
#define MA_ENABLE_PULSEAUDIO
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_NODE_GRAPH
#define MA_NO_GENERATION
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#include "controls.h"
#include "midi_port.h"
#include "project_file.h"
#include "synth.h"
#include "adapter.h"
#include <linux/fb.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <ctype.h>
#include <errno.h>
#include <poll.h>
#include <dirent.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define QCAP 512
#define BLOCK_LIMIT_NS (PHRASE_BLOCK * 1000000000ull / 44100)

typedef enum { INPUT_KEY, INPUT_MIDI, INPUT_MIDI_LOST } InputKind;
typedef struct { InputKind kind; unsigned type, code; int value; } LabInput;

typedef struct {
    pthread_mutex_t lock;
    LabSequencer seq;
    LabControls controls;
    MidiBytesParser midi;
    LabInput queue[QCAP];
    unsigned rd, wr, over, underflows;
    bool pulse_underflows;
    bool recover, pending_load;
    LabProject loaded;
    char loaded_name[21];
    uint64_t frame, blocks, callbacks, nonzero, render_max_ns, render_total_ns;
    uint64_t delivery_max_ns, delivery_total_ns, slow_blocks, midi_bytes;
    int16_t pcm[2 * PHRASE_BLOCK];
    unsigned pos;
} App;

static volatile sig_atomic_t quit;
static void signal_quit(int sig) { (void)sig; quit = 1; }

static uint64_t now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + t.tv_nsec;
}

/* The UI publishes input only. The audio thread owns the sequencer and synth. */
static void enqueue(App *a, LabInput input)
{
    if (a->recover) return;
    if (a->wr - a->rd == QCAP) {
        a->rd = a->wr;
        ++a->over;
        a->recover = true;
        return;
    }
    a->queue[a->wr++ % QCAP] = input;
}

static void apply_inputs(App *a)
{
    if (a->pending_load) {
        lab_controls_release(&a->controls, &a->seq);
        lab_midi_disconnect(&a->seq, &a->midi);
        lab_install(&a->seq, &a->loaded);
        a->controls.saved_revision = a->seq.revision - !a->loaded_name[0];
        strcpy(a->controls.active_name, a->loaded_name);
        a->controls.notice = a->loaded_name[0] ? "Project loaded" : "Timing demo loaded";
        a->pending_load = false;
    }
    if (a->recover) {
        a->seq.recording = a->seq.armed = -1;
        lab_controls_release(&a->controls, &a->seq);
        lab_midi_disconnect(&a->seq, &a->midi);
        a->controls.notice = "Input overflow - reset";
        a->recover = false;
    }
    if (a->controls.request || a->controls.quit) return;
    for (int n = 0; n < 48 && a->rd != a->wr; ++n) {
        LabInput i = a->queue[a->rd++ % QCAP];
        switch (i.kind) {
        case INPUT_KEY: {
            unsigned revision = a->seq.revision;
            lab_controls_key(&a->controls, &a->seq, &a->midi, i.type, i.code, i.value);
            /* Spread potentially costly patch loads over different render blocks. */
            if (revision != a->seq.revision && a->controls.card == CARD_MIX &&
                a->controls.mix_field == 0 && (i.code == KEY_7 || i.code == KEY_8)) return;
            break;
        }
        case INPUT_MIDI:
            ++a->midi_bytes;
            lab_midi_byte(&a->seq, &a->midi, i.value);
            break;
        case INPUT_MIDI_LOST:
            lab_midi_disconnect(&a->seq, &a->midi);
            break;
        }
        if (a->controls.request || a->controls.quit) break;
    }
}

static void audio(ma_device *device, void *output, const void *input, ma_uint32 frames)
{
    (void)input;
    App *a = device->pUserData;
    int16_t *out = output;
    uint64_t begun = now();
    pthread_mutex_lock(&a->lock);
    for (unsigned i = 0; i < frames; ++i, ++a->frame) {
        if (a->pos == PHRASE_BLOCK) {
            uint64_t begin = now();
            lab_advance(&a->seq, a->frame);
            apply_inputs(a);
            lab_dispatch(&a->seq);
            memcpy(a->pcm, adapter_block(), sizeof a->pcm);
            a->pos = 0;
            ++a->blocks;
            uint64_t elapsed = now() - begin;
            a->render_total_ns += elapsed;
            if (elapsed > a->render_max_ns) a->render_max_ns = elapsed;
            if (elapsed > BLOCK_LIMIT_NS) ++a->slow_blocks;
        }
        out[2*i] = a->pcm[2*a->pos];
        out[2*i+1] = a->pcm[2*a->pos+1];
        a->nonzero += out[2*i] || out[2*i+1];
        ++a->pos;
    }
    ++a->callbacks;
    uint64_t elapsed = now() - begun;
    a->delivery_total_ns += elapsed;
    if (elapsed > a->delivery_max_ns) a->delivery_max_ns = elapsed;
    pthread_mutex_unlock(&a->lock);
}

static void pulse_underflow(ma_pa_stream *stream, void *context)
{
    (void)stream;
    App *a = context;
    ++a->underflows;
}

static void monitor_pulse(App *a, ma_device *device)
{
    /* miniaudio owns this Pulse stream. Register before starting its worker. */
    typedef void (*SetUnderflow)(ma_pa_stream *, ma_pa_stream_notify_cb_t, void *);
    SetUnderflow notify = (SetUnderflow)dlsym(device->pContext->pulse.pulseSO,
                                               "pa_stream_set_underflow_callback");
    if (notify && device->pulse.pStreamPlayback) {
        notify(device->pulse.pStreamPlayback, pulse_underflow, a);
        a->pulse_underflows = true;
    }
}

static int keyboard(void){ DIR *dir=opendir("/dev/input"); if(!dir)return -1; struct dirent *e; int fd=-1; while((e=readdir(dir))){ if(strncmp(e->d_name,"event",5))continue; char path[256],name[128]={0}; snprintf(path,sizeof(path),"/dev/input/%.200s",e->d_name); int f=open(path,O_RDONLY|O_NONBLOCK|O_CLOEXEC); if(f<0)continue; if(ioctl(f,EVIOCGNAME(sizeof(name)),name)>=0 && strstr(name,"tca8418")){ fd=f; fprintf(stderr,"keyboard %s %s\n",path,name); break; } close(f); } closedir(dir); return fd; }
typedef struct { int fd; struct fb_var_screeninfo v; struct fb_fix_screeninfo f; unsigned char *map; size_t size; } Screen;
static int screen_open(Screen *s){ s->fd=open("/dev/fb0",O_RDWR|O_CLOEXEC); if(s->fd<0)return -1; if(ioctl(s->fd,FBIOGET_VSCREENINFO,&s->v)||ioctl(s->fd,FBIOGET_FSCREENINFO,&s->f))return -1; s->size=s->f.smem_len; s->map=mmap(0,s->size,PROT_READ|PROT_WRITE,MAP_SHARED,s->fd,0); if(s->map==MAP_FAILED)return -1; if(s->v.bits_per_pixel!=16 && s->v.bits_per_pixel!=32)return -1; return 0; }
/* Five columns, seven rows, uppercase ASCII. */
static const char *glyph(char c){ switch(toupper((unsigned char)c)){
#define G(C,S) case C:return S
G('A',"01110100011000111111100011000110001"); G('B',"11110100011000111110100011000111110"); G('C',"01111100001000010000100001000001111"); G('D',"11110100011000110001100011000111110"); G('E',"11111100001000011110100001000011111"); G('F',"11111100001000011110100001000010000"); G('G',"01111100001000010111100011000101111"); G('H',"10001100011000111111100011000110001"); G('I',"11111001000010000100001000010011111"); G('J',"00111000100001000010100101001001100"); G('K',"10001100101010011000101001001010001"); G('L',"10000100001000010000100001000011111"); G('M',"10001110111010110101100011000110001"); G('N',"10001110011010110011100011000110001"); G('O',"01110100011000110001100011000101110"); G('P',"11110100011000111110100001000010000"); G('Q',"01110100011000110001101011001001101"); G('R',"11110100011000111110101001001010001"); G('S',"01111100001000001110000010000111110"); G('T',"11111001000010000100001000010000100"); G('U',"10001100011000110001100011000101110"); G('V',"10001100011000110001100010101000100"); G('W',"10001100011000110101101011101110001"); G('X',"10001100010101000100010101000110001"); G('Y',"10001100010101000100001000010000100"); G('Z',"11111000010001000100010001000011111");
G('0',"01110100011001110101110011000101110"); G('1',"00100011000010000100001000010001110"); G('2',"01110100010000100010001000100011111"); G('3',"11110000010000101110000010000111110"); G('4',"00010001100101010010111110001000010"); G('5',"11111100001000011110000010000111110"); G('6',"01110100001000011110100011000101110"); G('7',"11111000010001000100010000100001000"); G('8',"01110100011000101110100011000101110"); G('9',"01110100011000101111000010000101110"); G('-',"00000000000000011111000000000000000"); G(':',"00000001000010000000001000010000000"); G('/',"00001000100001000100010001000010000");
G('.',"00000000000000000000000000000000100"); G('+',"00000001000010011111001000010000000");
G('*',"00000101010111011111101110000000000"); G('^',"00100010101000100000000000000000000");
G('>',"10000010000010000010001000100010000"); default:return "00000000000000000000000000000000000";
#undef G
} }
static void pixel(Screen *s,int x,int y,int on){ if(x<0||y<0||x>=(int)s->v.xres||y>=(int)s->v.yres)return; unsigned bytes=s->v.bits_per_pixel/8; size_t off=(size_t)(y+s->v.yoffset)*s->f.line_length+(x+s->v.xoffset)*bytes; if(off+bytes>s->size)return; unsigned val=on?(((1u<<s->v.red.length)-1)<<s->v.red.offset)|(((1u<<s->v.green.length)-1)<<s->v.green.offset)|(((1u<<s->v.blue.length)-1)<<s->v.blue.offset):0; memcpy(s->map+off,&val,bytes); }
static void line(Screen *s,int y,const char *str){ for(int x=0;*str;str++,x+=12){ const char *g=glyph(*str); for(int j=0;j<7;j++)for(int i=0;i<5;i++)for(int dy=0;dy<2;dy++)for(int dx=0;dx<2;dx++)pixel(s,x+i*2+dx,y+j*2+dy,g[j*5+i]=='1'); } }
typedef struct {
    LabProject project;
    LabControls controls;
    int armed, recording, play_step, effective;
    unsigned dropped, revision;
} View;

static void snapshot(App *a, View *v)
{
    pthread_mutex_lock(&a->lock);
    lab_project_copy(&v->project, &a->seq.project);
    v->controls = a->controls;
    v->armed = a->seq.armed;
    v->recording = a->seq.recording;
    int t = a->controls.editor.track;
    v->effective = a->seq.effective[t];
    v->play_step = lab_playing_step(&a->seq, t);
    v->dropped = a->seq.dropped;
    v->revision = a->seq.revision;
    pthread_mutex_unlock(&a->lock);
}

static void edit_screen(Screen *s, const View *v)
{
    const LabEditor *e = &v->controls.editor;
    const LabPattern *pattern = &v->project.patterns[0];
    const LabNote *notes = lab_notes_const(pattern, e->track);
    char text[40], grid[] = "................", markers[] = "                ";
    for (int i = 0; i < pattern->used[e->track]; ++i) {
        LabNote n = notes[i];
        if (n.id && n.start / LAB_BAR == (unsigned)e->bar)
            grid[n.start / LAB_STEP % LAB_STEPS] = '+';
    }
    if (v->play_step >= 0 && v->play_step / LAB_STEPS == e->bar)
        markers[v->play_step % LAB_STEPS] = '*';
    markers[e->step] = markers[e->step] == '*' ? '+' : '^';
    line(s, 38, grid);
    if (v->play_step < 0) snprintf(text, sizeof text, "%s Stop", markers);
    else snprintf(text, sizeof text, "%s P%d/%02d", markers,
                  v->play_step/LAB_STEPS+1, v->play_step%LAB_STEPS+1);
    line(s, 55, text);
    snprintf(text, sizeof text, "Bar %d Step %02d Oct %d", e->bar+1, e->step+1, e->octave);
    line(s, 19, text);
    int slots[LAB_NOTES], count = lab_tones(e, pattern, v->project.tracks[e->track].kind, slots);
    if (!count) line(s, 74, "Empty step");
    else {
        int tone = lab_clamp(e->tone, 0, count-1);
        int first = lab_clamp(tone - 2, 0, count > 5 ? count - 5 : 0);
        size_t used = 0;
        for (int i = first; i < count && i < first+5; ++i)
            used += snprintf(text+used, sizeof text-used, "%c%03u ",
                             i == tone ? '>' : ' ', notes[slots[i]].pitch);
        line(s, 74, text);
        LabNote n = notes[slots[tone]];
        snprintf(text, sizeof text, "%d/%d Vel %u Dur %u",
                 tone+1, count, n.velocity, n.duration);
        line(s, 92, text);
    }
    static const char *fields[] = {"Pitch", "Velocity", "Duration"};
    snprintf(text, sizeof text, "Note %s 7/8", fields[v->controls.field]);
    line(s, 110, text);
    line(s, 129, "A/D step S bar G tone");
    line(s, 148, "Enter live Space mix");
}

static void help_screen(Screen *s, int page)
{
    static const char *const help[][7] = {
        {"EDIT  1/2 Track 3/4 Oct","A/D Step S Bar G Tone","ZXCVBNMQWERTYUIOP Add",
         "Bksp delete F note field","7/8 adjust Shift coarse","H/J copy/paste bar","K/L bar pitch Shift oct"},
        {"LIVE  Enter Edit/Live","1/2 Track 3/4 Octave","ZXCVBNMQWERTYUIOP",
         "5 Arm/Cancel Replace","6 Play/Stop 9 Panic","Arm starts on loop seam","Stopped first note starts"},
        {"MIX  1/2 Track","F Patch/Level/Channel","7/8 adjust  G mute seq",
         "M MIDI enable/disable","Muted tracks monitor live","MIDI follows channel","Default A 1 B 2"},
        {"TIMING 1/2 Track","3/4 Tempo","7/8 Song swing",
         "K/L Track swing","G Inherit song swing","Swing at next eighth","6 Play/Stop"},
        {"FILES 1 Save 2 Save As","3 Load 4 Timing demo","Type name then Enter",
         "Bksp erase Esc cancel","Enter confirms discard","0 Quit twice if dirty","Space next card Esc edit"}
    };
    for (int i = 0; i < 7; ++i) line(s, 18+i*18, help[page][i]);
    line(s, 147, "1-5 Help pages");
}

static void screen_draw(Screen *s, const View *v, const char *port)
{
    const LabControls *c = &v->controls;
    int t = c->editor.track;
    const LabTrack *track = &v->project.tracks[t];
    static const char *cards[] = {"Edit","Live","Mix","Timing","Files","Help"};
    char text[56];
    bool dirty = c->saved_revision != v->revision;
    memset(s->map, 0, s->size);
    if (c->card == CARD_HELP) {
        snprintf(text, sizeof text, "Help %d/5", c->help+1);
        line(s, 0, text);
        help_screen(s, c->help);
        return;
    }
    char playback[12];
    if (v->recording >= 0) snprintf(playback, sizeof playback, "Rec %c", 'A'+v->recording);
    else if (v->armed >= 0) snprintf(playback, sizeof playback, "Arm %c", 'A'+v->armed);
    else strcpy(playback, v->play_step < 0 ? "Stop" : "Play");
    snprintf(text, sizeof text, "%s %c %.9s %c %s", cards[c->card], 'A'+t, track->name,
             dirty ? '*' : ' ', playback);
    line(s, 0, text);
    switch (c->card) {
    case CARD_EDIT: edit_screen(s, v); break;
    case CARD_LIVE:
        snprintf(text, sizeof text, "Oct %d  BPM %d", c->editor.octave, v->project.bpm);
        line(s, 19, text);
        if (v->armed >= 0 || v->recording >= 0)
            snprintf(text, sizeof text, "%s %c Replace", v->recording >= 0 ? "Rec" : "Armed",
                     'A' + (v->recording >= 0 ? v->recording : v->armed));
        else if (v->play_step < 0) snprintf(text, sizeof text, "Transport stopped");
        else snprintf(text, sizeof text, "Play bar %d step %02d",
                      v->play_step/LAB_STEPS+1, v->play_step%LAB_STEPS+1);
        line(s, 38, text);
        snprintf(text, sizeof text, "MIDI %.18s", !v->project.midi ? "Off" : *port ? port : "Waiting");
        line(s, 57, text);
        line(s, 76, "ZXCVBNMQWERTYUIOP");
        line(s, 95, "5 arm/cancel replace");
        line(s, 114, "6 play/stop 9 panic");
        line(s, 148, "Enter edit Space mix");
        break;
    case CARD_MIX:
        snprintf(text, sizeof text, "%c %s", c->mix_field == 0 ? '>' : ' ', lab_patch(track->patch)->name);
        line(s, 19, text);
        snprintf(text, sizeof text, "%c Level %d  %s", c->mix_field == 1 ? '>' : ' ',
                 track->level, track->mute ? "Muted" : "Unmuted");
        line(s, 38, text);
        snprintf(text, sizeof text, "%c Receive channel %d", c->mix_field == 2 ? '>' : ' ', track->channel);
        line(s, 57, text);
        snprintf(text, sizeof text, "MIDI %.18s", !v->project.midi ? "Off" : *port ? port : "Waiting");
        line(s, 76, text);
        line(s, 95, "F field 7/8 adjust");
        line(s, 114, "G mute seq M MIDI");
        line(s, 148, "Space timing Esc edit");
        break;
    case CARD_TIMING:
        snprintf(text, sizeof text, "3/4 Tempo %d", v->project.bpm); line(s, 19, text);
        snprintf(text, sizeof text, "7/8 Song swing %d", v->project.swing); line(s, 38, text);
        snprintf(text, sizeof text, "K/L %s %d Now %d",
                 track->swing ? "Track swing" : "Inherit", track->swing ? track->swing : v->project.swing,
                 v->effective); line(s, 57, text);
        line(s, 76, "G inherit 6 play/stop");
        line(s, 148, "Space files Esc edit");
        break;
    case CARD_FILES:
        if (c->naming) {
            line(s, 19, c->naming == FILE_SAVE_AS ? "Save As" :
                 c->naming == FILE_LOAD ? "Load project" : "Load timing demo");
            line(s, 38, c->name);
            line(s, 76, "Enter accept Esc cancel");
            line(s, 95, "Bksp erase");
        } else {
            snprintf(text, sizeof text, "%.20s", c->active_name[0] ? c->active_name : "Untitled");
            line(s, 19, text);
            line(s, 38, "1 Save  2 Save As");
            line(s, 57, "3 Load  4 Timing demo");
            line(s, 148, "Space help Esc edit");
        }
        break;
    case CARD_HELP: break;
    }
    if (c->notice || v->dropped) {
        for (int y = 129; y < 145; ++y)
            for (int x = 0; x < (int)s->v.xres; ++x) pixel(s, x, y, 0);
        if (c->notice) line(s, 129, c->notice);
        else {
            snprintf(text, sizeof text, "Capacity drops %u", v->dropped);
            line(s, 129, text);
        }
    }
}

static void service_files(App *a, const char *directory)
{
    LabProject project = {0};
    char name[21];
    pthread_mutex_lock(&a->lock);
    LabFileAction action = a->controls.request;
    if (!action) {
        pthread_mutex_unlock(&a->lock);
        return;
    }
    unsigned revision = a->seq.revision;
    lab_project_copy(&project, &a->seq.project);
    strcpy(name, a->controls.name);
    pthread_mutex_unlock(&a->lock);

    const char *error = NULL;
    bool saving = action == FILE_SAVE || action == FILE_SAVE_AS;
    if (saving) error = lab_file_save(directory, name, &project, action == FILE_SAVE);
    else if (action == FILE_LOAD) error = lab_file_load(directory, name, &project);
    else {
        name[0] = 0;
        lab_project_demo(&project);
    }
    fprintf(stderr, "project action=%d name=%s result=%s\n", action, name, error ? error : "ok");

    pthread_mutex_lock(&a->lock);
    a->controls.request = FILE_IDLE;
    if (error) a->controls.notice = error;
    else if (saving) {
        a->controls.saved_revision = revision;
        strcpy(a->controls.active_name, name);
        a->controls.notice = "Project saved";
    } else {
        lab_project_copy(&a->loaded, &project);
        strcpy(a->loaded_name, name);
        a->pending_load = true;
    }
    pthread_mutex_unlock(&a->lock);
    lab_project_clear(&project);
}

static void collect_keys(App *a, int fd)
{
    if (fd < 0) return;
    struct input_event events[32];
    ssize_t bytes = read(fd, events, sizeof events);
    if (bytes <= 0) return;
    pthread_mutex_lock(&a->lock);
    for (size_t i = 0; i < bytes / (ssize_t)sizeof *events; ++i)
        enqueue(a, (LabInput){INPUT_KEY, events[i].type, events[i].code, events[i].value});
    pthread_mutex_unlock(&a->lock);
}

static void collect_midi(App *a, LabMidiPort *port)
{
    uint8_t bytes[128];
    int n = lab_port_read(port, bytes, sizeof bytes);
    if (!n) return;
    pthread_mutex_lock(&a->lock);
    if (n < 0) enqueue(a, (LabInput){.kind=INPUT_MIDI_LOST});
    for (int i = 0; i < n; ++i) enqueue(a, (LabInput){.kind=INPUT_MIDI, .value=bytes[i]});
    pthread_mutex_unlock(&a->lock);
    if (n < 0) fprintf(stderr, "MIDI input disconnected\n");
}

static double mean_us(uint64_t sum, uint64_t count) { return count ? sum / (1000. * count) : 0; }

static void report(const App *a, double elapsed)
{
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    fprintf(stderr,
            "callbacks=%llu blocks=%llu frames=%llu nonzero_frames=%llu "
            "render_mean_us=%.2f render_max_us=%.2f slow_blocks=%llu "
            "callback_mean_us=%.2f callback_max_us=%.2f queue_overflows=%u midi_bytes=%llu "
            "rss_kib=%ld cpu_user_s=%.3f cpu_system_s=%.3f wall_s=%.3f",
            (unsigned long long)a->callbacks, (unsigned long long)a->blocks, (unsigned long long)a->frame,
            (unsigned long long)a->nonzero, mean_us(a->render_total_ns, a->blocks), a->render_max_ns/1000.,
            (unsigned long long)a->slow_blocks, mean_us(a->delivery_total_ns, a->callbacks), a->delivery_max_ns/1000.,
            a->over, (unsigned long long)a->midi_bytes, ru.ru_maxrss, ru.ru_utime.tv_sec + ru.ru_utime.tv_usec/1e6,
            ru.ru_stime.tv_sec + ru.ru_stime.tv_usec/1e6, elapsed);
    if (a->pulse_underflows) fprintf(stderr, " pulse_underflows=%u\n", a->underflows);
    else fprintf(stderr, " pulse_underflows=unavailable\n");
}

int main(int argc, char **argv)
{
    App a = {.pos=PHRASE_BLOCK};
    bool demo = argc > 1 && (!strcmp(argv[1], "--demo-smoke") || !strcmp(argv[1], "--smoke"));
    bool startup = argc > 1 && !strcmp(argv[1], "--startup-test");
    if (argc > 1 && !demo && !startup) return 2;
    const char *home = getenv("HOME");
    char directory[4096];
    if (!home || snprintf(directory, sizeof directory, "%s/.amy-lab", home) >= (int)sizeof directory) {
        fprintf(stderr, "invalid project home\n");
        return 1;
    }
    pthread_mutex_init(&a.lock, NULL);
    lab_controls_init(&a.controls);
    signal(SIGINT, signal_quit);
    signal(SIGTERM, signal_quit);
    int kb = keyboard();
    if (kb < 0) { perror("tca8418 keyboard"); return 1; }
    Screen screen = {.fd=-1};
    if (screen_open(&screen)) { perror("framebuffer"); close(kb); return 1; }
    const char *test_keys = getenv("AMY_LAB_TEST_KEYS");
    int test_fd = test_keys ? open(test_keys, O_RDONLY | O_NONBLOCK | O_CLOEXEC) : -1;
    if (test_keys && test_fd < 0) { perror("test keys"); return 1; }
    const char *test_midi = getenv("AMY_LAB_TEST_MIDI");

    adapter_start_engine();
    lab_init(&a.seq, lab_synth, NULL);
    if (demo) {
        LabProject project = {0};
        lab_project_demo(&project);
        lab_install(&a.seq, &project);
        a.controls.saved_revision = a.seq.revision;
        lab_transport(&a.seq);
    }
    ma_context context;
    ma_backend backend = ma_backend_pulseaudio;
    ma_context_config cc = ma_context_config_init();
    cc.pulse.pApplicationName = "AMY Lab";
    ma_result result = ma_context_init(&backend, 1, &cc, &context);
    if (result != MA_SUCCESS) { fprintf(stderr, "context %s\n", ma_result_description(result)); return 1; }
    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.sampleRate = 44100;
    config.playback.format = ma_format_s16;
    config.playback.channels = 2;
    config.periodSizeInFrames = PHRASE_BLOCK;
    config.periods = 3;
    config.dataCallback = audio;
    config.pUserData = &a;
    ma_device device;
    result = ma_device_init(&context, &config, &device);
    if (result != MA_SUCCESS) {
        fprintf(stderr, "device %s\n", ma_result_description(result));
        ma_context_uninit(&context);
        return 1;
    }
    fprintf(stderr, "audio backend=pulseaudio internal_rate=%u internal_channels=%u period=%u periods=%u AMY_block=%d\n",
            device.playback.internalSampleRate, device.playback.internalChannels,
            device.playback.internalPeriodSizeInFrames, device.playback.internalPeriods, PHRASE_BLOCK);
    monitor_pulse(&a, &device);
    if (ma_device_start(&device) != MA_SUCCESS) {
        fprintf(stderr, "audio start failed\n");
        ma_device_uninit(&device);
        ma_context_uninit(&context);
        return 1;
    }

    LabMidiPort port = {.fd=-1};
    uint64_t begin = now(), scan = 0, refresh = 0;
    while (!quit) {
        uint64_t clock = now();
        pthread_mutex_lock(&a.lock);
        bool enabled = a.seq.project.midi;
        bool done = a.controls.quit;
        pthread_mutex_unlock(&a.lock);
        if (done || (startup && clock-begin > 2000000000ull) ||
            (demo && clock-begin > 6500000000ull)) break;
        if (!enabled) { lab_port_close(&port); scan = 0; }
        if (enabled && port.fd < 0 && clock >= scan) {
            lab_port_open(&port, test_midi);
            if (port.fd >= 0) fprintf(stderr, "MIDI input opened: %s\n", port.label);
            scan = clock + 1000000000ull;
        }
        collect_keys(&a, kb);
        collect_keys(&a, test_fd);
        collect_midi(&a, &port);
        service_files(&a, directory);
        if (clock >= refresh) {
            View v = {0};
            snapshot(&a, &v);
            screen_draw(&screen, &v, port.label);
            lab_project_clear(&v.project);
            refresh = clock + 50000000ull;
        }
        struct pollfd fds[] = {{kb, POLLIN, 0}, {test_fd, POLLIN, 0}, {port.fd, POLLIN, 0}};
        poll(fds, sizeof fds / sizeof *fds, 5);
    }
    lab_port_close(&port);
    ma_device_uninit(&device);
    report(&a, (now() - begin) / 1e9);
    adapter_stop();
    ma_context_uninit(&context);
    munmap(screen.map, screen.size);
    close(screen.fd);
    close(kb);
    if (test_fd >= 0) close(test_fd);
    pthread_mutex_destroy(&a.lock);
    return demo && (!a.nonzero || a.over) ? 1 : 0;
}
