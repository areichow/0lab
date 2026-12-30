// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"
#include "sequence_labels.h"
#include "polyphonic/session.h"
#include <algorithm>
#include <cstdio>

namespace viewmodel {
using namespace model;

void TrackViewModel::play_view(TrackView& view, const PolyphonicSession& s, int slot) const {
    auto& play = view.keyboard;
    const auto& keyboard = s.tracks->keyboard;
    const auto& descriptor = s.descriptor(slot);
    play.drums = descriptor.kind == TRACK_DRUM;
    play.velocity = musical_velocity();
    play.latch = play_latch_;
    play.meters = play_meters_;
    play.focus = play_focus_;
    play.scale = play.drums ? descriptor.name : play_scales[int(keyboard.scale)].name;
    play.root = pitch_names[keyboard.root];
    play.octave = keyboard.octave;
    if (scale_picker_ && !play.drums) {
        play.picker.visible = true;
        play.picker.column = scale_picker_->column;
        play.picker.root = scale_picker_->root;
        play.picker.scale = scale_picker_->scale;
        play.picker.root_first = std::clamp(scale_picker_->root - 3, 0, int(pitch_names.size()) - 7);
        play.picker.scale_first = std::clamp(scale_picker_->scale - 3, 0, int(std::size(play_scales)) - 7);
    }
    if (play.meters) for (int i = 0; i < int(play.levels.size()); ++i) {
        const int index = s.macro_control(slot, i);
        play.levels[i] = s.control_available(slot, index) ?
            s.control_normal(slot, index, s.control_value(slot, index)) : -1.f;
    }
    const auto& part = s.tracks->parts[slot];
    const int transpose = play.drums ? 0 : int(part.transpose);
    std::bitset<128> sounding;
    for (int i = 0; i < int(musical_keys.size()); ++i) {
        const auto key = musical_keys[i];
        auto& card = play.keys[i];
        if (play.drums) {
            if (unsigned(key.lane()) >= descriptor.voice_count) continue;
            const auto& voice = descriptor.voices[key.lane()];
            card.label = s.drum_label(slot, key.lane());
            const int lane = drum_lane(voice.note);
            card.muted = lane >= 0 && (s.seq.project.tracks[slot].lane_mutes & (1u << lane));
            card.available = true;
        } else {
            const int raw_pitch = musical_pitch(key, keyboard.octave, keyboard.scale, keyboard.root);
            const int pitch = raw_pitch >= 0 ? transposed_pitch(raw_pitch, transpose) : -1;
            card.available = pitch >= 0;
            card.root = card.available && raw_pitch % 12 == keyboard.root;
            card.gap = keyboard.scale == PlayScale::Chromatic && chromatic_semitone(key, keyboard.root) < 0;
            if (card.available) card.label = pitch_name(pitch);
        }
    }
    for (int i = 0; i < int(held_.size()); ++i) {
        const auto& held = held_[i];
        const int sounded = s.track_transport.keyboard_sounding_pitch(slot, i);
        if (held.track != selected_ || sounded < 0) continue;
        auto& card = play.keys[held.key_index];
        card.active = !card.muted;
        if (!play.drums) {
            card.label = pitch_name(sounded);
            card.root = held.pitch % 12 == keyboard.root;
            sounding.set(sounded);
        }
    }
    for (int pitch = 0; pitch < int(sounding.size()); ++pitch) {
        if (!sounding[pitch]) continue;
        if (!play.chord.empty()) play.chord += ' ';
        play.chord += pitch_name(pitch);
    }
}

SequenceStepValues TrackViewModel::sequence_view(TrackView& view, const PolyphonicSession& s, int slot) const {
    auto& seq = view.seq;
    const auto& part = s.tracks->parts[slot];
    const auto& pattern = *part.find(part.selected);
    const auto& cursor = s.track_transport.cursor(slot);
    seq.zoom = view.mode == SeqViewMode::Poly ? poly_zoom_ : PolyZoom::Normal;
    const int visible_steps = poly_zoom_steps(seq.zoom);
    seq.visible_ticks = unsigned(visible_steps) * LAB_STEP;
    seq.first_tick = unsigned((step_ / visible_steps) * visible_steps) * LAB_STEP;
    seq.step = step_;
    seq.steps = pattern.steps;
    seq.pitch = cursor_pitch_;
    seq.play_step = view.playing && cursor.active == pattern.id ? cursor.step : -1;
    seq.track_transpose = part.engine.type == TrackType::Drums ? 0 : int(part.transpose);
    seq.skipped_notes = int(pattern_skipped_transpose_count(part, pattern));
    seq.quantized = pattern.quantized;
    seq.input_quantize = effective_input_quantize(*s.tracks, slot);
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
            seq.drums[i] = {s.drum_label(slot, i + seq.lane_first), voice.note, lane >= 0 && bool(s.seq.project.tracks[slot].lane_mutes & (1u << lane))};
        }
        seq.pitch = kit.voices[seq.lane].note;
    }

    const TrackNote* selected = nullptr;
    unsigned count = 0, selected_index = 0;
    const auto* captured = s.track_transport.captured_notes(slot, pattern.id);
    const auto& notes = captured && !captured->empty() ? *captured : pattern.notes;
    for (const auto& note : notes) {
        if (note.start >= seq.first_tick + seq.visible_ticks) continue;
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
    const bool sticky_on = sticky_params_ != StickyParamsMode::Off;
    const int velocity = selected ? selected->velocity : (sticky_on ? velocity_ : kDefaultVelocity);
    const uint32_t duration = selected ? selected->duration : (sticky_on ? length_ : kDefaultGate);
    const int micro = (selected ? selected->start % LAB_STEP : unsigned(sticky_on ? micro_ : kDefaultMicro)) * 100 / LAB_STEP;
    if (view.mode == SeqViewMode::Mono) for (int i = 0; i < 4; ++i) {
        const int index = s.macro_control(slot, i);
        if (!s.control_available(slot, index)) continue;
        seq.controls[i] = {"M" + std::to_string(i + 1), s.control_normal(slot, index, s.control_value(slot, index))};
    }
    return {duration, velocity, micro, selected_index, count,
            selected ? selected->probability : (sticky_on ? probability_ : kDefaultProbability)};
}

