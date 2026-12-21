#define _POSIX_C_SOURCE 200809L
#include "project_file.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

bool lab_file_name(const char *name)
{
    size_t n = strlen(name);
    return n && n <= 20 &&
           strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") == n;
}

// Projects without explicit track allocations use four voices per synth.
enum { LEGACY_SYNTH_VOICES = 4 };

static char track_symbol(int track) {
    static const char symbols[] = "abcdefghijklmnopqrstuvwxyzABCDEF";
    return track >= 0 && track < LAB_TRACKS ? symbols[track] : '?';
}

static bool row(FILE *f, char text[128])
{
    return fgets(text, 128, f) && strchr(text, '\n');
}

static bool end_row(const char *text, int used)
{
    return used > 0 && !strcmp(text + used, "\n");
}

static const char tracks_header[] = "ZEROACID POLYPHONIC 5\n";
static const char poly_header[] = "ZEROACID POLYPHONIC 3\n";
static const char synth_header[] = "ZEROACID POLYPHONIC 4\n";

static bool read_kit(FILE *f, uint8_t *base, LabKit *kit, const InstrumentDescriptor *d, uint32_t *edits)
{
    char text[128], key[32];
    int voice, step, value, used;
    while (row(f, text)) {
        if (!strcmp(text, "endkit\n")) return true;
        used = 0;
        if (base && sscanf(text, "base %31s %3d %3d%n", key, &voice, &value, &used) == 3 &&
            end_row(text, used)) {
            int parameter = instrument_parameter(d, key, voice);
            if (parameter < 0 || (d->engine == ENGINE_AMY && parameter >= AMY_LEGACY_PARAMS) ||
                value < 0 || value > 127 || base[parameter]) return false;
            base[parameter] = value + 1;
        } else if (edits && sscanf(text, "edit %31s %7d%n", key, &value, &used) == 2 && end_row(text, used)) {
            int parameter = instrument_parameter(d, key, 0);
            if (parameter < AMY_LEGACY_PARAMS || edits[parameter - AMY_LEGACY_PARAMS] ||
                value < d->parameters[parameter].minimum || value > d->parameters[parameter].maximum) return false;
            edits[parameter - AMY_LEGACY_PARAMS] = value - d->parameters[parameter].minimum + 1;
        } else if (kit && sscanf(text, "auto %31s %3d %3d %3d%n", key, &voice, &step, &value, &used) == 4 &&
                   end_row(text, used)) {
            int parameter = instrument_parameter(d, key, voice);
            if ((d->engine == ENGINE_AMY && parameter >= AMY_LEGACY_PARAMS) ||
                value < 0 || lab_automation_find(kit, parameter, step) >= 0 ||
                !lab_automation_set(kit, parameter, step, value)) return false;
        } else return false;
    }
    return false;
}

static bool read_track(FILE *f, LabTrack *track, int t, bool poly)
{
    char text[128];
    int used = 0;
    if (!row(f, text)) return false;
    if (poly) {
        char key[8], kind[8], id;
        unsigned mutes;
        if (sscanf(text, "track %c %7s %7s %3d %3d %1d %2d %2d %6u %12[^\n]%n",
                   &id, kind, key, &track->patch, &track->level, &track->mute, &track->channel,
                   &track->swing, &mutes, track->name, &used) != 10 || id != track_symbol(t) || !end_row(text, used)) return false;
        const InstrumentDescriptor *d = instrument_by_id(key);
        if (!d || strcmp(kind, d->kind == TRACK_DRUM ? "drum" : "melody")) return false;
        track->kind = d->kind;
        track->engine = d->engine;
        track->lane_mutes = mutes;
        return true;
    }
    return sscanf(text, "track %3d %3d %1d %2d %2d %12[^\n]%n",
                  &track->patch, &track->level, &track->mute, &track->channel,
                  &track->swing, track->name, &used) == 6 && end_row(text, used);
}

