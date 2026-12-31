// SPDX-License-Identifier: MIT
#pragma once
#include "midi_route.h"
#include "../../platform/midi_monitor_log.h"
#include "track_transport.h"
#include "track_commands.h"
#include "patch_store.h"
#include "../wav_stream.h"
#include "../../instrument/instrument.h"
#include <array>
#include <atomic>
#include <bitset>
#include <cstddef>

namespace model {

enum class MetronomeMode { Off, Record, On, CountIn, Always };

struct TrackOverrides {
    uint64_t origin = UINT64_MAX;
    std::bitset<track_parameters_max> set;
    std::array<float, track_parameters_max> values{};
};

struct PerformanceState {
    LabProject settings;
    struct Track {
        std::string plugin;
        std::vector<PluginControl> controls;
        decltype(TrackPart::macros) macros;
        std::vector<CcRoute> fx_routes;
        PatternId launch = 0;
        bool chain = false;
        TrackTransport::LaunchState live;
        TrackOverrides overrides;
    };
    std::array<Track, LAB_TRACKS> parts{};
    std::array<decltype(TrackPart::fx_slots), LAB_TRACKS> effects;
    bool playing = false;
};

class PreparedFxRecall {
public:
    bool prepare(std::string& error);
private:
    friend class PolyphonicSession;
    struct Change {
        decltype(TrackPart::fx_slots) config;
        bool rebuild;
    };
    const TrackProject* project_ = nullptr;
    unsigned revision_ = 0;
    bool ready_ = false;
    std::array<std::optional<Change>, LAB_TRACKS> changed_;
    std::array<instrument::TrackFxRack, LAB_TRACKS> racks_;
};

struct GrooveMidiPacket {
    std::array<char, LAB_MIDI_PORT> port{};
    std::array<uint8_t, 3> bytes{};
    uint32_t frame = 0, track = 0;
    uint8_t size = 0;
};

class PolyphonicSession {
public:
    explicit PolyphonicSession(std::unique_ptr<instrument::Instrument>, platform::MidiMonitorLog* = nullptr);
    ~PolyphonicSession();
    class RetiredResources {
    public:
        RetiredResources();
        ~RetiredResources();
        RetiredResources(RetiredResources&&) noexcept;
        RetiredResources& operator=(RetiredResources&&) noexcept;
    private:
        friend class PolyphonicSession;
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
    void take_retired(RetiredResources& out);
    bool prepare();
    const instrument::Descriptor& descriptor(int track) const {
        return *instrument_descriptor(seq.project.tracks[track].engine);
    }
    bool playing() const { return tracks ? track_transport.playing() : seq.playing; }
    bool install(const LabProject&);
    bool install_tracks(const LabProject&, TrackProject, bool reuse = false, int required_plugin = -1,
        bool restore_state = false, std::string* plugin_error = nullptr);
    class PreparedTracks;
    using LoadProgress = std::function<void(const std::string& status, float progress)>;
    static std::unique_ptr<PreparedTracks> prepare_tracks(const LabProject&, TrackProject,
        LoadProgress progress = {}, const std::atomic<bool>* cancel = nullptr);
    bool install_tracks(const LabProject&, PreparedTracks&);
    int add_plugin(const std::string&, std::string&);
    bool replace_plugin(int, const std::string&, bool discard, std::string&, const std::string& preset_uri = {});
    bool reset_plugin_state(int, std::string&);
    bool capture_plugin_state(int, instrument::Lv2State&, std::string&);
    struct PatchCapture {
        PatchPreset preset;
        bool finish(std::string& error);
    private:
        friend class PolyphonicSession;
        std::shared_ptr<instrument::Lv2Instance> source;
    };
    class PatchStage {
    public:
        PatchStage();
        ~PatchStage();
        bool prepare(std::string& error);
    private:
        friend class PolyphonicSession;
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
    std::string patch_engine_id(int slot) const;
    std::optional<PatchCapture> capture_patch(TrackId owner, const std::string& engine, std::string& error) const;
    std::optional<Dx7Voice> export_dx7(TrackId owner, Dx7Base& base, std::string& name) const;
    bool recall_native_patch(TrackId owner, const PatchPreset&, std::string& error, bool replace = false);
    bool begin_patch_stage(TrackId owner, PatchPreset, const std::string& factory_uri, PatchStage&, std::string& error, bool replace = false) const;
    bool commit_patch_stage(PatchStage&, std::string& error);

