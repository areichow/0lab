#include "sequencer.h"
#include <string.h>

#define PAIR (PHRASE_BEAT / 2)
#define TICKS_PER_FRAME (PHRASE_BEAT / (44100.0 * 60))

static unsigned length(const LabSequencer *s) { return s->project.bars * LAB_BAR; }
static uint64_t cycle(const LabSequencer *s) { return s->position / length(s); }

static bool sounding(const LabPlayback *p, int pitch)
{
    return p->sequence[pitch] || p->held[LAB_KEYBOARD][pitch] ||
           p->held[LAB_MIDI][pitch] || p->sustained[pitch];
}

static void send(LabSequencer *s, int t, int pitch, int velocity)
{
    s->output(s->context, velocity ? LAB_ATTACK : LAB_RELEASE, t, pitch, velocity);
}

static void seq_voice(LabSequencer *s, int t, int pitch, int velocity)
{
    LabPlayback *p = &s->playback[t];
    bool before = sounding(p, pitch);
    if (velocity) ++p->sequence[pitch];
    else --p->sequence[pitch];
    bool after = sounding(p, pitch);
    if (before != after) send(s, t, pitch, velocity);
}

static void release_slot(LabSequencer *s, int t, int i)
{
    LabDeadline *d = &s->playback[t].deadlines[i];
    if (!d->active) return;
    d->active = false;
    seq_voice(s, t, s->project.tracks[t].notes[i].pitch, 0);
}

static void release_track(LabSequencer *s, int t)
{
    for (int i = 0; i < LAB_NOTES; ++i) release_slot(s, t, i);
}

void lab_swing(LabSequencer *s)
{
    if (s->playing && s->pair == (uint64_t)(s->position / PAIR)) return;
    s->pair = s->position / PAIR;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        int override = s->project.tracks[t].swing;
        s->effective[t] = override ? override : s->project.swing;
    }
}

void lab_init(LabSequencer *s, LabOutput output, void *context)
{
    memset(s, 0, sizeof *s);
    lab_project_init(&s->project);
    s->armed = s->recording = -1;
    s->output = output;
    s->context = context;
    lab_swing(s);
    for (int t = 0; t < LAB_TRACKS; ++t)
        output(context, LAB_PATCH, t, s->project.tracks[t].patch, 0);
}

static void assign_deadline(LabSequencer *s, int t, int i)
{
    uint64_t next = cycle(s);
    double onset = next * (double)length(s) + s->project.tracks[t].notes[i].start;
    if (s->playing && phrase_warp(onset, s->effective[t]) < s->position) ++next;
    s->playback[t].deadlines[i] = (LabDeadline){.next=next};
}

int lab_insert(LabSequencer *s, int t, LabNote n)
{
    int i = lab_add(&s->project, t, n);
    if (i >= 0) {
        assign_deadline(s, t, i);
        ++s->revision;
    } else ++s->dropped;
    return i;
}

void lab_remove(LabSequencer *s, int t, int i)
{
    release_slot(s, t, i);
    s->project.tracks[t].notes[i] = (LabNote){0};
    ++s->revision;
}

void lab_pitch(LabSequencer *s, int t, int i, int pitch)
{
    LabNote *n = &s->project.tracks[t].notes[i];
    if (n->pitch == pitch) return;
    release_slot(s, t, i);
    n->pitch = pitch;
    assign_deadline(s, t, i);
    ++s->revision;
}

static void start(LabSequencer *s)
{
    s->position = s->anchor = 0;
    s->anchor_frame = s->frame;
    lab_swing(s);
    s->playing = true;
    for (int t = 0; t < LAB_TRACKS; ++t)
        memset(s->playback[t].deadlines, 0, sizeof s->playback[t].deadlines);
}

static void finish_note(LabCapture *n, double end, unsigned limit)
{
    double duration = end - n->start;
    if (duration < 1) duration = 1;
    if (duration > limit) duration = limit;
    n->note.duration = (uint32_t)(duration + .5);
}