static bool read_notes(FILE *f, LabPattern *pattern, int track, TrackKind kind, uint32_t next)
{
    char text[128];
    while (row(f, text)) {
        if (!strcmp(text, "end\n")) return true;
        int slot, pitch, velocity, used = 0;
        long long id, start, duration;
        if (sscanf(text, "note %4d %11lld %9lld %9lld %3d %3d%n",
                   &slot, &id, &start, &duration, &pitch, &velocity, &used) != 6 ||
            !end_row(text, used) || slot < pattern->used[track] || slot >= lab_note_capacity(kind) ||
            id < 1 || id >= next || start < 0 || start >= pattern->bars * LAB_BAR ||
            duration < 1 || duration > pattern->bars * LAB_BAR || pitch < 0 ||
            pitch > 127 || velocity < 1 || velocity > 127) return false;
        if (!lab_pattern_resize_notes(pattern, track, slot + 1)) return false;
        lab_notes(pattern, track)[slot] = (LabNote){id, start, duration, pitch, velocity};
    }
    return false;
}

static bool kit_header(FILE *f, const InstrumentDescriptor *d)
{
    char text[128], heading[20];
    snprintf(heading, sizeof heading, "kit c %s\n", d->id);
    return row(f, text) && !strcmp(text, heading);
}

static bool read_legacy(FILE *f, LabProject *p, bool poly)
{
    char text[128];
    int used = 0, bars;
    long long next;
    if (!row(f, text) ||
        sscanf(text, "song %3d %2d %1d %1d %11lld%n", &p->bpm, &p->swing,
               &bars, &p->midi, &next, &used) != 5 || !end_row(text, used) ||
        !lab_bars_valid(bars) || next < 1 || next > UINT32_MAX) return false;
    p->next_id = next;
    LabPattern *pattern = &p->patterns[0];
    pattern->bars = bars;
    for (int t = 0; t < (poly ? LAB_INITIAL_TRACKS : LAB_SYNTHS); ++t)
        if (!read_track(f, &p->tracks[t], t, poly) || !read_notes(f, pattern, t, p->tracks[t].kind, p->next_id)) return false;
    for (int k = 0; poly && k < DRUM_KITS; ++k) {
        const InstrumentDescriptor *d = instrument_descriptor(ENGINE_6W6 + k);
        if (!kit_header(f, d) || !read_kit(f, p->base[k], &pattern->kits[k], d, NULL)) return false;
    }
    return true;
}

static bool read_synth(FILE *f, int t, uint8_t *base, LabKit *kit)
{
    char text[128], heading[] = "synth a amy\n";
    heading[6] += t;
    return row(f, text) && !strcmp(text, heading) && read_kit(f, base, kit, amy_descriptor(), NULL);
}

static bool read_pattern(FILE *f, LabPattern *pattern, uint32_t next, bool synth)
{
    char text[128];
    for (int t = 0; t < LAB_INITIAL_TRACKS; ++t) {
        char heading[] = "notes a\n";
        heading[6] += t;
        if (!row(f, text) || strcmp(text, heading) || !read_notes(f, pattern, t, t == LAB_DRUM ? TRACK_DRUM : TRACK_MELODIC, next)) return false;
    }
    for (int k = 0; k < DRUM_KITS; ++k) {
        const InstrumentDescriptor *d = instrument_descriptor(ENGINE_6W6 + k);
        if (!kit_header(f, d) || !read_kit(f, NULL, &pattern->kits[k], d, NULL)) return false;
    }
    for (int t = 0; t < LAB_SYNTHS; ++t) {
        if (synth) {
            if (!read_synth(f, t, NULL, &pattern->levels[t])) return false;
            continue;
        }
        char heading[] = "level a\n";
        heading[6] += t;
        if (!row(f, text) || strcmp(text, heading)) return false;
        bool end = false;
        while (row(f, text)) {
            if (!strcmp(text, "end\n")) { end = true; break; }
            int step, value, used = 0;
            LabKit *kit = &pattern->levels[t];
            if (sscanf(text, "point %3d %3d%n", &step, &value, &used) != 2 ||
                !end_row(text, used) || value < 0 || value > 100 ||
                lab_automation_find(kit, 0, step) >= 0 || !lab_automation_set(kit, 0, step, value)) return false;
        }
        if (!end) return false;
    }
    return row(f, text) && !strcmp(text, "endpattern\n");
}

