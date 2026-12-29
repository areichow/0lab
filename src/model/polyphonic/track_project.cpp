// SPDX-License-Identifier: MIT
#include "track_project.h"
#include <algorithm>
#include <cmath>
#include <bitset>
#include <set>
#include <utility>

namespace model {
bool track_name_valid(const std::string& name) {
    return !name.empty() && name.size() <= 12 && name.find('\0') == name.npos && lab_pattern_name(name.c_str());
}

void TrackPattern::prepare() {
    events.clear();
    tie_starts.reset();
    events.reserve(notes.size() * 2 + points.size());
    uint16_t note_index = 0;
    const auto append_note = [&](const TrackNote& n) {
        const bool tie_in = continued_from && n.start == 0 && (n.ties & TieIn);
        const auto end = std::min<uint64_t>(duration(), uint64_t(n.start) + n.duration);
        if (tie_in) tie_starts.set(n.pitch);
        const bool tie_out = continues_to && uint64_t(n.start) + n.duration == duration() && (n.ties & TieOut);
        const auto ties = uint8_t((tie_in ? TieIn : 0) | (tie_out ? TieOut : 0));
        events.push_back({n.start, TrackEvent::Attack, n.pitch, float(n.velocity), ties, n.probability, note_index});
        events.back().duration = n.duration;
        if (end < duration()) events.push_back({uint32_t(end), TrackEvent::Release, n.pitch, 0, 0, n.probability, note_index});
        ++note_index;
    };
    if (!continued_from && !continues_to) {
        for (const auto& note : notes) append_note(note);
    } else {
        // A split carries one sounding gate per pitch. Group overlapping tied
        // segments for playback while keeping all the original editable notes.
        auto ordered = notes;
        std::stable_sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) {
            return a.pitch == b.pitch ? a.start < b.start : a.pitch < b.pitch;
        });
        for (size_t first = 0; first < ordered.size();) {
            auto gate = ordered[first];
            size_t next = first + 1;
            while (next < ordered.size() && ordered[next].pitch == gate.pitch &&
                   ordered[next].start < uint64_t(gate.start) + gate.duration) {
                const auto& note = ordered[next++];
                const auto end = std::max(uint64_t(gate.start) + gate.duration, uint64_t(note.start) + note.duration);
                gate.duration = uint32_t(end - gate.start);
                if (note.start == 0) gate.ties |= note.ties & TieIn;
                if (uint64_t(note.start) + note.duration == duration()) gate.ties |= note.ties & TieOut;
            }
            const bool linked_start = continued_from && gate.start == 0 && (gate.ties & TieIn);
            const bool linked_end = continues_to && uint64_t(gate.start) + gate.duration == duration() &&
                (gate.ties & TieOut);
            if (linked_start || linked_end) append_note(gate);
            else for (size_t i = first; i < next; ++i) append_note(ordered[i]);
            first = next;
        }
    }
    for (const auto& p : points)
        events.push_back({p.tick, TrackEvent::Point, p.parameter, p.value});
    std::stable_sort(events.begin(), events.end(), [](auto a, auto b) {
        if (a.tick != b.tick) return a.tick < b.tick;
        if (a.kind != b.kind) return a.kind < b.kind;
        return a.kind != TrackEvent::Point && a.item < b.item;
    });
}

bool TrackPattern::resize(int length, bool trim) {
    if (length < 1 || length > track_steps_max) return false;
    const auto end = unsigned(length) * LAB_STEP;
    const auto outside = [end](const TrackNote& n) { return n.start >= end || uint64_t(n.start) + n.duration > end; };
    if (!trim && (std::any_of(notes.begin(), notes.end(), outside) ||
                  std::any_of(points.begin(), points.end(), [end](auto p) { return p.tick >= end; }))) return false;
    notes.erase(std::remove_if(notes.begin(), notes.end(), [end](auto n) { return n.start >= end; }), notes.end());
    for (auto& n : notes) n.duration = std::min(n.duration, end - n.start);
    points.erase(std::remove_if(points.begin(), points.end(), [end](auto p) { return p.tick >= end; }), points.end());
    steps = length;
    prepare();
    return true;
}

bool TrackPattern::toggle(int step, int pitch, int velocity, int ticks) {
    if (step < 0 || step >= steps || pitch < 0 || pitch > 127 || velocity < 1 || velocity > 127 || ticks < 1) return false;
    const auto start = unsigned(step) * LAB_STEP;
    const auto existing = std::find_if(notes.begin(), notes.end(), [&](auto n) {
        return n.start / LAB_STEP == unsigned(step) && n.pitch == pitch;
    });
    if (existing != notes.end()) notes.erase(existing);
    else {
        if (notes.size() == track_notes_max) return false;
        notes.push_back({start, std::min(unsigned(ticks), duration() - start), uint8_t(pitch), uint8_t(velocity)});
    }
    prepare();
    return true;
}

bool TrackPattern::point(int step, int parameter, std::optional<float> value) {
    return step >= 0 && step < steps && point_at(unsigned(step) * LAB_STEP, parameter, value);
}

