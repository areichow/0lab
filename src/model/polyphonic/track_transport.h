// SPDX-License-Identifier: MIT
#pragma once
#include "musical_keys.h"
#include "track_project.h"
#include "sequencer.h"
#include <bitset>
#include <utility>

namespace model {
class TrackTransport {
public:
    enum Source { Sequence, Keyboard, Midi };
    struct Cursor {
        PatternId active = 0, queued = 0;
        uint64_t origin = 0;
        std::optional<uint64_t> launch_at;
        LaunchQuantize launch_quantize = LaunchQuantize::Bar;
        size_t event = 0;
        int chain = -1, repeat = 0, step = -1;
        int swing = 50;
        uint64_t swing_pair = UINT64_MAX;
        std::array<float, track_parameters_max> automation{};
        std::bitset<track_parameters_max> has_automation;
        bool automation_dirty = true;
        const TrackPattern* pattern = nullptr;
    };
    using Send = void (*)(void*, LabSound, int, int, int);
    using Automation = void (*)(void*, int, int, float);
    using AudioLaunch = void (*)(void*, int, PatternId, bool);
    TrackTransport(void* context, Send send, Automation automation = nullptr, AudioLaunch audio_launch = nullptr)
        : context_(context), send_(send), automation_(automation), audio_launch_(audio_launch) {}
    bool start(const TrackProject&, const LabProject&, int section,
               unsigned dub_count = 0, std::optional<unsigned> take_count = {});
    bool start_at(const TrackProject&, const LabProject&, int slot, PatternId, int step);
    bool advance(TrackProject&, const LabProject&, double ticks);
    void stop(const TrackProject&, bool cancel_take = true);
    void panic(const TrackProject&);
    void silence(const TrackProject&, int slot);
    bool queue(const TrackProject&, int slot, PatternId, std::optional<LaunchQuantize> = {});
    struct LaunchState {
        PatternId active = 0, queued = 0;
        std::optional<uint64_t> launch_at;
        int chain = -1, repeat = 0;
        LaunchQuantize quantize = LaunchQuantize::Bar;
    };
    LaunchState launch_state(int slot) const;
    void restore_launch(const TrackProject&, int slot, LaunchState);
    void rebind(const TrackProject& previous, const TrackProject&, const LabProject&,
                const std::bitset<LAB_TRACKS>& refresh_gates);
    void live(const TrackProject&, int slot, Source, int pitch, int velocity, bool monitor = true,
              bool mirror_drums = true, int key_slot = -1, bool pre_count = false, bool play_key = false);
    void release_keyboard_capture(const TrackProject&, int slot, int pitch, int key_slot);
    void record_cc(int slot, int cc, int value);
    bool record_point(int slot, int parameter, float value, std::optional<uint32_t> tick = {});
    bool recording_points(int slot) const { return take_slot_ == slot && !take_armed_ && playing_; }
    struct CaptureSnap { uint32_t tick = 0; bool wrapped = false; };
    uint32_t capture_tick(int slot) const;
    CaptureSnap capture_snap(const TrackProject&, int slot) const;
    void suppress_zero_attack(int slot, PatternId pattern, int pitch, uint64_t next_origin);
    uint32_t recording_tick(int slot) const { return recording_points(slot) ? take_tick(false) : capture_tick(slot); }
    void refresh(const TrackProject&, const LabProject&, int slot, bool notes = true);
    void pedal(const TrackProject&, int slot, bool down);
    void release(const TrackProject&, Source);
    void release_track_source(const TrackProject& p, int t, Source source) { clear(p, t, source); }
    bool arm(const TrackProject&, int slot, PatternId, unsigned count_in_ticks = 0);
    bool commit_take(TrackProject&);
    void cancel_take();
    bool taking() const { return take_slot_ >= 0; }
    bool owns_take(int slot) const { return take_slot_ == slot || (pending_take() && finished_slot_ == slot); }
    bool preroll() const { return preroll_end_.has_value(); }
    std::optional<uint64_t> count_end() const;
    bool counting_in() const { return count_end().has_value(); }
    bool count_click(uint64_t tick) const;
    int count_beats() const;
    const std::vector<TrackNote>* captured_notes(int slot, PatternId id) const {
        return id == take_pattern_ && ((take_slot_ == slot && !take_armed_) || (pending_take() && slot == finished_slot_))
            ? &take_ : nullptr;
    }
    bool protects(PatternId id) const { return id == take_pattern_ && (taking() || pending_take()); }
    bool pending_take() const { return take_ready_; }
    bool take_published() { return std::exchange(published_take_, false); }
    bool playing() const { return playing_; }
    int keyboard_sounding_pitch(int slot, int key_slot) const {
        const auto& key = keyboard_[key_slot];
        const int mono = gates_[slot].mono;
        return key.track == slot && key.sounding >= 0 && (mono == -1 || mono == key.sounding) ? key.sounding : -1;
    }
    bool keyboard_sounding(int slot, int key_slot) const {
        return keyboard_sounding_pitch(slot, key_slot) >= 0;
    }
    StartPatternInfo resolve_start_pattern(const TrackProject&, int slot, int start_section = 0) const;
    int section() const { return preroll() ? -1 : section_; }
    uint64_t section_start() const { return section_origin_; }
    double position() const { return now_; }
    const Cursor& cursor(int slot) const { return cursors_[slot]; }
    Cursor& cursor(int slot) { return cursors_[slot]; }

private:
    struct Hold { uint64_t order = 0; uint16_t count = 0; uint8_t velocity = 0; };
    struct SeqHold { uint8_t raw = 0; int8_t sounding = -1; bool tie_out = false; uint16_t note_index = 0; };
    struct Gates {
        struct Strike {
            int owner = -1;
            uint64_t end = 0;
            bool tie_out = false;
        };
        std::array<Strike, PCM_PADS> strikes{};
        std::array<std::array<Hold, 128>, 3> held{};
        std::array<uint8_t, 128> midi_sounding{}; // sounding pitch + 1, or 0 when not sounding/skipped
        std::array<uint8_t, 128> key_sounding{};  // sounding pitch + 1 for unslotted keyboard calls
        std::array<SeqHold, track_sequence_holds_max> seq_holds{};
        uint16_t seq_hold_count = 0;
        std::bitset<128> sustained, midi_down, sounding;
        std::bitset<128> sequence_up, carried;
        bool pedal = false, sequence_pedal = false;
        int mono = -1;
    };
    void drum_hit(const TrackProject&, int, Source, int, int, bool);
    void set(const TrackProject&, int, Source, int, int, bool);
    void reconcile(const TrackProject&, int, int);
    void clear(const TrackProject&, int, Source);
    void enter(const TrackProject&, int, PatternId, uint64_t origin, bool relaunch = true);
    void assign(const TrackProject&, bool first);
    void until(TrackProject&, const LabProject&, double ticks, bool inclusive);
    void track_until(TrackProject&, const LabProject&, int, double, bool);
    void capture(const TrackProject&, int, Source, int, int, int key_slot = -1, bool pre_count = false);
    void finish_take();
    void publish_take(TrackPattern&);
    TrackPattern replacement_;
    bool staged_take_ = false, published_take_ = false;
    std::array<Cursor, LAB_TRACKS> cursors_{};
    std::array<Gates, LAB_TRACKS> gates_{};
    struct KeyboardGate {
        int track = -1, pitch = -1, sounding = -1, take_note = -1, velocity = 0;
        uint64_t order = 0;
        bool play_key = false;
        double take_down = 0;
    };
    std::array<KeyboardGate, musical_keys.size()> keyboard_{};
    void* context_;
    Send send_;
    Automation automation_;
    AudioLaunch audio_launch_ = nullptr;
    uint64_t play_pass_ = 0;
    bool triggers(const TrackEvent&, int slot, uint64_t origin) const;
    uint64_t order_ = 0, section_origin_ = 0;
    double now_ = 0;
    int section_ = -1, section_repeat_ = 0;
    bool playing_ = false;
    std::optional<uint64_t> preroll_end_;
    bool take_preroll_ = false;
    int take_slot_ = -1, finished_slot_ = -1;
    PatternId take_pattern_ = 0;
    bool take_armed_ = false, take_ready_ = false, take_full_ = false;
    bool take_count_in_ = false;
    uint64_t take_origin_ = 0, take_not_before_ = 0, take_count_start_ = 0;
    uint32_t take_length_ = 0;
    int take_swing_ = 50;
    int take_effective_swing_ = 50;
    bool take_quantized_ = false;
    bool take_straight_time_ = false;
    InputQuantize take_input_quantize_ = InputQuantize::Off;
    bool take_changed_ = false;
    uint32_t take_tick(bool endpoint) const;
    CaptureSnap take_snap(bool endpoint) const;
    bool consume_suppress_zero(int slot, PatternId pattern, int pitch, uint64_t origin);
    std::vector<TrackNote> take_;
    std::vector<double> take_down_;
    std::vector<uint8_t> take_can_cross_;
    std::vector<TrackPoint> take_points_;
    struct ZeroSuppress { int slot = -1; PatternId pattern = 0; uint8_t pitch = 0; uint64_t origin = 0; };
    std::array<ZeroSuppress, 32> suppress_zero_{};
    unsigned suppress_zero_count_ = 0;
    struct WrappedHold {
        int slot = -1;
        PatternId pattern = 0;
        Source source = Keyboard;
        int pitch = -1;
        int key_slot = -1;
        size_t note_index = 0;
        int swing = 50;
        uint32_t length = 0;
        double down_tick = 0;
    };
    std::array<WrappedHold, 32> wrapped_holds_{};
    unsigned wrapped_hold_count_ = 0;
    struct WrappedUpdate { int slot = -1; PatternId pattern = 0; size_t note_index = 0; uint32_t duration = 0; };
    std::array<WrappedUpdate, 32> wrapped_updates_{};
    unsigned wrapped_update_count_ = 0;
    struct CaptureGate { int first = -1, last = -1; };
    std::array<std::array<CaptureGate, 128>, 2> take_held_{};
    std::array<int, track_notes_max> take_next_{};
    std::array<uint16_t, 128> pre_take_midi_{};
};
}
