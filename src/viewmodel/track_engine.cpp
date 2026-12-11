// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"

#include <algorithm>

namespace viewmodel {
using namespace model;
using app::InputAction;

namespace {
constexpr int cards_per_page = 8;

bool native_engine(const PolyphonicSession& s, int slot) {
    if (!s.tracks || slot < 0) return false;
    const auto type = s.tracks->parts[slot].engine.type;
    return type == TrackType::Synth || type == TrackType::Drums;
}

std::vector<int> scope_controls(const PolyphonicSession& s, int slot, int voice) {
    const auto& d = s.descriptor(slot);
    std::vector<int> indices;
    for (unsigned i = 0; i < d.parameter_count; ++i)
        if (d.parameters[i].voice == voice && s.control_available(slot, i)) indices.push_back(i);
    return indices;
}

std::string scope_name(const InstrumentDescriptor& d, int index) {
    if (index < 0) return d.kind == TRACK_DRUM ? "KIT" : "PATCH";
    return d.voices[index].name;
}

int scope_page_count(const std::vector<int>& controls) {
    return std::max(1, (int(controls.size()) + cards_per_page - 1) / cards_per_page);
}

struct EngineChoice {
    EngineId engine;
    int patch;
    const char* name;
};

std::vector<EngineChoice> engine_choices(bool drum) {
    std::vector<EngineChoice> choices;
    if (!drum) {
        const auto* amy = instrument_descriptor(ENGINE_AMY);
        for (unsigned i = 0; i < amy->patch_count; ++i)
            choices.push_back({ENGINE_AMY, amy->patches[i].id, amy->patches[i].name});
    }
    for (const auto engine : {ENGINE_6W6, ENGINE_8W8, ENGINE_9W9, ENGINE_MIDI}) {
        if (drum && engine == ENGINE_MIDI) break;
        const auto* d = instrument_descriptor(engine);
        choices.push_back({engine, d->patches[0].id, d->name});
    }
    return choices;
}

constexpr std::array<int, 4> allocations{1, 2, 4, 8};
constexpr int voice_choices = 3 + allocations.size();
}

bool TrackViewModel::native_eng_input(app::InputCommand command) {
    if (page_ != Screen::Eng || confirming() || naming() || browsing() || help_) return false;
    const auto action = command.action;
    if (action != InputAction::Steer && action != InputAction::Property &&
        action != InputAction::PageStep && action != InputAction::Softkey) return false;

    bool handled = false;
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (!native_engine(s, slot)) return;
        handled = true;
        const auto& d = s.descriptor(slot);
        const auto& track = s.seq.project.tracks[slot];
        const int key = command.value;
        auto& focus = engine_focus_;
        engine_notice_.clear();
        const int voice = focus.voice ? instrument_voice(&d, focus.voice) : -1;
        if (focus.voice && voice < 0) focus = {};
        const auto set_scope = [&](int index) {
            const int note = index < 0 ? 0 : d.voices[index].note;
            if (note != focus.voice) {
                focus = {note, 0, 0};
                status_.clear();
            }
        };
        if (action == InputAction::Softkey && key == 4) {
            const auto choices = engine_choices(d.kind == TRACK_DRUM);
            const auto match = std::find_if(choices.begin(), choices.end(), [&](const auto& choice) {
                return choice.engine == track.engine && (track.kind == TRACK_DRUM || choice.patch == track.patch);
            });
            native_choice_ = match == choices.end() ? 0 : int(match - choices.begin());
            native_picker_track_ = selected_;
            browser_ = Browser::NativeEngine;
            return;
        }
        if (action == InputAction::Softkey && key == 5) {
            if (d.kind == TRACK_DRUM) {
                set_scope(voice + 1 >= int(d.voice_count) ? -1 : voice + 1);
                second_pane_ = false;
            } else {
                native_choice_ = s.tracks->parts[slot].voice == VoiceMode::Mono ? 0 : 1;
                native_picker_track_ = selected_;
                browser_ = Browser::NativeVoice;
            }
            return;
        }
        if (action == InputAction::Softkey && key == 8) { show(Screen::RouteFx); return; }

        if (second_pane_ && action == InputAction::Steer) {
            if (key == 'z' || key == 'c')
                set_scope(std::clamp(voice + (key == 'z' ? -1 : 1), -1, int(d.voice_count) - 1));
            return;
        }
        auto indices = scope_controls(s, slot, focus.voice);
        if (action == InputAction::PageStep)
            focus.page = std::clamp(focus.page + key, 0, scope_page_count(indices) - 1);
        const int first = focus.page * cards_per_page;
        const int count = std::min(cards_per_page, int(indices.size()) - first);
        if (count <= 0) return;
        focus.card = std::min(focus.card, count - 1);
        const int index = indices[first + focus.card];

        if (action == InputAction::Steer) {
            const int row = std::clamp(focus.card / 2 + (key == 'x') - (key == 'f'), 0, (count - 1) / 2);
            const int col = std::clamp(focus.card % 2 + (key == 'c') - (key == 'z'), 0, 1);
            focus.card = std::min(2 * row + col, count - 1);
        } else if (action == InputAction::Property && !second_pane_) {
            const int amount = key == 'k' ? 10 : key == 'n' ? -10 : key == 'm' ? 1 : -1;
            const auto base = s.control_base(slot, index);
            const bool recording = s.track_transport.recording_points(slot) && s.control_available(slot, index, true);
            const auto start = s.writing() || recording ? s.control_value(slot, index) : base;
            const auto value = s.control_adjust(slot, index, start, amount);
            if (value != start) {
                s.history.describe("Adjust " + s.control_name(slot, index),
                    "eng/" + std::to_string(selected_) + "/" + std::to_string(index));
                if (!s.set_control(slot, index, value))
                    engine_notice_ = s.writing() && !s.playing() ? "PLAY TO WRITE" : "EDIT BLOCKED";
            }
        } else if (action == InputAction::Softkey && key == 6 && !second_pane_) {
            s.learn_cc(slot, index);
            status_.clear();
        } else if (action == InputAction::Softkey && key == 7) {
            ask("Factory reset Base", track.name, "Stored Base values replaced",
                [this, owner = selected_, engine = track.engine, patch = track.patch, note = focus.voice] {
                    app_.with_polyphonic([&](auto& session) {
                        const int target = lab_track_find(&session.seq.project, owner);
                        if (!native_engine(session, target) || selected_ != owner) return;
                        const auto& current = session.seq.project.tracks[target];
                        if (current.engine != engine || current.patch != patch) return;
                        if (session.reset_parameters(target, scope_controls(session, target, note))) {
                            session.history.describe("Reset engine scope Base");
                            engine_notice_ = "BASE RESET";
                        }
                    });
                });
            dialog_.scope_label = scope_name(d, voice) + " (" + std::to_string(indices.size()) + " controls)";
        }
    });
    return handled;
}

