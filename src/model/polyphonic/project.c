#include "project.h"
#include "timing_demo.h"
#include <stdlib.h>
#include <string.h>

void lab_kit_clear(LabKit *kit) {
    free(kit->events);
    memset(kit, 0, sizeof *kit);
}
bool lab_kit_reserve(LabKit *kit) {
    if (!kit->events) kit->events = calloc(LAB_AUTOMATION, sizeof *kit->events);
    return kit->events != NULL;
}
bool lab_kit_copy(LabKit *to, const LabKit *from) {
    if (to == from) return true;
    LabKit copy = {0};
    if (from->count) {
        if (!lab_kit_reserve(&copy)) return false;
        copy.count = from->count;
        memcpy(copy.events, from->events, copy.count * sizeof *copy.events);
    }
    lab_kit_clear(to);
    *to = copy;
    return true;
}
void lab_pattern_clear(LabPattern *pattern) {
    free(pattern->notes);
    for (int k = 0; k < LAB_KIT_BANKS; ++k) lab_kit_clear(&pattern->kits[k]);
    for (int t = 0; t < LAB_TRACKS; ++t) lab_kit_clear(&pattern->levels[t]);
    memset(pattern, 0, sizeof *pattern);
}
bool lab_pattern_reserve(LabPattern *pattern) {
    if (!pattern->notes) pattern->notes = calloc(LAB_PATTERN_NOTES, sizeof *pattern->notes);
    return pattern->notes != NULL;
}
bool lab_pattern_copy(LabPattern *to, const LabPattern *from) {
    if (to == from) return true;
    LabPattern copy = {0};
    copy.id = from->id; copy.bars = from->bars;
    memcpy(copy.name, from->name, sizeof copy.name);
    memcpy(copy.used, from->used, sizeof copy.used);
    unsigned count = 0;
    for (int t = 0; t < LAB_TRACKS; ++t) count += from->used[t];
    if (count) {
        if (!lab_pattern_reserve(&copy)) goto fail;
        memcpy(copy.notes, from->notes, count * sizeof *copy.notes);
    }
    for (int k = 0; k < LAB_KIT_BANKS; ++k)
        if (!lab_kit_copy(&copy.kits[k], &from->kits[k])) goto fail;
    for (int t = 0; t < LAB_TRACKS; ++t)
        if (!lab_kit_copy(&copy.levels[t], &from->levels[t])) goto fail;
    lab_pattern_clear(to);
    *to = copy;
    return true;
fail:
    lab_pattern_clear(&copy);
    return false;
}
void lab_project_clear(LabProject *p) {
    for (int i = 0; i < LAB_PATTERNS; ++i) lab_pattern_clear(&p->patterns[i]);
}
bool lab_project_copy(LabProject *to, const LabProject *from) {
    if (to == from) return true;
    LabProject *copy = calloc(1, sizeof *copy);
    if (!copy) return false;
    *copy = *from;
    memset(copy->patterns, 0, sizeof copy->patterns);
    for (int i = 0; i < LAB_PATTERNS; ++i) {
        if (!lab_pattern_copy(&copy->patterns[i], &from->patterns[i])) {
            lab_project_clear(copy); free(copy); return false;
        }
    }
    lab_project_clear(to);
    *to = *copy;
    free(copy);
    return true;
}

int lab_clamp(int value, int min, int max)
{
    return value < min ? min : value > max ? max : value;
}

void lab_project_init(LabProject *p)
{
    lab_project_clear(p);
    memset(p, 0, sizeof *p);
    p->bpm = 120;
    p->swing = 50;
    p->midi = 1;
    p->explicit_tracks = true;
    p->next_id = p->next_pattern = 1;
    lab_pattern_create(p, -1, "Pattern 1", 2);
    p->playback_id = p->patterns[0].id;
    p->tracks[0] = (LabTrack){.name="Bass", .kind=TRACK_MELODIC, .engine=ENGINE_AMY, .patch=lab_default_patch(0), .level=100, .channel=1};
    p->tracks[1] = (LabTrack){.name="Chords", .kind=TRACK_MELODIC, .engine=ENGINE_AMY, .patch=lab_default_patch(1), .level=100, .channel=2};
    p->tracks[LAB_DRUM] = (LabTrack){.name="Drums", .kind=TRACK_DRUM, .engine=ENGINE_6W6,
                                    .level=80, .channel=10};
    p->track_count = LAB_INITIAL_TRACKS;
    p->next_track = LAB_INITIAL_TRACKS + 1;
    for (int t = 0; t < LAB_INITIAL_TRACKS; ++t) {
        p->order[t] = t;
        p->tracks[t].id = t + 1;
        p->tracks[t].voices = t == LAB_DRUM ? 0 : LAB_DEFAULT_AMY_VOICES;
    }
}

