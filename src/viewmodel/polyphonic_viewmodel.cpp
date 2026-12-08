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
    selected_id_ = 1;
    track_overview_ = true;
    editor_.octave = 3;
    editor_.lane = 36;
    parameter_ = scope_ = entry_ = 0;
    card_ = PolyCard::Edit;
    edit_field_ = mix_field_ = time_field_ = midi_field_ = 0;
    name_.clear();
    message_.clear();
    clear_confirmation();
    file_ = File::None;
    held_ = {};
    encoder_view_ = false;
    copied_point_ = -1;
    saved_revision_ = 0;
}

void PolyphonicViewModel::suspend() {
    release_all();
    parked_ = std::make_unique<LabProject>();
    app_.with_polyphonic([&](auto& s) {
        *parked_ = s.seq.project;
        parked_dirty_ = s.seq.revision != saved_revision_;
    });
    clear_confirmation();
}

void PolyphonicViewModel::resume() {
    if (!parked_) return;
    if (!app_.install_polyphonic(*parked_)) {
        message_ = "Could not prepare saved instruments";
        return;
    }
    app_.with_polyphonic([&](auto& s) {
        s.select_encoder_track(editor_.track);
        saved_revision_ = s.seq.revision - parked_dirty_;
    });
    parked_.reset();
}

void PolyphonicViewModel::browse_projects(int delta) {
    if (file_ != File::Load || open_names_.empty()) return;
    const auto count = static_cast<int>(open_names_.size());
    open_index_ = open_index_ < 0 ? (delta > 0 ? 0 : count - 1) :
        (open_index_ + delta + count) % count;
    typed_ = open_names_[open_index_];
    clear_confirmation();
}

bool PolyphonicViewModel::dirty() {
    if (parked_) return parked_dirty_;
    bool changed = false;
    app_.with_polyphonic([&](auto& s) {
        changed = s.seq.revision != saved_revision_ || s.seq.armed >= 0 || s.seq.recording >= 0;
    });
    return changed;
}

void PolyphonicViewModel::discard_or(std::string action, std::function<void()> accept) {
    if (!dirty()) { accept(); return; }
    confirmation_ = {std::move(accept), std::move(action), name_.empty() ? "Current project" : name_,
                     "Unsaved edits and takes will be lost"};
}

