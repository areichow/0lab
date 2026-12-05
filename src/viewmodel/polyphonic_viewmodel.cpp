// SPDX-License-Identifier: MIT
#include "polyphonic_viewmodel.h"
#include "data_home.h"
#include "polyphonic/project_file.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace viewmodel {

PolyphonicViewModel::PolyphonicViewModel(BaseViewModel& app, std::filesystem::path examples)
    : app_(app), examples_(std::move(examples)) {
    const auto base = model::data_home();
    if (!base.empty()) directory_ = base / "polyphonic";
    reset();
}

void PolyphonicViewModel::reset() {
    editor_ = {};
    editor_.octave = 3;
    editor_.lane = 36;
    parameter_ = scope_ = entry_ = 0;
    card_ = PolyCard::Edit;
    edit_field_ = mix_field_ = time_field_ = 0;
    name_.clear();
    message_.clear();
    confirm_.clear();
    file_ = File::None;
    held_ = {};
    saved_revision_ = 0;
}

bool PolyphonicViewModel::dirty() {
    bool changed = false;
    app_.with_polyphonic([&](auto& s) {
        changed = s.seq.revision != saved_revision_ || s.seq.armed >= 0 || s.seq.recording >= 0;
    });
    return changed;
}

bool PolyphonicViewModel::allow_discard(std::string_view action) {
    if (!dirty() || confirm_ == action) return true;
    confirm_ = action;
    message_ = "Unsaved project. Repeat to discard";
    return false;
}

void PolyphonicViewModel::save(bool replace) {
    auto project = std::make_unique<LabProject>();
    unsigned revision = 0;
    app_.with_polyphonic([&](auto& s) { *project = s.seq.project; revision = s.seq.revision; });
    std::error_code ec;
    if (directory_.empty()) { message_ = "Project directory unavailable"; return; }
    std::filesystem::create_directories(directory_, ec);
    if (ec) { message_ = "Cannot create project directory"; return; }
    const auto& name = replace ? name_ : typed_;
    const char* error = poly_file_save(directory_.string().c_str(), name.c_str(), project.get(), replace);
    if (error) { message_ = error; return; }
    saved_revision_ = revision;
    name_ = name;
    file_ = File::None;
    message_ = "Saved " + name_;
    std::fprintf(stderr, "Polyphonic %s\n", message_.c_str());
}

void PolyphonicViewModel::load(std::string_view demo) {
    if (!allow_discard(demo.empty() ? "load" : demo)) return;
    auto project = std::make_unique<LabProject>();
    if (demo == "demo") lab_project_groove(project.get());
    else {
        const bool example = demo == "example_song";
        const auto& folder = example ? examples_ : directory_;
        if (folder.empty()) { message_ = example ? "Example song unavailable" : "Project directory unavailable"; return; }
        const char* error = poly_file_load(folder.string().c_str(), example ? "arrangement-demo" : typed_.c_str(), project.get());
        if (error) { message_ = error; return; }
    }
    held_ = {};
    editor_.lane = 36;
    parameter_ = scope_ = 0;
    app_.install_polyphonic(*project);
    reset_cursor();
    entry_ = 0;
    name_ = demo.empty() ? typed_ : "";
    app_.with_polyphonic([&](auto& s) { saved_revision_ = s.seq.revision - !demo.empty(); });
    file_ = File::None;
    confirm_.clear();
    message_ = demo == "example_song" ? "Example song loaded" : demo == "demo" ? "Groove demo loaded" : "Loaded " + name_;
    std::fprintf(stderr, "Polyphonic %s\n", message_.c_str());
}

void PolyphonicViewModel::name_key(char value) {
    if (!naming()) return;
    if (value == '\n') {
        if (file_ == File::SaveAs) save(false);
        else if (file_ == File::Load) load({});
        else name_pattern();
        return;
    }
    confirm_.clear();
    message_.clear();
    if (value == '\x1b') file_ = File::None;
    else if (value == '\b') {
        if (!typed_.empty()) typed_.pop_back();
    } else if (typed_.size() < (file_ >= File::Create ? 12u : 20u) &&
               (std::isalnum(static_cast<unsigned char>(value)) || value == '_' || value == '-' ||
                (file_ >= File::Create && value == ' '))) {
        typed_ += static_cast<char>(std::toupper(static_cast<unsigned char>(value)));
    }
}

