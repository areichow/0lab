// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"
#include "sequence_labels.h"
#include "../instrument/catalog.h"

#include <algorithm>
#include <cmath>

namespace viewmodel {
using namespace model;
using app::InputAction;
using app::Scope;

app::InputContext TrackViewModel::input_context() {
    const bool help = help_.visible;
    const bool utility_popover = !confirming() && !naming() && !help &&
        ((midi_monitor_.visible && midi_monitor_.menu < 0) ||
         (browser_ == Browser::LearnManager && !led_picker_.visible && !source_picker_.visible) ||
         browser_ == Browser::I2cDevices ||
         browser_ == Browser::SeqSettings ||
         browser_ == Browser::PatchManager);
    return {confirming(), naming(),
            about_open_ || midi_monitor_.visible || browsing() || help || fx_destination_ >= 0 || plugin_category_ || native_category_ ||
            auto_chooser_ || tracks_add_choice_ || tools_chooser_ || copy_settings_dialog_ || scale_picker_ || file_picker_ || midi_import_,
            !help && page_ == Screen::Play,
            seq_view_mode() == SeqViewMode::Drum, !help && page_ == Screen::TimeDrawer,
            !help && page_ == Screen::Seq && seq_focus_ == SeqFocus::Grid,
            !help && ((page_ == Screen::Seq && seq_focus_ == SeqFocus::Grid) || page_ == Screen::Pat),
            dialog_.action == PatternAction::Clear,
            bool(help || plugin_category_ || native_category_ || auto_chooser_ || tracks_add_choice_ ||
                 tools_chooser_ || copy_settings_dialog_ || scale_picker_ || browser_ == Browser::EngBrowser ||
                 browser_ == Browser::LearnManager || browser_ == Browser::I2cDevices || browser_ == Browser::SeqSettings ||
                 browser_ == Browser::PatchManager || file_picker_ || midi_import_),
            !help && page_ == Screen::Files, !help && !about_open_ && !midi_monitor_.visible && app_.wav_audition().active(),
            !help && (browser_ == Browser::LearnManager || browser_ == Browser::I2cDevices || browser_ == Browser::SeqSettings),
            !help && !midi_monitor_.visible && browser_ == Browser::PatchManager,
            !help && midi_monitor_.visible, !dialog_.base_values.empty(), about_open_, utility_popover};
}

void TrackViewModel::show(Screen screen) {
    if (body_screen() == Screen::Files && screen != Screen::Files) app_.wav_audition().stop();
    if (panel_open()) {
        if (screen == page_) {
            page_ = panel_underlay_;
            return;
        }
        page_ = panel_underlay_;
        if (screen == page_) return;
    }
    if (screen == Screen::TimeDrawer || screen == Screen::Play) {
        panel_underlay_ = page_;
        page_ = screen;
        time_field_ = 0;
        time_mode_blocked_ = false;
        return;
    }
    if (screen == Screen::RouteFx) {
        fx_page_ = 0;
        fx_notice_.clear();
        second_pane_ = false;
    }
    if (screen == page_) {
        if (screen == Screen::Files) refresh_files();
        return;
    }
    routing_card_ = 0;
    routing_channel_ = ChannelField::Send;
    routing_cc_ = routing_pads_ = routing_out_ = false;
    routing_pad_ = 0;
    routing_notice_.clear();
    previous_screen_ = page_;
    page_ = screen;
    seq_focus_ = SeqFocus::Grid;
    if (page_ == Screen::Files) {
        file_notice_.clear();
        refresh_files();
    }
    if (page_ == Screen::Pat) pattern_bank_ = -1;
    if (page_ == Screen::Mixer) mixer_prop_ = PropTarget::Level;
    if (page_ == Screen::Setup) {
        if (!setup_draft_loaded_) setup_sync_draft();
        if (app_.theme_fallback() && !app_.theme_fallback_reason().empty())
            setup_notice_ = SetupNotice{"Theme fallback: " + app_.theme_fallback_reason(), SetupNotice::Warning};
        app_.rescan_external_io();
    }
    tracks_reorder_ = false;
    tracks_filter_focus_ = false;
    tracks_add_choice_.reset();
    tracks_notice_.clear();
    tools_chooser_.reset();
    copy_settings_dialog_.reset();
    scale_picker_.reset();
    seq_notice_.clear();
    song_header_focus_ = false;
    song_notice_.clear();
    field_ = 0;
    second_pane_ = screen == Screen::RouteFx && fx_page_ == 2;
}

SeqViewMode TrackViewModel::seq_view_mode() {
    auto mode = SeqViewMode::Poly;
    app_.inspect_polyphonic([&](const auto& s) {
        const auto* part = s.tracks ? s.tracks->find(selected_) : nullptr;
        if (part) mode = part->engine.type == TrackType::Drums ? SeqViewMode::Drum :
            part->voice == VoiceMode::Mono ? SeqViewMode::Mono : SeqViewMode::Poly;
    });
    return mode;
}

PatternId TrackViewModel::editing_pattern() {
    PatternId id = 0;
    app_.with_polyphonic([&](auto& s) {
        if (const auto* part = s.tracks->find(selected_)) id = part->selected;
    });
    return id;
}

PatternId TrackViewModel::playing_pattern() {
    PatternId id = 0;
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot >= 0) id = s.track_transport.cursor(slot).active;
    });
    return id;
}

void TrackViewModel::select_pattern(int track, int pattern, bool queue) {
    app_.with_polyphonic([&](auto& s) {
        auto& settings = s.seq.project;
        if (track > settings.track_count) { status_ = "Track is empty"; return; }
        const int slot = track ? settings.order[track - 1] : lab_track_find(&settings, selected_);
        if (slot < 0) return;
        if (track) { select(settings, slot); s.select_encoder_track(slot); }
        if (!pattern) return;
        auto& part = s.tracks->parts[slot];
        if (pattern > int(part.patterns.size())) { status_ = "Pattern is empty"; return; }
        const auto id = part.patterns[pattern - 1].id;
        if (!queue) {
            part.selected = id;
            pattern_bank_ = -1;
            step_ = 0;
        } else if (s.playing()) {
            if (!s.track_transport.queue(*s.tracks, slot, id, launch_quantize_)) status_ = "Launch unavailable";
        } else if (part.launch != id || part.use_chain) {
            part.launch = id;
            part.use_chain = false;
            s.history.describe("Set launch pattern");
            ++s.seq.revision;
        }
    });
}

void TrackViewModel::page_pattern_bank(int direction) {
    app_.with_polyphonic([&](auto& s) {
        const auto* part = s.tracks->find(selected_);
        if (!part) return;
        if (pattern_bank_ < 0) {
            const auto it = std::find_if(part->patterns.begin(), part->patterns.end(), [&](const auto& p) { return p.id == part->selected; });
            pattern_bank_ = int(it - part->patterns.begin()) / 8;
        }
        const int last = (int(part->patterns.size()) - 1) / 8;
        const int current = std::min(pattern_bank_, last);
        pattern_bank_ = std::clamp(current + direction, 0, last);
        if (pattern_bank_ == current) return;
        s.tracks->find(selected_)->selected = part->patterns[pattern_bank_ * 8].id;
        step_ = 0;
    });
}

void TrackViewModel::steer(int key) {
    if (help_.visible) return;
    if (browser_ == Browser::NativeVoice) {
        native_picker_action({InputAction::Steer, key});
        return;
    }
    if (browsing()) {
        browser_action(key == 'f' ? "a" : key == 'x' ? "d" :
                       key == '\n' ? "enter" : key == 'z' || key == 'c' ? "f" : "", false);
        return;
    }
    if (page_ == Screen::TimeDrawer) {
        const int row = std::clamp(time_field_ / 3 + (key == 'x') - (key == 'f'), 0, 2);
        const int col = std::clamp(time_field_ % 3 + (key == 'c') - (key == 'z'), 0, 2);
        time_field_ = 3 * row + col;
        return;
    }
    if (page_ == Screen::Play) {
        if (play_focus_ != PlayFocus::Keys) {
            if (key == 'z' && seq_view_mode() != SeqViewMode::Drum) play_focus_ = PlayFocus::ScaleRoot;
            if (key == 'c') play_focus_ = PlayFocus::Velocity;
        }
        return;
    }
    if (page_ == Screen::Seq && seq_focus_ != SeqFocus::Grid) {
        if (seq_focus_ == SeqFocus::Parameter) {
            if (key == 'z' || key == 'c') {
                const auto& choices = sequence_properties(seq_view_mode());
                if (!choices.empty()) {
                    const auto it = std::find(choices.begin(), choices.end(), prop_target_);
                    const int idx = it == choices.end() ? 0 : int(it - choices.begin());
                    const int n = int(choices.size());
                    prop_target_ = choices[(idx + (key == 'c' ? 1 : n - 1)) % n];
                }
            } else if (key == 'x' || key == 'f') {
                seq_focus_ = SeqFocus::Grid;
            }
        } else {
            if (key == 'z') seq_focus_ = SeqFocus::Parameter;
            else if (key == 'x') seq_focus_ = SeqFocus::Grid;
        }
        return;
    }
    if (page_ == Screen::Pat && !second_pane_ && (key == 'f' || key == 'x')) {
        action(key == 'f' ? "pattern_up" : "pattern_down");
        return;
    }
    if (page_ == Screen::Auto) {
        if (key == 'z' || key == 'c') {
            if (second_pane_) action(key == 'z' ? "a" : "d");
            else step_auto_lane(key == 'z' ? -1 : 1);
        } else if (key == 'f' || key == 'x') {
            if (second_pane_) action(key == 'f' ? "a" : "d");
        }
        return;
    }
    if (page_ == Screen::Tracks) {
        action(key == 'f' || key == 'z' ? "prev_track" : "next_track");
        return;
    }
    if (page_ == Screen::Seq && (key == 'f' || key == 'x')) {
        app_.with_polyphonic([&](auto& s) {
            const int slot = lab_track_find(&s.seq.project, selected_);
            if (slot < 0) return;
            const auto& d = s.descriptor(slot);
            if (d.kind == TRACK_DRUM && d.voice_count) {
                lane_ = std::clamp(lane_ + (key == 'f' ? -1 : 1), 0, int(d.voice_count) - 1);
                cursor_pitch_ = d.voices[lane_].note;
            } else cursor_pitch_ = std::clamp(cursor_pitch_ + (key == 'f' ? 1 : -1), 0, 127);
        });
        return;
    }
    if (page_ == Screen::Mixer && (key == 'f' || key == 'x')) {
        mixer_prop_ = mixer_prop_ == PropTarget::Pan ? PropTarget::Level : PropTarget::Pan;
        return;
    }
    if (page_ == Screen::Eng || (page_ == Screen::RouteFx && second_pane_)) {
        if (key == 'f') action("f");
        else if (key == 'x') action("previous_field");
        return;
    }
    if (key == 'z' || key == 'c') action(key == 'z' ? "a" : "d");
    else if (page_ == Screen::Auto || page_ == Screen::RouteFx || page_ == Screen::Song)
        action("f", key == 'f');
}

void TrackViewModel::property(int key) {
    const bool coarse = key == 'k' || key == 'n';
    if (page_ == Screen::TimeDrawer) {
        adjust_time(time_field_, (key == 'b' || key == 'n' ? -1 : 1) * (coarse ? 10 : 1));
        return;
    }
    if (page_ == Screen::Auto) {
        if (second_pane_) action(key == 'b' || key == 'n' ? "7" : "8", coarse);
        return;
    }
    if (page_ == Screen::Pat && !second_pane_) {
        action(key == 'b' || key == 'n' ? "7" : "8", coarse);
        return;
    }
    const bool decrease = key == 'b' || (page_ == Screen::Seq ? key == 'n' : key == 'k');
    const int delta = decrease ? -1 : 1;
    if (page_ != Screen::Seq && page_ != Screen::Mixer) { action(delta < 0 ? "7" : "8", coarse); return; }
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot < 0) return;
        auto& track = s.seq.project.tracks[slot];
        const int amount = delta * (coarse ? 10 : 1);
        if (page_ == Screen::Mixer) {
            if (mixer_prop_ == PropTarget::Pan) {
                track.pan = std::clamp(track.pan + amount, -50, 50);
                ++s.seq.revision;
            } else lab_level(&s.seq, slot, std::clamp(track.level + amount, 0, 100));
            s.history.describe("Adjust mixer", "mix/" + std::to_string(track.id));
            return;
        }
        auto& part = s.tracks->parts[slot];
        auto& pattern = *part.find(part.selected);
        if (s.sample_pending() || s.track_transport.protects(pattern.id)) return;
        const auto first = unsigned(step_) * LAB_STEP;
        const auto& d = s.descriptor(slot);
        const bool drum = d.kind == TRACK_DRUM && d.voice_count;
        const int focus_pitch = drum ? d.voices[std::clamp(lane_, 0, int(d.voice_count) - 1)].note : cursor_pitch_;
        auto note = std::find_if(pattern.notes.begin(), pattern.notes.end(), [&](const auto& n) {
            return n.start / LAB_STEP == unsigned(step_) && n.pitch == focus_pitch;
        });
        if (note == pattern.notes.end() && !drum && part.voice == VoiceMode::Mono)
            note = std::find_if(pattern.notes.begin(), pattern.notes.end(), [&](const auto& n) { return n.start / LAB_STEP == unsigned(step_); });
        const auto& seq_cfg = app_.external_settings().seq;
        const int gate_div = std::clamp(coarse ? seq_cfg.gate_normal_div : seq_cfg.gate_fine_div, 1, 64);
        const int gate_delta = delta * std::max(1, int(LAB_STEP) / gate_div);
        const int micro_delta = delta * std::max(1, coarse ? seq_cfg.micro_normal_ticks : seq_cfg.micro_fine_ticks);
        const int min_gate = std::max(1, int(LAB_STEP) / std::clamp(seq_cfg.gate_fine_div, 1, 64));
        const bool update_sticky_existing = sticky_params_ == StickyParamsMode::Existing;
        const bool allow_sticky_new = sticky_params_ != StickyParamsMode::Off;
        if (note == pattern.notes.end()) {
            if (prop_target_ == PropTarget::Pitch || prop_target_ == PropTarget::Octave) {
                if (drum) lane_ = std::clamp(lane_ + delta, 0, int(d.voice_count) - 1);
                else cursor_pitch_ = std::clamp(cursor_pitch_ + delta * (coarse ? 12 : 1), 0, 127);
                return;
            }
            if (prop_target_ == PropTarget::Accent) { accent_ = delta > 0; return; }
            if (!allow_sticky_new) { seq_notice_ = "Sticky Parameters is Off"; return; }
            if (prop_target_ == PropTarget::Gate) {
                length_ = std::clamp(length_ + gate_delta, min_gate, int(pattern.duration() - first));
                s.set_dub_length(length_);
            } else if (prop_target_ == PropTarget::Velocity) {
                velocity_ = std::clamp(velocity_ + amount, 1, 127);
            } else if (prop_target_ == PropTarget::Probability) {
                probability_ = std::clamp(probability_ + amount, 0, 100);
            } else if (prop_target_ == PropTarget::Micro) {
                const int room = int(pattern.duration()) - int(first) - std::min(length_, int(pattern.duration() - first));
                micro_ = std::clamp(micro_ + micro_delta, 0, std::clamp(room, 0, int(LAB_STEP) - 1));
            }
            return;
        }
        switch (prop_target_) {
            case PropTarget::Gate: {
                const int next_gate = std::clamp(int(note->duration) + gate_delta, 1, int(pattern.duration() - note->start));
                if (update_sticky_existing) { length_ = next_gate; s.set_dub_length(length_); }
                if (note->duration == unsigned(next_gate)) return;
                note->duration = next_gate;
                break;
            }
            case PropTarget::Probability: {
                const int chance = std::clamp(int(note->probability) + amount, 0, 100);
                if (update_sticky_existing) probability_ = chance;
                if (chance == note->probability) return;
                note->probability = uint8_t(chance);
                break;
            }
            case PropTarget::Velocity: {
                const int next_vel = std::clamp(int(note->velocity) + amount, 1, 127);
                if (update_sticky_existing) velocity_ = next_vel;
                if (next_vel == note->velocity) return;
                note->velocity = uint8_t(next_vel);
                break;
            }
            case PropTarget::Pitch:
            case PropTarget::Octave: {
                if (drum) {
                    lane_ = std::clamp(lane_ + delta, 0, int(d.voice_count) - 1);
                    note->pitch = cursor_pitch_ = d.voices[lane_].note;
                } else {
                    const int change = delta * (coarse ? 12 : 1);
                    note->pitch = cursor_pitch_ = std::clamp(int(note->pitch) + change, 0, 127);
                }
                break;
            }
            case PropTarget::Slide: {
                const auto room = pattern.duration() - note->start;
                if (delta > 0 && room > LAB_STEP)
                    note->duration = std::min(room, std::max(note->duration, first + 2 * LAB_STEP - note->start));
                else if (delta < 0)
                    note->duration = std::min(note->duration, first + LAB_STEP - note->start);
                if (update_sticky_existing) { length_ = note->duration; s.set_dub_length(length_); }
                break;
            }
            case PropTarget::Accent: {
                const int next_vel = delta > 0 ? std::max(100, int(note->velocity)) : std::min(99, int(note->velocity));
                note->velocity = uint8_t(next_vel);
                if (update_sticky_existing) velocity_ = next_vel;
                break;
            }
            case PropTarget::Micro: {
                const int room = int(pattern.duration()) - int(first) - int(note->duration);
                const int next_micro = std::clamp(int(note->start - first) + micro_delta, 0,
                                                  std::clamp(room, 0, int(LAB_STEP) - 1));
                if (update_sticky_existing) micro_ = next_micro;
                if (note->start == first + unsigned(next_micro)) return;
                note->start = first + unsigned(next_micro);
                break;
            }
            default: return;
        }
        pattern.prepare();
        if (s.playing() && s.track_transport.cursor(slot).active == pattern.id)
            s.track_transport.refresh(*s.tracks, s.seq.project, slot);
        s.history.describe("Adjust note", "note/" + std::to_string(track.id) + "/" +
            std::to_string(pattern.id) + "/" + std::to_string(step_));
        ++s.seq.revision;
    });
}