static void finish_take(LabSequencer *s, double end, bool seam)
{
    int t = s->recording;
    s->recording = -1;
    if (t < 0 || !s->captured || s->take_failed) return;
    if (UINT32_MAX - s->project.next_id < s->captured) {
        ++s->dropped;
        return;
    }
    release_track(s, t);
    memset(s->project.tracks[t].notes, 0, sizeof s->project.tracks[t].notes);
    for (unsigned i = 0; i < s->captured; ++i) {
        LabCapture *n = &s->take[i];
        if (!n->note.duration) finish_note(n, end, length(s));
        int slot = lab_insert(s, t, n->note);
        if (seam) s->playback[t].deadlines[slot].next = cycle(s);
    }
}

static void begin_take(LabSequencer *s)
{
    release_track(s, s->armed);
    s->recording = s->armed;
    s->armed = -1;
    s->captured = 0;
    s->take_failed = false;
}

void lab_advance(LabSequencer *s, uint64_t frame)
{
    s->frame = frame;
    if (!s->playing) return;
    uint64_t previous = cycle(s);
    s->position = s->anchor + (frame - s->anchor_frame) * s->project.bpm * TICKS_PER_FRAME;
    lab_swing(s);
    if (cycle(s) != previous) {
        finish_take(s, cycle(s) * (double)length(s), true);
        if (s->armed >= 0) begin_take(s);
    }
}

void lab_dispatch(LabSequencer *s)
{
    if (!s->playing) return;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        LabTrack *track = &s->project.tracks[t];
        LabPlayback *p = &s->playback[t];
        for (int i = 0; i < LAB_NOTES; ++i) {
            LabDeadline *d = &p->deadlines[i];
            const LabNote *n = &track->notes[i];
            if (d->active && s->position >= phrase_warp(d->onset + n->duration, s->effective[t]))
                release_slot(s, t, i);
        }
        for (int i = 0; i < LAB_NOTES; ++i) {
            const LabNote *n = &track->notes[i];
            LabDeadline *d = &p->deadlines[i];
            if (!n->id || d->active) continue;
            double onset = d->next * (double)length(s) + n->start;
            if (s->position < phrase_warp(onset, s->effective[t])) continue;
            ++d->next;
            if (track->mute || s->recording == t) continue;
            seq_voice(s, t, n->pitch, n->velocity);
            d->active = true;
            d->onset = onset;
        }
    }
}

void lab_stop(LabSequencer *s)
{
    if (s->recording >= 0)
        finish_take(s, phrase_unwarp(s->position, s->effective[s->recording]), false);
    s->armed = -1;
    s->playing = false;
    for (int t = 0; t < LAB_TRACKS; ++t) release_track(s, t);
    lab_swing(s);
}

void lab_transport(LabSequencer *s)
{
    if (s->playing) lab_stop(s);
    else {
        start(s);
        if (s->armed >= 0) begin_take(s);
    }
}

void lab_arm(LabSequencer *s, int track)
{
    if (s->recording >= 0 || s->armed == track) {
        s->recording = s->armed = -1;
    } else s->armed = track;
}

void lab_tempo(LabSequencer *s, int bpm)
{
    s->anchor = s->position;
    s->anchor_frame = s->frame;
    s->project.bpm = bpm;
    ++s->revision;
}

static void record(LabSequencer *s, int t, LabSource source, int pitch, int velocity)
{
    if (t != s->recording || s->take_failed) return;
    double straight = phrase_unwarp(s->position, s->effective[t]);
    for (unsigned i = 0; i < s->captured; ++i) {
        LabCapture *n = &s->take[i];
        if (!n->note.duration && n->source == (int)source && n->note.pitch == pitch)
            finish_note(n, straight, length(s));
    }
    if (!velocity) return;
    if (s->captured == LAB_NOTES) {
        ++s->dropped;
        s->take_failed = true;
        return;
    }
    s->take[s->captured++] = (LabCapture){
        .note={.pitch=pitch, .velocity=velocity, .start=lab_clamp((int)(straight - cycle(s)*(double)length(s)), 0, length(s)-1)},
        .start=straight, .source=source};
}