int lab_track_find(const LabProject *p, uint32_t id)
{
    for (int t = 0; id && t < LAB_TRACKS; ++t)
        if (p->tracks[t].id == id) return t;
    return -1;
}

int lab_track_position(const LabProject *p, int track)
{
    for (int i = 0; i < p->track_count; ++i)
        if (p->order[i] == track) return i;
    return -1;
}

bool lab_track_move(LabProject *p, int track, int delta)
{
    const int old = lab_track_position(p, track);
    const int next = old + delta;
    if (old < 0 || next < 0 || next >= p->track_count || next == old) return false;
    if (next < old) memmove(p->order + next + 1, p->order + next, old - next);
    else memmove(p->order + old, p->order + old + 1, next - old);
    p->order[next] = track;
    return true;
}

int lab_kit_bank(const LabTrack *track)
{
    return track->kit_slot * DRUM_KITS + track->engine - ENGINE_6W6;
}

bool lab_voice_count_valid(int voices)
{
    return voices == 1 || voices == 2 || voices == 4 || voices == 6 || voices == LAB_MAX_TRACK_VOICES;
}

static unsigned resource_use(const LabProject *p, int replace, bool oscs)
{
    unsigned used = 0;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const LabTrack *track = &p->tracks[t];
        if (t != replace && track->id && track->engine == ENGINE_AMY)
            used += track->voices * (oscs ? amy_patch_oscs(track->patch) : 1);
    }
    return used;
}

unsigned lab_oscillators(const LabProject *p) { return resource_use(p, -1, true); }
unsigned lab_voices(const LabProject *p) { return resource_use(p, -1, false); }

bool lab_resources_fit(const LabProject *p, int replace, int patch, int voices)
{
    const int cost = amy_patch_oscs(patch);
    return cost && lab_voice_count_valid(voices) &&
           resource_use(p, replace, false) + voices <= LAB_MAX_VOICES &&
           resource_use(p, replace, true) + voices * cost <= LAB_OSCS;
}

bool lab_sequence_audible(const LabProject *p, int t)
{
    if (!p->tracks[t].id || p->tracks[t].mute) return false;
    if (p->tracks[t].solo) return true;
    for (int i = 0; i < p->track_count; ++i)
        if (p->tracks[p->order[i]].solo) return false;
    return true;
}