void TrackViewModel::apply_seq_control(model::PropTarget target, bool is_relative, int delta, bool fine, float norm) {
    if (is_relative && delta == 0) return;
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot < 0 || !s.tracks) return;
        auto& track = s.seq.project.tracks[slot];
        auto& part = s.tracks->parts[slot];
        auto& pattern = *part.find(part.selected);
        if (s.sample_pending() || s.track_transport.protects(pattern.id)) return;
        const int cur_step = std::clamp(step_, 0, pattern.steps - 1);
        const auto first = unsigned(cur_step) * LAB_STEP;
        const auto& d = s.descriptor(slot);
        const bool drum = d.kind == TRACK_DRUM && d.voice_count;
        const int focus_pitch = drum ? d.voices[std::clamp(lane_, 0, int(d.voice_count) - 1)].note : cursor_pitch_;
        auto note = std::find_if(pattern.notes.begin(), pattern.notes.end(), [&](const auto& n) {
            return n.start / LAB_STEP == unsigned(cur_step) && n.pitch == focus_pitch;
        });
        if (note == pattern.notes.end() && !drum && part.voice == VoiceMode::Mono)
            note = std::find_if(pattern.notes.begin(), pattern.notes.end(), [&](const auto& n) {
                return n.start / LAB_STEP == unsigned(cur_step);
            });
        const auto& seq_cfg = app_.external_settings().seq;
        // Unit 8Encoder emits 2 raw counts per physical detent, so per-count delta is half the per-detent step.
        const int gate_div = std::clamp(fine ? seq_cfg.gate_fine_div : seq_cfg.gate_normal_div, 1, 64);
        const int gate_step_sz = std::max(1, int(LAB_STEP) / (gate_div * 2));
        const int min_gate = std::max(1, int(LAB_STEP) / std::clamp(seq_cfg.gate_fine_div, 1, 64));
        const int micro_step_sz = std::max(1, (fine ? seq_cfg.micro_fine_ticks : seq_cfg.micro_normal_ticks) / 2);
        const bool update_sticky_existing = sticky_params_ == StickyParamsMode::Existing;
        const bool allow_sticky_new = sticky_params_ != StickyParamsMode::Off;
        const float clamped_norm = std::clamp(norm, 0.0f, 1.0f);
        const uint32_t max_cc_gate = std::min<uint32_t>(pattern.duration() - first, 16u * LAB_STEP);

        if (note == pattern.notes.end()) {
            if (target == PropTarget::Pitch) {
                if (drum) {
                    const int max_lane = int(d.voice_count) - 1;
                    lane_ = is_relative ? std::clamp(lane_ + (delta > 0 ? 1 : -1), 0, max_lane)
                                        : std::clamp(int(std::lround(clamped_norm * float(max_lane))), 0, max_lane);
                } else {
                    cursor_pitch_ = is_relative ? std::clamp(cursor_pitch_ + delta, 0, 127)
                                                : std::clamp(int(std::lround(clamped_norm * 127.0f)), 0, 127);
                }
                return;
            }
            if (!allow_sticky_new) { seq_notice_ = "Sticky Parameters is Off"; return; }
            switch (target) {
                case PropTarget::Velocity:
                    velocity_ = is_relative
                        ? std::clamp(velocity_ + delta * (fine ? 1 : 4), 1, 127)
                        : std::clamp(1 + int(std::lround(clamped_norm * 126.0f)), 1, 127);
                    break;
                case PropTarget::Gate: {
                    length_ = is_relative
                        ? std::clamp(length_ + delta * gate_step_sz, min_gate, int(pattern.duration() - first))
                        : std::clamp(int(std::lround(float(min_gate) + clamped_norm * float(max_cc_gate - min_gate))),
                                     min_gate, int(pattern.duration() - first));
                    s.set_dub_length(length_);
                    break;
                }
                case PropTarget::Micro: {
                    const int room = int(pattern.duration()) - int(first) - std::min(length_, int(pattern.duration() - first));
                    const int limit = std::clamp(room, 0, int(LAB_STEP) - 1);
                    micro_ = is_relative
                        ? std::clamp(micro_ + delta * micro_step_sz, 0, limit)
                        : std::clamp(int(std::lround(clamped_norm * float(limit))), 0, limit);
                    break;
                }
                case PropTarget::Probability:
                    probability_ = is_relative
                        ? std::clamp(probability_ + delta * (fine ? 1 : 5), 0, 100)
                        : std::clamp(int(std::lround(clamped_norm * 100.0f)), 0, 100);
                    break;
                default: break;
            }
            return;
        }

        switch (target) {
            case PropTarget::Pitch:
                if (drum) {
                    const int max_lane = int(d.voice_count) - 1;
                    lane_ = is_relative ? std::clamp(lane_ + (delta > 0 ? 1 : -1), 0, max_lane)
                                        : std::clamp(int(std::lround(clamped_norm * float(max_lane))), 0, max_lane);
                    const uint8_t next_p = uint8_t(d.voices[lane_].note);
                    if (note->pitch == next_p) return;
                    note->pitch = cursor_pitch_ = next_p;
                } else {
                    const int next_p = is_relative ? std::clamp(int(note->pitch) + delta, 0, 127)
                                                   : std::clamp(int(std::lround(clamped_norm * 127.0f)), 0, 127);
                    if (note->pitch == uint8_t(next_p)) return;
                    note->pitch = cursor_pitch_ = uint8_t(next_p);
                }
                break;
            case PropTarget::Velocity: {
                const int next_v = is_relative
                    ? std::clamp(int(note->velocity) + delta * (fine ? 1 : 4), 1, 127)
                    : std::clamp(1 + int(std::lround(clamped_norm * 126.0f)), 1, 127);
                if (update_sticky_existing) velocity_ = next_v;
                if (note->velocity == uint8_t(next_v)) return;
                note->velocity = uint8_t(next_v);
                break;
            }
            case PropTarget::Gate: {
                const int max_g = int(pattern.duration() - note->start);
                const int cc_max = std::min(max_g, int(16u * LAB_STEP));
                const int next_g = is_relative
                    ? std::clamp(int(note->duration) + delta * gate_step_sz, 1, max_g)
                    : std::clamp(int(std::lround(float(min_gate) + clamped_norm * float(std::max(1, cc_max - min_gate)))),
                                 1, max_g);
                if (update_sticky_existing) { length_ = next_g; s.set_dub_length(length_); }
                if (note->duration == unsigned(next_g)) return;
                note->duration = uint32_t(next_g);
                break;
            }
            case PropTarget::Micro: {
                const int room = int(pattern.duration()) - int(first) - int(note->duration);
                const int limit = std::clamp(room, 0, int(LAB_STEP) - 1);
                const int next_m = is_relative
                    ? std::clamp(int(note->start - first) + delta * micro_step_sz, 0, limit)
                    : std::clamp(int(std::lround(clamped_norm * float(limit))), 0, limit);
                if (update_sticky_existing) micro_ = next_m;
                if (note->start == first + unsigned(next_m)) return;
                note->start = first + unsigned(next_m);
                break;
            }
            case PropTarget::Probability: {
                const int next_p = is_relative
                    ? std::clamp(int(note->probability) + delta * (fine ? 1 : 5), 0, 100)
                    : std::clamp(int(std::lround(clamped_norm * 100.0f)), 0, 100);
                if (update_sticky_existing) probability_ = next_p;
                if (note->probability == uint8_t(next_p)) return;
                note->probability = uint8_t(next_p);
                break;
            }
            default: return;
        }
        pattern.prepare();
        if (s.playing() && s.track_transport.cursor(slot).active == pattern.id)
            s.track_transport.refresh(*s.tracks, s.seq.project, slot);
        s.history.describe("Adjust note", "note/" + std::to_string(track.id) + "/" +
            std::to_string(pattern.id) + "/" + std::to_string(cur_step));
        ++s.seq.revision;
    });
}

bool TrackViewModel::apply_seq_param_text(std::string_view raw) {
    auto trim = [](std::string_view sv) {
        while (!sv.empty() && sv.front() == ' ') sv.remove_prefix(1);
        while (!sv.empty() && sv.back() == ' ') sv.remove_suffix(1);
        return sv;
    };
    const std::string_view text = trim(raw);
    auto parse_int = [](std::string_view sv, int& out) -> bool {
        if (sv.empty()) return false;
        bool neg = false;
        if (sv.front() == '+') sv.remove_prefix(1);
        else if (sv.front() == '-') { neg = true; sv.remove_prefix(1); }
        if (sv.empty()) return false;
        long v = 0;
        for (char c : sv) {
            if (c < '0' || c > '9') return false;
            v = v * 10 + (c - '0');
            if (v > 1000000) return false;
        }
        out = int(neg ? -v : v);
        return true;
    };
    auto parse_pitch = [&](std::string_view sv, int& out) -> bool {
        int n = 0;
        if (parse_int(sv, n)) {
            if (n < 0 || n > 127) return false;
            out = n;
            return true;
        }
        if (sv.size() < 2) return false;
        const char letter = char(std::toupper(static_cast<unsigned char>(sv[0])));
        int semi = -1;
        switch (letter) {
            case 'C': semi = 0; break;
            case 'D': semi = 2; break;
            case 'E': semi = 4; break;
            case 'F': semi = 5; break;
            case 'G': semi = 7; break;
            case 'A': semi = 9; break;
            case 'B': semi = 11; break;
            default: return false;
        }
        size_t pos = 1;
        if (pos < sv.size() && (sv[pos] == '#' || sv[pos] == 'b' || sv[pos] == 'B')) {
            semi += sv[pos] == '#' ? 1 : -1;
            ++pos;
        }
        int oct = 0;
        if (!parse_int(sv.substr(pos), oct)) return false;
        const int midi = (oct + 1) * 12 + semi;
        if (midi < 0 || midi > 127) return false;
        out = midi;
        return true;
    };

    bool ok = false;
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot < 0 || !s.tracks) return;
        auto& track = s.seq.project.tracks[slot];
        auto& part = s.tracks->parts[slot];
        auto& pattern = *part.find(part.selected);
        if (s.sample_pending() || s.track_transport.protects(pattern.id)) return;
        const int cur_step = std::clamp(step_, 0, pattern.steps - 1);
        const uint32_t first = unsigned(cur_step) * LAB_STEP;
        const auto& d = s.descriptor(slot);
        const bool drum = d.kind == TRACK_DRUM && d.voice_count;
        const int focus_pitch = drum ? d.voices[std::clamp(lane_, 0, int(d.voice_count) - 1)].note : cursor_pitch_;
        auto note = std::find_if(pattern.notes.begin(), pattern.notes.end(), [&](const auto& n) {
            return n.start / LAB_STEP == unsigned(cur_step) && n.pitch == focus_pitch;
        });
        if (note == pattern.notes.end() && !drum && part.voice == VoiceMode::Mono)
            note = std::find_if(pattern.notes.begin(), pattern.notes.end(), [&](const auto& n) {
                return n.start / LAB_STEP == unsigned(cur_step);
            });
        const bool update_sticky_existing = sticky_params_ == StickyParamsMode::Existing;
        const bool allow_sticky_new = sticky_params_ != StickyParamsMode::Off;
        bool mutated_note = false;

        switch (prop_target_) {
            case PropTarget::Gate: {
                if (text.empty()) return;
                std::string buf(text);
                char* end = nullptr;
                const double steps_val = std::strtod(buf.c_str(), &end);
                if (!end || *end != '\0' || !(steps_val > 0.0) || steps_val > 4096.0) return;
                const int ticks = std::max(1, int(std::lround(steps_val * double(LAB_STEP))));
                if (note == pattern.notes.end()) {
                    if (!allow_sticky_new) { seq_notice_ = "Sticky Parameters is Off"; ok = true; return; }
                    length_ = std::clamp(ticks, LAB_STEP / 32, int(pattern.duration() - first));
                    s.set_dub_length(length_);
                    ok = true;
                    return;
                }
                const int next_g = std::clamp(ticks, 1, int(pattern.duration() - note->start));
                if (update_sticky_existing) { length_ = next_g; s.set_dub_length(length_); }
                if (note->duration != unsigned(next_g)) { note->duration = uint32_t(next_g); mutated_note = true; }
                ok = true;
                break;
            }
            case PropTarget::Velocity: {
                int v = 0;
                if (!parse_int(text, v) || v < 1 || v > 127) return;
                if (note == pattern.notes.end()) {
                    if (!allow_sticky_new) { seq_notice_ = "Sticky Parameters is Off"; ok = true; return; }
                    velocity_ = v;
                    ok = true;
                    return;
                }
                if (update_sticky_existing) velocity_ = v;
                if (note->velocity != uint8_t(v)) { note->velocity = uint8_t(v); mutated_note = true; }
                ok = true;
                break;
            }
            case PropTarget::Micro: {
                std::string_view sv = text;
                if (!sv.empty() && sv.back() == '%') sv.remove_suffix(1);
                int pct = 0;
                if (!parse_int(sv, pct) || pct < 0 || pct > 99) return;
                const int ticks = pct * int(LAB_STEP) / 100;
                if (note == pattern.notes.end()) {
                    if (!allow_sticky_new) { seq_notice_ = "Sticky Parameters is Off"; ok = true; return; }
                    const int room = int(pattern.duration()) - int(first) - std::min(length_, int(pattern.duration() - first));
                    micro_ = std::clamp(ticks, 0, std::clamp(room, 0, int(LAB_STEP) - 1));
                    ok = true;
                    return;
                }
                const int room = int(pattern.duration()) - int(first) - int(note->duration);
                const int next_m = std::clamp(ticks, 0, std::clamp(room, 0, int(LAB_STEP) - 1));
                if (update_sticky_existing) micro_ = next_m;
                if (note->start != first + unsigned(next_m)) { note->start = first + unsigned(next_m); mutated_note = true; }
                ok = true;
                break;
            }
            case PropTarget::Probability: {
                std::string_view sv = text;
                if (!sv.empty() && sv.back() == '%') sv.remove_suffix(1);
                int pct = 0;
                if (!parse_int(sv, pct) || pct < 0 || pct > 100) return;
                if (note == pattern.notes.end()) {
                    if (!allow_sticky_new) { seq_notice_ = "Sticky Parameters is Off"; ok = true; return; }
                    probability_ = pct;
                    ok = true;
                    return;
                }
                if (update_sticky_existing) probability_ = pct;
                if (note->probability != uint8_t(pct)) { note->probability = uint8_t(pct); mutated_note = true; }
                ok = true;
                break;
            }
            case PropTarget::Pitch:
            case PropTarget::Octave: {
                if (drum) {
                    int chosen = -1;
                    int idx = 0;
                    if (parse_int(text, idx) && idx >= 1 && idx <= int(d.voice_count)) {
                        chosen = idx - 1;
                    } else if (!text.empty()) {
                        std::string needle(text);
                        std::transform(needle.begin(), needle.end(), needle.begin(),
                                       [](unsigned char c) { return char(std::tolower(c)); });
                        for (int i = 0; i < int(d.voice_count); ++i) {
                            std::string hay = s.drum_label(slot, i);
                            std::transform(hay.begin(), hay.end(), hay.begin(),
                                           [](unsigned char c) { return char(std::tolower(c)); });
                            if (hay.rfind(needle, 0) == 0) { chosen = i; break; }
                        }
                        if (chosen < 0) {
                            for (int i = 0; i < int(d.voice_count); ++i) {
                                std::string hay = s.drum_label(slot, i);
                                std::transform(hay.begin(), hay.end(), hay.begin(),
                                               [](unsigned char c) { return char(std::tolower(c)); });
                                if (hay.find(needle) != std::string::npos) { chosen = i; break; }
                            }
                        }
                    }
                    if (chosen < 0) return;
                    lane_ = chosen;
                    cursor_pitch_ = d.voices[lane_].note;
                    if (note != pattern.notes.end() && note->pitch != uint8_t(cursor_pitch_)) {
                        note->pitch = uint8_t(cursor_pitch_);
                        mutated_note = true;
                    }
                    ok = true;
                    break;
                }
                int midi = 0;
                if (!parse_pitch(text, midi)) return;
                cursor_pitch_ = midi;
                if (note != pattern.notes.end() && note->pitch != uint8_t(midi)) {
                    note->pitch = uint8_t(midi);
                    mutated_note = true;
                }
                ok = true;
                break;
            }
            case PropTarget::Slide: {
                std::string low(text);
                std::transform(low.begin(), low.end(), low.begin(),
                               [](unsigned char c) { return char(std::tolower(c)); });
                const bool cur_on = note != pattern.notes.end() ? (note->duration > LAB_STEP) : (length_ > LAB_STEP);
                bool turn_on = cur_on;
                if (low.empty()) turn_on = !cur_on;
                else if (low == "on" || low == "1" || low == "y" || low == "yes" || low == "t" || low == "true") turn_on = true;
                else if (low == "off" || low == "0" || low == "n" || low == "no" || low == "f" || low == "false") turn_on = false;
                else return;
                if (note == pattern.notes.end()) {
                    if (!allow_sticky_new) { seq_notice_ = "Sticky Parameters is Off"; ok = true; return; }
                    const int max_g = int(pattern.duration() - first);
                    length_ = turn_on ? std::min(max_g, int(2 * LAB_STEP)) : std::min(max_g, int(LAB_STEP));
                    s.set_dub_length(length_);
                    ok = true;
                    return;
                }
                const auto room = pattern.duration() - note->start;
                uint32_t next_g = note->duration;
                if (turn_on && room > LAB_STEP)
                    next_g = std::min(room, std::max(note->duration, first + 2 * LAB_STEP - note->start));
                else if (!turn_on)
                    next_g = std::min(note->duration, first + LAB_STEP - note->start);
                if (update_sticky_existing) { length_ = int(next_g); s.set_dub_length(length_); }
                if (note->duration != next_g) { note->duration = next_g; mutated_note = true; }
                ok = true;
                break;
            }
            default: return;
        }

        if (mutated_note) {
            pattern.prepare();
            if (s.playing() && s.track_transport.cursor(slot).active == pattern.id)
                s.track_transport.refresh(*s.tracks, s.seq.project, slot);
            s.history.describe("Set note parameter", "note/" + std::to_string(track.id) + "/" +
                std::to_string(pattern.id) + "/" + std::to_string(cur_step));
            ++s.seq.revision;
        }
    });
    return ok;
}