void TrackViewModel::pattern_bank_view(TrackView& view, const PolyphonicSession& s, int slot) const {
    const auto& part = s.tracks->parts[slot];
    const auto start = s.track_transport.resolve_start_pattern(*s.tracks, slot, 0);
    const PatternId playing = start.active_pattern;
    const PatternId queued = start.queued_pattern;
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
        const bool is_start = p.id == start.start_pattern;
        const bool is_song = start.source == StartPatternInfo::Source::SongPattern ||
                             start.source == StartPatternInfo::Source::SongChain;
        card = {tag(index), p.name, p.steps, p.quantized, p.id == playing, p.id == part.selected, p.id == queued,
                is_start, is_start && start.chained, is_start && is_song};
    }
    bank.chain_on = part.use_chain;
    const int focus = std::clamp(chain_, 0, std::max(0, int(part.chain.size()) - 1));
    view.page_back = second_pane_ ? focus > 0 : page > 0;
    view.page_forward = second_pane_ ? focus + 1 < int(part.chain.size()) : page < last;
    const int first = std::clamp(focus - 2, 0, std::max(0, int(part.chain.size()) - 5));
    bank.chain_first = first;
    bank.chain_total = int(part.chain.size());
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

std::vector<int> TrackViewModel::filtered_track_slots(const PolyphonicSession& s) const {
    std::vector<int> slots;
    if (!s.tracks) return slots;
    const auto& settings = s.seq.project;
    slots.reserve(settings.track_count);
    for (int i = 0; i < settings.track_count; ++i) {
        const int slot = settings.order[i];
        const auto type = s.tracks->parts[slot].engine.type;
        if (tracks_filter_ == TrackFilter::All ||
            (tracks_filter_ == TrackFilter::Drums && type == TrackType::Drums) ||
            (tracks_filter_ == TrackFilter::Synth && type == TrackType::Synth) ||
            (tracks_filter_ == TrackFilter::Plugin && type == TrackType::Plugin) ||
            (tracks_filter_ == TrackFilter::Midi && type == TrackType::Midi) ||
            (tracks_filter_ == TrackFilter::Audio && type == TrackType::Audio)) {
            slots.push_back(slot);
        }
    }
    return slots;
}

