#ifndef AMY_PROJECT_H
#define AMY_PROJECT_H
#include "musical_time.h"
#include "../../instrument/amy_catalog.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { LAB_SYNTHS = 2, LAB_TRACKS = 3, LAB_DRUM = 2, LAB_AUTOMATION = 512, LAB_STEPS = 16, LAB_BARS = 8, LAB_NOTES = 2304,
       LAB_MELODIC_NOTES = 768, LAB_PATTERNS = 16, LAB_ENTRIES = 64, LAB_REPEATS = 32,
       LAB_STEP = PHRASE_BEAT / 4, LAB_BAR = LAB_STEPS * LAB_STEP,
       LAB_ENCODERS = 8, LAB_VOICES = 4, LAB_OSCS = 128 };

typedef struct {
    uint32_t id; /* Zero denotes a vacant slot. */
    uint32_t start, duration;
    uint8_t pitch, velocity;
} LabNote;

typedef struct {
    uint8_t parameter; /* Catalog slot; the codec stores the stable key and voice. */
    uint8_t step;
    uint8_t value;
} LabAutomation;

typedef struct {
    uint16_t count;
    LabAutomation events[LAB_AUTOMATION];
} LabKit;

typedef struct {
    char name[13];
    TrackKind kind;
    EngineId engine;
    uint32_t lane_mutes;
    int patch, level, mute, channel, swing;
} LabTrack;

typedef struct {
    uint32_t id;
    char name[13];
    uint8_t bars;
    uint16_t used[LAB_TRACKS]; /* One past the last occupied note slot. */
    LabNote melody[LAB_SYNTHS][LAB_MELODIC_NOTES], drums[LAB_NOTES];
    LabKit kits[DRUM_KITS], levels[LAB_SYNTHS];
} LabPattern;

typedef struct {
    uint32_t pattern;
    uint8_t repeats;
} LabEntry;

typedef struct {
    unsigned notes, ends, points;
} LabTrim;

typedef struct {
    uint8_t bank;
    uint8_t cc[DRUM_CONTROLS]; /* Zero unbound, otherwise MIDI CC + 1. */
} LabControlBank;

typedef struct {
    int bpm, swing, midi, edit, entry_count;
    bool song_loop, song_mode;
    uint32_t next_id, next_pattern, playback_id;
    LabTrack tracks[LAB_TRACKS];
    uint8_t synth_base[LAB_SYNTHS][AMY_PARAMS];
    uint8_t base[DRUM_KITS][DRUM_CONTROLS]; /* Zero means factory; otherwise value + 1. */
    LabControlBank synth_controls[LAB_SYNTHS], drum_controls[DRUM_KITS];
    LabPattern patterns[LAB_PATTERNS];
    LabEntry entries[LAB_ENTRIES];
} LabProject;

const InstrumentPatch *lab_patch(int id);
int lab_default_patch(int track);
bool lab_patches_fit(const int patches[LAB_SYNTHS]);
void lab_project_init(LabProject *);
void lab_project_demo(LabProject *);
void lab_project_groove(LabProject *);
bool lab_bars_valid(int);
int lab_pattern_find(const LabProject *, uint32_t id);
int lab_pattern_create(LabProject *, int source, const char *name, int bars);
unsigned lab_pattern_references(const LabProject *, uint32_t id);
bool lab_pattern_delete(LabProject *, int slot);
LabTrim lab_pattern_trim(LabPattern *, int bars, bool apply);
void lab_pattern_rotate(LabPattern *, int track, int steps);
int lab_note_capacity(int track);
LabNote *lab_notes(LabPattern *, int track);
const LabNote *lab_notes_const(const LabPattern *, int track);
bool lab_pattern_name(const char *);
int lab_add_to(LabProject *, LabPattern *, int track, LabNote);
int lab_automation_find(const LabKit *, int parameter, int step);
bool lab_automation_set(LabKit *, int parameter, int step, int value);
void lab_automation_values(const LabKit *, const uint8_t *base, unsigned parameter_count, int step, int values[DRUM_CONTROLS]);
const InstrumentDescriptor *lab_descriptor(const LabProject *, int track);
bool lab_parameter_available(const LabProject *, int track, int parameter);
int lab_parameter_base(const LabProject *, int track, int parameter);
int lab_parameter_default(const LabProject *, int track, int parameter);
LabKit *lab_parameter_lane(LabProject *, int track, int slot);
int lab_control_bank_count(const LabProject *, int track);
int lab_encoder_parameter(const LabProject *, int track, int index);
bool lab_cc_allowed(int cc);
bool lab_cc_valid(const LabProject *);
bool lab_project_valid(const LabProject *);
int lab_add(LabProject *, int track, LabNote);
int lab_clamp(int value, int min, int max);
#ifdef __cplusplus
}
#endif
#endif