void TrackViewModel::replace_native(TrackId owner, EngineId previous, int old_patch, EngineId engine, int patch) {
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, owner);
        if (owner != selected_ || !native_engine(s, slot)) return;
        const auto& track = s.seq.project.tracks[slot];
        if (track.engine != previous || track.patch != old_patch) return;
        if (s.playing() || s.track_transport.taking() || s.track_transport.pending_take() || s.sample_pending()) {
            status_ = "Stop playback and finish pending work";
            return;
        }
        const bool changed = engine == previous ? s.change_track_patch(slot, patch, true) :
            s.change_track_type(slot, engine, true);
        if (!changed) { status_ = "Engine or voice budget unavailable"; return; }
        s.history.describe(engine == previous ? "Change AMY patch" : "Replace native engine");
        for (auto& held : held_)
            if (held.track == owner) held = {};
        select(s.seq.project, slot);
        s.select_encoder_track(slot);
        browser_ = Browser::None;
        status_.clear();
    });
}

void TrackViewModel::native_picker_action(int key) {
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, native_picker_track_);
        if (!native_engine(s, slot) || selected_ != native_picker_track_) { browser_ = Browser::None; return; }
        const auto& track = s.seq.project.tracks[slot];
        auto& part = s.tracks->parts[slot];
        const bool engine_picker = browser_ == Browser::NativeEngine;
        const auto choices = engine_picker ? engine_choices(track.kind == TRACK_DRUM) : std::vector<EngineChoice>{};
        const int count = engine_picker ? int(choices.size()) : voice_choices;
        if (key == 'f' || key == 'x') {
            native_choice_ = std::clamp(native_choice_ + (key == 'x' ? 1 : -1), 0, count - 1);
            return;
        }
        if (key != '\n') return;
        if (engine_picker) {
            const auto choice = choices[native_choice_];
            if (choice.engine == track.engine && (track.kind == TRACK_DRUM || choice.patch == track.patch)) {
                browser_ = Browser::None;
                return;
            }
            const bool patch_only = choice.engine == track.engine;
            const bool drum_conversion = (track.kind == TRACK_DRUM) != (instrument_descriptor(choice.engine)->kind == TRACK_DRUM);
            const bool new_kit = !patch_only && track.kind == TRACK_DRUM && !drum_conversion;
            ask(patch_only ? "Change AMY patch" : new_kit ? "Replace drum kit" : "Replace engine",
                std::string(track.name) + " > " + choice.name,
                patch_only ? "Patch Base and incompatible automation lost" :
                drum_conversion ? "Notes, engine Base, automation and mappings lost" :
                new_kit ? "Unmapped hits, Base, automation and mappings lost" :
                "Engine Base, automation and CC/macro mappings lost",
                [this, owner = track.id, previous = track.engine, old_patch = track.patch, choice] {
                    replace_native(owner, previous, old_patch, choice.engine, choice.patch);
                });
            dialog_.scope_label = "Track and its patterns";
            return;
        }
        if (native_choice_ == voice_choices - 1) {
            if (!s.capture_mode(selected_, part.selected, !part.find(part.selected)->quantized)) {
                status_ = "Finish the take before changing capture";
                return;
            }
        } else {
            if (s.playing() || s.track_transport.taking() || s.track_transport.pending_take()) {
                status_ = "Stop before changing voices";
                return;
            }
            if (native_choice_ < 2) {
                const auto mode = native_choice_ == 0 ? VoiceMode::Mono : VoiceMode::Poly;
                if (mode != part.voice && s.set_voice_mode(selected_, mode)) {
                    s.history.describe("Change voice mode");
                    prop_target_ = mode == VoiceMode::Mono ? PropTarget::Pitch : PropTarget::Gate;
                }
            } else {
                const int voices = allocations[native_choice_ - 2];
                if (voices != track.voices) {
                    if (!lab_change_voices(&s.seq, slot, voices)) { status_ = "Voice or oscillator budget exceeded"; return; }
                    s.history.describe("Change AMY voice allocation");
                }
            }
        }
        browser_ = Browser::None;
        status_.clear();
    });
}

