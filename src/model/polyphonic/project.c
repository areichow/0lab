#include "project.h"
#include "timing_demo.h"
#include <stdlib.h>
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
    p->midi = 1;
    p->next_id = p->next_pattern = 1;
    lab_pattern_create(p, -1, "Pattern 1", 2);
    p->playback_id = p->patterns[0].id;
    p->tracks[0] = (LabTrack){.name="Bass", .kind=TRACK_MELODIC, .engine=ENGINE_AMY, .patch=lab_default_patch(0), .level=100, .channel=1};
    p->tracks[1] = (LabTrack){.name="Chords", .kind=TRACK_MELODIC, .engine=ENGINE_AMY, .patch=lab_default_patch(1), .level=100, .channel=2};
    p->tracks[LAB_DRUM] = (LabTrack){.name="Drums", .kind=TRACK_DRUM, .engine=ENGINE_6W6,
                                    .level=80, .channel=10};
}

bool lab_bars_valid(int bars)
{
    return bars == 1 || bars == 2 || bars == 4 || bars == 8;
}

bool lab_pattern_name(const char *name)
{
    size_t size = strlen(name);
    return size && size <= 12 && name[0] != ' ' &&
           strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 _-") == size;
}

int lab_pattern_find(const LabProject *p, uint32_t id)
{
    for (int i = 0; id && i < LAB_PATTERNS; ++i)
        if (p->patterns[i].id == id) return i;
    return -1;
}

int lab_pattern_create(LabProject *p, int source, const char *name, int bars)
{
    if (!lab_pattern_name(name) || !lab_bars_valid(bars) || p->next_pattern == UINT32_MAX ||
        source < -1 || source >= LAB_PATTERNS || (source >= 0 && !p->patterns[source].id)) return -1;
    for (int i = 0; i < LAB_PATTERNS; ++i) {
        LabPattern *pattern = &p->patterns[i];
        if (pattern->id) continue;
        if (source >= 0) *pattern = p->patterns[source];
        else pattern->bars = bars;
        pattern->id = p->next_pattern++;
        strcpy(pattern->name, name);
        return i;
    }
    return -1;
}

unsigned lab_pattern_references(const LabProject *p, uint32_t id)
{
    unsigned count = 0;
    for (int i = 0; i < p->entry_count; ++i) count += p->entries[i].pattern == id;
    return count;
}

bool lab_pattern_delete(LabProject *p, int slot)
{
    if (slot < 0 || slot >= LAB_PATTERNS || !p->patterns[slot].id) return false;
    int replacement = -1;
    for (int i = 0; i < LAB_PATTERNS; ++i)
        if (i != slot && p->patterns[i].id) { replacement = i; break; }
    if (replacement < 0) return false;
    const uint32_t id = p->patterns[slot].id;
    int kept = 0;
    for (int i = 0; i < p->entry_count; ++i)
        if (p->entries[i].pattern != id) p->entries[kept++] = p->entries[i];
    p->entry_count = kept;
    memset(&p->patterns[slot], 0, sizeof p->patterns[slot]);
    if (p->edit == slot) p->edit = replacement;
    if (p->playback_id == id) p->playback_id = p->patterns[replacement].id;
    return true;
}

int lab_note_capacity(int track) { return track == LAB_DRUM ? LAB_NOTES : LAB_MELODIC_NOTES; }

const LabNote *lab_notes_const(const LabPattern *pattern, int track)
{
    return track == LAB_DRUM ? pattern->drums : pattern->melody[track];
}

LabNote *lab_notes(LabPattern *pattern, int track)
{
    return track == LAB_DRUM ? pattern->drums : pattern->melody[track];
}

static LabKit *automation(LabPattern *pattern, int track, int lane)
{
    return track == LAB_DRUM ? &pattern->kits[lane] : &pattern->levels[track];
}