static bool read_bank(FILE *f, int track, const InstrumentDescriptor *d, LabControlBank *bank)
{
    char text[128], type, id[8], key[32];
    unsigned bank_index;
    int used = 0;
    if (!row(f, text) || sscanf(text, "controls %c %7s %3u%n", &type, id, &bank_index, &used) != 3 ||
        type != track_symbol(track) || strcmp(id, d->id) || !end_row(text, used) ||
        bank_index >= (d->parameter_count + LAB_ENCODERS - 1) / LAB_ENCODERS) return false;
    bank->bank = bank_index;
    while (row(f, text)) {
        if (!strcmp(text, "endcontrols\n")) return true;
        int voice, cc;
        used = 0;
        if (sscanf(text, "cc %31s %3d %3d%n", key, &voice, &cc, &used) != 3 ||
            !end_row(text, used) || !lab_cc_allowed(cc)) return false;
        const int index = instrument_parameter(d, key, voice);
        if (index < 0 || bank->cc[index]) return false;
        bank->cc[index] = cc + 1;
    }
    return false;
}

static bool read_controls(FILE *f, LabProject *p)
{
    for (int t = 0; t < LAB_SYNTHS; ++t)
        if (!read_bank(f, t, amy_descriptor(), &p->synth_controls[t])) return false;
    for (int k = 0; k < DRUM_KITS; ++k)
        if (!read_bank(f, LAB_DRUM, instrument_descriptor(ENGINE_6W6 + k), &p->drum_controls[k])) return false;
    return true;
}

static bool read_part_kit(FILE *f, int t, const InstrumentDescriptor *d, uint8_t *base, LabKit *lane, uint32_t *edits)
{
    char text[128], heading[32];
    snprintf(heading, sizeof heading, "part %c %s\n", track_symbol(t), d->id);
    return row(f, text) && !strcmp(text, heading) && read_kit(f, base, lane, d, edits);
}

static bool read_output(FILE *f, LabTrack *track)
{
    char text[128], port[LAB_MIDI_PORT];
    unsigned channel, monitor, program, cc[LAB_MIDI_CCS];
    int used = 0;
    if (!row(f, text) || sscanf(text, "output %47s %2u %1u %3u %3u %3u %3u %3u%n",
        port, &channel, &monitor, &program, &cc[0], &cc[1], &cc[2], &cc[3], &used) != 8 ||
        !end_row(text, used) || channel < 1 || channel > 16 || monitor > 1 || program > 128)
        return false;
    if (strcmp(port, "-")) strcpy(track->output, port);
    track->send_channel = channel;
    track->monitor = monitor;
    track->program = program;
    for (int i = 0; i < LAB_MIDI_CCS; ++i) {
        if (cc[i] > 127) return false;
        track->send_cc[i] = cc[i];
    }
    return true;
}