bool PolyphonicViewModel::confirm_edit(std::string_view key, std::string title, std::string target, std::string detail) {
    if (confirmed_) return true;
    confirmation_ = {[this, key = std::string(key)] {
        confirmed_ = true;
        action(key);
        confirmed_ = false;
    }, std::move(title), std::move(target), std::move(detail)};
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

void PolyphonicViewModel::load(std::string_view demo, bool confirmed) {
    if (!confirmed) {
        discard_or("Open project", [this, demo = std::string(demo)] { load(demo, true); });
        return;
    }
    auto project = std::make_unique<LabProject>();
    if (demo == "demo") lab_project_groove(project.get());
    else {
        const bool example = demo == "example_song" || demo == "filter_sweep" || demo == "multitrack_demo" || demo == "large_groove" || demo == "external_template" || demo == "mixed_project";
        const auto& folder = example ? examples_ : directory_;
        if (folder.empty()) { message_ = example ? "Example song unavailable" : "Project directory unavailable"; return; }
        const char* error = poly_file_load(folder.string().c_str(), demo == "large_groove" ? "large-groove" : demo == "external_template" ? "external-16" : demo == "mixed_project" ? "mixed-32" : demo == "filter_sweep" ? "filter-sweep" : demo == "multitrack_demo" ? "multitrack-demo" : example ? "arrangement-demo" : typed_.c_str(), project.get());
        if (error) { message_ = error; return; }
    }
    if (!app_.install_polyphonic(*project)) { message_ = "Could not prepare project instruments"; return; }
    held_ = {};
    app_.with_polyphonic([&](auto& s) { select_track(s, s.seq.project.order[0]); });
    reset_cursor();
    entry_ = 0;
    name_ = demo.empty() ? typed_ : "";
    app_.with_polyphonic([&](auto& s) { s.select_encoder_track(editor_.track); });
    app_.with_polyphonic([&](auto& s) { saved_revision_ = s.seq.revision - !demo.empty(); });
    file_ = File::None;
    clear_confirmation();
    message_ = demo == "multitrack_demo" ? "Multitrack demo loaded" : demo == "filter_sweep" ? "Filter Sweep loaded" : demo == "example_song" ? "Example song loaded" : demo == "demo" ? "Groove demo loaded" : "Loaded " + name_;
    std::fprintf(stderr, "Polyphonic %s\n", message_.c_str());
}

void PolyphonicViewModel::name_key(char value) {
    if (!naming()) return;
    if (value == '\n') {
        if (file_ == File::SaveAs) save(false);
        else if (file_ == File::Load) load({});
        else if (file_ >= File::NewSynth) name_track();
        else name_pattern();
        return;
    }
    clear_confirmation();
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

void PolyphonicViewModel::select_track(model::PolyphonicSession& session, int slot) {
    const auto& track = session.seq.project.tracks[slot];
    editor_.track = slot;
    selected_id_ = track.id;
    editor_.tone = parameter_ = scope_ = 0;
    editor_.lane = 36;
    mix_field_ = midi_field_ = 0;
    session.select_encoder_track(slot);
}

void PolyphonicViewModel::name_track() {
    if (!lab_pattern_name(typed_.c_str())) { message_ = "Enter a track name"; return; }
    app_.with_polyphonic([&](auto& s) {
        auto& p = s.seq.project;
        const int selected = lab_track_find(&p, selected_id_);
        if (selected < 0) return;
        if (file_ == File::RenameTrack) {
            std::snprintf(p.tracks[selected].name, sizeof p.tracks[selected].name, "%s", typed_.c_str());
            ++s.seq.revision;
        } else {
            const auto engine = file_ == File::NewDrum ? ENGINE_6W6 : file_ == File::NewMidi ? ENGINE_MIDI : ENGINE_AMY;
            const int track = s.add_track(engine, typed_.c_str(), file_ == File::DuplicateTrack ? selected : -1);
            if (track < 0) {
                if (p.track_count == LAB_TRACKS) message_ = "All 32 track slots are full";
                else if (file_ == File::NewDrum || (file_ == File::DuplicateTrack && p.tracks[selected].kind == TRACK_DRUM))
                    message_ = "16 internal tracks maximum; check kit resources";
                else message_ = "Limit: 16 internal/16 MIDI, 32 voices, 208 oscs";
                return;
            }
            select_track(s, track);
        }
        file_ = File::None;
    });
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
        if (remove) {
            const auto refs = lab_pattern_references(&p, pattern.id);
            if (!confirm_edit(key, "Delete pattern", pattern.name,
                "All pattern data and " + std::to_string(refs) + " song entries lost")) return;
            if (!lab_pattern_delete(&p, p.edit)) { message_ = "Keep at least one pattern"; return; }
            entry_ = std::min(entry_, std::max(0, p.entry_count - 1));
            reset_cursor();
        } else {
            const int bars = key == "increase" ? pattern.bars * 2 : pattern.bars / 2;
            if (!lab_bars_valid(bars)) return;
            if (bars < pattern.bars) {
                const auto trim = lab_pattern_trim(&p, &pattern, bars, false);
                if ((trim.notes || trim.points || trim.ends) &&
                    !confirm_edit(key, "Trim pattern", std::string(pattern.name) + " to " + std::to_string(bars) + " bars",
                        std::to_string(trim.notes) + " notes, " + std::to_string(trim.points) + " points lost, " +
                        std::to_string(trim.ends) + " clipped")) return;
                lab_pattern_trim(&p, &pattern, bars, true);
            } else pattern.bars = bars;
            editor_.bar = std::min(editor_.bar, bars - 1);
            editor_.tone = 0;
        }
        ++seq.revision;
        clear_confirmation();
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
        if (!confirm_edit(key, "Delete song entry", "Entry " + std::to_string(entry_ + 1),
            "Removes the pattern reference and repeats")) return;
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

void PolyphonicViewModel::change_parameter(const LabProject& p, int delta) {
    const auto& d = *lab_descriptor(&p, editor_.track);
    const int count = d.parameter_count;
    for (int i = 0; i < count; ++i) {
        parameter_ = (parameter_ + delta + count) % count;
        const auto& parameter = d.parameters[parameter_];
        if (parameter.voice == scope_ && lab_parameter_available(&p, editor_.track, parameter_) &&
            (card_ != PolyCard::Automation || parameter.automatable)) return;
    }
}

void PolyphonicViewModel::change_scope(const LabProject& p) {
    const auto& d = *lab_descriptor(&p, editor_.track);
    if (!d.voice_count) return;
    const auto voice = instrument_voice(&d, scope_);
    const auto next = (voice + 2) % (d.voice_count + 1);
    scope_ = next ? d.voices[next - 1].note : 0;
    if (scope_) editor_.lane = scope_;
    parameter_ = d.parameter_count - 1;
    change_parameter(p, 1);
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
            if (track.engine == ENGINE_MIDI) { message_ = "Set MIDI CCs on the MIDI and Instrument cards"; break; }
            if (track_overview_) {
                s.set_parameter(editor_.track, lab_mix_level_index(&d), track.level + delta * 5);
                break;
            }
            if (mix_field_ == 0) {
                if (drums) {
                    auto next = static_cast<EngineId>(ENGINE_6W6 +
                        (track.engine - ENGINE_6W6 + delta + DRUM_KITS) % DRUM_KITS);
                    if (s.change_kit(editor_.track, next)) {
                        message_ = "Other kits' automation parked";
                        parameter_ = scope_ = 0;
                        if (instrument_voice(&s.descriptor(editor_.track), editor_.lane) < 0)
                            editor_.lane = 36;
                    } else message_ = "Kit unavailable, recording armed, or CC conflict";
                    break;
                }
                const auto* chosen = std::find_if(d.patches, d.patches + d.patch_count,
                                                   [&](const auto& patch) { return patch.id == track.patch; });
                auto index = static_cast<int>(chosen - d.patches);
                const auto count = static_cast<int>(d.patch_count);
                if (lab_change_patch(&s.seq, editor_.track, d.patches[(index + delta + count) % count].id)) {
                    parameter_ = 0;
                    message_ = "Patch loaded. Overrides reset";
                } else message_ = "Patch refused by voice or oscillator budget";
            } else if (mix_field_ == 1) {
                s.set_parameter(editor_.track, lab_mix_level_index(&d), track.level + delta * 5);
            } else if (mix_field_ == 2) {
                s.set_parameter(editor_.track, lab_mix_pan_index(&d), track.pan + 50 + delta * 5);
            } else if (!drums) {
                const int next = lab_clamp(delta > 0 ? track.voices * 2 : track.voices / 2, 1, LAB_MAX_TRACK_VOICES);
                if (next != track.voices && !lab_change_voices(&s.seq, editor_.track, next))
                    message_ = "Polyphony refused by voice or oscillator budget";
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
            const int t = editor_.track;
            auto& kit = *lab_parameter_lane(&p, t, p.edit);
            const auto& control = d.parameters[parameter_];
            const int amount = control.native_control == MIX_NATIVE_LEVEL || control.native_control == MIX_NATIVE_PAN ? 5 : 1;
            if (card_ == PolyCard::Kit) {
                s.set_parameter(t, parameter_, s.parameter_value(t, parameter_) + delta * amount);
            } else {
                const int step = editor_.bar * LAB_STEPS + editor_.step;
                const int slot = lab_automation_find(&kit, parameter_, step);
                if (slot < 0) { message_ = "Add a point before editing"; break; }
                const int value = lab_clamp(kit.events[slot].value + delta * amount, control.minimum, control.maximum);
                if (value != kit.events[slot].value) {
                    lab_automation_set(&kit, parameter_, step, value);
                    ++s.seq.revision;
                }
            }
            break;
        }
        case PolyCard::Midi: {
            const int t = editor_.track;
            if (track.engine != ENGINE_MIDI || midi_field_ == 0) {
                s.change_channel(t, 1 + (track.channel + delta + 15) % 16);
                break;
            }
            if (midi_field_ == 1) {
                auto ports = app_.external_status().midi_ports;
                ports.insert(ports.begin(), "");
                const auto found = std::find(ports.begin(), ports.end(), track.output);
                const int size = ports.size();
                const int current = found == ports.end() ? 0 : found - ports.begin();
                if (!s.change_output(t, ports[(current + delta + size) % size].c_str(),
                                      track.send_channel, track.monitor))
                    message_ = "Invalid MIDI destination or channel";
            } else if (midi_field_ == 2) {
                if (!s.change_output(t, track.output, 1 + (track.send_channel + delta + 15) % 16, track.monitor))
                    message_ = "Invalid MIDI destination or channel";
            } else if (midi_field_ == 3) {
                s.change_output(t, track.output, track.send_channel, !track.monitor);
            } else if (midi_field_ == 4) {
                s.change_program(t, lab_clamp(track.program + delta, 0, 128));
            } else {
                s.change_output_cc(t, midi_field_ - 5, delta);
            }
            break;
        }
        default: break;
    }
}

void PolyphonicViewModel::action(std::string_view key) {
    message_.clear();
    if (key == "demo" || key == "example_song" || key == "filter_sweep" || key == "multitrack_demo" || key == "large_groove" || key == "external_template" || key == "mixed_project") { load(key); return; }
    if (confirming()) return;
    if (key == "save" && !name_.empty()) { save(true); return; }
    if (key == "save" || key == "save_as" || key == "load") {
        card_ = PolyCard::Files;
        file_ = key == "load" ? File::Load : File::SaveAs;
        typed_.clear();
        if (file_ == File::Load) {
            open_names_.clear();
            open_index_ = -1;
            std::error_code error;
            for (std::filesystem::directory_iterator it(directory_, error), end; !error && it != end; it.increment(error)) {
                const auto& path = it->path();
                const auto name = path.stem().string();
                std::error_code entry_error;
                if (path.extension() == ".zpoly" && lab_file_name(name.c_str()) && it->is_regular_file(entry_error))
                    open_names_.push_back(name);
            }
            std::sort(open_names_.begin(), open_names_.end());
        }
        return;
    }
    if (key == "next_card" || key == "previous_card") {
        const int count = static_cast<int>(PolyCard::Count);
        card_ = static_cast<PolyCard>((static_cast<int>(card_) + (key == "next_card" ? 1 : count - 1)) % count);
        return;
    }
    if (key == "new_project") {
        if (!confirmed_) {
            discard_or("Create project", [this] {
                confirmed_ = true;
                action("new_project");
                confirmed_ = false;
            });
            return;
        }
        auto project = std::make_unique<LabProject>();
        lab_project_init(project.get());
        app_.install_polyphonic(*project);
        reset();
        app_.with_polyphonic([&](auto& s) { saved_revision_ = s.seq.revision; });
        message_ = "New project";
        return;
    }
    if (key == "files") { card_ = PolyCard::Files; return; }
    if (key == "mixer") { card_ = PolyCard::Mix; return; }
    if (key == "instrument") { card_ = PolyCard::Kit; return; }
    if (key == "automation") { card_ = PolyCard::Automation; return; }
    if (key == "midi") { card_ = PolyCard::Midi; return; }
    if (key == "encoder_view") { encoder_view_ = !encoder_view_; return; }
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
    if (key == "track_a" || key == "track_b" || key == "track_drums" ||
        key == "track_next" || key == "track_previous" || key == "track_bank_next" || key == "track_bank_previous") {
        app_.with_polyphonic([&](auto& s) {
            const auto& p = s.seq.project;
            int pos = key == "track_a" ? 0 : key == "track_b" ? 1 : 2;
            if (key == "track_next" || key == "track_previous" || key == "track_bank_next" || key == "track_bank_previous") {
                const int before = lab_track_position(&p, editor_.track);
                if (key == "track_bank_next" || key == "track_bank_previous") {
                    const int banks = (p.track_count + 7) / 8;
                    const int bank = (before / 8 + banks + (key == "track_bank_next" ? 1 : -1)) % banks;
                    pos = std::min(bank * 8 + before % 8, int(p.track_count) - 1);
                } else pos = (before + p.track_count + (key == "track_next" ? 1 : -1)) % p.track_count;
            }
            if (pos < p.track_count) select_track(s, p.order[pos]);
        });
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
        if (key == "track_new_synth" || key == "track_new_drum" || key == "track_new_midi" || key == "track_duplicate" || key == "track_rename") {
            file_ = key == "track_new_synth" ? File::NewSynth : key == "track_new_drum" ? File::NewDrum :
                    key == "track_new_midi" ? File::NewMidi : key == "track_duplicate" ? File::DuplicateTrack : File::RenameTrack;
            typed_.clear();
            return;
        }
        if (key == "track_up" || key == "track_down") {
            if (lab_track_move(&p, editor_.track, key == "track_up" ? -1 : 1)) ++s.seq.revision;
            return;
        }
        if (key == "track_delete") {
            if (p.track_count == 1) { message_ = "Keep at least one track"; return; }
            if (!confirm_edit(key, "Delete track", track.name, "All track notes and automation removed")) return;
            const int old = lab_track_position(&p, editor_.track);
            if (s.delete_track(editor_.track))
                select_track(s, p.order[std::min(old, p.track_count - 1)]);
            clear_confirmation();
            return;
        }
        if (key == "track_overview") { track_overview_ = !track_overview_; return; }
        if (key == "midi_sync") {
            if (s.playing()) { message_ = "Stop before changing MIDI sync"; return; }
            if (track.engine != ENGINE_MIDI || !track.output[0]) {
                message_ = "Select a MIDI track with an output port";
                return;
            }
            if (std::string_view(p.sync_output) != track.output) {
                std::snprintf(p.sync_output, sizeof p.sync_output, "%s", track.output);
                p.sync_mode = 1;
            } else p.sync_mode = (p.sync_mode + 1) % 3;
            ++s.seq.revision;
            return;
        }
        if (key == "track_panic") { lab_panic_track(&s.seq, editor_.track); return; }
        const auto& d = s.descriptor(editor_.track);
        const bool drums = track.kind == TRACK_DRUM;
        const bool controls = card_ == PolyCard::Kit || card_ == PolyCard::Automation;
        if (key == "bank_next" || key == "bank_previous") {
            s.change_bank(editor_.track, key == "bank_next" ? 1 : -1);
            encoder_view_ = true;
        } else if (key == "cc_learn") s.learn_cc(editor_.track, parameter_);
        else if (key == "cc_clear") s.clear_cc(editor_.track, parameter_);
        else if (key == "write_automation") s.set_write(!s.writing());
        else if (key == "resume_automation") s.resume_automation();
        else if (key == "arm") { lab_arm(&s.seq, editor_.track); card_ = PolyCard::Live; }
        else if (key == "panic") { s.panic(); held_ = {}; app_.stop_recording(); }
        else if (key == "transport_mode") {
            if (s.playing() || s.seq.armed >= 0) message_ = "Stop before switching transport mode";
            else { p.song_mode = !p.song_mode; ++s.seq.revision; }
        } else if (card_ == PolyCard::Patterns) patterns(s, key);
        else if (card_ == PolyCard::Song) arrangement(s, key);
        else if (key == "rotate_left" || key == "rotate_right") {
            lab_pattern_rotate(&p, &pattern, editor_.track, key == "rotate_left" ? -1 : 1);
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
        } else if (key == "parameter_next" || key == "parameter_previous")
            change_parameter(p, key == "parameter_next" ? 1 : -1);
        else if (key == "factory") {
            s.reset_parameters(editor_.track, parameter_);
            message_ = drums ? "Factory value restored" : "ROM sound restored";
        } else if (key == "point_add" || key == "point_remove" || key == "point_copy" || key == "point_paste") {
            auto& kit = *lab_parameter_lane(&p, editor_.track, p.edit);
            const int step = editor_.bar * LAB_STEPS + editor_.step;
            const int slot = lab_automation_find(&kit, parameter_, step);
            if (key == "point_copy") {
                if (slot < 0) { message_ = "No point here"; return; }
                copied_point_ = kit.events[slot].value;
                message_ = "Point copied";
                return;
            }
            if (key == "point_add" && slot >= 0) return;
            if (key == "point_paste" && copied_point_ < 0) { message_ = "Copy a point first"; return; }
            const auto& control = d.parameters[parameter_];
            int value = lab_parameter_base(&p, editor_.track, parameter_);
            if (key == "point_remove") value = -1;
            if (key == "point_paste") value = lab_clamp(copied_point_, control.minimum, control.maximum);
            if (lab_automation_set(&kit, parameter_, step, value)) ++s.seq.revision;
            else message_ = key == "point_remove" ? "No point here" : "Automation full";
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
            const int count = lab_tones(&editor_, &pattern, track.kind, slots);
            editor_.tone = count ? (editor_.tone + 1) % count : 0;
        } else if (key == "delete") message_ = lab_edit(&editor_, &s.seq, ED_DELETE, 0);
        else if (key == "copy") message_ = lab_edit(&editor_, &s.seq, ED_COPY, 0);
        else if (key == "paste") message_ = lab_edit(&editor_, &s.seq, ED_PASTE, 0);
        else if (key == "transpose_up" || key == "transpose_down" || key == "octave_bar_up" || key == "octave_bar_down") {
            const int amount = key[0] == 'o' ? 12 : 1;
            message_ = lab_edit(&editor_, &s.seq, ED_TRANSPOSE, key.substr(key.size()-2) == "up" ? amount : -amount);
        } else if (key == "field") {
            if ((controls || card_ == PolyCard::Midi) && drums) change_scope(p);
            if (controls && d.engine == ENGINE_MIDI) change_parameter(p, 1);
            if (controls && d.engine == ENGINE_AMY) {
                const std::string_view group = amy_parameter_group(parameter_);
                do { change_parameter(p, 1); } while (group == amy_parameter_group(parameter_));
            }
            if (card_ == PolyCard::Edit && !drums) edit_field_ = (edit_field_ + 1) % 3;
            if (card_ == PolyCard::Mix) {
                if (track_overview_) track_overview_ = false;
                else mix_field_ = (mix_field_ + 1) % (drums ? 3 : 4);
            }
            if (card_ == PolyCard::Midi && d.engine == ENGINE_MIDI)
                midi_field_ = (midi_field_ + 1) % (5 + LAB_MIDI_CCS);
            if (card_ == PolyCard::Timing) time_field_ = (time_field_ + 1) % 3;
        } else if (key == "decrease" || key == "increase") adjust(s, key == "increase" ? 1 : -1);
        else if (key == "mute") lab_mute(&s.seq, editor_.track);
        else if (key == "solo") lab_solo(&s.seq, editor_.track);
        else if (key == "inherit") {
            s.seq.project.tracks[editor_.track].swing = 0;
            ++s.seq.revision;
            lab_swing(&s.seq);
        } else if (key == "enable_midi") s.enable_midi();
    });
}

void PolyphonicViewModel::note(int input, int offset) {
    const int melodic_pitch = 12 * (editor_.octave + 1) + offset;
    clear_confirmation();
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
            return h.key && h.track == selected_id_ && h.pitch == pitch;
        });
        if (already == held_.end()) s.keys(editor_.track, pitch, 96);
        *which = {input, selected_id_, pitch};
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
    app_.with_polyphonic([&](auto& s) { s.keys_for_track(h.track, h.pitch, 0); });
}

