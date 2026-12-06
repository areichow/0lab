#include "controls.h"
#include "../../src/instrument/amy_catalog.h"
#include <linux/input.h>
#include <string.h>

static const unsigned chromatic[] = {
    KEY_Z, KEY_X, KEY_C, KEY_V, KEY_B, KEY_N, KEY_M,
    KEY_Q, KEY_W, KEY_E, KEY_R, KEY_T, KEY_Y, KEY_U, KEY_I, KEY_O, KEY_P,
};

void lab_controls_init(LabControls *c)
{
    memset(c, 0, sizeof *c);
    c->editor.octave = 3;
    for (unsigned i = 0; i < sizeof chromatic / sizeof *chromatic; ++i)
        c->keyboard_track[i] = -1;
}

void lab_controls_release(LabControls *c, LabSequencer *s)
{
    for (unsigned i = 0; i < sizeof chromatic / sizeof *chromatic; ++i)
        c->keyboard_track[i] = -1;
    for (int t = 0; t < LAB_TRACKS; ++t) lab_release_source(s, t, LAB_KEYBOARD);
    c->shift = false;
}

static bool chromatic_key(LabControls *c, LabSequencer *s, unsigned code, int value)
{
    unsigned i;
    for (i = 0; i < sizeof chromatic / sizeof *chromatic && chromatic[i] != code; ++i) {}
    if (i == sizeof chromatic / sizeof *chromatic) return false;
    if (!value && c->keyboard_track[i] >= 0) {
        int track = c->keyboard_track[i];
        int pitch = c->keyboard_pitch[i];
        c->keyboard_track[i] = -1;
        for (unsigned j = 0; j < sizeof chromatic / sizeof *chromatic; ++j)
            if (c->keyboard_track[j] == track && c->keyboard_pitch[j] == pitch)
                return true;
        lab_live(s, track, LAB_KEYBOARD, pitch, 0);
    }
    if (value != 1) return true;
    int pitch = 12 * (c->editor.octave + 1) + i;
    if (pitch > 127) return true;
    if (c->card == CARD_EDIT) c->notice = lab_edit(&c->editor, s, ED_ADD, pitch);
    if (c->card == CARD_LIVE && c->keyboard_track[i] < 0) {
        c->keyboard_track[i] = c->editor.track;
        c->keyboard_pitch[i] = pitch;
        if (!s->playback[c->editor.track].held[LAB_KEYBOARD][pitch])
            lab_live(s, c->editor.track, LAB_KEYBOARD, pitch, 96);
    }
    return true;
}

static void edit_key(LabControls *c, LabSequencer *s, unsigned code)
{
    LabEditor *e = &c->editor;
    int direction = code == KEY_7 ? -1 : 1;
    switch (code) {
    case KEY_A: case KEY_LEFT: e->step = (e->step + LAB_STEPS - 1) % LAB_STEPS; e->tone = 0; break;
    case KEY_D: case KEY_RIGHT: e->step = (e->step + 1) % LAB_STEPS; e->tone = 0; break;
    case KEY_S: e->bar = (e->bar + 1) % s->project.patterns[0].bars; e->tone = 0; break;
    case KEY_G: {
        int slots[LAB_NOTES];
        int count = lab_tones(e, &s->project.patterns[0], s->project.tracks[e->track].kind, slots);
        e->tone = count ? (e->tone + 1) % count : 0;
        break;
    }
    case KEY_F: c->field = (c->field + 1) % 3; break;
    case KEY_7: case KEY_8: {
        static const LabEdit fields[] = {ED_PITCH, ED_VELOCITY, ED_DURATION};
        int delta = c->field == 2 ? LAB_STEP / 4 : 1;
        if (c->shift && c->field != 2) delta = c->field == 0 ? 12 : 10;
        c->notice = lab_edit(e, s, fields[c->field], direction * delta);
        break;
    }
    case KEY_BACKSPACE: c->notice = lab_edit(e, s, ED_DELETE, 0); break;
    case KEY_H: c->notice = lab_edit(e, s, ED_COPY, 0); break;
    case KEY_J: c->notice = lab_edit(e, s, ED_PASTE, 0); break;
    case KEY_K: case KEY_L:
        c->notice = lab_edit(e, s, ED_TRANSPOSE, (code == KEY_K ? -1 : 1) * (c->shift ? 12 : 1));
        break;
    }
}