void TrackViewModel::adjust_time(int field, int delta) {
    const int direction = delta > 0 ? 1 : -1;
    time_mode_blocked_ = false;
    if (field == 4) {
        count_in_bars_ = (count_in_bars_ + direction + 3) % 3;
        app_.with_polyphonic([this](auto& s) { s.set_count_in(count_in_bars_); });
        return;
    }
    if (field == 5) {
        launch_quantize_ = static_cast<LaunchQuantize>((int(launch_quantize_) + direction + 3) % 3);
        if (launch_quantize_ != LaunchQuantize::Imm) last_quantized_ = launch_quantize_;
        return;
    }
    app_.with_polyphonic([&](auto& s) {
        auto& settings = s.seq.project;
        if (field == 3) {
            s.set_metronome(static_cast<MetronomeMode>((int(s.metronome()) + direction + 5) % 5));
            return;
        }
        if (field == 0) {
            const int bpm = std::clamp(settings.bpm + delta, 40, 240);
            if (bpm != settings.bpm) {
                s.history.describe("Adjust tempo", "performance/tempo");
                lab_tempo(&s.seq, bpm);
            }
            return;
        }
        if (field == 6) {
            constexpr int count = int(InputQuantize::ThirtySecond) + 1;
            const auto next = static_cast<InputQuantize>((int(s.tracks->input_quantize) + direction + count) % count);
            if (next != s.tracks->input_quantize) {
                s.tracks->input_quantize = next;
                s.history.describe("Project input quantize", "input_quantize/project");
                ++s.seq.revision;
            }
            return;
        }
        if (field == 8) {
            if (s.playing() || s.track_transport.taking() || s.track_transport.pending_take()) {
                time_mode_blocked_ = true;
                return;
            }
            s.tracks->song = !s.tracks->song;
            s.history.describe("Change transport mode");
            ++s.seq.revision;
            return;
        }
        const int slot = lab_track_find(&settings, selected_);
        if (slot < 0) return;
        if (field == 7) {
            constexpr int count = int(TrackInputQuantize::ThirtySecond) + 1;
            auto& part = s.tracks->parts[slot];
            const auto next = static_cast<TrackInputQuantize>((int(part.input_quantize) + direction + count) % count);
            if (next != part.input_quantize) {
                part.input_quantize = next;
                s.history.describe("Track input quantize", "input_quantize/" + std::to_string(selected_));
                ++s.seq.revision;
            }
            return;
        }
        const bool track_field = field == 2;
        auto& swing = track_field ? settings.tracks[slot].swing : settings.swing;
        // Track Inherit sits just below the lowest explicit swing value.
        const int next = std::clamp((swing ? swing : 49) + delta, track_field ? 49 : 50, 75);
        if ((next == 49 ? 0 : next) == swing) return;
        swing = next == 49 ? 0 : next;
        lab_swing(&s.seq);
        s.history.describe(track_field ? "Track swing" : "Song swing",
            track_field ? "swing/" + std::to_string(selected_) : "swing/song");
        ++s.seq.revision;
    });
}

void TrackViewModel::toggle_step() {
    const auto mode = seq_view_mode();
    if (mode == SeqViewMode::Mono) { action("audition_at"); return; }
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot < 0) return;
        auto& part = s.tracks->parts[slot];
        auto& pattern = *part.find(part.selected);
        if (s.sample_pending() || s.track_transport.protects(pattern.id)) return;
        const auto& kit = s.descriptor(slot);
        const bool drum = mode == SeqViewMode::Drum;
        if (part.engine.type == TrackType::Audio || (drum && !kit.voice_count)) return;
        const int pitch = drum ? kit.voices[std::clamp(lane_, 0, int(kit.voice_count) - 1)].note : cursor_pitch_;
        const bool existing = std::any_of(pattern.notes.begin(), pattern.notes.end(), [&](auto note) {
            return note.start / LAB_STEP == unsigned(step_) && note.pitch == pitch;
        });
        if (existing && !drum) {
            step_ = std::min(step_ + 1, pattern.steps - 1);
            return;
        }
        if (!existing && !s.tracks->content_room()) { status_ = "Project content capacity reached"; return; }
        const bool sticky_on = sticky_params_ != StickyParamsMode::Off;
        const int base_vel = sticky_on ? velocity_ : kDefaultVelocity;
        const int note_vel = drum && accent_ ? std::max(100, base_vel) : base_vel;
        const int gate = drum && !part.pcm_active ? 1 : (sticky_on ? length_ : kDefaultGate);
        if (!pattern.toggle(step_, pitch, note_vel, gate)) return;
        if (!existing && sticky_on && (micro_ > 0 || probability_ != 100)) {
            const auto it = std::find_if(pattern.notes.begin(), pattern.notes.end(), [&](const auto& n) {
                return n.start / LAB_STEP == unsigned(step_) && n.pitch == pitch;
            });
            if (it != pattern.notes.end()) {
                const uint32_t first = unsigned(step_) * LAB_STEP;
                const uint32_t room = pattern.duration() > first + it->duration ? pattern.duration() - first - it->duration : 0;
                const uint32_t clamped_micro = std::min<uint32_t>(unsigned(std::max(0, micro_)), std::min<uint32_t>(room, LAB_STEP - 1));
                it->start = first + clamped_micro;
                it->probability = uint8_t(std::clamp(probability_, 0, 100));
                pattern.prepare();
            }
        }
        if (!drum) step_ = std::min(step_ + 1, pattern.steps - 1);
        if (s.playing() && s.track_transport.cursor(slot).active == pattern.id)
            s.track_transport.refresh(*s.tracks, s.seq.project, slot);
        s.history.describe(drum ? "Toggle drum hit" : "Insert note");
        ++s.seq.revision;
    });
}

void TrackViewModel::softkey(int key) {
    if (page_ == Screen::Seq) {
        if (key == 4) {
            app_.with_polyphonic([&](auto& s) {
                const auto* part = s.tracks->find(selected_);
                if (part && part->engine.type != TrackType::Drums) {
                    const auto next = part->voice == VoiceMode::Mono ? VoiceMode::Poly : VoiceMode::Mono;
                    if (s.set_voice_mode(selected_, next))
                        prop_target_ = next == VoiceMode::Mono ? PropTarget::Pitch : PropTarget::Gate;
                    else status_ = "Voice mode cannot change now";
                }
            });
        } else if (key == 5) scope_edit('4');
        else if (key == 6) {
            const auto& choices = sequence_properties(seq_view_mode());
            auto next = std::find(choices.begin(), choices.end(), prop_target_);
            prop_target_ = next == choices.end() || ++next == choices.end() ? choices.front() : *next;
        } else if (key == 7) follow_ = !follow_;
        else if (key == 8) open_tools_chooser(Screen::Seq);
    } else if (page_ == Screen::Pat) {
        if (key == 4) action("n");
        if (key == 5) action("j");
        if (key == 6) action("halve");
        if (key == 7) {
            if (second_pane_) action("h");
            else second_pane_ = true;
        }
        if (key == 8) open_tools_chooser(Screen::Pat);
    } else if (page_ == Screen::Auto) {
        if (key == 4) open_auto_chooser();
        if (key == 5) action("write_automation");
        if (key == 6) action("resume_automation");
        if (key == 7) follow_ = !follow_;
        if (key == 8) toggle_auto_cc();
    } else if (page_ == Screen::TimeDrawer) {
        time_mode_blocked_ = false;
        if (key == 4) performance({InputAction::TapTempo, static_cast<int>(lv_tick_get())});
        if (key >= 5 && key <= 7) adjust_time(key - 2, 1);
        if (key == 8) app_.with_polyphonic([&](auto& s) {
            if (s.playing() || s.track_transport.taking() || s.track_transport.pending_take()) {
                time_mode_blocked_ = true;
                return;
            }
            s.tracks->song = !s.tracks->song;
            s.history.describe("Change transport mode");
            ++s.seq.revision;
        });
    } else if (page_ == Screen::Files) {
        files_softkey(key);
    } else if (page_ == Screen::Tracks || page_ == Screen::Mixer) {
        if (page_ == Screen::Tracks) {
            if (key == 4) action("n");
            if (key == 5) { action("copy"); action("paste"); }
            if (key == 6) action("mute");
            if (key == 7) action("solo");
            if (key == 8) second_pane_ = !second_pane_;
        } else {
            if (key == 4) action("mute");
            if (key == 5) action("solo");
            if (key == 6) mixer_prop_ = mixer_prop_ == PropTarget::Pan ? PropTarget::Level : PropTarget::Pan;
            if (key == 7) performance({InputAction::UnmuteAll});
            if (key == 8) input({InputAction::Project, 'r'});
        }
    } else if (page_ == Screen::Song) {
        constexpr std::string_view keys[] = {"h", "g", "p", "y"};
        if (key < 8) action(keys[key - 4]);
        else input({InputAction::Project, 'r'});
    } else if (page_ == Screen::Eng) {
        if (key == 4) action("b");
        if (key == 5) action("v");
        if (key == 6) show(Screen::RouteFx);
        if (key == 7) action("u");
        if (key == 8) show(Screen::RouteFx);
    } else if (page_ == Screen::Play) play_softkey(key);
}

bool TrackViewModel::setup_input(app::InputCommand command) {
    if (page_ != Screen::Setup || browsing() || confirming() || naming()) return false;
    if (!setup_draft_loaded_) setup_sync_draft();
    const auto cycle_string = [](std::string& value, const std::vector<std::string>& options, int delta) {
        if (options.empty()) return;
        const auto it = std::find(options.begin(), options.end(), value);
        const int idx = it == options.end() ? 0 : int(it - options.begin());
        const int next = (idx + (delta < 0 ? -1 : 1) + int(options.size())) % int(options.size());
        value = options[next];
    };
    const auto apply_audio = [&] {
        std::string err;
        if (!app_.apply_audio_settings(setup_draft_.usb_audio, setup_draft_.audio_sink, err)) {
            setup_draft_.usb_audio = app_.external_settings().usb_audio;
            setup_draft_.audio_sink = app_.external_settings().audio_sink;
            setup_notice_ = SetupNotice{err, SetupNotice::Error};
            return false;
        }
        setup_notice_ = SetupNotice{setup_draft_.usb_audio && !setup_draft_.audio_sink.empty()
            ? "Audio sink active" : "Default audio active", SetupNotice::Success};
        return true;
    };
    const auto apply_midi = [&](bool rescan_msg) {
        std::string err;
        if (!app_.apply_midi_settings(setup_draft_.midi_in, setup_draft_.source,
                                      setup_draft_.midi_out, setup_draft_.destination, err)) {
            const auto& cur = app_.external_settings();
            setup_draft_.midi_in = cur.midi_in;
            setup_draft_.source = cur.source;
            setup_draft_.midi_out = cur.midi_out;
            setup_draft_.destination = cur.destination;
            setup_notice_ = SetupNotice{err, SetupNotice::Error};
            return false;
        }
        if (rescan_msg) {
            const auto ext = app_.external_status();
            setup_notice_ = SetupNotice{"MIDI rescanned (" + std::to_string(ext.midi_ports.size()) + " ports)",
                                        SetupNotice::Success};
        }
        return true;
    };
    const auto apply_encoder = [&] {
        std::string err;
        if (!app_.apply_encoder_settings(setup_draft_.encoder, setup_draft_.encoder_bus, err)) {
            const auto& cur = app_.external_settings();
            setup_draft_.encoder = cur.encoder;
            setup_draft_.encoder_bus = cur.encoder_bus;
            setup_notice_ = SetupNotice{err, SetupNotice::Error};
            return false;
        }
        setup_notice_ = SetupNotice{setup_draft_.encoder ? "8Encoder enabled" : "8Encoder off", SetupNotice::Success};
        return true;
    };
    const auto save_config = [&] {
        std::string err;
        if (!app_.save_user_config(err)) {
            setup_notice_ = SetupNotice{err, SetupNotice::Error};
            return;
        }
        setup_notice_ = SetupNotice{"Saved ~/.0lab.conf", SetupNotice::Success};
    };
    const auto toggle_theme = [&] {
        app_.toggle_theme_selection();
        if (app_.theme_selection() == model::ThemeSelection::Default) {
            setup_notice_ = SetupNotice{"Theme: Default", SetupNotice::Success};
        } else if (app_.theme_fallback()) {
            setup_notice_ = SetupNotice{"Theme fallback: " + app_.theme_fallback_reason(), SetupNotice::Warning};
        } else {
            setup_notice_ = SetupNotice{"Theme: User", SetupNotice::Success};
        }
    };
    const auto adjust_row = [&](int delta) {
        const auto ext = app_.external_status();
        switch (setup_row_) {
            case 0:
                toggle_theme();
                break;
            case 1:
                setup_draft_.usb_audio = !setup_draft_.usb_audio;
                apply_audio();
                break;
            case 2: {
                std::vector<std::string> sinks{""};
                for (const auto& s : ext.audio_sinks)
                    if (std::find(sinks.begin(), sinks.end(), s) == sinks.end()) sinks.push_back(s);
                for (const auto& s : platform::PatternPlayback::available_sinks())
                    if (std::find(sinks.begin(), sinks.end(), s) == sinks.end()) sinks.push_back(s);
                if (!setup_draft_.audio_sink.empty() &&
                    std::find(sinks.begin(), sinks.end(), setup_draft_.audio_sink) == sinks.end())
                    sinks.push_back(setup_draft_.audio_sink);
                cycle_string(setup_draft_.audio_sink, sinks, delta);
                if (setup_draft_.usb_audio) apply_audio();
                break;
            }
            case 3:
                setup_draft_.midi_in = !setup_draft_.midi_in;
                apply_midi(false);
                break;
            case 4: {
                std::vector<std::string> ports{""};
                for (const auto& p : ext.midi_ports)
                    if (std::find(ports.begin(), ports.end(), p) == ports.end()) ports.push_back(p);
                if (!setup_draft_.source.empty() &&
                    std::find(ports.begin(), ports.end(), setup_draft_.source) == ports.end())
                    ports.push_back(setup_draft_.source);
                cycle_string(setup_draft_.source, ports, delta);
                apply_midi(false);
                break;
            }
            case 5:
                setup_draft_.midi_out = !setup_draft_.midi_out;
                apply_midi(false);
                break;
            case 6: {
                std::vector<std::string> ports{""};
                for (const auto& p : ext.midi_ports)
                    if (std::find(ports.begin(), ports.end(), p) == ports.end()) ports.push_back(p);
                if (!setup_draft_.destination.empty() &&
                    std::find(ports.begin(), ports.end(), setup_draft_.destination) == ports.end())
                    ports.push_back(setup_draft_.destination);
                cycle_string(setup_draft_.destination, ports, delta);
                apply_midi(false);
                break;
            }
            case 7:
                setup_draft_.encoder = !setup_draft_.encoder;
                apply_encoder();
                break;
            case 8: {
                std::vector<std::string> buses{"/dev/i2c-1", "/dev/i2c-0", "/dev/i2c-2", "/dev/i2c-3"};
                if (!setup_draft_.encoder_bus.empty() &&
                    std::find(buses.begin(), buses.end(), setup_draft_.encoder_bus) == buses.end())
                    buses.push_back(setup_draft_.encoder_bus);
                cycle_string(setup_draft_.encoder_bus, buses, delta);
                apply_encoder();
                break;
            }
            case 9: {
                setup_draft_.midi_learn_all_channels = !setup_draft_.midi_learn_all_channels;
                std::string err;
                app_.apply_learn_all_channels(setup_draft_.midi_learn_all_channels, false, err);
                setup_notice_ = SetupNotice{
                    setup_draft_.midi_learn_all_channels ? "Learn: All channels" : "Learn: Track channel",
                    SetupNotice::Success};
                break;
            }
            case 10:
                open_learn_manager();
                break;
            default: break;
        }
    };

    switch (command.action) {
        case InputAction::PageStep:
            setup_row_ = command.page_target(setup_row_, SetupView::kRowCount - 1, SetupView::kVisibleRows);
            return true;
        case InputAction::Steer:
            if (command.value == 'f') { setup_row_ = std::max(0, setup_row_ - 1); return true; }
            if (command.value == 'x') { setup_row_ = std::min(SetupView::kRowCount - 1, setup_row_ + 1); return true; }
            if (command.value == 'z' || command.value == 'c') { adjust_row(command.value == 'c' ? 1 : -1); return true; }
            return false;
        case InputAction::Pane:
            open_learn_manager();
            return true;
        case InputAction::Property:
            if (command.value == 'b' || command.value == 'n') { adjust_row(-1); return true; }
            if (command.value == 'm' || command.value == 'k') { adjust_row(1); return true; }
            return false;
        case InputAction::Edit:
            if (command.value == '\n') {
                if (setup_row_ == 7) open_i2c_devices();
                else if (setup_row_ == SetupView::kSeqSettings) open_seq_settings();
                else if (setup_row_ == SetupView::kMidiLog) midi_monitor_.visible = true;
                else if (setup_row_ == SetupView::kAbout) about_open_ = true;
                else adjust_row(1);
                return true;
            }
            return false;
        case InputAction::Softkey:
            if (command.value == 4) { midi_monitor_.visible = true; return true; }
            if (command.value == 5) { apply_audio(); return true; }
            if (command.value == 6) { apply_midi(true); return true; }
            if (command.value == 7) { save_config(); return true; }
            if (command.value == 8) {
                app_.revert_user_config();
                setup_sync_draft();
                setup_notice_ = SetupNotice{"Reverted unsaved setup", SetupNotice::Success};
                return true;
            }
            return false;
        case InputAction::Project:
            if (command.value == 's') { save_config(); return true; }
            return false;
        default:
            return false;
    }
}

