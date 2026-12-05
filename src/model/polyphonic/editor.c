#include "editor.h"

int lab_tones(const LabEditor *e, const LabProject *p, int slots[LAB_NOTES])
{
    int count = 0;
    const LabTrack *t = &p->tracks[e->track];
    unsigned step = e->bar * LAB_STEPS + e->step;
    for (int i = 0; i < LAB_NOTES; ++i)
        if (t->notes[i].id && t->notes[i].start / LAB_STEP == step &&
            (t->kind != TRACK_DRUM || t->notes[i].pitch == e->lane))
            slots[count++] = i;
    return count;
}

static bool in_bar(const LabNote *n, int bar)
{
    return n->id && n->start / LAB_BAR == (unsigned)bar;
}

const char *lab_edit(LabEditor *e, LabSequencer *s, LabEdit action, int value)
{
    LabTrack *t = &s->project.tracks[e->track];
    unsigned offset = e->bar * LAB_BAR;
    if (action == ED_COPY) {
        e->clip_count = 0;
        e->clip_kind = t->kind;
        for (int i = 0; i < LAB_NOTES; ++i) {
            if (!in_bar(&t->notes[i], e->bar)) continue;
            LabNote n = t->notes[i];
            n.start -= offset;
            e->clipboard[e->clip_count++] = n;
        }
        return "Bar copied";
    }
    if (action == ED_PASTE) {
        if (e->clip_count && e->clip_kind != t->kind) return "Cannot paste across track kinds";
        if (!e->clip_count) return "Clipboard empty";
        unsigned free = 0;
        for (int i = 0; i < LAB_NOTES; ++i) free += !t->notes[i].id;
        if (free < e->clip_count || UINT32_MAX - s->project.next_id < e->clip_count)
            return "Bar does not fit";
        for (unsigned i = 0; i < e->clip_count; ++i) {
            LabNote n = e->clipboard[i];
            n.start += offset;
            lab_insert(s, e->track, n);
        }
        return "Bar pasted";
    }
    if (action == ED_TRANSPOSE) {
        if (t->kind == TRACK_DRUM) return "Drum lanes use fixed notes";
        for (int i = 0; i < LAB_NOTES; ++i) {
            const LabNote *n = &t->notes[i];
            if (in_bar(n, e->bar) && (n->pitch + value < 0 || n->pitch + value > 127))
                return "Bar pitch out of range";
        }
        for (int i = 0; i < LAB_NOTES; ++i)
            if (in_bar(&t->notes[i], e->bar))
                lab_pitch(s, e->track, i, t->notes[i].pitch + value);
        return "Bar transposed";
    }
    int slots[LAB_NOTES];
    int count = lab_tones(e, &s->project, slots);
    if (action == ED_ADD) {
        if (value < 0 || value > 127) return "Note out of range";
        if (t->kind == TRACK_DRUM) {
            if (instrument_voice(instrument_descriptor(t->engine), value) < 0) return "Lane unavailable";
            e->lane = value;
            count = lab_tones(e, &s->project, slots);
        }
        for (int j = 0; j < count; ++j) {
            if (t->notes[slots[j]].pitch != value) continue;
            e->tone = j;
            return "Note selected";
        }
        int added = lab_insert(s, e->track, (LabNote){
            .start=offset + e->step * LAB_STEP, .duration=t->kind == TRACK_DRUM ? 1 : LAB_STEP,
            .pitch=value, .velocity=96});
        if (added < 0) return "Track full";
        for (int j = 0; j < count && slots[j] < added; ++j) e->tone = j + 1;
        if (!count || slots[0] > added) e->tone = 0;
        return "Note added";
    }
    if (!count) return "Step empty";
    e->tone = lab_clamp(e->tone, 0, count - 1);
    int slot = slots[e->tone];
    LabNote *n = &t->notes[slot];
    switch (action) {
    case ED_DELETE:
        lab_remove(s, e->track, slot);
        return "Note deleted";
    case ED_PITCH:
        if (t->kind == TRACK_DRUM) return "Drum lanes use fixed notes";
        lab_pitch(s, e->track, slot, lab_clamp(n->pitch + value, 0, 127));
        return "Note pitch";
    case ED_VELOCITY:
        n->velocity = lab_clamp(n->velocity + value, 1, 127);
        break;
    case ED_DURATION:
        if (t->kind == TRACK_DRUM) return "Drum hits are one-shot";
        n->duration = lab_clamp((int)n->duration + value, 1, s->project.bars * LAB_BAR);
        break;
    default:
        return "Unknown edit";
    }
    ++s->revision;
    return action == ED_VELOCITY ? "Note velocity" : "Note duration";
}