static void mix_key(LabControls *c, LabSequencer *s, MidiBytesParser *p, unsigned code)
{
    int t = c->editor.track;
    LabTrack *track = &s->project.tracks[t];
    int direction = code == KEY_7 ? -1 : 1;
    if (code == KEY_F) c->mix_field = (c->mix_field + 1) % 3;
    if (code == KEY_G) lab_mute(s, t);
    if (code == KEY_M) {
        lab_midi_disconnect(s, p);
        s->project.midi ^= 1;
        ++s->revision;
    }
    if (code != KEY_7 && code != KEY_8) return;
    if (c->mix_field == 0) {
        const InstrumentDescriptor *amy = amy_descriptor();
        int index = (int)(lab_patch(track->patch) - amy->patches);
        int next = (index + direction + amy->patch_count) % amy->patch_count;
        lab_change_patch(s, t, amy->patches[next].id);
    } else if (c->mix_field == 1) {
        lab_level(s, t, lab_clamp(track->level + 5 * direction, 0, 100));
    } else {
        lab_release_source(s, t, LAB_MIDI);
        track->channel = 1 + (track->channel + direction + 15) % 16;
        ++s->revision;
    }
}

static void timing_key(LabControls *c, LabSequencer *s, unsigned code)
{
    LabTrack *track = &s->project.tracks[c->editor.track];
    switch (code) {
    case KEY_3: case KEY_4:
        lab_tempo(s, lab_clamp(s->project.bpm + (code == KEY_3 ? -5 : 5), 40, 240));
        return;
    case KEY_7: case KEY_8:
        s->project.swing = lab_clamp(s->project.swing + (code == KEY_7 ? -5 : 5), 50, 75);
        break;
    case KEY_K: case KEY_L:
        track->swing = lab_clamp((track->swing ? track->swing : s->project.swing) +
                                 (code == KEY_K ? -5 : 5), 50, 75);
        break;
    case KEY_G: track->swing = 0; break;
    default: return;
    }
    lab_swing(s);
    ++s->revision;
}

static char name_char(unsigned code)
{
    static const char chars[KEY_M + 1] = {
        [KEY_A]='A',[KEY_B]='B',[KEY_C]='C',[KEY_D]='D',[KEY_E]='E',[KEY_F]='F',
        [KEY_G]='G',[KEY_H]='H',[KEY_I]='I',[KEY_J]='J',[KEY_K]='K',[KEY_L]='L',
        [KEY_M]='M',[KEY_N]='N',[KEY_O]='O',[KEY_P]='P',[KEY_Q]='Q',[KEY_R]='R',
        [KEY_S]='S',[KEY_T]='T',[KEY_U]='U',[KEY_V]='V',[KEY_W]='W',[KEY_X]='X',
        [KEY_Y]='Y',[KEY_Z]='Z',[KEY_MINUS]='-',
        [KEY_1]='1',[KEY_2]='2',[KEY_3]='3',[KEY_4]='4',[KEY_5]='5',
        [KEY_6]='6',[KEY_7]='7',[KEY_8]='8',[KEY_9]='9',[KEY_0]='0',
    };
    return code < sizeof chars ? chars[code] : 0;
}

static bool unsaved(const LabControls *c, const LabSequencer *s)
{
    return s->revision != c->saved_revision || s->recording >= 0 || s->armed >= 0;
}