void PolyphonicViewModel::reset_cursor() {
    editor_.bar = editor_.step = editor_.tone = 0;
}

void PolyphonicViewModel::name_pattern() {
    if (!lab_pattern_name(typed_.c_str())) { message_ = "Enter a pattern name"; return; }
    app_.with_polyphonic([&](auto& s) {
        auto& p = s.seq.project;
        if (file_ == File::Rename) {
            auto& name = p.patterns[p.edit].name;
            std::fill(std::begin(name), std::end(name), '\0');
            std::copy(typed_.begin(), typed_.end(), name);
        } else {
            const int slot = lab_pattern_create(&p, file_ == File::Duplicate ? p.edit : -1,
                                                typed_.c_str(), 1);
            if (slot < 0) { message_ = "Pattern bank full"; return; }
            p.edit = slot;
            reset_cursor();
        }
        ++s.seq.revision;
        file_ = File::None;
    });
}

void PolyphonicViewModel::patterns(model::PolyphonicSession& s, std::string_view key) {
    auto& p = s.seq.project;
    auto& pattern = p.patterns[p.edit];
    auto& seq = s.seq;
    if (key == "pattern_previous" || key == "pattern_next") {
        const int delta = key == "pattern_next" ? 1 : LAB_PATTERNS - 1;
        do p.edit = (p.edit + delta) % LAB_PATTERNS; while (!p.patterns[p.edit].id);
        reset_cursor();
        ++seq.revision;
    } else if (key == "pattern_up" || key == "pattern_down") {
        if (seq.playing || seq.armed >= 0) { message_ = "Stop before moving patterns"; return; }
        const int delta = key == "pattern_down" ? 1 : -1;
        int next = p.edit + delta;
        while (next >= 0 && next < LAB_PATTERNS && !p.patterns[next].id) next += delta;
        if (next < 0 || next >= LAB_PATTERNS) return;
        const int old = p.edit;
        std::swap(p.patterns[old], p.patterns[next]);
        p.edit = next;
        if (seq.sound == old) seq.sound = next;
        else if (seq.sound == next) seq.sound = old;
        ++seq.revision;
    } else if (key == "pattern_new" || key == "pattern_duplicate" || key == "pattern_rename") {
        file_ = key == "pattern_new" ? File::Create : key == "pattern_duplicate" ? File::Duplicate : File::Rename;
        typed_.clear();
    } else if (key == "pattern_playback") {
        if (!lab_select_playback(&seq, p.edit)) message_ = "Use Pattern mode outside a take";
        else message_ = seq.queued >= 0 ? "Queued for the pattern end" : "Playback pattern selected";
    } else if (key == "queue_cancel") {
        seq.queued = -1;
        message_ = "Queue cleared";
    } else if (key == "pattern_delete" || key == "increase" || key == "decrease") {
        if (seq.armed >= 0 || seq.recording >= 0) { message_ = "Finish or cancel the take"; return; }
        const bool remove = key == "pattern_delete";
        if (seq.playing && (p.edit == seq.sound || (remove && (p.song_mode || p.edit == seq.queued)))) {
            message_ = "Stop playback for this change";
            return;
        }
        const std::string confirmation(key);
        if (remove) {
            const auto refs = lab_pattern_references(&p, pattern.id);
            if (confirm_ != confirmation) {
                confirm_ = confirmation;
                message_ = "Repeat Delete: removes " + std::to_string(refs) + " song entries";
                return;
            }
            if (!lab_pattern_delete(&p, p.edit)) { message_ = "Keep at least one pattern"; return; }
            entry_ = std::min(entry_, std::max(0, p.entry_count - 1));
            reset_cursor();
        } else {
            const int bars = key == "increase" ? pattern.bars * 2 : pattern.bars / 2;
            if (!lab_bars_valid(bars)) return;
            if (bars < pattern.bars) {
                const auto trim = lab_pattern_trim(&pattern, bars, false);
                if ((trim.notes || trim.points || trim.ends) && confirm_ != confirmation) {
                    confirm_ = confirmation;
                    message_ = "Repeat: drop " + std::to_string(trim.notes) + " notes, " +
                               std::to_string(trim.points) + " pts, trim " + std::to_string(trim.ends);
                    return;
                }
                lab_pattern_trim(&pattern, bars, true);
            } else pattern.bars = bars;
            editor_.bar = std::min(editor_.bar, bars - 1);
            editor_.tone = 0;
        }
        ++seq.revision;
        confirm_.clear();
    }
}

