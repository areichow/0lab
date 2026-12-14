// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"
#include "polyphonic/session.h"
#include <algorithm>
#include <cstdio>

namespace viewmodel {
using namespace model;

namespace {
std::string pitch_name(int pitch) {
    return std::string(pitch_names[pitch % 12]) + std::to_string(pitch / 12 - 1);
}
}

void TrackViewModel::play_view(TrackView& view, const PolyphonicSession& s, int slot) const {
    auto& play = view.keyboard;
    const auto& descriptor = s.descriptor(slot);
    play.drums = descriptor.kind == TRACK_DRUM;
    play.velocity = musical_velocity();
    play.latch = play_latch_;
    play.meters = play_meters_;
    play.focus = play_controls_ ? std::max(play_control_, play.drums ? 6 : 4) : -1;
    play.scale = play.drums ? descriptor.name : play_scales[int(play_scale_)].name;
    if (!play.drums) {
        play.root = pitch_names[play_root_];
        view.pager = "OCT " + std::to_string(octave_);
        view.page_back = octave_ > 0;
        view.page_forward = octave_ < 8;
    }
    if (play.meters) for (int i = 0; i < int(play.levels.size()); ++i) {
        const int index = s.macro_control(slot, i);
        play.levels[i] = s.control_available(slot, index) ?
            s.control_normal(slot, index, s.control_value(slot, index)) : -1.f;
    }
    std::bitset<128> sounding;
    for (int i = 0; i < int(musical_keys.size()); ++i) {
        const auto key = musical_keys[i];
        auto& card = play.keys[i];
        if (play.drums) {
            if (unsigned(key.lane()) >= descriptor.voice_count) continue;
            const auto& voice = descriptor.voices[key.lane()];
            card.label = voice.name;
            const int lane = drum_lane(voice.note);
            card.muted = lane >= 0 && (s.seq.project.tracks[slot].lane_mutes & (1u << lane));
            card.available = true;
        } else {
            const int pitch = musical_pitch(key, octave_, play_scale_, play_root_);
            card.available = pitch >= 0;
            card.root = card.available && pitch % 12 == play_root_;
            card.gap = play_scale_ == PlayScale::Chromatic && chromatic_semitone(key, play_root_) < 0;
            if (card.available) card.label = pitch_name(pitch);
        }
    }
    for (int i = 0; i < int(held_.size()); ++i) {
        const auto& held = held_[i];
        if (held.track != selected_ || !s.track_transport.keyboard_sounding(slot, i)) continue;
        auto& card = play.keys[held.key_index];
        card.active = !card.muted;
        if (!play.drums) {
            card.label = pitch_name(held.pitch);
            card.root = held.pitch % 12 == play_root_;
            sounding.set(held.pitch);
        }
    }
    for (int pitch = 0; pitch < int(sounding.size()); ++pitch) {
        if (!sounding[pitch]) continue;
        if (!play.chord.empty()) play.chord += ' ';
        play.chord += pitch_name(pitch);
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
    const auto* captured = s.track_transport.captured_notes(slot, pattern.id);
    const auto& notes = captured && !captured->empty() ? *captured : pattern.notes;
    for (const auto& note : notes) {
        if (note.start >= seq.first_tick + LAB_BAR) continue;
        auto visible = note;
        if (!visible.duration) visible.duration = LAB_STEP;
        if (visible.start + visible.duration > seq.first_tick) seq.notes.push_back(visible);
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

void TrackViewModel::pattern_bank_view(TrackView& view, const TrackPart& part, PatternId playing, PatternId queued) const {
    auto& bank = view.bank;
    const auto position = [&](PatternId id) {
        return std::find_if(part.patterns.begin(), part.patterns.end(), [&](const auto& p) { return p.id == id; }) -
            part.patterns.begin();
    };
    const auto tag = [](int index) {
        return std::string(1, char('A' + index / 8)) + std::to_string(index % 8 + 1);
    };
    const int last = (int(part.patterns.size()) - 1) / 8;
    const int page = pattern_bank_ < 0 ? position(part.selected) / 8 : std::min(pattern_bank_, last);
    view.pager = "BNK " + std::string(1, char('A' + page)) + "/" + std::to_string(last + 1);
    for (int i = 0; i < 8; ++i) {
        const int index = page * 8 + i;
        auto& card = bank.cards[i];
        if (index >= int(part.patterns.size())) continue;
        const auto& p = part.patterns[index];
        card = {tag(index), p.name, p.steps, p.quantized, p.id == playing, p.id == part.selected, p.id == queued};
    }
    bank.chain_on = part.use_chain;
    const int focus = std::clamp(chain_, 0, std::max(0, int(part.chain.size()) - 1));
    view.page_back = second_pane_ ? focus > 0 : page > 0;
    view.page_forward = second_pane_ ? focus + 1 < int(part.chain.size()) : page < last;
    const int first = std::clamp(focus - 2, 0, std::max(0, int(part.chain.size()) - 5));
    bank.chain_more_left = first > 0;
    bank.chain_more_right = first + 5 < int(part.chain.size());
    if (!part.chain.empty()) bank.chain_focus = focus - first;
    for (size_t i = 0; i < part.chain.size(); ++i) {
        const auto& entry = part.chain[i];
        const auto index = position(entry.pattern);
        bank.chain_steps += part.patterns[index].steps * entry.repeats;
        if (int(i) >= first && int(i) < first + 5)
            bank.chain[i - first] = tag(index) + "x" + std::to_string(entry.repeats);
    }
    view.property = second_pane_ ? "REP:" + (part.chain.empty() ? std::string("-") : std::to_string(part.chain[focus].repeats)) :
        "LEN:" + std::to_string(part.find(part.selected)->steps);
}

void TrackViewModel::automation_view(TrackView& view, const PolyphonicSession& s, int slot) const {
    auto& seq = view.seq;
    auto& automation = view.automation;
    const auto& part = s.tracks->parts[slot];
    const auto& pattern = *part.find(part.selected);
    if (auto_chooser_) {
        const auto& chooser = *auto_chooser_;
        auto& popup = view.auto_chooser;
        popup.title = "AUTO PARAMETER";
        popup.total = int(chooser.rows.size());
        popup.focus = chooser.row;
        popup.first = std::clamp(popup.focus - 3, 0, std::max(0, popup.total - int(popup.names.size())));
        for (int i = 0; i < int(popup.names.size()) && popup.first + i < popup.total; ++i)
            popup.names[i] = chooser.rows[popup.first + i].label;
    }
    const int active = auto_address(s, slot);
    if (active < 0) return;
    const bool cc = track_cc_parameter(active);
    const int controls = s.control_count(slot);
    seq.first_tick = unsigned(step_ / 16) * LAB_BAR;
    seq.step = step_;
    seq.steps = pattern.steps;
    const auto& cursor = s.track_transport.cursor(slot);
    seq.play_step = view.playing && cursor.active == pattern.id ? cursor.step : -1;
    const int selected = cc ? active - track_cc_base : s.control_index(slot, active);
    const auto address = [&](int index) { return cc ? track_cc_base + index : s.control_address(slot, index); };
    const auto name = [&](int index) { return cc ? "CC" + std::to_string(index) : s.control_name(slot, index); };
    const auto normalize = [&](float v) { return cc ? v / 127.f : s.control_normal(slot, selected, v); };
    std::bitset<track_parameters_max> authored;
    std::vector<TrackPoint> points;
    for (const auto& point : pattern.points) {
        authored.set(point.parameter);
        if (point.parameter == address(selected) && point.tick < seq.first_tick + LAB_BAR) points.push_back(point);
    }
    std::stable_sort(points.begin(), points.end(), [](const auto& a, const auto& b) { return a.tick < b.tick; });
    int index = selected;
    const int count = cc ? track_cc_end - track_cc_base : controls;
    for (auto& parameter : automation.parameters) {
        if (index >= count) break;
        const int key = address(index);
        if (key >= 0) parameter = {name(index), authored.test(key)};
        do { ++index; } while (index < count && !cc && !s.control_available(slot, index, true));
    }
    const float base = cc ? 0 : s.control_base(slot, selected);
    automation.base = normalize(base);
    automation.valid = true;
    automation.writing = s.writing();
    automation.override = !cc && s.control_overridden(slot, selected);
    float value = base, focus_value = base;
    size_t next = 0;
    for (int i = 0; i < 16; ++i) {
        const auto end = seq.first_tick + unsigned(i + 1) * LAB_STEP;
        while (next < points.size() && points[next].tick < end) {
            const auto& point = points[next++];
            value = point.value;
            if (point.tick >= seq.first_tick) automation.points.push_back({point.tick, normalize(value)});
        }
        automation.bars[i] = normalize(value);
        if (i == step_ % 16) focus_value = value;
    }
    view.property = std::to_string(int(normalize(focus_value) * 100 + .5f)) + "%";
    automation.inspector = "B" + std::to_string(step_ / 16 + 1) + " S" + std::to_string(step_ + 1) + " " +
        name(selected) + " " + (cc ? std::to_string(int(focus_value)) : s.control_text(slot, selected, focus_value));
}

}