static bool read_tracks(FILE *f, LabProject *p)
{
    char text[128];
    int count, used = 0;
    long long next;
    if (!row(f, text) || sscanf(text, "tracks %2d %11lld%n", &count, &next, &used) != 2 ||
        !end_row(text, used) || count < 1 || count > LAB_TRACKS || next < 1 || next > UINT32_MAX)
        return false;
    memset(p->tracks, 0, sizeof p->tracks);
    memset(p->order, 0, sizeof p->order);
    p->track_count = count;
    p->next_track = next;
    unsigned drum_slots = 0;
    for (int i = 0; i < count; ++i) {
        int t, voices, kit_slot, solo, pan;
        long long id;
        used = 0;
        if (!row(f, text) || sscanf(text, "slot %2d %11lld %2d %2d %1d %3d%n",
                &t, &id, &voices, &kit_slot, &solo, &pan, &used) != 6 || !end_row(text, used) ||
            t < 0 || t >= LAB_TRACKS || p->tracks[t].id || id < 1 || id >= next ||
            kit_slot < 0 || kit_slot >= LAB_DRUM_INSTANCES || solo < 0 || solo > 1)
            return false;
        LabTrack *track = &p->tracks[t];
        if (!read_track(f, track, t, true)) return false;
        if (track->engine == ENGINE_MIDI && !read_output(f, track)) return false;
        track->id = id;
        track->voices = voices;
        track->kit_slot = kit_slot;
        track->solo = solo;
        track->pan = pan;
        p->order[i] = t;
        if (track->kind == TRACK_DRUM) {
            if (drum_slots & (1u << kit_slot)) return false;
            drum_slots |= 1u << kit_slot;
            for (int k = 0; k < DRUM_KITS; ++k) {
                const int bank = kit_slot * DRUM_KITS + k;
                const InstrumentDescriptor *d = instrument_descriptor(ENGINE_6W6 + k);
                if (!read_part_kit(f, t, d, p->base[bank], NULL, NULL) ||
                    !read_bank(f, t, d, &p->drum_controls[bank])) return false;
            }
        } else {
            const InstrumentDescriptor *d = lab_descriptor(p, t);
            if (!read_part_kit(f, t, d, p->synth_base[t], NULL, track->engine == ENGINE_AMY ? p->synth_edits[t] : NULL) ||
                !read_bank(f, t, d, &p->synth_controls[t])) return false;
        }
    }
    char port[LAB_MIDI_PORT];
    unsigned mode;
    used = 0;
    if (!row(f, text) || sscanf(text, "sync %1u %47s%n", &mode, port, &used) != 2 ||
        !end_row(text, used) || mode > 2) return false;
    p->sync_mode = mode;
    if (strcmp(port, "-")) strcpy(p->sync_output, port);
    return true;
}

static bool read_track_pattern(FILE *f, const LabProject *p, LabPattern *pattern)
{
    char text[128], heading[32];
    for (int i = 0; i < p->track_count; ++i) {
        const int t = p->order[i];
        const LabTrack *track = &p->tracks[t];
        snprintf(heading, sizeof heading, "notes %u\n", track->id);
        if (!row(f, text) || strcmp(text, heading) ||
            !read_notes(f, pattern, t, track->kind, p->next_id)) return false;
        if (track->kind == TRACK_DRUM) {
            for (int k = 0; k < DRUM_KITS; ++k)
                if (!read_part_kit(f, t, instrument_descriptor(ENGINE_6W6 + k), NULL,
                                   &pattern->kits[track->kit_slot * DRUM_KITS + k], NULL)) return false;
        } else if (!read_part_kit(f, t, lab_descriptor(p, t), NULL, &pattern->levels[t], NULL)) return false;
    }
    return row(f, text) && !strcmp(text, "endpattern\n");
}

static bool read_song(FILE *f, LabProject *p, bool synth, bool tracks)
{
    char text[128];
    int used = 0, mode, loop, patterns, previous_slot = -1;
    long long next, next_pattern, playback;
    if (!row(f, text) ||
        sscanf(text, "song %3d %2d %1d %11lld %11lld %2d %11lld %1d %1d %2d %2d%n",
               &p->bpm, &p->swing, &p->midi, &next, &next_pattern, &p->edit, &playback,
               &mode, &loop, &patterns, &p->entry_count, &used) != 11 || !end_row(text, used) ||
        next < 1 || next > UINT32_MAX || next_pattern < 1 || next_pattern > UINT32_MAX ||
        playback < 1 || playback >= next_pattern || mode > 1 || loop > 1 ||
        patterns < 1 || patterns > LAB_PATTERNS || p->entry_count < 0 || p->entry_count > LAB_ENTRIES) return false;
    p->next_id = next;
    p->next_pattern = next_pattern;
    p->playback_id = playback;
    p->song_mode = mode;
    p->song_loop = loop;
    lab_project_clear(p);
    if (tracks) {
        p->explicit_tracks = true;
        if (!read_tracks(f, p)) return false;
    } else {
        for (int t = 0; t < LAB_INITIAL_TRACKS; ++t)
            if (!read_track(f, &p->tracks[t], t, true)) return false;
        for (int k = 0; k < DRUM_KITS; ++k) {
            const InstrumentDescriptor *d = instrument_descriptor(ENGINE_6W6 + k);
            if (!kit_header(f, d) || !read_kit(f, p->base[k], NULL, d, NULL)) return false;
        }
        for (int t = 0; synth && t < LAB_SYNTHS; ++t)
            if (!read_synth(f, t, p->synth_base[t], NULL)) return false;
        if (synth && !read_controls(f, p)) return false;
    }
    for (int i = 0; i < patterns; ++i) {
        int slot, bars;
        long long id;
        char name[13];
        used = 0;
        if (!row(f, text) || sscanf(text, "pattern %2d %11lld %1d %12[^\n]%n",
            &slot, &id, &bars, name, &used) != 4 || !end_row(text, used) ||
            slot <= previous_slot || slot >= LAB_PATTERNS || id < 1 || id >= next_pattern ||
            !lab_bars_valid(bars)) return false;
        LabPattern *pattern = &p->patterns[slot];
        pattern->id = id;
        pattern->bars = bars;
        strcpy(pattern->name, name);
        if (tracks ? !read_track_pattern(f, p, pattern) :
                     !read_pattern(f, pattern, p->next_id, synth)) return false;
        previous_slot = slot;
    }
    for (int i = 0; i < p->entry_count; ++i) {
        long long id;
        int repeats;
        used = 0;
        if (!row(f, text) || sscanf(text, "entry %11lld %2d%n", &id, &repeats, &used) != 2 ||
            !end_row(text, used) || id < 1 || id >= next_pattern || repeats < 1 || repeats > LAB_REPEATS) return false;
        p->entries[i] = (LabEntry){id, repeats};
    }
    return true;
}

