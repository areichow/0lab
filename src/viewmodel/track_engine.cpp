// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"

#include <algorithm>
#include <numeric>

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

std::string amy_control_group(int patch, int index) {
    unsigned count;
    const auto* panels = amy_panels(patch, &count);
    for (unsigned group = 0; group < count; ++group)
        for (unsigned page = 0; page < panels[group].pages; ++page)
            for (int card : panels[group].cards[page])
                if (card == index + 1) return panels[group].name;
    return "AMY";
}

std::string scope_name(const InstrumentDescriptor& d, int index) {
    if (index < 0) return d.kind == TRACK_DRUM ? "KIT" : "PATCH";
    return d.voices[index].name;
}

int scope_page_count(int controls) {
    return std::max(1, (controls + cards_per_page - 1) / cards_per_page);
}

std::vector<int> native_page_counts(const PolyphonicSession& s, int slot,
                                    const AmyPanel* panels, int categories) {
    std::vector<int> pages(categories);
    if (panels) {
        for (int category = 0; category < categories; ++category)
            pages[category] = panels[category].pages;
    } else {
        const auto& d = s.descriptor(slot);
        for (unsigned index = 0; index < d.parameter_count; ++index) {
            const int note = d.parameters[index].voice;
            if (s.control_available(slot, index))
                ++pages[note ? instrument_voice(&d, note) + 1 : 0];
        }
        for (int& count : pages) count = scope_page_count(count);
    }
    return pages;
}

std::string amy_neighbor(const AmyPanel& panel) {
    const std::string_view name(panel.name);
    if (name == "VCA/Output") return "VCA/Out";
    if (name == "Algorithm") return "Algo";
    return std::string(name);
}

std::string drum_neighbor(const InstrumentDescriptor& d, int voice) {
    auto name = scope_name(d, voice);
    if (name == "Closed Hat") return "Closed H";
    if (name == "High Conga") return "Hi Conga";
    if (name == "Mid Conga") return "MidConga";
    if (name == "Low Conga") return "Lo Conga";
    return name;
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
    if (!drum) choices.push_back({EngineId(0), 0, "LV2 instruments"});
    return choices;
}

constexpr std::array<int, 4> allocations{1, 2, 4, 8};
constexpr int voice_choices = 3 + allocations.size();
}

