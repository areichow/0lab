#define _DEFAULT_SOURCE
#include "editor.h"
#include "midi_route.h"
#include "midi_port.h"
#include "project_file.h"
#include <assert.h>
#include <dirent.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#include <pty.h>

typedef struct { int type, track, pitch, velocity; uint64_t frame; } Sound;
typedef struct {
    Sound events[2048];
    unsigned count;
    uint64_t frame;
} Trace;

static void output(void *ctx, LabSound what, int track, int pitch, int velocity)
{
    if (what == LAB_PARAMETERS) return;
    Trace *trace = ctx;
    assert(trace->count < sizeof trace->events / sizeof *trace->events);
    trace->events[trace->count++] = (Sound){what, track, pitch, velocity, trace->frame};
}

static void tick(LabSequencer *s, Trace *trace, uint64_t frame)
{
    trace->frame = frame;
    lab_advance(s, frame);
    lab_dispatch(s);
}

static void bytes(LabMidiPort *port, int fd, LabSequencer *s, MidiBytesParser *parser,
                  const uint8_t *data, int size)
{
    uint8_t readback[32];
    assert(write(fd, data, size) == size);
    int received = 0;
    for (int retries = 0; received < size && retries < 100; ++retries) {
        int n = lab_port_read(port, readback, sizeof readback);
        assert(n >= 0);
        for (int i = 0; i < n; ++i) lab_midi_byte(s, parser, readback[i]);
        received += n;
        if (!n) usleep(1000);
    }
    assert(received == size);
}
#define BYTES(...) bytes(&port, master, &s, &parser, (uint8_t[]){__VA_ARGS__}, sizeof((uint8_t[]){__VA_ARGS__}))

static void playback(const LabProject *p, Trace *trace)
{
    LabSequencer s = {0};
    lab_init(&s, output, trace);
    lab_install(&s, p);
    lab_transport(&s);
    for (unsigned f = 0; f < 420000; f += PHRASE_BLOCK) tick(&s, trace, f);
}

static void capacity_and_mute(void)
{
    LabSequencer s = {0};
    Trace trace = {0};
    lab_init(&s, output, &trace);
    lab_insert(&s, 0, (LabNote){.pitch=55, .velocity=87, .duration=PHRASE_BEAT});
    lab_transport(&s);
    tick(&s, &trace, 0);
    assert(s.playback[0].sequence[55]);
    lab_mute(&s, 0);
    assert(!s.playback[0].sequence[55]);
    lab_live(&s, 0, LAB_KEYBOARD, 55, 88);
    assert(trace.events[trace.count-1].type == LAB_ATTACK);
    lab_live(&s, 0, LAB_KEYBOARD, 55, 0);
    tick(&s, &trace, 176640);
    assert(!s.playback[0].sequence[55]);
    lab_stop(&s);

    lab_arm(&s, 0);
    for (int i = 0; i <= LAB_MELODIC_NOTES; ++i) {
        lab_live(&s, 0, LAB_MIDI, 60, 77);
        lab_live(&s, 0, LAB_MIDI, 60, 0);
    }
    assert(s.take_failed && s.dropped == 1);
    lab_stop(&s);
    assert(lab_notes_const(&s.project.patterns[0], 0)[0].pitch == 55);
}