void PolyphonicViewModel::arrangement(model::PolyphonicSession& s, std::string_view key) {
    auto& seq = s.seq;
    auto& p = seq.project;
    if (key == "entry_previous" || key == "entry_next") {
        entry_ = lab_clamp(entry_ + (key == "entry_next" ? 1 : -1), 0, std::max(0, p.entry_count - 1));
        return;
    }
    if (key == "song_loop") {
        p.song_loop = !p.song_loop;
        ++seq.revision;
        return;
    }
    if (seq.playing || seq.armed >= 0 || seq.song_finished) { message_ = "Stop playback and finish any take"; return; }
    auto& entry = p.entries[entry_];
    if (key == "entry_add") {
        if (p.entry_count == LAB_ENTRIES) { message_ = "Arrangement full"; return; }
        if (p.entry_count) ++entry_;
        std::move_backward(p.entries + entry_, p.entries + p.entry_count, p.entries + p.entry_count + 1);
        p.entries[entry_] = {p.patterns[p.edit].id, 1};
        ++p.entry_count;
    } else if (!p.entry_count) { message_ = "Add the edit pattern first"; return; }
    else if (key == "entry_remove") {
        std::move(p.entries + entry_ + 1, p.entries + p.entry_count, p.entries + entry_);
        --p.entry_count;
        entry_ = std::min(entry_, std::max(0, p.entry_count - 1));
    } else if (key == "entry_pattern") entry.pattern = p.patterns[p.edit].id;
    else if (key == "entry_up" || key == "entry_down") {
        const int next = lab_clamp(entry_ + (key == "entry_down" ? 1 : -1), 0, p.entry_count - 1);
        std::swap(p.entries[entry_], p.entries[next]);
        entry_ = next;
    } else if (key == "increase" || key == "decrease") {
        entry.repeats = lab_clamp(entry.repeats + (key == "increase" ? 1 : -1), 1, LAB_REPEATS);
    } else return;
    ++seq.revision;
}

void PolyphonicViewModel::change_parameter(const InstrumentDescriptor& d, int delta) {
    const int count = d.parameter_count;
    for (int i = 0; i < count; ++i) {
        parameter_ = (parameter_ + delta + count) % count;
        const auto& parameter = d.parameters[parameter_];
        if (parameter.voice == scope_ && (card_ != PolyCard::Automation || parameter.automatable)) return;
    }
}

void PolyphonicViewModel::change_scope(const InstrumentDescriptor& d) {
    if (!d.voice_count) return;
    const auto voice = instrument_voice(&d, scope_);
    const auto next = (voice + 2) % (d.voice_count + 1);
    scope_ = next ? d.voices[next - 1].note : 0;
    if (scope_) editor_.lane = scope_;
    parameter_ = d.parameter_count - 1;
    change_parameter(d, 1);
}