    std::string sample_status(int t) const { return t == sample_status_slot_ ? sample_status_ : std::string{}; }
    bool sample_pending() const { return sample_slot_ >= 0; }
    void cache_plugin_states(const TrackProject&);
    struct SampleStage {
        SampleStage();
        ~SampleStage();
        SampleStage(SampleStage&&) noexcept;
        SampleStage& operator=(SampleStage&&) noexcept;
        bool prepare(std::string& error);
        enum class Poll { Pending, Ready, Failed };
        Poll poll();
    private:
        friend class PolyphonicSession;
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
    static bool read_sample_wav(const std::filesystem::path&, std::vector<uint8_t>& bytes, std::string& error);
    bool can_load_sample(int, std::string& error) const;
    bool begin_sample_stage(int, const std::filesystem::path&, std::vector<uint8_t> bytes, SampleStage&, std::string& error);
    void abort_sample_stage(int, const std::string& status);
    bool commit_sample_stage(SampleStage&, RetiredResources& retired);
    bool plugin_sample(int, const std::filesystem::path&, std::string&);
    const instrument::Lv2Parameter* plugin_parameter(int, int) const;
    std::string plugin_error(int track) const;
    unsigned plugin_overflows() const;
    bool is_plugin(int track) const { return tracks && track >= 0 && track < LAB_TRACKS && tracks->parts[track].engine.type == TrackType::Plugin; }
    bool is_audio(int track) const { return tracks && track >= 0 && track < LAB_TRACKS && tracks->parts[track].engine.type == TrackType::Audio; }
    int add_audio_track(const char* name);
    bool change_track_type_audio(int slot, bool discard);
    bool set_pattern_audio(TrackId owner, PatternId id, const PatternAudio& audio, std::string* error = nullptr);
    void prepare_audio_standby();
    uint64_t audio_underruns() const { return audio_streams_.underruns(); }
    void reset_audio_underruns() { audio_streams_.reset_underruns(); }
    std::string audio_stream_error(int slot) const { return audio_streams_.last_error(slot); }
    bool audio_stream_active(int slot) const { return audio_streams_.active(slot); }
    bool audio_stream_eof(int slot) const { return audio_streams_.eof(slot); }
    void wait_audio_primed(int slot, uint32_t min_frames = 256, int timeout_ms = 500) {
        audio_streams_.wait_primed(slot, min_frames, timeout_ms);
    }
    using FxChain = std::array<instrument::FxSlotConfig, instrument::kTrackFxSlots>;
    struct FxCapture {
        bool save(std::string& error, FxChain* copy = nullptr);
    private:
        friend class PolyphonicSession;
        const TrackProject* project = nullptr;
        TrackId owner = 0;
        int first = 0, end = 0;
        std::array<std::shared_ptr<instrument::Lv2Instance>, instrument::kTrackFxSlots> sources;
        std::array<instrument::Lv2State, instrument::kTrackFxSlots> states;
        bool saved = false;
    };
    struct FxReplacement {
        bool prepare(int slot, instrument::FxSlotConfig, std::string& error);
    private:
        friend class PolyphonicSession;
        int slot = -1;
        instrument::FxSlotConfig config;
        instrument::TrackFxRack rack;
    };
    // Take sources under the session lock, then save/prepare before publishing.
    std::optional<FxCapture> fx_capture(int track, int first, int end) const;
    bool replace_fx_slot(int track, FxReplacement&, std::string& error, FxCapture* = nullptr);
    bool set_fx_slot(int track, int slot, instrument::FxSlotConfig, std::string& error);
    bool bypass_fx_slot(int track, int slot, bool bypass, std::string* error = nullptr, FxCapture* = nullptr);
    bool move_fx_slot(int track, int from, int to, std::string* error = nullptr, FxCapture* = nullptr);
    bool reset_fx_slot(int track, int slot, std::string& error, FxCapture* = nullptr);
    bool fx_slot_available(int track, int slot) const;
    bool recall_fx(const LabProject& from, const std::array<FxChain, LAB_TRACKS>&, std::string& error);
    std::unique_ptr<PreparedFxRecall> prepare_fx_recall(const LabProject&,
        const std::array<FxChain, LAB_TRACKS>&, std::string& error) const;
    struct PerformanceCapture {
        std::shared_ptr<const PerformanceState> finish(std::string& error);
    private:
        friend class PolyphonicSession;
        std::shared_ptr<PerformanceState> state;
        std::array<std::optional<FxCapture>, LAB_TRACKS> effects;
    };
    PerformanceCapture performance_capture();
    std::shared_ptr<const PerformanceState> capture_performance(std::string& error);
    bool restore_performance(const PerformanceState&, std::string& error, PreparedFxRecall* prepared = nullptr);
    bool capture_fx_state(int track, FxChain&, std::string&);
    int fx_slot_parameter(int track, int slot, int param) const;
    int control_address(int track, int index) const;
    int control_index(int track, int address) const;
    bool set_macro_binding(int track, int macro, MacroBinding);
    int macro_control(int track, int macro) const;
    bool clear_macro(int track, int macro);
    bool reset_macros(int track);
    void adjust_macro(int track, int macro, int steps);
    unsigned control_count(int) const;
    unsigned bank(int) const;
    int control_cc(int, int) const;
    bool control_available(int, int, bool automate = false) const;
    bool control_active(int track, int index) const;
    float control_value(int, int) const;
    float control_base(int, int) const;
    float control_normal(int, int, float) const;
    bool control_overridden(int, int) const;
    float control_adjust(int, int, float value, int steps) const;
    float engine_control_adjust(int track, int index, float value, int direction, bool coarse) const;
    std::string control_name(int, int) const;
    std::string control_text(int, int, float) const;
    bool set_control(int, int, float, bool engine_gesture = false);
    void refresh_performance_controls(int track);
    bool pattern_control(int, PatternId, int step, int index, std::optional<float>);
    bool track_mode() const { return bool(tracks); }
    bool start_entry(int);
    bool start_track_at(int slot, PatternId, int step);
    void toggle_transport();
    bool song_ready() const;
    bool change_track_type(int slot, EngineId, bool discard, const std::string& uri = {}, int patch = -1,
        std::string* plugin_error = nullptr, const std::string& preset_uri = {});
    bool rename_track(TrackId, const std::string&);
    bool move_track(TrackId, int delta);
    bool set_voice_mode(TrackId, VoiceMode);
    bool set_track_transpose(TrackId, int transpose);
    std::unique_ptr<TrackProject> tracks;
    TrackTransport track_transport{this, track_output, track_automation, track_audio_launch};
    TrackHistory history;
    unsigned take_serial = 0;
    bool edit_track_pattern(TrackId, PatternId, PatternAction, std::string&,
                            PatternRange = {}, QuantizeOptions = {}, int length = 0,
                            TransposeOptions = {});
    bool capture_mode(TrackId, PatternId, bool quantized);