void TrackViewModel::open_seq_settings() {
    if (!setup_draft_loaded_) setup_sync_draft();
    browser_ = Browser::SeqSettings;
    seq_settings_row_ = 0;
    seq_settings_notice_.clear();
}

bool TrackViewModel::seq_settings_input(app::InputCommand command) {
    if (browser_ != Browser::SeqSettings || confirming() || naming()) return false;
    if (!setup_draft_loaded_) setup_sync_draft();
    seq_settings_notice_.clear();

    const auto adjust = [&](int dir, bool fine) {
        static constexpr int kGateDivs[] = {64, 32, 16, 8, 4, 2, 1}; // small -> large
        const auto step_gate = [&](int& div) {
            int idx = 3; // default 1/8
            for (int i = 0; i < int(std::size(kGateDivs)); ++i) {
                if (kGateDivs[i] == div) { idx = i; break; }
            }
            idx = std::clamp(idx + (dir > 0 ? 1 : -1), 0, int(std::size(kGateDivs)) - 1);
            div = kGateDivs[idx];
        };
        auto& seq = setup_draft_.seq;
        switch (seq_settings_row_) {
            case 0: step_gate(seq.gate_normal_div); break;
            case 1: step_gate(seq.gate_fine_div); break;
            case 2:
                seq.micro_normal_ticks = std::clamp(seq.micro_normal_ticks + dir * (fine ? 60 : 240), 1, 12000);
                break;
            case 3:
                seq.micro_fine_ticks = std::clamp(seq.micro_fine_ticks + dir * (fine ? 10 : 60), 1, 6000);
                break;
            case 4:
                seq.step_entry_mode = seq.step_entry_mode == StepEntryMode::Step
                    ? StepEntryMode::Gate : StepEntryMode::Step;
                break;
        }
        app_.apply_seq_settings(seq);
    };

    const auto save_seq = [&] {
        std::string err;
        if (app_.save_user_config(err)) {
            setup_sync_draft();
            seq_settings_notice_ = "Saved ~/.0lab.conf";
            setup_notice_ = SetupNotice{"Saved ~/.0lab.conf", SetupNotice::Success};
        } else {
            seq_settings_notice_ = err.empty() ? "Save failed" : err;
            setup_notice_ = SetupNotice{seq_settings_notice_, SetupNotice::Error};
        }
    };

    switch (command.action) {
        case InputAction::Unwind:
            browser_ = Browser::None;
            return true;
        case InputAction::PageStep:
            seq_settings_row_ = command.page_target(seq_settings_row_, SeqSettingsView::kRowCount - 1, SeqSettingsView::kRowCount);
            return true;
        case InputAction::Steer:
            if (command.value == 'f') { seq_settings_row_ = std::max(0, seq_settings_row_ - 1); return true; }
            if (command.value == 'x') { seq_settings_row_ = std::min(SeqSettingsView::kRowCount - 1, seq_settings_row_ + 1); return true; }
            if (command.value == 'z' || command.value == 'c') { adjust(command.value == 'c' ? 1 : -1, false); return true; }
            if (command.value == '\n') { adjust(1, false); return true; }
            return true;
        case InputAction::Property:
            if (command.value == 'n') { adjust(-1, false); return true; }
            if (command.value == 'k') { adjust(1, false); return true; }
            if (command.value == 'b') { adjust(-1, true); return true; }
            if (command.value == 'm') { adjust(1, true); return true; }
            return true;
        case InputAction::Edit:
            if (command.value == '\n') { adjust(1, false); return true; }
            return true;
        case InputAction::Softkey:
            if (command.value == 7) { save_seq(); return true; }
            if (command.value == 8) {
                setup_draft_.seq = SeqSettings{};
                app_.apply_seq_settings(setup_draft_.seq);
                seq_settings_notice_ = "SEQ settings reset to defaults";
                return true;
            }
            return true;
        case InputAction::Project:
            if (command.value == 's') { save_seq(); return true; }
            return false;
        default:
            return false;
    }
}

bool TrackViewModel::adjust_track_transpose(PolyphonicSession& s, int slot, int delta) {
    if (!s.tracks || slot < 0 || slot >= LAB_TRACKS) return false;
    const auto& part = s.tracks->parts[slot];
    if (!part.owner) return false;
    if (part.engine.type == TrackType::Drums) {
        tracks_notice_ = "Drums cannot transpose";
        status_ = tracks_notice_;
        return false;
    }
    const int next = std::clamp(int(part.transpose) + delta, track_transpose_min, track_transpose_max);
    tracks_notice_.clear();
    if (next == part.transpose) return true;
    if (!s.set_track_transpose(part.owner, next)) return false;
    s.history.describe("Track transpose", "transpose/" + std::to_string(part.owner));
    status_ = "Transpose " + std::string(next > 0 ? "+" : "") + std::to_string(next) + " st";
    return true;
}

void TrackViewModel::tracks_add_chooser_input(int key) {
    if (!tracks_add_choice_) return;
    if (key == 'f') { *tracks_add_choice_ = std::max(0, *tracks_add_choice_ - 1); return; }
    if (key == 'x') { *tracks_add_choice_ = std::min(5, *tracks_add_choice_ + 1); return; }
    if (key != '\n') return;
    const int choice = *tracks_add_choice_;
    tracks_add_choice_.reset();
    tracks_notice_.clear();
    new_quantized_ = false;
    if (choice == 0) { prompt_ = Prompt::Synth; typed_.clear(); }
    else if (choice == 1) { prompt_ = Prompt::Drum; typed_.clear(); }
    else if (choice == 2) {
        ensure_lv2_catalog();
        browser_ = Browser::Add;
        plugin_index_ = 0;
        detail_offset_ = 0;
    } else if (choice == 3) { prompt_ = Prompt::Midi; typed_.clear(); }
    else if (choice == 4) { prompt_ = Prompt::Audio; typed_.clear(); }
    else if (choice == 5) { prompt_ = Prompt::Pcm; typed_.clear(); }
}

bool TrackViewModel::tracks_input(app::InputCommand command) {
    if (page_ != Screen::Tracks || browsing() || confirming() || naming() || help_.visible ||
        tracks_add_choice_) return false;
    const int key = command.value;

    const auto request_delete = [&] {
        app_.with_polyphonic([&](auto& s) {
            const auto& settings = s.seq.project;
            const int slot = lab_track_find(&settings, selected_);
            if (slot < 0) return;
            if (settings.track_count <= 1) {
                tracks_notice_ = "Cannot delete last track";
                status_ = tracks_notice_;
                return;
            }
            if (s.playing() || s.track_transport.taking() || s.track_transport.pending_take() || s.sample_pending()) {
                tracks_notice_ = "Stop before deleting track";
                status_ = tracks_notice_;
                return;
            }
            const auto& track = settings.tracks[slot];
            const auto& part = s.tracks->parts[slot];
            size_t notes = 0;
            for (const auto& pat : part.patterns) notes += pat.notes.size();
            const int pos = lab_track_position(&settings, slot);
            const auto owner = track.id;
            ask("Delete track",
                std::string(pos + 1 < 10 ? "T-0" : "T-") + std::to_string(pos + 1) + " " + track.name,
                std::to_string(part.patterns.size()) + " patterns, " + std::to_string(notes) +
                    " notes, routing and references lost",
                [this, owner, pos] {
                    app_.with_polyphonic([&](auto& session) {
                        const int current = lab_track_find(&session.seq.project, owner);
                        if (current < 0 || session.seq.project.track_count <= 1) return;
                        if (session.delete_track(current)) {
                            session.history.describe("Delete track");
                            const int next_pos = std::min(pos, int(session.seq.project.track_count) - 1);
                            const int next_slot = session.seq.project.order[next_pos];
                            select(session.seq.project, next_slot);
                            session.select_encoder_track(next_slot);
                            tracks_reorder_ = false;
                            tracks_notice_ = "Deleted track";
                            status_ = tracks_notice_;
                        }
                    });
                });
            dialog_.scope_label = "Track & all patterns";
        });
    };

    const auto duplicate_selected = [&] {
        app_.with_polyphonic([&](auto& s) {
            const int slot = lab_track_find(&s.seq.project, selected_);
            if (slot < 0) return;
            if (s.playing() || s.track_transport.taking() || s.track_transport.pending_take() || s.sample_pending()) {
                tracks_notice_ = "Stop before duplicating";
                status_ = tracks_notice_;
                return;
            }
            TrackClipboard copy_buf;
            std::string msg;
            TrackId pasted = 0;
            if (!copy_buf.copy(s, slot, ClipboardKind::Track, msg) ||
                !copy_buf.paste(s, slot, pasted, msg)) {
                tracks_notice_ = msg;
                status_ = msg;
                return;
            }
            s.history.describe("Duplicate track");
            const int added = lab_track_find(&s.seq.project, pasted);
            if (added >= 0) {
                select(s.seq.project, added);
                s.select_encoder_track(added);
            }
            tracks_notice_ = "Duplicated track";
            status_ = tracks_notice_;
        });
    };

    switch (command.action) {
        case InputAction::Unwind:
            tracks_notice_.clear();
            if (tracks_reorder_) tracks_reorder_ = false;
            else if (tracks_filter_focus_) tracks_filter_focus_ = false;
            else if (tracks_filter_ != TrackFilter::All) tracks_filter_ = TrackFilter::All;
            return true;
        case InputAction::Pane:
            tracks_reorder_ = false;
            tracks_filter_focus_ = !tracks_filter_focus_;
            tracks_notice_.clear();
            return true;
        case InputAction::Steer:
            tracks_notice_.clear();
            if (tracks_reorder_) {
                if (key == 'f' || key == 'x') {
                    app_.with_polyphonic([&](auto& s) {
                        if (s.move_track(selected_, key == 'f' ? -1 : 1))
                            s.history.describe("Move track");
                    });
                }
                return true;
            }
            if (key == 'z' || key == 'c') {
                const int cur = int(tracks_filter_);
                const int next = std::clamp(cur + (key == 'c' ? 1 : -1), 0, 5);
                if (next != cur) {
                    tracks_filter_ = static_cast<TrackFilter>(next);
                    app_.with_polyphonic([&](auto& s) {
                        const auto filtered = filtered_track_slots(s);
                        const int cur_slot = lab_track_find(&s.seq.project, selected_);
                        if (!filtered.empty() && std::find(filtered.begin(), filtered.end(), cur_slot) == filtered.end()) {
                            select(s.seq.project, filtered.front());
                            s.select_encoder_track(filtered.front());
                        }
                    });
                }
                return true;
            }
            if ((key == 'f' || key == 'x') && !tracks_filter_focus_) {
                app_.with_polyphonic([&](auto& s) {
                    const auto filtered = filtered_track_slots(s);
                    if (filtered.empty()) return;
                    const int cur_slot = lab_track_find(&s.seq.project, selected_);
                    auto it = std::find(filtered.begin(), filtered.end(), cur_slot);
                    const int idx = it == filtered.end() ? 0 : int(it - filtered.begin());
                    const int next = std::clamp(idx + (key == 'x' ? 1 : -1), 0, int(filtered.size()) - 1);
                    select(s.seq.project, filtered[next]);
                    s.select_encoder_track(filtered[next]);
                });
            }
            return true;
        case InputAction::PageStep:
            tracks_notice_.clear();
            if (tracks_reorder_) return true;
            app_.with_polyphonic([&](auto& s) {
                const auto filtered = filtered_track_slots(s);
                if (filtered.empty()) return;
                const int cur_slot = lab_track_find(&s.seq.project, selected_);
                auto it = std::find(filtered.begin(), filtered.end(), cur_slot);
                const int idx = it == filtered.end() ? 0 : int(it - filtered.begin());
                if (command.list_key()) {
                    const int target = command.page_target(idx, int(filtered.size()) - 1, TracksView::kRowsPerPage);
                    if (target != idx) {
                        select(s.seq.project, filtered[target]);
                        s.select_encoder_track(filtered[target]);
                    }
                    return;
                }
                const int cur_page = idx / TracksView::kRowsPerPage;
                const int last_page = (int(filtered.size()) - 1) / TracksView::kRowsPerPage;
                const int next_page = std::clamp(cur_page + key, 0, last_page);
                if (next_page == cur_page) return;
                const int target = std::min(next_page * TracksView::kRowsPerPage + idx % TracksView::kRowsPerPage,
                                            int(filtered.size()) - 1);
                select(s.seq.project, filtered[target]);
                s.select_encoder_track(filtered[target]);
            });
            return true;
        case InputAction::TrackStep:
            tracks_notice_.clear();
            action(key < 0 ? "prev_track" : "next_track");
            app_.inspect_polyphonic([&](const auto& s) {
                const auto filtered = filtered_track_slots(s);
                const int cur_slot = lab_track_find(&s.seq.project, selected_);
                if (std::find(filtered.begin(), filtered.end(), cur_slot) == filtered.end())
                    tracks_filter_ = TrackFilter::All;
            });
            return true;
        case InputAction::Property: {
            const int delta = key == 'k' ? 12 : key == 'n' ? -12 : key == 'm' ? 1 : -1;
            app_.with_polyphonic([&](auto& s) {
                const auto filtered = filtered_track_slots(s);
                const int slot = lab_track_find(&s.seq.project, selected_);
                if (slot < 0 || (!filtered.empty() && std::find(filtered.begin(), filtered.end(), slot) == filtered.end()))
                    return;
                if (filtered.empty()) return;
                adjust_track_transpose(s, slot, delta);
            });
            return true;
        }
        case InputAction::Edit:
            tracks_notice_.clear();
            if (key == '\n') {
                if (tracks_reorder_) { tracks_reorder_ = false; return true; }
                if (tracks_filter_focus_) { tracks_filter_focus_ = false; return true; }
                bool has_target = false;
                app_.inspect_polyphonic([&](const auto& s) {
                    const auto filtered = filtered_track_slots(s);
                    const int slot = lab_track_find(&s.seq.project, selected_);
                    has_target = !filtered.empty() && std::find(filtered.begin(), filtered.end(), slot) != filtered.end();
                });
                if (has_target) show(Screen::Seq);
                return true;
            }
            if (key == '\b' || key == 127) {
                request_delete();
                return true;
            }
            if (key == 'd') {
                duplicate_selected();
                return true;
            }
            return false;
        case InputAction::Softkey:
            tracks_notice_.clear();
            if (tracks_reorder_) {
                if (key == 4 || key == 5) {
                    app_.with_polyphonic([&](auto& s) {
                        if (s.move_track(selected_, key == 4 ? -1 : 1))
                            s.history.describe("Move track");
                    });
                } else if (key == 6) {
                    app_.inspect_polyphonic([&](const auto& s) {
                        const int slot = lab_track_find(&s.seq.project, selected_);
                        if (slot >= 0) {
                            prompt_ = Prompt::RenameTrack;
                            typed_ = s.seq.project.tracks[slot].name;
                        }
                    });
                } else if (key == 7) {
                    request_delete();
                } else if (key == 8) {
                    tracks_reorder_ = false;
                }
                return true;
            }
            if (key == 4) {
                app_.inspect_polyphonic([&](const auto& s) {
                    if (s.playing() || s.track_transport.taking() || s.track_transport.pending_take() || s.sample_pending()) {
                        tracks_notice_ = "Stop before adding track";
                        status_ = tracks_notice_;
                    } else if (s.seq.project.track_count >= LAB_TRACKS) {
                        tracks_notice_ = "Track limit reached";
                        status_ = tracks_notice_;
                    } else {
                        tracks_add_choice_ = 0;
                    }
                });
                return true;
            }
            if (key == 5) { duplicate_selected(); return true; }
            if (key == 6) { action("mute"); return true; }
            if (key == 7) { action("solo"); return true; }
            if (key == 8) {
                bool can_order = false;
                app_.inspect_polyphonic([&](const auto& s) {
                    can_order = s.seq.project.track_count > 0;
                });
                if (can_order) {
                    tracks_filter_ = TrackFilter::All;
                    tracks_filter_focus_ = false;
                    tracks_reorder_ = true;
                }
                return true;
            }
            return false;
        default:
            return false;
    }
}