void PolyphonicViewModel::adjust(model::PolyphonicSession& s, int delta) {
    auto& p = s.seq.project;
    auto& track = p.tracks[editor_.track];
    const auto& d = s.descriptor(editor_.track);
    const bool drums = track.kind == TRACK_DRUM;
    switch (card_) {
        case PolyCard::Edit: {
            static constexpr LabEdit actions[]{ED_PITCH, ED_VELOCITY, ED_DURATION};
            message_ = lab_edit(&editor_, &s.seq, drums ? ED_VELOCITY : actions[edit_field_],
                                delta * (drums ? 4 : edit_field_ == 2 ? LAB_STEP/4 : 1));
            break;
        }
        case PolyCard::Mix:
            if (mix_field_ == 0) {
                if (drums) {
                    auto next = static_cast<EngineId>(ENGINE_6W6 +
                        (track.engine - ENGINE_6W6 + delta + DRUM_KITS) % DRUM_KITS);
                    if (lab_change_engine(&s.seq, editor_.track, next)) {
                        message_ = "Other kits' automation parked";
                        parameter_ = scope_ = 0;
                        if (instrument_voice(&s.descriptor(editor_.track), editor_.lane) < 0)
                            editor_.lane = 36;
                    } else message_ = "Finish or cancel the drum take";
                    break;
                }
                const auto* chosen = std::find_if(d.patches, d.patches + d.patch_count,
                                                   [&](const auto& patch) { return patch.id == track.patch; });
                auto index = static_cast<int>(chosen - d.patches);
                const auto count = static_cast<int>(d.patch_count);
                lab_change_patch(&s.seq, editor_.track, d.patches[(index + delta + count) % count].id);
            } else {
                lab_level(&s.seq, editor_.track, lab_clamp(track.level + delta * 5, 0, 100));
            }
            break;
        case PolyCard::Timing:
            if (time_field_ == 0) {
                lab_tempo(&s.seq, lab_clamp(p.bpm + delta * 5, 40, 240));
                break;
            }
            if (time_field_ == 1) p.swing = lab_clamp(p.swing + delta * 5, 50, 75);
            else track.swing = lab_clamp((track.swing ? track.swing : p.swing) + delta * 5, 50, 75);
            lab_swing(&s.seq);
            ++s.seq.revision;
            break;
        case PolyCard::Kit:
        case PolyCard::Automation: {
            if (!drums && card_ == PolyCard::Kit) break;
            const int k = drums ? track.engine - ENGINE_6W6 : 0;
            auto& pattern = p.patterns[p.edit];
            auto& kit = drums ? pattern.kits[k] : pattern.levels[editor_.track];
            const int param = drums ? parameter_ : 0;
            const int min = drums ? d.parameters[param].minimum : 0;
            const int max = drums ? d.parameters[param].maximum : 100;
            auto& override = p.base[k][param];
            if (card_ == PolyCard::Kit) {
                const int base = override ? override - 1 : d.parameters[param].initial;
                override = 1 + lab_clamp(base + delta, min, max);
            } else {
                const int step = editor_.bar * LAB_STEPS + editor_.step;
                const int slot = lab_automation_find(&kit, param, step);
                if (slot < 0) { message_ = "Add a point before editing"; break; }
                const auto value = lab_clamp(kit.events[slot].value + delta * (drums ? 1 : 5), min, max);
                lab_automation_set(&kit, param, step, value);
            }
            ++s.seq.revision;
            break;
        }
        case PolyCard::Midi:
            s.change_channel(editor_.track, 1 + (track.channel + delta + 15) % 16);
            break;
        default: break;
    }
}

