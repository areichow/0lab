#include "sequencer.h"
#include <string.h>
#include <stdlib.h>

#define PAIR (PHRASE_BEAT / 2)
#define TICKS_PER_FRAME (PHRASE_BEAT / (44100.0 * 60))

static LabPattern *sounding_pattern(LabSequencer *s) { return &s->project.patterns[s->sound]; }
static unsigned length(const LabSequencer *s) { return s->project.patterns[s->sound].bars * LAB_BAR; }

int lab_playing_step(const LabSequencer *s, int track)
{
    if (!s->playing) return -1;
    double straight = phrase_unwarp(s->position, s->effective[track]);
    return (uint64_t)(straight - s->origin) / LAB_STEP;
}

static bool sounding(const LabPlayback *p, int pitch)
{
    return p->sequence[pitch] || p->held[LAB_KEYBOARD][pitch] ||
           (!p->monitor_blocked && (p->held[LAB_MIDI][pitch] || p->sustained[pitch]));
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
    seq_voice(s, t, lab_notes(sounding_pattern(s), t)[i].pitch, 0);
}

static void release_track(LabSequencer *s, int t)
{
    for (int i = 0; i < sounding_pattern(s)->used[t]; ++i) release_slot(s, t, i);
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
    lab_project_clear(&s->project);
    memset(s, 0, sizeof *s);
    lab_project_init(&s->project);
    s->armed = s->recording = s->queued = s->entry = s->take_pattern = -1;
    s->output = output;
    s->context = context;
    lab_swing(s);
    for (int t = 0; t < LAB_TRACKS; ++t)
        if (s->project.tracks[t].engine == ENGINE_AMY)
            output(context, LAB_PATCH, t, s->project.tracks[t].patch, s->project.tracks[t].voices);
}

static void assign_deadline(LabSequencer *s, int t, int i)
{
    double onset = s->origin + lab_notes(sounding_pattern(s), t)[i].start;
    s->playback[t].deadlines[i] = (LabDeadline){
        .sent = s->playing && phrase_warp(onset, s->effective[t]) < s->position
    };
}

int lab_insert(LabSequencer *s, int t, LabNote n)
{
    int i = lab_add(&s->project, t, n);
    if (i >= 0) {
        if (s->project.edit == s->sound) assign_deadline(s, t, i);
        ++s->revision;
    } else ++s->dropped;
    return i;
}

void lab_remove(LabSequencer *s, int t, int i)
{
    LabPattern *pattern = &s->project.patterns[s->project.edit];
    LabNote *notes = lab_notes(pattern, t);
    if (s->project.edit == s->sound) release_slot(s, t, i);
    notes[i] = (LabNote){0};
    unsigned used = pattern->used[t];
    while (used && !notes[used-1].id) --used;
    lab_pattern_resize_notes(pattern, t, used);
    ++s->revision;
}

void lab_pitch(LabSequencer *s, int t, int i, int pitch)
{
    LabNote *n = &lab_notes(&s->project.patterns[s->project.edit], t)[i];
    if (n->pitch == pitch) return;
    if (s->project.edit == s->sound) release_slot(s, t, i);
    n->pitch = pitch;
    if (s->project.edit == s->sound) assign_deadline(s, t, i);
    ++s->revision;
}

void lab_refresh_track(LabSequencer *s, int track)
{
    release_track(s, track);
    for (int i = 0; i < sounding_pattern(s)->used[track]; ++i) assign_deadline(s, track, i);
}

void lab_pattern_changed(LabSequencer *s, int track)
{
    if (s->project.edit == s->sound) lab_refresh_track(s, track);
}

static void release_sequence(LabSequencer *s)
{
    for (int t = 0; t < LAB_TRACKS; ++t) release_track(s, t);
}

static void enter_pattern(LabSequencer *s, int slot, uint64_t origin)
{
    s->sound = slot;
    s->origin = origin;
    ++s->cycle;
    for (int t = 0; t < LAB_TRACKS; ++t)
        memset(s->playback[t].deadlines, 0,
               sounding_pattern(s)->used[t] * sizeof s->playback[t].deadlines[0]);
}

bool lab_select_playback(LabSequencer *s, int slot)
{
    if (slot < 0 || slot >= LAB_PATTERNS || !s->project.patterns[slot].id ||
        s->project.song_mode || s->armed >= 0 || s->take_playback) return false;
    if (s->playing) s->queued = slot == s->sound ? -1 : slot;
    else {
        s->project.playback_id = s->project.patterns[slot].id;
        ++s->revision;
    }
    return true;
}

static void finish_note(LabCapture *n, double end, unsigned limit)
{
    double duration = end - n->start;
    if (duration < 1) duration = 1;
    if (duration > limit) duration = limit;
    n->note.duration = (uint32_t)(duration + .5);
}

