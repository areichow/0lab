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

static bool read_kit(FILE *f, LabKit *kit, const InstrumentDescriptor *d)
{
    char text[128], key[32];
    int voice, step, value, used;
    while (row(f, text)) {
        if (!strcmp(text, "endkit\n")) return true;
        used = 0;
        if (sscanf(text, "base %31s %3d %3d%n", key, &voice, &value, &used) == 3 &&
            end_row(text, used)) {
            int parameter = instrument_parameter(d, key, voice);
            if (parameter < 0 || value < 0 || value > 127 || kit->base[parameter]) return false;
            kit->base[parameter] = value + 1;
        } else if (sscanf(text, "auto %31s %3d %2d %3d%n", key, &voice, &step, &value, &used) == 4 &&
                   end_row(text, used)) {
            int parameter = instrument_parameter(d, key, voice);
            if (value < 0 || lab_automation_find(kit, parameter, step) >= 0 ||
                !lab_automation_set(kit, parameter, step, value)) return false;
        } else return false;
    }
    return false;
}

static bool parse(FILE *f, LabProject *p, bool poly)
{
    char text[128];
    int used = 0;
    long long next;
    if (!row(f, text) ||
        sscanf(text, "song %3d %2d %1d %1d %11lld%n", &p->bpm, &p->swing,
               &p->bars, &p->midi, &next, &used) != 5 || !end_row(text, used) ||
        next < 1 || next > UINT32_MAX) return false;
    p->next_id = next;
    for (int t = 0; t < (poly ? LAB_TRACKS : LAB_SYNTHS); ++t) {
        LabTrack *track = &p->tracks[t];
        used = 0;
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
        } else if (sscanf(text, "track %3d %3d %1d %2d %2d %12[^\n]%n",
                          &track->patch, &track->level, &track->mute, &track->channel,
                          &track->swing, track->name, &used) != 6 || !end_row(text, used)) return false;
        int previous = -1;
        for (;;) {
            if (!row(f, text)) return false;
            if (!strcmp(text, "end\n")) break;
            int slot, pitch, velocity;
            long long id, start, duration;
            used = 0;
            if (sscanf(text, "note %3d %11lld %9lld %9lld %3d %3d%n",
                       &slot, &id, &start, &duration, &pitch, &velocity, &used) != 6 ||
                !end_row(text, used) || slot <= previous || slot >= LAB_NOTES ||
                id < 1 || id >= next || start < 0 || start >= LAB_BARS * LAB_BAR ||
                duration < 1 || duration > LAB_BARS * LAB_BAR || pitch < 0 ||
                pitch > 127 || velocity < 1 || velocity > 127) return false;
            previous = slot;
            track->notes[slot] = (LabNote){id, start, duration, pitch, velocity};
        }
    }
    for (int k = 0; poly && k < DRUM_KITS; ++k) {
        const InstrumentDescriptor *d = instrument_descriptor(ENGINE_6W6 + k);
        char heading[20];
        snprintf(heading, sizeof heading, "kit c %s\n", d->id);
        if (!row(f, text) || strcmp(text, heading) || !read_kit(f, &p->kits[k], d)) return false;
    }
    return fgetc(f) == EOF && !ferror(f) && lab_project_valid(p);
}

static const char *load(const char *directory, const char *name, LabProject *p,
                        const char *extension, const char *header)
{
    if (!lab_file_name(name)) return "Invalid project name";
    char path[4096];
    if (snprintf(path, sizeof path, "%s/%s.%s", directory, name, extension) >= (int)sizeof path)
        return "Project path too long";
    FILE *f = fopen(path, "r");
    if (!f) return errno == ENOENT ? "Project not found" : "Could not open project";
    LabProject loaded;
    lab_project_init(&loaded);
    char first[128];
    bool signature = row(f, first) && !strcmp(first, header);
    bool ok = signature && parse(f, &loaded, !strcmp(extension, "zpoly"));
    fclose(f);
    if (!signature && !strcmp(extension, "zpoly")) return "Incompatible project version";
    if (!ok) return "Invalid project format";
    *p = loaded;
    return NULL;
}

