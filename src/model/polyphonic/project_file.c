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

static bool parse(FILE *f, LabProject *p)
{
    char text[128];
    int used = 0;
    long long next;
    if (!row(f, text) ||
        sscanf(text, "song %3d %2d %1d %1d %11lld%n", &p->bpm, &p->swing,
               &p->bars, &p->midi, &next, &used) != 5 || !end_row(text, used) ||
        next < 1 || next > UINT32_MAX) return false;
    p->next_id = next;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        LabTrack *track = &p->tracks[t];
        used = 0;
        if (!row(f, text) ||
            sscanf(text, "track %3d %3d %1d %2d %2d %12[^\n]%n",
                   &track->patch, &track->level, &track->mute, &track->channel,
                   &track->swing, track->name, &used) != 6 ||
            !end_row(text, used)) return false;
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
    LabProject loaded = {0};
    char first[128];
    bool signature = row(f, first) && !strcmp(first, header);
    bool ok = signature && parse(f, &loaded);
    fclose(f);
    if (!signature && !strcmp(extension, "zpoly")) return "Incompatible project version";
    if (!ok) return "Invalid project format";
    *p = loaded;
    return NULL;
}

static bool write_project(FILE *f, const LabProject *p, const char *header)
{
    fputs(header, f);
    fprintf(f, "song %d %d %d %d %u\n",
            p->bpm, p->swing, p->bars, p->midi, p->next_id);
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const LabTrack *track = &p->tracks[t];
        fprintf(f, "track %d %d %d %d %d %s\n", track->patch, track->level,
                track->mute, track->channel, track->swing, track->name);
        for (int i = 0; i < LAB_NOTES; ++i) {
            const LabNote *n = &track->notes[i];
            if (n->id) fprintf(f, "note %d %u %u %u %u %u\n",
                               i, n->id, n->start, n->duration, n->pitch, n->velocity);
        }
        fputs("end\n", f);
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
    bool ok = f && write_project(f, p, header) && !fsync(fd);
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
    return load(directory, name, p, "zpoly", "ZEROACID POLYPHONIC 1\n");
}

const char *poly_file_save(const char *directory, const char *name, const LabProject *p, bool replace)
{
    return save(directory, name, p, replace, "zpoly", "ZEROACID POLYPHONIC 1\n");
}