static void finish_take(LabSequencer *s, double end)
{
    const int t = s->recording;
    s->recording = -1;
    if (t < 0 || !s->captured || s->take_failed) return;
    LabPattern *pattern = sounding_pattern(s);
    if (UINT32_MAX - s->project.next_id < s->captured ||
        s->captured > pattern->used[t] + lab_pattern_note_room(pattern)) {
        ++s->dropped;
        return;
    }
    release_track(s, t);
    lab_pattern_resize_notes(pattern, t, 0);
    for (unsigned i = 0; i < s->captured; ++i) {
        LabCapture *n = &s->take[i];
        if (!n->note.duration) finish_note(n, end, length(s));
        int slot = lab_add_to(&s->project, pattern, t, n->note);
        if (slot >= 0) assign_deadline(s, t, slot);
    }
    ++s->revision;
}

static void begin_take(LabSequencer *s)
{
    s->recording = s->armed;
    s->take_playback = true;
    s->armed = -1;
    s->captured = 0;
    s->take_failed = false;
}

static int entry_pattern(const LabSequencer *s, int entry)
{
    return lab_pattern_find(&s->project, s->project.entries[entry].pattern);
}

void lab_advance(LabSequencer *s, uint64_t frame)
{
    s->frame = frame;
    if (!s->playing) return;
    s->position = s->anchor + (frame - s->anchor_frame) * s->project.bpm * TICKS_PER_FRAME;
    lab_swing(s);
    while (s->playing && s->position >= s->origin + length(s)) {
        const uint64_t boundary = s->origin + length(s);
        const bool took = s->take_playback;
        release_sequence(s);
        finish_take(s, boundary);
        s->take_playback = false;
        int next = s->sound;
        if (s->armed >= 0) {
            next = s->take_pattern;
            begin_take(s);
        } else if (s->project.song_mode && s->entry >= 0) {
            if (!took && ++s->repeat >= s->project.entries[s->entry].repeats) {
                s->repeat = 0;
                if (++s->entry == s->project.entry_count) {
                    if (!s->project.song_loop) {
                        s->playing = false;
                        if (s->transport_output) s->transport_output(s->context, false, -1);
                        s->song_finished = true;
                        s->entry = -1;
                        break;
                    }
                    s->entry = 0;
                }
            }
            next = entry_pattern(s, s->entry);
        } else if (s->queued >= 0) {
            next = s->queued;
            s->project.playback_id = s->project.patterns[next].id;
            s->queued = -1;
            ++s->revision;
        } else if (took) {
            if (s->project.song_mode) {
                /* A take started from stop has no arrangement entry to resume. */
                s->playing = false;
                if (s->transport_output) s->transport_output(s->context, false, -1);
                break;
            }
            next = lab_pattern_find(&s->project, s->project.playback_id);
        }
        enter_pattern(s, next, boundary);
    }
}

static bool drum_enabled(const LabTrack *track, int pitch)
{
    int lane = drum_lane(pitch);
    return lane >= 0 && !(track->lane_mutes & (1u << lane)) &&
           instrument_voice(instrument_descriptor(track->engine), pitch) >= 0;
}

static void drum_dispatch(LabSequencer *s, const LabPattern *pattern, int t)
{
    const LabTrack *track = &s->project.tracks[t];
    const LabNote *notes = lab_notes_const(pattern, t);
    double straight = phrase_unwarp(s->position, s->effective[t]);
    int step = lab_playing_step(s, t);
    /* Dispatch hits just before a step edge with their original controls. */
    for (int phase = 0; phase < 2; ++phase) {
        for (int i = 0; i < pattern->used[t]; ++i) {
            const LabNote *n = &notes[i];
            LabDeadline *d = &s->playback[t].deadlines[i];
            const int hit_step = n->start / LAB_STEP;
            if (!n->id || d->sent || s->origin + n->start > straight ||
                (hit_step == step) != (phase == 1)) continue;
            d->sent = true;
            if (!lab_sequence_audible(&s->project, t) || s->recording == t || !drum_enabled(track, n->pitch)) continue;
            if (s->drum_control) s->drum_control(s->context, LAB_PARAMETERS, t, hit_step, 0);
            send(s, t, n->pitch, n->velocity);
        }
    }
    if (s->drum_control) s->drum_control(s->context, LAB_PARAMETERS, t, step, 0);
}