bool TrackViewModel::native_eng_input(app::InputCommand command) {
    if (page_ != Screen::Eng || confirming() || naming() || browsing() || help_) return false;
    const auto action = command.action;
    if (action != InputAction::Steer && action != InputAction::Property &&
        action != InputAction::PageStep && action != InputAction::Softkey &&
        !(action == InputAction::Edit && command.value == '\n')) return false;

    bool handled = false;
    std::string open_assign_uri;
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot >= 0 && s.is_plugin(slot)) { handled = plugin_eng_input(command, s, slot, open_assign_uri); return; }
        if (!native_engine(s, slot)) return;

        handled = true;
        const auto& d = s.descriptor(slot);
        const auto& track = s.seq.project.tracks[slot];
        const int key = command.value;
        auto& focus = engine_focus_;
        engine_notice_.clear();
        unsigned panel_count = 0;
        const AmyPanel* panels = d.engine == ENGINE_AMY ? amy_panels(track.patch, &panel_count) : nullptr;
        const int voice = !panels && focus.voice ? instrument_voice(&d, focus.voice) : -1;
        int category = panels ? std::clamp(focus.voice, 0, int(panel_count) - 1) : voice + 1;
        const int categories = panels ? int(panel_count) : int(d.voice_count) + 1;
        const auto scope_value = [&](int index) {
            return panels ? index : index == 0 ? 0 : d.voices[index - 1].note;
        };
        const auto set_scope = [&](int index) {
            const int scope = scope_value(index);
            if (scope != focus.voice) {
                focus = {scope, 0, 0};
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
                set_scope((category + 1) % categories);
                second_pane_ = false;
            } else {
                native_choice_ = s.tracks->parts[slot].voice == VoiceMode::Mono ? 0 : 1;
                native_picker_track_ = selected_;
                browser_ = Browser::NativeVoice;
            }
            return;
        }
        if (action == InputAction::Softkey && key == 8) {
            if (d.kind == TRACK_DRUM) show_routing(true);
            else show(Screen::RouteFx);
            return;
        }

        if (native_category_) {
            if (key == '\n') {
                set_scope(std::clamp(*native_category_, 0, categories - 1));
                native_category_.reset();
            } else if (key == 'f' || key == 'x') {
                *native_category_ = std::clamp(*native_category_ + (key == 'x' ? 1 : -1), 0, categories - 1);
            }
            return;
        }
        if (second_pane_) {
            if (action == InputAction::Edit) { native_category_ = category; return; }
            if (action == InputAction::Steer) {
                if (key == 'z' || key == 'c')
                    set_scope(std::clamp(category + (key == 'z' ? -1 : 1), 0, categories - 1));
                return;
            }
        }
        if (action == InputAction::PageStep) {
            const auto pages = native_page_counts(s, slot, panels, categories);
            const int next = std::clamp(focus.page, 0, pages[category] - 1) + key;
            if (next < 0 && category > 0) {
                --category;
                focus.page = pages[category] - 1;
            } else if (next >= pages[category] && category + 1 < categories) {
                ++category;
                focus.page = 0;
            } else {
                focus.page = std::clamp(next, 0, pages[category] - 1);
            }
            focus.voice = scope_value(category);
        }
        auto indices = panels ? std::vector<int>{} : scope_controls(s, slot, scope_value(category));
        const int pages = panels ? int(panels[category].pages) : scope_page_count(int(indices.size()));
        focus.page = std::clamp(focus.page, 0, pages - 1);
        const int first = panels ? 0 : focus.page * cards_per_page;
        if (panels) {
            for (int item : panels[category].cards[focus.page])
                if (item) indices.push_back(item - 1);
        }
        const int count = std::min(cards_per_page, int(indices.size()) - first);
        if (count <= 0) return;
        if (focus.card >= count) {
            const auto distance = [&](int cell) {
                return std::abs(cell / 2 - focus.card / 2) + std::abs(cell % 2 - focus.card % 2);
            };
            int nearest = 0;
            for (int cell = 1; cell < count; ++cell)
                if (distance(cell) < distance(nearest)) nearest = cell;
            focus.card = nearest;
        }
        const int card = focus.card;
        const int index = indices[first + card];

        if (action == InputAction::Steer) {
            const int row = std::clamp(card / 2 + (key == 'x') - (key == 'f'), 0, (count - 1) / 2);
            const int col = std::clamp(card % 2 + (key == 'c') - (key == 'z'), 0, 1);
            const int next = 2 * row + col;
            if (next < count) focus.card = next;
        } else if (action == InputAction::Property && !second_pane_) {
            if (s.control_active(slot, index)) adjust_engine_control(s, slot, index, key);
        } else if (action == InputAction::Softkey && key == 6 && !second_pane_) {
            s.learn_cc(slot, index, true);
            status_.clear();
        } else if (action == InputAction::Softkey && key == 7) {
            auto reset_controls = scope_controls(s, slot, panels ? 0 : focus.voice);
            ask("Factory reset Base", track.name, "Stored Base values and overrides replaced",
                [this, owner = selected_, engine = track.engine, patch = track.patch, note = panels ? 0 : focus.voice] {
                    app_.with_polyphonic([&](auto& session) {
                        const int target = lab_track_find(&session.seq.project, owner);
                        if (!native_engine(session, target) || selected_ != owner) return;
                        const auto& current = session.seq.project.tracks[target];
                        if (current.engine != engine || current.patch != patch) return;
                        auto controls = scope_controls(session, target, note);
                        if (session.reset_parameters(target, controls)) {
                            session.history.describe_native_base(owner, std::move(controls), "Reset engine scope Base");
                            engine_notice_ = "BASE RESET";
                        }
                    });
                });
            dialog_.scope_label = std::string(panels ? "Full AMY patch" : scope_name(d, voice)) +
                " (" + std::to_string(reset_controls.size()) + " controls)";
            for (int index : reset_controls) {
                const auto& control = d.parameters[index];
                const bool stored = panels && index >= AMY_LEGACY_PARAMS ?
                    lab_amy_edit(&s.seq.project, slot, index) != AMY_UNSET_EDIT :
                    control.native_control == MIX_NATIVE_LEVEL || control.native_control == MIX_NATIVE_PAN ?
                    s.control_base(slot, index) != control.initial : lab_base_const(&s.seq.project, slot)[index] != 0;
                if (stored) dialog_.base_values.push_back((panels ? amy_control_group(track.patch, index) + " / " : "") +
                    s.control_name(slot, index) + "  " + s.control_text(slot, index, s.control_base(slot, index)));
            }
        }
    });
    if (!open_assign_uri.empty()) {
        ensure_lv2_catalog();
        const auto& list = instrument::lv2_instruments();
        const auto current = std::find_if(list.begin(), list.end(),
            [&](const auto& choice) { return choice.uri == open_assign_uri; });
        plugin_index_ = current == list.end() ? 0 : int(current - list.begin());
        detail_offset_ = 0;
        browser_ = Browser::Assign;
    }
    return handled;
}

void TrackViewModel::adjust_engine_control(PolyphonicSession& s, int slot, int index, int key) {
    const bool coarse = key == 'k' || key == 'n';
    const int direction = key == 'k' || key == 'm' ? 1 : -1;
    const auto base = s.control_base(slot, index);
    const bool recording = s.recording_control(slot, index);
    const auto start = s.writing() || recording ? s.control_value(slot, index) : base;
    const auto value = s.engine_control_adjust(slot, index, start, direction, coarse);
    if (value != start) {
        if (!s.set_control(slot, index, value, true)) {
            engine_notice_ = s.writing() && !s.playing() ? "PLAY TO WRITE" : "EDIT BLOCKED";
            return;
        }
        auto label = std::string(recording ? "Record " : "Adjust ") + s.control_name(slot, index);
        auto gesture = "eng/" + std::to_string(selected_) + "/" + std::to_string(s.control_address(slot, index));
        if (native_engine(s, slot) && !recording && (!s.writing() || !s.control_available(slot, index, true)))
            s.history.describe_native_base(selected_, {index}, std::move(label), std::move(gesture));
        else s.history.describe(std::move(label), std::move(gesture));
    }
}