bool TrackPattern::point_at(uint32_t tick, int parameter, std::optional<float> value) {
    if (!edit_point(tick, parameter, value)) return false;
    prepare();
    return true;
}

bool TrackPattern::edit_point(uint32_t tick, int parameter, std::optional<float> value) {
    if (tick >= duration() || parameter < 0 || parameter >= track_parameters_max || (value && !std::isfinite(*value))) return false;
    const auto back = std::find_if(points.rbegin(), points.rend(), [&](auto p) {
        return p.tick == tick && p.parameter == parameter;
    });
    const auto existing = back == points.rend() ? points.end() : std::prev(back.base());
    if (existing != points.end()) {
        if (!value) points.erase(existing);
        else existing->value = *value;
    } else {
        if (!value || points.size() == track_points_max) return false;
        points.push_back({tick, uint16_t(parameter), *value});
    }
    return true;
}

bool TrackPattern::paste_bar(int bar, const std::vector<TrackNote>& clip) {
    if (bar < 0 || bar >= (steps + 15) / 16) return false;
    const unsigned first = bar * LAB_BAR, end = std::min(duration(), first + LAB_BAR);
    auto next = notes;
    next.erase(std::remove_if(next.begin(), next.end(), [&](auto n) { return n.start >= first && n.start < end; }), next.end());
    for (auto n : clip) {
        if (n.start >= end - first) continue;
        n.start += first;
        n.duration = std::min(n.duration, duration() - n.start);
        next.push_back(n);
    }
    if (next.size() > track_notes_max) return false;
    notes.swap(next);
    prepare();
    return true;
}

void TrackPattern::rotate(int delta) {
    const unsigned shift = ((delta % steps + steps) % steps) * LAB_STEP;
    for (auto& n : notes) {
        n.start = (n.start + shift) % duration();
    }
    for (auto& p : points) p.tick = (p.tick + shift) % duration();
    prepare();
}

PatternCounts pattern_counts(const TrackPattern& pattern, PatternRange range) {
    if (!range.end) range.end = pattern.duration();
    return {
        range.notes ? size_t(std::count_if(pattern.notes.begin(), pattern.notes.end(),
            [&](auto n) { return range.contains(n); })) : 0,
        range.automation ? size_t(std::count_if(pattern.points.begin(), pattern.points.end(),
            [&](auto p) { return range.contains(p.tick); })) : 0
    };
}

TransposeSummary pattern_transpose_summary(const TrackPattern& pattern, int semitones) {
    TransposeSummary summary{pattern.notes.size(), 0};
    if (semitones == 0) return summary;
    for (const auto& note : pattern.notes) {
        const int shifted = int(note.pitch) + semitones;
        if (shifted < 0 || shifted > 127) ++summary.out_of_range;
    }
    return summary;
}