static int track_add(LabProject *p, EngineId engine, const char *name, int source, const LabTrack *configuration)
{
    if (!lab_pattern_name(name) || p->track_count == LAB_TRACKS || p->next_track == UINT32_MAX ||
        source < -1 || source >= LAB_TRACKS || (source >= 0 && !p->tracks[source].id)) return -1;
    if (source >= 0) engine = p->tracks[source].engine;
    const InstrumentDescriptor *d = instrument_descriptor(engine);
    if (!d) return -1;
    int internal = 0, external = 0;
    for (int i = 0; i < p->track_count; ++i) {
        if (p->tracks[p->order[i]].engine == ENGINE_MIDI) ++external;
        else ++internal;
    }
    if (engine == ENGINE_MIDI ? external >= LAB_EXTERNAL_TRACKS : internal >= LAB_INTERNAL_TRACKS) return -1;
    int t = 0;
    while (p->tracks[t].id) ++t;
    LabTrack track = {.engine=engine, .kind=d->kind,
                      .patch=engine == ENGINE_AMY ? lab_default_patch(0) : d->patches[0].id,
                      .level=d->kind == TRACK_DRUM ? 80 : 100, .voices=engine == ENGINE_AMY ? LAB_DEFAULT_AMY_VOICES : 0};
    if (configuration) track = *configuration;
    else if (source >= 0) track = p->tracks[source];
    if (engine == ENGINE_AMY && !lab_resources_fit(p, t, track.patch, track.voices)) return -1;
    if (d->kind == TRACK_DRUM) {
        unsigned used = 0;
        for (int i = 0; i < p->track_count; ++i) {
            const LabTrack *other = &p->tracks[p->order[i]];
            if (other->kind == TRACK_DRUM) used |= 1u << other->kit_slot;
        }
        track.kit_slot = 0;
        while (used & (1u << track.kit_slot)) ++track.kit_slot;
        if (track.kit_slot == LAB_DRUM_INSTANCES) return -1;
    }
    unsigned notes = 0;
    if (source >= 0) {
        for (int i = 0; i < LAB_PATTERNS; ++i) {
            const LabPattern *pattern = &p->patterns[i];
            if (pattern->used[source] > lab_pattern_note_room(pattern)) return -1;
            notes += pattern->used[source];
        }
        if (UINT32_MAX - p->next_id < notes) return -1;
    }
    unsigned channels = 0;
    for (int i = 0; i < p->track_count; ++i)
        if ((p->tracks[p->order[i]].engine == ENGINE_MIDI) == (engine == ENGINE_MIDI))
            channels |= 1u << p->tracks[p->order[i]].channel;
    if (!configuration || (channels & (1u << track.channel))) {
        track.channel = 1;
        while (track.channel < 16 && (channels & (1u << track.channel))) ++track.channel;
    }
    if (engine == ENGINE_MIDI && !configuration) {
        if (source < 0) {
            const uint8_t defaults[] = {1, 7, 10, 74};
            memcpy(track.send_cc, defaults, sizeof defaults);
        }
        track.output[0] = 0;
        track.send_channel = track.channel;
        track.monitor = 0;
    }
    if (!configuration) track.solo = 0;
    track.id = p->next_track++;
    strcpy(track.name, name);
    p->tracks[t] = track;
    p->order[p->track_count++] = t;
    if (source < 0) return t;

    if (track.kind == TRACK_DRUM) {
        const int from = p->tracks[source].kit_slot * DRUM_KITS;
        const int to = track.kit_slot * DRUM_KITS;
        memcpy(p->base + to, p->base + from, DRUM_KITS * sizeof p->base[0]);
        memcpy(p->drum_controls + to, p->drum_controls + from, DRUM_KITS * sizeof p->drum_controls[0]);
    } else {
        memcpy(p->synth_base[t], p->synth_base[source], sizeof p->synth_base[t]);
        memcpy(p->synth_edits[t], p->synth_edits[source], sizeof p->synth_edits[t]);
        p->synth_controls[t] = p->synth_controls[source];
    }
    for (int i = 0; i < LAB_PATTERNS; ++i) {
        LabPattern *pattern = &p->patterns[i];
        const unsigned count = pattern->used[source];
        lab_pattern_resize_notes(pattern, t, count);
        LabNote *to = lab_notes(pattern, t);
        if (count) memcpy(to, lab_notes_const(pattern, source), count * sizeof *to);
        for (unsigned n = 0; n < count; ++n)
            if (to[n].id) to[n].id = p->next_id++;
        if (track.kind == TRACK_DRUM)
            for (int k = 0; k < DRUM_KITS; ++k) {
                if (!lab_kit_copy(&pattern->kits[track.kit_slot * DRUM_KITS + k],
                                  &pattern->kits[p->tracks[source].kit_slot * DRUM_KITS + k])) return -1;
            }
        else if (!lab_kit_copy(&pattern->levels[t], &pattern->levels[source])) return -1;
    }
    return t;
}

int lab_track_add(LabProject *p, EngineId engine, const char *name, int source)
{
    return track_add(p, engine, name, source, NULL);
}

int lab_track_add_config(LabProject *p, const LabTrack *configuration)
{
    return track_add(p, configuration->engine, configuration->name, -1, configuration);
}