static const char *load(const char *directory, const char *name, LabProject *p, bool poly)
{
    if (!lab_file_name(name)) return "Invalid project name";
    char path[4096];
    if (snprintf(path, sizeof path, "%s/%s.%s", directory, name, poly ? "zpoly" : "amy") >= (int)sizeof path)
        return "Project path too long";
    FILE *f = fopen(path, "r");
    if (!f) return errno == ENOENT ? "Project not found" : "Could not open project";
    LabProject *loaded = calloc(1, sizeof *loaded);
    if (!loaded) { fclose(f); return "Out of memory reading project"; }
    lab_project_init(loaded);
    char first[128];
    const bool header = row(f, first);
    const bool synth = header && poly && !strcmp(first, synth_header);
    const bool tracks = header && poly && !strcmp(first, tracks_header);
    const bool modern = tracks || synth || (header && poly && !strcmp(first, poly_header));
    const bool legacy = header && !strcmp(first, poly ? "ZEROACID POLYPHONIC 2\n" : "AMYLAB 1\n");
    if (!tracks) {
        loaded->explicit_tracks = false;
        for (int t = 0; t < LAB_SYNTHS; ++t) loaded->tracks[t].voices = LEGACY_SYNTH_VOICES;
    }
    const bool decoded = (modern ? read_song(f, loaded, synth, tracks) : legacy && read_legacy(f, loaded, poly)) &&
                         fgetc(f) == EOF && !ferror(f);
    const bool exceeds_budget = decoded &&
        (lab_oscillators(loaded) > LAB_OSCS || lab_voices(loaded) > LAB_MAX_VOICES);
    bool ok = decoded && !exceeds_budget && lab_project_valid(loaded);
    fclose(f);
    if (ok) ok = lab_project_copy(p, loaded);
    lab_project_clear(loaded);
    free(loaded);
    if (!modern && !legacy) return "Incompatible project version";
    if (exceeds_budget) return "Project exceeds the AMY voice or oscillator budget";
    return ok ? NULL : "Invalid project format";
}

static void write_notes(FILE *f, const LabPattern *pattern, int track)
{
    const LabNote *notes = lab_notes_const(pattern, track);
    for (int i = 0; i < pattern->used[track]; ++i) {
        const LabNote *n = &notes[i];
        if (n->id) fprintf(f, "note %d %u %u %u %u %u\n",
                           i, n->id, n->start, n->duration, n->pitch, n->velocity);
    }
    fputs("end\n", f);
}