const char* edit_pattern(TrackPattern& pattern, PatternAction action, size_t room, int track_swing,
                         PatternRange range, QuantizeOptions options, int length,
                         TransposeOptions transpose) {
    const uint32_t end = pattern.duration();
    switch (action) {
    case PatternAction::Clear:
        if (!range.end) range.end = end;
        if (range.first >= range.end || range.end > end) return "Invalid clear range";
        if (range.notes) pattern.notes.erase(std::remove_if(pattern.notes.begin(), pattern.notes.end(),
            [&](auto note) { return range.contains(note); }), pattern.notes.end());
        if (range.automation) pattern.points.erase(std::remove_if(pattern.points.begin(), pattern.points.end(),
            [&](auto point) { return range.contains(point.tick); }), pattern.points.end());
        break;
    case PatternAction::Double: {
        const auto notes = pattern.notes.size(), points = pattern.points.size();
        if (pattern.steps > track_steps_max / 2) return "Double exceeds pattern limit";
        if (notes > track_notes_max / 2 || points > track_points_max / 2 || notes + points > room)
            return "Double exceeds event capacity";
        pattern.notes.reserve(notes * 2);
        pattern.points.reserve(points * 2);
        for (size_t i = 0; i < notes; ++i) {
            auto note = pattern.notes[i];
            note.duration = std::min(note.duration, end - note.start);
            pattern.notes[i] = note;
            note.start += end;
            pattern.notes.push_back(note);
        }
        for (size_t i = 0; i < points; ++i) {
            auto point = pattern.points[i];
            point.tick += end;
            pattern.points.push_back(point);
        }
        pattern.steps *= 2;
        break;
    }
    case PatternAction::Halve: pattern.resize((pattern.steps + 1) / 2, true); return nullptr;
    case PatternAction::Trim: return pattern.resize(length, true) ? nullptr : "Invalid pattern length";
    case PatternAction::Quantize: {
        if (!options.grid || options.grid > PHRASE_BEAT || options.strength < 0 || options.strength > 100 ||
            options.swing < 50 || options.swing > 75) return "Invalid quantize settings";
        if (!options.strength) return nullptr;
        const int previous = pattern.straight_time ? 50 : track_swing;
        const bool partial = range.first || (range.end && range.end < end) ||
                             range.low_pitch || range.high_pitch < 127 || !range.notes || !range.automation;
        const bool bake = !partial && options.mode != QuantizeSwing::Track;
        const int target_swing = options.mode == QuantizeSwing::Explicit ? options.swing :
                                 options.mode == QuantizeSwing::Straight ? 50 : track_swing;
        const int output_swing = partial ? previous : bake ? 50 : track_swing;
        const double last = phrase_warp(end, output_swing);
        const double strength = options.strength / 100.0;
        const auto move = [&](double audible, bool endpoint) {
            const uint32_t limit = end - (endpoint ? 0 : 1);
            // Find the final legal grid point in both the target and output clocks.
            auto last_grid = std::min(limit, uint32_t(phrase_unwarp(last, target_swing))) / options.grid;
            if (!endpoint && phrase_warp(last_grid * options.grid, target_swing) >= last) --last_grid;
            const auto before = std::min(last_grid, uint32_t(phrase_unwarp(audible, target_swing) / options.grid));
            double target = phrase_warp(before * options.grid, target_swing);
            if (before < last_grid) {
                const auto candidate = phrase_warp((before + 1) * options.grid, target_swing);
                if (std::abs(candidate - audible) < std::abs(target - audible)) target = candidate;
            }
            if (endpoint && std::abs(last - audible) < std::abs(target - audible)) target = last;
            return audible + (target - audible) * strength;
        };
        const auto store = [&](double audible, uint32_t limit) {
            return uint32_t(std::clamp(std::llround(phrase_unwarp(std::clamp(audible, 0.0, last), output_swing)),
                0LL, static_cast<long long>(limit)));
        };
        if (!range.end) range.end = end;
        for (auto& note : pattern.notes) {
            if (!range.notes || !range.contains(note)) continue;
            const auto first = phrase_warp(note.start, previous);
            const auto stop = phrase_warp(std::min(end, note.start + note.duration), previous);
            const auto start = move(first, false);
            note.start = store(start, end - 1);
            const uint32_t finish = store(options.ends ? move(stop, true) : start + stop - first, end);
            note.duration = std::max(note.start + 1, finish) - note.start;
        }
        for (auto& point : pattern.points)
            if (range.automation && range.contains(point.tick))
                point.tick = store(move(phrase_warp(point.tick, previous), false), end - 1);
        if (!partial) pattern.straight_time = bake;
        break;
    }
    case PatternAction::Transpose: {
        if (transpose.semitones < pattern_transpose_min || transpose.semitones > pattern_transpose_max)
            return "Invalid transpose range";
        if (transpose.semitones == 0) return nullptr;
        if (transpose.drop_out_of_range) {
            pattern.notes.erase(std::remove_if(pattern.notes.begin(), pattern.notes.end(), [&](const TrackNote& note) {
                const int shifted = int(note.pitch) + transpose.semitones;
                return shifted < 0 || shifted > 127;
            }), pattern.notes.end());
            for (auto& note : pattern.notes)
                note.pitch = static_cast<uint8_t>(int(note.pitch) + transpose.semitones);
        } else {
            for (auto& note : pattern.notes)
                note.pitch = static_cast<uint8_t>(std::clamp(int(note.pitch) + transpose.semitones, 0, 127));
        }
        break;
    }
    }
    pattern.prepare();
    return nullptr;
}

TrackPattern* TrackPart::find(PatternId id) {
    const auto match = std::find_if(patterns.begin(), patterns.end(), [&](const auto& p) { return p.id == id; });
    return match == patterns.end() ? nullptr : &*match;
}
const TrackPattern* TrackPart::find(PatternId id) const { return const_cast<TrackPart*>(this)->find(id); }
TrackPart* TrackProject::find(TrackId id) {
    if (!id) return nullptr;
    const auto match = std::find_if(parts.begin(), parts.end(), [&](const auto& p) { return p.owner == id; });
    return match == parts.end() ? nullptr : &*match;
}
const TrackPart* TrackProject::find(TrackId id) const { return const_cast<TrackProject*>(this)->find(id); }