void lab_dispatch(LabSequencer *s)
{
    if (!s->playing) return;
    const LabPattern *pattern = sounding_pattern(s);
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const LabTrack *track = &s->project.tracks[t];
        if (!track->id) continue;
        if (track->kind == TRACK_DRUM) {
            drum_dispatch(s, pattern, t);
            continue;
        }
        const LabNote *notes = lab_notes_const(pattern, t);
        const double straight = phrase_unwarp(s->position, s->effective[t]);
        LabPlayback *p = &s->playback[t];
        for (int i = 0; i < pattern->used[t]; ++i) {
            LabDeadline *d = &p->deadlines[i];
            if (d->active && straight >= s->origin + notes[i].start + notes[i].duration) release_slot(s, t, i);
        }
        for (int i = 0; i < pattern->used[t]; ++i) {
            LabDeadline *d = &p->deadlines[i];
            const LabNote *n = &notes[i];
            const double onset = s->origin + n->start;
            if (!n->id || d->sent || straight < onset) continue;
            d->sent = true;
            if (!lab_sequence_audible(&s->project, t) || s->recording == t) continue;
            s->output(s->context, LAB_PARAMETERS, t, n->start / LAB_STEP, 0);
            seq_voice(s, t, n->pitch, n->velocity);
            d->active = true;
        }
        s->output(s->context, LAB_PARAMETERS, t, lab_playing_step(s, t), 0);
    }
}

void lab_stop(LabSequencer *s)
{
    if (s->recording >= 0)
        finish_take(s, phrase_unwarp(s->position, s->effective[s->recording]));
    if (s->playing && s->transport_output) s->transport_output(s->context, false, -1);
    s->armed = s->queued = s->entry = -1;
    s->playing = s->song_finished = s->take_playback = false;
    release_sequence(s);
    lab_swing(s);
    if (s->drum_control)
        for (int t = 0; t < LAB_TRACKS; ++t) {
            if (s->project.tracks[t].kind != TRACK_DRUM) continue;
            s->drum_control(s->context, LAB_PARAMETERS, t, -1, 0);
            s->drum_control(s->context, LAB_DRUM_RESET, t, 0, 0);
        }
}

bool lab_start_entry(LabSequencer *s, int entry)
{
    const bool song = s->project.song_mode && s->armed < 0;
    if (s->playing || s->song_finished || (song && (entry < 0 || entry >= s->project.entry_count))) return false;
    s->position = s->anchor = 0;
    s->anchor_frame = s->frame;
    s->song_finished = false;
    s->entry = song ? entry : -1;
    s->repeat = 0;
    lab_swing(s);
    s->playing = true;
    const int slot = s->armed >= 0 ? s->take_pattern :
                     song ? entry_pattern(s, entry) : lab_pattern_find(&s->project, s->project.playback_id);
    enter_pattern(s, slot, 0);
    if (s->armed >= 0) begin_take(s);
    if (s->transport_output) s->transport_output(s->context, true, s->entry);
    return true;
}

void lab_transport(LabSequencer *s)
{
    if (s->playing) lab_stop(s);
    else lab_start_entry(s, 0);
}

void lab_arm(LabSequencer *s, int track)
{
    if (s->recording >= 0 || s->armed == track) {
        s->recording = s->armed = -1;
    } else {
        if (track < 0 || track >= LAB_TRACKS || !s->project.tracks[track].id ||
            !lab_pattern_reserve(&s->project.patterns[s->project.edit])) { ++s->dropped; return; }
        s->armed = track;
        s->take_pattern = s->project.edit;
        s->queued = -1;
    }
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
    if (s->captured == (unsigned)lab_note_capacity(s->project.tracks[t].kind)) {
        ++s->dropped;
        s->take_failed = true;
        return;
    }
    s->take[s->captured++] = (LabCapture){
        .note={.pitch=pitch, .velocity=velocity, .start=lab_clamp((int)(straight - s->origin), 0, length(s)-1)},
        .start=straight, .source=source};
}