static void write_controls(FILE *f, const char *group, int track, const InstrumentDescriptor *d,
                           const uint8_t *base, const LabKit *kit, const uint32_t *edits)
{
    fprintf(f, "%s %c %s\n", group, track_symbol(track), d->id);
    const unsigned base_count = d->engine == ENGINE_AMY ? AMY_LEGACY_PARAMS : d->parameter_count;
    for (unsigned i = 0; base && i < base_count; ++i)
        if (base[i]) fprintf(f, "base %s %d %d\n", d->parameters[i].id, d->parameters[i].voice, base[i] - 1);
    for (int i = AMY_LEGACY_PARAMS; edits && i < AMY_PARAMS; ++i)
        if (edits[i - AMY_LEGACY_PARAMS])
            fprintf(f, "edit %s %d\n", d->parameters[i].id, (int)edits[i - AMY_LEGACY_PARAMS] - 1 + d->parameters[i].minimum);
    for (int i = 0; kit && i < kit->count; ++i) {
        const LabAutomation *e = &kit->events[i];
        const InstrumentParameter *param = &d->parameters[e->parameter];
        fprintf(f, "auto %s %d %u %u\n", param->id, param->voice, e->step, e->value);
    }
    fputs("endkit\n", f);
}

static void write_kit(FILE *f, int k, const uint8_t *base, const LabKit *kit)
{
    write_controls(f, "kit", LAB_DRUM, instrument_descriptor(ENGINE_6W6 + k), base, kit, NULL);
}

static bool has_bank_data(const LabControlBank *bank)
{
    if (bank->bank) return true;
    for (int i = 0; i < LAB_NATIVE_CONTROLS; ++i)
        if (bank->cc[i]) return true;
    return false;
}

static void write_control_bank(FILE *f, int t, const InstrumentDescriptor *d, const LabControlBank *bank)
{
    fprintf(f, "controls %c %s %u\n", track_symbol(t), d->id, bank->bank);
    for (unsigned i = 0; i < d->parameter_count; ++i)
        if (bank->cc[i])
            fprintf(f, "cc %s %d %d\n", d->parameters[i].id, d->parameters[i].voice, bank->cc[i] - 1);
    fputs("endcontrols\n", f);
}

static bool has_synth_edits(const LabProject *p)
{
    for (int k = 0; k < DRUM_KITS; ++k)
        if (has_bank_data(&p->drum_controls[k])) return true;
    for (int t = 0; t < LAB_SYNTHS; ++t) {
        if (has_bank_data(&p->synth_controls[t])) return true;
        for (int i = 1; i < AMY_LEGACY_PARAMS; ++i)
            if (p->synth_base[t][i]) return true;
        for (int slot = 0; slot < LAB_PATTERNS; ++slot) {
            if (!p->patterns[slot].id) continue;
            const LabKit *lane = &p->patterns[slot].levels[t];
            for (int i = 0; i < lane->count; ++i)
                if (lane->events[i].parameter != AMY_PARAM_LEVEL) return true;
        }
    }
    return false;
}

static void write_track(FILE *f, int t, const LabTrack *track, bool poly)
{
    if (poly) {
        const InstrumentDescriptor *d = instrument_descriptor(track->engine);
        fprintf(f, "track %c %s %s %d %d %d %d %d %u %s\n",
                track_symbol(t), track->kind == TRACK_DRUM ? "drum" : "melody", d->id,
                track->patch, track->level, track->mute, track->channel, track->swing,
                track->lane_mutes, track->name);
    } else {
        fprintf(f, "track %d %d %d %d %d %s\n", track->patch, track->level,
                track->mute, track->channel, track->swing, track->name);
    }
}

static bool needs_track_format(const LabProject *p)
{
    if (p->explicit_tracks || p->sync_mode || p->sync_output[0] || p->next_track != LAB_INITIAL_TRACKS + 1 || p->track_count != LAB_INITIAL_TRACKS) return true;
    for (int t = 0; t < LAB_TRACKS; ++t)
        for (int parameter = 0; parameter < AMY_EDIT_PARAMS; ++parameter)
            if (p->synth_edits[t][parameter]) return true;
    for (int t = 0; t < LAB_INITIAL_TRACKS; ++t)
        if (p->order[t] != t || p->tracks[t].solo || p->tracks[t].pan ||
            p->tracks[t].voices != (t == LAB_DRUM ? 0 : LEGACY_SYNTH_VOICES)) return true;
    return false;
}