    int add_track(EngineId, const char*, int source = -1);
    bool delete_track(int slot);
    bool change_kit(int slot, EngineId);
    bool change_track_patch(int slot, int patch, bool discard);
    void keys_for_track(uint32_t id, int note, int velocity, int key_slot = -1, bool play_key = false);
    void release_keyboard_capture(TrackId, int pitch, int key_slot);
    bool arm_track_take(int slot, PatternId, unsigned count_in_ticks);
    void panic();
    bool render(int16_t*, size_t, unsigned channels = 1, int16_t* recording = nullptr);
    MetronomeMode metronome() const { return metronome_; }
    void set_metronome(MetronomeMode mode);
    void set_count_in(unsigned bars) { count_in_ticks_ = bars * LAB_BAR; }
    void set_dub(bool enabled) { dub_ = enabled; last_engine_write_.reset(); }
    void set_dub_length(unsigned ticks) { dub_length_ = ticks; }
    bool recording_control(int slot, int index) const;
    void midi(const uint8_t*, size_t, const char* source = "", uint64_t read_us = 0,
              std::optional<bool> dedicated = std::nullopt);
    void align_midi_output(uint32_t rendered);
    bool pop_midi_output(uint32_t presented, GrooveMidiPacket&);
    void reset_midi_output(const char* port);
    unsigned midi_output_overflows() const { return midi_output_overflows_; }
    bool change_output(int track, const char* port, int channel, bool monitor);
    bool change_output_cc(int track, int index, int delta);
    void change_program(int track, int program);
    bool send_program(int track);
    std::string drum_label(int track, int lane) const;
    int drum_input_note(int track, int lane) const;
    bool change_drum_input(int track, int lane, int pitch);
    int drum_output_note(int track, int lane) const;
    bool change_drum_output_note(int track, int lane, int pitch);
    bool change_drum_destination(int track, const char* port, int channel);
    const char* midi_destination(int track) const;
    bool change_sync(const char* port, int mode);
    void disconnect_midi();
    // An explicit dedicated flag distinguishes primary (false) from dedicated (true)
    // disconnects regardless of which primary is published later. Omitting it infers
    // role from the tracked stream (empty source always disconnects primary input).
    void disconnect_midi_source(const char* source, std::optional<bool> dedicated = std::nullopt);
    void enable_midi();
    int parameter_value(int track, int index) const;
    bool automated(int track, int index) const;
    bool set_parameter(int track, int index, int value);
    void reset_parameters(int track, int index);
    bool restore_native_base(const LabProject&, TrackId, const std::vector<int>&);
    bool restore_live_project(const LabProject&, TrackProject, std::string&, PreparedFxRecall*,
                              bool midi_import = false);
    bool reset_parameters(int track, const std::vector<int>& indices);
    const LabControlBank& control_bank(int track) const;
    void change_bank(int track, int delta);
    void encoder_frame(const uint8_t (&counters)[LAB_ENCODERS * 4],
                       std::array<int32_t, LAB_ENCODERS>& previous, bool seeded);
    void i2c_encoder_frame(const char* unit_id,
                           const std::array<int32_t, LAB_ENCODERS>& deltas,
                           std::array<bool, LAB_ENCODERS>& fine,
                           const std::array<bool, LAB_ENCODERS>& clicks,
                           std::array<std::array<uint8_t, 3>, LAB_ENCODERS>& led_colors,
                           int& last_dial_out, int& last_value_out);
    void i2c_cardkb_key(const char* unit_id, uint8_t key);
    struct UiControlEvent {
        std::array<char, control_target_max> path{};
        float value = 0.0f;
        int16_t delta = 0;
        bool has_value = false;
        bool is_relative = false;
        bool fine = false;
    };
    std::vector<UiControlEvent> drain_ui_control_events();
    struct ShiftMidiNote {
        uint8_t pitch = 0;
        uint8_t velocity = 0;
    };
    void set_shift_step_entry(TrackId track) { shift_step_track_ = track; }
    std::vector<ShiftMidiNote> drain_shift_midi_notes();
    bool dispatch_control_range(const char* path, float norm);
    bool dispatch_control_relative(const char* path, int delta, bool fine = false);
    bool dispatch_control_action(const char* path);
    float control_path_normal(const char* path) const;
    uint32_t add_control_binding(const char* target,
                                 ControlSourceKind source_kind = ControlSourceKind::Unassigned,
                                 const char* source = "", int channel = 0, int code = 0);
    bool remove_control_binding(uint32_t id);
    bool set_control_binding_shape(uint32_t id, float depth, float offset);
    bool set_control_binding_source(uint32_t id, ControlSourceKind source_kind,
                                    const char* source, int channel, int code);
    void learn_control_binding(uint32_t id);
    bool learning_control_binding(uint32_t id) const { return learn_control_binding_ != 0 && learn_control_binding_ == id; }
    uint32_t learning_control_binding_id() const { return learn_control_binding_; }
    void cancel_control_binding_learn();
    uint8_t i2c_unit_step(const char* unit_id) const;
    bool set_i2c_unit_step(const char* unit_id, uint8_t step);
    uint32_t i2c_dial_color(const char* unit_id, int dial) const;
    uint32_t i2c_dial_effective_color(const char* unit_id, int dial, bool has_internal, bool has_midi_out) const;
    bool set_i2c_dial_color(const char* unit_id, int dial, uint32_t color);
    void set_i2c_led_preview(const char* unit_id, int dial, uint32_t color);
    void clear_i2c_led_preview();
    void carry_i2c_dial_color(const char* old_unit, int old_dial, const char* new_unit, int new_dial);
    const std::string& last_i2c_unit() const { return last_i2c_unit_; }
    int last_i2c_dial() const { return last_i2c_dial_; }
    int i2c_dial_value(const char* unit_id, int dial) const;
    uint32_t add_i2c_midi_route(const char* unit_id, int dial, const char* port, int channel, int cc);
    bool remove_i2c_midi_route(uint32_t id);
    bool set_i2c_midi_route_shape(uint32_t id, float depth, float offset);
    bool set_i2c_midi_route_target(uint32_t id, const char* port, int channel, int cc);
    bool set_i2c_midi_route_source(uint32_t id, const char* unit_id, int dial);
    void learn_i2c_midi_route(uint32_t id);
    bool learning_i2c_midi_route(uint32_t id) const { return learn_i2c_midi_route_ != 0 && learn_i2c_midi_route_ == id; }
    uint32_t learning_i2c_midi_route_id() const { return learn_i2c_midi_route_; }
    void cancel_i2c_midi_learn();
    void set_default_midi_output(const char* port);
    const char* default_midi_output() const { return default_midi_out_.data(); }
    void select_encoder_track(int track) { encoder_track_ = seq.project.tracks[track].id; }
    struct LearnConflict {
        TrackId track = 0;
        int address = -1, cc = 0, channel = 0, others = 0;
        bool cross_track = false;
        std::array<char, LAB_MIDI_PORT> source{};
        CcRouteSource source_kind = CcRouteSource::MidiCc;
    };
    void set_learn_all_channels(bool all) { learn_all_channels_ = all; }
    bool learn_all_channels() const { return learn_all_channels_; }
    void set_primary_midi_source(const char* port);
    int route_channel(int track, const CcRoute&) const;
    bool control_route(int track, int index, CcRoute&) const;
    bool set_route_shape(int track, int index, float depth, float offset);
    bool set_route_shape_address(int track, int address, float depth, float offset);
    bool clear_cc_address(int track, int address);
    bool reassign_route_address(int track, int address, int cc, int channel, bool replace_others,
                                const char* source = nullptr, std::optional<CcRouteScope> scope = std::nullopt,
                                std::optional<CcRouteSource> source_kind = std::nullopt);
    bool set_route_scope_address(int track, int address, CcRouteScope scope);
    int route_collision_count(int track, int address, int cc, int channel, const char* source = "",
                              bool* cross_track = nullptr,
                              CcRouteSource source_kind = CcRouteSource::MidiCc) const;
    bool learn_conflict(LearnConflict&) const;
    bool resolve_learn_conflict(bool replace);
    void cancel_learn_conflict();
    void learn_cc(int track, int parameter, bool from_eng = false);
    void learn_cc_address(int track, int address, bool from_eng = false);
    bool learning_address(int track, int address) const;
    void leave_eng(TrackId owner);
    bool learning_cc(int track, int parameter) const;
    void clear_cc(int track, int parameter);
    void cancel_learn(int track);
    void set_write(bool enabled);
    void prepare_realtime(bool defer_retire = false);
    void resume_automation();
    bool writing() const { return write_automation_; }
    bool overridden(int track, int index) const;
    const char* parameter_status() const { return parameter_status_; }
    void change_channel(int track, int channel);
    void keys(int track, int note, int velocity);
    void release_keyboard();
    struct MeterSnapshot {
        std::array<float, LAB_TRACKS> track_peak{};
        float master_left = 0.0f;
        float master_right = 0.0f;
        uint32_t clip_count = 0;
        uint32_t render_serial = 0;
    };
    bool recent_attack(int track) const { return frame_ < activity_until_[track]; }
    float peak() const { return peak_; }
    unsigned clipped_frames() const { return clipped_frames_; }
    MeterSnapshot meters() const;
    void reset_clip_count();
    void reset_meters();
    unsigned overflows() const { return overflows_; }
    LabSequencer seq{};

private:
    std::array<instrument::TrackFxRack, LAB_TRACKS> fx_racks_;
    void mix_metronome();
    void restart_monitor_clock();
    MetronomeMode metronome_ = MetronomeMode::Off;
    bool dub_ = false;
    unsigned dub_length_ = LAB_STEP;
    std::optional<unsigned> count_in_ticks_;
    bool dubbing(int slot) const;
    void record_dub_note(int slot, int pitch, int velocity);
    struct DubNote { int slot; PatternId pattern; TrackNote note; };
    struct PlayDub {
        TrackId owner = 0;
        DubNote captured{};
        int swing = 50;
        double down_tick = 0;
        bool quantized = false;
    };
    void start_play_dub(int slot, int pitch, int velocity, int key_slot);
    void finish_play_dub(PlayDub&);
    void finish_play_dubs(TrackId owner = 0);
    std::array<PlayDub, musical_keys.size()> play_dubs_{};
    std::array<std::array<PlayDub, 128>, LAB_TRACKS> midi_pad_dubs_{};
    std::array<DubNote, 256> dub_notes_{};
    unsigned dub_note_count_ = 0;
    unsigned click_left_ = 0, click_period_ = 0;
    double monitor_beat_frame_ = 0, monitor_period_ = 0;
    uint64_t monitor_beat_ = 0;
    uint64_t transport_lead_in_ = 0;
    unsigned engine_control_count(int) const;
    bool audio_track(int) const;
    void apply_fx_parameters(int);
    bool fx_editable(int) const;
    size_t fx_asset_bytes(int track, int first, int end) const;
    bool capture_fx_state(int track, FxChain&, std::string&, int first, int end);
    bool remember_fx_state(int track, int first, int end, FxCapture*, std::string& error);
    bool publish_fx_recall(PreparedFxRecall&, std::string& error);
    bool reset_fx_parameter(int track, int address);
    const instrument::FxParamDescriptor* internal_fx_parameter(int track, int address) const;
    const instrument::Lv2Parameter* lv2_fx_parameter(int track, int address) const;
    static void amy_bus_fx(int track, float*, float*, uint16_t, void*);