void TrackViewModel::native_picker_view(TrackView& v) {
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, native_picker_track_);
        if (!native_engine(s, slot)) return;
        const auto& track = s.seq.project.tracks[slot];
        const auto& part = s.tracks->parts[slot];
        const bool engine_picker = browser_ == Browser::NativeEngine;
        const auto choices = engine_picker ? engine_choices(track.kind == TRACK_DRUM) : std::vector<EngineChoice>{};
        const int count = engine_picker ? int(choices.size()) : voice_choices;
        v.track_label = track.name;
        v.type = part.engine.type;
        v.rows[0] = engine_picker ? (track.kind == TRACK_DRUM ? "CHOOSE KIT" : "CHOOSE PATCH / ENGINE") : "VOICE & CAPTURE";
        const int first = std::clamp(native_choice_ - 1, 0, std::max(0, count - 4));
        for (int row = 0; row < 4 && first + row < count; ++row) {
            const int i = first + row;
            std::string label;
            if (engine_picker) {
                const auto& item = choices[i];
                const bool current = item.engine == track.engine && (track.kind == TRACK_DRUM || item.patch == track.patch);
                label = item.name + std::string(current ? "  [CURRENT]" : "");
            } else if (i < 2) {
                label = i ? "Poly" : "Mono retrigger";
                if (part.voice == (i ? VoiceMode::Poly : VoiceMode::Mono)) label += "  [CURRENT]";
            } else if (i < voice_choices - 1) {
                label = std::to_string(allocations[i - 2]) + " allocated voices";
                if (track.voices == allocations[i - 2]) label += "  [CURRENT]";
            } else label = part.find(part.selected)->quantized ? "Capture: Q16 > FREE" : "Capture: FREE > Q16";
            v.rows[row + 1] = (i == native_choice_ ? "> " : "  ") + label;
        }
        v.rows[6] = "F/X browse   Enter select   Esc returns";
    });
}