void TrackViewModel::tracks_view(TrackView& view, const PolyphonicSession& s, int slot) const {
    auto& tv = view.tracks;
    tv.visible = true;
    tv.filter = tracks_filter_;
    tv.filter_focus = tracks_filter_focus_;
    tv.reorder_mode = tracks_reorder_;
    tv.notice = tracks_notice_;
    const auto& settings = s.seq.project;
    const auto& project = *s.tracks;
    tv.total_tracks = settings.track_count;
    tv.voices_used = int(lab_voices(&settings));
    tv.voices_max = LAB_MAX_VOICES;

    size_t asset_bytes = 0;
    for (int i = 0; i < settings.track_count; ++i) {
        const auto& part = project.parts[settings.order[i]];
        for (const auto& asset : part.plugin_state.assets) asset_bytes += asset.bytes.size();
        for (const auto& fx : part.fx_slots)
            for (const auto& asset : fx.lv2_state.assets) asset_bytes += asset.bytes.size();
    }
    char asset_buf[32];
    if (asset_bytes == 0) {
        std::snprintf(asset_buf, sizeof asset_buf, "%d/%dV 0M", tv.voices_used, tv.voices_max);
    } else if (asset_bytes < 10 * 1024 * 1024) {
        std::snprintf(asset_buf, sizeof asset_buf, "%d/%dV %.1fM", tv.voices_used, tv.voices_max,
                      double(asset_bytes) / (1024.0 * 1024.0));
    } else {
        std::snprintf(asset_buf, sizeof asset_buf, "%d/%dV %zuM", tv.voices_used, tv.voices_max,
                      (asset_bytes + 512 * 1024) / (1024 * 1024));
    }
    tv.asset_summary = asset_buf;

    const auto filtered = filtered_track_slots(s);
    tv.filtered_tracks = int(filtered.size());
    tv.pages = std::max(1, (tv.filtered_tracks + TracksView::kRowsPerPage - 1) / TracksView::kRowsPerPage);
    int selected_idx = -1;
    for (int i = 0; i < int(filtered.size()); ++i) {
        if (filtered[i] == slot) { selected_idx = i; break; }
    }
    tv.page = selected_idx >= 0 ? selected_idx / TracksView::kRowsPerPage : 0;
    view.pager = "PG " + std::to_string(tv.page + 1) + "/" + std::to_string(tv.pages);
    view.page_back = tv.page > 0;
    view.page_forward = tv.page + 1 < tv.pages;

    const auto tag_of = [](const TrackPart& part, PatternId id) -> std::string {
        for (size_t i = 0; i < part.patterns.size(); ++i)
            if (part.patterns[i].id == id)
                return std::string(1, char('A' + i / 8)) + std::to_string(i % 8 + 1);
        return {};
    };

    const auto meters = s.meters();
    const int first = tv.page * TracksView::kRowsPerPage;
    tv.row_count = std::min(TracksView::kRowsPerPage, std::max(0, int(filtered.size()) - first));
    for (int i = 0; i < tv.row_count; ++i) {
        const int row_slot = filtered[first + i];
        const auto& track = settings.tracks[row_slot];
        const auto& part = project.parts[row_slot];
        const auto& cursor = s.track_transport.cursor(row_slot);
        auto& row = tv.rows[i];
        row.peak = part.engine.type == TrackType::Midi ? 0.0f : meters.track_peak[row_slot];
        row.track_number = lab_track_position(&settings, row_slot) + 1;
        row.name = track.name;
        row.type = part.engine.type;
        row.mono = part.engine.type != TrackType::Drums && part.engine.type != TrackType::Audio && part.voice == VoiceMode::Mono;
        row.muted = track.mute != 0;
        row.soloed = track.solo != 0;
        row.active = lab_sequence_audible(&settings, row_slot);
        row.selected = row_slot == slot;
        row.transpose = part.engine.type == TrackType::Drums ? 0 : part.transpose;
        row.skipped_notes = int(track_skipped_transpose_count(part));
        if (part.engine.type == TrackType::Drums) {
            row.type_badge = "DRM";
            row.engine_label = s.descriptor(row_slot).name;
        } else if (part.engine.type == TrackType::Plugin) {
            row.type_badge = "PLG";
            const auto* plugin = instrument::lv2_plugin(part.engine.plugin_uri);
            row.engine_label = plugin && !plugin->name.empty() ? plugin->name.substr(0, 6) : "LV2";
        } else if (part.engine.type == TrackType::Midi) {
            row.type_badge = "MID";
            const int ch = track.send_channel ? track.send_channel : track.channel;
            row.engine_label = std::string(ch < 10 ? "CH 0" : "CH ") + std::to_string(ch);
        } else if (part.engine.type == TrackType::Audio) {
            row.type_badge = "AUD";
            const auto* pat = part.find(part.selected);
            if (pat && !pat->audio.path.empty()) {
                const auto stem = std::filesystem::path(pat->audio.path).stem().string();
                row.engine_label = stem.substr(0, 6);
            } else {
                row.engine_label = "WAV";
            }
        } else {
            row.type_badge = row.mono ? "MNO" : "SYN";
            const auto family = amy_patch_family(track.patch);
            if (family == AMY_FAMILY_DX7) row.engine_label = "DX-7";
            else if (family == AMY_FAMILY_PIANO) row.engine_label = "PIANO";
            else if (family == AMY_FAMILY_AMYBOARD) row.engine_label = "AMYBD";
            else row.engine_label = "JUNO-Z";
        }
        const auto start = s.track_transport.resolve_start_pattern(project, row_slot, 0);
        if (s.playing()) {
            if (start.queued_pattern) {
                const auto act = tag_of(part, start.active_pattern);
                const auto q = tag_of(part, start.queued_pattern);
                row.start_pattern = act.empty() ? (">" + q) : (act + ">" + q);
                row.start_queued = true;
            } else if (start.active_pattern) {
                const auto act = tag_of(part, start.active_pattern);
                if (start.chained) row.start_pattern = "CH:" + act;
                else { row.start_pattern = act; row.start_play_icon = true; }
            } else {
                row.start_pattern = "--";
            }
        } else {
            if (start.song_stopped || !start.start_pattern) {
                row.start_pattern = "--";
            } else {
                const auto st = tag_of(part, start.start_pattern);
                if (start.source == StartPatternInfo::Source::SongChain) {
                    row.start_pattern = "CH:" + st;
                    row.start_song = true;
                } else if (start.source == StartPatternInfo::Source::SongPattern) {
                    row.start_pattern = "S:" + st;
                    row.start_song = true;
                } else if (start.source == StartPatternInfo::Source::Chain) {
                    row.start_pattern = "CH:" + st;
                } else {
                    row.start_pattern = st;
                    row.start_play_icon = true;
                }
            }
        }
        if (s.playing() && cursor.pattern) {
            row.playing = true;
            row.step = std::clamp(cursor.step + 1, 0, cursor.pattern->steps);
            row.steps = cursor.pattern->steps;
        } else {
            const auto* pat = start.start_pattern ? part.find(start.start_pattern) : part.find(part.selected);
            row.playing = false;
            row.step = 0;
            row.steps = pat ? pat->steps : 16;
        }
    }

    if (selected_idx >= 0) {
        const auto& part = project.parts[slot];
        if (part.engine.type == TrackType::Drums) {
            view.property = "TRN:--";
        } else {
            const int tr = part.transpose;
            const bool skipped = track_skipped_transpose_count(part) > 0;
            view.property = (tr >= 0 ? (tr > 0 ? "TRN+" : "TRN:") : "TRN") + std::to_string(tr) +
                (skipped ? "!" : "");
        }
    } else {
        view.property = "TRN:--";
    }

    if (tracks_add_choice_) {
        tv.add_chooser.title = "ADD TRACK";
        tv.add_chooser.total = 6;
        tv.add_chooser.first = 0;
        tv.add_chooser.focus = std::clamp(*tracks_add_choice_, 0, 5);
        tv.add_chooser.names[0] = "Synth (AMY Juno / DX-7)";
        tv.add_chooser.names[1] = "Drums (6W6 / 8W8 / 9W9)";
        tv.add_chooser.names[2] = "LV2 Plugin Instrument";
        tv.add_chooser.names[3] = "External MIDI";
        tv.add_chooser.names[4] = "Audio (Streamed WAV)";
        tv.add_chooser.names[5] = "Sample Drums (16 WAV pads)";
    }
}