void TrackViewModel::replace_native(TrackId owner, EngineId previous, int old_patch,
                                    const std::string& previous_uri, EngineId engine, int patch) {
    app_.prepare_audio_transition();
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, owner);
        if (owner != selected_ || slot < 0 || !s.tracks ||
            s.tracks->parts[slot].engine.plugin_uri != previous_uri) return;
        const auto& track = s.seq.project.tracks[slot];
        if (track.engine != previous || track.patch != old_patch) return;
        if (s.playing() || s.track_transport.taking() || s.track_transport.pending_take() || s.sample_pending()) {
            status_ = "Stop playback and finish pending work";
            return;
        }
        const bool patch_only = previous_uri.empty() && engine == previous;
        const bool changed = patch_only ? s.change_track_patch(slot, patch, true) :
            s.change_track_type(slot, engine, true, {}, patch);
        if (!changed) { status_ = "Engine or voice budget unavailable"; return; }
        s.history.describe(patch_only ? "Change AMY patch" : "Replace native engine");
        for (auto& held : held_)
            if (held.track == owner) held = {};
        select(s.seq.project, slot);
        s.select_encoder_track(slot);
        browser_ = Browser::None;
        status_.clear();
    });
    if (browser_ == Browser::Assign) ensure_lv2_catalog();
}

void TrackViewModel::native_picker_action(int key) {
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, native_picker_track_);
        if (slot < 0 || (!native_engine(s, slot) && !s.is_plugin(slot)) || selected_ != native_picker_track_) { browser_ = Browser::None; return; }
        const auto& track = s.seq.project.tracks[slot];
        auto& part = s.tracks->parts[slot];
        const bool engine_picker = browser_ == Browser::NativeEngine;
        const auto choices = engine_picker ? engine_choices(track.kind == TRACK_DRUM) : std::vector<EngineChoice>{};
        const bool plugin = s.is_plugin(slot);
        const int count = engine_picker ? int(choices.size()) : plugin ? 3 : voice_choices;
        if (key == 'f' || key == 'x') {
            native_choice_ = std::clamp(native_choice_ + (key == 'x' ? 1 : -1), 0, count - 1);
            return;
        }
        if (key != '\n') return;
        if (engine_picker) {
            const auto choice = choices[native_choice_];
            if (!choice.engine) {
                plugin_index_ = detail_offset_ = 0;
                browser_ = Browser::Assign;
                return;
            }
            if (!plugin && choice.engine == track.engine && (track.kind == TRACK_DRUM || choice.patch == track.patch)) {
                browser_ = Browser::None;
                return;
            }
            const bool patch_only = !plugin && choice.engine == track.engine;
            const bool drum_conversion = (track.kind == TRACK_DRUM) != (instrument_descriptor(choice.engine)->kind == TRACK_DRUM);
            const bool new_kit = !patch_only && track.kind == TRACK_DRUM && !drum_conversion;
            ask(patch_only ? "Change AMY patch" : new_kit ? "Replace drum kit" : "Replace engine",
                std::string(track.name) + " > " + choice.name,
                plugin && drum_conversion ? "Notes, automation, LV2 state, assets, controls and mappings lost" :
                plugin ? "Automation, LV2 state, assets, controls and mappings lost" :
                patch_only ? "Patch Base and incompatible automation lost" :
                drum_conversion ? "Notes, engine Base, automation and mappings lost" :
                new_kit ? "Unmapped hits, Base, automation and mappings lost" :
                "Engine Base, automation and CC/macro mappings lost",
                [this, owner = track.id, previous = track.engine, old_patch = track.patch, uri = part.engine.plugin_uri, choice] {
                    replace_native(owner, previous, old_patch, uri, choice.engine, choice.patch);
                });
            dialog_.scope_label = "Track and its patterns";
            return;
        }
        if (s.sample_pending()) { status_ = "Sample load pending"; return; }
        if (native_choice_ == count - 1) {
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
    if (browser_ == Browser::Assign) ensure_lv2_catalog();
}