int main(void)
{
    capacity_and_mute();
    LabSequencer s = {0};
    Trace trace = {0};
    lab_init(&s, output, &trace);
    LabEditor e = {0};
    lab_edit(&e, &s, ED_ADD, 36);
    e.step = 4;
    lab_edit(&e, &s, ED_ADD, 43);
    lab_edit(&e, &s, ED_COPY, 0);
    e.bar = 1;
    lab_edit(&e, &s, ED_PASTE, 0);
    lab_edit(&e, &s, ED_TRANSPOSE, 12);
    assert(lab_notes_const(&s.project.patterns[0], 0)[2].pitch == 48);
    assert(lab_notes_const(&s.project.patterns[0], 0)[2].start == LAB_BAR);
    e.track = 1; e.bar = e.step = 0;
    lab_edit(&e, &s, ED_ADD, 60);
    lab_edit(&e, &s, ED_ADD, 64);
    lab_edit(&e, &s, ED_ADD, 67);
    int slots[LAB_NOTES];
    assert(lab_tones(&e, &s.project.patterns[0], s.project.tracks[e.track].kind, slots) == 3);
    assert(e.tone == 2);
    lab_transport(&s);
    tick(&s, &trace, 0);
    assert(s.playback[0].sequence[36] && s.playback[1].sequence[67]);
    lab_edit(&e, &s, ED_DELETE, 0);
    assert(trace.events[trace.count - 1].type == LAB_RELEASE);
    assert(!s.playback[1].sequence[67] && s.playback[1].sequence[64]);
    tick(&s, &trace, 256);
    lab_edit(&e, &s, ED_DURATION, -LAB_STEP);
    lab_dispatch(&s);
    assert(!s.playback[1].sequence[64] && s.playback[1].sequence[60]);
    lab_change_patch(&s, 1, 135);
    assert(s.playback[0].sequence[36] && !s.playback[1].sequence[60]);
    lab_edit(&e, &s, ED_ADD, 64);
    lab_edit(&e, &s, ED_ADD, 67);
    lab_stop(&s);
    s.project.swing = 60;
    lab_swing(&s);

    int master, slave;
    char name[128];
    assert(!openpty(&master, &slave, name, NULL, NULL));
    struct termios settings;
    assert(!tcgetattr(slave, &settings));
    cfmakeraw(&settings);
    assert(!tcsetattr(slave, TCSANOW, &settings));
    LabMidiPort port = {.fd=-1};
    lab_port_open(&port, name);
    assert(port.fd >= 0);
    MidiBytesParser parser = {0};
    lab_live(&s, 0, LAB_KEYBOARD, 46, 99);
    BYTES(0x90, 46);
    BYTES(0xf8, 83, 47, 76);
    assert(s.playback[0].held[LAB_MIDI][46] && !s.playback[1].held[LAB_MIDI][46]);
    lab_live(&s, 0, LAB_KEYBOARD, 46, 0);
    assert(trace.events[trace.count - 1].pitch == 47);
    BYTES(0xb0, 64, 127, 0x90, 46, 0, 47, 60, 47, 0);
    assert(s.playback[0].sustained[46] && s.playback[0].sustained[47]);
    BYTES(0xb0, 123, 0, 64, 0);
    assert(!s.playback[0].sustained[46] && !s.playback[0].sustained[47]);
    BYTES(0x91, 62, 92, 0xb1, 64, 127, 123, 0);
    assert(s.playback[1].sustained[62]);
    BYTES(120, 0);
    assert(!s.playback[1].sustained[62]);

    /* Record B while retaining the bass. Replacement begins at the loop seam. */
    lab_transport(&s);
    lab_arm(&s, 1);
    uint64_t seam = 0;
    for (unsigned f = 256; s.recording < 0; f += PHRASE_BLOCK) {
        assert(f < 180000);
        tick(&s, &trace, f);
        seam = f;
    }
    uint64_t attack = seam + 26 * PHRASE_BLOCK;
    tick(&s, &trace, attack);
    BYTES(0x91, 65, 37, 69, 118);
    tick(&s, &trace, attack + 21 * PHRASE_BLOCK);
    BYTES(65, 0, 69, 0);
    lab_stop(&s);
    LabNote n = lab_notes_const(&s.project.patterns[0], 1)[0];
    assert(n.pitch == 65 && n.velocity == 37);
    double back = phrase_warp(n.start, 60) / (120. * PHRASE_BEAT / (60 * 44100));
    assert(fabs(back - (attack - 256 - 176400)) < 1);
    double duration = (phrase_warp(n.start + n.duration, 60) - phrase_warp(n.start, 60)) /
                      (120. * PHRASE_BEAT / (60 * 44100));
    assert(fabs(duration - 21 * PHRASE_BLOCK) < 1);
    BYTES(0x91, 55, 100);
    close(master);
    uint8_t buf[16];
    assert(lab_port_read(&port, buf, sizeof buf) < 0);
    lab_midi_disconnect(&s, &parser);
    assert(!s.playback[1].held[LAB_MIDI][55]);
    close(slave);

    lab_change_patch(&s, 0, 4);
    lab_tempo(&s, 125);
    lab_level(&s, 1, 75);
    char dir[] = "/tmp/amy-lab-tests.XXXXXX";
    assert(mkdtemp(dir));
    assert(!poly_file_save(dir, "ROUNDTRIP", &s.project, false));
    Trace first = {0}, second = {0};
    playback(&s.project, &first);
    LabProject expected = {0};
    assert(lab_project_copy(&expected, &s.project));
    memset(&s, 0, sizeof s);
    assert(!poly_file_load(dir, "ROUNDTRIP", &s.project));
    for (int t = 0; t < LAB_TRACKS; ++t)
        for (int i = 0; i < s.project.patterns[0].used[t]; ++i) {
            const LabNote a = lab_notes_const(&expected.patterns[0], t)[i], b = lab_notes_const(&s.project.patterns[0], t)[i];
            assert(a.id == b.id && a.pitch == b.pitch && a.velocity == b.velocity &&
                   a.start == b.start && a.duration == b.duration);
        }
    playback(&s.project, &second);
    assert(first.count == second.count);
    for (unsigned i = 0; i < first.count; ++i)
        assert(first.events[i].type == second.events[i].type &&
               first.events[i].track == second.events[i].track &&
               first.events[i].pitch == second.events[i].pitch &&
               first.events[i].velocity == second.events[i].velocity &&
               first.events[i].frame == second.events[i].frame);
    /* Force a real interruption while flushing the temporary file. */
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        struct rlimit limit = {1, 1}, core = {0, 0};
        if (setrlimit(RLIMIT_CORE, &core) || setrlimit(RLIMIT_FSIZE, &limit)) _exit(2);
        s.project.bpm = 130;
        poly_file_save(dir, "ROUNDTRIP", &s.project, true);
        _exit(3);
    }
    int status;
    assert(waitpid(child, &status, 0) == child && WIFSIGNALED(status) &&
           WTERMSIG(status) == SIGXFSZ);
    assert(!poly_file_load(dir, "ROUNDTRIP", &s.project) && s.project.bpm == 125);
    assert(poly_file_save(dir, "ROUNDTRIP", &s.project, false));
    char path[128];
    DIR *temporary = opendir(dir);
    assert(temporary);
    struct dirent *entry;
    int leftovers = 0;
    while ((entry = readdir(temporary))) {
        if (strncmp(entry->d_name, ".save-", 6)) continue;
        snprintf(path, sizeof path, "%s/%.32s", dir, entry->d_name);
        assert(!unlink(path));
        ++leftovers;
    }
    closedir(temporary);
    assert(leftovers == 1);
    snprintf(path, sizeof path, "%s/BROKEN.zpoly", dir);
    FILE *bad = fopen(path, "w");
    assert(bad);
    fputs("AMYLAB 2\n", bad);
    fclose(bad);
    assert(poly_file_load(dir, "BROKEN", &s.project));
    assert(s.project.bpm == 125);
    unlink(path);
    snprintf(path, sizeof path, "%s/ROUNDTRIP.zpoly", dir);
    unlink(path);
    rmdir(dir);
    puts("AMY Lab editor, production MIDI input, swung recording and project round trip passed");
}