bool lab_track_delete(LabProject *p, int t)
{
    const int pos = lab_track_position(p, t);
    if (pos < 0 || p->track_count == 1) return false;
    const LabTrack *track = &p->tracks[t];
    const int bank = track->kit_slot * DRUM_KITS;
    for (int i = 0; i < LAB_PATTERNS; ++i) {
        LabPattern *pattern = &p->patterns[i];
        lab_pattern_resize_notes(pattern, t, 0);
        lab_kit_clear(&pattern->levels[t]);
        if (track->kind == TRACK_DRUM) for (int k = 0; k < DRUM_KITS; ++k) lab_kit_clear(&pattern->kits[bank + k]);
    }
    memset(p->synth_base[t], 0, sizeof p->synth_base[t]);
    memset(p->synth_edits[t], 0, sizeof p->synth_edits[t]);
    p->synth_controls[t] = (LabControlBank){0};
    if (track->kind == TRACK_DRUM) {
        memset(p->base + bank, 0, DRUM_KITS * sizeof p->base[0]);
        memset(p->drum_controls + bank, 0, DRUM_KITS * sizeof p->drum_controls[0]);
    }
    p->tracks[t] = (LabTrack){0};
    --p->track_count;
    memmove(p->order + pos, p->order + pos + 1, p->track_count - pos);
    p->order[p->track_count] = 0;
    return true;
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
        if (source >= 0) { if (!lab_pattern_copy(pattern, &p->patterns[source])) return -1; }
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
    lab_pattern_clear(&p->patterns[slot]);
    if (p->edit == slot) p->edit = replacement;
    if (p->playback_id == id) p->playback_id = p->patterns[replacement].id;
    return true;
}

int lab_note_capacity(TrackKind kind)
{
    return kind == TRACK_DRUM ? LAB_NOTES : kind == TRACK_MELODIC ? LAB_MELODIC_NOTES : 0;
}

static unsigned note_offset(const LabPattern *pattern, int track)
{
    unsigned offset = 0;
    for (int t = 0; t < track; ++t) offset += pattern->used[t];
    return offset;
}

unsigned lab_pattern_note_room(const LabPattern *pattern)
{
    return LAB_PATTERN_NOTES - note_offset(pattern, LAB_TRACKS);
}

const LabNote *lab_notes_const(const LabPattern *pattern, int track)
{
    return pattern->notes ? pattern->notes + note_offset(pattern, track) : NULL;
}

LabNote *lab_notes(LabPattern *pattern, int track)
{
    return pattern->notes ? pattern->notes + note_offset(pattern, track) : NULL;
}

bool lab_pattern_resize_notes(LabPattern *pattern, int track, unsigned size)
{
    const unsigned old = pattern->used[track];
    if (size == old) return true;
    const unsigned total = note_offset(pattern, LAB_TRACKS);
    if (size > LAB_NOTES || total - old + size > LAB_PATTERN_NOTES) return false;
    if (size && !lab_pattern_reserve(pattern)) return false;
    const unsigned begin = note_offset(pattern, track);
    memmove(pattern->notes + begin + size, pattern->notes + begin + old,
            (total - begin - old) * sizeof(LabNote));
    if (size > old) memset(pattern->notes + begin + old, 0, (size - old) * sizeof(LabNote));
    else memset(pattern->notes + total - old + size, 0, (old - size) * sizeof(LabNote));
    pattern->used[track] = size;
    return true;
}

static LabKit *automation(const LabProject *p, LabPattern *pattern, int t, int lane)
{
    const LabTrack *track = &p->tracks[t];
    return track->kind == TRACK_DRUM ? &pattern->kits[track->kit_slot * DRUM_KITS + lane] : &pattern->levels[t];
}