static void write_tracks(FILE *f, const LabProject *p)
{
    fprintf(f, "tracks %u %u\n", p->track_count, p->next_track);
    for (int i = 0; i < p->track_count; ++i) {
        const int t = p->order[i];
        const LabTrack *track = &p->tracks[t];
        fprintf(f, "slot %d %u %d %d %d %d\n", t, track->id, track->voices, track->kit_slot, track->solo, track->pan);
        write_track(f, t, track, true);
        if (track->engine == ENGINE_MIDI)
            fprintf(f, "output %s %u %u %u %u %u %u %u\n", track->output[0] ? track->output : "-",
                    track->send_channel, track->monitor, track->program, track->send_cc[0],
                    track->send_cc[1], track->send_cc[2], track->send_cc[3]);
        if (track->kind == TRACK_DRUM) {
            for (int k = 0; k < DRUM_KITS; ++k) {
                const int bank = track->kit_slot * DRUM_KITS + k;
                const InstrumentDescriptor *d = instrument_descriptor(ENGINE_6W6 + k);
                write_controls(f, "part", t, d, p->base[bank], NULL, NULL);
                write_control_bank(f, t, d, &p->drum_controls[bank]);
            }
        } else {
            const InstrumentDescriptor *d = lab_descriptor(p, t);
            write_controls(f, "part", t, d, p->synth_base[t], NULL, track->engine == ENGINE_AMY ? p->synth_edits[t] : NULL);
            write_control_bank(f, t, d, &p->synth_controls[t]);
        }
    }
    fprintf(f, "sync %u %s\n", p->sync_mode, p->sync_output[0] ? p->sync_output : "-");
}

static void write_track_pattern(FILE *f, const LabProject *p, const LabPattern *pattern)
{
    for (int i = 0; i < p->track_count; ++i) {
        const int t = p->order[i];
        const LabTrack *track = &p->tracks[t];
        fprintf(f, "notes %u\n", track->id);
        write_notes(f, pattern, t);
        if (track->kind == TRACK_DRUM) {
            for (int k = 0; k < DRUM_KITS; ++k)
                write_controls(f, "part", t, instrument_descriptor(ENGINE_6W6 + k), NULL,
                               &pattern->kits[track->kit_slot * DRUM_KITS + k], NULL);
        } else write_controls(f, "part", t, lab_descriptor(p, t), NULL, &pattern->levels[t], NULL);
    }
}

bool lab_read_track_settings(FILE *f, LabProject *p)
{
    char text[128];
    int used = 0;
    lab_project_init(p);
    return row(f, text) && sscanf(text, "settings %3d %2d %1d%n", &p->bpm, &p->swing, &p->midi, &used) == 3 &&
           end_row(text, used) && read_tracks(f, p) && lab_project_valid(p);
}

bool lab_write_track_settings(FILE *f, const LabProject *p)
{
    fprintf(f, "settings %d %d %d\n", p->bpm, p->swing, p->midi);
    write_tracks(f, p);
    return !ferror(f);
}

