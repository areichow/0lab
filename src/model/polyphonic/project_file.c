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

static bool row(FILE *f, char text[128])
{
    return fgets(text, 128, f) && strchr(text, '\n');
}

static bool end_row(const char *text, int used)
{
    return used > 0 && !strcmp(text + used, "\n");
}

static const char poly_header[] = "ZEROACID POLYPHONIC 3\n";
static const char synth_header[] = "ZEROACID POLYPHONIC 4\n";

static bool read_kit(FILE *f, uint8_t *base, LabKit *kit, const InstrumentDescriptor *d)
{
    char text[128], key[32];
    int voice, step, value, used;
    while (row(f, text)) {
        if (!strcmp(text, "endkit\n")) return true;
        used = 0;
        if (base && sscanf(text, "base %31s %3d %3d%n", key, &voice, &value, &used) == 3 &&
            end_row(text, used)) {
            int parameter = instrument_parameter(d, key, voice);
            if (parameter < 0 || value < 0 || value > 127 || base[parameter]) return false;
            base[parameter] = value + 1;
        } else if (kit && sscanf(text, "auto %31s %3d %3d %3d%n", key, &voice, &step, &value, &used) == 4 &&
                   end_row(text, used)) {
            int parameter = instrument_parameter(d, key, voice);
            if (value < 0 || lab_automation_find(kit, parameter, step) >= 0 ||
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
                   &track->swing, &mutes, track->name, &used) != 10 || id != 'a' + t || !end_row(text, used)) return false;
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

static bool read_notes(FILE *f, LabPattern *pattern, int track, uint32_t next)
{
    char text[128];
    LabNote *notes = lab_notes(pattern, track);
    while (row(f, text)) {
        if (!strcmp(text, "end\n")) return true;
        int slot, pitch, velocity, used = 0;
        long long id, start, duration;
        if (sscanf(text, "note %4d %11lld %9lld %9lld %3d %3d%n",
                   &slot, &id, &start, &duration, &pitch, &velocity, &used) != 6 ||
            !end_row(text, used) || slot < pattern->used[track] || slot >= lab_note_capacity(track) ||
            id < 1 || id >= next || start < 0 || start >= pattern->bars * LAB_BAR ||
            duration < 1 || duration > pattern->bars * LAB_BAR || pitch < 0 ||
            pitch > 127 || velocity < 1 || velocity > 127) return false;
        notes[slot] = (LabNote){id, start, duration, pitch, velocity};
        pattern->used[track] = slot + 1;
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
    for (int t = 0; t < (poly ? LAB_TRACKS : LAB_SYNTHS); ++t)
        if (!read_track(f, &p->tracks[t], t, poly) || !read_notes(f, pattern, t, p->next_id)) return false;
    for (int k = 0; poly && k < DRUM_KITS; ++k) {
        const InstrumentDescriptor *d = instrument_descriptor(ENGINE_6W6 + k);
        if (!kit_header(f, d) || !read_kit(f, p->base[k], &pattern->kits[k], d)) return false;
    }
    return true;
}

static bool read_synth(FILE *f, int t, uint8_t *base, LabKit *kit)
{
    char text[128], heading[] = "synth a amy\n";
    heading[6] += t;
    return row(f, text) && !strcmp(text, heading) && read_kit(f, base, kit, amy_descriptor());
}

static bool read_pattern(FILE *f, LabPattern *pattern, uint32_t next, bool synth)
{
    char text[128];
    for (int t = 0; t < LAB_TRACKS; ++t) {
        char heading[] = "notes a\n";
        heading[6] += t;
        if (!row(f, text) || strcmp(text, heading) || !read_notes(f, pattern, t, next)) return false;
    }
    for (int k = 0; k < DRUM_KITS; ++k) {
        const InstrumentDescriptor *d = instrument_descriptor(ENGINE_6W6 + k);
        if (!kit_header(f, d) || !read_kit(f, NULL, &pattern->kits[k], d)) return false;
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

static bool read_controls(FILE *f, LabProject *p)
{
    char text[128], type, id[8], key[32];
    unsigned bank_index;
    for (int i = 0; i < LAB_SYNTHS + DRUM_KITS; ++i) {
        const bool drum = i >= LAB_SYNTHS;
        const InstrumentDescriptor *d = drum ? instrument_descriptor(ENGINE_6W6 + i - LAB_SYNTHS) : amy_descriptor();
        LabControlBank *bank = drum ? &p->drum_controls[i - LAB_SYNTHS] : &p->synth_controls[i];
        int used = 0;
        if (!row(f, text) || sscanf(text, "controls %c %7s %3u%n", &type, id, &bank_index, &used) != 3 ||
            type != (drum ? 'c' : 'a' + i) || strcmp(id, d->id) || !end_row(text, used) ||
            bank_index >= (d->parameter_count + LAB_ENCODERS - 1) / LAB_ENCODERS) return false;
        bank->bank = bank_index;
        bool end = false;
        while (row(f, text)) {
            if (!strcmp(text, "endcontrols\n")) { end = true; break; }
            int voice, cc;
            used = 0;
            if (sscanf(text, "cc %31s %3d %3d%n", key, &voice, &cc, &used) != 3 ||
                !end_row(text, used) || !lab_cc_allowed(cc)) return false;
            const int index = instrument_parameter(d, key, voice);
            if (index < 0 || bank->cc[index]) return false;
            bank->cc[index] = cc + 1;
        }
        if (!end) return false;
    }
    return true;
}

static bool read_song(FILE *f, LabProject *p, bool synth)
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
    memset(p->patterns, 0, sizeof p->patterns);
    for (int t = 0; t < LAB_TRACKS; ++t)
        if (!read_track(f, &p->tracks[t], t, true)) return false;
    for (int k = 0; k < DRUM_KITS; ++k) {
        const InstrumentDescriptor *d = instrument_descriptor(ENGINE_6W6 + k);
        if (!kit_header(f, d) || !read_kit(f, p->base[k], NULL, d)) return false;
    }
    for (int t = 0; synth && t < LAB_SYNTHS; ++t)
        if (!read_synth(f, t, p->synth_base[t], NULL)) return false;
    if (synth && !read_controls(f, p)) return false;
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
        if (!read_pattern(f, pattern, p->next_id, synth)) return false;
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
    LabProject *loaded = malloc(sizeof *loaded);
    if (!loaded) { fclose(f); return "Out of memory reading project"; }
    lab_project_init(loaded);
    char first[128];
    const bool header = row(f, first);
    const bool synth = header && poly && !strcmp(first, synth_header);
    const bool modern = synth || (header && poly && !strcmp(first, poly_header));
    const bool legacy = header && !strcmp(first, poly ? "ZEROACID POLYPHONIC 2\n" : "AMYLAB 1\n");
    bool ok = (modern ? read_song(f, loaded, synth) : legacy && read_legacy(f, loaded, poly)) &&
              fgetc(f) == EOF && !ferror(f) && lab_project_valid(loaded);
    fclose(f);
    if (ok) *p = *loaded;
    free(loaded);
    if (!modern && !legacy) return "Incompatible project version";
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
                           const uint8_t *base, const LabKit *kit)
{
    fprintf(f, "%s %c %s\n", group, 'a' + track, d->id);
    for (unsigned i = 0; base && i < d->parameter_count; ++i)
        if (base[i]) fprintf(f, "base %s %d %d\n", d->parameters[i].id, d->parameters[i].voice, base[i] - 1);
    for (int i = 0; kit && i < kit->count; ++i) {
        const LabAutomation *e = &kit->events[i];
        const InstrumentParameter *param = &d->parameters[e->parameter];
        fprintf(f, "auto %s %d %u %u\n", param->id, param->voice, e->step, e->value);
    }
    fputs("endkit\n", f);
}

static void write_kit(FILE *f, int k, const uint8_t *base, const LabKit *kit)
{
    write_controls(f, "kit", LAB_DRUM, instrument_descriptor(ENGINE_6W6 + k), base, kit);
}

static bool has_bank_data(const LabControlBank *bank)
{
    if (bank->bank) return true;
    for (int i = 0; i < DRUM_CONTROLS; ++i)
        if (bank->cc[i]) return true;
    return false;
}

static void write_control_bank(FILE *f, int t, const InstrumentDescriptor *d, const LabControlBank *bank)
{
    fprintf(f, "controls %c %s %u\n", 'a' + t, d->id, bank->bank);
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
        for (int i = 1; i < AMY_PARAMS; ++i)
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

static bool write_project(FILE *f, const LabProject *p, bool poly)
{
    int count = 0;
    for (int i = 0; i < LAB_PATTERNS; ++i) count += p->patterns[i].id != 0;
    bool synth = poly && has_synth_edits(p);
    fputs(synth ? synth_header : poly ? poly_header : "AMYLAB 1\n", f);
    if (poly)
        fprintf(f, "song %d %d %d %u %u %d %u %d %d %d %d\n", p->bpm, p->swing, p->midi,
                p->next_id, p->next_pattern, p->edit, p->playback_id, p->song_mode, p->song_loop, count, p->entry_count);
    else
        fprintf(f, "song %d %d %d %d %u\n", p->bpm, p->swing, p->patterns[0].bars, p->midi, p->next_id);
    for (int t = 0; t < (poly ? LAB_TRACKS : LAB_SYNTHS); ++t) {
        const LabTrack *track = &p->tracks[t];
        if (poly) {
            const InstrumentDescriptor *d = instrument_descriptor(track->engine);
            fprintf(f, "track %c %s %s %d %d %d %d %d %u %s\n",
                    'a' + t, track->kind == TRACK_DRUM ? "drum" : "melody", d->id,
                    track->patch, track->level, track->mute, track->channel, track->swing,
                    track->lane_mutes, track->name);
        } else {
            fprintf(f, "track %d %d %d %d %d %s\n", track->patch, track->level,
                    track->mute, track->channel, track->swing, track->name);
            write_notes(f, &p->patterns[0], t);
        }
    }
    for (int k = 0; poly && k < DRUM_KITS; ++k) write_kit(f, k, p->base[k], NULL);
    for (int t = 0; synth && t < LAB_SYNTHS; ++t)
        write_controls(f, "synth", t, amy_descriptor(), p->synth_base[t], NULL);
    if (synth) {
        for (int t = 0; t < LAB_SYNTHS; ++t)
            write_control_bank(f, t, amy_descriptor(), &p->synth_controls[t]);
        for (int k = 0; k < DRUM_KITS; ++k)
            write_control_bank(f, LAB_DRUM, instrument_descriptor(ENGINE_6W6 + k), &p->drum_controls[k]);
    }
    for (int i = 0; poly && i < LAB_PATTERNS; ++i) {
        const LabPattern *pattern = &p->patterns[i];
        if (!pattern->id) continue;
        fprintf(f, "pattern %d %u %u %s\n", i, pattern->id, pattern->bars, pattern->name);
        for (int t = 0; t < LAB_TRACKS; ++t) {
            fprintf(f, "notes %c\n", 'a' + t);
            write_notes(f, pattern, t);
        }
        for (int k = 0; k < DRUM_KITS; ++k) write_kit(f, k, NULL, &pattern->kits[k]);
        for (int t = 0; t < LAB_SYNTHS; ++t) {
            const LabKit *kit = &pattern->levels[t];
            if (synth) {
                write_controls(f, "synth", t, amy_descriptor(), NULL, kit);
                continue;
            }
            fprintf(f, "level %c\n", 'a' + t);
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
    if (!lab_project_valid(p)) return "Invalid project";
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