bool TrackViewModel::mixer_input(app::InputCommand command) {
    if (page_ != Screen::Mixer || browsing() || confirming() || naming()) return false;
    const int key = command.value;
    switch (command.action) {
        case InputAction::Steer:
            if (key == 'z' || key == 'c') {
                if (second_pane_) return true;
                app_.with_polyphonic([&](auto& s) {
                    const auto& settings = s.seq.project;
                    if (settings.track_count <= 0) return;
                    const int slot = lab_track_find(&settings, selected_);
                    if (slot < 0) return;
                    const int cur = lab_track_position(&settings, slot);
                    const int next = std::clamp(cur + (key == 'c' ? 1 : -1), 0, settings.track_count - 1);
                    if (next == cur) return;
                    const int target = settings.order[next];
                    select(settings, target);
                    s.select_encoder_track(target);
                });
                return true;
            }
            if (key == 'f' || key == 'x') {
                if (second_pane_) {
                    if (key == 'x') second_pane_ = false;
                    return true;
                }
                mixer_prop_ = mixer_prop_ == PropTarget::Pan ? PropTarget::Level : PropTarget::Pan;
                return true;
            }
            return false;
        case InputAction::Property: {
            if (second_pane_) {
                if (key != 'b' && key != 'm' && key != 'k' && key != 'n') return true;
                const bool coarse = key == 'k' || key == 'n';
                const int delta = (key == 'k' || key == 'm') ? 1 : -1;
                const int amount = delta * (coarse ? 5 : 1);
                app_.with_polyphonic([&](auto& s) {
                    if (!s.tracks) return;
                    const int next = std::clamp(s.tracks->master_level + amount,
                                                track_master_level_min, track_master_level_max);
                    if (next == s.tracks->master_level) return;
                    s.tracks->master_level = next;
                    ++s.seq.revision;
                    s.history.describe("Adjust master level", "master/lvl");
                });
                return true;
            }
            const bool coarse = key == 'k' || key == 'n';
            const int delta = (key == 'k' || key == 'm') ? 1 : -1;
            const int amount = delta * (coarse ? 10 : 1);
            app_.with_polyphonic([&](auto& s) {
                const int slot = lab_track_find(&s.seq.project, selected_);
                if (slot < 0) return;
                auto& track = s.seq.project.tracks[slot];
                if (mixer_prop_ == PropTarget::Pan) {
                    const int next = std::clamp(track.pan + amount, -50, 50);
                    if (next == track.pan) return;
                    track.pan = next;
                    ++s.seq.revision;
                    s.history.describe("Adjust mixer pan", "mix/pan/" + std::to_string(track.id));
                } else {
                    const int next = std::clamp(track.level + amount, 0, 100);
                    if (next == track.level) return;
                    lab_level(&s.seq, slot, next);
                    s.history.describe("Adjust mixer level", "mix/lvl/" + std::to_string(track.id));
                }
            });
            return true;
        }
        case InputAction::PageStep:
            if (command.edge()) return true;
            action(key < 0 ? "prev_bank" : "next_bank");
            return true;
        case InputAction::Pane:
            second_pane_ = !second_pane_;
            return true;
        case InputAction::Edit:
            if (second_pane_ && (key == '\n' || key == '\b' || key == 127)) {
                app_.with_polyphonic([](auto& s) { s.reset_clip_count(); });
                status_ = "Clip counter reset";
                return true;
            }
            return false;
        case InputAction::Softkey:
            if (key == 4) action("mute");
            else if (key == 5) action("solo");
            else if (key == 6) {
                mixer_prop_ = mixer_prop_ == PropTarget::Pan ? PropTarget::Level : PropTarget::Pan;
                second_pane_ = false;
            } else if (key == 7) performance({InputAction::UnmuteAll});
            else if (key == 8) input({InputAction::Project, 'r'});
            return true;
        case InputAction::Unwind:
            if (second_pane_) {
                second_pane_ = false;
                return true;
            }
            return false;
        default:
            return false;
    }
}

bool TrackViewModel::song_input(app::InputCommand command) {
    if (page_ != Screen::Song || browsing() || confirming() || naming()) return false;
    const int key = command.value;
    const auto sync_scroll = [this](int total) {
        if (total <= 0) {
            section_ = 0;
            song_scroll_ = 0;
            return;
        }
        section_ = std::clamp(section_, 0, total - 1);
        song_scroll_ = std::clamp(song_scroll_, 0, std::max(0, total - SongView::kVisibleRows));
        if (section_ < song_scroll_) song_scroll_ = section_;
        if (section_ >= song_scroll_ + SongView::kVisibleRows)
            song_scroll_ = section_ - SongView::kVisibleRows + 1;
    };
    const auto can_edit = [](const PolyphonicSession& s) {
        return !s.playing() && !s.track_transport.taking() && !s.track_transport.pending_take() && !s.sample_pending();
    };
    const auto request_delete_section = [this, &can_edit, &sync_scroll] {
        bool editable = false;
        int idx = -1, total = 0;
        std::string name;
        size_t assigned_count = 0;
        app_.inspect_polyphonic([&](const auto& s) {
            editable = can_edit(s);
            total = int(s.tracks->sections.size());
            if (!editable || total <= 0) return;
            idx = std::clamp(section_, 0, total - 1);
            name = s.tracks->sections[idx].name;
            assigned_count = s.tracks->sections[idx].assignments.size();
        });
        if (!editable) {
            song_notice_ = status_ = "Stop before editing song";
            return;
        }
        if (idx < 0) return;
        ask("Delete song section", name,
            std::to_string(assigned_count) + " track assignments removed",
            [this, idx, can_edit, sync_scroll] {
                app_.with_polyphonic([&](auto& s) {
                    if (!can_edit(s) || idx < 0 || idx >= int(s.tracks->sections.size())) return;
                    s.tracks->sections.erase(s.tracks->sections.begin() + idx);
                    sync_scroll(int(s.tracks->sections.size()));
                    s.history.describe("Delete song section");
                    ++s.seq.revision;
                    song_notice_ = status_ = "Deleted section";
                });
            });
        dialog_.scope_label = "Section " + std::to_string(idx + 1) + "/" + std::to_string(total);
    };

    switch (command.action) {
        case InputAction::Steer:
            song_notice_.clear();
            if (key == 'f' || key == 'x') {
                app_.inspect_polyphonic([&](const auto& s) {
                    const int total = int(s.tracks->sections.size());
                    if (total <= 0) { sync_scroll(0); return; }
                    section_ = std::clamp(section_ + (key == 'x' ? 1 : -1), 0, total - 1);
                    sync_scroll(total);
                });
                return true;
            }
            if (key == 'z' || key == 'c') {
                if (song_header_focus_) {
                    song_header_field_ = key == 'c' ? 1 : 0;
                    return true;
                }
                app_.with_polyphonic([&](auto& s) {
                    const auto& settings = s.seq.project;
                    if (settings.track_count <= 0) return;
                    const int slot = lab_track_find(&settings, selected_);
                    if (slot < 0) return;
                    const int cur = lab_track_position(&settings, slot);
                    const int next = std::clamp(cur + (key == 'c' ? 1 : -1), 0, settings.track_count - 1);
                    if (next == cur) return;
                    const int target = settings.order[next];
                    select(settings, target);
                    s.select_encoder_track(target);
                });
                return true;
            }
            return false;
        case InputAction::PageStep:
            if (command.list_key()) {
                app_.inspect_polyphonic([&](const auto& s) {
                    if (!s.tracks) return;
                    const int count = int(s.tracks->sections.size());
                    section_ = command.page_target(section_, count - 1, SongView::kVisibleRows);
                    sync_scroll(count);
                });
                song_header_focus_ = false;
                return true;
            }
            song_notice_.clear();
            action(key < 0 ? "prev_bank" : "next_bank");
            return true;
        case InputAction::Pane:
            song_notice_.clear();
            song_header_focus_ = !song_header_focus_;
            return true;
        case InputAction::Unwind:
            if (song_header_focus_) {
                song_header_focus_ = false;
                song_notice_.clear();
                return true;
            }
            return false;
        case InputAction::Property: {
            song_notice_.clear();
            const bool coarse = key == 'k' || key == 'n';
            const int delta = (key == 'k' || key == 'm') ? 1 : -1;
            app_.with_polyphonic([&](auto& s) {
                if (!can_edit(s)) { song_notice_ = status_ = "Stop before editing song"; return; }
                auto& p = *s.tracks;
                if (p.sections.empty()) return;
                sync_scroll(int(p.sections.size()));
                auto& sec = p.sections[section_];
                if (song_header_focus_) {
                    if (song_header_field_ == 0) {
                        const int next = std::clamp(sec.steps + delta * (coarse ? 16 : 1), 1, track_steps_max);
                        if (next == sec.steps) return;
                        sec.steps = next;
                        s.history.describe("Edit section length", "song/len/" + std::to_string(section_));
                        ++s.seq.revision;
                    } else {
                        const int next = std::clamp(sec.repeats + delta * (coarse ? 4 : 1), 1, int(LAB_REPEATS));
                        if (next == sec.repeats) return;
                        sec.repeats = next;
                        s.history.describe("Edit section repeats", "song/rep/" + std::to_string(section_));
                        ++s.seq.revision;
                    }
                    return;
                }
                const auto* part = p.find(selected_);
                if (!part || part->patterns.empty()) return;
                SectionMode mode = SectionMode::Stop;
                PatternId assigned = 0;
                for (const auto& a : sec.assignments) {
                    if (a.track == selected_) { mode = a.mode; assigned = a.pattern; break; }
                }
                if (mode == SectionMode::Pattern) {
                    int idx = 0;
                    for (size_t i = 0; i < part->patterns.size(); ++i)
                        if (part->patterns[i].id == assigned) { idx = int(i); break; }
                    const int next = std::clamp(idx + delta * (coarse ? 4 : 1), 0, int(part->patterns.size()) - 1);
                    if (next == idx) return;
                    if (p.section_assignment(section_, {selected_, SectionMode::Pattern, part->patterns[next].id})) {
                        s.history.describe("Set section pattern",
                            "song/pat/" + std::to_string(section_) + "/" + std::to_string(selected_));
                        ++s.seq.revision;
                    }
                } else if (mode == SectionMode::Stop) {
                    if (p.section_assignment(section_, {selected_, SectionMode::Pattern, part->selected})) {
                        s.history.describe("Set section pattern",
                            "song/pat/" + std::to_string(section_) + "/" + std::to_string(selected_));
                        ++s.seq.revision;
                    }
                } else {
                    song_notice_ = "Enter cycles rule; 5 ASN sets pat";
                }
            });
            return true;
        }
        case InputAction::Edit:
            song_notice_.clear();
            if (key == '\n') {
                if (song_header_focus_) {
                    int launch_idx = -1;
                    std::string blocked;
                    app_.inspect_polyphonic([&](const auto& s) {
                        if (s.playing()) blocked = "Stop before launching section";
                        else if (!s.tracks->song) blocked = "Enable SNG mode (6 MOD)";
                        else if (s.tracks->sections.empty()) blocked = "Add a section first (4 +SCT)";
                        else launch_idx = std::clamp(section_, 0, int(s.tracks->sections.size()) - 1);
                    });
                    if (!blocked.empty()) {
                        song_notice_ = status_ = blocked;
                    } else if (launch_idx >= 0 && !app_.start_polyphonic_entry(launch_idx)) {
                        song_notice_ = status_ = "Cannot start section";
                    }
                    return true;
                }
                app_.with_polyphonic([&](auto& s) {
                    if (!can_edit(s)) { song_notice_ = status_ = "Stop before editing song"; return; }
                    auto& p = *s.tracks;
                    if (p.sections.empty()) { song_notice_ = status_ = "Add a section first (4 +SCT)"; return; }
                    sync_scroll(int(p.sections.size()));
                    const auto* part = p.find(selected_);
                    if (!part) return;
                    auto mode = SectionMode::Stop;
                    for (const auto& a : p.sections[section_].assignments)
                        if (a.track == selected_) { mode = a.mode; break; }
                    mode = static_cast<SectionMode>((int(mode) + 1) % 4);
                    if (mode == SectionMode::Chain && part->chain.empty()) mode = SectionMode::Continue;
                    const PatternId pat = mode == SectionMode::Pattern ? part->selected : 0;
                    if (p.section_assignment(section_, {selected_, mode, pat})) {
                        s.history.describe("Cycle section rule");
                        ++s.seq.revision;
                        if (mode == SectionMode::Continue && section_continue_silent(p, section_, selected_))
                            song_notice_ = "Warn: Continue after silent cell";
                    }
                });
                return true;
            }
            if (key == '\b' || key == 127) {
                if (song_header_focus_) {
                    request_delete_section();
                    return true;
                }
                app_.with_polyphonic([&](auto& s) {
                    if (!can_edit(s)) { song_notice_ = status_ = "Stop before editing song"; return; }
                    auto& p = *s.tracks;
                    if (p.sections.empty()) return;
                    sync_scroll(int(p.sections.size()));
                    SectionMode mode = SectionMode::Stop;
                    for (const auto& a : p.sections[section_].assignments)
                        if (a.track == selected_) { mode = a.mode; break; }
                    if (mode == SectionMode::Stop) return;
                    if (p.section_assignment(section_, {selected_, SectionMode::Stop, 0})) {
                        s.history.describe("Clear section cell");
                        ++s.seq.revision;
                    }
                });
                return true;
            }
            if (key == 'd' && song_header_focus_) {
                app_.with_polyphonic([&](auto& s) {
                    if (!can_edit(s)) { song_notice_ = status_ = "Stop before editing song"; return; }
                    auto& p = *s.tracks;
                    if (p.sections.empty()) return;
                    if (p.sections.size() >= LAB_ENTRIES) { song_notice_ = status_ = "Section limit reached"; return; }
                    sync_scroll(int(p.sections.size()));
                    SongSection copy = p.sections[section_];
                    std::string next_name = copy.name.substr(0, 10) + " 2";
                    if (!track_name_valid(next_name)) next_name = "Sec " + std::to_string(p.sections.size() + 1);
                    copy.name = std::move(next_name);
                    const int insert_pos = section_ + 1;
                    p.sections.insert(p.sections.begin() + insert_pos, std::move(copy));
                    section_ = insert_pos;
                    sync_scroll(int(p.sections.size()));
                    s.history.describe("Duplicate song section");
                    ++s.seq.revision;
                });
                return true;
            }
            return false;
        case InputAction::Softkey:
            song_notice_.clear();
            if (key == 4) {
                app_.with_polyphonic([&](auto& s) {
                    if (!can_edit(s)) { song_notice_ = status_ = "Stop before editing song"; return; }
                    auto& p = *s.tracks;
                    if (p.sections.size() >= LAB_ENTRIES) { song_notice_ = status_ = "Section limit reached"; return; }
                    const int insert_pos = p.sections.empty() ? 0 :
                        std::clamp(section_, 0, int(p.sections.size()) - 1) + 1;
                    std::string name = "Section " + std::to_string(p.sections.size() + 1);
                    if (!track_name_valid(name)) name = "Sec " + std::to_string(p.sections.size() + 1);
                    p.sections.insert(p.sections.begin() + insert_pos, {std::move(name), 64, 1, {}});
                    section_ = insert_pos;
                    sync_scroll(int(p.sections.size()));
                    s.history.describe("Add song section");
                    ++s.seq.revision;
                });
                return true;
            }
            if (key == 5) {
                if (song_header_focus_) {
                    app_.inspect_polyphonic([&](const auto& s) {
                        if (!can_edit(s)) { song_notice_ = status_ = "Stop before editing song"; return; }
                        if (s.tracks->sections.empty()) { song_notice_ = status_ = "No section selected"; return; }
                        const int idx = std::clamp(section_, 0, int(s.tracks->sections.size()) - 1);
                        section_ = idx;
                        prompt_ = Prompt::RenameSection;
                        typed_ = s.tracks->sections[idx].name;
                        text_cursor_ = typed_.size();
                    });
                    return true;
                }
                app_.with_polyphonic([&](auto& s) {
                    if (!can_edit(s)) { song_notice_ = status_ = "Stop before editing song"; return; }
                    auto& p = *s.tracks;
                    if (p.sections.empty()) { song_notice_ = status_ = "Add a section first (4 +SCT)"; return; }
                    sync_scroll(int(p.sections.size()));
                    const auto* part = p.find(selected_);
                    if (!part) return;
                    if (p.section_assignment(section_, {selected_, SectionMode::Pattern, part->selected})) {
                        s.history.describe("Assign section pattern");
                        ++s.seq.revision;
                    }
                });
                return true;
            }
            if (key == 6) {
                app_.with_polyphonic([&](auto& s) {
                    if (!can_edit(s)) { song_notice_ = status_ = "Stop before changing mode"; return; }
                    s.tracks->song = !s.tracks->song;
                    s.history.describe("Toggle song mode");
                    ++s.seq.revision;
                });
                return true;
            }
            if (key == 7) {
                app_.with_polyphonic([&](auto& s) {
                    if (!can_edit(s)) { song_notice_ = status_ = "Stop before editing song"; return; }
                    s.tracks->loop = !s.tracks->loop;
                    s.history.describe("Toggle song loop");
                    ++s.seq.revision;
                });
                return true;
            }
            if (key == 8) {
                if (song_header_focus_) {
                    request_delete_section();
                    return true;
                }
                const bool was_rec = app_.recording_active();
                input({InputAction::Project, 'r'});
                if (!was_rec && !app_.recording_active() && !status_.empty()) song_notice_ = status_;
                return true;
            }
            return false;
        default:
            return false;
    }
}

void TrackViewModel::play_softkey(int key) {
    if (key <= 5 && seq_view_mode() == SeqViewMode::Drum) return;
    switch (key) {
        case 4:
        case 5:
            app_.with_polyphonic([key](auto& s) {
                auto& keyboard = s.tracks->keyboard;
                if (key == 4) keyboard.scale = static_cast<PlayScale>((int(keyboard.scale) + 1) % std::size(play_scales));
                else keyboard.root = (keyboard.root + 1) % pitch_names.size();
                s.history.describe(key == 4 ? "Change keyboard scale" : "Change keyboard key");
                ++s.seq.revision;
            });
            break;
        case 6:
            if (play_latch_) release_play_keys(true);
            else play_latch_ = true;
            break;
        case 7: {
            constexpr int velocities[]{16, 32, 48, 64, 80, 95, 112, 127};
            const auto next = std::upper_bound(std::begin(velocities), std::end(velocities), musical_velocity());
            velocity_ = next == std::end(velocities) ? velocities[0] : *next;
            accent_ = false;
            break;
        }
        case 8: play_meters_ = !play_meters_; break;
    }
}

void TrackViewModel::change_octave(int delta) {
    app_.with_polyphonic([delta](auto& s) {
        auto& octave = s.tracks->keyboard.octave;
        const int next = std::clamp(octave + delta, 0, KeyboardSettings::max_octave);
        if (next == octave) return;
        octave = next;
        s.history.describe("Change keyboard octave");
        ++s.seq.revision;
    });
}

void TrackViewModel::music_softkey(int key) {
    if (key == 6) music('n', true);
    else if (key == 7) shift_compact_ = !shift_compact_;
    else play_softkey(key == 8 ? 7 : key);
}

void TrackViewModel::open_scale_picker() {
    if (seq_view_mode() == SeqViewMode::Drum) return;
    app_.inspect_polyphonic([&](const auto& s) {
        if (!s.tracks) return;
        const auto& keyboard = s.tracks->keyboard;
        scale_picker_ = ScalePicker{1, keyboard.root, int(keyboard.scale)};
    });
}