void lab_live(LabSequencer *s, int t, LabSource source, int pitch, int velocity)
{
    if (t < 0 || t >= LAB_TRACKS || pitch < 0 || pitch > 127) return;
    LabTrack *track = &s->project.tracks[t];
    if (!track->id) return;
    if (track->kind == TRACK_DRUM) {
        if (!velocity || instrument_voice(instrument_descriptor(track->engine), pitch) < 0) return;
        if (!s->playing && s->armed == t) lab_transport(s);
        unsigned captured = s->captured;
        record(s, t, source, pitch, velocity);
        if (s->captured > captured)
            s->take[s->captured - 1].note.duration = 1;
        int step = lab_playing_step(s, t);
        if (s->drum_control) s->drum_control(s->context, LAB_PARAMETERS, t, step, 0);
        if (drum_enabled(track, pitch)) send(s, t, pitch, velocity);
        return;
    }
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

static bool change_allocation(LabSequencer *s, int t, int id, int voices)
{
    LabTrack *track = &s->project.tracks[t];
    if (track->engine != ENGINE_AMY || (track->patch == id && track->voices == voices) ||
        !lab_resources_fit(&s->project, t, id, voices) ||
        (s->can_allocate && !s->can_allocate(s->context, t, id, voices))) return false;
    release_track(s, t);
    lab_release_source(s, t, LAB_KEYBOARD);
    lab_release_source(s, t, LAB_MIDI);
    if (track->patch != id) {
        memset(s->project.synth_base[t], 0, sizeof s->project.synth_base[t]);
        memset(s->project.synth_edits[t], 0, sizeof s->project.synth_edits[t]);
        s->project.synth_controls[t].bank = 0;
    }
    track->patch = id;
    track->voices = voices;
    s->output(s->context, LAB_PATCH, t, id, voices);
    s->output(s->context, LAB_LEVEL, t, track->level, 0);
    ++s->revision;
    return true;
}

bool lab_change_patch(LabSequencer *s, int t, int id)
{
    return t >= 0 && t < LAB_TRACKS && change_allocation(s, t, id, s->project.tracks[t].voices);
}

bool lab_change_voices(LabSequencer *s, int t, int voices)
{
    return t >= 0 && t < LAB_TRACKS && change_allocation(s, t, s->project.tracks[t].patch, voices);
}

bool lab_change_engine(LabSequencer *s, int t, EngineId id)
{
    const InstrumentDescriptor *d = instrument_descriptor(id);
    LabTrack *track = &s->project.tracks[t];
    if (!d || d->kind != TRACK_DRUM || d->kind != track->kind || id == track->engine ||
        s->armed == t || s->recording == t) return false;
    const EngineId previous = track->engine;
    track->engine = id;
    const bool controls_fit = lab_cc_valid(&s->project);
    track->engine = previous;
    if (!controls_fit || (s->prepare_kit && !s->prepare_kit(s->context, track->kit_slot, id))) return false;
    if (s->drum_control) s->drum_control(s->context, LAB_DRUM_RESET, t, 0, 0);
    track->engine = id;
    track->patch = d->patches[0].id;
    if (s->drum_control) s->drum_control(s->context, LAB_DRUM_RESET, t, 0, 0);
    ++s->revision;
    return true;
}

void lab_level(LabSequencer *s, int t, int level)
{
    s->project.tracks[t].level = level;
    if (s->project.tracks[t].engine == ENGINE_AMY) s->output(s->context, LAB_LEVEL, t, level, 0);
    ++s->revision;
}

static void release_inaudible(LabSequencer *s)
{
    for (int t = 0; t < LAB_TRACKS; ++t)
        if (!lab_sequence_audible(&s->project, t)) release_track(s, t);
}

void lab_mute(LabSequencer *s, int t)
{
    s->project.tracks[t].mute ^= 1;
    release_inaudible(s);
    ++s->revision;
}

void lab_solo(LabSequencer *s, int t)
{
    s->project.tracks[t].solo ^= 1;
    release_inaudible(s);
    ++s->revision;
}

void lab_panic_track(LabSequencer *s, int t)
{
    if (!s->project.tracks[t].id) return;
    release_track(s, t);
    lab_release_source(s, t, LAB_KEYBOARD);
    lab_release_source(s, t, LAB_MIDI);
    if (s->project.tracks[t].kind == TRACK_DRUM && s->drum_control)
        s->drum_control(s->context, LAB_DRUM_RESET, t, 0, 0);
    else s->output(s->context, LAB_PANIC, t, 0, 0);
}

bool lab_delete_track(LabSequencer *s, int t)
{
    if (s->project.track_count <= 1 || !s->project.tracks[t].id) return false;
    if (s->armed == t) s->armed = -1;
    if (s->recording == t) s->recording = -1;
    lab_panic_track(s, t);
    s->output(s->context, LAB_FREE, t, 0, 0);
    memset(&s->playback[t], 0, sizeof s->playback[t]);
    lab_track_delete(&s->project, t);
    ++s->revision;
    return true;
}

void lab_install(LabSequencer *s, const LabProject *project)
{
    LabProject *prepared = calloc(1, sizeof *prepared);
    if (!prepared) return;
    if (!lab_project_copy(prepared, project)) { free(prepared); return; }
    s->recording = -1;
    lab_stop(s);
    for (int t = 0; t < LAB_TRACKS; ++t) {
        if (!s->project.tracks[t].id) continue;
        lab_panic_track(s, t);
        s->output(s->context, LAB_FREE, t, 0, 0);
    }
    lab_project_clear(&s->project);
    s->project = *prepared;
    free(prepared);
    memset(s->playback, 0, sizeof s->playback);
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const LabTrack *track = &project->tracks[t];
        if (track->engine != ENGINE_AMY) continue;
        s->output(s->context, LAB_PATCH, t, track->patch, track->voices);
        s->output(s->context, LAB_LEVEL, t, track->level, 0);
    }
    enter_pattern(s, lab_pattern_find(project, project->playback_id), 0);
    s->position = 0;
    lab_swing(s);
    ++s->revision;
}