static bool write_project(FILE *f, const LabProject *p, const char *header, bool poly)
{
    fputs(header, f);
    fprintf(f, "song %d %d %d %d %u\n",
            p->bpm, p->swing, p->bars, p->midi, p->next_id);
    for (int t = 0; t < (poly ? LAB_TRACKS : LAB_SYNTHS); ++t) {
        const LabTrack *track = &p->tracks[t];
        if (poly) {
            const InstrumentDescriptor *d = instrument_descriptor(track->engine);
            fprintf(f, "track %c %s %s %d %d %d %d %d %u %s\n",
                    'a' + t, track->kind == TRACK_DRUM ? "drum" : "melody", d->id,
                    track->patch, track->level, track->mute, track->channel, track->swing,
                    track->lane_mutes, track->name);
        } else fprintf(f, "track %d %d %d %d %d %s\n", track->patch, track->level,
                track->mute, track->channel, track->swing, track->name);
        for (int i = 0; i < LAB_NOTES; ++i) {
            const LabNote *n = &track->notes[i];
            if (n->id) fprintf(f, "note %d %u %u %u %u %u\n",
                               i, n->id, n->start, n->duration, n->pitch, n->velocity);
        }
        fputs("end\n", f);
    }
    for (int k = 0; poly && k < DRUM_KITS; ++k) {
        const LabKit *kit = &p->kits[k];
        const InstrumentDescriptor *d = instrument_descriptor(ENGINE_6W6 + k);
        fprintf(f, "kit c %s\n", d->id);
        for (unsigned i = 0; i < d->parameter_count; ++i)
            if (kit->base[i]) fprintf(f, "base %s %d %d\n", d->parameters[i].id,
                                      d->parameters[i].voice, kit->base[i] - 1);
        for (int i = 0; i < kit->count; ++i) {
            const LabAutomation *e = &kit->events[i];
            const InstrumentParameter *param = &d->parameters[e->parameter];
            fprintf(f, "auto %s %d %u %u\n", param->id, param->voice, e->step, e->value);
        }
        fputs("endkit\n", f);
    }
    return fflush(f) == 0 && !ferror(f);
}

static const char *save(const char *directory, const char *name, const LabProject *p, bool replace,
                        const char *extension, const char *header)
{
    if (!lab_file_name(name)) return "Invalid project name";
    if (!lab_project_valid(p)) return "Invalid project";
    char path[4096], temp[4096];
    if (snprintf(path, sizeof path, "%s/%s.%s", directory, name, extension) >= (int)sizeof path ||
        snprintf(temp, sizeof temp, "%s/.save-XXXXXX", directory) >= (int)sizeof temp)
        return "Project path too long";
    if (mkdir(directory, 0700) && errno != EEXIST) return "Could not make folder";
    int fd = mkstemp(temp);
    if (fd < 0) return "Could not create save";
    FILE *f = fdopen(fd, "w");
    bool ok = f && write_project(f, p, header, !strcmp(extension, "zpoly")) && !fsync(fd);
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
    return load(directory, name, p, "amy", "AMYLAB 1\n");
}

const char *lab_file_save(const char *directory, const char *name, const LabProject *p, bool replace)
{
    return save(directory, name, p, replace, "amy", "AMYLAB 1\n");
}

const char *poly_file_load(const char *directory, const char *name, LabProject *p)
{
    return load(directory, name, p, "zpoly", "ZEROACID POLYPHONIC 2\n");
}

const char *poly_file_save(const char *directory, const char *name, const LabProject *p, bool replace)
{
    return save(directory, name, p, replace, "zpoly", "ZEROACID POLYPHONIC 2\n");
}