void TrackViewModel::scale_picker_input(int key) {
    if (!scale_picker_) return;
    auto& picker = *scale_picker_;
    if (key == 'z') { picker.column = 0; return; }
    if (key == 'c') { picker.column = 1; return; }
    if (key == 'f' || key == 'x') {
        const int delta = key == 'x' ? 1 : -1;
        if (picker.column == 0)
            picker.root = std::clamp(picker.root + delta, 0, int(pitch_names.size()) - 1);
        else
            picker.scale = std::clamp(picker.scale + delta, 0, int(std::size(play_scales)) - 1);
        return;
    }
    if (key != '\n') return;
    const int root = picker.root;
    const auto scale = static_cast<PlayScale>(picker.scale);
    scale_picker_.reset();
    app_.with_polyphonic([root, scale](auto& s) {
        if (!s.tracks) return;
        auto& keyboard = s.tracks->keyboard;
        if (keyboard.root == root && keyboard.scale == scale) return;
        keyboard.root = root;
        keyboard.scale = scale;
        s.history.describe("Change keyboard scale");
        ++s.seq.revision;
    });
}

void TrackViewModel::step_poly_zoom(int delta) {
    if (seq_view_mode() != SeqViewMode::Poly) return;
    const int current = int(poly_zoom_);
    const int next = std::clamp(current + delta, int(PolyZoom::Quarter), int(PolyZoom::Quad));
    poly_zoom_ = static_cast<PolyZoom>(next);
    status_ = std::string("Zoom ") + poly_zoom_label(poly_zoom_);
}

void TrackViewModel::open_transpose_pattern() {
    app_.with_polyphonic([&](auto& s) {
        const auto* part = s.tracks ? s.tracks->find(selected_) : nullptr;
        if (!part) return;
        if (part->engine.type == TrackType::Drums) {
            status_ = seq_notice_ = "Drums cannot transpose";
            return;
        }
        const auto* pattern = part->find(part->selected);
        if (!pattern) return;
        if (s.sample_pending() || s.track_transport.protects(pattern->id)) {
            status_ = seq_notice_ = "Pattern busy";
            return;
        }
        confirm_pattern(selected_, *pattern, PatternAction::Transpose);
    });
}

std::string TrackViewModel::sticky_params_label() const {
    return sticky_params_ == StickyParamsMode::Off ? "Off"
        : sticky_params_ == StickyParamsMode::Existing ? "Existing" : "New";
}

void TrackViewModel::open_tools_chooser(Screen screen) {
    const auto mode = seq_view_mode();
    const bool drum = mode == SeqViewMode::Drum;
    ToolsChooser chooser;
    chooser.screen = screen;
    chooser.title = screen == Screen::Pat ? "PAT TOOLS" : "SEQ TOOLS";
    if (screen == Screen::Seq && mode == SeqViewMode::Poly) {
        const int cur = int(poly_zoom_);
        if (cur > int(PolyZoom::Quarter)) {
            const auto target = static_cast<PolyZoom>(cur - 1);
            chooser.items.push_back({ToolAction::ZoomOut,
                std::string("Zoom Out (") + poly_zoom_label(poly_zoom_) + " -> " + poly_zoom_label(target) + ")"});
        } else {
            chooser.items.push_back({ToolAction::ZoomOut, "Zoom Out (min 0.25x)"});
        }
        if (cur < int(PolyZoom::Quad)) {
            const auto target = static_cast<PolyZoom>(cur + 1);
            chooser.items.push_back({ToolAction::ZoomIn,
                std::string("Zoom In (") + poly_zoom_label(poly_zoom_) + " -> " + poly_zoom_label(target) + ")"});
        } else {
            chooser.items.push_back({ToolAction::ZoomIn, "Zoom In (max 4x)"});
        }
        chooser.items.push_back({ToolAction::ZoomReset, "Zoom 1x (Default)"});
    }
    if (screen == Screen::Pat) {
        chooser.items.push_back({ToolAction::Clear, "Clear Pattern..."});
        chooser.items.push_back({ToolAction::Transpose, drum ? "Transpose (Drums N/A)" : "Transpose Pattern..."});
        chooser.items.push_back({ToolAction::Double, "Double Pattern (2x)"});
        chooser.items.push_back({ToolAction::Halve, "Halve Pattern (1/2x)"});
        chooser.items.push_back({ToolAction::Quantize, "Quantize Pattern..."});
        chooser.items.push_back({ToolAction::RotateLeft, "Rotate Left (-1 step)"});
        chooser.items.push_back({ToolAction::RotateRight, "Rotate Right (+1 step)"});
        chooser.items.push_back({ToolAction::StickyParams, "Sticky Parameters: " + sticky_params_label()});
        chooser.items.push_back({ToolAction::CopySettings, "Copy Settings (" + copy_settings_.summary() + ")..."});
    } else {
        chooser.items.push_back({ToolAction::Transpose, drum ? "Transpose (Drums N/A)" : "Transpose Pattern..."});
        chooser.items.push_back({ToolAction::Clear, "Clear Range..."});
        chooser.items.push_back({ToolAction::Double, "Double Pattern (2x)"});
        chooser.items.push_back({ToolAction::Halve, "Halve Pattern (1/2x)"});
        chooser.items.push_back({ToolAction::RotateLeft, "Rotate Left (-1 step)"});
        chooser.items.push_back({ToolAction::RotateRight, "Rotate Right (+1 step)"});
        chooser.items.push_back({ToolAction::StickyParams, "Sticky Parameters: " + sticky_params_label()});
        chooser.items.push_back({ToolAction::CopySettings, "Copy Settings (" + copy_settings_.summary() + ")..."});
    }
    tools_chooser_ = std::move(chooser);
}

void TrackViewModel::copy_settings_input(int key) {
    if (!copy_settings_dialog_) return;
    auto& dlg = *copy_settings_dialog_;
    if (key == 'f' || key == 'x') {
        dlg.row = std::clamp(dlg.row + (key == 'x' ? 1 : -1), 0, 7);
        return;
    }
    if (key != '\n') return;
    switch (dlg.row) {
        case 0: dlg.draft.pitch = !dlg.draft.pitch; break;
        case 1: dlg.draft.gate = !dlg.draft.gate; break;
        case 2: dlg.draft.velocity = !dlg.draft.velocity; break;
        case 3: dlg.draft.probability = !dlg.draft.probability; break;
        case 4: dlg.draft.micro = !dlg.draft.micro; break;
        case 5: // All
            copy_settings_ = {true, true, true, true, true};
            copy_settings_dialog_.reset();
            status_ = seq_notice_ = "Copy Settings: All";
            break;
        case 6: // OK
            if (!dlg.draft.any()) {
                status_ = seq_notice_ = "Select at least one property";
                return;
            }
            copy_settings_ = dlg.draft;
            copy_settings_dialog_.reset();
            status_ = seq_notice_ = "Copy Settings: " + copy_settings_.summary();
            break;
        case 7: // Cancel
            copy_settings_dialog_.reset();
            status_ = seq_notice_ = "Copy Settings unchanged";
            break;
    }
}

void TrackViewModel::double_pattern() {
    app_.with_polyphonic([&](auto& s) {
        if (const auto* part = s.tracks ? s.tracks->find(selected_) : nullptr)
            s.edit_track_pattern(selected_, part->selected, PatternAction::Double, status_);
    });
}

void TrackViewModel::halve_pattern() {
    app_.with_polyphonic([&](auto& s) {
        if (const auto* part = s.tracks ? s.tracks->find(selected_) : nullptr)
            if (const auto* pattern = part->find(part->selected))
                confirm_pattern(selected_, *pattern, PatternAction::Halve);
    });
}

void TrackViewModel::tools_chooser_input(int key) {
    if (!tools_chooser_) return;
    auto& chooser = *tools_chooser_;
    if (key == 'f' || key == 'x') {
        chooser.row = std::clamp(chooser.row + (key == 'x' ? 1 : -1), 0, int(chooser.items.size()) - 1);
        return;
    }
    if (key != '\n') return;
    const auto& item = chooser.items[chooser.row];
    const auto tool = item.action;
    const auto parameter = item.parameter;
    const auto origin = chooser.screen;
    if (tool == ToolAction::StickyParams) {
        sticky_params_ = sticky_params_ == StickyParamsMode::New ? StickyParamsMode::Existing
            : sticky_params_ == StickyParamsMode::Existing ? StickyParamsMode::Off
            : StickyParamsMode::New;
        chooser.items[chooser.row].label = "Sticky Parameters: " + sticky_params_label();
        status_ = seq_notice_ = "Sticky Parameters: " + sticky_params_label();
        return;
    }
    tools_chooser_.reset();
    switch (tool) {
        case ToolAction::CopySettings:
            copy_settings_dialog_ = CopySettingsDialog{copy_settings_, 0};
            break;
        case ToolAction::Parameter: prop_target_ = parameter; break;
        case ToolAction::ZoomOut: step_poly_zoom(-1); break;
        case ToolAction::ZoomIn: step_poly_zoom(1); break;
        case ToolAction::ZoomReset:
            if (seq_view_mode() == SeqViewMode::Poly) {
                poly_zoom_ = PolyZoom::Normal;
                status_ = "Zoom 1x";
            }
            break;
        case ToolAction::Transpose:
            open_transpose_pattern();
            break;
        case ToolAction::Clear:
            if (origin == Screen::Seq && scope_ != Scope::None) delete_seq(true);
            else app_.with_polyphonic([&](auto& s) {
                if (const auto* part = s.tracks ? s.tracks->find(selected_) : nullptr)
                    if (const auto* pattern = part->find(part->selected))
                        confirm_pattern(selected_, *pattern, PatternAction::Clear);
            });
            break;
        case ToolAction::Double:
            double_pattern();
            break;
        case ToolAction::Halve:
            halve_pattern();
            break;
        case ToolAction::Quantize:
            app_.with_polyphonic([&](auto& s) {
                if (const auto* part = s.tracks ? s.tracks->find(selected_) : nullptr)
                    if (const auto* pattern = part->find(part->selected))
                        confirm_pattern(selected_, *pattern, PatternAction::Quantize);
            });
            break;
        case ToolAction::RotateLeft:
        case ToolAction::RotateRight:
            app_.with_polyphonic([&](auto& s) {
                const int slot = lab_track_find(&s.seq.project, selected_);
                if (slot < 0) return;
                auto& part = s.tracks->parts[slot];
                auto& pattern = *part.find(part.selected);
                if (s.sample_pending() || s.track_transport.protects(pattern.id)) {
                    status_ = seq_notice_ = "Pattern busy";
                    return;
                }
                pattern.rotate(tool == ToolAction::RotateRight ? 1 : -1);
                if (s.playing() && s.track_transport.cursor(slot).active == pattern.id)
                    s.track_transport.refresh(*s.tracks, s.seq.project, slot);
                s.history.describe("Rotate pattern");
                ++s.seq.revision;
            });
            break;
    }
}

void TrackViewModel::music(int key, bool shifted) {
    if (page_ == Screen::Play && play_focus_ != PlayFocus::Keys && !shifted) {
        if (key == 'z' || key == 'c') { steer(key); return; }
        if (key == '\n') {
            if (play_focus_ == PlayFocus::ScaleRoot) open_scale_picker();
            else {
                prompt_ = Prompt::PlayVelocity;
                typed_.clear();
                text_cursor_ = 0;
            }
            return;
        }
    }
    if (key == 'x') accent_ = !accent_;
    else if (key == 'n') chord_stack_ = !chord_stack_;
    else if (key == 'v' || key == 'b') change_octave(key == 'v' ? -1 : 1);
    else if (key == 'z' || key == 'c' || key == '\b') {
        app_.with_polyphonic([&](auto& s) {
            const auto* part = s.tracks->find(selected_);
            if (!part) return;
            const auto& pattern = *part->find(part->selected);
            const auto start = unsigned(step_) * LAB_STEP;
            if (key == '\b') {
                const PatternRange range{start, start + LAB_STEP, true, false};
                if (pattern_counts(pattern, range).notes) {
                    confirm_pattern(selected_, pattern, PatternAction::Clear, 1);
                    dialog_.range = range;
                }
            } else step_ = std::clamp(step_ + (key == 'z' ? -1 : 1), 0, pattern.steps - 1);
        });
    } else if (key == '\n') {
        if (shifted && page_ == Screen::Seq && !browsing() && !confirming() && !naming()) {
            app_.with_polyphonic([&](auto& s) {
                const int slot = lab_track_find(&s.seq.project, selected_);
                if (slot < 0 || !s.tracks) return;
                const auto& d = s.descriptor(slot);
                const auto& part = s.tracks->parts[slot];
                const auto& pattern = *part.find(part.selected);
                int repeat_pitch = -1;
                if (last_shift_pitch_ && last_shift_track_ == selected_) {
                    repeat_pitch = *last_shift_pitch_;
                } else if (step_ > 0) {
                    const unsigned prev_step = unsigned(step_ - 1);
                    for (auto it = pattern.notes.rbegin(); it != pattern.notes.rend(); ++it) {
                        if (it->start / LAB_STEP == prev_step) { repeat_pitch = it->pitch; break; }
                    }
                }
                if (repeat_pitch < 0) {
                    repeat_pitch = (d.kind == TRACK_DRUM && d.voice_count)
                        ? d.voices[std::clamp(lane_, 0, int(d.voice_count) - 1)].note
                        : cursor_pitch_;
                }
                const int vel = musical_velocity();
                enter_step_note(s, slot, repeat_pitch, vel, false);
            });
        } else {
            action("audition_at");
        }
    }
    else if (key == 'm') {
        app_.with_polyphonic([&](auto& s) {
            const int slot = lab_track_find(&s.seq.project, selected_);
            if (slot < 0) return;
            auto& part = s.tracks->parts[slot];
            auto& pattern = *part.find(part.selected);
            if (s.sample_pending() || s.track_transport.protects(pattern.id)) return;
            bool changed = false;
            for (auto& n : pattern.notes) {
                if (n.start / LAB_STEP != unsigned(step_) || n.start + n.duration == pattern.duration()) continue;
                n.duration = std::min(n.duration + LAB_STEP, pattern.duration() - n.start);
                changed = true;
            }
            if (changed) {
                pattern.prepare();
                if (s.playing() && s.track_transport.cursor(slot).active == pattern.id)
                    s.track_transport.refresh(*s.tracks, s.seq.project, slot);
                s.history.describe("Tie step");
                ++s.seq.revision;
            }
        });
    }
}

void TrackViewModel::input(app::InputCommand command) {
    const auto eng_owner = body_screen() == Screen::Eng ? selected_ : TrackId{};
    const bool was_play = page_ == Screen::Play;
    dispatch_input(command);
    if (was_play && page_ != Screen::Play) {
        release_play_keys(false);
        play_focus_ = PlayFocus::Keys;
        scale_picker_.reset();
    }
    if (eng_owner && (body_screen() != Screen::Eng || selected_ != eng_owner))
        app_.with_polyphonic([&](auto& session) { session.leave_eng(eng_owner); });
}

