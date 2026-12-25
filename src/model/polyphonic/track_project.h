// SPDX-License-Identifier: MIT
#pragma once
#include "dx7_patch.h"
#include "../../instrument/pcm.h"
#include "project.h"
#include "master_limiter.h"
#include "musical_keys.h"
#include "track_screen.h"
#include "../wav_stream.h"
#include "../../instrument/track_fx.h"
#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <deque>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace model {
using TrackId = uint32_t;
using PatternId = uint32_t;
constexpr int track_steps_max = 4096;
constexpr int track_patterns_max = 32;
constexpr int track_chain_max = 64;
constexpr int track_notes_max = 8192;
constexpr int track_sequence_holds_max = 128;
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

enum class TrackType { Synth, Drums, Midi, Plugin, Audio };
enum class VoiceMode { Poly, Mono };
enum class SeqViewMode { Poly, Mono, Drum };
enum class PropTarget { Gate, Velocity, Pitch, Micro, Length, Repeats, Value, Pan, Level, Octave, Slide, Accent, Transpose, Probability };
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
enum NoteTie : uint8_t { TieIn = 1, TieOut = 2 };
struct TrackNote {
    uint32_t start, duration;
    uint8_t pitch, velocity;
    uint8_t ties = 0, probability = 100;
    bool operator==(const TrackNote& n) const {
        return start == n.start && duration == n.duration && pitch == n.pitch && velocity == n.velocity && ties == n.ties && probability == n.probability;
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
    uint8_t ties;
    uint16_t item;
    float value;
    uint8_t probability = 100;
    uint16_t note_index = 0;
    uint32_t duration = 0; // Prepared attack length, including merged import ties.
    TrackEvent() = default;
    TrackEvent(uint32_t event_tick, Kind event_kind, uint16_t event_item, float event_value, uint8_t note_ties = 0,
               uint8_t chance = 100, uint16_t index = 0)
        : tick(event_tick), kind(event_kind), ties(note_ties), item(event_item), value(event_value),
          probability(chance), note_index(index) {}
};
struct PatternAudio {
    std::string path;
    uint64_t start_frame = 0;
    uint64_t end_frame = 0;
    uint64_t loop_start = 0;
    uint64_t loop_end = 0;
    bool loop = false;
    float source_bpm = 0.0f; // 0 = unset; otherwise 20..300 BPM
    AudioStretchMode stretch_mode = AudioStretchMode::Free;
    bool empty() const {
        return path.empty() && !start_frame && !end_frame && !loop_start && !loop_end && !loop &&
               source_bpm == 0.0f && stretch_mode == AudioStretchMode::Free;
    }
    bool operator==(const PatternAudio& rhs) const {
        return path == rhs.path && start_frame == rhs.start_frame && end_frame == rhs.end_frame &&
               loop_start == rhs.loop_start && loop_end == rhs.loop_end && loop == rhs.loop &&
               source_bpm == rhs.source_bpm && stretch_mode == rhs.stretch_mode;
    }
    bool operator!=(const PatternAudio& rhs) const { return !(*this == rhs); }
};
inline bool valid_pattern_audio(const PatternAudio& a) {
    if (a.path.size() > 4096 || a.path.find_first_of("\r\n") != std::string::npos) return false;
    if (!std::isfinite(a.source_bpm) || (a.source_bpm != 0.0f && (a.source_bpm < 20.0f || a.source_bpm > 300.0f)))
        return false;
    if (uint8_t(a.stretch_mode) > uint8_t(AudioStretchMode::Wsola)) return false;
    if (a.path.empty()) return a.empty();
    if (a.end_frame < a.start_frame) return false;
    if (a.end_frame > 0) {
        if (a.start_frame >= a.end_frame) return false;
        if (a.loop_start < a.start_frame || a.loop_end > a.end_frame || a.loop_start > a.loop_end)
            return false;
        if (a.loop && a.loop_start >= a.loop_end) return false;
    } else if (a.start_frame || a.loop_start || a.loop_end || a.loop) {
        return false;
    }
    return true;
}
struct TrackPattern {
    PatternId id = 0;
    std::string name;
    int steps = 16;
    bool quantized = false;
    bool straight_time = false;
    PatternId continued_from = 0, continues_to = 0;
    PatternAudio audio;
    std::bitset<128> tie_starts; // Derived from notes on their exact boundaries.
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
    int cc = 0; // Legacy v6-v15 binding (MIDI CC + 1); migrated into cc_routes on load.
};
// MIDI Learn routing (WP 5.12). One route binds one control to one MIDI CC; any number of
// controls may share a CC (per-track 1..N macros or global multi-track 1..N macros). The fixed
// capacity keeps learn assignment in the MIDI path free of allocation.
constexpr int cc_routes_max = 64;
constexpr float cc_depth_limit = 2.0f;
constexpr float cc_offset_limit = 1.0f;
enum class CcRouteScope : uint8_t { Track = 0, Global = 1 };
struct CcRoute {
    uint16_t address = 0;  // Engine control index, or track_fx_parameter() for an FX parameter.
    uint8_t cc = 0;        // MIDI CC 0-119 except the reserved CC64.
    uint8_t channel = 0;   // Zero follows the track receive channel. Otherwise 1-16.
    CcRouteScope scope = CcRouteScope::Track; // Track (single-track 1..N) or Global (multi-track 1..N).
    float depth = 1.0f;    // [-2, 2]
    float offset = 0.0f;   // [-1, 1]
    std::array<char, LAB_MIDI_PORT> source{}; // Empty matches any MIDI input port; otherwise specific port ID.
    bool operator==(const CcRoute& rhs) const {
        return address == rhs.address && cc == rhs.cc && channel == rhs.channel &&
               scope == rhs.scope && depth == rhs.depth && offset == rhs.offset &&
               source == rhs.source;
    }
    // target_norm = clamp(offset + depth * (cc / 127), 0, 1)
    float amount(int value) const {
        const double norm = double(offset) + double(depth) * (double(value) / 127.0);
        return float(norm < 0.0 ? 0.0 : norm > 1.0 ? 1.0 : norm);
    }
    bool plain() const { return depth == 1.0f && offset == 0.0f; }
};
inline bool valid_cc_route(const CcRoute& r) {
    return r.cc < 120 && r.cc != 64 && r.channel <= 16 && r.scope <= CcRouteScope::Global &&
           std::isfinite(r.depth) && std::isfinite(r.offset) &&
           r.depth >= -cc_depth_limit && r.depth <= cc_depth_limit &&
           r.offset >= -cc_offset_limit && r.offset <= cc_offset_limit &&
           lab_port_valid(r.source.data());
}
struct CcRouteList {
    std::array<CcRoute, cc_routes_max> items{};
    uint8_t count = 0;
    const CcRoute* begin() const { return items.data(); }
    const CcRoute* end() const { return items.data() + count; }
    CcRoute* begin() { return items.data(); }
    CcRoute* end() { return items.data() + count; }
    const CcRoute* find(int address) const {
        for (const auto& r : *this) if (r.address == address) return &r;
        return nullptr;
    }
    CcRoute* find(int address) { return const_cast<CcRoute*>(std::as_const(*this).find(address)); }
    // Replaces the route for the address or appends one. False when the list is full.
    bool set(const CcRoute& route) {
        if (auto* existing = find(route.address)) { *existing = route; return true; }
        if (count >= items.size()) return false;
        items[count++] = route;
        return true;
    }
    template <typename Pred>
    size_t remove_if(Pred pred) {
        const auto kept = std::remove_if(begin(), end(), pred);
        const size_t removed = end() - kept;
        count -= uint8_t(removed);
        std::fill(end(), end() + removed, CcRoute{});
        return removed;
    }
    bool remove(int address) { return remove_if([&](const CcRoute& r) { return r.address == address; }) != 0; }
    bool operator==(const CcRouteList& rhs) const {
        return count == rhs.count && std::equal(begin(), end(), rhs.begin());
    }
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
    instrument::PcmState pcm;
    bool pcm_active = false; // Derived from the native engine for transport.
    std::vector<PluginControl> plugin_controls;
    instrument::Lv2State plugin_state;
    std::optional<Dx7Voice> dx7_voice;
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
    // Legacy v6-v15 FX bindings (MIDI CC + 1). Consumed by track_cc_migrate() on load and always
    // zero in a valid project; live bindings are in cc_routes.
    std::array<std::array<uint8_t, instrument::kFxMaxParams>, instrument::kTrackFxSlots> fx_cc{};
    CcRouteList cc_routes;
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
// Moves legacy v6-v15 single-CC bindings (engine bank, LV2 control and FX) into lossless
// depth 1 / offset 0 routes. Idempotent.
void track_cc_migrate(LabProject&, TrackProject&);

TrackType track_type(const LabTrack&);
bool track_name_valid(const std::string&);
TrackProject track_project_blank(const LabProject&);
TrackProject track_project_example(LabProject&, bool dense = false, bool sparse_long = false);
}