void TrackViewModel::native_picker_view(TrackView& v) {
    app_.inspect_polyphonic([&](const auto& s) {
        const int slot = lab_track_find(&s.seq.project, native_picker_track_);
        if (slot < 0 || (!native_engine(s, slot) && !s.is_plugin(slot))) return;
        const auto& track = s.seq.project.tracks[slot];
        const auto& part = s.tracks->parts[slot];
        const bool engine_picker = browser_ == Browser::NativeEngine;
        const auto choices = engine_picker ? engine_choices(track.kind == TRACK_DRUM) : std::vector<EngineChoice>{};
        const int count = engine_picker ? int(choices.size()) : s.is_plugin(slot) ? 3 : voice_choices;
        v.track_label = track.name;
        v.type = part.engine.type;
        v.rows[0] = engine_picker ? (track.kind == TRACK_DRUM ? "CHOOSE KIT" : "CHOOSE PATCH / ENGINE") : "VOICE & CAPTURE";
        const int first = std::clamp(native_choice_ - 1, 0, std::max(0, count - 4));
        for (int row = 0; row < 4 && first + row < count; ++row) {
            const int i = first + row;
            std::string label;
            if (engine_picker) {
                const auto& item = choices[i];
                const bool current = !s.is_plugin(slot) && item.engine == track.engine && (track.kind == TRACK_DRUM || item.patch == track.patch);
                label = item.name + std::string(current ? "  [CURRENT]" : "");
            } else if (i < 2) {
                label = i ? "Poly" : "Mono retrigger";
                if (part.voice == (i ? VoiceMode::Poly : VoiceMode::Mono)) label += "  [CURRENT]";
            } else if (i < count - 1) {
                label = std::to_string(allocations[i - 2]) + " allocated voices";
                if (track.voices == allocations[i - 2]) label += "  [CURRENT]";
            } else label = part.find(part.selected)->quantized ? "Capture: Q16 > FREE" : "Capture: FREE > Q16";
            v.rows[row + 1] = (i == native_choice_ ? "> " : "  ") + label;
        }
        v.rows[6] = "F/X browse   Enter select   Space play/stop";
    });
}

void TrackViewModel::engine_view(TrackView& v, const PolyphonicSession& s, int slot) const {
    if (s.is_plugin(slot)) { plugin_engine_view(v, s, slot); return; }
    auto& view = v.engine;
    const auto& track = s.seq.project.tracks[slot];
    const auto& d = s.descriptor(slot);
    const auto& focus = engine_focus_;
    unsigned panel_count = 0;
    const AmyPanel* panels = d.engine == ENGINE_AMY ? amy_panels(track.patch, &panel_count) : nullptr;
    const int voice = !panels && focus.voice ? instrument_voice(&d, focus.voice) : -1;
    const int category = panels ? std::clamp(focus.voice, 0, int(panel_count) - 1) : voice + 1;
    const int categories = panels ? int(panel_count) : int(d.voice_count) + 1;
    const auto pages = native_page_counts(s, slot, panels, categories);
    const int page = std::clamp(focus.page, 0, pages[category] - 1);
    const int current = std::accumulate(pages.begin(), pages.begin() + category, page + 1);
    const int total = std::accumulate(pages.begin(), pages.end(), 0);
    auto indices = panels ? std::vector<int>{} : scope_controls(s, slot, voice < 0 ? 0 : focus.voice);
    const int first = panels ? 0 : page * cards_per_page;
    if (panels) {
        for (int item : panels[category].cards[page])
            if (item) indices.push_back(item - 1);
    }
    const int count = std::min(cards_per_page, int(indices.size()) - first);

    view.valid = true;
    view.scope_focus = v.second_pane;
    view.focus = count == 0 ? -1 : std::min(focus.card, count - 1);
    v.pager = "PG " + std::to_string(current) + "/" + std::to_string(total);
    v.page_back = current > 1;
    v.page_forward = current < total;
    if (native_category_) {
        auto& popup = view.categories;
        popup.title = "ENG CATEGORY";
        popup.total = categories;
        popup.focus = std::clamp(*native_category_, 0, popup.total - 1);
        popup.first = std::clamp(popup.focus - 3, 0, std::max(0, popup.total - int(popup.names.size())));
        for (int i = 0; i < int(popup.names.size()) && popup.first + i < popup.total; ++i)
            popup.names[i] = panels ? panels[popup.first + i].name : scope_name(d, popup.first + i - 1);
    }
    if (d.kind == TRACK_DRUM) {
        view.info = d.name;
        view.scope = scope_name(d, voice);
        if (voice >= 0) {
            view.scope = std::to_string(voice + 1) + " " + view.scope;
            const auto mapped = s.tracks->parts[slot].drum_input[voice];
            view.info += " N" + std::to_string(mapped ? mapped - 1 : focus.voice);
            view.previous_scope = "< " + drum_neighbor(d, voice - 1);
        }
        if (voice + 1 < int(d.voice_count)) view.next_scope = drum_neighbor(d, voice + 1) + " >";
    } else {
        const auto* patch = lab_patch(track.patch);
        view.patch = (track.patch < 128 ? std::string("Juno ") : "") + (patch ? patch->name : d.name);
        view.scope = panels[category].name;
        if (const auto* name = panels[category].page_name[page])
            view.scope += std::string(" ") + (std::string_view(name) == "Segments" ? "Seg" : name);
        if (category > 0) view.previous_scope = "< " + amy_neighbor(panels[category - 1]);
        if (category + 1 < categories) view.next_scope = amy_neighbor(panels[category + 1]) + " >";
        view.info = std::to_string(lab_voices(&s.seq.project)) + "/" + std::to_string(LAB_MAX_VOICES) +
            "V" + std::to_string(lab_oscillators(&s.seq.project)) + "/" + std::to_string(LAB_OSCS) + "O";
        if (track.patch >= 128 && category == 0) {
            unsigned carriers, feedback;
            amy_algorithm_operators(int(s.control_value(slot, AMY_DX_ALGORITHM)), &carriers, &feedback);
            const auto operators = [](unsigned mask) {
                std::string names;
                for (int i = 0; i < 6; ++i) if (mask & (1u << i)) {
                    if (!names.empty()) names += ',';
                    names += std::to_string(i + 1);
                }
                return names;
            };
            view.summary = "Carriers  " + operators(carriers) + "     Feedback  " + operators(feedback);
        }
    }
    for (int i = 0; i < count; ++i) {
        const int index = indices[first + i];
        const float base = s.control_base(slot, index);
        const float effective = s.control_value(slot, index);
        view.cards[i] = {index, s.control_name(slot, index), s.control_text(slot, index, base),
            s.control_normal(slot, index, base), s.control_normal(slot, index, effective),
            false, s.control_active(slot, index), d.parameters[index].automatable};
    }
    view.notice = engine_notice_;
    if (!view.scope_focus && view.focus >= 0) {
        const auto index = view.cards[view.focus].index;
        if (s.learning_cc(slot, index)) view.notice = "LRN CC CH" + std::to_string(track.channel);
        else if (view.notice.empty()) {
            if (s.writing()) view.notice = "WRT";
            else if (s.control_overridden(slot, index)) view.notice = "OVR";
            else if (s.control_cc(slot, index)) view.notice = "CC " + std::to_string(s.control_cc(slot, index) - 1);
        }
    }
}