void PolyphonicViewModel::action(std::string_view key) {
    message_.clear();
    if (key == "demo" || key == "example_song") { load(key); return; }
    if (confirm_ != key) confirm_.clear();
    if (key == "save" && !name_.empty()) { save(true); return; }
    if (key == "save" || key == "save_as" || key == "load") {
        card_ = PolyCard::Files;
        file_ = key == "load" ? File::Load : File::SaveAs;
        typed_.clear();
        return;
    }
    if (key == "next_card" || key == "previous_card") {
        const int count = static_cast<int>(PolyCard::Count);
        card_ = static_cast<PolyCard>((static_cast<int>(card_) + (key == "next_card" ? 1 : count - 1)) % count);
        return;
    }
    if (key == "new_project") {
        if (!allow_discard(key)) return;
        auto project = std::make_unique<LabProject>();
        lab_project_init(project.get());
        app_.install_polyphonic(*project);
        reset();
        app_.with_polyphonic([&](auto& s) { saved_revision_ = s.seq.revision; });
        message_ = "New project";
        return;
    }
    if (key == "files") { card_ = PolyCard::Files; return; }
    if (key == "edit") { card_ = PolyCard::Edit; return; }
    if (key == "patterns") { card_ = PolyCard::Patterns; return; }
    if (key == "arrangement") { card_ = PolyCard::Song; return; }
    if (key == "entry_play") {
        bool allowed = false;
        app_.with_polyphonic([&](auto& s) { allowed = s.seq.project.song_mode && s.seq.armed < 0; });
        if (!allowed || !app_.start_polyphonic_entry(entry_)) message_ = "Stop and select Song mode";
        return;
    }
    if (key == "live") { card_ = card_ == PolyCard::Live ? PolyCard::Edit : PolyCard::Live; return; }
    if (key == "track_a" || key == "track_b" || key == "track_drums") {
        editor_.track = key == "track_a" ? 0 : key == "track_b" ? 1 : LAB_DRUM;
        editor_.tone = 0;
        return;
    }
    if (key == "octave_down" || key == "octave_up") {
        editor_.octave = lab_clamp(editor_.octave + (key == "octave_up" ? 1 : -1), 0, 8);
        return;
    }
    if (key == "play") {
        bool empty = false;
        app_.with_polyphonic([&](auto& s) {
            empty = s.seq.project.song_mode && !s.seq.project.entry_count && s.seq.armed < 0 && !s.playing();
        });
        if (empty) message_ = "Song is empty. Add a pattern";
        else app_.toggle_playback();
        return;
    }
    app_.with_polyphonic([&](auto& s) {
        auto& p = s.seq.project;
        auto& pattern = p.patterns[p.edit];
        auto& track = s.seq.project.tracks[editor_.track];
        const auto& d = s.descriptor(editor_.track);
        const bool drums = track.kind == TRACK_DRUM;
        const bool controls = card_ == PolyCard::Kit || card_ == PolyCard::Automation;
        if (key == "arm") { lab_arm(&s.seq, editor_.track); card_ = PolyCard::Live; }
        else if (key == "panic") { s.panic(); held_ = {}; app_.stop_recording(); }
        else if (key == "transport_mode") {
            if (s.playing() || s.seq.armed >= 0) message_ = "Stop before switching transport mode";
            else { p.song_mode = !p.song_mode; ++s.seq.revision; }
        } else if (card_ == PolyCard::Patterns) patterns(s, key);
        else if (card_ == PolyCard::Song) arrangement(s, key);
        else if (key == "rotate_left" || key == "rotate_right") {
            lab_pattern_rotate(&pattern, editor_.track, key == "rotate_left" ? -1 : 1);
            lab_pattern_changed(&s.seq, editor_.track);
            ++s.seq.revision;
            editor_.tone = 0;
        } else if (key == "bar" || key == "bar_previous") {
            editor_.bar = (editor_.bar + pattern.bars + (key == "bar" ? 1 : -1)) % pattern.bars;
            editor_.tone = 0;
        }
        else if (key == "step_left" || key == "step_right") {
            editor_.step = (editor_.step + (key == "step_right" ? 1 : LAB_STEPS-1)) % LAB_STEPS;
            editor_.tone = 0;
        } else if ((key == "parameter_next" || key == "parameter_previous") && drums)
            change_parameter(d, key == "parameter_next" ? 1 : -1);
        else if (key == "point_add" || key == "point_remove" || (key == "factory" && drums)) {
            const int k = drums ? track.engine - ENGINE_6W6 : 0;
            const int param = drums ? parameter_ : 0;
            auto& kit = drums ? pattern.kits[k] : pattern.levels[editor_.track];
            auto& base = p.base[k][param];
            if (key == "factory") {
                base = 0;
                ++s.seq.revision;
            } else {
                const int step = editor_.bar * LAB_STEPS + editor_.step;
                const int slot = lab_automation_find(&kit, param, step);
                if (key == "point_add" && slot >= 0) return;
                const int value = !drums ? track.level : base ? base - 1 : d.parameters[param].initial;
                if (lab_automation_set(&kit, param, step, key == "point_add" ? value : -1))
                    ++s.seq.revision;
                else message_ = key == "point_add" ? "Automation full" : "No point here";
            }
        } else if (key == "lane_mute" && drums) {
            track.lane_mutes ^= 1u << drum_lane(editor_.lane);
            ++s.seq.revision;
        } else if (key == "hit" && drums) {
            message_ = lab_edit(&editor_, &s.seq, ED_ADD, editor_.lane);
        } else if (key == "tone" || key == "lane_previous") {
            if (drums) {
                const int current = instrument_voice(&d, editor_.lane);
                const int next = (current + d.voice_count + (key == "tone" ? 1 : -1)) % d.voice_count;
                editor_.lane = d.voices[next].note;
                editor_.tone = 0;
                return;
            }
            int slots[LAB_NOTES];
            const int count = lab_tones(&editor_, &pattern, slots);
            editor_.tone = count ? (editor_.tone + 1) % count : 0;
        } else if (key == "delete") message_ = lab_edit(&editor_, &s.seq, ED_DELETE, 0);
        else if (key == "copy") message_ = lab_edit(&editor_, &s.seq, ED_COPY, 0);
        else if (key == "paste") message_ = lab_edit(&editor_, &s.seq, ED_PASTE, 0);
        else if (key == "transpose_up" || key == "transpose_down" || key == "octave_bar_up" || key == "octave_bar_down") {
            const int amount = key[0] == 'o' ? 12 : 1;
            message_ = lab_edit(&editor_, &s.seq, ED_TRANSPOSE, key.substr(key.size()-2) == "up" ? amount : -amount);
        } else if (key == "field") {
            if (controls && drums) change_scope(d);
            if (card_ == PolyCard::Edit && !drums) edit_field_ = (edit_field_ + 1) % 3;
            if (card_ == PolyCard::Mix) mix_field_ = (mix_field_ + 1) % 2;
            if (card_ == PolyCard::Timing) time_field_ = (time_field_ + 1) % 3;
        } else if (key == "decrease" || key == "increase") adjust(s, key == "increase" ? 1 : -1);
        else if (key == "mute") lab_mute(&s.seq, editor_.track);
        else if (key == "inherit") {
            s.seq.project.tracks[editor_.track].swing = 0;
            ++s.seq.revision;
            lab_swing(&s.seq);
        } else if (key == "enable_midi") s.enable_midi();
    });
}