    struct PluginSlot {
        std::shared_ptr<instrument::Lv2Instance> instance;
        std::vector<int> ports;
        std::string error;
    };
    bool build_track_replacement(LabProject&, TrackProject&, int slot, EngineId, bool discard,
                                 const std::string& uri, int patch, std::string* error) const;
    static PluginSlot prepare_plugin(TrackPart&, const std::string& preset_uri = {});
    static std::unique_ptr<PreparedTracks> prepare_tracks(const LabProject&, TrackProject,
        const PolyphonicSession* previous, int required_plugin, bool restore_state, std::string* plugin_error = nullptr,
        LoadProgress progress = {}, const std::atomic<bool>* cancel = nullptr, PluginSlot* ready = nullptr);
    bool install_plugin_patch(LabProject&, TrackProject, int slot, PluginSlot&, std::string& error);
    bool install_settings(const LabProject&);
    struct WritePoint { int slot; PatternId pattern; uint32_t tick; int index; float value; };
    struct EngineWrite { WritePoint point; uint64_t origin; };
    std::optional<EngineWrite> last_engine_write_;
    std::array<PluginSlot, LAB_TRACKS> plugins_;
    std::array<TrackOverrides, LAB_TRACKS> track_overrides_{};
    std::array<WritePoint, 256> track_writes_{};
    unsigned track_write_count_ = 0;
    bool cc_in_use(int slot, int index, int cc) const;
    bool track_override(int slot, int index) const;
    void publish_overdub();
    static void transport_output(void*, bool, int);
    static void track_automation(void*, int slot, int address, float value);
    static void track_audio_launch(void*, int slot, PatternId id, bool relaunch);
    void prepare_audio_transitions();
    AudioStreamPool audio_streams_;
    void midi_clock();
    bool midi_output(const char* port, uint32_t track, uint64_t frame,
                     uint8_t status, uint8_t a = 0, uint8_t b = 0);
    void external_event(LabSound, int track, int item, int velocity);
    void drum_midi_event(int track, int lane, int velocity);
    int midi_send_channel(int track) const;
    bool shares_midi_destination(int track, int other) const;
    bool other_midi_owner(int track, int pitch) const;
    void reset_external_parameters(int track);
    void refresh_midi_monitor(int track);
    static void midi_cc(void*, int channel, int cc, int value);
    uint32_t apply_midi_cc(int channel, int cc, int value, uint32_t excluded_tracks);
    bool apply_route_value(int track, const CcRoute& route, int value);
    bool apply_track_routes(int track, int channel, int cc, int value);
    void assign_learned_route(int track, int index, int cc, int channel);
    void assign_learned_i2c_route(int track, int index, const char* unit_id, int dial);
    bool commit_route(int track, int address, int cc, int channel, bool replace_others,
                      const char* source, CcRouteScope scope, bool promote_colliding,
                      CcRouteSource source_kind = CcRouteSource::MidiCc);
    size_t route_collisions(int track, int address, int cc, int channel, const char* source,
                            bool* cross_track = nullptr,
                            CcRouteSource source_kind = CcRouteSource::MidiCc) const;
    size_t remove_collisions(int track, int address, int cc, int channel, const char* source,
                             CcRouteSource source_kind = CcRouteSource::MidiCc);
    void promote_collisions_global(int track, int address, int cc, int channel, const char* source,
                                   CcRouteSource source_kind = CcRouteSource::MidiCc);
    LabControlBank& editable_bank(int track);
    void clear_live();
    static void track_output(void*, LabSound, int, int, int);
    void track_midi_byte(uint8_t, uint32_t excluded_tracks, bool pre_count, uint64_t read_us = 0);
    void track_disconnect();
    void release_engine_auditions(int slot);
    static void output(void*, LabSound, int, int, int);
    struct Event {
        enum Kind { Byte, Key, KeyCaptureRelease, MidiLost, MidiSource, KeyboardLost } kind;
        uint32_t track;
        int pitch, value;
        uint32_t excluded_tracks = 0;
        int key_slot = -1;
        bool pre_count = false;
        bool play_key = false;
        bool dedicated = false;
        std::array<char, LAB_MIDI_PORT> source{};
        uint64_t read_us = 0;
    };
    enum class MidiLostScope : int { Auto = 0, All = 1, Primary = 2, Dedicated = 3 };
    void queue(Event);
    void change_midi_source(const std::array<char, LAB_MIDI_PORT>& source, bool dedicated);
    void lose_midi(const Event&);
    void reset_active_midi_stream();
    void clear_parked_midi_streams();
    void consume();
    void parameters(int track, int step);
    bool prepare_kit(int instance, EngineId);
    void discard_inactive_kits();
    instrument::Instrument& active_drum(int track);
    std::array<std::unique_ptr<instrument::Instrument>, LAB_KIT_BANKS> drums_;
    std::array<std::array<int, DRUM_CONTROLS>, LAB_KIT_BANKS> applied_{};
    struct ParameterState {
        int step = -2, engine = 0, pattern = -1, level = -1, pan = 50;
        float left = 0, right = 0;
        unsigned revision = 0;
    };
    std::array<ParameterState, LAB_TRACKS> parameters_{};
    std::array<std::array<int, AMY_PARAMS>, LAB_TRACKS> synth_applied_{};
    std::array<std::array<int, DRUM_CONTROLS>, LAB_TRACKS> live_{};
    platform::MidiMonitorLog* midi_monitor_;
    bool sequence_dispatch_ = false;
    bool write_automation_ = false;
    uint64_t live_cycle_ = 0;
    int sample_slot_ = -1;
    bool sample_external_ = false;
    std::unique_ptr<SampleStage> sample_stage_;
    std::unique_ptr<RetiredResources::Impl> retired_;
    std::string sample_status_;
    int sample_status_slot_ = -1;
    int live_pattern_ = -1, learn_address_ = -1;
    bool learn_from_eng_ = false, learn_all_channels_ = false, learn_assigned_ = false;
    LearnConflict learn_conflict_;
    uint32_t encoder_track_ = 1, learn_track_ = 0, learn_i2c_midi_route_ = 0, learn_control_binding_ = 0;
    void enqueue_ui_control_event(const char* path, float value = 0.0f, bool has_value = false,
                                  int16_t delta = 0, bool is_relative = false, bool fine = false);
    std::array<UiControlEvent, 32> ui_control_events_{};
    uint8_t ui_control_read_ = 0, ui_control_write_ = 0;
    TrackId shift_step_track_ = 0;
    std::array<ShiftMidiNote, 16> shift_midi_notes_{};
    uint8_t shift_midi_read_ = 0, shift_midi_write_ = 0;
    struct I2cDialBank {
        std::string unit;
        std::array<float, LAB_ENCODERS> values{64, 64, 64, 64, 64, 64, 64, 64};
        std::array<bool, LAB_ENCODERS> initialized{};
    };
    struct I2cMidiDedup {
        uint32_t id = 0;
        int last_cc_value = -1;
    };
    std::vector<I2cDialBank> i2c_dials_;
    std::vector<I2cMidiDedup> i2c_midi_dedup_;
    struct I2cLedPreview {
        bool active = false;
        std::string unit;
        int dial = -1;
        uint32_t color = kI2cLedAuto;
    } i2c_led_preview_;
    std::string last_i2c_unit_;
    int last_i2c_dial_ = -1;
    std::array<char, LAB_MIDI_PORT> default_midi_out_{};
    const char* parameter_status_ = "";
    std::array<int, LAB_KIT_BANKS> tempo_{};
    std::array<uint64_t, LAB_TRACKS> activity_until_{};
    uint64_t tail_end_ = 0;
    float peak_ = 0;
    unsigned clipped_frames_ = 0;
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    std::array<float, LAB_TRACKS> track_peak_{};
    float master_left_peak_ = 0.0f, master_right_peak_ = 0.0f;
    MasterLimiter master_limiter_{};
    std::array<std::atomic<uint32_t>, LAB_TRACKS> meter_track_peak_{};
    std::atomic<uint32_t> meter_master_left_{0};
    std::atomic<uint32_t> meter_master_right_{0};
    std::atomic<uint32_t> meter_clip_count_{0};
    std::atomic<uint32_t> meter_render_serial_{0};
    std::array<uint32_t, LAB_KIT_BANKS> drum_mutes_{};
    float synth_left_[PHRASE_BLOCK]{}, synth_right_[PHRASE_BLOCK]{}, drum_[PHRASE_BLOCK]{}, plugin_right_[PHRASE_BLOCK]{};

