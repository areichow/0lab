#include "project.h"
#include <string.h>

const LabPatch lab_patches[] = {
    {31,6,"Synth Bass I"}, {18,6,"Xylophone"}, {4,6,"Moving Strings"},
    {14,6,"Juno Elect Piano I"}, {129,8,"DX7 Brass 2"}, {135,8,"DX7 Piano 1"},
};
const unsigned lab_patch_count = sizeof lab_patches / sizeof *lab_patches;

const LabPatch *lab_patch(int id)
{
    for (unsigned i = 0; i < lab_patch_count; ++i)
        if (lab_patches[i].id == id) return &lab_patches[i];
    return NULL;
}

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
    p->tracks[0] = (LabTrack){.name="Bass", .patch=31, .level=100, .channel=1};
    p->tracks[1] = (LabTrack){.name="Chords", .patch=18, .level=100, .channel=2};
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

void lab_project_demo(LabProject *p)
{
    Phrase demo;
    /* The legacy renderer and the loadable example use the same fixture. */
    phrase_init(&demo, NULL, NULL);
    phrase_demo_notes(&demo);
    lab_project_init(p);
    p->tracks[1].swing = demo.swing[1];
    strcpy(p->tracks[1].name, "Reference");
    for (unsigned i = 0; i < demo.count; ++i) {
        const PhraseNote *n = &demo.notes[i];
        lab_add(p, n->part, (LabNote){.start=n->start, .duration=n->duration,
                .pitch=n->note, .velocity=n->accent ? 104 : 89});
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
    unsigned oscs = 0;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const LabTrack *track = &p->tracks[t];
        const LabPatch *patch = lab_patch(track->patch);
        if (!patch || !track_name_valid(track->name) ||
            track->level < 0 || track->level > 100 || track->mute < 0 || track->mute > 1 ||
            track->channel < 1 || track->channel > 16 ||
            (track->swing && (track->swing < 50 || track->swing > 75))) return false;
        oscs += patch->oscs * LAB_VOICES;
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
    return oscs <= LAB_OSCS;
}