LabTrim lab_pattern_trim(LabPattern *pattern, int bars, bool apply)
{
    LabTrim result = {0};
    if (!lab_bars_valid(bars)) return result;
    const unsigned length = bars * LAB_BAR;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        LabNote *notes = lab_notes(pattern, t);
        for (int i = 0; i < pattern->used[t]; ++i) {
            LabNote *n = &notes[i];
            if (!n->id) continue;
            if (n->start >= length) {
                ++result.notes;
                if (apply) *n = (LabNote){0};
            } else if (n->duration > length - n->start) {
                ++result.ends;
                if (apply) n->duration = length - n->start;
            }
        }
        if (apply)
            while (pattern->used[t] && !notes[pattern->used[t]-1].id) --pattern->used[t];
        for (int k = 0; k < (t == LAB_DRUM ? DRUM_KITS : 1); ++k) {
            LabKit *kit = automation(pattern, t, k);
            unsigned kept = 0;
            for (unsigned i = 0; i < kit->count; ++i) {
                if (kit->events[i].step >= bars * LAB_STEPS) ++result.points;
                else if (apply) kit->events[kept++] = kit->events[i];
            }
            if (apply) kit->count = kept;
        }
    }
    if (apply) pattern->bars = bars;
    return result;
}

void lab_pattern_rotate(LabPattern *pattern, int track, int steps)
{
    const int length = pattern->bars * LAB_STEPS;
    const int offset = (steps % length + length) % length;
    LabNote *notes = lab_notes(pattern, track);
    for (int i = 0; i < pattern->used[track]; ++i)
        if (notes[i].id) notes[i].start = (notes[i].start + offset * LAB_STEP) % (length * LAB_STEP);
    for (int k = 0; k < (track == LAB_DRUM ? DRUM_KITS : 1); ++k) {
        LabKit *kit = automation(pattern, track, k);
        for (int i = 0; i < kit->count; ++i)
            kit->events[i].step = (kit->events[i].step + offset) % length;
    }
}

int lab_add_to(LabProject *p, LabPattern *pattern, int track, LabNote note)
{
    const unsigned length = pattern->bars * LAB_BAR;
    if (track < 0 || track >= LAB_TRACKS || p->next_id == UINT32_MAX ||
        note.start >= length || !note.duration || note.duration > length ||
        !note.velocity || note.velocity > 127 || note.pitch > 127) return -1;
    if (track == LAB_DRUM && drum_lane(note.pitch) < 0) return -1;
    LabNote *notes = lab_notes(pattern, track);
    for (int i = 0; i < lab_note_capacity(track); ++i) {
        if (notes[i].id) continue;
        note.id = p->next_id++;
        notes[i] = note;
        if (i == pattern->used[track]) ++pattern->used[track];
        return i;
    }
    return -1;
}

