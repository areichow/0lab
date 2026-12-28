#define _POSIX_C_SOURCE 200809L
#include "project_file.h"
#include <stdio.h>
#include <string.h>

bool lab_file_name(const char *name)
{
    size_t n = strlen(name);
    return n && n <= 20 &&
           strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") == n;
}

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

static bool read_kit(FILE *f, uint8_t *base, const InstrumentDescriptor *d, uint32_t *edits)
{
    char text[128], key[32];
    int voice, value, used;
    while (row(f, text)) {
        if (!strcmp(text, "endkit\n")) return true;
        used = 0;
        if (base && sscanf(text, "base %31s %3d %3d%n", key, &voice, &value, &used) == 3 &&
            end_row(text, used)) {
            int parameter = instrument_parameter(d, key, voice);
            if (parameter < 0 || (d->engine == ENGINE_AMY && parameter >= AMY_LEGACY_PARAMS) ||
                value < 0) return false;
            if (d->engine == ENGINE_AMY && amy_parameter_wide(parameter)) {
                /* Legacy % ROM attack/decay/release base values fall back to resolved ROM ms. */
                continue;
            }
            if (d->engine == ENGINE_AMY && parameter == AMY_PARAM_FM_ENVELOPE &&
                value >= 10 && value < d->parameters[parameter].minimum)
                value = d->parameters[parameter].minimum;
            if (value > d->parameters[parameter].maximum || base[parameter]) return false;
            base[parameter] = value + 1;
        } else if (edits && sscanf(text, "edit %31s %7d%n", key, &value, &used) == 2 && end_row(text, used)) {
            int parameter = instrument_parameter(d, key, 0);
            if (parameter < 0 || !amy_parameter_wide(parameter) || edits[parameter] ||
                value < d->parameters[parameter].minimum || value > d->parameters[parameter].maximum) return false;
            edits[parameter] = value - d->parameters[parameter].minimum + 1;
        } else return false;
    }
    return false;
}