void PolyphonicViewModel::release_all() {
    app_.with_polyphonic([](auto& s) { s.release_keyboard(); });
    held_ = {};
}

PolyView PolyphonicViewModel::snapshot() {
    PolyView v;
    v.card = card_;
    v.track_overview = track_overview_;
    v.scope = scope_;
    v.parameter = parameter_;
    v.editor.track = editor_.track;
    v.editor.bar = editor_.bar;
    v.editor.step = editor_.step;
    v.editor.tone = editor_.tone;
    v.editor.octave = editor_.octave;
    v.editor.lane = editor_.lane;
    v.field = card_ == PolyCard::Edit ? edit_field_ : card_ == PolyCard::Mix ? mix_field_ :
              card_ == PolyCard::Midi ? midi_field_ : time_field_;
    v.name = naming() ? typed_ : name_;
    v.naming = naming();
    switch (file_) {
        case File::SaveAs: v.prompt = "Save project as"; break;
        case File::Load: v.prompt = open_names_.empty() ? "Open project" : "Open project  Up/Down browse"; break;
        case File::Create: v.prompt = "New one-bar pattern"; break;
        case File::Duplicate: v.prompt = "Name the duplicate"; break;
        case File::Rename: v.prompt = "New pattern name"; break;
        case File::NewSynth: v.prompt = "Name the new AMY track"; break;
        case File::NewDrum: v.prompt = "Name the new Schwung track"; break;
        case File::NewMidi: v.prompt = "Name the new MIDI track"; break;
        case File::DuplicateTrack: v.prompt = "Name the duplicate track"; break;
        case File::RenameTrack: v.prompt = "New track name"; break;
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
        const int t = editor_.track;
        v.track_count = p.track_count;
        v.track_position = lab_track_position(&p, t);
        std::copy_n(p.order, p.track_count, v.order.begin());
        v.oscillators = lab_oscillators(&p);
        v.voices = lab_voices(&p);
        v.peak = s.peak();
        v.clipped_frames = s.clipped_frames();
        v.sync_mode = p.sync_mode;
        v.sync_output = p.sync_output;
        for (int other = 0; other < LAB_TRACKS; ++other)
            if (other != t && p.tracks[other].id && p.tracks[other].channel == p.tracks[t].channel)
                v.shared_input = true;
        for (int i = 0; i < p.track_count; ++i) {
            const int slot = p.order[i];
            v.activity[slot] = s.recent_attack(slot);
            const auto& play = seq.playback[slot];
            for (int note = 0; note < 128 && !v.activity[slot]; ++note)
                v.activity[slot] = play.sequence[note] || play.held[LAB_KEYBOARD][note] ||
                                   play.held[LAB_MIDI][note] || play.sustained[note];
        }
        if (lab_parameter_available(&p, t, parameter_)) {
            v.base_value = lab_parameter_base(&p, t, parameter_);
            v.effective_value = s.parameter_value(t, parameter_);
            v.automatic = s.automated(t, parameter_);
            v.overridden = s.overridden(t, parameter_);
            v.cc = s.control_bank(t).cc[parameter_] - 1;
            const auto& d = s.descriptor(t);
            for (unsigned i = 0; i < d.parameter_count; ++i) {
                const auto& control = d.parameters[i];
                if (control.voice != scope_ || !lab_parameter_available(&p, t, i) ||
                    (card_ == PolyCard::Automation && !control.automatable)) continue;
                ++v.parameter_count;
                if (i <= static_cast<unsigned>(parameter_)) ++v.parameter_position;
            }
        }
        v.writing = s.writing();
        v.encoder_view = encoder_view_;
        if (v.card == PolyCard::Kit && encoder_view_) {
            v.bank = s.control_bank(t).bank + 1;
            v.banks = lab_control_bank_count(&p, t);
            const auto& d = s.descriptor(t);
            for (int i = 0; i < LAB_ENCODERS; ++i) {
                const int index = lab_encoder_parameter(&p, t, i);
                if (index < 0) continue;
                const auto& control = d.parameters[index];
                const int voice = instrument_voice(&d, control.voice);
                if (voice >= 0) v.encoders[i] = std::string(d.voices[voice].name) + " ";
                v.encoders[i] += control.name;
            }
        }
        if (v.message.empty()) v.message = s.parameter_status();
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
