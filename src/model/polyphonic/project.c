#include "project.h"
#include "timing_demo.h"
#include <string.h>

int lab_clamp(int value, int min, int max)
{
    return value < min ? min : value > max ? max : value;
}

void lab_project_init(LabProject *p)
{
    memset(p, 0, sizeof *p);
    p->bpm = 120;
    p->swing = 50;
    p->bars = LAB_BARS;
    p->midi = 1;
    p->next_id = 1;
    p->tracks[0] = (LabTrack){.name="Bass", .kind=TRACK_MELODIC, .engine=ENGINE_AMY, .patch=lab_default_patch(0), .level=100, .channel=1};
    p->tracks[1] = (LabTrack){.name="Chords", .kind=TRACK_MELODIC, .engine=ENGINE_AMY, .patch=lab_default_patch(1), .level=100, .channel=2};
    p->tracks[LAB_DRUM] = (LabTrack){.name="Drums", .kind=TRACK_DRUM, .engine=ENGINE_6W6,
                                    .level=80, .channel=10};
}

int lab_add(LabProject *p, int track, LabNote note)
{
    if (track < 0 || track >= LAB_TRACKS || p->next_id == UINT32_MAX) return -1;
    if (p->tracks[track].kind == TRACK_DRUM && drum_lane(note.pitch) < 0) return -1;
    for (int i = 0; i < LAB_NOTES; ++i) {
        LabNote *slot = &p->tracks[track].notes[i];
        if (slot->id) continue;
        note.id = p->next_id++;
        *slot = note;
        return i;
    }
    return -1;
}

static void append_demo_note(void *context, int track, int pitch, unsigned start,
                             unsigned duration, bool accent)
{
    lab_add(context, track, (LabNote){.start=start, .duration=duration,
                                     .pitch=pitch, .velocity=accent ? 104 : 89});
}

void lab_project_demo(LabProject *p)
{
    lab_project_init(p);
    p->tracks[1].swing = 50;
    strcpy(p->tracks[1].name, "Reference");
    timing_demo_notes(append_demo_note, p);
}

void lab_project_groove(LabProject *p)
{
    lab_project_demo(p);
    strcpy(p->tracks[1].name, "Chords");
    p->tracks[1].patch = 135;
    p->swing = 55;
    p->tracks[0].swing = 60;
    p->tracks[LAB_DRUM].swing = 65;
    for (int bar = 0; bar < LAB_BARS; ++bar) {
        for (int step = 0; step < LAB_STEPS; ++step) {
            unsigned start = (bar * LAB_STEPS + step) * LAB_STEP;
            if (step % 4 == 0 || step == 14)
                lab_add(p, LAB_DRUM, (LabNote){.start=start, .duration=1, .pitch=36, .velocity=114});
            if (step == 4 || step == 12)
                lab_add(p, LAB_DRUM, (LabNote){.start=start, .duration=1, .pitch=38, .velocity=106});
            if (step % 2 == 0 || step == 11)
                lab_add(p, LAB_DRUM, (LabNote){.start=start, .duration=1, .pitch=42,
                                              .velocity=step % 4 ? 91 : 67});
            if (step == 7 || step == 15)
                lab_add(p, LAB_DRUM, (LabNote){.start=start, .duration=1, .pitch=46, .velocity=89});
        }
    }
    const InstrumentDescriptor *d = instrument_descriptor(ENGINE_6W6);
    int decay = instrument_parameter(d, "oh_decay", 46);
    lab_automation_set(&p->kits[0], decay, 7, 22);
    lab_automation_set(&p->kits[0], decay, 15, 127);
    lab_automation_set(&p->kits[0], decay, 23, 30);
    lab_automation_set(&p->kits[0], decay, 31, 120);
}

int lab_automation_find(const LabKit *kit, int parameter, int step)
{
    for (int i = 0; i < kit->count; ++i)
        if (kit->events[i].parameter == parameter && kit->events[i].step == step) return i;
    return -1;
}