void PolyphonicViewModel::note(int input, int offset) {
    const int melodic_pitch = 12 * (editor_.octave + 1) + offset;
    confirm_.clear();
    message_.clear();
    app_.with_polyphonic([&](auto& s) {
        const auto& d = s.descriptor(editor_.track);
        if (d.kind == TRACK_DRUM && static_cast<unsigned>(offset) >= d.voice_count) return;
        const int pitch = d.kind == TRACK_DRUM ? d.voices[offset].note : melodic_pitch;
        if (pitch > 127) return;
        if (card_ == PolyCard::Edit) message_ = lab_edit(&editor_, &s.seq, ED_ADD, pitch);
        if (card_ != PolyCard::Live) return;
        auto which = std::find_if(held_.begin(), held_.end(), [input](auto h) { return h.key == input; });
        if (which != held_.end()) return;
        which = std::find_if(held_.begin(), held_.end(), [](auto h) { return !h.key; });
        if (which == held_.end()) return;
        const auto already = std::find_if(held_.begin(), held_.end(), [&](auto h) {
            return h.key && h.track == editor_.track && h.pitch == pitch;
        });
        if (already == held_.end()) s.keys(editor_.track, pitch, 96);
        *which = {input, editor_.track, pitch};
    });
}

void PolyphonicViewModel::release(int input) {
    const auto found = std::find_if(held_.begin(), held_.end(), [input](auto h) { return h.key == input; });
    if (found == held_.end()) return;
    auto h = *found;
    *found = {};
    if (std::any_of(held_.begin(), held_.end(), [h](auto other) {
            return other.key && h.track == other.track && h.pitch == other.pitch;
        })) return;
    app_.with_polyphonic([&](auto& s) { s.keys(h.track, h.pitch, 0); });
}