static bool read_track(FILE *f, LabTrack *track, int t)
{
    char text[128], key[8], kind[8], id;
    unsigned mutes;
    int used = 0;
    if (!row(f, text) ||
        sscanf(text, "track %c %7s %7s %3d %3d %1d %2d %2d %6u %12[^\n]%n",
               &id, kind, key, &track->patch, &track->level, &track->mute, &track->channel,
               &track->swing, &mutes, track->name, &used) != 10 ||
        id != track_symbol(t) || !end_row(text, used)) return false;
    const InstrumentDescriptor *d = instrument_by_id(key);
    if (!d || strcmp(kind, d->kind == TRACK_DRUM ? "drum" : "melody")) return false;
    track->kind = d->kind;
    track->engine = d->engine;
    track->lane_mutes = mutes;
    return true;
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

static bool read_part_kit(FILE *f, int t, const InstrumentDescriptor *d, uint8_t *base, uint32_t *edits)
{
    char text[128], heading[32];
    snprintf(heading, sizeof heading, "part %c %s\n", track_symbol(t), d->id);
    return row(f, text) && !strcmp(text, heading) && read_kit(f, base, d, edits);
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
        if (!read_track(f, track, t)) return false;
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
                if (k == drum_index(ENGINE_PCM)) {
                    long pos = ftell(f);
                    if (pos < 0 || !row(f, text) || fseek(f, pos, SEEK_SET)) return false;
                    if (strncmp(text, "part ", 5)) {
                        if (track->engine == ENGINE_PCM) return false;
                        break; /* pre-PCM */
                    }
                }
                const int bank = kit_slot * DRUM_KITS + k;
                const InstrumentDescriptor *d = instrument_descriptor(drum_engine(k));
                if (!read_part_kit(f, t, d, p->base[bank], NULL) ||
                    !read_bank(f, t, d, &p->drum_controls[bank])) return false;
            }
        } else {
            const InstrumentDescriptor *d = lab_descriptor(p, t);
            if (!read_part_kit(f, t, d, p->synth_base[t], track->engine == ENGINE_AMY ? p->synth_edits[t] : NULL) ||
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

static void write_controls(FILE *f, const char *group, int track, const InstrumentDescriptor *d,
                           const uint8_t *base, const uint32_t *edits)
{
    fprintf(f, "%s %c %s\n", group, track_symbol(track), d->id);
    const unsigned base_count = d->engine == ENGINE_AMY ? AMY_LEGACY_PARAMS : d->parameter_count;
    for (unsigned i = 0; base && i < base_count; ++i)
        if (base[i] && !(d->engine == ENGINE_AMY && amy_parameter_wide((int)i)))
            fprintf(f, "base %s %d %d\n", d->parameters[i].id, d->parameters[i].voice, base[i] - 1);
    for (int i = 0; edits && i < AMY_PARAMS; ++i)
        if (amy_parameter_wide(i) && edits[i])
            fprintf(f, "edit %s %d\n", d->parameters[i].id, (int)edits[i] - 1 + d->parameters[i].minimum);
    fputs("endkit\n", f);
}

static void write_control_bank(FILE *f, int t, const InstrumentDescriptor *d, const LabControlBank *bank)
{
    fprintf(f, "controls %c %s %u\n", track_symbol(t), d->id, bank->bank);
    for (unsigned i = 0; i < d->parameter_count; ++i)
        if (bank->cc[i])
            fprintf(f, "cc %s %d %d\n", d->parameters[i].id, d->parameters[i].voice, bank->cc[i] - 1);
    fputs("endcontrols\n", f);
}

static void write_track(FILE *f, int t, const LabTrack *track)
{
    const InstrumentDescriptor *d = instrument_descriptor(track->engine);
    fprintf(f, "track %c %s %s %d %d %d %d %d %u %s\n",
            track_symbol(t), track->kind == TRACK_DRUM ? "drum" : "melody", d->id,
            track->patch, track->level, track->mute, track->channel, track->swing,
            track->lane_mutes, track->name);
}

static void write_tracks(FILE *f, const LabProject *p)
{
    fprintf(f, "tracks %u %u\n", p->track_count, p->next_track);
    for (int i = 0; i < p->track_count; ++i) {
        const int t = p->order[i];
        const LabTrack *track = &p->tracks[t];
        fprintf(f, "slot %d %u %d %d %d %d\n", t, track->id, track->voices, track->kit_slot, track->solo, track->pan);
        write_track(f, t, track);
        if (track->engine == ENGINE_MIDI)
            fprintf(f, "output %s %u %u %u %u %u %u %u\n", track->output[0] ? track->output : "-",
                    track->send_channel, track->monitor, track->program, track->send_cc[0],
                    track->send_cc[1], track->send_cc[2], track->send_cc[3]);
        if (track->kind == TRACK_DRUM) {
            for (int k = 0; k < DRUM_KITS; ++k) {
                // Keep the legacy settings prefix intact for projects without PCM.
                const int bank = track->kit_slot * DRUM_KITS + k;
                const InstrumentDescriptor *d = instrument_descriptor(drum_engine(k));
                if (d->engine == ENGINE_PCM && track->engine != ENGINE_PCM &&
                    !memcmp(p->base[bank], (uint8_t[DRUM_CONTROLS]){0}, DRUM_CONTROLS) &&
                    !memcmp(&p->drum_controls[bank], &(LabControlBank){0}, sizeof(LabControlBank))) continue;
                write_controls(f, "part", t, d, p->base[bank], NULL);
                write_control_bank(f, t, d, &p->drum_controls[bank]);
            }
        } else {
            const InstrumentDescriptor *d = lab_descriptor(p, t);
            write_controls(f, "part", t, d, p->synth_base[t], track->engine == ENGINE_AMY ? p->synth_edits[t] : NULL);
            write_control_bank(f, t, d, &p->synth_controls[t]);
        }
    }
    fprintf(f, "sync %u %s\n", p->sync_mode, p->sync_output[0] ? p->sync_output : "-");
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