void lab_live(LabSequencer *s, int t, LabSource source, int pitch, int velocity)
{
    LabPlayback *p = &s->playback[t];
    if (velocity && !s->playing && s->armed == t) lab_transport(s);
    bool before = sounding(p, pitch);
    bool was_held = p->held[source][pitch];
    p->held[source][pitch] = velocity != 0;
    if (source == LAB_MIDI) {
        if (!velocity && p->pedal) {
            if (was_held) p->sustained[pitch] = true;
            return;
        }
        p->sustained[pitch] = false;
    }
    record(s, t, source, pitch, velocity);
    bool after = sounding(p, pitch);
    if ((!before && after) || (before && !after)) send(s, t, pitch, velocity);
}

void lab_pedal(LabSequencer *s, int t, bool down)
{
    LabPlayback *p = &s->playback[t];
    p->pedal = down;
    if (!down)
        for (int pitch = 0; pitch < 128; ++pitch)
            if (p->sustained[pitch]) lab_live(s, t, LAB_MIDI, pitch, 0);
}

void lab_all_notes(LabSequencer *s, int t)
{
    for (int pitch = 0; pitch < 128; ++pitch)
        if (s->playback[t].held[LAB_MIDI][pitch]) lab_live(s, t, LAB_MIDI, pitch, 0);
}

void lab_release_source(LabSequencer *s, int t, LabSource source)
{
    LabPlayback *p = &s->playback[t];
    if (source == LAB_MIDI) p->pedal = false;
    for (int pitch = 0; pitch < 128; ++pitch)
        if (p->held[source][pitch] || (source == LAB_MIDI && p->sustained[pitch]))
            lab_live(s, t, source, pitch, 0);
}

void lab_change_patch(LabSequencer *s, int t, int id)
{
    const LabPatch *patch = lab_patch(id);
    if (!patch || id == s->project.tracks[t].patch) return;
    unsigned oscs = patch->oscs * LAB_VOICES;
    for (int u = 0; u < LAB_TRACKS; ++u)
        if (u != t) oscs += lab_patch(s->project.tracks[u].patch)->oscs * LAB_VOICES;
    if (oscs > LAB_OSCS) return;
    release_track(s, t);
    lab_release_source(s, t, LAB_KEYBOARD);
    lab_release_source(s, t, LAB_MIDI);
    s->project.tracks[t].patch = id;
    s->output(s->context, LAB_PATCH, t, id, 0);
    s->output(s->context, LAB_LEVEL, t, s->project.tracks[t].level, 0);
    ++s->revision;
}

void lab_level(LabSequencer *s, int t, int level)
{
    s->project.tracks[t].level = level;
    s->output(s->context, LAB_LEVEL, t, level, 0);
    ++s->revision;
}

void lab_mute(LabSequencer *s, int t)
{
    s->project.tracks[t].mute ^= 1;
    if (s->project.tracks[t].mute) release_track(s, t);
    ++s->revision;
}

void lab_install(LabSequencer *s, const LabProject *project)
{
    s->recording = -1;
    lab_stop(s);
    for (int t = 0; t < LAB_TRACKS; ++t) {
        lab_release_source(s, t, LAB_KEYBOARD);
        lab_release_source(s, t, LAB_MIDI);
        if (s->project.tracks[t].patch != project->tracks[t].patch)
            s->output(s->context, LAB_PATCH, t, project->tracks[t].patch, 0);
        s->output(s->context, LAB_LEVEL, t, project->tracks[t].level, 0);
    }
    s->project = *project;
    s->position = 0;
    lab_swing(s);
    ++s->revision;
}