TrackType track_type(const LabTrack& t) {
    return t.kind == TRACK_DRUM ? TrackType::Drums : t.engine == ENGINE_MIDI ? TrackType::Midi : TrackType::Synth;
}
void TrackProject::add(int slot, const LabTrack& track) {
    if (slot < 0 || slot >= LAB_TRACKS || !track.id) return;
    auto& part = parts[slot];
    part = {};
    part.owner = track.id;
    part.engine.type = track_type(track);
    part.pcm_active = track.engine == ENGINE_PCM;
    if (part.pcm_active) part.pcm = std::make_shared<instrument::PcmKit>();
    part.launch = create(track.id, "Pattern 1", 16);
}
void TrackProject::erase(int slot) {
    const auto id = parts[slot].owner;
    parts[slot] = {};
    for (auto& section : sections)
        section.assignments.erase(std::remove_if(section.assignments.begin(), section.assignments.end(),
            [&](auto item) { return item.track == id; }), section.assignments.end());
}
PatternId TrackProject::create(TrackId owner, std::string name, int steps, PatternId source) {
    auto* part = find(owner);
    if (!part || !track_name_valid(name) || steps < 1 || steps > track_steps_max ||
        part->patterns.size() >= track_patterns_max || !next_pattern || next_pattern == UINT32_MAX) return 0;
    TrackPattern pattern;
    if (source) {
        const auto* from = part->find(source);
        if (!from || from->notes.size() + from->points.size() > content_room()) return 0;
        pattern = *from;
        if (pattern.continued_from || pattern.continues_to) {
            pattern.continued_from = pattern.continues_to = 0;
            pattern.prepare();
        }
    } else { pattern.steps = steps; pattern.quantized = part->quantized; }
    pattern.id = next_pattern;
    pattern.name = std::move(name);
    part->patterns.push_back(std::move(pattern));
    part->selected = next_pattern++;
    return part->selected;
}
bool TrackProject::remove(TrackId owner, PatternId id) {
    auto* part = find(owner);
    if (!part || part->patterns.size() < 2 || !part->find(id)) return false;
    auto& chain = part->chain;
    chain.erase(std::remove_if(chain.begin(), chain.end(), [&](auto entry) { return entry.pattern == id; }), chain.end());
    if (chain.empty()) part->use_chain = false;
    for (auto& section : sections) {
        auto& assignments = section.assignments;
        assignments.erase(std::remove_if(assignments.begin(), assignments.end(), [&](auto a) {
            return a.track == owner && (a.pattern == id || (chain.empty() && a.mode == SectionMode::Chain));
        }), assignments.end());
    }
    part->patterns.erase(std::remove_if(part->patterns.begin(), part->patterns.end(),
        [&](const auto& p) { return p.id == id; }), part->patterns.end());
    if (part->selected == id) part->selected = part->patterns.front().id;
    if (part->launch == id) part->launch = part->patterns.front().id;
    return true;
}
bool TrackProject::rename(TrackId owner, PatternId id, std::string name) {
    auto* part = find(owner);
    auto* pattern = part ? part->find(id) : nullptr;
    if (!pattern || !track_name_valid(name)) return false;
    pattern->name = std::move(name);
    return true;
}
bool TrackProject::move(TrackId owner, PatternId id, int delta) {
    auto* part = find(owner);
    if (!part) return false;
    for (size_t i = 0; i < part->patterns.size(); ++i) {
        if (part->patterns[i].id != id) continue;
        const int next = int(i) + delta;
        if (next < 0 || next >= int(part->patterns.size())) return false;
        std::swap(part->patterns[i], part->patterns[next]);
        return true;
    }
    return false;
}
bool TrackProject::assign(TrackId owner, EngineAssignment engine, bool discard) {
    auto* part = find(owner);
    if (!part || (engine.type == TrackType::Plugin && engine.plugin_uri.empty())) return false;
    if (engine.type == part->engine.type && engine.plugin_uri == part->engine.plugin_uri) return true;
    const bool drum_conversion = (part->engine.type == TrackType::Drums) != (engine.type == TrackType::Drums);
    const bool audio_conversion = (part->engine.type == TrackType::Audio) != (engine.type == TrackType::Audio);
    const auto engine_point = [](const TrackPoint& point) { return point.parameter < track_fx_base; };
    for (const auto& p : part->patterns)
        if (!discard && (std::any_of(p.points.begin(), p.points.end(), engine_point) ||
                         ((drum_conversion || audio_conversion) && !p.notes.empty()) ||
                         (audio_conversion && !p.audio.empty()))) return false;
    for (auto& p : part->patterns) {
        p.points.erase(std::remove_if(p.points.begin(), p.points.end(), engine_point), p.points.end());
        if (drum_conversion || audio_conversion) p.notes.clear();
        if (engine.type != TrackType::Audio) p.audio = {};
        p.prepare();
    }
    part->engine = std::move(engine);
    part->plugin_controls.clear();
    part->plugin_state = {};
    part->dx7_voice.reset();
    part->plugin_bank = 0;
    for (auto& macro : part->macros) if (macro.source == MacroBinding::Source::Engine) macro = {};
    part->cc_routes.remove_if([](const CcRoute& r) { return r.address < track_engine_parameters_max; });
    part->drum_input.fill(0);
    part->drum_route = {};
    if (part->engine.type == TrackType::Drums || part->engine.type == TrackType::Audio) {
        part->voice = VoiceMode::Poly;
        part->transpose = 0;
    }
    return true;
}
bool TrackProject::chain_entry(TrackId owner, size_t index, ChainEntry e) {
    auto* part = find(owner);
    if (!part || !part->find(e.pattern) || e.repeats < 1 || e.repeats > LAB_REPEATS ||
        index > part->chain.size() || index >= track_chain_max) return false;
    if (index == part->chain.size()) part->chain.push_back(e); else part->chain[index] = e;
    return true;
}
bool TrackProject::section_assignment(size_t section, SectionAssignment a) {
    const auto* part = find(a.track);
    if (section >= sections.size() || !part ||
        (a.mode == SectionMode::Pattern && !part->find(a.pattern)) ||
        (a.mode == SectionMode::Chain && part->chain.empty())) return false;
    if (a.mode != SectionMode::Pattern) a.pattern = 0;
    auto& list = sections[section].assignments;
    const auto match = std::find_if(list.begin(), list.end(), [&](auto e) { return e.track == a.track; });
    if (match == list.end()) list.push_back(a); else *match = a;
    return true;
}

