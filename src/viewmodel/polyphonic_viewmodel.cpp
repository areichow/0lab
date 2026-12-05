// SPDX-License-Identifier: MIT
#include "polyphonic_viewmodel.h"
#include "data_home.h"
#include "polyphonic/project_file.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace viewmodel {

PolyphonicViewModel::PolyphonicViewModel(BaseViewModel& app) : app_(app) {
    const auto base = model::data_home();
    if (!base.empty()) directory_ = base / "polyphonic";
    reset();
}

void PolyphonicViewModel::reset() {
    editor_ = {};
    editor_.octave = 3;
    editor_.lane = 36;
    parameter_ = scope_ = 0;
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
    LabProject project{};
    unsigned revision = 0;
    app_.with_polyphonic([&](auto& s) { project = s.seq.project; revision = s.seq.revision; });
    std::error_code ec;
    if (directory_.empty()) { message_ = "Project directory unavailable"; return; }
    std::filesystem::create_directories(directory_, ec);
    if (ec) { message_ = "Cannot create project directory"; return; }
    const auto& name = replace ? name_ : typed_;
    const char* error = poly_file_save(directory_.string().c_str(), name.c_str(), &project, replace);
    if (error) { message_ = error; return; }
    saved_revision_ = revision;
    name_ = name;
    file_ = File::None;
    message_ = "Saved " + name_;
    std::fprintf(stderr, "Polyphonic %s\n", message_.c_str());
}

void PolyphonicViewModel::load(bool demo) {
    if (!allow_discard(demo ? "demo" : "load")) return;
    LabProject project{};
    if (demo) lab_project_groove(&project);
    else {
        if (directory_.empty()) { message_ = "Project directory unavailable"; return; }
        const char* error = poly_file_load(directory_.string().c_str(), typed_.c_str(), &project);
        if (error) { message_ = error; return; }
    }
    held_ = {};
    editor_.lane = 36;
    parameter_ = scope_ = 0;
    app_.install_polyphonic(project);
    name_ = demo ? "" : typed_;
    app_.with_polyphonic([&](auto& s) { saved_revision_ = s.seq.revision - demo; });
    file_ = File::None;
    confirm_.clear();
    message_ = demo ? "Groove demo loaded" : "Loaded " + name_;
    std::fprintf(stderr, "Polyphonic %s\n", message_.c_str());
}

void PolyphonicViewModel::name_key(char value) {
    if (!naming()) return;
    if (value == '\n') {
        if (file_ == File::SaveAs) save(false);
        else load(false);
        return;
    }
    confirm_.clear();
    message_.clear();
    if (value == '\x1b') file_ = File::None;
    else if (value == '\b') {
        if (!typed_.empty()) typed_.pop_back();
    } else if (typed_.size() < 20 && (std::isalnum(static_cast<unsigned char>(value)) ||
               value == '_' || value == '-')) {
        typed_ += static_cast<char>(std::toupper(static_cast<unsigned char>(value)));
    }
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
            if (!drums) break;
            auto& kit = p.kits[track.engine - ENGINE_6W6];
            const auto& descriptor = d.parameters[parameter_];
            const int base = kit.base[parameter_] ? kit.base[parameter_] - 1 : descriptor.initial;
            if (card_ == PolyCard::Kit) {
                kit.base[parameter_] = 1 + lab_clamp(base + delta, descriptor.minimum, descriptor.maximum);
            } else {
                const int step = editor_.bar * LAB_STEPS + editor_.step;
                const int slot = lab_automation_find(&kit, parameter_, step);
                if (slot < 0) { message_ = "Add a point before editing"; break; }
                const auto value = lab_clamp(kit.events[slot].value + delta, descriptor.minimum, descriptor.maximum);
                lab_automation_set(&kit, parameter_, step, value);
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
    if (key == "demo") { load(true); return; }
    confirm_.clear();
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
    if (key == "edit") { card_ = PolyCard::Edit; return; }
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
    if (key == "play") { app_.toggle_playback(); return; }
    app_.with_polyphonic([&](auto& s) {
        auto& track = s.seq.project.tracks[editor_.track];
        const auto& d = s.descriptor(editor_.track);
        const bool drums = track.kind == TRACK_DRUM;
        const bool controls = card_ == PolyCard::Kit || card_ == PolyCard::Automation;
        if (key == "arm") { lab_arm(&s.seq, editor_.track); card_ = PolyCard::Live; }
        else if (key == "panic") { s.panic(); held_ = {}; app_.stop_recording(); }
        else if (key == "bar") { editor_.bar = (editor_.bar + 1) % s.seq.project.bars; editor_.tone = 0; }
        else if (key == "step_left" || key == "step_right") {
            editor_.step = (editor_.step + (key == "step_right" ? 1 : LAB_STEPS-1)) % LAB_STEPS;
            editor_.tone = 0;
        } else if ((key == "parameter_next" || key == "parameter_previous") && drums)
            change_parameter(d, key == "parameter_next" ? 1 : -1);
        else if ((key == "point_add" || key == "point_remove" || key == "factory") && drums) {
            auto& kit = s.seq.project.kits[track.engine - ENGINE_6W6];
            if (key == "factory") {
                kit.base[parameter_] = 0;
                ++s.seq.revision;
            } else {
                const int step = editor_.bar * LAB_STEPS + editor_.step;
                const int slot = lab_automation_find(&kit, parameter_, step);
                const auto& parameter = d.parameters[parameter_];
                if (key == "point_add" && slot >= 0) return;
                const int base = kit.base[parameter_] ? kit.base[parameter_] - 1 : parameter.initial;
                if (lab_automation_set(&kit, parameter_, step, key == "point_add" ? base : -1))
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
            const int count = lab_tones(&editor_, &s.seq.project, slots);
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
    v.editor = editor_;
    v.field = card_ == PolyCard::Edit ? edit_field_ : card_ == PolyCard::Mix ? mix_field_ : time_field_;
    v.name = naming() ? typed_ : name_;
    v.naming = naming();
    v.prompt = file_ == File::SaveAs ? "Save project as" : file_ == File::Load ? "Open project" : "";
    v.message = message_;
    v.wav = app_.recording_active();
    app_.with_polyphonic([&](auto& s) {
        v.project = s.seq.project;
        v.instrument = &s.descriptor(editor_.track);
        v.armed = s.seq.armed;
        v.recording = s.seq.recording;
        v.dirty = s.seq.revision != saved_revision_;
        v.swing = s.seq.effective[editor_.track];
        if (s.playing()) {
            const auto ticks = phrase_unwarp(s.seq.position, v.swing);
            v.playing_step = static_cast<unsigned long long>(ticks) / LAB_STEP % (v.project.bars * LAB_STEPS);
        }
        if (s.overflows() && v.message.empty()) v.message = "Input overflows " + std::to_string(s.overflows());
        if (s.seq.dropped && v.message.empty()) v.message = "Note capacity reached";
    });
    return v;
}
}