int lab_add(LabProject *p, int track, LabNote note)
{
    return lab_add_to(p, &p->patterns[p->edit], track, note);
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
    for (int bar = 0; bar < p->patterns[0].bars; ++bar) {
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
    lab_automation_set(&p->patterns[0].kits[0], decay, 7, 22);
    lab_automation_set(&p->patterns[0].kits[0], decay, 15, 127);
    lab_automation_set(&p->patterns[0].kits[0], decay, 23, 30);
    lab_automation_set(&p->patterns[0].kits[0], decay, 31, 120);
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

void lab_automation_values(const LabKit *kit, const uint8_t *base, unsigned count, int step, int values[DRUM_CONTROLS])
{
    int latest[DRUM_CONTROLS];
    for (unsigned i = 0; i < count; ++i) {
        values[i] = base ? base[i] - 1 : -1;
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

const InstrumentDescriptor *lab_descriptor(const LabProject *p, int track)
{
    return instrument_descriptor(p->tracks[track].engine);
}

bool lab_parameter_available(const LabProject *p, int track, int parameter)
{
    const InstrumentDescriptor *d = lab_descriptor(p, track);
    return parameter >= 0 && (unsigned)parameter < d->parameter_count &&
        (track == LAB_DRUM || amy_parameter_available(p->tracks[track].patch, parameter));
}

int lab_parameter_default(const LabProject *p, int track, int parameter)
{
    if (track < LAB_SYNTHS) return amy_parameter_default(p->tracks[track].patch, parameter);
    return lab_descriptor(p, track)->parameters[parameter].initial;
}

int lab_parameter_base(const LabProject *p, int track, int parameter)
{
    if (track < LAB_SYNTHS && parameter == AMY_PARAM_LEVEL) return p->tracks[track].level;
    int raw = track == LAB_DRUM ? p->base[p->tracks[track].engine - ENGINE_6W6][parameter] :
        p->synth_base[track][parameter];
    return raw ? raw - 1 : lab_parameter_default(p, track, parameter);
}

LabKit *lab_parameter_lane(LabProject *p, int track, int slot)
{
    LabPattern *pattern = &p->patterns[slot];
    return track == LAB_DRUM ? &pattern->kits[p->tracks[track].engine - ENGINE_6W6] :
        &pattern->levels[track];
}

static bool track_name_valid(const char name[13])
{
    const char *end = memchr(name, 0, 13);
    if (!end || !name[0] || name[0] == ' ') return false;
    for (const char *c = name; c < end; ++c)
        if (*c < ' ' || *c > '~') return false;
    return true;
}

static int compare_ids(const void *a, const void *b)
{
    const uint32_t left = *(const uint32_t *)a, right = *(const uint32_t *)b;
    return (left > right) - (left < right);
}

int lab_control_bank_count(const LabProject *p, int track)
{
    int count = 0;
    const InstrumentDescriptor *d = lab_descriptor(p, track);
    for (unsigned i = 0; i < d->parameter_count; ++i)
        count += lab_parameter_available(p, track, i);
    return (count + LAB_ENCODERS - 1) / LAB_ENCODERS;
}

int lab_encoder_parameter(const LabProject *p, int track, int index)
{
    if (index < 0 || index >= LAB_ENCODERS) return -1;
    const LabControlBank *bank = track == LAB_DRUM ? &p->drum_controls[p->tracks[track].engine - ENGINE_6W6] :
        &p->synth_controls[track];
    int remaining = bank->bank * LAB_ENCODERS + index;
    const InstrumentDescriptor *d = lab_descriptor(p, track);
    for (unsigned i = 0; i < d->parameter_count; ++i)
        if (lab_parameter_available(p, track, i) && remaining-- == 0) return i;
    return -1;
}

bool lab_cc_allowed(int cc)
{
    return cc >= 0 && cc < 120 && cc != 64;
}

bool lab_cc_valid(const LabProject *p)
{
    bool used[16][128] = {{0}};
    for (int t = 0; t < LAB_SYNTHS; ++t) {
        const LabControlBank *bank = &p->synth_controls[t];
        bool *channel = used[p->tracks[t].channel - 1];
        if (bank->bank >= lab_control_bank_count(p, t)) return false;
        for (int i = 0; i < DRUM_CONTROLS; ++i) {
            if (!bank->cc[i]) continue;
            const int cc = bank->cc[i] - 1;
            if (i >= AMY_PARAMS || !lab_cc_allowed(cc) || channel[cc]) return false;
            channel[cc] = true;
        }
    }
    for (int k = 0; k < DRUM_KITS; ++k) {
        const LabControlBank *bank = &p->drum_controls[k];
        const InstrumentDescriptor *d = instrument_descriptor(ENGINE_6W6 + k);
        bool channel[128];
        memcpy(channel, used[p->tracks[LAB_DRUM].channel - 1], sizeof channel);
        if (bank->bank >= (d->parameter_count + LAB_ENCODERS - 1) / LAB_ENCODERS) return false;
        for (int i = 0; i < DRUM_CONTROLS; ++i) {
            if (!bank->cc[i]) continue;
            const int cc = bank->cc[i] - 1;
            if ((unsigned)i >= d->parameter_count || !lab_cc_allowed(cc) || channel[cc]) return false;
            channel[cc] = true;
        }
    }
    return true;
}

bool lab_project_valid(const LabProject *p)
{
    if (p->edit < 0 || p->edit >= LAB_PATTERNS || !p->patterns[p->edit].id ||
        lab_pattern_find(p, p->playback_id) < 0 || !p->next_pattern ||
        p->entry_count < 0 || p->entry_count > LAB_ENTRIES || p->bpm < 40 || p->bpm > 240 ||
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
        if (t < LAB_SYNTHS) {
            patches[t] = track->patch;
            if (p->synth_base[t][AMY_PARAM_LEVEL]) return false;
            for (int i = 1; i < AMY_PARAMS; ++i) {
                const int value = p->synth_base[t][i] - 1;
                if (value >= 0 && (!amy_parameter_available(track->patch, i) ||
                    value < d->parameters[i].minimum || value > d->parameters[i].maximum)) return false;
            }
        }
    }
    for (int i = 0; i < p->entry_count; ++i)
        if (lab_pattern_find(p, p->entries[i].pattern) < 0 ||
            !p->entries[i].repeats || p->entries[i].repeats > LAB_REPEATS) return false;
    for (int k = 0; k < DRUM_KITS; ++k) {
        const InstrumentDescriptor *d = instrument_descriptor(ENGINE_6W6 + k);
        for (unsigned i = 0; i < DRUM_CONTROLS; ++i)
            if (p->base[k][i] && (i >= d->parameter_count ||
                p->base[k][i] - 1 < d->parameters[i].minimum ||
                p->base[k][i] - 1 > d->parameters[i].maximum)) return false;
    }
    for (int slot = 0; slot < LAB_PATTERNS; ++slot) {
        const LabPattern *pattern = &p->patterns[slot];
        if (!pattern->id) continue;
        if (pattern->id >= p->next_pattern || lab_pattern_find(p, pattern->id) != slot ||
            !lab_bars_valid(pattern->bars) || !memchr(pattern->name, 0, sizeof pattern->name) ||
            !lab_pattern_name(pattern->name)) return false;
        uint32_t ids[LAB_NOTES + LAB_SYNTHS * LAB_MELODIC_NOTES];
        unsigned id_count = 0;
        for (int t = 0; t < LAB_TRACKS; ++t) {
            const LabNote *notes = lab_notes_const(pattern, t);
            if (pattern->used[t] > lab_note_capacity(t) ||
                (pattern->used[t] && !notes[pattern->used[t]-1].id)) return false;
            for (int i = 0; i < pattern->used[t]; ++i) {
                const LabNote *n = &notes[i];
                if (!n->id) continue;
                if (n->id >= p->next_id || n->start >= (unsigned)pattern->bars * LAB_BAR ||
                    !n->duration || n->duration > (unsigned)pattern->bars * LAB_BAR ||
                    n->pitch > 127 || !n->velocity || n->velocity > 127 ||
                    (t == LAB_DRUM && drum_lane(n->pitch) < 0)) return false;
                ids[id_count++] = n->id;
            }
        }
        qsort(ids, id_count, sizeof ids[0], compare_ids);
        for (unsigned i = 1; i < id_count; ++i)
            if (ids[i-1] == ids[i]) return false;
        for (int k = 0; k < DRUM_KITS + LAB_SYNTHS; ++k) {
            const bool drum = k < DRUM_KITS;
            const LabKit *kit = drum ? &pattern->kits[k] : &pattern->levels[k - DRUM_KITS];
            const InstrumentDescriptor *d = drum ? instrument_descriptor(ENGINE_6W6 + k) : amy_descriptor();
            if (kit->count > LAB_AUTOMATION) return false;
            for (int i = 0; i < kit->count; ++i) {
                const LabAutomation *e = &kit->events[i];
                if (e->step >= pattern->bars * LAB_STEPS ||
                    lab_automation_find(kit, e->parameter, e->step) != i) return false;
                if (e->parameter >= d->parameter_count || !d->parameters[e->parameter].automatable ||
                    e->value < d->parameters[e->parameter].minimum ||
                    e->value > d->parameters[e->parameter].maximum) return false;
            }
        }
    }
    return lab_patches_fit(patches) && lab_cc_valid(p);
}