namespace {
struct PortGroup {
    std::string id, name;
    std::vector<int> ports;
};

struct PluginCards {
    std::vector<PortGroup> groups;
    bool sample = false;
    int capacity() const { return sample ? 7 : 8; }
    int pages(int group) const {
        return std::max(1, (int(groups[group].ports.size()) + capacity() - 1) / capacity());
    }
    int page_offset(int group) const {
        int offset = 0;
        for (int i = 0; i < group; ++i) offset += pages(i);
        return offset;
    }
};

std::string category_name(const PortGroup& group) {
    return group.name.empty() ? "Ungrouped" : group.name;
}

PluginCards plugin_cards(const PolyphonicSession& s, int slot) {
    PluginCards cards;
    const auto& part = s.tracks->parts[slot];
    const auto* info = instrument::lv2_plugin(part.engine.plugin_uri);
    cards.sample = info && !info->file_property.empty();
    if (info) for (const auto& parameter : info->parameters) {
        const auto it = std::find_if(part.plugin_controls.begin(), part.plugin_controls.end(),
            [&](const auto& control) { return control.symbol == parameter.symbol; });
        if (it == part.plugin_controls.end()) continue;
        const int index = int(it - part.plugin_controls.begin());
        if (!s.control_available(slot, index)) continue;
        auto group = std::find_if(cards.groups.begin(), cards.groups.end(),
            [&](const auto& candidate) { return candidate.id == parameter.group_id; });
        if (group == cards.groups.end()) {
            cards.groups.push_back({parameter.group_id, parameter.group, {}});
            group = std::prev(cards.groups.end());
        }
        group->ports.push_back(index);
    }
    if (cards.groups.empty()) cards.groups.emplace_back();
    return cards;
}

struct PluginPage {
    int group = 0, page = 0, cell = 0;
    std::array<int, 8> indices{};
};

PluginPage plugin_page(const PluginCards& cards, const TrackPart& part,
                       const std::string& group_name, int page, int cell, const std::string& symbol) {
    PluginPage result;
    for (int i = 0; i < int(cards.groups.size()); ++i)
        if (cards.groups[i].id == group_name) result.group = i;
    const auto& ports = cards.groups[result.group].ports;
    result.page = std::clamp(page, 0, cards.pages(result.group) - 1);
    const int first = result.page * cards.capacity();
    result.indices.fill(-1);
    for (int i = 0; i < cards.capacity() && first + i < int(ports.size()); ++i) {
        const int index = ports[first + i];
        result.indices[i] = index;
        if (!symbol.empty() && part.plugin_controls[index].symbol == symbol) cell = i;
    }
    if (cards.sample) result.indices.back() = -2;
    if (result.indices[cell] == -1) {
        const auto last = std::find_if(result.indices.rbegin(), result.indices.rend(),
            [](int index) { return index >= 0; });
        cell = last == result.indices.rend() ? (cards.sample ? 7 : 0) : int(7 - (last - result.indices.rbegin()));
    }
    result.cell = cell;
    return result;
}
}