bool lab_automation_set(LabKit *kit, int parameter, int step, int value)
{
    if (parameter < 0 || parameter >= DRUM_CONTROLS || step < 0 || step >= LAB_BARS * LAB_STEPS ||
        value < -1 || value > 127) return false;
    int slot = lab_automation_find(kit, parameter, step);
    if (value == -1) {
        if (slot < 0) return false;
        --kit->count;
        memmove(kit->events + slot, kit->events + slot + 1,
                (kit->count - slot) * sizeof kit->events[0]);
        kit->events[kit->count] = (LabAutomation){0};
        return true;
    }
    if (slot < 0) {
        if (kit->count >= LAB_AUTOMATION) return false;
        slot = kit->count++;
    }
    kit->events[slot] = (LabAutomation){parameter, step, value};
    return true;
}

void lab_automation_values(const LabKit *kit, unsigned count, int step, int values[DRUM_CONTROLS])
{
    int latest[DRUM_CONTROLS];
    for (unsigned i = 0; i < count; ++i) {
        values[i] = kit->base[i] - 1;
        latest[i] = -1;
    }
    for (unsigned i = 0; step >= 0 && i < kit->count; ++i) {
        const LabAutomation *event = &kit->events[i];
        unsigned parameter = event->parameter;
        if (event->step > step || event->step <= latest[parameter]) continue;
        values[parameter] = event->value;
        latest[parameter] = event->step;
    }
}

static bool track_name_valid(const char name[13])
{
    const char *end = memchr(name, 0, 13);
    if (!end || !name[0] || name[0] == ' ') return false;
    for (const char *c = name; c < end; ++c)
        if (*c < ' ' || *c > '~') return false;
    return true;
}

bool lab_project_valid(const LabProject *p)
{
    if (p->bars != LAB_BARS || p->bpm < 40 || p->bpm > 240 ||
        p->swing < 50 || p->swing > 75 || !p->next_id ||
        (p->midi != 0 && p->midi != 1)) return false;
    int patches[LAB_SYNTHS];
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const LabTrack *track = &p->tracks[t];
        const InstrumentDescriptor *d = instrument_descriptor(track->engine);
        TrackKind kind = t == LAB_DRUM ? TRACK_DRUM : TRACK_MELODIC;
        if (!d || d->kind != kind || track->kind != kind || !track_name_valid(track->name) ||
            track->level < 0 || track->level > 100 || track->mute < 0 || track->mute > 1 ||
            track->channel < 1 || track->channel > 16 ||
            (track->swing && (track->swing < 50 || track->swing > 75))) return false;
        bool patch_valid = false;
        for (unsigned i = 0; i < d->patch_count; ++i) patch_valid |= track->patch == d->patches[i].id;
        if (!patch_valid || track->lane_mutes >> DRUM_LANES ||
            (kind == TRACK_MELODIC && track->lane_mutes)) return false;
        if (t < LAB_SYNTHS) patches[t] = track->patch;
        for (int i = 0; i < LAB_NOTES; ++i) {
            const LabNote *n = &track->notes[i];
            if (!n->id) continue;
            if (n->id >= p->next_id || n->start >= (unsigned)p->bars * LAB_BAR || !n->duration ||
                n->duration > (unsigned)p->bars * LAB_BAR || n->pitch > 127 ||
                !n->velocity || n->velocity > 127 ||
                (kind == TRACK_DRUM && drum_lane(n->pitch) < 0)) return false;
            for (int u = 0; u <= t; ++u)
                for (int j = 0; j < (u == t ? i : LAB_NOTES); ++j)
                    if (p->tracks[u].notes[j].id == n->id) return false;
        }
    }
    for (int k = 0; k < DRUM_KITS; ++k) {
        const LabKit *kit = &p->kits[k];
        const InstrumentDescriptor *d = instrument_descriptor(ENGINE_6W6 + k);
        if (kit->count > LAB_AUTOMATION) return false;
        for (unsigned i = 0; i < DRUM_CONTROLS; ++i)
            if (kit->base[i] && (i >= d->parameter_count ||
                kit->base[i] - 1 < d->parameters[i].minimum ||
                kit->base[i] - 1 > d->parameters[i].maximum)) return false;
        for (int i = 0; i < kit->count; ++i) {
            const LabAutomation *e = &kit->events[i];
            if (e->parameter >= d->parameter_count || e->step >= LAB_BARS * LAB_STEPS ||
                !d->parameters[e->parameter].automatable ||
                e->value < d->parameters[e->parameter].minimum ||
                e->value > d->parameters[e->parameter].maximum ||
                lab_automation_find(kit, e->parameter, e->step) != i) return false;
        }
    }
    return lab_patches_fit(patches);
}