size_t TrackProject::content_room() const {
    size_t used = 0;
    for (const auto& part : parts) for (const auto& p : part.patterns) used += p.notes.size() + p.points.size();
    return used >= track_content_max ? 0 : track_content_max - used;
}

bool valid_lv2_state(const instrument::Lv2State& state, size_t& asset_total) {
    if (state.properties.size() > 1024 || state.assets.size() > 32) return false;
    size_t asset_bytes = 0, property_bytes = 0;
    for (size_t i = 0; i < state.assets.size(); ++i) {
        const auto& asset = state.assets[i];
        if (asset.name != "sample-" + std::to_string(i) + ".wav" || asset.bytes.empty() ||
            asset.bytes.size() > instrument::lv2_asset_max - asset_bytes) return false;
        asset_bytes += asset.bytes.size();
    }
    asset_total += asset_bytes;
    if (asset_total > 32 * 1024 * 1024) return false;
    for (const auto& property : state.properties) {
        if (property.key.empty() || property.key.size() > 255 || property.type.empty() || property.type.size() > 255 ||
            property.key.find_first_of("\r\n") != std::string::npos || property.type.find_first_of("\r\n") != std::string::npos ||
            property.bytes.empty() || property.bytes.size() > instrument::lv2_state_max - property_bytes) return false;
        property_bytes += property.bytes.size();
    }
    return true;
}

bool valid_fx_slot(const instrument::FxSlotConfig& fx, size_t& asset_total) {
    using instrument::FxKind;
    using instrument::InternalFxId;
    if (fx.params.size() > instrument::kFxMaxParams ||
        std::any_of(fx.params.begin(), fx.params.end(), [](float value) { return !std::isfinite(value); })) return false;
    if (fx.kind == FxKind::Lv2Effect)
        return fx.internal_id == InternalFxId::None && !fx.lv2_uri.empty() && fx.lv2_uri.size() <= 200 &&
            fx.lv2_uri.find_first_of("\r\n") == std::string::npos && valid_lv2_state(fx.lv2_state, asset_total);
    if (!fx.lv2_uri.empty() || !fx.lv2_state.properties.empty() || !fx.lv2_state.assets.empty()) return false;
    if (fx.kind == FxKind::None) return fx.internal_id == InternalFxId::None && fx.params.empty();
    return fx.kind == FxKind::Internal && fx.internal_id > InternalFxId::None &&
        fx.internal_id <= InternalFxId::BitcrushEq;
}