void TrackViewModel::dispatch_input(app::InputCommand command) {
    if (command.action == InputAction::PageStep && confirming() && !help_.visible) {
        if (!dialog_.base_values.empty())
            dialog_.base_offset = command.page_target(dialog_.base_offset, int(dialog_.base_values.size()) - 3, 3);
        return;
    }
    if (about_open_ && !confirming()) {
        switch (command.action) {
            case InputAction::Unwind:
                about_open_ = false;
                return;
            case InputAction::Project:
                if (command.value != 'r' && command.value != 'z' && command.value != 'y') return;
                break;
            case InputAction::Transport:
            case InputAction::Dub:
            case InputAction::Take:
            case InputAction::Reset:
            case InputAction::Panic:
            case InputAction::QuitRequested:
            case InputAction::NoteUp:
                break;
            case InputAction::TrackMute:
            case InputAction::PadMute:
                if (command.mute_phase != app::MutePhase::Finish && command.mute_phase != app::MutePhase::Restore)
                    return;
                break;
            default: return;
        }
    }
    if (help_input(command)) return;
    if (midi_monitor_input(command)) return;
    if (file_overlay_input(command)) return;
    const bool monitor_performance = midi_monitor_.visible &&
        (command.action == InputAction::Transport || command.action == InputAction::Dub || command.action == InputAction::Take);
    if (command.action != InputAction::NoteUp && command.action != InputAction::System)
        seq_notice_.clear();
    if (command.action == InputAction::Project && command.value == 'p' && !naming() && !confirming()) {
        open_patch_manager();
        return;
    }
    if (!monitor_performance && (plugin_category_ || native_category_ || auto_chooser_ || tracks_add_choice_ || tools_chooser_ || copy_settings_dialog_ || scale_picker_)) {
        const auto close = [this] {
            plugin_category_.reset();
            native_category_.reset();
            auto_chooser_.reset();
            tracks_add_choice_.reset();
            tools_chooser_.reset();
            copy_settings_dialog_.reset();
            scale_picker_.reset();
        };
        switch (command.action) {
            case InputAction::PageStep:
                if (scale_picker_) {
                    auto& picker = *scale_picker_;
                    int& row = picker.column ? picker.scale : picker.root;
                    row = command.page_target(row, int(picker.column ? std::size(play_scales) : pitch_names.size()) - 1, 7);
                } else if (copy_settings_dialog_) {
                    copy_settings_dialog_->row = command.page_target(copy_settings_dialog_->row, 7, ControlChooserView::rows);
                } else if (tools_chooser_) {
                    auto& list = *tools_chooser_;
                    list.row = command.page_target(list.row, int(list.items.size()) - 1, ControlChooserView::rows);
                } else if (auto_chooser_) {
                    auto& list = *auto_chooser_;
                    list.row = command.page_target(list.row, int(list.rows.size()) - 1, ControlChooserView::rows);
                } else if (tracks_add_choice_) *tracks_add_choice_ = command.page_target(*tracks_add_choice_, 5, 6);
                else native_eng_input(command);
                return;
            case InputAction::Steer:
                if (scale_picker_) scale_picker_input(command.value);
                else if (copy_settings_dialog_) copy_settings_input(command.value);
                else if (tools_chooser_) tools_chooser_input(command.value);
                else if (auto_chooser_) auto_chooser_input(command.value);
                else if (tracks_add_choice_) tracks_add_chooser_input(command.value);
                else if (!native_eng_input(command)) close();
                return;
            case InputAction::Edit:
                if (copy_settings_dialog_ && command.value == '\n') { copy_settings_input('\n'); return; }
                if (tracks_add_choice_ && command.value == '\n') { tracks_add_chooser_input('\n'); return; }
                return;
            case InputAction::Unwind: close(); return;
            case InputAction::Panic:
            case InputAction::Reset:
            case InputAction::QuitRequested: close(); break;
            case InputAction::Transport: break;
            case InputAction::NoteUp:
            case InputAction::System: break;
            case InputAction::TrackMute:
            case InputAction::PadMute:
                if (command.mute_phase == app::MutePhase::Finish || command.mute_phase == app::MutePhase::Restore)
                    break;
                return;
            default: return;
        }
    }
    if (command.action == InputAction::Transport) {
        app_.toggle_playback();
        return;
    }
    if (command.action == InputAction::Project && (command.value == 'z' || command.value == 'y')) {
        if (led_picker_.visible) {
            led_picker_.visible = false;
            app_.with_polyphonic([](auto& s) { s.clear_i2c_led_preview(); });
        }
        source_picker_.visible = false;
        if (!performance_history(command.value == 'y')) action(command.value == 'y' ? "redo" : "undo");
        return;
    }
    if (command.action == InputAction::Unwind && app_.wav_audition().active()) {
        app_.wav_audition().stop();
        file_notice_ = "Audition stopped";
        return;
    }
    if (command.action == InputAction::MapManager && !confirming() && !naming()) {
        if (browser_ == Browser::LearnManager) {
            if (led_picker_.visible) {
                led_picker_.visible = false;
                app_.with_polyphonic([](auto& s) { s.clear_i2c_led_preview(); });
            }
            source_picker_.visible = false;
            browser_ = Browser::None;
            learn_manager_.notice.clear();
        } else {
            help_.visible = false;
            midi_monitor_.visible = false;
            tools_chooser_.reset();
            copy_settings_dialog_.reset();
            auto_chooser_.reset();
            scale_picker_.reset();
            open_learn_manager();
        }
        return;
    }
    if (!monitor_performance && (patch_manager_input(command) || learn_manager_input(command) || i2c_devices_input(command) || seq_settings_input(command) || eng_browser_input(command) || fx_input(command))) return;
    const bool browser_project_shortcut = command.action == InputAction::Project &&
        (((browser_ == Browser::LearnManager || browser_ == Browser::I2cDevices) && command.value == 's') ||
         (browser_ == Browser::PatchManager && command.value == 'o'));
    if (command.action == InputAction::PageStep && !confirming() && !naming()) {
        if (browser_ == Browser::NativeVoice) {
            native_picker_action(command);
            return;
        }
        if (browser_ == Browser::Add) {
            const auto& plugins = instrument::lv2_instruments();
            plugin_index_ = command.page_target(plugin_index_, int(plugins.size()) - 1, 1);
            detail_offset_ = 0;
            return;
        }
    }
    if (browsing() && !browser_project_shortcut &&
        (command.action == InputAction::Project || command.action == InputAction::Pane ||
         command.action == InputAction::PageStep)) return;
    if (files_input(command) || setup_input(command) || tracks_input(command) || mixer_input(command) || song_input(command) || routing_input(command) || native_eng_input(command)) return;
    const int key = command.value;
    const char ch = static_cast<char>(key);
    const auto literal = std::string_view(&ch, 1);
    switch (command.action) {
        case InputAction::Reset: release_all(); break;
        case InputAction::Panic:
            app_.wav_audition().stop();
            if (page_ == Screen::TimeDrawer) show(panel_underlay_);
            held_ = {};
            play_latch_ = false;
            dialog_ = {};
            prompt_ = Prompt::None;
            browser_ = Browser::None;
            file_picker_.reset();
            midi_import_.reset();
            fx_notice_ = routing_notice_ = "PANIC - ALL SOUND OFF";
            routing_cc_ = false;
            help_.visible = overdub_ = false;
            app_.with_polyphonic([](auto& s) { s.panic(); });
            app_.set_playing(false);
            status_ = file_notice_ = "PANIC - ALL SOUND OFF";
            break;
        case InputAction::QuitRequested:
            app_.wav_audition().stop();
            discard_or("Quit 0lab", [this] { app_.request_quit(); });
            break;
        case InputAction::Unwind:
            if (browsing()) browser_ = Browser::None;
            else if (help_.visible) help_.visible = false;
            else if (panel_open()) show(panel_underlay_);
            else if (scope_ != app::Scope::None) { scope_ = app::Scope::None; range_ = {}; }
            else if (seq_focus_ != SeqFocus::Grid) seq_focus_ = SeqFocus::Grid;
            else if (second_pane_) second_pane_ = false;
            else show(page_ == Screen::Seq ? Screen::Tracks : page_ == Screen::Tracks ? Screen::Tracks : Screen::Seq);
            break;
        case InputAction::Confirm: confirm_key(key == 27 ? "esc" : key == '\n' ? "enter" : literal); break;
        case InputAction::Text:
            if (!command.argument) name_key(key == LV_KEY_PREV ? '\t' : key);
            break;
        case InputAction::Screen:
            if (browser_ == Browser::PatchManager) {
                browser_ = Browser::None;
                // A drawer already open underneath Patch Manager is the destination.
                if (panel_open() && command.screen == page_) break;
            } else if (command.screen == Screen::Auto && page_ == Screen::Eng && command.argument == 0) {
                auto_from_engine();
                break;
            }
            if (!panel_open() || command.screen != panel_underlay_) {
                if (command.screen == Screen::Eng) second_pane_ = false;
                if (command.screen == Screen::RouteFx) fx_page_ = 0;
            }
            show(command.screen);
            break;
        case InputAction::PreviousScreen:
            show(panel_open() ? panel_underlay_ : previous_screen_);
            break;
        case InputAction::Go:
            select_pattern(key, command.pattern, !key);
            if (command.argument) show(command.screen);
            break;
        case InputAction::ScopeChanged: scope_ = static_cast<Scope>(key); range_ = {}; break;
        case InputAction::ScopeEdit: scope_edit(key); break;
        case InputAction::PatternTool:
            if ((page_ == Screen::Seq && seq_focus_ == SeqFocus::Grid) || page_ == Screen::Pat) {
                if (key == 'd') double_pattern();
                else if (key == 'h') halve_pattern();
            }
            break;
        case InputAction::TrackStep: action(key < 0 ? "prev_track" : "next_track"); break;
        case InputAction::PageStep:
            if (page_ == Screen::Seq && seq_focus_ == SeqFocus::Grid && command.list_key() &&
                seq_view_mode() == SeqViewMode::Drum) {
                app_.inspect_polyphonic([&](const auto& s) {
                    const int slot = lab_track_find(&s.seq.project, selected_);
                    if (slot < 0) return;
                    const auto& kit = s.descriptor(slot);
                    if (!kit.voice_count) return;
                    lane_ = command.page_target(lane_, kit.voice_count - 1, int(SequencerView{}.drums.size()));
                    cursor_pitch_ = kit.voices[lane_].note;
                });
                break;
            }
            if (page_ == Screen::Pat && second_pane_ && command.list_key()) {
                app_.inspect_polyphonic([&](const auto& s) {
                    const auto* part = s.tracks ? s.tracks->find(selected_) : nullptr;
                    if (part) chain_ = command.page_target(chain_, int(part->chain.size()) - 1, 5);
                });
                break;
            }
            if (command.edge()) break;
            if (page_ == Screen::Play) {
                if (seq_view_mode() != SeqViewMode::Drum) change_octave(key);
            }
            else if (page_ == Screen::Seq || page_ == Screen::Auto) action("s", key < 0);
            else if (page_ == Screen::Pat && !second_pane_) page_pattern_bank(key);
            else if (page_ == Screen::Pat || page_ == Screen::Song) app_.inspect_polyphonic([&](const auto& s) {
                const auto* part = s.tracks->find(selected_);
                if (!part) return;
                if (page_ == Screen::Pat)
                    chain_ = std::clamp(chain_ + key, 0, std::max(0, int(part->chain.size()) - 1));
                else section_ = std::clamp(section_ + key, 0, std::max(0, int(s.tracks->sections.size()) - 1));
            });
            else if (page_ == Screen::Tracks || page_ == Screen::Mixer) action(key < 0 ? "prev_bank" : "next_bank");
            break;
        case InputAction::Softkey:
            softkey(key);
            break;
        case InputAction::BarEdge:
            app_.inspect_polyphonic([&](const auto& s) {
                const auto* part = s.tracks ? s.tracks->find(selected_) : nullptr;
                const auto* pattern = part ? part->find(part->selected) : nullptr;
                if (!pattern) return;
                const int first = step_ / LAB_STEPS * LAB_STEPS;
                step_ = key < 0 ? first : std::min(first + LAB_STEPS - 1, pattern->steps - 1);
            });
            break;
        case InputAction::PitchPage:
            if (seq_view_mode() == SeqViewMode::Poly)
                cursor_pitch_ = std::clamp(cursor_pitch_ + key, 0, 127);
            else if (command.argument) action("s", key > 0);
            break;
        case InputAction::Zoom:
            step_poly_zoom(key);
            break;
        case InputAction::ClearOptions: delete_seq(true); break;
        case InputAction::Steer: steer(key); break;
        case InputAction::Property: property(key); break;
        case InputAction::Pane:
            if (page_ == Screen::TimeDrawer) time_field_ = (time_field_ + 3) % 9;
            else if (page_ == Screen::Seq) {
                seq_focus_ = seq_focus_ == SeqFocus::Grid ? SeqFocus::Parameter
                    : seq_focus_ == SeqFocus::Parameter ? SeqFocus::Bar : SeqFocus::Grid;
            }
            else if (page_ == Screen::Play) {
                if (play_focus_ != PlayFocus::Keys) play_focus_ = PlayFocus::Keys;
                else play_focus_ = seq_view_mode() == SeqViewMode::Drum ? PlayFocus::Velocity : PlayFocus::ScaleRoot;
            }
            else if (page_ != Screen::RouteFx) second_pane_ = !second_pane_;
            break;
        case InputAction::Dub:
            overdub_ = !overdub_;
            app_.with_polyphonic([this](auto& s) { s.set_dub(overdub_); s.set_dub_length(length_); });
            status_ = overdub_ ? "DUB armed" : "DUB off";
            break;
        case InputAction::Take: action("take"); break;
        case InputAction::NoteDown: note(key, command.argument); break;
        case InputAction::NoteUp: release(key); break;
        case InputAction::Music: music(key, command.argument); break;
        case InputAction::MusicSoftkey: music_softkey(key); break;
        case InputAction::Edit:
            if (key == '\n') {
                if (page_ == Screen::Seq && seq_focus_ == SeqFocus::Parameter) {
                    prompt_ = Prompt::SeqParam;
                    typed_.clear();
                    text_cursor_ = 0;
                } else if (page_ == Screen::Seq && seq_focus_ == SeqFocus::Bar) {
                    prompt_ = Prompt::Bar;
                    typed_.clear();
                    text_cursor_ = 0;
                } else if (page_ == Screen::Pat && !second_pane_) {
                    int pattern = 0;
                    app_.with_polyphonic([&](auto& s) {
                        const auto& part = *s.tracks->find(selected_);
                        const auto selected = std::find_if(part.patterns.begin(), part.patterns.end(),
                            [&](const auto& p) { return p.id == part.selected; });
                        pattern = int(selected - part.patterns.begin()) + 1;
                    });
                    select_pattern(0, pattern, true);
                } else if (page_ == Screen::Seq) toggle_step();
                else if (page_ == Screen::Auto && !second_pane_) open_auto_chooser();
                else action("enter");
            } else if (key == '\b' || key == 127) {
                if (page_ == Screen::Seq && !help_.visible && !confirming() && seq_focus_ == SeqFocus::Grid) delete_seq();
                else if (scope_ != Scope::None && page_ != Screen::Seq) scope_edit(key);
                else action("backspace");
            }
            else if (key == 'd' && page_ == Screen::Pat) action("j");
            else if (key == 'j' && page_ == Screen::Pat && second_pane_) action("h");
            else if (key == 'd' || key == 'y' || key == 'j') scope_edit(key);
            break;
        case InputAction::Project:
            if (key == 's') action("save");
            if (key == 'o') {
                if (browser_ == Browser::PatchManager) browser_ = Browser::None;
                show(Screen::Files);
                select_file_tab(FileTab::Projects);
                file_tabs_focus_ = true;
                if (command.argument) {
                    prompt_ = Prompt::Open;
                    typed_.clear();
                }
            }
            if (key == 'n') discard_or("New project", [this] { example(false, true); });
            if (key == 'c' || key == 'x') {
                if (page_ == Screen::Seq || scope_ != Scope::None) scope_edit('y');
                else action("copy");
                if (key == 'x') {
                    if (page_ == Screen::Seq || scope_ != Scope::None) scope_edit('\b');
                    else action("backspace");
                }
            }
            if (key == 'v') {
                if (page_ == Screen::Seq || scope_ != Scope::None) scope_edit('j');
                else action("paste");
            }
            if (key == 'r') {
                if (app_.recording_active()) app_.stop_recording();
                else {
                    bool stopped_monitor = false;
                    app_.inspect_polyphonic([&](const auto& s) {
                        stopped_monitor = !s.tracks->song && s.metronome() == MetronomeMode::Always;
                    });
                    if (!(app_.is_playing() || stopped_monitor ? app_.start_recording() : app_.capture_song()))
                        status_ = "Start transport or select Song mode before WAV recording";
                }
            }
            break;
        case InputAction::System:
            if (key == int(platform::kKeyHelp)) action("help");
            break;
        default: performance(command); break;
    }
}

void TrackViewModel::delete_seq(bool options) {
    app_.with_polyphonic([&](auto& s) {
        const auto owner = selected_;
        const auto* part = s.tracks->find(owner);
        if (!part) return;
        const auto* pattern = part->find(part->selected);
        if (!pattern) return;
        if (s.sample_pending() || s.track_transport.protects(pattern->id)) {
            status_ = "Pattern busy";
            return;
        }
        const auto first = unsigned(std::clamp(step_, 0, pattern->steps - 1)) * LAB_STEP;
        PatternRange range;
        if (scope_ == Scope::None) {
            range = {first, first + LAB_STEP};
            const int slot = lab_track_find(&s.seq.project, owner);
            const auto& d = s.descriptor(slot);
            int pitch = cursor_pitch_;
            if (d.kind == TRACK_DRUM && d.voice_count)
                pitch = d.voices[std::clamp(lane_, 0, int(d.voice_count) - 1)].note;
            else if (part->voice == VoiceMode::Mono) {
                const auto note = std::find_if(pattern->notes.begin(), pattern->notes.end(),
                    [&](const auto& n) { return range.contains(n); });
                const bool focused = std::any_of(pattern->notes.begin(), pattern->notes.end(),
                    [&](const auto& n) { return range.contains(n) && n.pitch == pitch; });
                if (!focused && note != pattern->notes.end()) pitch = note->pitch;
            }
            range.low_pitch = range.high_pitch = pitch;
        } else {
            const uint32_t unit = scope_ == Scope::Pattern ? pattern->duration() :
                scope_ == Scope::Bar ? LAB_BAR : PHRASE_BEAT;
            const auto start = first / unit * unit;
            range = range_.end && range_.end <= pattern->duration() ? range_ :
                PatternRange{start, std::min(start + unit, pattern->duration())};
        }
        range.notes = clear_notes_;
        range.automation = clear_automation_;
        if (options || scope_ != Scope::None) {
            confirm_pattern(owner, *pattern, PatternAction::Clear);
            dialog_.range = range;
            dialog_.remember_clear = true;
            dialog_.step_clear = scope_ == Scope::None;
            if (range.low_pitch == range.high_pitch)
                dialog_.title = "Clear " + std::string(pitch_names[range.low_pitch % 12]) +
                    std::to_string(range.low_pitch / 12 - 1) + " / step automation";
        } else s.edit_track_pattern(owner, pattern->id, PatternAction::Clear, status_, range);
    });
}

