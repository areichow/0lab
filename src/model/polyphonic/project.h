#ifndef AMY_PROJECT_H
#define AMY_PROJECT_H
#include "musical_time.h"
#include "../../instrument/amy_catalog.h"
#include <stdbool.h>
#ifdef __cplusplus
#include <new>
#endif

#ifdef __cplusplus
extern "C" {
#endif

enum { LAB_SYNTHS = 2, LAB_TRACKS = 32, LAB_INTERNAL_TRACKS = 16, LAB_EXTERNAL_TRACKS = 16, LAB_DRUM = 2, LAB_INITIAL_TRACKS = 3,
       LAB_DRUM_INSTANCES = 16, LAB_KIT_BANKS = DRUM_KITS * LAB_DRUM_INSTANCES, LAB_AUTOMATION = 512, LAB_STEPS = 16, LAB_BARS = 8, LAB_NOTES = 2304,
       LAB_PATTERN_NOTES = 6144, LAB_MELODIC_NOTES = 768, LAB_PATTERNS = 16, LAB_ENTRIES = 64, LAB_REPEATS = 32,
       LAB_STEP = PHRASE_BEAT / 4, LAB_BAR = LAB_STEPS * LAB_STEP,
       LAB_MIDI_PORT = 48, LAB_MIDI_CCS = 4, LAB_ENCODERS = 8, LAB_VOICES = 4, LAB_DEFAULT_BASS_VOICES = 2, LAB_MAX_TRACK_VOICES = 8, LAB_MAX_VOICES = 32, LAB_OSCS = 208 };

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

typedef struct LabKit LabKit;
void lab_kit_clear(LabKit *);
bool lab_kit_copy(LabKit *, const LabKit *);
bool lab_kit_reserve(LabKit *);
struct LabKit {
    uint16_t count;
    LabAutomation *events;
#ifdef __cplusplus
    LabKit() : count(0), events(nullptr) {}
    ~LabKit() { lab_kit_clear(this); }
    LabKit(const LabKit& other) : LabKit() { if (!lab_kit_copy(this, &other)) throw std::bad_alloc(); }
    LabKit& operator=(const LabKit& other) { if (this != &other && !lab_kit_copy(this, &other)) throw std::bad_alloc(); return *this; }
#endif
};

typedef struct {
    char name[13];
    TrackKind kind;
    EngineId engine;
    uint32_t id, lane_mutes;
    int voices, kit_slot, solo;
    int patch, level, pan, mute, channel, swing;
    char output[LAB_MIDI_PORT];
    uint8_t send_channel, monitor, program; /* Program zero disables Program Change. */
    uint8_t send_cc[LAB_MIDI_CCS];
} LabTrack;

typedef struct LabPattern LabPattern;
void lab_pattern_clear(LabPattern *);
bool lab_pattern_copy(LabPattern *, const LabPattern *);
bool lab_pattern_reserve(LabPattern *);
struct LabPattern {
    uint32_t id;
    char name[13];
    uint8_t bars;
    uint16_t used[LAB_TRACKS]; /* One past the last occupied note slot. */
    LabNote *notes; /* Packed per-slot ranges. Internal holes retain their deadlines. */
    LabKit kits[LAB_KIT_BANKS], levels[LAB_TRACKS];
#ifdef __cplusplus
    LabPattern() : id(0), name{}, bars(0), used{}, notes(nullptr) {}
    ~LabPattern() { lab_pattern_clear(this); }
    LabPattern(const LabPattern& other) : LabPattern() { if (!lab_pattern_copy(this, &other)) throw std::bad_alloc(); }
    LabPattern& operator=(const LabPattern& other) { if (this != &other && !lab_pattern_copy(this, &other)) throw std::bad_alloc(); return *this; }
#endif
};

typedef struct {
    uint32_t pattern;
    uint8_t repeats;
} LabEntry;

typedef struct {
    unsigned notes, ends, points;
} LabTrim;

enum { LAB_NATIVE_CONTROLS = (int)AMY_PARAMS > (int)DRUM_CONTROLS ? (int)AMY_PARAMS : (int)DRUM_CONTROLS };
typedef struct {
    uint8_t bank;
    uint8_t cc[LAB_NATIVE_CONTROLS]; /* Zero unbound, otherwise MIDI CC + 1. */
} LabControlBank;

typedef struct {
    int bpm, swing, midi, edit, entry_count;
    bool song_loop, song_mode, explicit_tracks;
    uint32_t next_id, next_pattern, playback_id, next_track;
    uint8_t track_count, order[LAB_TRACKS], sync_mode;
    char sync_output[LAB_MIDI_PORT];
    LabTrack tracks[LAB_TRACKS];
    uint8_t synth_base[LAB_TRACKS][AMY_LEGACY_PARAMS];
    /* Zero means ROM. Otherwise: descriptor steps above minimum, plus one. */
    uint32_t synth_edits[LAB_TRACKS][AMY_EDIT_PARAMS];
    uint8_t base[LAB_KIT_BANKS][DRUM_CONTROLS]; /* Zero means factory; otherwise value + 1. */
    LabControlBank synth_controls[LAB_TRACKS], drum_controls[LAB_KIT_BANKS];
    LabPattern patterns[LAB_PATTERNS];
    LabEntry entries[LAB_ENTRIES];
} LabProject;

const InstrumentPatch *lab_patch(int id);
int lab_default_patch(int track);
int lab_track_find(const LabProject *, uint32_t id);
int lab_track_position(const LabProject *, int slot);
bool lab_track_move(LabProject *, int slot, int delta);
int lab_track_add(LabProject *, EngineId, const char *name, int source);
int lab_track_add_config(LabProject *, const LabTrack *configuration);
bool lab_track_delete(LabProject *, int slot);
bool lab_voice_count_valid(int);
bool lab_resources_fit(const LabProject *, int replace, int patch, int voices);
unsigned lab_oscillators(const LabProject *);
unsigned lab_voices(const LabProject *);
int lab_kit_bank(const LabTrack *);
bool lab_sequence_audible(const LabProject *, int track);
const LabControlBank *lab_control_bank(const LabProject *, int track);
int lab_amy_edit(const LabProject *, int track, int parameter);
const uint8_t *lab_base_const(const LabProject *, int track);
const LabKit *lab_parameter_lane_const(const LabProject *, int track, int slot);
void lab_project_clear(LabProject *);
bool lab_project_copy(LabProject *, const LabProject *);
void lab_project_init(LabProject *);
void lab_project_demo(LabProject *);
void lab_project_groove(LabProject *);
bool lab_bars_valid(int);
int lab_pattern_find(const LabProject *, uint32_t id);
int lab_pattern_create(LabProject *, int source, const char *name, int bars);
unsigned lab_pattern_references(const LabProject *, uint32_t id);
bool lab_pattern_delete(LabProject *, int slot);
LabTrim lab_pattern_trim(LabProject *, LabPattern *, int bars, bool apply);
void lab_pattern_rotate(LabProject *, LabPattern *, int track, int steps);
int lab_note_capacity(TrackKind kind);
unsigned lab_pattern_note_room(const LabPattern *);
bool lab_pattern_resize_notes(LabPattern *, int track, unsigned size);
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
int lab_mix_level_index(const InstrumentDescriptor *);
int lab_mix_pan_index(const InstrumentDescriptor *);
int lab_parameter_default(const LabProject *, int track, int parameter);
LabKit *lab_parameter_lane(LabProject *, int track, int slot);
int lab_control_bank_count(const LabProject *, int track);
int lab_encoder_parameter(const LabProject *, int track, int index);
bool lab_port_valid(const char port[LAB_MIDI_PORT]);
bool lab_output_valid(const LabProject *, int track);
bool lab_cc_allowed(int cc);
bool lab_cc_valid(const LabProject *);
bool lab_project_valid(const LabProject *);
int lab_add(LabProject *, int track, LabNote);
int lab_clamp(int value, int min, int max);
#ifdef __cplusplus
}
#endif
#endif