bool TrackViewModel::plugin_eng_input(app::InputCommand command, PolyphonicSession& s, int slot,
                                      std::string& open_assign_uri) {
    const auto& part = s.tracks->parts[slot];
    const auto& track = s.seq.project.tracks[slot];
    const auto cards = plugin_cards(s, slot);
    auto page = plugin_page(cards, part, plugin_group_, plugin_page_, plugin_cell_, plugin_symbol_);
    const int key = command.value;
    const int index = page.indices[page.cell];
    const auto softkey = [&](int number) { return command.action == InputAction::Softkey && key == number; };
    const bool pending = s.sample_pending();
    engine_notice_.clear();
    if (plugin_category_) {
        if (key == '\n') {
            const int choice = std::clamp(*plugin_category_, 0, int(cards.groups.size()) - 1);
            plugin_category_.reset();
            if (choice == page.group) return true;
            page = plugin_page(cards, part, cards.groups[choice].id, 0, 0, {});
            plugin_symbol_.clear();
        } else {
            *plugin_category_ = std::clamp(*plugin_category_ + (key == 'x') - (key == 'f'),
                                           0, int(cards.groups.size()) - 1);
            return true;
        }
    } else if (command.action == InputAction::Edit && second_pane_) {
        if (index >= 0 || cards.groups.size() > 1) plugin_category_ = page.group;
        return true;
    } else if (softkey(4)) {
        if (pending || s.track_transport.taking() || s.track_transport.pending_take()) {
            engine_notice_ = pending ? "SAMPLE PENDING" : "STOP TO REPLACE";
            return true;
        }
        open_assign_uri = part.engine.plugin_uri;
        return true;
    } else if (softkey(5)) {
        native_choice_ = part.voice == VoiceMode::Mono ? 0 : 1;
        native_picker_track_ = selected_;
        browser_ = Browser::NativeVoice;
    } else if (softkey(7) || (command.action == InputAction::Edit && index == -2 && !second_pane_)) {
        const auto error = s.plugin_error(slot);
        if (!cards.sample || !error.empty() || pending) {
            engine_notice_ = pending ? "SAMPLE PENDING" : !error.empty() ? "LV2 UNAVAILABLE" : "NO FILE INPUT";
        } else {
            prompt_ = Prompt::Sample;
            typed_.clear();
            status_.clear();
            text_cursor_ = std::string::npos;
        }
    } else if (softkey(8)) {
        if (pending) { engine_notice_ = "SAMPLE PENDING"; return true; }
        const bool retry = !s.plugin_error(slot).empty();
        ask(retry ? "Retry LV2 instrument" : "Reset LV2 instrument", track.name,
            retry ? "Restore stored controls and state" : "Embedded assets, plugin state and Base reset",
            [this, owner = selected_, uri = part.engine.plugin_uri] {
                app_.with_polyphonic([&](auto& session) {
                    const int target = lab_track_find(&session.seq.project, owner);
                    if (target < 0 || owner != selected_ || session.tracks->parts[target].engine.plugin_uri != uri) return;
                    std::string error;
                    if (session.reset_plugin_state(target, error)) {
                        session.history.describe("Reset or retry LV2 instrument");
                        engine_notice_ = "LV2 READY";
                    } else engine_notice_ = std::move(error);
                });
            });
        dialog_.scope_label = "Instrument instance";
    } else if (command.action == InputAction::PageStep) {
        int group = page.group, next = page.page + key;
        if (next < 0 && group > 0) next = cards.pages(--group) - 1;
        else if (next == cards.pages(group) && group + 1 < int(cards.groups.size())) {
            ++group;
            next = 0;
        }
        page = plugin_page(cards, part, cards.groups[group].id, next, plugin_cell_, plugin_symbol_);
    } else if (command.action == InputAction::Steer && second_pane_ && (key == 'z' || key == 'c')) {
        const int group = std::clamp(page.group + (key == 'z' ? -1 : 1), 0, int(cards.groups.size()) - 1);
        if (group != page.group) {
            plugin_symbol_.clear();
            page = plugin_page(cards, part, cards.groups[group].id, 0, 0, {});
        }
    } else if (command.action == InputAction::Steer && !second_pane_) {
        const int delta = key == 'f' ? -2 : key == 'x' ? 2 : key == 'z' ? -1 : key == 'c' ? 1 : 0;
        if (delta && (std::abs(delta) == 2 || (delta < 0 ? page.cell % 2 : !(page.cell % 2)))) {
            const int previous = page.cell;
            for (int cell = page.cell + delta; cell >= 0 && cell < 8; cell += delta) {
                if (page.indices[cell] != -1) { page.cell = cell; break; }
                if (std::abs(delta) == 1) break;
            }
            if (cards.sample && page.cell == previous) {
                if (delta == 2) page.cell = 7;
                if (delta == -2 && previous == 7) {
                    const auto first = std::find_if(page.indices.begin(), page.indices.end(),
                        [](int candidate) { return candidate >= 0; });
                    if (first != page.indices.end()) page.cell = int(first - page.indices.begin());
                }
            }
        }
        const int focused = page.indices[page.cell];
        plugin_symbol_ = focused < 0 ? "" : part.plugin_controls[focused].symbol;
    } else if (!second_pane_ && index >= 0 && !pending) {
        if (softkey(6)) s.learn_cc(slot, index, true);
        if (command.action == InputAction::Property) adjust_engine_control(s, slot, index, key);
    }
    plugin_group_ = cards.groups[page.group].id;
    plugin_page_ = page.page;
    if (command.action != InputAction::PageStep) plugin_cell_ = page.cell;
    return true;
}

