// SPDX-License-Identifier: MIT
#pragma once
#include "dx7_patch.h"
#include "../../instrument/pcm.h"
#include "project.h"
#include "control_registry.h"
#include "master_limiter.h"
#include "musical_keys.h"
#include "track_screen.h"
#include "../wav_stream.h"
#include "../../instrument/track_fx.h"
#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstring>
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
enum class CcRouteSource : uint8_t { MidiCc = 0, I2cEncoder = 1 };
inline bool valid_i2c_unit_id(const char* s) {
    if (!s) return false;
    for (size_t i = 0; i < LAB_MIDI_PORT; ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (!c) return true;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '@' || c == '_' || c == '-' || c == '.' || c == ':'))
            return false;
    }
    return false;
}
struct CcRoute {
    uint16_t address = 0;  // Engine control index, or track_fx_parameter() for an FX parameter.
    uint8_t cc = 0;        // MIDI CC 0-119 (except 64) for MidiCc; dial 0-7 for I2cEncoder.
    uint8_t channel = 0;   // MidiCc: 0 follows track receive ch, else 1-16. I2cEncoder: 0.
    CcRouteScope scope = CcRouteScope::Track; // Track (single-track 1..N) or Global (multi-track 1..N).
    CcRouteSource source_kind = CcRouteSource::MidiCc;
    float depth = 1.0f;    // [-2, 2]
    float offset = 0.0f;   // [-1, 1]
    std::array<char, LAB_MIDI_PORT> source{}; // MidiCc: port ID or "". I2cEncoder: unit ID ("dir@41", "p0@41") or "".
    bool operator==(const CcRoute& rhs) const {
        return address == rhs.address && cc == rhs.cc && channel == rhs.channel &&
               scope == rhs.scope && source_kind == rhs.source_kind &&
               depth == rhs.depth && offset == rhs.offset &&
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
    if (r.scope > CcRouteScope::Global || r.source_kind > CcRouteSource::I2cEncoder ||
        !std::isfinite(r.depth) || !std::isfinite(r.offset) ||
        r.depth < -cc_depth_limit || r.depth > cc_depth_limit ||
        r.offset < -cc_offset_limit || r.offset > cc_offset_limit)
        return false;
    if (r.source_kind == CcRouteSource::I2cEncoder)
        return r.cc < 8 && r.channel == 0 && valid_i2c_unit_id(r.source.data());
    return r.cc < 120 && r.cc != 64 && r.channel <= 16 && lab_port_valid(r.source.data());
}
constexpr int i2c_midi_routes_max = 64;
constexpr int i2c_unit_prefs_max = 16;
struct I2cMidiRoute {
    uint32_t id = 0;
    std::array<char, LAB_MIDI_PORT> unit{}; // "dir@41", "p0@41".."p5@41", or "" (any 8ENC)
    uint8_t dial = 0;      // 0..7 (D1..D8)
    uint8_t cc = 74;       // Outgoing MIDI CC 0..119
    uint8_t channel = 1;   // Outgoing MIDI channel 1..16
    float depth = 1.0f;    // [-2, 2]
    float offset = 0.0f;   // [-1, 1]
    std::array<char, LAB_MIDI_PORT> port{}; // Empty = SETUP default MIDI OUT; otherwise ALSA port
    bool operator==(const I2cMidiRoute& rhs) const {
        return id == rhs.id && unit == rhs.unit && dial == rhs.dial && cc == rhs.cc &&
               channel == rhs.channel && depth == rhs.depth && offset == rhs.offset && port == rhs.port;
    }
    float amount(int value) const {
        const double norm = double(offset) + double(depth) * (double(value) / 127.0);
        return float(norm < 0.0 ? 0.0 : norm > 1.0 ? 1.0 : norm);
    }
    int midi_value(int value) const {
        return int(std::lround(amount(value) * 127.0f));
    }
};
inline bool valid_i2c_midi_route(const I2cMidiRoute& r) {
    return r.id != 0 && valid_i2c_unit_id(r.unit.data()) && r.dial < 8 &&
           r.cc < 120 && r.channel >= 1 && r.channel <= 16 &&
           std::isfinite(r.depth) && std::isfinite(r.offset) &&
           r.depth >= -cc_depth_limit && r.depth <= cc_depth_limit &&
           r.offset >= -cc_offset_limit && r.offset <= cc_offset_limit &&
           lab_port_valid(r.port.data());
}
struct I2cMidiRouteList {
    std::array<I2cMidiRoute, i2c_midi_routes_max> items{};
    uint8_t count = 0;
    const I2cMidiRoute* begin() const { return items.data(); }
    const I2cMidiRoute* end() const { return items.data() + count; }
    I2cMidiRoute* begin() { return items.data(); }
    I2cMidiRoute* end() { return items.data() + count; }
    const I2cMidiRoute* find(uint32_t id) const {
        for (const auto& r : *this) if (r.id == id) return &r;
        return nullptr;
    }
    I2cMidiRoute* find(uint32_t id) { return const_cast<I2cMidiRoute*>(std::as_const(*this).find(id)); }
    bool add(const I2cMidiRoute& route) {
        if (count >= items.size()) return false;
        items[count++] = route;
        return true;
    }
    bool remove(uint32_t id) {
        const auto kept = std::remove_if(begin(), end(), [&](const I2cMidiRoute& r) { return r.id == id; });
        const size_t removed = end() - kept;
        count -= uint8_t(removed);
        std::fill(end(), end() + removed, I2cMidiRoute{});
        return removed != 0;
    }
    bool operator==(const I2cMidiRouteList& rhs) const {
        return count == rhs.count && std::equal(begin(), end(), rhs.begin());
    }
    bool operator!=(const I2cMidiRouteList& rhs) const { return !(*this == rhs); }
};
constexpr int control_bindings_max = 128;
constexpr size_t control_target_max = 48;
struct ControlBinding {
    uint32_t id = 0;
    ControlSourceKind source_kind = ControlSourceKind::Unassigned;
    std::array<char, LAB_MIDI_PORT> source{}; // MIDI port ID, I2C unit ID ("dir@41", "p0@5f"), or "" (any)
    uint8_t channel = 0;   // MidiCc/MidiNote: 0=any or 1..16; I2C/Unassigned: 0
    uint8_t code = 0;      // MidiCc: 0..119; I2cDial/I2cButton: 0..7; I2cCardKb: 1..255; MidiNote: 0..127
    float depth = 1.0f;    // Range only [-2, 2]
    float offset = 0.0f;   // Range only [-1, 1]
    std::array<char, control_target_max> target{}; // Canonical dotted ControlRegistry path
    bool operator==(const ControlBinding& rhs) const {
        return id == rhs.id && source_kind == rhs.source_kind && source == rhs.source &&
               channel == rhs.channel && code == rhs.code &&
               depth == rhs.depth && offset == rhs.offset && target == rhs.target;
    }
    float amount(int value) const {
        const double norm = double(offset) + double(depth) * (double(value) / 127.0);
        return float(norm < 0.0 ? 0.0 : norm > 1.0 ? 1.0 : norm);
    }
    bool plain() const { return depth == 1.0f && offset == 0.0f; }
};
inline bool valid_control_binding(const ControlBinding& b) {
    if (b.id == 0 || b.source_kind > ControlSourceKind::Unassigned ||
        b.source.back() != '\0' || b.target.back() != '\0' ||
        !std::isfinite(b.depth) || !std::isfinite(b.offset) ||
        b.depth < -cc_depth_limit || b.depth > cc_depth_limit ||
        b.offset < -cc_offset_limit || b.offset > cc_offset_limit)
        return false;
    const auto parsed = parse_control_path(b.target.data());
    if (!parsed || !control_source_matches_kind(b.source_kind, parsed.kind)) return false;
    switch (b.source_kind) {
        case ControlSourceKind::MidiCc:
            return b.code < 120 && b.code != 64 && b.channel <= 16 && lab_port_valid(b.source.data());
        case ControlSourceKind::I2cDial:
        case ControlSourceKind::I2cButton:
            return b.code < 8 && b.channel == 0 && valid_i2c_unit_id(b.source.data());
        case ControlSourceKind::I2cCardKb:
            return b.code >= 1 && b.channel == 0 && valid_i2c_unit_id(b.source.data());
        case ControlSourceKind::MidiNote:
            return b.code < 128 && b.channel <= 16 && lab_port_valid(b.source.data());
        case ControlSourceKind::Unassigned:
            return b.channel == 0 && b.code == 0 && b.source[0] == '\0';
    }
    return false;
}
struct ControlBindingList {
    std::array<ControlBinding, control_bindings_max> items{};
    uint16_t count = 0;
    const ControlBinding* begin() const { return items.data(); }
    const ControlBinding* end() const { return items.data() + count; }
    ControlBinding* begin() { return items.data(); }
    ControlBinding* end() { return items.data() + count; }
    const ControlBinding* find(uint32_t id) const {
        for (const auto& b : *this) if (b.id == id) return &b;
        return nullptr;
    }
    ControlBinding* find(uint32_t id) { return const_cast<ControlBinding*>(std::as_const(*this).find(id)); }
    bool add(const ControlBinding& binding) {
        if (count >= items.size()) return false;
        items[count++] = binding;
        return true;
    }
    bool remove(uint32_t id) {
        const auto kept = std::remove_if(begin(), end(), [&](const ControlBinding& b) { return b.id == id; });
        const size_t removed = end() - kept;
        count -= uint16_t(removed);
        std::fill(end(), end() + removed, ControlBinding{});
        return removed != 0;
    }
    bool operator==(const ControlBindingList& rhs) const {
        return count == rhs.count && std::equal(begin(), end(), rhs.begin());
    }
    bool operator!=(const ControlBindingList& rhs) const { return !(*this == rhs); }
};
constexpr uint32_t kI2cLedAuto = 0u;
constexpr uint32_t kI2cLedCustomFlag = 0x01000000u;
inline constexpr uint32_t pack_i2c_led_rgb(uint8_t r, uint8_t g, uint8_t b) {
    return kI2cLedCustomFlag | (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b);
}
inline constexpr bool i2c_led_is_custom(uint32_t c) { return (c & kI2cLedCustomFlag) != 0u; }
inline constexpr uint8_t i2c_led_r(uint32_t c) { return uint8_t((c >> 16) & 0xFFu); }
inline constexpr uint8_t i2c_led_g(uint32_t c) { return uint8_t((c >> 8) & 0xFFu); }
inline constexpr uint8_t i2c_led_b(uint32_t c) { return uint8_t(c & 0xFFu); }
inline constexpr bool valid_i2c_led_color(uint32_t c) {
    return c == kI2cLedAuto || ((c & ~0x01FFFFFFu) == 0u && (c & kI2cLedCustomFlag) != 0u);
}
struct I2cLedPreset {
    const char* name;
    uint32_t color;
};
inline constexpr std::array<I2cLedPreset, 10> kI2cLedPresets{{
    {"Auto",   kI2cLedAuto},
    {"Red",    pack_i2c_led_rgb(255,  32,  32)},
    {"Orange", pack_i2c_led_rgb(255, 112,  16)},
    {"Yellow", pack_i2c_led_rgb(255, 224,  24)},
    {"Green",  pack_i2c_led_rgb( 32, 232,  64)},
    {"Cyan",   pack_i2c_led_rgb( 24, 224, 240)},
    {"Blue",   pack_i2c_led_rgb( 48, 128, 255)},
    {"Purple", pack_i2c_led_rgb(176,  64, 255)},
    {"Pink",   pack_i2c_led_rgb(255,  64, 176)},
    {"White",  pack_i2c_led_rgb(240, 244, 255)},
}};
struct I2cUnitPref {
    std::array<char, LAB_MIDI_PORT> unit{};
    uint8_t step = 2; // 1 = Fine, 2 = Std, 4 = Fast
    std::array<uint32_t, LAB_ENCODERS> dial_colors{}; // 0 = Auto, else 0x01RRGGBB
    bool operator==(const I2cUnitPref& rhs) const {
        return unit == rhs.unit && step == rhs.step && dial_colors == rhs.dial_colors;
    }
};
inline bool valid_i2c_unit_pref(const I2cUnitPref& p) {
    if (!valid_i2c_unit_id(p.unit.data()) || (p.step != 1 && p.step != 2 && p.step != 4)) return false;
    for (uint32_t c : p.dial_colors) if (!valid_i2c_led_color(c)) return false;
    return true;
}
struct I2cUnitPrefList {
    std::array<I2cUnitPref, i2c_unit_prefs_max> items{};
    uint8_t count = 0;
    const I2cUnitPref* begin() const { return items.data(); }
    const I2cUnitPref* end() const { return items.data() + count; }
    I2cUnitPref* begin() { return items.data(); }
    I2cUnitPref* end() { return items.data() + count; }
    const I2cUnitPref* find(const char* unit) const {
        const char* key = unit ? unit : "";
        for (const auto& p : *this) if (std::strcmp(p.unit.data(), key) == 0) return &p;
        return nullptr;
    }
    I2cUnitPref* find(const char* unit) { return const_cast<I2cUnitPref*>(std::as_const(*this).find(unit)); }
    bool set(const char* unit, uint8_t step) {
        const char* key = unit ? unit : "";
        if (!valid_i2c_unit_id(key) || (step != 1 && step != 2 && step != 4)) return false;
        if (auto* existing = find(key)) { existing->step = step; return true; }
        if (count >= items.size()) return false;
        I2cUnitPref p{};
        if (key[0]) std::strncpy(p.unit.data(), key, p.unit.size() - 1);
        p.step = step;
        items[count++] = p;
        return true;
    }
    bool set_color(const char* unit, int dial, uint32_t color) {
        const char* key = unit ? unit : "";
        if (dial < 0 || dial >= LAB_ENCODERS || !valid_i2c_unit_id(key) || !valid_i2c_led_color(color)) return false;
        if (auto* existing = find(key)) { existing->dial_colors[dial] = color; return true; }
        if (color == kI2cLedAuto) return true;
        if (count >= items.size()) return false;
        I2cUnitPref p{};
        if (key[0]) std::strncpy(p.unit.data(), key, p.unit.size() - 1);
        p.step = 2;
        p.dial_colors[dial] = color;
        items[count++] = p;
        return true;
    }
    bool operator==(const I2cUnitPrefList& rhs) const {
        return count == rhs.count && std::equal(begin(), end(), rhs.begin());
    }
    bool operator!=(const I2cUnitPrefList& rhs) const { return !(*this == rhs); }
};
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
    uint32_t next_i2c_midi_route = 1;
    I2cMidiRouteList i2c_midi_routes;
    I2cUnitPrefList i2c_unit_prefs;
    uint32_t next_control_binding = 1;
    ControlBindingList control_bindings;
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