void TrackViewModel::engine_view(TrackView& v, const PolyphonicSession& s, int slot) {
    auto& view = v.engine;
    const auto& track = s.seq.project.tracks[slot];
    const auto& d = s.descriptor(slot);
    auto& focus = engine_focus_;
    const int voice = focus.voice ? instrument_voice(&d, focus.voice) : -1;
    if (focus.voice && voice < 0) focus = {};
    auto indices = scope_controls(s, slot, focus.voice);
    const int pages = scope_page_count(indices);
    focus.page = std::clamp(focus.page, 0, pages - 1);
    const int first = focus.page * cards_per_page;
    const int count = std::min(cards_per_page, int(indices.size()) - first);
    focus.card = std::clamp(focus.card, 0, std::max(0, count - 1));

    view.valid = true;
    view.scope_focus = v.second_pane;
    view.focus = v.second_pane || count == 0 ? -1 : focus.card;
    v.pager = "PG" + std::to_string(focus.page + 1) + "/" + std::to_string(pages);
    if (d.kind == TRACK_DRUM) {
        view.info = d.name;
        view.scope = scope_name(d, voice);
        if (voice >= 0) {
            view.scope = std::to_string(voice + 1) + " " + view.scope;
            const auto mapped = s.tracks->parts[slot].drum_input[voice];
            view.info += " N" + std::to_string(mapped ? mapped - 1 : focus.voice);
            view.previous_scope = "< " + scope_name(d, voice - 1);
        }
        if (voice + 1 < int(d.voice_count)) view.next_scope = scope_name(d, voice + 1) + " >";
    } else {
        const auto* patch = lab_patch(track.patch);
        view.scope = patch ? patch->name : d.name;
        view.info = std::string(v.mode == SeqViewMode::Mono ? "MONO " : "POLY ") +
            std::to_string(track.voices) + " " + std::to_string(lab_voices(&s.seq.project)) + "/" +
            std::to_string(LAB_MAX_VOICES) + "V " + std::to_string(lab_oscillators(&s.seq.project)) +
            "/" + std::to_string(LAB_OSCS) + "O";
    }
    for (int i = 0; i < count; ++i) {
        const int index = indices[first + i];
        const float base = s.control_base(slot, index);
        const float effective = s.control_value(slot, index);
        view.cards[i] = {index, s.control_name(slot, index), s.control_text(slot, index, base),
            s.control_normal(slot, index, base), s.control_normal(slot, index, effective)};
    }
    view.notice = engine_notice_;
    if (view.focus >= 0) {
        const auto index = view.cards[view.focus].index;
        if (s.learning_cc(slot, index)) view.notice = "LRN CC CH" + std::to_string(track.channel);
        else if (view.notice.empty()) {
            if (s.writing()) view.notice = "WRT";
            else if (s.control_overridden(slot, index)) view.notice = "OVR";
            else if (s.control_cc(slot, index)) view.notice = "CC " + std::to_string(s.control_cc(slot, index) - 1);
        }
    }
}
}