void TrackViewModel::scope_edit(int key) {
    app_.with_polyphonic([&](auto& s) {
        auto* part = s.tracks->find(selected_);
        if (!part) return;
        auto& pattern = *part->find(part->selected);
        if (key == 'a') { range_ = {0, pattern.duration()}; return; }
        if (key == '1' || key == '2') {
            const auto first = unsigned(step_) / LAB_STEPS * LAB_BAR + (key - '1') * PHRASE_BEAT;
            if (first < pattern.duration())
                range_ = {first, std::min(first + PHRASE_BEAT, pattern.duration())};
            return;
        }
        const uint32_t unit = scope_ == Scope::Pattern ? pattern.duration() :
            scope_ == Scope::Bar ? LAB_BAR : scope_ == Scope::Beat ? PHRASE_BEAT : LAB_STEP;
        if (!range_.end || range_.end > pattern.duration()) {
            const uint32_t at = std::min(unsigned(step_) * LAB_STEP, pattern.duration() - 1);
            range_ = {at / unit * unit, std::min(at / unit * unit + unit, pattern.duration())};
        }
        auto range = range_;
        if (scope_ == Scope::None) {
            const auto at = unsigned(std::clamp(step_, 0, pattern.steps - 1));
            range = {at * LAB_STEP, (at + 1) * LAB_STEP};
        }
        if (key == 'z' || key == 'c') {
            range_.end = std::clamp<int>(int(range_.end) + (key == 'z' ? -LAB_STEP : LAB_STEP),
                                         range_.first + 1, pattern.duration());
            return;
        }
        if (key == 'f' || key == 'x') {
            if (range_.low_pitch == 0 && range_.high_pitch == 127)
                range_.low_pitch = range_.high_pitch = cursor_pitch_;
            if (key == 'f') range_.high_pitch = std::min<int>(127, range_.high_pitch + 1);
            else range_.low_pitch = std::max<int>(0, range_.low_pitch - 1);
            return;
        }
        if (key == '4' || key == '\b' || key == 127) {
            const bool quantize = key == '4';
            if (quantize || pattern_counts(pattern, range).notes || pattern_counts(pattern, range).automation) {
                confirm_pattern(selected_, pattern, quantize ? PatternAction::Quantize : PatternAction::Clear);
                if (scope_ != Scope::None || !quantize) dialog_.range = range;
            }
            return;
        }
        if (key == 'y') {
            range_clipboard_ = {};
            range_clipboard_.duration = range.end - range.first;
            PatternRange copy_range = range;
            if (scope_ == Scope::None) {
                const int slot = lab_track_find(&s.seq.project, selected_);
                const auto& d = s.descriptor(slot);
                const bool drum = d.kind == TRACK_DRUM && d.voice_count;
                const int focus_pitch = drum ? d.voices[std::clamp(lane_, 0, int(d.voice_count) - 1)].note : cursor_pitch_;
                const bool has_focused = std::any_of(pattern.notes.begin(), pattern.notes.end(), [&](const auto& n) {
                    return copy_range.contains(n) && n.pitch == focus_pitch;
                });
                if (has_focused) {
                    copy_range.low_pitch = uint8_t(focus_pitch);
                    copy_range.high_pitch = uint8_t(focus_pitch);
                }
            }
            for (auto note : pattern.notes) if (copy_range.contains(note)) {
                note.start -= copy_range.first;
                range_clipboard_.notes.push_back(note);
            }
            for (auto point : pattern.points) if (copy_range.contains(point.tick)) {
                point.tick -= copy_range.first;
                range_clipboard_.points.push_back(point);
            }
            status_ = copy_settings_.all() ? "Copied selection"
                : ("Copied (" + copy_settings_.summary() + ")");
            return;
        }
        if (s.sample_pending() || s.track_transport.protects(pattern.id)) {
            status_ = "Selection busy";
            return;
        }
        if ((key == 'o' || key == 'h') && range.first == 0 && range.end == pattern.duration()) {
            if (key == 'o') s.edit_track_pattern(selected_, pattern.id, PatternAction::Double, status_);
            else confirm_pattern(selected_, pattern, PatternAction::Halve);
            return;
        }
        if (key == 'd' || key == 'j') {
            auto source = range_clipboard_;
            uint32_t target = range.first;
            if (key == 'd') {
                source = {};
                source.duration = range.end - range.first;
                target = range.end;
                for (auto note : pattern.notes) if (range.contains(note)) {
                    note.start -= range.first;
                    source.notes.push_back(note);
                }
                for (auto point : pattern.points) if (range.contains(point.tick)) {
                    point.tick -= range.first;
                    source.points.push_back(point);
                }
            }
            if (!source.duration) return;
            const int slot = lab_track_find(&s.seq.project, selected_);
            if (key == 'j' && !copy_settings_.all()) {
                if (source.notes.empty()) {
                    status_ = seq_notice_ = "No notes in clipboard";
                    return;
                }
                if (copy_settings_.pitch && part->engine.type == TrackType::Drums) {
                    const bool bad_pitch = std::any_of(source.notes.begin(), source.notes.end(), [&](const auto& note) {
                        return instrument_voice(&s.descriptor(slot), note.pitch) < 0;
                    });
                    if (bad_pitch) {
                        status_ = seq_notice_ = "Copied pitch incompatible with drum kit";
                        return;
                    }
                }
                PatternRange dst_range = range;
                if (scope_ == Scope::None) {
                    const auto& d = s.descriptor(slot);
                    const bool drum = d.kind == TRACK_DRUM && d.voice_count;
                    const int focus_pitch = drum ? d.voices[std::clamp(lane_, 0, int(d.voice_count) - 1)].note : cursor_pitch_;
                    const bool has_focused = std::any_of(pattern.notes.begin(), pattern.notes.end(), [&](const auto& n) {
                        return dst_range.contains(n) && n.pitch == focus_pitch;
                    });
                    if (has_focused) {
                        dst_range.low_pitch = uint8_t(focus_pitch);
                        dst_range.high_pitch = uint8_t(focus_pitch);
                    }
                }
                size_t modified = 0;
                size_t match_index = 0;
                for (auto& dst : pattern.notes) {
                    if (!dst_range.contains(dst)) continue;
                    const TrackNote* src = &source.notes.front();
                    if (source.notes.size() > 1) {
                        const uint32_t rel_step = ((dst.start - dst_range.first) % source.duration) / LAB_STEP;
                        const TrackNote* step_match = nullptr;
                        for (const auto& candidate : source.notes) {
                            if (candidate.start / LAB_STEP == rel_step) {
                                step_match = &candidate;
                                if (candidate.pitch == dst.pitch) break;
                            }
                        }
                        src = step_match ? step_match : &source.notes[match_index % source.notes.size()];
                    }
                    ++match_index;
                    if (copy_settings_.pitch) dst.pitch = src->pitch;
                    if (copy_settings_.velocity) dst.velocity = src->velocity;
                    if (copy_settings_.gate) dst.duration = std::clamp(src->duration, 1u, pattern.duration() - dst.start);
                    if (copy_settings_.probability) dst.probability = src->probability;
                    if (copy_settings_.micro) {
                        const uint32_t step_start = (dst.start / LAB_STEP) * LAB_STEP;
                        const uint32_t src_micro = src->start % LAB_STEP;
                        const uint32_t room = pattern.duration() > step_start + dst.duration
                            ? pattern.duration() - step_start - dst.duration : 0;
                        dst.start = step_start + std::min<uint32_t>(src_micro, std::min<uint32_t>(room, LAB_STEP - 1));
                    }
                    ++modified;
                }
                if (modified == 0) {
                    status_ = seq_notice_ = "No notes in target selection";
                    return;
                }
                pattern.prepare();
                if (s.playing() && s.track_transport.cursor(slot).active == pattern.id)
                    s.track_transport.refresh(*s.tracks, s.seq.project, slot);
                s.history.describe("Paste note properties");
                ++s.seq.revision;
                status_ = seq_notice_ = "Applied " + copy_settings_.summary() + " to " + std::to_string(modified) + " note(s)";
                return;
            }
            const bool incompatible_note = part->engine.type == TrackType::Drums &&
                std::any_of(source.notes.begin(), source.notes.end(), [&](const auto& note) {
                    return instrument_voice(&s.descriptor(slot), note.pitch) < 0;
                });
            const bool incompatible_point = std::any_of(source.points.begin(), source.points.end(), [&](const auto& point) {
                if (track_cc_parameter(point.parameter)) return false;
                if (point.parameter >= track_fx_base)
                    return !s.control_available(slot, s.control_index(slot, point.parameter), true);
                if (part->engine.type == TrackType::Plugin)
                    return point.parameter >= part->plugin_controls.size();
                return !lab_parameter_available(&s.seq.project, slot, point.parameter);
            });
            if (incompatible_note || incompatible_point) {
                status_ = "Selection is incompatible with this track";
                return;
            }
            if (source.notes.size() + source.points.size() > s.tracks->content_room() ||
                pattern.notes.size() + source.notes.size() > track_notes_max ||
                pattern.points.size() + source.points.size() > track_points_max ||
                target + source.duration > pattern.duration()) {
                status_ = "Selection exceeds pattern capacity or bounds";
                return;
            }
            for (auto note : source.notes) {
                note.start += target;
                note.duration = std::min(note.duration, pattern.duration() - note.start);
                pattern.notes.push_back(note);
            }
            for (auto point : source.points) {
                point.tick += target;
                pattern.points.push_back(point);
            }
        } else if (key == 'k' || key == 'n') {
            const int direction = key == 'k' ? 1 : -1;
            if (part->engine.type == TrackType::Drums) {
                const int slot = lab_track_find(&s.seq.project, selected_);
                const auto& kit = s.descriptor(slot);
                for (auto& note : pattern.notes) if (range.contains(note)) {
                    for (unsigned i = 0; i < kit.voice_count; ++i) {
                        if (kit.voices[i].note != note.pitch) continue;
                        note.pitch = kit.voices[std::clamp(int(i) + direction, 0, int(kit.voice_count) - 1)].note;
                        break;
                    }
                }
            } else {
                for (auto& note : pattern.notes) if (range.contains(note))
                    note.pitch = std::clamp(int(note.pitch) + direction * 12, 0, 127);
            }
        } else if (key == 'b' || key == 'm') {
            const auto width = range.end - range.first;
            const auto move = [&](uint32_t tick) {
                const auto amount = LAB_STEP % width;
                return range.first + (tick - range.first + (key == 'm' ? amount : width - amount)) % width;
            };
            for (auto& note : pattern.notes) if (range.contains(note)) {
                note.start = move(note.start);
                note.duration = std::min(note.duration, pattern.duration() - note.start);
            }
            for (auto& point : pattern.points) if (range.contains(point.tick)) point.tick = move(point.tick);
        } else if (key == 'o' || key == 'h') {
            for (auto& note : pattern.notes) if (range.contains(note)) {
                const auto offset = note.start - range.first;
                note.start = range.first + (key == 'o' ?
                    std::min(offset * 2, range.end - range.first - 1) : offset / 2);
                note.duration = std::clamp(key == 'o' ? note.duration * 2 : note.duration / 2,
                                           1U, pattern.duration() - note.start);
            }
            for (auto& point : pattern.points) if (range.contains(point.tick)) {
                const auto offset = point.tick - range.first;
                point.tick = range.first + (key == 'o' ?
                    std::min(offset * 2, range.end - range.first - 1) : offset / 2);
            }
        } else return;
        pattern.prepare();
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (s.playing() && s.track_transport.cursor(slot).active == pattern.id)
            s.track_transport.refresh(*s.tracks, s.seq.project, slot);
        s.history.describe("Edit selection");
        ++s.seq.revision;
    });
}

void TrackViewModel::performance(app::InputCommand command) {
    const int key = command.value;
    if (command.action == InputAction::CaptureSnapshot || command.action == InputAction::RecallSnapshot) {
        performance_snapshot(command.action == InputAction::RecallSnapshot);
        return;
    }
    if (command.action == InputAction::PatternQueue) { select_pattern(0, key, true); return; }
    if (command.action == InputAction::LaunchMode) {
        launch_quantize_ = launch_quantize_ == LaunchQuantize::Imm ? last_quantized_ : LaunchQuantize::Imm;
        return;
    }
    app_.with_polyphonic([&](auto& s) {
        auto& settings = s.seq.project;
        const int slot = lab_track_find(&settings, selected_);
        if (slot < 0) return;
        auto& track = settings.tracks[slot];
        auto silence_muted = [&] {
            for (int i = 0; i < LAB_TRACKS; ++i)
                if (settings.tracks[i].id && !lab_sequence_audible(&settings, i)) s.track_transport.silence(*s.tracks, i);
        };
        switch (command.action) {
            case InputAction::TrackMute:
            case InputAction::PadMute: {
                using app::MutePhase;
                const bool pad = command.action == InputAction::PadMute;
                auto matches = [&](const auto& gesture) { return gesture.token == command.token; };
                int target_slot = slot;
                int lane = -1;
                bool solo = command.argument != 0;
                std::optional<MuteGesture> restore;
                if (command.mute_phase == MutePhase::Finish || command.mute_phase == MutePhase::Restore) {
                    const auto saved = std::find_if(mute_gestures_.begin(), mute_gestures_.end(), matches);
                    if (saved == mute_gestures_.end()) return;
                    const auto gesture = *saved;
                    *saved = {};
                    if (command.mute_phase == MutePhase::Finish) return;
                    target_slot = lab_track_find(&settings, gesture.track);
                    if (target_slot < 0) return;
                    lane = gesture.lane;
                    solo = gesture.solo;
                    restore = gesture;
                } else if (pad) {
                    const auto& kit = s.descriptor(slot);
                    if (track.kind != TRACK_DRUM || unsigned(key) >= kit.voice_count) return;
                    lane = drum_lane(kit.voices[key].note);
                    if (lane < 0) return;
                } else {
                    if (key >= settings.track_count) return;
                    target_slot = settings.order[key];
                }
                auto& target = settings.tracks[target_slot];
                int& track_flag = solo ? target.solo : target.mute;
                const bool muted = track_flag != 0;
                uint32_t changed_lanes = 0;
                if (pad) {
                    if (restore) changed_lanes = restore->changed_lanes;
                    else if (!solo) changed_lanes = uint32_t(1) << lane;
                    else {
                        uint32_t playable = 0;
                        const auto& kit = s.descriptor(target_slot);
                        for (unsigned i = 0; i < kit.voice_count; ++i) {
                            const int own_lane = drum_lane(kit.voices[i].note);
                            if (own_lane >= 0) playable |= uint32_t(1) << own_lane;
                        }
                        const uint32_t others = playable & ~(uint32_t(1) << lane);
                        const uint32_t previous = target.lane_mutes & playable;
                        changed_lanes = previous ^ (previous == others ? 0U : others);
                    }
                }
                if (command.mute_phase == MutePhase::Begin) {
                    const auto empty = std::find_if(mute_gestures_.begin(), mute_gestures_.end(),
                        [](const auto& gesture) { return !gesture.token; });
                    if (empty == mute_gestures_.end()) return;
                    *empty = {command.token, target.id, lane, solo, muted, changed_lanes};
                }
                if (pad) {
                    if (!changed_lanes || target.kind != TRACK_DRUM) return;
                    target.lane_mutes ^= changed_lanes;
                } else {
                    const bool next = restore ? restore->original : !muted;
                    if (muted == next) return;
                    track_flag = next;
                    silence_muted();
                }
                s.history.describe(pad ? (solo ? "Pad solo" : "Pad mute") : "Track mute / solo", "performance/mute");
                ++s.seq.revision;
                break;
            }
            case InputAction::UnmuteAll:
                for (auto& target : settings.tracks) if (target.id) {
                    target.mute = target.solo = 0;
                    target.lane_mutes = 0;
                }
                s.history.describe("Unmute all");
                ++s.seq.revision;
                break;
            case InputAction::Macro:
                s.adjust_macro(slot, key, command.argument);
                break;
            case InputAction::Tempo:
                s.history.describe("Adjust tempo", "performance/tempo");
                lab_tempo(&s.seq, std::clamp(settings.bpm + key, 40, 240));
                break;
            case InputAction::TapTempo: {
                const auto now = static_cast<uint32_t>(key);
                if (tap_ms_) {
                    const auto interval = now - *tap_ms_;
                    if (interval >= 250 && interval <= 1500) {
                        s.history.describe("Tap tempo", "performance/tempo");
                        lab_tempo(&s.seq, int(std::lround(60000.0 / interval)));
                    }
                }
                tap_ms_ = now;
                break;
            }
            default: break;
        }
    });
}

void TrackViewModel::performance_snapshot(bool recall) {
    if (recall && !performance_snapshot_) { status_ = "Capture a snapshot first"; return; }
    std::optional<PolyphonicSession::PerformanceCapture> capture;
    std::unique_ptr<PreparedFxRecall> prepared;
    std::string error;
    app_.with_polyphonic([&](auto& s) {
        if (s.track_transport.taking() || s.track_transport.pending_take() || s.sample_pending()) {
            error = "Finish the take or sample load before using performance snapshots";
            return;
        }
        capture = s.performance_capture();
        if (recall) prepared = s.prepare_fx_recall(performance_snapshot_->settings, performance_snapshot_->effects, error);
    });
    if (!capture || (recall && !prepared)) { status_ = std::move(error); return; }
    auto state = capture->finish(error);
    if (!state) { status_ = std::move(error); return; }
    if (!recall) {
        performance_snapshot_ = std::move(state);
        status_ = "Performance snapshot captured";
        return;
    }
    if (!prepared->prepare(error)) { status_ = std::move(error); return; }
    app_.with_polyphonic([&](auto& s) {
        if (!s.restore_performance(*performance_snapshot_, status_, prepared.get())) return;
        s.history.describe_performance(std::move(state), performance_snapshot_);
        status_ = "Performance snapshot recalled";
    });
}

bool TrackViewModel::performance_history(bool redo) {
    uint64_t token = 0;
    bool handled = false;
    bool done = false;
    std::unique_ptr<PreparedFxRecall> prepared;
    app_.with_polyphonic([&](auto& s) {
        if (s.history.is_routing_only(redo)) {
            handled = true;
            done = true;
            s.history.restore(s, redo, status_);
            return;
        }
        handled = s.playing() || bool(s.history.performance_target(redo));
        if (!handled) return;
        token = s.history.token();
        prepared = s.history.prepare_restore_fx(s, redo, status_);
    });
    if (!handled) return false;
    if (!done) {
        if (!prepared || !prepared->prepare(status_)) {
            if (page_ == Screen::RouteFx) fx_notice_ = status_;
            if (browser_ == Browser::LearnManager) learn_manager_.notice = status_;
            if (browser_ == Browser::I2cDevices) i2c_devices_.notice = status_;
            return true;
        }
        app_.with_polyphonic([&](auto& s) {
            if (token != s.history.token()) status_ = "History changed";
            else s.history.restore(s, redo, status_, prepared.get());
        });
    }
    if (page_ == Screen::RouteFx) fx_notice_ = status_;
    if (browser_ == Browser::LearnManager) learn_manager_.notice = status_;
    if (browser_ == Browser::I2cDevices) i2c_devices_.notice = status_;
    return true;
}

} // namespace viewmodel