void TrackViewModel::plugin_engine_view(TrackView& v, const PolyphonicSession& s, int slot) const {
    const auto& part = s.tracks->parts[slot];
    const auto* info = instrument::lv2_plugin(part.engine.plugin_uri);
    const auto cards = plugin_cards(s, slot);
    const auto page = plugin_page(cards, part, plugin_group_, plugin_page_, plugin_cell_, plugin_symbol_);
    auto& view = v.engine;
    view.valid = true;
    view.scope_focus = v.second_pane;
    view.focus = page.cell;
    view.scope = info ? info->name : "Missing LV2";
    const auto error = s.plugin_error(slot);
    view.info = std::string(error.empty() ? "[OK] " : "[ERR] ") + category_name(cards.groups[page.group]);
    const int current = cards.page_offset(page.group) + page.page + 1;
    const int total = cards.page_offset(cards.groups.size());
    v.page_back = current > 1;
    v.page_forward = current < total;
    if (plugin_category_) {
        auto& popup = view.categories;
        popup.title = "ENG CATEGORY";
        popup.total = cards.groups.size();
        popup.focus = std::clamp(*plugin_category_, 0, popup.total - 1);
        popup.first = std::clamp(popup.focus - 3, 0, std::max(0, popup.total - int(popup.names.size())));
        for (int i = 0; i < int(popup.names.size()) && popup.first + i < popup.total; ++i)
            popup.names[i] = category_name(cards.groups[popup.first + i]);
    }
    v.pager = "BNK " + std::to_string(current) + "/" + std::to_string(total);
    view.notice = engine_notice_;
    if (s.sample_pending()) view.notice = "SAMPLE PENDING";
    else if (!error.empty()) view.notice = error;
    else if (view.notice.empty()) view.notice = s.sample_status(slot);
    for (int i = 0; i < int(page.indices.size()); ++i) {
        const int index = page.indices[i];
        if (index == -2) {
            const auto& assets = part.plugin_state.assets;
            size_t bytes = 0;
            for (const auto& asset : assets) bytes += asset.bytes.size();
            const auto value = assets.empty() ? std::string("None") :
                assets.front().name + " " + std::to_string((bytes + 1023) / 1024) + " KiB";
            view.cards[i] = {-1, "ASSET (8 MiB MAX)", value, 0, 0, true};
        } else if (index >= 0) {
            const float base = s.control_base(slot, index);
            const float effective = s.control_value(slot, index);
            view.cards[i] = {index, s.control_name(slot, index), s.control_text(slot, index, base),
                s.control_normal(slot, index, base), s.control_normal(slot, index, effective)};
            if (!view.scope_focus && i == view.focus && s.learning_cc(slot, index))
                view.notice = "LRN CC CH" + std::to_string(s.seq.project.tracks[slot].channel);
            else if (!view.scope_focus && i == view.focus && view.notice.empty()) {
                if (s.writing()) view.notice = "WRT";
                else if (s.control_overridden(slot, index)) view.notice = "OVR";
                else if (s.control_cc(slot, index)) view.notice = "CC " + std::to_string(s.control_cc(slot, index) - 1);
            }
        }
    }
}

TrackViewModel::AutoLane TrackViewModel::auto_lane(const PolyphonicSession& s, int slot, int address) {
    if (track_cc_parameter(address)) return {address, {}};
    const int index = s.control_index(slot, address);
    if (!s.control_available(slot, index, true)) return {};
    const auto& part = s.tracks->parts[slot];
    if (address >= track_fx_base) {
        const auto& fx = part.fx_slots[(address - track_fx_base) / instrument::kFxMaxParams];
        return {address, fx.lv2_uri.empty() ? std::to_string(int(fx.internal_id)) : fx.lv2_uri};
    }
    if (s.is_plugin(slot))
        return {address, part.engine.plugin_uri + "/" + part.plugin_controls[index].symbol};
    const auto& track = s.seq.project.tracks[slot];
    return {address, std::to_string(track.engine) + "/" + s.descriptor(slot).parameters[index].id};
}