bool TrackProject::valid(const LabProject& settings) const {
    if (!lab_project_valid(&settings) || !next_pattern || !keyboard.valid() || sections.size() > LAB_ENTRIES ||
        master_level < track_master_level_min || master_level > track_master_level_max ||
        unsigned(input_quantize) > unsigned(InputQuantize::ThirtySecond)) return false;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        // Legacy single-CC storage is migrated into routes on load and must not be live.
        if (!settings.tracks[t].id) continue;
        for (auto cc : lab_control_bank(&settings, t)->cc) if (cc) return false;
    }
    std::vector<PatternId> ids;
    size_t content = 0, asset_total = 0;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const auto& part = parts[t];
        const auto& track = settings.tracks[t];
        if (part.owner != track.id) return false;
        if (!part.owner) continue;
        if ((part.engine.type != TrackType::Plugin && part.engine.type != TrackType::Audio && part.engine.type != track_type(track)) ||
            (part.engine.type == TrackType::Plugin && (track.engine != ENGINE_MIDI || track.output[0] ||
             part.engine.plugin_uri.empty() || part.engine.plugin_uri.size() > 200)) ||
            (part.engine.type == TrackType::Audio && (track.engine != ENGINE_MIDI || track.output[0])) ||
            (part.engine.type != TrackType::Plugin && !part.engine.plugin_uri.empty()) ||
            ((part.engine.type == TrackType::Drums || part.engine.type == TrackType::Audio) && part.voice != VoiceMode::Poly) ||
            part.transpose < track_transpose_min || part.transpose > track_transpose_max ||
            (part.engine.type == TrackType::Drums && part.transpose != 0) ||
            unsigned(part.input_quantize) > unsigned(TrackInputQuantize::ThirtySecond) ||
            !part.find(part.selected) || !part.find(part.launch) || part.patterns.size() > track_patterns_max ||
            part.chain.size() > track_chain_max || (part.use_chain && part.chain.empty())) return false;
        if (part.dx7_voice && (track.engine != ENGINE_AMY || amy_patch_family(track.patch) != AMY_FAMILY_DX7 ||
            std::any_of(part.dx7_voice->begin(), part.dx7_voice->end(), [](uint8_t b) { return b > 127; }))) return false;
        if (part.engine.type == TrackType::Plugin) {
            if (part.plugin_controls.size() > track_engine_parameters_max || part.plugin_bank >= track_engine_parameters_max / LAB_ENCODERS) return false;
            std::set<std::string> symbols;
            for (const auto& control : part.plugin_controls) {
                if (control.symbol.empty() || control.symbol.size() > 128 ||
                    control.symbol.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") != std::string::npos ||
                    !symbols.insert(control.symbol).second || (control.base && !std::isfinite(*control.base)) ||
                    control.cc) return false;
            }
            if (!valid_lv2_state(part.plugin_state, asset_total)) return false;
        } else if (!part.plugin_controls.empty() || !part.plugin_state.properties.empty() || !part.plugin_state.assets.empty()) return false;
        for (size_t slot = 0; slot < part.fx_slots.size(); ++slot) {
            const auto& fx = part.fx_slots[slot];
            if (!valid_fx_slot(fx, asset_total)) return false;
            for (auto cc : part.fx_cc[slot]) if (cc) return false;
        }
        {
            const auto* d = lab_descriptor(&settings, t);
            const size_t engine_controls = part.engine.type == TrackType::Plugin ? part.plugin_controls.size() :
                part.engine.type == TrackType::Audio ? 0 :
                d ? d->parameter_count : 0;
            std::set<int> addresses;
            if (part.cc_routes.count > cc_routes_max) return false;
            for (const auto& route : part.cc_routes) {
                if (!valid_cc_route(route) || !addresses.insert(route.address).second) return false;
                if (route.address >= track_fx_base) {
                    if (route.address >= track_parameters_max) return false;
                    const size_t slot = (route.address - track_fx_base) / instrument::kFxMaxParams;
                    if (route.address - track_fx_base - slot * instrument::kFxMaxParams >= part.fx_slots[slot].params.size())
                        return false;
                } else if (route.address >= engine_controls) return false;
            }
        }
        for (const auto& macro : part.macros) if (!valid_macro(macro)) return false;
        std::array<bool, 128> used_pitches{};
        const auto* descriptor = lab_descriptor(&settings, t);
        const auto& route = part.drum_route;
        if (!lab_port_valid(route.port.data()) || route.channel < 1 || route.channel > 16 ||
            (part.engine.type != TrackType::Drums && (route.port[0] || route.channel != 1))) return false;
        for (unsigned lane = 0; lane < part.drum_input.size(); ++lane) {
            const int mapped = part.drum_input[lane];
            const int output = route.notes[lane];
            if (output && (part.engine.type != TrackType::Drums || lane >= descriptor->voice_count ||
                           output > 128)) return false;
            if (mapped && (lane >= descriptor->voice_count || mapped > 128)) return false;
            if (lane >= descriptor->voice_count) continue;
            const int pitch = mapped ? mapped - 1 : descriptor->voices[lane].note;
            if (used_pitches[pitch]) return false;
            used_pitches[pitch] = true;
        }
        for (const auto& p : part.patterns) {
            if (!p.id || p.id >= next_pattern || !track_name_valid(p.name) || p.steps < 1 || p.steps > track_steps_max ||
                p.notes.size() > track_notes_max || p.points.size() > track_points_max) return false;
            if (part.engine.type == TrackType::Audio) {
                if (!p.notes.empty() || !valid_pattern_audio(p.audio)) return false;
            } else if (!p.audio.empty()) {
                return false;
            }
            ids.push_back(p.id);
            content += p.notes.size() + p.points.size();
            for (auto n : p.notes)
                if (n.start >= p.duration() || !n.duration || n.duration > p.duration() || n.pitch > 127 ||
                    !n.velocity || n.velocity > 127 || n.probability > 100 || n.ties > (TieIn | TieOut) || (part.engine.type == TrackType::Drums &&
                    instrument_voice(lab_descriptor(&settings, t), n.pitch) < 0)) return false;
            for (auto point : p.points) {
                if (point.tick >= p.duration() || !std::isfinite(point.value) || point.parameter >= track_parameters_max) return false;
                if (track_cc_parameter(point.parameter)) {
                    if (point.value < 0 || point.value > 127 || point.value != std::floor(point.value)) return false;
                    continue;
                }
                if (point.parameter >= track_fx_base) continue;
                if (part.engine.type == TrackType::Plugin) {
                    if (point.parameter >= part.plugin_controls.size()) return false;
                } else if (part.engine.type == TrackType::Audio) {
                    return false;
                } else {
                    if (!lab_parameter_available(&settings, t, point.parameter)) return false;
                    const auto& control = lab_descriptor(&settings, t)->parameters[point.parameter];
                    if (!control.automatable || point.value < control.minimum || point.value > control.maximum ||
                        point.value != std::floor(point.value)) return false;
                }
            }
        }
        for (auto e : part.chain)
            if (!part.find(e.pattern) || e.repeats < 1 || e.repeats > LAB_REPEATS) return false;
    }
    std::sort(ids.begin(), ids.end());
    if (content > track_content_max || std::adjacent_find(ids.begin(), ids.end()) != ids.end()) return false;
    for (const auto& section : sections) {
        if (!track_name_valid(section.name) || section.steps < 1 || section.steps > track_steps_max ||
            section.repeats < 1 || section.repeats > LAB_REPEATS || section.assignments.size() > LAB_TRACKS) return false;
        uint32_t seen = 0;
        for (auto a : section.assignments) {
            const int slot = lab_track_find(&settings, a.track);
            if (slot < 0 || (seen & (uint32_t(1) << slot))) return false;
            seen |= uint32_t(1) << slot;
            const auto& part = parts[slot];
            if (a.mode == SectionMode::Pattern ? !part.find(a.pattern) : a.pattern != 0) return false;
            if (a.mode == SectionMode::Chain && part.chain.empty()) return false;
        }
    }
    if (i2c_midi_routes.count > i2c_midi_routes_max || i2c_unit_prefs.count > i2c_unit_prefs_max) return false;
    {
        std::set<uint32_t> route_ids;
        for (const auto& r : i2c_midi_routes)
            if (!valid_i2c_midi_route(r) || r.id >= next_i2c_midi_route || !route_ids.insert(r.id).second) return false;
        std::set<std::string> units;
        for (const auto& p : i2c_unit_prefs)
            if (!valid_i2c_unit_pref(p) || !units.insert(p.unit.data()).second) return false;
        if (control_bindings.count > control_bindings_max) return false;
        std::set<uint32_t> binding_ids;
        for (const auto& b : control_bindings)
            if (!valid_control_binding(b) || b.id >= next_control_binding || !binding_ids.insert(b.id).second)
                return false;
    }
    return true;
}
void track_cc_migrate(LabProject& settings, TrackProject& project) {
    const auto add = [](TrackPart& part, int address, int cc) {
        if (cc <= 0) return;
        CcRoute route;
        route.address = uint16_t(address);
        route.cc = uint8_t(cc - 1);
        if (valid_cc_route(route)) part.cc_routes.set(route);
    };
    for (int t = 0; t < LAB_TRACKS; ++t) {
        auto& part = project.parts[t];
        if (!part.owner || settings.tracks[t].id != part.owner) continue;
        auto& bank = const_cast<LabControlBank&>(*lab_control_bank(&settings, t));
        if (part.engine.type != TrackType::Plugin)
            for (size_t i = 0; i < std::size(bank.cc); ++i) add(part, int(i), bank.cc[i]);
        std::fill(std::begin(bank.cc), std::end(bank.cc), uint8_t{0});
        for (size_t i = 0; i < part.plugin_controls.size(); ++i) {
            if (part.engine.type == TrackType::Plugin) add(part, int(i), part.plugin_controls[i].cc);
            part.plugin_controls[i].cc = 0;
        }
        for (size_t slot = 0; slot < part.fx_cc.size(); ++slot) {
            for (size_t param = 0; param < part.fx_cc[slot].size(); ++param)
                if (param < part.fx_slots[slot].params.size())
                    add(part, track_fx_parameter(int(slot), int(param)), part.fx_cc[slot][param]);
            part.fx_cc[slot] = {};
        }
    }
}

