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
    p->tracks[0] = (LabTrack){.name="Bass", .patch=lab_default_patch(0), .level=100, .channel=1};
    p->tracks[1] = (LabTrack){.name="Chords", .patch=lab_default_patch(1), .level=100, .channel=2};
}

int lab_add(LabProject *p, int track, LabNote note)
{
    if (p->next_id == UINT32_MAX) return -1;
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
    int patches[LAB_TRACKS];
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const LabTrack *track = &p->tracks[t];
        const LabPatch *patch = lab_patch(track->patch);
        if (!patch || !track_name_valid(track->name) ||
            track->level < 0 || track->level > 100 || track->mute < 0 || track->mute > 1 ||
            track->channel < 1 || track->channel > 16 ||
            (track->swing && (track->swing < 50 || track->swing > 75))) return false;
        patches[t] = track->patch;
        for (int i = 0; i < LAB_NOTES; ++i) {
            const LabNote *n = &track->notes[i];
            if (!n->id) continue;
            if (n->id >= p->next_id || n->start >= (unsigned)p->bars * LAB_BAR || !n->duration ||
                n->duration > (unsigned)p->bars * LAB_BAR || n->pitch > 127 ||
                !n->velocity || n->velocity > 127) return false;
            for (int u = 0; u <= t; ++u)
                for (int j = 0; j < (u == t ? i : LAB_NOTES); ++j)
                    if (p->tracks[u].notes[j].id == n->id) return false;
        }
    }
    return lab_patches_fit(patches);
}