void TrackViewModel::mixer_view(TrackView& view, const PolyphonicSession& s, int slot) const {
    auto& mv = view.mixer;
    mv.visible = true;
    const auto& settings = s.seq.project;
    const auto& project = *s.tracks;
    const int position = std::max(0, lab_track_position(&settings, slot));
    mv.bank = position / 8;
    mv.banks = std::max(1, (settings.track_count + 7) / 8);
    mv.focus_strip = position % 8;
    mv.pan_focus = mixer_prop_ == PropTarget::Pan;
    mv.master_focus = second_pane_;
    mv.master_level = project.master_level;

    const auto meters = s.meters();
    mv.master_left = meters.master_left;
    mv.master_right = meters.master_right;
    mv.master_peak = std::max(meters.master_left, meters.master_right);
    mv.clip_count = meters.clip_count;
    mv.recording_wav = app_.recording_master();
    mv.wav_seconds = app_.recording_seconds();

    const auto short_tag = [](const char* name) -> std::string {
        std::string out;
        for (const char* p = name; p && *p && out.size() < 3; ++p) {
            const unsigned char ch = static_cast<unsigned char>(*p);
            if (ch == ' ' || ch == '_' || ch == '-') continue;
            out.push_back(static_cast<char>(ch >= 'a' && ch <= 'z' ? ch - 'a' + 'A' : ch));
        }
        while (out.size() < 3) out.push_back('-');
        return out;
    };

    for (int i = 0; i < 8; ++i) {
        auto& strip = mv.strips[i];
        const int ord = mv.bank * 8 + i;
        strip.track_number = ord + 1;
        char num[4];
        std::snprintf(num, sizeof num, "%02d", ord + 1);
        if (ord < settings.track_count) {
            const int t_slot = settings.order[ord];
            const auto& t = settings.tracks[t_slot];
            const auto& part = project.parts[t_slot];
            strip.empty = false;
            strip.label = std::string(num) + " " + short_tag(t.name);
            strip.level = t.level;
            strip.pan = t.pan;
            strip.peak = meters.track_peak[t_slot];
            strip.muted = t.mute != 0;
            strip.soloed = t.solo != 0;
            strip.selected = (t_slot == slot);
            strip.type = part.engine.type;
            strip.mode = part.engine.type == TrackType::Drums ? SeqViewMode::Drum :
                part.voice == VoiceMode::Mono ? SeqViewMode::Mono : SeqViewMode::Poly;
        } else {
            strip.empty = true;
            strip.label = std::string(num) + " ---";
            strip.level = 0;
            strip.pan = 0;
            strip.peak = 0.0f;
            strip.muted = false;
            strip.soloed = false;
            strip.selected = false;
        }
    }

    const auto& focused = settings.tracks[slot];
    if (mv.pan_focus) {
        if (focused.pan == 0) view.property = "PAN:C";
        else if (focused.pan < 0) view.property = "PAN:L" + std::to_string(-focused.pan);
        else view.property = "PAN:R" + std::to_string(focused.pan);
    } else {
        view.property = "LVL:" + std::to_string(focused.level);
    }
    view.page_back = mv.bank > 0;
    view.page_forward = mv.bank + 1 < mv.banks;
    view.pager = "BNK " + std::to_string(mv.bank + 1) + "/" + std::to_string(mv.banks);
}