void TrackProject::prepare() {
    for (auto& part : parts) for (auto& pattern : part.patterns) pattern.prepare();
}

size_t pattern_skipped_transpose_count(const TrackPart& part, const TrackPattern& pattern) {
    if (part.engine.type == TrackType::Drums || part.transpose == 0) return 0;
    size_t skipped = 0;
    for (const auto& note : pattern.notes)
        if (transposed_pitch(note.pitch, part.transpose) < 0) ++skipped;
    return skipped;
}

size_t track_skipped_transpose_count(const TrackPart& part) {
    if (part.engine.type == TrackType::Drums || part.transpose == 0) return 0;
    size_t skipped = 0;
    for (const auto& pattern : part.patterns) skipped += pattern_skipped_transpose_count(part, pattern);
    return skipped;
}

StartPatternInfo resolve_start_pattern(const TrackProject& project, int slot, int start_section) {
    StartPatternInfo info{};
    if (slot < 0 || slot >= LAB_TRACKS) return info;
    const auto& part = project.parts[slot];
    if (!part.owner) return info;
    if (project.song) {
        if (start_section < 0 || start_section >= int(project.sections.size())) {
            info.song_stopped = true;
            return info;
        }
        SectionMode mode = SectionMode::Stop;
        PatternId assigned = 0;
        for (const auto& a : project.sections[start_section].assignments) {
            if (a.track == part.owner) {
                mode = a.mode;
                assigned = a.pattern;
                break;
            }
        }
        if (mode == SectionMode::Pattern && part.find(assigned)) {
            info.start_pattern = assigned;
            info.source = StartPatternInfo::Source::SongPattern;
        } else if (mode == SectionMode::Chain && !part.chain.empty()) {
            info.start_pattern = part.chain.front().pattern;
            info.source = StartPatternInfo::Source::SongChain;
            info.chained = true;
        } else {
            info.song_stopped = true;
        }
        return info;
    }
    if (part.use_chain && !part.chain.empty()) {
        info.start_pattern = part.chain.front().pattern;
        info.source = StartPatternInfo::Source::Chain;
        info.chained = true;
    } else if (part.find(part.launch)) {
        info.start_pattern = part.launch;
        info.source = StartPatternInfo::Source::Pattern;
    }
    return info;
}

