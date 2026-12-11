#ifndef AMY_SEQUENCER_H
#define AMY_SEQUENCER_H
#include "project.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { LAB_KEYBOARD, LAB_MIDI, LAB_SOURCES } LabSource;
typedef enum { LAB_ATTACK, LAB_RELEASE, LAB_PATCH, LAB_LEVEL, LAB_PARAMETERS, LAB_DRUM_RESET, LAB_FREE, LAB_PANIC, LAB_CC,
               LAB_DRUM_MIDI_ON, LAB_DRUM_MIDI_OFF } LabSound;
typedef void (*LabOutput)(void *, LabSound, int track, int pitch_or_patch, int velocity);

typedef struct {
    bool sent;
    bool active;
} LabDeadline;

typedef struct {
    LabDeadline deadlines[LAB_NOTES];
    uint16_t sequence[128];
    bool monitor_blocked;
    bool held[LAB_SOURCES][128], sustained[128], pedal;
} LabPlayback;

typedef struct {
    LabNote note;
    double start;
    int source;
} LabCapture;

typedef struct {
    LabProject project;
    LabPlayback playback[LAB_TRACKS];
    LabCapture take[LAB_NOTES];
    unsigned captured, dropped, revision;
    bool take_failed, playing;
    int armed, recording, effective[LAB_TRACKS];
    int sound, queued, entry, repeat, take_pattern;
    double position, anchor;
    uint64_t origin, cycle;
    bool song_finished, take_playback;
    uint64_t frame, anchor_frame, pair;
    LabOutput output, drum_control;
    bool (*prepare_kit)(void*, int, EngineId);
    bool (*can_allocate)(void*, int, int, int);
    void (*transport_output)(void*, bool playing, int entry);
    void (*midi_cc)(void*, int channel, int cc, int value);
    void *context;
} LabSequencer;

void lab_init(LabSequencer *, LabOutput, void *);
void lab_install(LabSequencer *, const LabProject *);
void lab_advance(LabSequencer *, uint64_t frame);
void lab_dispatch(LabSequencer *);
void lab_transport(LabSequencer *);
bool lab_start_entry(LabSequencer *, int entry);
bool lab_select_playback(LabSequencer *, int slot);
void lab_refresh_track(LabSequencer *, int track);
void lab_pattern_changed(LabSequencer *, int track);
int lab_playing_step(const LabSequencer *, int track);
void lab_stop(LabSequencer *);
void lab_arm(LabSequencer *, int track);
void lab_live(LabSequencer *, int track, LabSource, int pitch, int velocity);
void lab_pedal(LabSequencer *, int track, bool down);
void lab_all_notes(LabSequencer *, int track);
void lab_release_source(LabSequencer *, int track, LabSource);
bool lab_change_engine(LabSequencer *, int track, EngineId);
bool lab_change_patch(LabSequencer *, int track, int id);
bool lab_change_voices(LabSequencer *, int track, int voices);
void lab_panic_track(LabSequencer *, int track);
bool lab_delete_track(LabSequencer *, int track);
void lab_solo(LabSequencer *, int track);
void lab_level(LabSequencer *, int track, int level);
void lab_mute(LabSequencer *, int track);
void lab_tempo(LabSequencer *, int bpm);
void lab_swing(LabSequencer *);
int lab_insert(LabSequencer *, int track, LabNote);
void lab_remove(LabSequencer *, int track, int slot);
void lab_pitch(LabSequencer *, int track, int slot, int pitch);
#ifdef __cplusplus
}
#endif
#endif