void TrackViewModel::song_view(TrackView& view, const PolyphonicSession& s, int slot) const {
    auto& sv = view.song_matrix;
    sv.visible = true;
    const auto& settings = s.seq.project;
    const auto& project = *s.tracks;
    const int position = std::max(0, lab_track_position(&settings, slot));
    sv.bank = position / 8;
    sv.banks = std::max(1, (settings.track_count + 7) / 8);
    sv.focus_col = position % 8;
    sv.song_mode = project.song;
    sv.loop = project.loop;
    sv.header_focus = song_header_focus_;
    sv.header_field = song_header_field_;
    sv.notice = song_notice_;
    sv.playing_section = s.playing() ? s.track_transport.section() : -1;

    for (int c = 0; c < 8; ++c) {
        const int ord = sv.bank * 8 + c;
        sv.track_numbers[c] = ord + 1;
        sv.track_exists[c] = ord < settings.track_count;
    }

    const auto tag_of = [](const TrackPart& part, PatternId id) -> std::string {
        for (size_t i = 0; i < part.patterns.size(); ++i)
            if (part.patterns[i].id == id)
                return std::string(1, char('A' + i / 8)) + std::to_string(i % 8 + 1);
        return {};
    };

    const int total = int(project.sections.size());
    sv.total_sections = total;
    sv.selected_section = total > 0 ? std::clamp(section_, 0, total - 1) : 0;
    int first = std::clamp(song_scroll_, 0, std::max(0, total - SongView::kVisibleRows));
    if (total > 0) {
        if (sv.selected_section < first) first = sv.selected_section;
        if (sv.selected_section >= first + SongView::kVisibleRows)
            first = sv.selected_section - SongView::kVisibleRows + 1;
    }
    sv.first_row = first;
    sv.row_count = std::min(SongView::kVisibleRows, std::max(0, total - first));

    for (int r = 0; r < sv.row_count; ++r) {
        const int idx = first + r;
        const auto& sec = project.sections[idx];
        auto& row = sv.rows[r];
        row.index = idx;
        row.name = sec.name;
        row.steps = sec.steps;
        row.repeats = sec.repeats;
        row.selected = idx == sv.selected_section;
        row.playing = idx == sv.playing_section;
        for (int c = 0; c < 8; ++c) {
            auto& cell = row.cells[c];
            const int ord = sv.bank * 8 + c;
            if (ord >= settings.track_count) {
                cell.exists = false;
                continue;
            }
            const int t_slot = settings.order[ord];
            const TrackId tid = settings.tracks[t_slot].id;
            const auto& part = project.parts[t_slot];
            cell.exists = true;
            cell.focused = row.selected && c == sv.focus_col;
            cell.mode = SectionMode::Stop;
            cell.silent_continue = false;
            cell.label = ".";
            for (const auto& a : sec.assignments) {
                if (a.track != tid) continue;
                cell.mode = a.mode;
                if (a.mode == SectionMode::Pattern) {
                    const auto tag = tag_of(part, a.pattern);
                    cell.label = tag.empty() ? "A1" : tag;
                } else if (a.mode == SectionMode::Chain) {
                    cell.label = "CH";
                } else if (a.mode == SectionMode::Continue) {
                    cell.silent_continue = section_continue_silent(project, size_t(idx), tid);
                    cell.label = cell.silent_continue ? ">>!" : ">>";
                }
                break;
            }
        }
    }

    if (total == 0) {
        view.property = "SEC:--";
    } else if (sv.header_focus) {
        const auto& sec = project.sections[sv.selected_section];
        view.property = sv.header_field == 0
            ? ("LEN:" + std::to_string(sec.steps))
            : ("REP:" + std::to_string(sec.repeats));
    } else {
        const int vis_row = sv.selected_section - first;
        if (vis_row >= 0 && vis_row < sv.row_count && sv.focus_col >= 0 && sv.focus_col < 8 &&
            sv.rows[vis_row].cells[sv.focus_col].exists) {
            const auto& cell = sv.rows[vis_row].cells[sv.focus_col];
            if (cell.mode == SectionMode::Stop) view.property = "PTN:--";
            else view.property = "PTN:" + cell.label;
        } else {
            view.property = "PTN:--";
        }
    }

    view.page_back = sv.bank > 0;
    view.page_forward = sv.bank + 1 < sv.banks;
    view.pager = "TRK " + std::to_string(sv.bank * 8 + 1) + "-" + std::to_string(sv.bank * 8 + 8);
}

}