bool section_continue_silent(const TrackProject& project, size_t section_index, TrackId track) {
    if (section_index >= project.sections.size() || !track) return false;
    const auto* part = project.find(track);
    if (!part) return false;
    const auto mode_at = [&](size_t idx, PatternId& pat) {
        pat = 0;
        for (const auto& a : project.sections[idx].assignments) {
            if (a.track == track) {
                pat = a.pattern;
                return a.mode;
            }
        }
        return SectionMode::Stop;
    };
    PatternId cur_pat = 0;
    if (mode_at(section_index, cur_pat) != SectionMode::Continue) return false;
    for (size_t i = section_index; i > 0; --i) {
        PatternId pat = 0;
        const auto mode = mode_at(i - 1, pat);
        if (mode == SectionMode::Pattern) return !part->find(pat);
        if (mode == SectionMode::Chain) return part->chain.empty();
        if (mode == SectionMode::Stop) return true;
    }
    return true;
}

TrackProject track_project_blank(const LabProject& settings) {
    TrackProject p;
    for (int t = 0; t < LAB_TRACKS; ++t) p.add(t, settings.tracks[t]);
    return p;
}

TrackProject track_project_example(LabProject& settings, bool dense, bool sparse_long) {
    lab_project_init(&settings);
    settings.bpm = 132;
    settings.swing = 61;
    settings.tracks[0].voices = 1;
    settings.tracks[0].level = 78;
    settings.tracks[1].level = 56;
    settings.tracks[1].pan = 16;
    settings.tracks[LAB_DRUM].channel = 4;
    auto p = track_project_blank(settings);
    p.parts[0].voice = VoiceMode::Mono;
    auto& bass = p.parts[0].patterns[0];
    auto& chords = p.parts[1].patterns[0];
    auto& drums = p.parts[LAB_DRUM].patterns[0];
    bass.name = "Bass 64"; bass.steps = 64;
    chords.name = "Chords 128"; chords.steps = dense || sparse_long ? 1024 : 128;
    drums.name = "Drums 15"; drums.steps = dense ? 1024 : 15;
    const auto note = [](auto& pattern, int step, int pitch, int vel, unsigned length) {
        const unsigned start = step * LAB_STEP;
        pattern.notes.push_back({start, std::min(length, pattern.duration() - start), uint8_t(pitch), uint8_t(vel)});
    };
    for (int step = 0; step < bass.steps; step += 3)
        note(bass, step, 36 + ((step / 16) % 2) * 5 + (step % 4 == 0 ? 7 : 0), 93, LAB_STEP * 2);
    for (int step = 0; step < chords.steps; step += sparse_long ? 64 : 8) {
        const int root = step % 64 < 32 ? 48 : 53;
        for (int interval : {0, 3, 7, 10}) note(chords, step, root + interval, 63, LAB_STEP * 6);
    }
    for (int step = 0; step < drums.steps; ++step) {
        if (step % 4 == 0) note(drums, step, 36, 110, 1);
        if (step % 8 == 4) note(drums, step, 38, 100, 1);
        if (step % 2 == 0 || dense) note(drums, step, 42, 71, 1);
        if (dense) for (int pitch : {39, 45, 46, 50}) note(drums, step, pitch, 50, 1);
    }
    chords.points.push_back({32 * LAB_STEP, AMY_PARAM_PAN, 72});
    if (dense || sparse_long) chords.points.push_back({900 * LAB_STEP, AMY_PARAM_PAN, 20});
    const auto alternate = p.create(settings.tracks[0].id, "Turn 9", 9);
    auto& turn = *p.parts[0].find(alternate);
    for (int step : {0, 2, 5, 8}) note(turn, step, step == 8 ? 43 : 41, 97, LAB_STEP);
    auto& bp = p.parts[0];
    bp.selected = bp.launch;
    bp.chain = {{bp.launch, 1}, {alternate, 2}};
    bp.use_chain = true;
    p.song = true;
    p.sections = {{"Opening", 64, 1, {{1, SectionMode::Chain}, {2, SectionMode::Pattern, chords.id},
                                     {3, SectionMode::Pattern, drums.id}}},
                  {"Continue", 65, 1, {{1, SectionMode::Continue}, {2, SectionMode::Continue},
                                       {3, SectionMode::Continue}}}};
    p.prepare();
    return p;
}
}
