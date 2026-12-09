// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"
#include "polyphonic/session.h"
#include <algorithm>
#include <cstdio>

namespace viewmodel {
using namespace model;

namespace {
std::string pitch_name(int pitch) {
    constexpr const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return std::string(names[pitch % 12]) + std::to_string(pitch / 12 - 1);
}
}

void TrackViewModel::sequence_view(TrackView& view, const PolyphonicSession& s, int slot) const {
    auto& seq = view.seq;
    const auto& part = s.tracks->parts[slot];
    const auto& pattern = *part.find(part.selected);
    const auto& cursor = s.track_transport.cursor(slot);
    seq.first_tick = unsigned(step_ / 16) * LAB_BAR;
    seq.step = step_;
    seq.steps = pattern.steps;
    seq.pitch = cursor_pitch_;
    seq.play_step = view.playing && cursor.active == pattern.id ? cursor.step : -1;
    seq.quantized = pattern.quantized;
    if (scope_ != app::Scope::None) {
        const uint32_t unit = scope_ == app::Scope::Pattern ? pattern.duration() :
            scope_ == app::Scope::Bar ? LAB_BAR : PHRASE_BEAT;
        const auto first = unsigned(step_) * LAB_STEP / unit * unit;
        seq.scope = range_.end && range_.end <= pattern.duration() ? range_ :
            PatternRange{first, std::min(first + unit, pattern.duration())};
    }

    const auto& kit = s.descriptor(slot);
    if (view.mode == SeqViewMode::Drum && kit.voice_count) {
        seq.lane_count = int(kit.voice_count);
        seq.lane = std::clamp(lane_, 0, seq.lane_count - 1);
        seq.lane_first = std::clamp(seq.lane - 4, 0, std::max(0, seq.lane_count - 8));
        for (int i = 0; i < 8 && i + seq.lane_first < seq.lane_count; ++i) {
            const auto& voice = kit.voices[i + seq.lane_first];
            const int lane = drum_lane(voice.note);
            seq.drums[i] = {voice.name, voice.note, lane >= 0 && bool(s.seq.project.tracks[slot].lane_mutes & (1u << lane))};
        }
        seq.pitch = kit.voices[seq.lane].note;
    }

    const TrackNote* selected = nullptr;
    unsigned count = 0, selected_index = 0;
    for (const auto& note : pattern.notes) {
        if (note.start >= seq.first_tick + LAB_BAR) continue;
        if (note.start + note.duration > seq.first_tick) seq.notes.push_back(note);
        if (note.start / LAB_STEP != unsigned(step_)) continue;
        ++count;
        if (note.pitch == seq.pitch || (!selected && view.mode == SeqViewMode::Mono)) {
            selected = &note;
            selected_index = count;
        }
    }
    if (selected) seq.pitch = selected->pitch;
    const int velocity = selected ? selected->velocity : velocity_;
    const uint32_t duration = selected ? selected->duration : length_;
    const int micro = (selected ? selected->start % LAB_STEP : unsigned(micro_)) * 100 / LAB_STEP;
    char gate[16], offset[12];
    std::snprintf(gate, sizeof gate, "%.1f", double(duration) / LAB_STEP);
    std::snprintf(offset, sizeof offset, "+%d%%", micro);
    const std::string pitch = pitch_name(seq.pitch);
    seq.inspector = "S" + std::string(step_ < 9 ? "0" : "") + std::to_string(step_ + 1) + " " + pitch;
    if (count > 1 && selected) seq.inspector += "(" + std::to_string(selected_index) + "/" + std::to_string(count) + ")";
    seq.inspector += " G:" + std::string(gate) + " V:" + std::to_string(velocity);
    seq.timing = std::string(offset) + (seq.quantized ? " (Q16)" : " (FREE)");

    switch (prop_target_) {
        case PropTarget::Velocity: view.property = "V:" + std::to_string(velocity); break;
        case PropTarget::Pitch: view.property = "P:" + (view.mode == SeqViewMode::Drum ?
            seq.drums[seq.lane - seq.lane_first].name.substr(0, 3) : pitch); break;
        case PropTarget::Micro: view.property = "u:" + std::string(offset); break;
        case PropTarget::Octave: view.property = "O:" + std::to_string(seq.pitch / 12 - 1); break;
        case PropTarget::Slide: view.property = "SLD"; break;
        case PropTarget::Accent: view.property = "ACC"; break;
        default: view.property = "G:" + std::string(gate); break;
    }
    if (view.mode == SeqViewMode::Mono) for (int i = 0; i < 4; ++i) {
        const int index = s.macro_control(slot, i);
        if (!s.control_available(slot, index)) continue;
        seq.controls[i] = {"M" + std::to_string(i + 1), s.control_normal(slot, index, s.control_value(slot, index))};
    }
}
}
