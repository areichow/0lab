// SPDX-License-Identifier: MIT
#pragma once
#include "project.h"
#include "master_limiter.h"
#include "musical_keys.h"
#include "track_screen.h"
#include "../../instrument/track_fx.h"
#include <array>
#include <deque>
#include <optional>
#include <string>
#include <vector>

namespace model {
using TrackId = uint32_t;
using PatternId = uint32_t;
constexpr int track_steps_max = 1024;
constexpr int track_patterns_max = 32;
constexpr int track_chain_max = 64;
constexpr int track_notes_max = 8192;
constexpr int track_engine_parameters_max = 1024;
constexpr int track_cc_base = track_engine_parameters_max;
constexpr int track_cc_end = track_cc_base + 120;
// Preserve the v8 MIDI CC range. FX automation has a fixed address per slot.
constexpr int track_fx_base = track_cc_end;
constexpr int track_parameters_max = track_fx_base + instrument::kTrackFxSlots * instrument::kFxMaxParams;
constexpr bool track_cc_parameter(int index) { return index >= track_cc_base && index < track_cc_end; }
constexpr int track_fx_parameter(int slot, int param) { return track_fx_base + slot * instrument::kFxMaxParams + param; }
constexpr int track_points_max = 4096;
constexpr int track_content_max = 262144;
constexpr int track_transpose_min = -48;
constexpr int track_transpose_max = 48;

constexpr int transposed_pitch(int pitch, int transpose) {
    const int shifted = pitch + transpose;
    return shifted >= 0 && shifted <= 127 ? shifted : -1;
}

enum class TrackType { Synth, Drums, Midi, Plugin };
enum class VoiceMode { Poly, Mono };
enum class SeqViewMode { Poly, Mono, Drum };
enum class PropTarget { Gate, Velocity, Pitch, Micro, Length, Repeats, Value, Pan, Level, Octave, Slide, Accent, Transpose };
enum class LaunchQuantize { Imm, Beat, Bar };
enum class InputQuantize : uint8_t { Off, Eighth, Sixteenth, SixteenthTriplet, ThirtySecond };
enum class TrackInputQuantize : uint8_t { Inherit, Off, Eighth, Sixteenth, SixteenthTriplet, ThirtySecond };

constexpr uint32_t input_quantize_min_gate = LAB_STEP / 8;

constexpr uint32_t input_quantize_grid(InputQuantize q) {
    switch (q) {
    case InputQuantize::Off: return 0;
    case InputQuantize::Eighth: return PHRASE_BEAT / 2;
    case InputQuantize::Sixteenth: return PHRASE_BEAT / 4;
    case InputQuantize::SixteenthTriplet: return PHRASE_BEAT / 6;
    case InputQuantize::ThirtySecond: return PHRASE_BEAT / 8;
    }
    return 0;
}

constexpr const char* input_quantize_label(InputQuantize q) {
    switch (q) {
    case InputQuantize::Off: return "OFF";
    case InputQuantize::Eighth: return "1/8";
    case InputQuantize::Sixteenth: return "1/16";
    case InputQuantize::SixteenthTriplet: return "1/16T";
    case InputQuantize::ThirtySecond: return "1/32";
    }
    return "OFF";
}

constexpr const char* track_input_quantize_label(TrackInputQuantize q) {
    switch (q) {
    case TrackInputQuantize::Inherit: return "INH";
    case TrackInputQuantize::Off: return "OFF";
    case TrackInputQuantize::Eighth: return "1/8";
    case TrackInputQuantize::Sixteenth: return "1/16";
    case TrackInputQuantize::SixteenthTriplet: return "1/16T";
    case TrackInputQuantize::ThirtySecond: return "1/32";
    }
    return "INH";
}

constexpr const char* input_quantize_tag(InputQuantize q) {
    switch (q) {
    case InputQuantize::Off: return " FREE";
    case InputQuantize::Eighth: return " Q1/8";
    case InputQuantize::Sixteenth: return " Q1/16";
    case InputQuantize::SixteenthTriplet: return " Q1/16T";
    case InputQuantize::ThirtySecond: return " Q1/32";
    }
    return " FREE";
}
struct EngineAssignment {
    TrackType type = TrackType::Synth;
    std::string plugin_uri;
};
struct EngineCapabilities {
    bool native_mono = false;
    bool legato = false;
};
struct TrackNote {
    uint32_t start, duration;
    uint8_t pitch, velocity;
    bool operator==(const TrackNote& n) const {
        return start == n.start && duration == n.duration && pitch == n.pitch && velocity == n.velocity;
    }
};
struct TrackPoint {
    uint32_t tick;
    uint16_t parameter;
    float value;
    bool operator==(const TrackPoint& p) const {
        return tick == p.tick && parameter == p.parameter && value == p.value;
    }
};
struct TrackEvent {
    enum Kind : uint8_t { Point, Release, Attack };
    uint32_t tick;
    Kind kind;
    uint16_t item;
    float value;
};
struct TrackPattern {
    PatternId id = 0;
    std::string name;
    int steps = 16;
    bool quantized = false;
    bool straight_time = false;
    std::vector<TrackNote> notes;
    std::vector<TrackPoint> points;
    std::vector<TrackEvent> events; // Derived on edit/load, never serialized.
    uint32_t duration() const { return unsigned(steps) * LAB_STEP; }
    void prepare();
    bool resize(int length, bool trim);
    bool toggle(int step, int pitch, int velocity, int duration);
    bool point(int step, int parameter, std::optional<float> value);
    bool point_at(uint32_t tick, int parameter, std::optional<float> value);
    bool edit_point(uint32_t tick, int parameter, std::optional<float> value);
    bool paste_bar(int bar, const std::vector<TrackNote>&);
    void rotate(int steps);
};
struct ChainEntry { PatternId pattern = 0; int repeats = 1; };
struct PluginControl {
    std::string symbol;
    std::optional<float> base;
    int cc = 0; // MIDI CC + 1, zero when unassigned.
};
struct MacroBinding {
    enum class Source : uint8_t { Auto, Engine, FxSlot, Unmapped };
    Source source = Source::Auto;
    uint8_t slot = 0;
    uint16_t param = 0;
    bool operator==(const MacroBinding& rhs) const {
        return source == rhs.source && slot == rhs.slot && param == rhs.param;
    }
};

inline bool valid_macro(const MacroBinding& macro) {
    using Source = MacroBinding::Source;
    return macro.source <= Source::Unmapped && macro.slot < instrument::kTrackFxSlots &&
        macro.param < (macro.source == Source::FxSlot ? instrument::kFxMaxParams : track_engine_parameters_max);
}
bool valid_lv2_state(const instrument::Lv2State&, size_t& asset_total);
bool valid_fx_slot(const instrument::FxSlotConfig&, size_t& asset_total);

struct DrumMidiRoute {
    std::array<char, LAB_MIDI_PORT> port{};
    uint8_t channel = 1;
    // Zero uses the kit note. Otherwise MIDI output pitch + 1 by kit lane.
    std::array<uint8_t, DRUM_LANES> notes{};
};

struct TrackPart {
    TrackId owner = 0;
    EngineAssignment engine;
    std::vector<PluginControl> plugin_controls;
    instrument::Lv2State plugin_state;
    unsigned plugin_bank = 0;
    VoiceMode voice = VoiceMode::Poly;
    int8_t transpose = 0;
    TrackInputQuantize input_quantize = TrackInputQuantize::Inherit;
    PatternId selected = 0, launch = 0;
    bool use_chain = false, quantized = false;
    // Zero uses the kit note. Otherwise MIDI input pitch + 1 by kit lane.
    std::array<uint8_t, DRUM_LANES> drum_input{};
    DrumMidiRoute drum_route;
    // Playback cursors keep pointers while the editor appends patterns.
    std::deque<TrackPattern> patterns;
    std::array<instrument::FxSlotConfig, instrument::kTrackFxSlots> fx_slots{};
    // MIDI CC + 1, addressed by slot and parameter. Zero is unassigned.
    std::array<std::array<uint8_t, instrument::kFxMaxParams>, instrument::kTrackFxSlots> fx_cc{};
    std::array<MacroBinding, LAB_ENCODERS> macros{};
    std::vector<ChainEntry> chain;
    TrackPattern* find(PatternId);
    const TrackPattern* find(PatternId) const;
};
enum class SectionMode { Stop, Pattern, Chain, Continue };
struct SectionAssignment { TrackId track; SectionMode mode; PatternId pattern = 0; };
struct SongSection {
    std::string name;
    int steps = 64, repeats = 1;
    std::vector<SectionAssignment> assignments;
};

struct TrackProject {
    PatternId next_pattern = 1;
    bool song = false, loop = false;
    KeyboardSettings keyboard;
    int master_level = 0;
    InputQuantize input_quantize = InputQuantize::Off;
    std::array<TrackPart, LAB_TRACKS> parts;
    std::vector<SongSection> sections;
    TrackPart* find(TrackId);
    const TrackPart* find(TrackId) const;
    void add(int slot, const LabTrack&);
    void erase(int slot);
    PatternId create(TrackId, std::string name, int steps, PatternId source = 0);
    bool remove(TrackId, PatternId);
    bool rename(TrackId, PatternId, std::string);
    bool move(TrackId, PatternId, int delta);
    bool assign(TrackId, EngineAssignment, bool discard_incompatible);
    bool chain_entry(TrackId, size_t index, ChainEntry);
    bool section_assignment(size_t section, SectionAssignment);
    size_t content_room() const;
    bool valid(const LabProject&) const;
    void prepare();
};

inline InputQuantize effective_input_quantize(const TrackProject& p, int slot) {
    if (slot >= 0 && slot < LAB_TRACKS) {
        const auto track_q = p.parts[slot].input_quantize;
        if (track_q != TrackInputQuantize::Inherit)
            return static_cast<InputQuantize>(uint8_t(track_q) - 1);
    }
    return p.input_quantize;
}
struct PatternRange {
    uint32_t first = 0, end = 0;
    bool notes = true, automation = true;
    uint8_t low_pitch = 0, high_pitch = 127;
    bool contains(const TrackNote& note) const {
        return contains(note.start) && note.pitch >= low_pitch && note.pitch <= high_pitch;
    }
    bool contains(uint32_t tick) const { return tick >= first && tick < end; }
};
struct PatternCounts { size_t notes = 0, automation = 0; };
enum class PatternAction { Clear, Double, Halve, Trim, Quantize, Transpose };
enum class QuantizeSwing { Straight, Track, Explicit };
struct QuantizeOptions {
    uint32_t grid = LAB_STEP;
    int strength = 100;
    QuantizeSwing mode = QuantizeSwing::Track;
    int swing = 60;
    bool ends = false;
};
constexpr int pattern_transpose_min = -36;
constexpr int pattern_transpose_max = 36;
struct TransposeOptions {
    int semitones = 0;
    bool drop_out_of_range = false;
};
struct TransposeSummary {
    size_t total = 0;
    size_t out_of_range = 0;
};
PatternCounts pattern_counts(const TrackPattern&, PatternRange);
TransposeSummary pattern_transpose_summary(const TrackPattern&, int semitones);
const char* edit_pattern(TrackPattern&, PatternAction, size_t room, int track_swing,
                         PatternRange = {}, QuantizeOptions = {}, int length = 0,
                         TransposeOptions = {});
struct StartPatternInfo {
    enum class Source : uint8_t { None, Pattern, Chain, SongPattern, SongChain, Take };
    PatternId start_pattern = 0;
    PatternId active_pattern = 0;
    PatternId queued_pattern = 0;
    Source source = Source::None;
    bool chained = false;
    bool song_stopped = false;
};

size_t pattern_skipped_transpose_count(const TrackPart&, const TrackPattern&);
size_t track_skipped_transpose_count(const TrackPart&);
StartPatternInfo resolve_start_pattern(const TrackProject&, int slot, int start_section = 0);
bool section_continue_silent(const TrackProject&, size_t section_index, TrackId);

TrackType track_type(const LabTrack&);
bool track_name_valid(const std::string&);
TrackProject track_project_blank(const LabProject&);
TrackProject track_project_example(LabProject&, bool dense = false, bool sparse_long = false);
}