    std::unique_ptr<instrument::Instrument> engine_;
    // Parser state belongs to the input that produced it. The active stream's
    // fields live in the members below; other sources are parked in midi_streams_.
    MidiBytesParser parser_{};
    uint32_t midi_excluded_tracks_ = 0;
    bool midi_explicit_status_ = false, midi_pre_count_ = false;
    bool midi_input_dedicated_ = false, staged_midi_dedicated_ = false;
    bool midi_stream_active_ = false, staged_midi_valid_ = false;
    struct MidiStream {
        std::array<char, LAB_MIDI_PORT> port{};
        MidiBytesParser parser{};
        uint32_t excluded = 0;
        bool explicit_status = false, pre_count = false, dedicated = false, used = false;
    };
    std::array<MidiStream, 12> midi_streams_{};
    int midi_stream_ = 0;
    std::array<Event, 512> events_{};
    unsigned read_ = 0, write_ = 0, midi_written_ = 0, overflows_ = 0;
    bool recover_ = false;
    uint64_t frame_ = 0, next_clock_ = 0;
    uint32_t midi_frame_base_ = 0;
    std::array<char, LAB_MIDI_PORT> midi_input_port_{}, staged_midi_port_{}, primary_midi_port_{};
    std::array<GrooveMidiPacket, 2048> midi_output_queue_{};
    unsigned midi_output_read_ = 0, midi_output_write_ = 0, midi_output_overflows_ = 0;
    std::array<std::bitset<128>, LAB_TRACKS> output_notes_{};
    // MIDI releases use the original kit pitch on input and original wire pitch on output.
    std::array<std::array<uint8_t, 128>, LAB_TRACKS> drum_input_held_{};
    std::array<std::array<uint8_t, DRUM_LANES>, LAB_TRACKS> drum_output_held_{};
    std::array<int, LAB_TRACKS> sent_program_{};
    std::array<std::array<int, LAB_MIDI_CCS>, LAB_TRACKS> sent_cc_{};
    int16_t block_[2 * PHRASE_BLOCK]{};
    int16_t recording_block_[2 * PHRASE_BLOCK]{};
    size_t position_ = PHRASE_BLOCK;
};class PolyphonicSession::PreparedTracks {
    friend class PolyphonicSession;
    std::unique_ptr<TrackProject> project;
    std::array<PluginSlot, LAB_TRACKS> plugins;
    std::array<instrument::TrackFxRack, LAB_TRACKS> racks;
    std::bitset<LAB_TRACKS> retained_plugins, retained_racks;
};


}