LabTrim lab_pattern_trim(LabProject *p, LabPattern *pattern, int bars, bool apply)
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
        if (apply) {
            unsigned used = pattern->used[t];
            while (used && !notes[used-1].id) --used;
            lab_pattern_resize_notes(pattern, t, used);
        }
        for (int k = 0; k < (p->tracks[t].kind == TRACK_DRUM ? DRUM_KITS : 1); ++k) {
            LabKit *kit = automation(p, pattern, t, k);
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

void lab_pattern_rotate(LabProject *p, LabPattern *pattern, int track, int steps)
{
    const int length = pattern->bars * LAB_STEPS;
    const int offset = (steps % length + length) % length;
    LabNote *notes = lab_notes(pattern, track);
    for (int i = 0; i < pattern->used[track]; ++i)
        if (notes[i].id) notes[i].start = (notes[i].start + offset * LAB_STEP) % (length * LAB_STEP);
    for (int k = 0; k < (p->tracks[track].kind == TRACK_DRUM ? DRUM_KITS : 1); ++k) {
        LabKit *kit = automation(p, pattern, track, k);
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
    const TrackKind kind = p->tracks[track].kind;
    if (kind == TRACK_DRUM && drum_lane(note.pitch) < 0) return -1;
    LabNote *notes = lab_notes(pattern, track);
    unsigned slot = 0;
    while (slot < pattern->used[track] && notes[slot].id) ++slot;
    if (slot == pattern->used[track] &&
        (slot == (unsigned)lab_note_capacity(kind) || !lab_pattern_resize_notes(pattern, track, slot + 1)))
        return -1;
    note.id = p->next_id++;
    lab_notes(pattern, track)[slot] = note;
    return slot;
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
        if (kit->count >= LAB_AUTOMATION || !lab_kit_reserve(kit)) return false;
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
    return d && parameter >= 0 && (unsigned)parameter < d->parameter_count &&
        (d->engine != ENGINE_AMY || amy_parameter_available(p->tracks[track].patch, parameter));
}

int lab_parameter_default(const LabProject *p, int track, int parameter)
{
    if (p->tracks[track].engine == ENGINE_AMY) return amy_parameter_default(p->tracks[track].patch, parameter);
    return lab_descriptor(p, track)->parameters[parameter].initial;
}

int lab_mix_level_index(const InstrumentDescriptor *d)
{
    return d->engine == ENGINE_MIDI ? -1 : d->kind == TRACK_DRUM ? (int)d->parameter_count - 2 : AMY_PARAM_LEVEL;
}

int lab_mix_pan_index(const InstrumentDescriptor *d)
{
    return d->engine == ENGINE_MIDI ? -1 : d->engine == ENGINE_AMY ? AMY_PARAM_PAN : (int)d->parameter_count - 1;
}

int lab_parameter_base(const LabProject *p, int track, int parameter)
{
    const InstrumentDescriptor *d = lab_descriptor(p, track);
    if (parameter == lab_mix_level_index(d)) return p->tracks[track].level;
    if (parameter == lab_mix_pan_index(d)) return p->tracks[track].pan + 50;
    if (d->engine == ENGINE_AMY && parameter >= AMY_LEGACY_PARAMS) {
        const int edited = lab_amy_edit(p, track, parameter);
        return edited == AMY_UNSET_EDIT ? lab_parameter_default(p, track, parameter) : edited;
    }
    int raw = lab_base_const(p, track)[parameter];
    return raw ? raw - 1 : lab_parameter_default(p, track, parameter);
}

int lab_amy_edit(const LabProject *p, int track, int parameter)
{
    const uint32_t encoded = p->synth_edits[track][parameter - AMY_LEGACY_PARAMS];
    return encoded ? (int)(encoded - 1) + amy_descriptor()->parameters[parameter].minimum : AMY_UNSET_EDIT;
}

const uint8_t *lab_base_const(const LabProject *p, int t)
{
    const LabTrack *track = &p->tracks[t];
    return track->kind == TRACK_DRUM ? p->base[lab_kit_bank(track)] : p->synth_base[t];
}

const LabControlBank *lab_control_bank(const LabProject *p, int t)
{
    const LabTrack *track = &p->tracks[t];
    return track->kind == TRACK_DRUM ? &p->drum_controls[lab_kit_bank(track)] : &p->synth_controls[t];
}

const LabKit *lab_parameter_lane_const(const LabProject *p, int t, int slot)
{
    const LabTrack *track = &p->tracks[t];
    const LabPattern *pattern = &p->patterns[slot];
    return track->kind == TRACK_DRUM ? &pattern->kits[lab_kit_bank(track)] : &pattern->levels[t];
}

LabKit *lab_parameter_lane(LabProject *p, int track, int slot)
{
    return (LabKit *)lab_parameter_lane_const(p, track, slot);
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
    const unsigned count_limit = d->engine == ENGINE_AMY ? AMY_LEGACY_PARAMS : d->parameter_count;
    for (unsigned i = 0; i < count_limit; ++i)
        count += lab_parameter_available(p, track, i);
    return (count + LAB_ENCODERS - 1) / LAB_ENCODERS;
}

int lab_encoder_parameter(const LabProject *p, int track, int index)
{
    if (index < 0 || index >= LAB_ENCODERS) return -1;
    const LabControlBank *bank = lab_control_bank(p, track);
    int remaining = bank->bank * LAB_ENCODERS + index;
    const InstrumentDescriptor *d = lab_descriptor(p, track);
    const unsigned count_limit = d->engine == ENGINE_AMY ? AMY_LEGACY_PARAMS : d->parameter_count;
    for (unsigned i = 0; i < count_limit; ++i)
        if (lab_parameter_available(p, track, i) && remaining-- == 0) return i;
    return -1;
}

bool lab_port_valid(const char port[LAB_MIDI_PORT])
{
    const char *end = memchr(port, 0, LAB_MIDI_PORT);
    return end && strcmp(port, "-") &&
           strspn(port, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_:/.-") ==
           (size_t)(end - port);
}

bool lab_output_valid(const LabProject *p, int t)
{
    const LabTrack *track = &p->tracks[t];
    if (track->engine != ENGINE_MIDI)
        return !track->output[0] && !track->send_channel && !track->monitor && !track->program;
    if (!lab_port_valid(track->output) || track->send_channel < 1 || track->send_channel > 16 ||
        track->monitor > 1 || track->program > 128 || track->voices || track->kit_slot) return false;
    for (int i = 0; i < LAB_MIDI_CCS; ++i) {
        if (!lab_cc_allowed(track->send_cc[i])) return false;
        for (int j = 0; j < i; ++j)
            if (track->send_cc[i] == track->send_cc[j]) return false;
    }
    return true;
}

bool lab_cc_allowed(int cc)
{
    return cc >= 0 && cc < 120 && cc != 64;
}

bool lab_cc_valid(const LabProject *p)
{
    bool used[17][128] = {{0}};
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const LabTrack *track = &p->tracks[t];
        if (!track->id) continue;
        if (track->channel < 1 || track->channel > 16) return false;
        const InstrumentDescriptor *d = lab_descriptor(p, t);
        if (!d) return false;
        const LabControlBank *bank = lab_control_bank(p, t);
        if (bank->bank >= lab_control_bank_count(p, t)) return false;
        for (int i = 0; i < LAB_NATIVE_CONTROLS; ++i) {
            if (!bank->cc[i]) continue;
            const int cc = bank->cc[i] - 1;
            if ((unsigned)i >= d->parameter_count || !lab_cc_allowed(cc) || used[track->channel][cc] ||
                (d->engine == ENGINE_AMY && i >= AMY_LEGACY_PARAMS && !d->parameters[i].automatable)) return false;
            used[track->channel][cc] = true;
        }
    }
    return true;
}

static bool points_valid(const LabKit *kit, const InstrumentDescriptor *d, unsigned bars)
{
    if (kit->count > LAB_AUTOMATION) return false;
    for (int i = 0; i < kit->count; ++i) {
        const LabAutomation *e = &kit->events[i];
        if (!d || e->step >= bars * LAB_STEPS ||
            lab_automation_find(kit, e->parameter, e->step) != i ||
            e->parameter >= d->parameter_count || (d->engine == ENGINE_AMY && e->parameter >= AMY_LEGACY_PARAMS) ||
            !d->parameters[e->parameter].automatable ||
            e->value < d->parameters[e->parameter].minimum ||
            e->value > d->parameters[e->parameter].maximum) return false;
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
    if (!p->track_count || p->track_count > LAB_TRACKS || !p->next_track ||
        p->sync_mode > 2 || !lab_port_valid(p->sync_output) ||
        (p->sync_mode && !p->sync_output[0])) return false;
    uint32_t slots = 0, drum_slots = 0;
    unsigned internal = 0, external = 0;
    for (int i = 0; i < p->track_count; ++i) {
        const unsigned slot = p->order[i];
        if (slot >= LAB_TRACKS || slots & (1u << slot) || !p->tracks[slot].id) return false;
        slots |= 1u << slot;
    }
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const LabTrack *track = &p->tracks[t];
        if (!track->id) continue;
        if (track->engine == ENGINE_MIDI) ++external; else ++internal;
        if (internal > LAB_INTERNAL_TRACKS || external > LAB_EXTERNAL_TRACKS) return false;
        const InstrumentDescriptor *d = instrument_descriptor(track->engine);
        const TrackKind kind = track->kind;
        if (!(slots & (1u << t)) || track->id >= p->next_track || lab_track_find(p, track->id) != t ||
            !d || d->kind != kind || !track_name_valid(track->name) ||
            track->level < 0 || track->level > 100 || track->pan < -50 || track->pan > 50 || track->mute < 0 || track->mute > 1 || track->solo < 0 || track->solo > 1 ||
            track->channel < 1 || track->channel > 16 ||
            (track->swing && (track->swing < 50 || track->swing > 75))) return false;
        bool patch_valid = false;
        for (unsigned i = 0; i < d->patch_count; ++i) patch_valid |= track->patch == d->patches[i].id;
        if (!patch_valid || !lab_output_valid(p, t) || track->lane_mutes >> DRUM_LANES ||
            (kind == TRACK_MELODIC && track->lane_mutes)) return false;
        if (kind == TRACK_DRUM) {
            if (track->voices || track->kit_slot < 0 || track->kit_slot >= LAB_DRUM_INSTANCES ||
                drum_slots & (1u << track->kit_slot)) return false;
            drum_slots |= 1u << track->kit_slot;
        }
        if (track->engine == ENGINE_MIDI) {
            for (int i = 0; i < AMY_LEGACY_PARAMS; ++i)
                if (p->synth_base[t][i] && (i >= LAB_MIDI_CCS || p->synth_base[t][i] > 128)) return false;
        }
        if (track->engine == ENGINE_AMY) {
            if (track->kit_slot || !lab_resources_fit(p, t, track->patch, track->voices)) return false;
            if (p->synth_base[t][AMY_PARAM_LEVEL] || p->synth_base[t][AMY_PARAM_PAN]) return false;
            for (int i = 1; i < AMY_LEGACY_PARAMS; ++i) {
                const int value = p->synth_base[t][i] - 1;
                if (value >= 0 && (!amy_parameter_available(track->patch, i) ||
                    value < d->parameters[i].minimum || value > d->parameters[i].maximum)) return false;
            }
        }
        for (int i = AMY_LEGACY_PARAMS; i < AMY_PARAMS; ++i) {
            const uint32_t raw = p->synth_edits[t][i - AMY_LEGACY_PARAMS];
            if (raw && (track->engine != ENGINE_AMY || !amy_parameter_available(track->patch, i) ||
                raw > (uint32_t)(d->parameters[i].maximum - d->parameters[i].minimum + 1))) return false;
        }
    }
    for (int i = 0; i < p->entry_count; ++i)
        if (lab_pattern_find(p, p->entries[i].pattern) < 0 ||
            !p->entries[i].repeats || p->entries[i].repeats > LAB_REPEATS) return false;
    for (int k = 0; k < LAB_KIT_BANKS; ++k) {
        const InstrumentDescriptor *d = instrument_descriptor(ENGINE_6W6 + k % DRUM_KITS);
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
        if (note_offset(pattern, LAB_TRACKS) > LAB_PATTERN_NOTES) return false;
        uint32_t ids[LAB_PATTERN_NOTES];
        unsigned id_count = 0;
        for (int t = 0; t < LAB_TRACKS; ++t) {
            const LabNote *notes = lab_notes_const(pattern, t);
            if (pattern->used[t] > lab_note_capacity(p->tracks[t].kind) ||
                (pattern->used[t] && !notes[pattern->used[t]-1].id)) return false;
            for (int i = 0; i < pattern->used[t]; ++i) {
                const LabNote *n = &notes[i];
                if (!n->id) continue;
                if (n->id >= p->next_id || n->start >= (unsigned)pattern->bars * LAB_BAR ||
                    !n->duration || n->duration > (unsigned)pattern->bars * LAB_BAR ||
                    n->pitch > 127 || !n->velocity || n->velocity > 127 ||
                    (p->tracks[t].kind == TRACK_DRUM && drum_lane(n->pitch) < 0)) return false;
                ids[id_count++] = n->id;
            }
        }
        qsort(ids, id_count, sizeof ids[0], compare_ids);
        for (unsigned i = 1; i < id_count; ++i)
            if (ids[i-1] == ids[i]) return false;
        for (int k = 0; k < LAB_KIT_BANKS; ++k)
            if (!points_valid(&pattern->kits[k], instrument_descriptor(ENGINE_6W6 + k % DRUM_KITS),
                              pattern->bars)) return false;
        for (int t = 0; t < LAB_TRACKS; ++t)
            if (!points_valid(&pattern->levels[t], lab_descriptor(p, t), pattern->bars)) return false;
    }
    return lab_cc_valid(p);
}