static void files_key(LabControls *c, const LabSequencer *s, unsigned code)
{
    if (c->request) return;
    if (c->naming) {
        if (code == KEY_ESC) { c->naming = FILE_IDLE; return; }
        if (code == KEY_ENTER) {
            if (c->naming != FILE_DEMO && !c->name[0]) { c->notice = "Enter a project name"; return; }
            if ((c->naming == FILE_LOAD || c->naming == FILE_DEMO) &&
                unsaved(c, s) && !c->confirm_load) {
                c->confirm_load = true;
                c->notice = "Enter discard and load";
                return;
            }
            c->request = c->naming;
            c->naming = FILE_IDLE;
            return;
        }
        c->confirm_load = false;
        size_t n = strlen(c->name);
        if (code == KEY_BACKSPACE && n) c->name[n-1] = 0;
        char ch = name_char(code);
        if (ch && n < sizeof c->name - 1) { c->name[n] = ch; c->name[n+1] = 0; }
        return;
    }
    switch (code) {
    case KEY_1:
        if (c->active_name[0]) {
            strcpy(c->name, c->active_name);
            c->request = FILE_SAVE;
        } else {
            c->naming = FILE_SAVE_AS;
            strcpy(c->name, "SESSION");
        }
        return;
    case KEY_2: c->naming = FILE_SAVE_AS; break;
    case KEY_3: c->naming = FILE_LOAD; break;
    case KEY_4:
        c->naming = FILE_DEMO;
        c->confirm_load = false;
        if (!unsaved(c, s)) { c->request = FILE_DEMO; c->naming = FILE_IDLE; }
        else c->notice = "Enter discard and load";
        c->confirm_load = true;
        return;
    default: return;
    }
    c->confirm_load = false;
    c->name[0] = 0;
}

void lab_controls_key(LabControls *c, LabSequencer *s, MidiBytesParser *p,
                      unsigned type, unsigned code, int value)
{
    if (type == EV_SYN && code == SYN_DROPPED) {
        lab_controls_release(c, s);
        c->syncing = true;
    } else if (type == EV_SYN && code == SYN_REPORT) c->syncing = false;
    if (type != EV_KEY || c->syncing) return;
    if (code == KEY_LEFTSHIFT || code == KEY_RIGHTSHIFT) { c->shift = value != 0; return; }
    if (value == 0) { chromatic_key(c, s, code, 0); return; }
    if (value != 1) return;
    if (c->naming) { files_key(c, s, code); return; }
    c->notice = NULL;
    if (code != KEY_0) c->confirm_quit = false;
    if (code == KEY_0) {
        if (unsaved(c, s) && !c->confirm_quit) {
            c->confirm_quit = true;
            c->notice = "Unsaved - 0 discards";
        } else c->quit = true;
        return;
    }
    if (code == KEY_TAB || code == KEY_SPACE) {
        c->card = c->card == CARD_HELP ? CARD_EDIT :
                  c->card <= CARD_LIVE ? CARD_MIX : c->card + 1;
        return;
    }
    if (code == KEY_ESC) { c->card = CARD_EDIT; return; }
    if (code == KEY_ENTER) { c->card = c->card == CARD_EDIT ? CARD_LIVE : CARD_EDIT; return; }
    if (c->card == CARD_FILES) { files_key(c, s, code); return; }
    if (c->card == CARD_HELP) {
        if (code >= KEY_1 && code <= KEY_5) c->help = code - KEY_1;
        return;
    }
    LabEditor *e = &c->editor;
    if (code == KEY_1 || code == KEY_2) { e->track = code - KEY_1; e->tone = 0; return; }
    if (code == KEY_5) {
        lab_arm(s, e->track);
        c->card = CARD_LIVE;
        return;
    }
    if (code == KEY_6) { lab_transport(s); return; }
    if (code == KEY_9) {
        s->recording = -1;
        lab_stop(s);
        lab_controls_release(c, s);
        lab_midi_disconnect(s, p);
        return;
    }
    if (c->card == CARD_TIMING) { timing_key(c, s, code); return; }
    if (c->card == CARD_MIX) { mix_key(c, s, p, code); return; }
    if (code == KEY_3 || code == KEY_4) {
        e->octave = lab_clamp(e->octave + (code == KEY_3 ? -1 : 1), 0, 8);
        return;
    }
    if (chromatic_key(c, s, code, value)) return;
    if (c->card == CARD_EDIT) edit_key(c, s, code);
}
