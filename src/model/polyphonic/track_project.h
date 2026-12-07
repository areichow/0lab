// SPDX-License-Identifier: MIT
#pragma once
#include "project.h"
#include "../../instrument/lv2_host.h"
#include <array>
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
constexpr int track_parameters_max = 1024;
constexpr int track_points_max = 4096;
constexpr int track_content_max = 262144;

enum class TrackType { Synth, Drums, Midi, Plugin };
enum class VoiceMode { Poly, Mono };
enum class TrackPage { Sequencer, Automation, Patterns, Chain, Instrument, Routing, Plugin, Controls, Mixer, Song, Files };
struct EngineAssignment {
    TrackType type = TrackType::Synth;
    std::string plugin_uri;
};
struct EngineCapabilities {
    bool native_mono = false;
    bool legato = false;
};
struct TrackNote { uint32_t start, duration; uint8_t pitch, velocity; };
struct TrackPoint { uint16_t step, parameter; float value; };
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
    std::vector<TrackNote> notes;
    std::vector<TrackPoint> points;
    std::vector<TrackEvent> events; // Derived on edit/load, never serialized.
    uint32_t duration() const { return unsigned(steps) * LAB_STEP; }
    void prepare();
    bool resize(int length, bool trim);
    bool toggle(int step, int pitch, int velocity, int duration);
    bool point(int step, int parameter, std::optional<float> value);
    bool paste_bar(int bar, const std::vector<TrackNote>&);
    void rotate(int steps);
};
struct ChainEntry { PatternId pattern = 0; int repeats = 1; };
struct PluginControl {
    std::string symbol;
    std::optional<float> base;
    int cc = 0; // MIDI CC + 1, zero when unassigned.
};
struct TrackPart {
    TrackId owner = 0;
    EngineAssignment engine;
    std::vector<PluginControl> plugin_controls;
    instrument::Lv2State plugin_state;
    unsigned plugin_bank = 0;
    VoiceMode voice = VoiceMode::Poly;
    PatternId selected = 0, launch = 0;
    bool use_chain = false;
    // Zero uses the kit note. Otherwise MIDI input pitch + 1 by kit lane.
    std::array<uint8_t, DRUM_LANES> drum_input{};
    std::vector<TrackPattern> patterns;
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
TrackType track_type(const LabTrack&);
std::vector<TrackPage> track_pages(const TrackPart&);
bool track_name_valid(const std::string&);
TrackProject track_project_blank(const LabProject&);
TrackProject track_project_example(LabProject&, bool dense = false, bool sparse_long = false);
}