void PolyphonicViewModel::release_all() {
    app_.with_polyphonic([](auto& s) { s.release_keyboard(); });
    held_ = {};
}

PolyView PolyphonicViewModel::snapshot() {
    PolyView v;
    v.card = card_;
    v.scope = scope_;
    v.parameter = parameter_;
    v.editor.track = editor_.track;
    v.editor.bar = editor_.bar;
    v.editor.step = editor_.step;
    v.editor.tone = editor_.tone;
    v.editor.octave = editor_.octave;
    v.editor.lane = editor_.lane;
    v.field = card_ == PolyCard::Edit ? edit_field_ : card_ == PolyCard::Mix ? mix_field_ : time_field_;
    v.name = naming() ? typed_ : name_;
    v.naming = naming();
    switch (file_) {
        case File::SaveAs: v.prompt = "Save project as"; break;
        case File::Load: v.prompt = "Open project"; break;
        case File::Create: v.prompt = "New one-bar pattern"; break;
        case File::Duplicate: v.prompt = "Name the duplicate"; break;
        case File::Rename: v.prompt = "New pattern name"; break;
        case File::None: break;
    }
    v.message = message_;
    v.wav = app_.recording_active();
    app_.with_polyphonic([&](auto& s) {
        const auto& seq = s.seq;
        const auto& p = seq.project;
        v.slot = p.edit;
        v.pattern = p.patterns[p.edit];
        std::copy_n(p.tracks, LAB_TRACKS, v.tracks.begin());
        const auto engine = p.tracks[LAB_DRUM].engine;
        std::copy_n(p.base[engine - ENGINE_6W6], DRUM_CONTROLS, v.base.begin());
        v.bpm = p.bpm;
        v.project_swing = p.swing;
        v.midi = p.midi;
        v.song = p.song_mode;
        v.loop = p.song_loop;
        v.entry = entry_;
        v.sounding_entry = seq.take_playback ? -1 : seq.entry;
        v.entry_count = p.entry_count;
        if (v.card == PolyCard::Patterns)
            for (int i = 0; i < LAB_PATTERNS; ++i)
                if (p.patterns[i].id) v.patterns[i] = p.patterns[i].name;
        if (v.card == PolyCard::Song)
            for (int i = 0; i < p.entry_count; ++i) {
                const auto& entry = p.entries[i];
                const int slot = lab_pattern_find(&p, entry.pattern);
                v.entries[i] = std::string(p.patterns[slot].name) + "  x" + std::to_string(entry.repeats);
            }
        v.instrument = &s.descriptor(editor_.track);
        v.armed = seq.armed;
        v.recording = seq.recording;
        if (seq.armed >= 0 || seq.take_playback) v.take = p.patterns[seq.take_pattern].name;
        v.dirty = seq.revision != saved_revision_;
        v.swing = seq.effective[editor_.track];
        if (s.playing()) {
            v.position = lab_playing_step(&seq, editor_.track);
            if (seq.sound == p.edit) v.playing_step = v.position;
            v.playing = p.patterns[seq.sound].name;
            if (seq.entry >= 0 && seq.recording < 0) {
                v.repeat = seq.repeat + 1;
                v.repeats = p.entries[seq.entry].repeats;
            }
        } else if (!p.song_mode) v.playing = p.patterns[lab_pattern_find(&p, p.playback_id)].name;
        if (seq.queued >= 0) v.queued = p.patterns[seq.queued].name;
        if (s.overflows() && v.message.empty()) v.message = "Input overflows " + std::to_string(s.overflows());
        if (s.seq.dropped && v.message.empty()) v.message = "Note capacity reached";
    });
    return v;
}
}