static bool write_project(FILE *f, const LabProject *p, bool poly)
{
    int count = 0;
    for (int i = 0; i < LAB_PATTERNS; ++i) count += p->patterns[i].id != 0;
    const bool tracks = poly && needs_track_format(p);
    bool synth = poly && !tracks && has_synth_edits(p);
    fputs(tracks ? tracks_header : synth ? synth_header : poly ? poly_header : "AMYLAB 1\n", f);
    if (poly)
        fprintf(f, "song %d %d %d %u %u %d %u %d %d %d %d\n", p->bpm, p->swing, p->midi,
                p->next_id, p->next_pattern, p->edit, p->playback_id, p->song_mode, p->song_loop, count, p->entry_count);
    else
        fprintf(f, "song %d %d %d %d %u\n", p->bpm, p->swing, p->patterns[0].bars, p->midi, p->next_id);
    if (tracks) write_tracks(f, p);
    else {
        for (int t = 0; t < (poly ? LAB_INITIAL_TRACKS : LAB_SYNTHS); ++t) {
            write_track(f, t, &p->tracks[t], poly);
            if (!poly) write_notes(f, &p->patterns[0], t);
        }
        for (int k = 0; poly && k < DRUM_KITS; ++k) write_kit(f, k, p->base[k], NULL);
        if (synth) {
            for (int t = 0; t < LAB_SYNTHS; ++t) {
                write_controls(f, "synth", t, amy_descriptor(), p->synth_base[t], NULL, NULL);
            }
            for (int t = 0; t < LAB_SYNTHS; ++t)
                write_control_bank(f, t, amy_descriptor(), &p->synth_controls[t]);
            for (int k = 0; k < DRUM_KITS; ++k)
                write_control_bank(f, LAB_DRUM, instrument_descriptor(ENGINE_6W6 + k), &p->drum_controls[k]);
        }
    }
    for (int i = 0; poly && i < LAB_PATTERNS; ++i) {
        const LabPattern *pattern = &p->patterns[i];
        if (!pattern->id) continue;
        fprintf(f, "pattern %d %u %u %s\n", i, pattern->id, pattern->bars, pattern->name);
        if (tracks) {
            write_track_pattern(f, p, pattern);
            fputs("endpattern\n", f);
            continue;
        }
        for (int t = 0; t < LAB_INITIAL_TRACKS; ++t) {
            fprintf(f, "notes %c\n", track_symbol(t));
            write_notes(f, pattern, t);
        }
        for (int k = 0; k < DRUM_KITS; ++k) write_kit(f, k, NULL, &pattern->kits[k]);
        for (int t = 0; t < LAB_SYNTHS; ++t) {
            const LabKit *kit = &pattern->levels[t];
            if (synth) {
                write_controls(f, "synth", t, amy_descriptor(), NULL, kit, NULL);
                continue;
            }
            fprintf(f, "level %c\n", track_symbol(t));
            for (int j = 0; j < kit->count; ++j)
                fprintf(f, "point %u %u\n", kit->events[j].step, kit->events[j].value);
            fputs("end\n", f);
        }
        fputs("endpattern\n", f);
    }
    for (int i = 0; poly && i < p->entry_count; ++i)
        fprintf(f, "entry %u %u\n", p->entries[i].pattern, p->entries[i].repeats);
    return fflush(f) == 0 && !ferror(f);
}

static const char *save(const char *directory, const char *name, const LabProject *p, bool replace,
                        bool poly)
{
    if (!lab_file_name(name)) return "Invalid project name";
    if (!lab_project_valid(p) || (!poly && needs_track_format(p))) return "Invalid project";
    char path[4096], temp[4096];
    if (snprintf(path, sizeof path, "%s/%s.%s", directory, name, poly ? "zpoly" : "amy") >= (int)sizeof path ||
        snprintf(temp, sizeof temp, "%s/.save-XXXXXX", directory) >= (int)sizeof temp)
        return "Project path too long";
    if (mkdir(directory, 0700) && errno != EEXIST) return "Could not make folder";
    int fd = mkstemp(temp);
    if (fd < 0) return "Could not create save";
    FILE *f = fdopen(fd, "w");
    bool ok = f && write_project(f, p, poly) && !fsync(fd);
    if (f ? fclose(f) : close(fd)) ok = false;
    const char *error = NULL;
    if (!ok) error = "Could not write project";
    else if (replace ? rename(temp, path) : link(temp, path))
        error = errno == EEXIST ? "Name already exists" : "Could not install save";
    unlink(temp);
    return error;
}


const char *lab_file_load(const char *directory, const char *name, LabProject *p)
{
    return load(directory, name, p, false);
}

const char *lab_file_save(const char *directory, const char *name, const LabProject *p, bool replace)
{
    return save(directory, name, p, replace, false);
}

const char *poly_file_load(const char *directory, const char *name, LabProject *p)
{
    return load(directory, name, p, true);
}

const char *poly_file_save(const char *directory, const char *name, const LabProject *p, bool replace)
{
    return save(directory, name, p, replace, true);
}