std::vector<TrackViewModel::AutoRow> TrackViewModel::auto_rows(const PolyphonicSession& s, int slot) {
    std::vector<AutoRow> rows;
    const auto append = [&](int index, const std::string& group) {
        auto lane = auto_lane(s, slot, s.control_address(slot, index));
        if (lane.address >= 0)
            rows.push_back({std::move(lane), group.empty() ? s.control_name(slot, index) :
                group + " / " + s.control_name(slot, index)});
    };
    const auto& d = s.descriptor(slot);
    if (s.is_plugin(slot)) {
        for (const auto& group : plugin_cards(s, slot).groups)
            for (int index : group.ports) append(index, category_name(group));
    } else if (d.engine == ENGINE_AMY) {
        unsigned count;
        const auto* panels = amy_panels(s.seq.project.tracks[slot].patch, &count);
        for (unsigned category = 0; category < count; ++category)
            for (unsigned page = 0; page < panels[category].pages; ++page)
                for (int item : panels[category].cards[page])
                    if (item) append(item - 1, panels[category].name);
    } else {
        for (int voice = -1; voice < int(d.voice_count); ++voice)
            for (int index : scope_controls(s, slot, voice < 0 ? 0 : d.voices[voice].note))
                append(index, scope_name(d, voice));
    }
    for (unsigned i = s.is_plugin(slot) ? s.tracks->parts[slot].plugin_controls.size() : d.parameter_count;
         i < s.control_count(slot); ++i) append(i, {});
    for (int cc = 0; cc < track_cc_end - track_cc_base; ++cc)
        rows.push_back({{track_cc_base + cc, {}}, "MIDI CC " + std::to_string(cc)});
    return rows;
}

int TrackViewModel::auto_address(const PolyphonicSession& s, int slot) const {
    const auto it = auto_lanes_.find(selected_);
    if (it == auto_lanes_.end()) {
        for (unsigned i = 0; i < s.control_count(slot); ++i)
            if (s.control_available(slot, i, true)) return s.control_address(slot, i);
        return -1;
    }
    return auto_lane(s, slot, it->second.address) == it->second ? it->second.address : -1;
}

void TrackViewModel::auto_from_engine() {
    auto& lane = auto_lanes_[selected_];
    bool available = false;
    app_.inspect_polyphonic([&](const auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot < 0 || second_pane_ || !(native_engine(s, slot) || s.is_plugin(slot))) return;
        TrackView view;
        engine_view(view, s, slot);
        if (view.engine.focus < 0) return;
        const int index = view.engine.cards[view.engine.focus].index;
        auto next = auto_lane(s, slot, s.control_address(slot, index));
        if (next.address < 0) return;
        last_control_lanes_[selected_] = lane = std::move(next);
        available = true;
    });
    show(Screen::Auto);
    second_pane_ = true;
    status_ = available ? "" : "No automatable ENG control";
}

void TrackViewModel::open_auto_chooser() {
    app_.inspect_polyphonic([&](const auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot < 0) return;
        auto rows = auto_rows(s, slot);
        if (rows.empty()) return;
        const int address = auto_address(s, slot);
        const auto it = std::find_if(rows.begin(), rows.end(), [&](const auto& row) { return row.lane.address == address; });
        const int initial = it == rows.end() ? 0 : int(it - rows.begin());
        auto_chooser_ = AutoChooser{std::move(rows), selected_, s.tracks->parts[slot].selected, initial};
    });
}

void TrackViewModel::auto_chooser_input(int key) {
    auto& chooser = *auto_chooser_;
    if (key == 'f' || key == 'x')
        chooser.row = std::clamp(chooser.row + (key == 'x' ? 1 : -1), 0, int(chooser.rows.size()) - 1);
    if (key != '\n') return;
    const auto& lane = chooser.rows[chooser.row].lane;
    app_.inspect_polyphonic([&](const auto& s) {
        const int slot = lab_track_find(&s.seq.project, chooser.owner);
        if (slot < 0 || selected_ != chooser.owner || s.tracks->parts[slot].selected != chooser.pattern) return;
        if (!(auto_lane(s, slot, lane.address) == lane)) {
            status_ = "Automation target unavailable";
            return;
        }
        auto_lanes_[selected_] = lane;
        if (!track_cc_parameter(lane.address)) last_control_lanes_[selected_] = lane;
        status_.clear();
    });
    auto_chooser_.reset();
}

void TrackViewModel::step_auto_lane(int direction) {
    app_.inspect_polyphonic([&](const auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot < 0) return;
        const auto rows = auto_rows(s, slot);
        const int address = auto_address(s, slot);
        const auto it = std::find_if(rows.begin(), rows.end(), [&](const auto& row) { return row.lane.address == address; });
        const int next = it == rows.end() ? 0 : std::clamp(int(it - rows.begin()) + direction, 0, int(rows.size()) - 1);
        const auto& lane = rows[next].lane;
        auto_lanes_[selected_] = lane;
        if (!track_cc_parameter(lane.address)) last_control_lanes_[selected_] = lane;
        status_.clear();
    });
}

void TrackViewModel::toggle_auto_cc() {
    app_.inspect_polyphonic([&](const auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot < 0) return;
        const int address = auto_address(s, slot);
        if (!track_cc_parameter(address)) {
            if (address >= 0) last_control_lanes_[selected_] = auto_lane(s, slot, address);
            auto_lanes_[selected_] = {track_cc_base + 74, {}};
        } else if (const auto it = last_control_lanes_.find(selected_); it != last_control_lanes_.end()) {
            auto_lanes_[selected_] = it->second;
        } else auto_lanes_.erase(selected_);
        status_.clear();
    });
}

}
