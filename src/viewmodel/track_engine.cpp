// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"
#include "data_home.h"
#include "pcm_samples.h"

#include <algorithm>
#include <cstdio>
#include <numeric>

namespace viewmodel {
using namespace model;
using app::InputAction;

namespace {
constexpr int cards_per_page = 8;
constexpr int lfo_page = 4;
// Keep the three TIME controls at their existing automation addresses.
// The last row edits pad metadata, outside the control catalog.
struct PadPage { const char* title; const char* purpose; };
constexpr PadPage pad_pages[] = {
    {"SAMPLE", "WAV, trim, tuning"},
    {"ENV", "Amp & filter ADSR"},
    {"TONE", "Filter, drive, FX"},
    {"TIME", "Gate, rate, name, choke"},
    {"LFO", "Two modulation sources"},
};
constexpr int pad_page_count = std::size(pad_pages);
static_assert(pad_page_count == lfo_page + 1 && cards_per_page == int(PCM_LFO_STRIDE));

// TIME ends after three controls. Its labels and choke settings are metadata.
int first_card(const InstrumentDescriptor& d, int page) {
    return d.engine == ENGINE_PCM && page == lfo_page ? PCM_STRIDE : page * cards_per_page;
}

constexpr std::array<int, 5> time_cells{0, 2, 4, 6, 7};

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
struct AmyBank {
    const char* label;
    const char* short_label;
    int first_patch;
    int count;
};

constexpr std::array<AmyBank, 7> amy_banks{{
    {"Juno-106 Bank A", "Juno A", 0, 64},
    {"Juno-106 Bank B", "Juno B", 64, 64},
    {"DX-7 Bank 1", "DX7 B1", 128, 32},
    {"DX-7 Bank 2", "DX7 B2", 160, 32},
    {"DX-7 Bank 3", "DX7 B3", 192, 32},
    {"DX-7 Bank 4", "DX7 B4", 224, 32},
    {"AMY Specials", "Special", 256, 2},
}};

int amy_bank_for_patch(int patch) {
    for (int i = 0; i < int(amy_banks.size()); ++i)
        if (patch >= amy_banks[i].first_patch && patch < amy_banks[i].first_patch + amy_banks[i].count) return i;
    return 0;
}

std::string amy_patch_row_label(int patch) {
    char num[8];
    std::snprintf(num, sizeof num, "%03d ", patch);
    const auto* p = lab_patch(patch);
    return std::string(num) + (p ? p->name : "Patch");
}

struct DrumMachineInfo {
    EngineId engine;
    const char* label;
    const char* detail;
};

constexpr std::array<DrumMachineInfo, 4> drum_machines{{
    {ENGINE_6W6, "Schwung 6W6", "7 voices, 72 params (606 analog)"},
    {ENGINE_8W8, "Schwung 8W8", "16 voices, 101 params (808 analog)"},
    {ENGINE_9W9, "Schwung 9W9", "11 voices, 93 params (909 + WAV)"},
    {ENGINE_PCM, "Sample Drums", "16 WAV pads, dual LFOs"},
}};

struct Lv2CategoryGroup {
    std::string name;
    std::vector<const instrument::Lv2Plugin*> plugins;
};

std::vector<Lv2CategoryGroup> lv2_categories() {
    std::vector<Lv2CategoryGroup> groups;
    if (!instrument::lv2_catalog_ready()) return groups;
    const auto& all = instrument::lv2_instruments();
    if (all.empty()) return groups;
    Lv2CategoryGroup all_group{"All LV2", {}};
    Lv2CategoryGroup with_presets{"Presets", {}};
    Lv2CategoryGroup samplers{"Samplers", {}};
    std::vector<Lv2CategoryGroup> classes;
    for (const auto& plugin : all) {
        all_group.plugins.push_back(&plugin);
        if (!plugin.presets.empty()) with_presets.plugins.push_back(&plugin);
        if (!plugin.file_property.empty()) samplers.plugins.push_back(&plugin);
        if (!plugin.classification.empty() && plugin.classification != "Instrument" &&
            plugin.classification != "Instrument Plugin" && plugin.classification != "Plugin") {
            auto it = std::find_if(classes.begin(), classes.end(),
                [&](const auto& g) { return g.name == plugin.classification; });
            if (it == classes.end()) classes.push_back({plugin.classification, {&plugin}});
            else it->plugins.push_back(&plugin);
        }
    }
    groups.push_back(std::move(all_group));
    if (!with_presets.plugins.empty()) groups.push_back(std::move(with_presets));
    if (!samplers.plugins.empty()) groups.push_back(std::move(samplers));
    std::sort(classes.begin(), classes.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    for (auto& g : classes) groups.push_back(std::move(g));
    return groups;
}

struct EngTarget {
    enum class Kind { None, Amy, Drum, Lv2, Midi, Audio } kind = Kind::None;
    EngineId engine = ENGINE_AMY;
    int patch = 0;
    const instrument::Lv2Plugin* plugin = nullptr;
    std::string preset_uri;
    std::string preset_label;
    std::string preset_bank;
    std::string display_name;
    bool available = true;
    std::string unavailable_reason;
};

void wrap_detail_lines(std::vector<std::string>& out, const std::string& prefix,
                       const std::string& text, size_t width = 48) {
    if (text.empty()) return;
    std::string remaining = text;
    bool first = true;
    while (!remaining.empty()) {
        const std::string lead = first ? prefix : std::string(std::min<size_t>(prefix.size(), 8), ' ');
        const size_t avail = width > lead.size() ? width - lead.size() : 16;
        if (remaining.size() <= avail) {
            out.push_back(lead + remaining);
            break;
        }
        size_t cut = remaining.rfind(' ', avail);
        if (cut == std::string::npos || cut < avail / 2) cut = avail;
        out.push_back(lead + remaining.substr(0, cut));
        remaining.erase(0, cut);
        while (!remaining.empty() && remaining.front() == ' ') remaining.erase(0, 1);
        first = false;
    }
}

struct ImpactInfo {
    bool is_current = false;
    std::string title;
    std::string scope;
    std::string loss;
};

ImpactInfo evaluate_impact(const PolyphonicSession& s, int slot, const EngTarget& target) {
    ImpactInfo info;
    const auto& track = s.seq.project.tracks[slot];
    const auto& part = s.tracks->parts[slot];
    const bool cur_plugin = s.is_plugin(slot);
    const bool cur_drum = track.kind == TRACK_DRUM;

    if (target.kind == EngTarget::Kind::Lv2 && target.plugin) {
        if (cur_plugin && part.engine.plugin_uri == target.plugin->uri) {
            if (target.preset_uri.empty()) {
                info.is_current = true;
                info.loss = "Current engine (no change)";
                return info;
            }
            info.title = "Load LV2 preset";
            info.scope = "Instrument state and Base";
            info.loss = "LV2 state and Base values replaced (patterns & CC kept)";
            return info;
        }
        info.title = "Replace LV2 instrument";
        info.scope = "Instrument and its patterns";
        info.loss = cur_drum ? "Drum notes, Base, automation and mappings lost" :
            cur_plugin ? "State, assets, Base, automation and mappings lost" :
            "Engine Base, automation and CC/macro mappings lost";
        return info;
    }
    if (target.kind == EngTarget::Kind::Amy) {
        if (!cur_plugin && track.engine == ENGINE_AMY && track.patch == target.patch) {
            info.is_current = true;
            info.loss = "Current engine (no change)";
            return info;
        }
        const bool patch_only = !cur_plugin && track.engine == ENGINE_AMY;
        info.title = patch_only ? "Change AMY patch" : "Replace engine";
        info.scope = "Track and its patterns";
        info.loss = cur_plugin ? "Automation, LV2 state, assets, controls and mappings lost" :
            patch_only ? "Patch Base and incompatible automation lost" :
            cur_drum ? "Notes, engine Base, automation and mappings lost" :
            "Engine Base, automation and CC/macro mappings lost";
        return info;
    }
    if (target.kind == EngTarget::Kind::Drum) {
        if (!cur_plugin && track.engine == target.engine) {
            info.is_current = true;
            info.loss = "Current engine (no change)";
            return info;
        }
        info.title = cur_drum ? "Replace drum kit" : "Replace engine";
        info.scope = "Track and its patterns";
        info.loss = cur_plugin ? "Notes, automation, LV2 state, assets, controls and mappings lost" :
            cur_drum ? "Unmapped hits, Base, automation and mappings lost" :
            "Notes, engine Base, automation and mappings lost";
        return info;
    }
    if (target.kind == EngTarget::Kind::Midi) {
        if (!cur_plugin && !s.is_audio(slot) && track.engine == ENGINE_MIDI) {
            info.is_current = true;
            info.loss = "Current engine (no change)";
            return info;
        }
        info.title = "Replace engine";
        info.scope = "Track and its patterns";
        info.loss = cur_plugin ? "Automation, LV2 state, assets, controls and mappings lost" :
            s.is_audio(slot) ? "Pattern WAV links and bounds lost" :
            cur_drum ? "Notes, engine Base, automation and mappings lost" :
            "Engine Base, automation and CC/macro mappings lost";
        return info;
    }
    if (target.kind == EngTarget::Kind::Audio) {
        if (s.is_audio(slot)) {
            info.is_current = true;
            info.loss = "Current engine (no change)";
            return info;
        }
        info.title = "Replace with Audio";
        info.scope = "Track and its patterns";
        info.loss = cur_plugin ? "Notes, automation, LV2 state, assets, controls and mappings lost" :
            "Notes, engine Base, automation and mappings lost";
        return info;
    }
    return info;
}

constexpr std::array<int, 5> allocations{1, 2, 4, 6, LAB_MAX_TRACK_VOICES};
constexpr int voice_choices = 3 + allocations.size();
}

bool TrackViewModel::native_eng_input(app::InputCommand command) {
    if (page_ != Screen::Eng || confirming() || naming() || browsing() || help_.visible) return false;
    const auto action = command.action;
    if (action != InputAction::Steer && action != InputAction::Property &&
        action != InputAction::PageStep && action != InputAction::Softkey &&
        !(action == InputAction::Edit && (command.value == '\n' || command.value == '\b' || command.value == 127))) return false;

    bool handled = false;
    bool open_browser = false;
    bool open_learn = false;
    std::optional<PadJob> pcm_edit;
    bool browse_pad = false;
    std::optional<std::pair<TrackId, PatternId>> pick_wav;
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot >= 0 && s.is_plugin(slot)) { handled = plugin_eng_input(command, s, slot, open_browser, open_learn); return; }
        if (slot >= 0 && s.is_audio(slot)) {
            const bool want_pick = (action == InputAction::Softkey && command.value == 5) ||
                (action == InputAction::Edit && command.value == '\n' && audio_eng_focus_ == 0);
            if (want_pick && s.tracks) {
                pick_wav = {selected_, s.tracks->parts[slot].selected};
                handled = true;
                return;
            }
            handled = audio_eng_input(command, s, slot, open_browser);
            return;
        }
        if (!native_engine(s, slot)) return;

        handled = true;
        const auto& d = s.descriptor(slot);
        const auto& track = s.seq.project.tracks[slot];
        const int key = command.value;
        auto& focus = engine_focus_;
        engine_notice_.clear();
        unsigned panel_count = 0;
        const AmyPanel* panels = d.engine == ENGINE_AMY ? amy_panels(track.patch, &panel_count) : nullptr;
        int voice = !panels && focus.voice ? instrument_voice(&d, focus.voice) : -1;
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
            open_browser = true;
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

        const bool sample_drums = d.engine == ENGINE_PCM;
        if (native_category_) {
            const int last = sample_drums ? PCM_PADS * pad_page_count : categories - 1;
            if (action == InputAction::PageStep) {
                *native_category_ = command.page_target(*native_category_, last, ControlChooserView::rows);
            } else if (key == '\n') {
                const int row = std::clamp(*native_category_, 0, last);
                if (sample_drums && row) {
                    set_scope(1 + (row - 1) / pad_page_count);
                    focus.page = (row - 1) % pad_page_count;
                    focus.card = 0;
                } else set_scope(row);
                native_category_.reset();
            } else if (key == 'f' || key == 'x') {
                *native_category_ = std::clamp(*native_category_ + (key == 'x' ? 1 : -1), 0, last);
            }
            return;
        }
        if (second_pane_) {
            if (action == InputAction::Edit) {
                native_category_ = sample_drums && category ?
                    1 + voice * pad_page_count + std::clamp(focus.page, 0, pad_page_count - 1) : category;
                return;
            }
            if (action == InputAction::Softkey && key == 6) { open_learn = true; return; }
            if (action == InputAction::Steer) {
                if (key == 'z' || key == 'c')
                    set_scope(std::clamp(category + (key == 'z' ? -1 : 1), 0, categories - 1));
                return;
            }
        }
        // Hardware navigation stays within the current page. 3/9 change pages.
        if (action == InputAction::PageStep && !command.list_key()) {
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
            if (d.engine == ENGINE_PCM) voice = category - 1;
        }
        auto indices = panels ? std::vector<int>{} : scope_controls(s, slot, scope_value(category));
        const int pages = panels ? int(panels[category].pages) : scope_page_count(int(indices.size()));
        focus.page = std::clamp(focus.page, 0, pages - 1);
        const int first = panels ? 0 : first_card(d, focus.page);
        if (panels) {
            for (int item : panels[category].cards[focus.page])
                if (item) indices.push_back(item - 1);
        }
        const bool pad_time = d.engine == ENGINE_PCM && voice >= 0 && focus.page == 3;
        const int count = pad_time ? int(time_cells.size()) : std::min(cards_per_page, int(indices.size()) - first);
        if (count <= 0) return;
        if (command.list_key()) {
            if (pad_time) {
                focus.card = key < 0 ? 0 : (command.edge() || focus.card == 4 ? 4 : 3);
                second_pane_ = false;
                return;
            }
            const int column = focus.card % 2;
            const int bottom = count - 1;
            if (command.edge()) focus.card = key < 0 ? 0 : bottom;
            else if (key < 0) focus.card = std::min(column, bottom);
            else focus.card = bottom - int(bottom > 0 && bottom % 2 != column);
            second_pane_ = false;
            return;
        }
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
        if (pad_time && action == InputAction::Steer) {
            if (key == 'f') focus.card = std::max(0, std::min(card, 3) - 1);
            if (key == 'x') focus.card = card == 4 ? 4 : std::min(3, card + 1);
            if (key == 'c') focus.card = 4;
            if (key == 'z' && card == 4) focus.card = 3;
            return;
        }
        if (pad_time && card >= 3 && !second_pane_) {
            const auto& kit = s.tracks->parts[slot].pcm;
            if (!kit || unsigned(voice) >= PCM_PADS) return;
            if (pad_job_) { engine_notice_ = "Wait for WAV or Esc"; return; }
            const auto& pad = kit->pads[voice];
            if (card == 3 && action == InputAction::Edit && key == '\n') {
                prompt_ = Prompt::PadName;
                typed_ = pad.name;
                text_cursor_ = typed_.size();
            } else if (card == 4 && action == InputAction::Property) {
                const int delta = key == 'k' ? 4 : key == 'n' ? -4 : key == 'm' ? 1 : -1;
                const int group = std::clamp(pad.choke + delta, 0, 16);
                if (group == pad.choke) return;
                auto next = std::make_shared<instrument::PcmKit>(*kit);
                next->pads[voice].choke = group;
                apply_pad(s, slot, voice, std::move(next));
            } else if (action == InputAction::Softkey && key == 6) engine_notice_ = "Manual only";
            if (action != InputAction::Softkey || key != 7) return;
        }
        const int index = indices[first + (pad_time ? std::min(card, 2) : card)];

        if (d.engine == ENGINE_PCM && voice >= 0 && index < PCM_MIX_LEVEL && !second_pane_) {
            using namespace instrument;
            const int field = index % PCM_STRIDE;
            const auto& kit = s.tracks->parts[slot].pcm;
            if (!kit || unsigned(voice) >= PCM_PADS) return;
            const auto& pad = kit->pads[voice];
            if (action == InputAction::Property && pad.gated && (field == Hold || field == FilterHold)) {
                engine_notice_ = "GATED: release on lift";
                return;
            }
            if (field == Wav && action == InputAction::Edit) {
                browse_pad = key == '\n';
                if (browse_pad || !pad.path.empty()) {
                    pcm_edit = PadJob{selected_, s.seq.revision, voice, kit, std::make_shared<PcmKit>(*kit), {}, {}};
                    if (!browse_pad) {
                        auto& cleared = pcm_edit->next->pads[voice];
                        cleared = {};
                        cleared.name = pad.name;
                        cleared.choke = pad.choke;
                        cleared.gated = pad.gated;
                        cleared.duration = pad.duration;
                        cleared.stretch = pad.stretch;
                    }
                }
                return;
            }
            if (action == InputAction::Property && (field == Start || field == End || field >= Trigger)) {
                auto next = std::make_shared<PcmKit>(*kit);
                auto& edit = next->pads[voice];
                const int dir = key == 'k' || key == 'm' ? 1 : -1;
                const bool large = key == 'k' || key == 'n';
                if (field == Trigger) edit.gated = dir > 0;
                else if (field == Mode) edit.stretch = dir > 0;
                else if (field == Duration) edit.duration = std::clamp(edit.duration + dir * (large ? 10 : 1), 50, 200);
                else {
                    if (!pad.audio) { engine_notice_ = "Assign WAV first"; return; }
                    const int delta = dir * (large ? int(pad.rate / 100) : 1);
                    if (field == Start) edit.start = std::clamp<int64_t>(int64_t(pad.start) + delta, 0, pad.end - 1);
                    else edit.end = std::clamp<int64_t>(int64_t(pad.end) + delta, pad.start + 1, pad.frames);
                }
                if (edit.start == pad.start && edit.end == pad.end && edit.gated == pad.gated &&
                    edit.stretch == pad.stretch && edit.duration == pad.duration) return;
                pcm_edit = PadJob{selected_, s.seq.revision, voice, kit, std::move(next), {}, {}};
                return;
            }
            if ((field == Wav || field == Start || field == End || field >= Trigger) &&
                (action == InputAction::Property || (action == InputAction::Softkey && key == 6))) {
                engine_notice_ = "Manual only";
                return;
            }
        }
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
    if (pcm_edit && browse_pad) {
        open_file_picker([](const auto& path) { return file_kind(path) == FileKind::Wav; },
            [this, job = std::make_shared<PadJob>(std::move(*pcm_edit))](const FileEntry& entry) {
                auto& pad = job->next->pads[job->lane];
                const auto info = inspect_wav(entry.path, &file_notice_);
                if (!info) return;
                pad.path = std::filesystem::absolute(entry.path).string();
                pad.original.reset();
                pad.start = 0;
                pad.end = info->total_frames;
                pad.frames = info->total_frames;
                file_picker_.reset();
                stage_pad(std::move(*job));
            }, true);
    } else if (pcm_edit) stage_pad(std::move(*pcm_edit));
    if (pick_wav) pick_audio_wav(pick_wav->first, pick_wav->second);
    if (open_browser) open_eng_browser();
    if (open_learn) open_learn_manager();
    return handled;
}

void TrackViewModel::apply_pad(PolyphonicSession& s, int slot, int lane, instrument::PcmState kit) {
    s.tracks->parts[slot].pcm = std::move(kit);
    ++s.seq.revision;
    s.history.describe_pad(s.seq.project.tracks[slot].id, lane);
    engine_notice_.clear();
}

void TrackViewModel::stage_pad(PadJob job) {
    if (pad_job_) {
        pad_job_->cancel->store(true);
        pending_pad_ = std::move(job);
        return;
    }
    job.cancel = std::make_shared<std::atomic<bool>>(false);
    job.worker = std::async(std::launch::async, [kit = job.next, lane = job.lane, cancel = job.cancel] {
        std::string error;
        auto& pad = kit->pads[lane];
        if (!pad.path.empty() && !prepare_pcm(pad, error, cancel.get()))
            return error.empty() ? std::string("WAV preparation failed") : error;
        return std::string{};
    });
    pad_job_ = std::move(job);
}

void TrackViewModel::poll_pad() {
    if (!pad_job_ || pad_job_->worker.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    auto job = std::move(*pad_job_);
    pad_job_.reset();
    const auto problem = job.worker.get();
    if (pending_pad_) {
        auto next = std::move(*pending_pad_);
        pending_pad_.reset();
        stage_pad(std::move(next));
        return;
    }
    if (job.cancel->load()) return;
    if (!problem.empty()) { status_ = engine_notice_ = problem; return; }
    app_.with_polyphonic([&](auto& s) {
        const int t = lab_track_find(&s.seq.project, job.owner);
        if (!s.tracks || t < 0 || s.seq.project.tracks[t].engine != ENGINE_PCM ||
            s.seq.revision != job.revision || s.tracks->parts[t].pcm != job.prior) {
            status_ = "Pad edit expired";
            return;
        }
        apply_pad(s, t, job.lane, std::move(job.next));
    });
}

void TrackViewModel::pick_audio_wav(TrackId owner, PatternId pattern_id) {
    open_file_picker(
        [](const std::filesystem::path& path) { return file_kind(path) == FileKind::Wav; },
        [this, owner, pattern_id](const FileEntry& file) {
            std::string err;
            const auto info = inspect_wav(file.path, &err);
            if (!info) {
                file_notice_ = err;
                audio_eng_notice_ = err;
                status_ = err;
                setup_notice_ = SetupNotice{err, SetupNotice::Error};
                return;
            }
            const float detected_bpm = detect_wav_bpm(file.path, 0, info->total_frames);
            bool ok = false;
            app_.with_polyphonic([&](auto& s) {
                PatternAudio audio;
                audio.path = file.path.string();
                audio.start_frame = 0;
                audio.end_frame = info->total_frames;
                audio.loop_start = 0;
                audio.loop_end = info->total_frames;
                audio.loop = false;
                audio.source_bpm = detected_bpm;
                audio.stretch_mode = AudioStretchMode::Free;
                if (s.set_pattern_audio(owner, pattern_id, audio, &err)) {
                    s.history.describe("Assign pattern WAV");
                    ok = true;
                }
            });
            if (ok) {
                file_picker_.reset();
                file_notice_.clear();
                audio_eng_notice_.clear();
                status_ = "WAV assigned: " + file.path.filename().string();
            } else {
                file_notice_ = err;
                audio_eng_notice_ = err;
                status_ = err;
            }
        }, true);
}

void TrackViewModel::render_audio_offline(TrackId owner, PatternId pattern_id) {
    OfflineStretchRequest req;
    float target_bpm = 120.0f;
    bool preserve_loop = false;
    std::string src_stem;
    bool valid = false;
    app_.inspect_polyphonic([&](const auto& s) {
        const int slot = lab_track_find(&s.seq.project, owner);
        if (slot < 0 || !s.is_audio(slot) || !s.tracks) return;
        const auto* pat = s.tracks->parts[slot].find(pattern_id);
        if (!pat || pat->audio.path.empty()) return;
        const auto& a = pat->audio;
        target_bpm = float(s.seq.project.bpm);
        const float src_bpm = a.source_bpm > 0.0f ? a.source_bpm : target_bpm;
        req.source_path = a.path;
        req.start_frame = a.loop ? a.loop_start : a.start_frame;
        req.end_frame = a.loop ? a.loop_end : a.end_frame;
        req.tempo_ratio = double(target_bpm) / double(src_bpm);
        req.semitones = 0;
        req.loop_wrap = a.loop;
        preserve_loop = a.loop;
        src_stem = std::filesystem::path(a.path).stem().string();
        valid = true;
    });
    if (!valid) {
        audio_eng_notice_ = "No WAV assigned";
        return;
    }
    const auto rec_dir = data_home() / "recordings";
    std::error_code ec;
    std::filesystem::create_directories(rec_dir, ec);
    std::string clean_stem;
    for (char c : src_stem) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_') clean_stem.push_back(c);
        else if (c == ' ') clean_stem.push_back('_');
    }
    if (clean_stem.empty()) clean_stem = "audio";
    if (clean_stem.size() > 24) clean_stem.resize(24);
    const std::string base_name = clean_stem + "_" + std::to_string(int(std::lround(target_bpm))) + "bpm";
    auto out_path = rec_dir / (base_name + ".wav");
    for (int suffix = 2; std::filesystem::exists(out_path, ec) && suffix < 1000; ++suffix) {
        out_path = rec_dir / (base_name + "_" + std::to_string(suffix) + ".wav");
    }
    req.output_path = out_path;

    uint64_t out_frames = 0;
    std::string err;
    bool ok = false;
    run_with_loading("STRETCHING WAV", "SignalsmithStretch: " + out_path.filename().string(),
        [&](const PolyphonicSession::LoadProgress& prog) {
            ok = render_stretched_wav(req, out_frames, err, [&](float p) {
                prog("Rendering " + std::to_string(int(std::lround(p * 100.0f))) + "%", std::clamp(p, 0.05f, 0.98f));
            });
        });
    if (!ok || !out_frames) {
        audio_eng_notice_ = err.empty() ? "Stretch render failed" : err;
        status_ = audio_eng_notice_;
        return;
    }
    app_.with_polyphonic([&](auto& s) {
        PatternAudio next;
        next.path = out_path.string();
        next.start_frame = 0;
        next.end_frame = out_frames;
        next.loop_start = 0;
        next.loop_end = out_frames;
        next.loop = preserve_loop;
        next.source_bpm = target_bpm;
        next.stretch_mode = AudioStretchMode::Free;
        if (s.set_pattern_audio(owner, pattern_id, next, &err)) {
            s.history.describe("Render stretched WAV");
            audio_eng_notice_ = "Rendered: " + out_path.filename().string();
            status_ = audio_eng_notice_;
        } else {
            audio_eng_notice_ = err;
        }
    });
}

bool TrackViewModel::audio_eng_input(app::InputCommand command, PolyphonicSession& s, int slot, bool& open_browser) {
    const auto action = command.action;
    const int key = command.value;
    auto& part = s.tracks->parts[slot];
    auto* pattern = part.find(part.selected);
    if (!pattern) return true;

    if (action == InputAction::Softkey) {
        audio_eng_notice_.clear();
        if (key == 4) { open_browser = true; return true; }
        if (key == 8) { show(Screen::RouteFx); return true; }
        if (key == 6) {
            if (pattern->audio.path.empty()) {
                audio_eng_notice_ = "Select a WAV first";
                return true;
            }
            auto next = pattern->audio;
            next.loop = !next.loop;
            std::string err;
            if (!s.set_pattern_audio(selected_, pattern->id, next, &err)) {
                audio_eng_notice_ = err.empty() ? "Invalid loop range" : err;
                return true;
            }
            s.history.describe(next.loop ? "Enable WAV loop" : "Disable WAV loop");
            return true;
        }
        if (key == 7) {
            if (pattern->audio.path.empty()) {
                audio_eng_notice_ = "No WAV assigned";
                return true;
            }
            std::string err;
            const auto info = inspect_wav(pattern->audio.path, &err);
            if (!info) {
                audio_eng_notice_ = err;
                return true;
            }
            if (audio_eng_focus_ == 6) {
                if (s.playing()) {
                    audio_eng_notice_ = "Stop playback before offline render";
                    return true;
                }
                const float target_bpm = float(s.seq.project.bpm);
                const float src_bpm = pattern->audio.source_bpm > 0.0f ? pattern->audio.source_bpm : target_bpm;
                const uint64_t r_start = pattern->audio.loop ? pattern->audio.loop_start : pattern->audio.start_frame;
                const uint64_t r_end = pattern->audio.loop ? pattern->audio.loop_end : pattern->audio.end_frame;
                if (r_end <= r_start) {
                    audio_eng_notice_ = "Selected range is empty";
                    return true;
                }
                char scope_buf[64];
                std::snprintf(scope_buf, sizeof scope_buf, "%.2fs  %.1f -> %.0f BPM%s",
                              double(r_end - r_start) / double(info->sample_rate),
                              src_bpm, target_bpm, pattern->audio.loop ? " (LOOP)" : "");
                const auto owner_id = selected_;
                const auto pat_id = pattern->id;
                ask("Render stretched WAV",
                    std::filesystem::path(pattern->audio.path).filename().string(),
                    "Saves to recordings/ & links ED pattern (Ctrl+Z undoes)",
                    [this, owner_id, pat_id] { render_audio_offline(owner_id, pat_id); });
                dialog_.scope_label = scope_buf;
                return true;
            }
            if (audio_eng_focus_ >= 1 && audio_eng_focus_ <= 5) {
                constexpr int bar_choices[4]{1, 2, 4, 8};
                const float bpm = pattern->audio.source_bpm > 0.0f ? pattern->audio.source_bpm : float(s.seq.project.bpm);
                int chosen_bars = 0;
                uint64_t bar_frames = 0;
                for (int attempt = 0; attempt < 4; ++attempt) {
                    const int idx = (audio_eng_bar_idx_ + attempt) % 4;
                    const int bars = bar_choices[idx];
                    const uint64_t f = frames_for_bars(bpm, info->sample_rate, bars);
                    if (f > 0 && pattern->audio.loop_start + f <= info->total_frames) {
                        chosen_bars = bars;
                        bar_frames = f;
                        audio_eng_bar_idx_ = (idx + 1) % 4;
                        break;
                    }
                }
                if (!chosen_bars) {
                    audio_eng_notice_ = "Not enough WAV left for 1 bar from Loop Start";
                    return true;
                }
                PatternAudio next = pattern->audio;
                next.loop = true;
                next.loop_end = next.loop_start + bar_frames;
                if (next.end_frame < next.loop_end) next.end_frame = next.loop_end;
                if (s.set_pattern_audio(selected_, pattern->id, next, &err)) {
                    s.history.describe("Set loop bars");
                    char bbuf[48];
                    std::snprintf(bbuf, sizeof bbuf, "Loop: %d bar%s (%.3fs @ %.1f BPM)",
                                  chosen_bars, chosen_bars > 1 ? "s" : "",
                                  double(bar_frames) / double(info->sample_rate), bpm);
                    audio_eng_notice_ = bbuf;
                } else {
                    audio_eng_notice_ = err;
                }
                return true;
            }
            PatternAudio reset = pattern->audio;
            reset.start_frame = 0;
            reset.end_frame = info->total_frames;
            reset.loop_start = 0;
            reset.loop_end = info->total_frames;
            reset.loop = false;
            reset.source_bpm = detect_wav_bpm(pattern->audio.path, 0, info->total_frames);
            reset.stretch_mode = AudioStretchMode::Free;
            if (s.set_pattern_audio(selected_, pattern->id, reset, &err)) {
                s.history.describe("Reset WAV range");
                audio_eng_notice_ = "Range reset";
            } else {
                audio_eng_notice_ = err;
            }
            return true;
        }
        return true;
    }

    if (action == InputAction::PageStep) {
        if (command.edge()) {
            audio_eng_focus_ = key < 0 ? 0 : 6;
            return true;
        }
        if (audio_eng_focus_ == 6) {
            if (pattern->audio.path.empty() || pattern->audio.source_bpm <= 0.0f) {
                audio_eng_notice_ = "No source BPM to scale";
                return true;
            }
            const float scaled = key < 0 ? (pattern->audio.source_bpm * 0.5f) : (pattern->audio.source_bpm * 2.0f);
            if (scaled < 20.0f || scaled > 300.0f) {
                audio_eng_notice_ = "BPM out of 20..300 range";
                return true;
            }
            PatternAudio next = pattern->audio;
            next.source_bpm = std::round(scaled * 10.0f) / 10.0f;
            std::string err;
            if (s.set_pattern_audio(selected_, pattern->id, next, &err)) {
                s.history.describe(key < 0 ? "Halve WAV BPM" : "Double WAV BPM");
                audio_eng_notice_.clear();
            } else {
                audio_eng_notice_ = err;
            }
            return true;
        }
        audio_eng_step_ = std::clamp(audio_eng_step_ + key, 0, 3);
        audio_eng_notice_.clear();
        return true;
    }

    if (action == InputAction::Steer) {
        audio_eng_notice_.clear();
        if (key == 'f' || key == 'z') audio_eng_focus_ = std::max(0, audio_eng_focus_ - 1);
        else if (key == 'x' || key == 'c') audio_eng_focus_ = std::min(6, audio_eng_focus_ + 1);
        return true;
    }

    if (action == InputAction::Edit && (key == '\b' || key == 127)) {
        if (audio_eng_focus_ == 0 && !pattern->audio.path.empty()) {
            std::string err;
            if (s.set_pattern_audio(selected_, pattern->id, PatternAudio{}, &err)) {
                s.history.describe("Clear pattern WAV");
                audio_eng_notice_ = "WAV cleared";
            }
        }
        return true;
    }

    if (action == InputAction::Edit && key == '\n' && audio_eng_focus_ == 3) {
        if (pattern->audio.path.empty()) {
            audio_eng_notice_ = "Select a WAV first";
            return true;
        }
        auto next = pattern->audio;
        next.loop = !next.loop;
        std::string err;
        if (!s.set_pattern_audio(selected_, pattern->id, next, &err)) {
            audio_eng_notice_ = err.empty() ? "Invalid loop range" : err;
        } else {
            s.history.describe(next.loop ? "Enable WAV loop" : "Disable WAV loop");
            audio_eng_notice_.clear();
        }
        return true;
    }

    if (action == InputAction::Edit && key == '\n' && audio_eng_focus_ == 6) {
        if (pattern->audio.path.empty()) {
            audio_eng_notice_ = "Select a WAV first";
            return true;
        }
        auto next = pattern->audio;
        next.stretch_mode = static_cast<AudioStretchMode>((int(next.stretch_mode) + 1) % 3);
        if (next.stretch_mode != AudioStretchMode::Free && next.source_bpm <= 0.0f) {
            const float det = detect_wav_bpm(next.path, next.loop ? next.loop_start : next.start_frame,
                                             next.loop ? next.loop_end : next.end_frame);
            next.source_bpm = det > 0.0f ? det : float(s.seq.project.bpm);
        }
        std::string err;
        if (!s.set_pattern_audio(selected_, pattern->id, next, &err)) {
            audio_eng_notice_ = err;
        } else {
            s.history.describe(next.stretch_mode == AudioStretchMode::Wsola ? "Enable WSOLA stretch" :
                               next.stretch_mode == AudioStretchMode::Repitch ? "Enable Repitch sync" :
                               "Disable WAV sync");
            audio_eng_notice_.clear();
        }
        return true;
    }

    if (action == InputAction::Property) {
        if (pattern->audio.path.empty()) {
            audio_eng_notice_ = "Select a WAV first";
            return true;
        }
        const bool coarse = key == 'k' || key == 'n';
        const int dir = (key == 'k' || key == 'm') ? 1 : -1;

        if (audio_eng_focus_ == 6) {
            PatternAudio next = pattern->audio;
            const float base = next.source_bpm > 0.0f ? next.source_bpm : float(s.seq.project.bpm);
            const float delta = (coarse ? 1.0f : 0.1f) * float(dir);
            const float cand = std::clamp(std::round((base + delta) * 10.0f) / 10.0f, 20.0f, 300.0f);
            if (cand == next.source_bpm) return true;
            next.source_bpm = cand;
            std::string err;
            if (s.set_pattern_audio(selected_, pattern->id, next, &err)) {
                s.history.describe("Edit WAV BPM", "audio/" + std::to_string(selected_) + "/" + std::to_string(pattern->id) + "/bpm");
                audio_eng_notice_.clear();
            } else {
                audio_eng_notice_ = err;
            }
            return true;
        }

        if (audio_eng_focus_ == 3) {
            auto next = pattern->audio;
            const bool want_loop = dir > 0;
            if (next.loop == want_loop) return true;
            next.loop = want_loop;
            std::string err;
            if (!s.set_pattern_audio(selected_, pattern->id, next, &err)) {
                audio_eng_notice_ = err.empty() ? "Invalid loop range" : err;
            } else {
                s.history.describe(next.loop ? "Enable WAV loop" : "Disable WAV loop");
                audio_eng_notice_.clear();
            }
            return true;
        }

        if (audio_eng_focus_ == 0) return true;

        std::string err;
        const auto info = inspect_wav(pattern->audio.path, &err);
        if (!info) {
            audio_eng_notice_ = err;
            return true;
        }
        constexpr double fine_secs[4]{0.001, 0.01, 0.1, 1.0};
        constexpr double coarse_secs[4]{0.01, 0.1, 1.0, 10.0};
        const int sc = std::clamp(audio_eng_step_, 0, 3);
        const double step_sec = coarse ? coarse_secs[sc] : fine_secs[sc];
        const uint64_t step = std::max<uint64_t>(1, uint64_t(std::llround(step_sec * info->sample_rate)));
        PatternAudio next = pattern->audio;

        if (audio_eng_focus_ == 1) { // Start
            if (dir < 0 && next.start_frame == 0) {
                audio_eng_notice_ = "Start at 0:00.000";
                return true;
            }
            const uint64_t cand = dir < 0
                ? (next.start_frame > step ? next.start_frame - step : 0)
                : next.start_frame + step;
            if (cand >= next.end_frame) {
                audio_eng_notice_ = "Invalid: Start >= Stop";
                return true;
            }
            if (next.loop && cand > next.loop_start) {
                audio_eng_notice_ = "Invalid: Start > Loop Start";
                return true;
            }
            if (!next.loop && cand > next.loop_start) {
                if (cand >= next.loop_end) {
                    audio_eng_notice_ = "Invalid: Start >= Loop End";
                    return true;
                }
                next.loop_start = cand;
            }
            next.start_frame = cand;
        } else if (audio_eng_focus_ == 2) { // Stop
            if (dir > 0 && next.end_frame >= info->total_frames) {
                audio_eng_notice_ = "Stop at EOF";
                return true;
            }
            const uint64_t cand = dir < 0
                ? (next.end_frame > step ? next.end_frame - step : 0)
                : std::min<uint64_t>(info->total_frames, next.end_frame + step);
            if (cand <= next.start_frame) {
                audio_eng_notice_ = "Invalid: Stop <= Start";
                return true;
            }
            if (next.loop && cand < next.loop_end) {
                audio_eng_notice_ = "Invalid: Stop < Loop End";
                return true;
            }
            if (!next.loop && cand < next.loop_end) {
                if (cand <= next.loop_start) {
                    audio_eng_notice_ = "Invalid: Stop <= Loop Start";
                    return true;
                }
                next.loop_end = cand;
            }
            next.end_frame = cand;
        } else if (audio_eng_focus_ == 4) { // Loop Start
            const bool coupled = (next.start_frame == next.loop_start);
            if (dir < 0 && next.loop_start <= (coupled ? 0ull : next.start_frame)) {
                audio_eng_notice_ = coupled ? "Loop Start at 0:00.000" : "Invalid: Loop Start < Start";
                return true;
            }
            const uint64_t floor_f = coupled ? 0ull : next.start_frame;
            const uint64_t cand = dir < 0
                ? (next.loop_start > step ? std::max(floor_f, next.loop_start - step) : floor_f)
                : next.loop_start + step;
            if (cand < floor_f || cand >= next.loop_end) {
                audio_eng_notice_ = "Invalid: Loop Start >= Loop End";
                return true;
            }
            next.loop_start = cand;
            if (coupled) next.start_frame = cand;
        } else if (audio_eng_focus_ == 5) { // Loop End
            const bool coupled_end = (next.end_frame == next.loop_end);
            const uint64_t ceil_f = coupled_end ? info->total_frames : next.end_frame;
            if (dir > 0 && next.loop_end >= ceil_f) {
                audio_eng_notice_ = coupled_end ? "Loop End at EOF" : "Invalid: Loop End > Stop";
                return true;
            }
            const uint64_t cand = dir < 0
                ? (next.loop_end > step ? next.loop_end - step : 0)
                : std::min(ceil_f, next.loop_end + step);
            if (cand <= next.loop_start || cand > ceil_f) {
                audio_eng_notice_ = "Invalid: Loop End <= Loop Start";
                return true;
            }
            next.loop_end = cand;
            if (coupled_end && cand > next.end_frame) next.end_frame = cand;
        }

        if (s.set_pattern_audio(selected_, pattern->id, next, &err)) {
            s.history.describe("Edit WAV bounds",
                "audio/" + std::to_string(selected_) + "/" + std::to_string(pattern->id) + "/" + std::to_string(audio_eng_focus_));
            audio_eng_notice_.clear();
        } else {
            audio_eng_notice_ = err;
        }
        return true;
    }
    return true;
}

void TrackViewModel::audio_eng_view(TrackView& v, const PolyphonicSession& s, int slot) const {
    auto& av = v.audio_eng;
    av = {};
    av.visible = true;
    av.focus = std::clamp(audio_eng_focus_, 0, 6);
    av.underruns = s.audio_underruns();
    const auto& part = s.tracks->parts[slot];
    const auto* pat = part.find(part.selected);
    if (!pat) return;

    int pat_idx = 1;
    for (size_t i = 0; i < part.patterns.size(); ++i)
        if (part.patterns[i].id == pat->id) { pat_idx = int(i) + 1; break; }
    av.pattern_label = std::string("ED: P") + (pat_idx < 10 ? "0" : "") + std::to_string(pat_idx) + " " + pat->name;

    const auto& a = pat->audio;
    av.has_file = !a.path.empty();
    av.loop_on = a.loop;
    av.loop_text = a.loop ? "ON" : "OFF";
    av.stretch_mode = a.stretch_mode;
    av.sync_text = a.stretch_mode == AudioStretchMode::Wsola ? "WSLA" :
                   a.stretch_mode == AudioStretchMode::Repitch ? "RPCH" : "FREE";
    if (a.source_bpm > 0.0f) {
        char bbuf[40];
        if (a.stretch_mode != AudioStretchMode::Free)
            std::snprintf(bbuf, sizeof bbuf, "%.1f -> %d BPM", a.source_bpm, s.seq.project.bpm);
        else
            std::snprintf(bbuf, sizeof bbuf, "%.1f BPM", a.source_bpm);
        av.bpm_text = bbuf;
    } else {
        av.bpm_text = "--.- BPM";
    }

    uint32_t rate = kAudioSampleRate;
    if (!av.has_file) {
        av.file_name = "(No WAV assigned)";
        av.format_info = "Enter or 5 WAV to pick";
        av.file_ok = false;
        av.start_text = av.end_text = av.loop_start_text = av.loop_end_text = "--:--.---";
    } else {
        av.file_name = std::filesystem::path(a.path).filename().string();
        std::string err;
        const auto info = inspect_wav(a.path, &err);
        if (info) {
            av.file_ok = true;
            rate = info->sample_rate;
            char rate_buf[32];
            if (rate % 1000 == 0) std::snprintf(rate_buf, sizeof rate_buf, "%ukHz", rate / 1000);
            else std::snprintf(rate_buf, sizeof rate_buf, "%.1fkHz", rate / 1000.0);
            av.format_info = std::string(rate_buf) + " " + (info->channels == 1 ? "MONO" : "ST") + " " +
                std::to_string(info->bits_per_sample) + (info->is_float ? "F" : "b") + "  " +
                format_wav_time(info->total_frames, rate);
        } else {
            av.file_ok = false;
            av.format_info = "MISSING/ERR: " + err;
        }
        av.start_text = format_wav_time(a.start_frame, rate);
        av.end_text = format_wav_time(a.end_frame, rate);
        av.loop_start_text = format_wav_time(a.loop_start, rate);
        av.loop_end_text = format_wav_time(a.loop_end, rate);
    }

    constexpr const char* step_hints[4]{
        "3/9 STEP:1ms  B/M +-1ms  K/N +-10ms",
        "3/9 STEP:10ms  B/M +-10ms  K/N +-100ms",
        "3/9 STEP:100ms  B/M +-0.1s  K/N +-1.0s",
        "3/9 STEP:1s  B/M +-1.0s  K/N +-10s",
    };
    av.step_label = av.focus == 6
        ? "OK Mode  B/M +-0.1  K/N +-1  3/9 /2 x2  7 RND"
        : av.focus == 0
        ? "OK/5 Pick WAV   Bksp Clear   7 RST Reset"
        : step_hints[std::clamp(audio_eng_step_, 0, 3)];
    const auto stream_err = s.audio_stream_error(slot);
    if (!audio_eng_notice_.empty()) av.notice = audio_eng_notice_;
    else if (!stream_err.empty()) av.notice = stream_err;
    else if (av.has_file && !av.file_ok) av.notice = "Press 5 WAV to relink missing file";

    v.engine.info = av.has_file ? (av.file_ok ? "AUDIO OK" : "AUDIO ERR") : "AUDIO";
    v.property = av.focus == 1 ? "START" : av.focus == 2 ? "STOP" :
                 av.focus == 3 ? "LOOP" : av.focus == 4 ? "LP ST" :
                 av.focus == 5 ? "LP EN" : av.focus == 6 ? "BPM" : "WAV";
}

void TrackViewModel::replace_audio(TrackId owner) {
    app_.prepare_audio_transition();
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, owner);
        if (owner != selected_ || slot < 0 || !s.tracks) return;
        if (s.playing() || s.track_transport.taking() || s.track_transport.pending_take() || s.sample_pending()) {
            status_ = eng_browser_.notice = "Stop playback and finish pending work";
            return;
        }
        if (!s.change_track_type_audio(slot, true)) {
            status_ = eng_browser_.notice = "Cannot switch track to Audio";
            return;
        }
        s.history.describe("Replace track with Audio");
        for (auto& held : held_)
            if (held.track == owner) held = {};
        select(s.seq.project, slot);
        s.select_encoder_track(slot);
        page_ = Screen::Eng;
        second_pane_ = false;
        audio_eng_focus_ = 0;
        audio_eng_notice_.clear();
        browser_ = Browser::None;
        eng_browser_.notice.clear();
        status_.clear();
    });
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
            status_ = eng_browser_.notice = "Stop playback and finish pending work";
            return;
        }
        const bool patch_only = previous_uri.empty() && engine == previous;
        const bool changed = patch_only ? s.change_track_patch(slot, patch, true) :
            s.change_track_type(slot, engine, true, {}, patch);
        if (!changed) {
            status_ = eng_browser_.notice = "Engine or voice budget unavailable";
            return;
        }
        s.history.describe(patch_only ? "Change AMY patch" : "Replace native engine");
        for (auto& held : held_)
            if (held.track == owner) held = {};
        select(s.seq.project, slot);
        s.select_encoder_track(slot);
        page_ = Screen::Eng;
        second_pane_ = false;
        browser_ = Browser::None;
        eng_browser_.notice.clear();
        status_.clear();
    });
}

void TrackViewModel::replace_lv2(TrackId owner, EngineId previous_engine, int previous_patch,
                                 const std::string& previous_uri, const std::string& uri,
                                 const std::string& preset_uri) {
    app_.prepare_audio_transition();
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, owner);
        if (owner != selected_ || slot < 0 || !s.tracks) return;
        const auto& track = s.seq.project.tracks[slot];
        if (track.engine != previous_engine || track.patch != previous_patch ||
            s.tracks->parts[slot].engine.plugin_uri != previous_uri) return;
        if (s.playing() || s.track_transport.taking() || s.track_transport.pending_take() || s.sample_pending()) {
            status_ = eng_browser_.notice = "Stop playback and finish pending work";
            return;
        }
        std::string error;
        const bool same_plugin_preset = previous_uri == uri && !preset_uri.empty();
        if (!s.replace_plugin(slot, uri, true, error, preset_uri)) {
            status_ = eng_browser_.notice = error.empty() ? "Could not load LV2 instrument" : error;
            return;
        }
        s.history.describe(same_plugin_preset ? "Load LV2 preset" : "Assign LV2 instrument");
        for (auto& held : held_)
            if (held.track == owner) held = {};
        select(s.seq.project, slot);
        s.select_encoder_track(slot);
        page_ = Screen::Eng;
        second_pane_ = false;
        browser_ = Browser::None;
        eng_browser_.notice.clear();
        const auto* info = instrument::lv2_plugin(uri);
        status_ = info ? info->name : uri;
    });
}

const TrackViewModel::LibraryEngine* TrackViewModel::EngBrowserState::saved_for(const std::string& engine) const {
    const auto it = std::find_if(library.begin(), library.end(), [&](const auto& item) { return item.id == engine; });
    return it == library.end() ? nullptr : &*it;
}

void TrackViewModel::recall_eng_library_patch(const LibraryEngine& engine, const LibraryEntry& entry) {
    const auto owner = eng_browser_.owner;
    std::string prior, name;
    app_.inspect_polyphonic([&](const auto& s) {
        const int slot = lab_track_find(&s.seq.project, owner);
        if (slot >= 0) {
            prior = s.patch_engine_id(slot);
            name = s.seq.project.tracks[slot].name;
        }
    });
    if (name.empty()) return;
    const auto load = [this, owner, entry, prior, id = engine.id] {
        auto preset = read_patch(entry.file.path);
        if (!preset || preset->engine != id || !(file_stamp(entry.file.path) == entry.file.stamp) ||
            (entry.detail == "[KIT]" && (!preset->pcm || std::any_of(preset->pcm->pads.begin(),
                preset->pcm->pads.end(), [](const auto& pad) { return !pad.audio; })))) {
            eng_browser_.notice = "Preset changed or invalid";
            return;
        }
        bool same_track = false;
        app_.inspect_polyphonic([&](const auto& s) {
            const int slot = lab_track_find(&s.seq.project, owner);
            same_track = slot >= 0 && selected_ == owner && s.patch_engine_id(slot) == prior;
        });
        if (!same_track) { eng_browser_.notice = "Patch target changed"; return; }
        std::string error;
        if (!apply_library_patch(owner, *preset, {}, prior != id, error)) {
            eng_browser_.notice = std::move(error);
            return;
        }
        app_.with_polyphonic([&](auto& s) {
            for (auto& held : held_) if (held.track == owner) held = {};
            const int slot = lab_track_find(&s.seq.project, owner);
            select(s.seq.project, slot);
            s.select_encoder_track(slot);
        });
        browser_ = Browser::None;
        second_pane_ = false;
        engine_notice_ = "Loaded " + preset->name;
    };
    if (prior == engine.id) load();
    else {
        ask("Replace track instrument", name + " > " + entry.name,
            "Old state and incompatible notes, automation and mappings lost", load);
        dialog_.scope_label = "Selected track";
    }
}

void TrackViewModel::open_eng_browser() {
    EngBrowserState state;
    state.owner = selected_;
    bool need_lv2 = false;
    std::string active_uri;
    app_.inspect_polyphonic([&](const auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot < 0 || !s.tracks) return;
        const auto& track = s.seq.project.tracks[slot];
        const auto& part = s.tracks->parts[slot];
        if (s.is_plugin(slot)) {
            state.source = 2;
            state.depth = 2;
            need_lv2 = true;
            active_uri = part.engine.plugin_uri;
        } else if (s.is_audio(slot)) {
            state.source = 5;
            state.category = 0;
            state.item = 0;
            state.depth = 2;
        } else if (track.engine == ENGINE_AMY) {
            state.source = 0;
            state.category = amy_bank_for_patch(track.patch);
            state.item = std::clamp(track.patch - amy_banks[state.category].first_patch,
                                    0, amy_banks[state.category].count - 1);
            state.depth = 2;
        } else if (track.kind == TRACK_DRUM) {
            state.source = 1;
            state.category = std::clamp(drum_index(track.engine), 0, int(drum_machines.size()) - 1);
            state.item = 0;
            state.depth = 1;
        } else {
            state.source = 3;
            state.category = 0;
            state.item = 0;
            state.depth = 2;
        }
    });
    if (need_lv2) {
        ensure_lv2_catalog();
        state.library = patch_engines(true);
        state.library_loaded = true;
        const auto groups = lv2_categories();
        for (int g = 0; g < int(groups.size()); ++g) {
            for (int p = 0; p < int(groups[g].plugins.size()); ++p) {
                if (groups[g].plugins[p]->uri == active_uri) {
                    state.category = g;
                    state.item = p;
                    break;
                }
            }
        }
    }
    eng_browser_ = std::move(state);
    browser_ = Browser::EngBrowser;
}

int TrackViewModel::drum_items(int category) {
    return drum_machines[category].engine == ENGINE_PCM ? int(factory_kits.size()) + 1 : 1;
}

bool TrackViewModel::eng_browser_input(app::InputCommand command) {
    if (browser_ != Browser::EngBrowser || confirming() || naming() || help_.visible) return false;
    const auto action = command.action;
    if (action != InputAction::Steer && action != InputAction::Pane &&
        action != InputAction::PageStep && action != InputAction::Unwind) return false;

    auto& b = eng_browser_;
    if (b.owner != selected_) {
        browser_ = Browser::None;
        return true;
    }
    const auto load_library = [&] {
        if (b.library_loaded) return;
        ensure_lv2_catalog();
        b.library = patch_engines(true);
        b.library_loaded = true;
    };
    if (b.source == 2 || b.source == 4) load_library();
    const auto groups = b.source == 2 ? lv2_categories() : std::vector<Lv2CategoryGroup>{};

    const auto category_count = [&]() -> int {
        if (b.source == 0) return int(amy_banks.size());
        if (b.source == 1) return int(drum_machines.size());
        if (b.source == 2) return int(groups.size());
        if (b.source == 4) return int(b.library.size());
        return 1;
    };
    const auto item_count = [&]() -> int {
        if (b.source == 0) return amy_banks[std::clamp(b.category, 0, int(amy_banks.size()) - 1)].count;
        if (b.source == 1) return drum_items(b.category);
        if (b.source == 4) return b.library.empty() ? 0 : int(b.library[b.category].user.size());
        if (b.source == 2) {
            if (groups.empty()) return 0;
            return int(groups[std::clamp(b.category, 0, int(groups.size()) - 1)].plugins.size());
        }
        return 1;
    };
    const auto focused_lv2 = [&]() -> const instrument::Lv2Plugin* {
        if (b.source != 2 || groups.empty()) return nullptr;
        const int g = std::clamp(b.category, 0, int(groups.size()) - 1);
        if (groups[g].plugins.empty()) return nullptr;
        return groups[g].plugins[std::clamp(b.item, 0, int(groups[g].plugins.size()) - 1)];
    };
    const auto preset_count = [&]() -> int {
        const auto* p = focused_lv2();
        if (!p) return 0;
        const auto* saved = b.saved_for(patch_engine(ENGINE_MIDI, 0, p->uri));
        return !p->presets.empty() || saved ? 1 + int(p->presets.size()) + (saved ? int(saved->user.size()) : 0) : 0;
    };
    const auto clamp_state = [&]() {
        b.source = std::clamp(b.source, 0, 5);
        const int cc = category_count();
        b.category = cc > 0 ? std::clamp(b.category, 0, cc - 1) : 0;
        const int ic = item_count();
        b.item = ic > 0 ? std::clamp(b.item, 0, ic - 1) : 0;
        const int pc = preset_count();
        b.preset = pc > 0 ? std::clamp(b.preset, 0, pc - 1) : 0;
        const int max_depth = pc > 0 ? 3 : (ic > 0 ? 2 : (cc > 0 ? 1 : 0));
        b.depth = std::clamp(b.depth, 0, max_depth);
    };
    clamp_state();

    if (action == InputAction::Unwind) {
        if (b.details_expanded) {
            b.details_expanded = false;
            b.detail_scroll = 0;
        } else if (b.depth == 3) {
            b.depth = 2;
        } else {
            browser_ = Browser::None;
        }
        b.notice.clear();
        return true;
    }
    if (action == InputAction::Pane) {
        b.details_expanded = !b.details_expanded;
        b.detail_scroll = 0;
        return true;
    }
    if (action == InputAction::PageStep) {
        constexpr int rows = EngBrowserView::kVisibleRows;
        if (b.details_expanded) {
            TrackView probe;
            eng_browser_view(probe);
            const int max_scroll = std::max(0, int(probe.eng_browser.detail_lines.size()) - 7);
            b.detail_scroll = command.page_target(b.detail_scroll, max_scroll, 7);
            return true;
        }
        b.notice.clear();
        if (b.depth == 0) {
            const int prev = b.source;
            b.source = command.page_target(b.source, 4, command.list_key() ? rows : 1);
            if (b.source != prev) { b.category = b.item = b.preset = 0; if (b.source == 2 || b.source == 4) load_library(); }
        } else if (b.depth == 1 && category_count() > 0) {
            const int prev = b.category;
            b.category = command.page_target(b.category, category_count() - 1, rows);
            if (b.category != prev) b.item = b.preset = 0;
        } else if (b.depth == 2 && item_count() > 0) {
            const int prev = b.item;
            b.item = command.page_target(b.item, item_count() - 1, rows);
            if (b.item != prev) b.preset = 0;
        } else if (b.depth == 3 && preset_count() > 0) {
            b.preset = command.page_target(b.preset, preset_count() - 1, rows);
        }
        return true;
    }

    const int key = command.value;
    if (key == 'f' || key == 'x') {
        const int delta = key == 'x' ? 1 : -1;
        if (b.details_expanded) {
            TrackView probe;
            eng_browser_view(probe);
            const int max_scroll = std::max(0, int(probe.eng_browser.detail_lines.size()) - 7);
            b.detail_scroll = std::clamp(b.detail_scroll + delta, 0, max_scroll);
            return true;
        }
        b.notice.clear();
        if (b.depth == 0) {
            const int prev = b.source;
            b.source = std::clamp(b.source + delta, 0, 5);
            if (b.source != prev) {
                b.category = b.item = b.preset = 0;
                if (b.source == 2 || b.source == 4) load_library();
            }
        } else if (b.depth == 1 && category_count() > 0) {
            const int prev = b.category;
            b.category = std::clamp(b.category + delta, 0, category_count() - 1);
            if (b.category != prev) b.item = b.preset = 0;
        } else if (b.depth == 2 && item_count() > 0) {
            const int prev = b.item;
            b.item = std::clamp(b.item + delta, 0, item_count() - 1);
            if (b.item != prev) b.preset = 0;
        } else if (b.depth == 3 && preset_count() > 0) {
            b.preset = std::clamp(b.preset + delta, 0, preset_count() - 1);
        }
        return true;
    }
    if (key == 'z' || key == '\b') {
        b.notice.clear();
        if (b.details_expanded) {
            b.details_expanded = false;
            b.detail_scroll = 0;
        } else if (b.depth > 0) {
            --b.depth;
        }
        return true;
    }
    if (key == 'c') {
        b.notice.clear();
        if (b.details_expanded) return true;
        if (b.depth == 0) {
            if (b.source == 2) ensure_lv2_catalog();
            const auto refreshed = b.source == 2 ? lv2_categories() : groups;
            if ((b.source != 2 || !refreshed.empty()) && (b.source != 4 || !b.library.empty())) { b.depth = 1; b.category = 0; b.item = 0; b.preset = 0; }
        } else if (b.depth == 1) {
            if (item_count() > 0) { b.depth = 2; b.preset = 0; }
        } else if (b.depth == 2) {
            if (preset_count() > 0) { b.depth = 3; b.preset = 0; }
        }
        return true;
    }
    if (key != '\n') return true;

    // Enter: step into non-leaf folder in column view, or select leaf / from Details Panel.
    if (!b.details_expanded) {
        if (b.depth == 0) {
            if (b.source == 2) ensure_lv2_catalog();
            const auto refreshed = b.source == 2 ? lv2_categories() : groups;
            if ((b.source != 2 || !refreshed.empty()) && (b.source != 4 || !b.library.empty())) { b.depth = 1; b.category = 0; b.item = 0; b.preset = 0; }
            return true;
        }
        if (b.depth == 1 && (b.source == 0 || b.source == 2 || b.source == 4 ||
                (b.source == 1 && item_count() > 1))) {
            if (item_count() > 0) { b.depth = 2; b.preset = 0; }
            return true;
        }
    }

    // Resolve saved patches through the same library and transactional recall as Patch Manager.
    if (b.source == 4) {
        if (b.library.empty()) { b.notice = "No saved patches"; return true; }
        const auto& engine = b.library[b.category];
        recall_eng_library_patch(engine, engine.user[b.item]);
        return true;
    }
    if (const auto* plugin = focused_lv2(); b.depth == 3 && plugin && b.preset > int(plugin->presets.size())) {
        if (const auto* engine = b.saved_for(patch_engine(ENGINE_MIDI, 0, plugin->uri)))
            recall_eng_library_patch(*engine, engine->user[b.preset - 1 - plugin->presets.size()]);
        return true;
    }
    EngTarget target;
    if (b.source == 0) {
        const auto& bank = amy_banks[b.category];
        const int patch = bank.first_patch + std::clamp(b.item, 0, bank.count - 1);
        target.kind = EngTarget::Kind::Amy;
        target.engine = ENGINE_AMY;
        target.patch = patch;
        target.display_name = amy_patch_row_label(patch);
    } else if (b.source == 1) {
        const auto& m = drum_machines[b.category];
        if (m.engine == ENGINE_PCM && b.item < int(factory_kits.size())) {
            auto entry = pcm_preset_entry(b.item);
            if (!entry) b.notice = "Factory kit unavailable";
            else recall_eng_library_patch({"pcm", "Sample Drums", "DRM", ENGINE_PCM, {}}, *entry);
            return true;
        }
        target.kind = EngTarget::Kind::Drum;
        target.engine = m.engine;
        target.patch = 0;
        target.display_name = m.label;
    } else if (b.source == 2) {
        const auto* p = focused_lv2();
        if (!p) { b.notice = "No installed LV2 instruments"; return true; }
        target.kind = EngTarget::Kind::Lv2;
        target.engine = ENGINE_MIDI;
        target.plugin = p;
        target.available = p->unavailable.empty();
        target.unavailable_reason = p->unavailable;
        target.display_name = p->name;
        if (b.depth == 3 && b.preset > 0 && b.preset <= int(p->presets.size())) {
            const auto& ps = p->presets[b.preset - 1];
            target.preset_uri = ps.uri;
            target.preset_label = ps.label;
            target.preset_bank = ps.bank;
            target.display_name += " / " + ps.label;
        }
    } else if (b.source == 5) {
        target.kind = EngTarget::Kind::Audio;
        target.engine = ENGINE_MIDI;
        target.patch = 0;
        target.display_name = "Audio (Streamed WAV)";
    } else {
        target.kind = EngTarget::Kind::Midi;
        target.engine = ENGINE_MIDI;
        target.patch = 0;
        target.display_name = "External MIDI";
    }
    if (!target.available) {
        b.notice = target.unavailable_reason;
        status_ = b.notice;
        return true;
    }

    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, b.owner);
        if (slot < 0 || !s.tracks || selected_ != b.owner) { browser_ = Browser::None; return; }
        const auto& track = s.seq.project.tracks[slot];
        const auto& part = s.tracks->parts[slot];
        const auto impact = evaluate_impact(s, slot, target);
        if (impact.is_current) {
            browser_ = Browser::None;
            b.notice.clear();
            return;
        }
        const std::string prev_uri = part.engine.plugin_uri;
        const EngineId prev_engine = track.engine;
        const int prev_patch = track.patch;
        const TrackId owner = track.id;
        if (target.kind == EngTarget::Kind::Lv2) {
            const std::string uri = target.plugin->uri;
            const std::string p_uri = target.preset_uri;
            ask(impact.title, std::string(track.name) + " > " + target.display_name, impact.loss,
                [this, owner, prev_engine, prev_patch, prev_uri, uri, p_uri] {
                    replace_lv2(owner, prev_engine, prev_patch, prev_uri, uri, p_uri);
                });
        } else if (target.kind == EngTarget::Kind::Audio) {
            ask(impact.title, std::string(track.name) + " > " + target.display_name, impact.loss,
                [this, owner] { replace_audio(owner); });
        } else {
            const EngineId next_engine = target.engine;
            const int next_patch = target.patch;
            ask(impact.title, std::string(track.name) + " > " + target.display_name, impact.loss,
                [this, owner, prev_engine, prev_patch, prev_uri, next_engine, next_patch] {
                    replace_native(owner, prev_engine, prev_patch, prev_uri, next_engine, next_patch);
                });
        }
        dialog_.scope_label = impact.scope;
    });
    return true;
}

void TrackViewModel::eng_browser_view(TrackView& v) const {
    const auto& b = eng_browser_;
    const auto groups = b.source == 2 ? lv2_categories() : std::vector<Lv2CategoryGroup>{};
    auto& out = v.eng_browser;
    out = {};
    out.visible = true;
    out.details_expanded = b.details_expanded;

    app_.inspect_polyphonic([&](const auto& s) {
        const auto& settings = s.seq.project;
        const int slot = lab_track_find(&settings, b.owner);
        if (slot < 0 || !s.tracks) return;
        const auto& track = settings.tracks[slot];
        const auto& part = s.tracks->parts[slot];
        const bool cur_plugin = s.is_plugin(slot);
        const int position = lab_track_position(&settings, slot) + 1;
        v.track_label = std::string(position < 10 ? "T-0" : "T-") + std::to_string(position) + " " + track.name;
        v.playing = s.playing();
        v.song = s.tracks->song;
        v.dirty = s.history.dirty() || s.sample_pending();
        v.taking = s.track_transport.taking() || s.track_transport.pending_take();
        v.count_beats = s.track_transport.count_beats();
        v.bpm = settings.bpm;
        v.type = part.engine.type;
        v.mode = v.type == TrackType::Drums ? SeqViewMode::Drum :
            part.voice == VoiceMode::Mono ? SeqViewMode::Mono : SeqViewMode::Poly;
        v.title = "ENGINE BROWSER";

        const int src = std::clamp(b.source, 0, 5);
        const int cat_count = src == 0 ? int(amy_banks.size()) :
            src == 1 ? int(drum_machines.size()) :
            src == 2 ? int(groups.size()) : src == 4 ? int(b.library.size()) : 1;
        const int cat = cat_count > 0 ? std::clamp(b.category, 0, cat_count - 1) : 0;
        const int itm_count = src == 0 ? amy_banks[cat].count :
            src == 1 ? drum_items(cat) :
            src == 2 ? (groups.empty() ? 0 : int(groups[cat].plugins.size())) :
            src == 4 ? (b.library.empty() ? 0 : int(b.library[cat].user.size())) : 1;
        const int itm = itm_count > 0 ? std::clamp(b.item, 0, itm_count - 1) : 0;
        const instrument::Lv2Plugin* lv2_ptr = (src == 2 && !groups.empty() && !groups[cat].plugins.empty())
            ? groups[cat].plugins[itm] : nullptr;
        const auto* saved = lv2_ptr ? b.saved_for(patch_engine(ENGINE_MIDI, 0, lv2_ptr->uri)) : nullptr;
        const int pset_count = lv2_ptr && (!lv2_ptr->presets.empty() || saved) ?
            int(lv2_ptr->presets.size()) + 1 + (saved ? int(saved->user.size()) : 0) : 0;
        const int pset = pset_count > 0 ? std::clamp(b.preset, 0, pset_count - 1) : 0;
        const int max_depth = pset_count > 0 ? 3 : (itm_count > 0 ? 2 : (cat_count > 0 ? 1 : 0));
        const int depth = std::clamp(b.depth, 0, max_depth);

        constexpr const char* source_names[6] = {"AMY", "Drums", "LV2", "Ext MIDI", "User", "Audio"};
        const int window_start = depth == 3 ? 1 : 0;

        std::vector<EngBrowserView::Row> level0, level1, level2, level3;
        for (int i = 0; i < 6; ++i) {
            const bool cur = (i == 0 && !cur_plugin && !s.is_audio(slot) && track.engine == ENGINE_AMY) ||
                (i == 1 && !cur_plugin && track.kind == TRACK_DRUM) ||
                (i == 2 && cur_plugin) ||
                (i == 3 && !cur_plugin && !s.is_audio(slot) && track.engine == ENGINE_MIDI) ||
                (i == 5 && s.is_audio(slot));
            level0.push_back({source_names[i], cur ? "*" : ">", false, cur, true, true});
        }
        if (src == 0) {
            const int cur_bank = !cur_plugin && track.engine == ENGINE_AMY ? amy_bank_for_patch(track.patch) : -1;
            for (int i = 0; i < int(amy_banks.size()); ++i)
                level1.push_back({amy_banks[i].short_label, i == cur_bank ? "*" : ">", false, i == cur_bank, true, true});
            const auto& bank = amy_banks[cat];
            for (int i = 0; i < bank.count; ++i) {
                const int pid = bank.first_patch + i;
                const bool cur = !cur_plugin && track.engine == ENGINE_AMY && track.patch == pid;
                level2.push_back({amy_patch_row_label(pid), cur ? "*" : "", false, cur, true, false});
            }
        } else if (src == 1) {
            for (int i = 0; i < int(drum_machines.size()); ++i) {
                const bool cur = !cur_plugin && track.engine == drum_machines[i].engine;
                level1.push_back({drum_machines[i].label, cur ? "*" : ">", false, cur, true, true});
            }
            const bool cur = !cur_plugin && track.engine == drum_machines[cat].engine;
            if (drum_machines[cat].engine == ENGINE_PCM) {
                for (auto* name : factory_kits) level2.push_back({name, "[KIT]", false, false, true, false});
                level2.push_back({"Empty kit", "", false, false, true, false});
            } else level2.push_back({"Factory Kit", cur ? "*" : "", false, cur, true, false});
        } else if (src == 2) {
            for (int g = 0; g < int(groups.size()); ++g) {
                bool has_cur = false;
                for (const auto* p : groups[g].plugins)
                    if (cur_plugin && part.engine.plugin_uri == p->uri) has_cur = true;
                level1.push_back({groups[g].name, has_cur ? "*" : ">", false, has_cur, true, true});
            }
            if (!groups.empty()) {
                for (const auto* p : groups[cat].plugins) {
                    const bool cur = cur_plugin && part.engine.plugin_uri == p->uri;
                    const bool avail = p->unavailable.empty();
                    const bool has_ps = !p->presets.empty() || b.saved_for(patch_engine(ENGINE_MIDI, 0, p->uri));
                    std::string badge = !avail ? "!" : has_ps ? ">" : cur ? "*" : "";
                    level2.push_back({p->name, badge, false, cur, avail, has_ps});
                }
            }
            if (pset_count) {
                level3.push_back({"Default (Init)", "", false, false, true, false});
                for (const auto& ps : lv2_ptr->presets)
                    level3.push_back({ps.label, ps.bank.empty() ? "" : ps.bank.substr(0, 5), false, false, true, false});
                if (saved) for (const auto& entry : saved->user)
                    level3.push_back({entry.name, "[USR]", false, false, lv2_ptr->unavailable.empty(), false});
            }
        } else if (src == 4) {
            for (const auto& engine : b.library)
                level1.push_back({engine.name, ">", false, false, true, true});
            if (!b.library.empty()) for (const auto& entry : b.library[cat].user)
                level2.push_back({entry.name, "[USR]", false, false, true, false});
        } else if (src == 5) {
            const bool cur = s.is_audio(slot);
            level1.push_back({"Streamed WAV", cur ? "*" : ">", false, cur, true, true});
            level2.push_back({"Audio Track", cur ? "*" : "", false, cur, true, false});
        } else {
            const bool cur = !cur_plugin && !s.is_audio(slot) && track.engine == ENGINE_MIDI;
            level1.push_back({"MIDI Output", cur ? "*" : ">", false, cur, true, true});
            level2.push_back({"External MIDI", cur ? "*" : "", false, cur, true, false});
        }

        if (window_start == 0) {
            out.columns[0].set_rows(level0, src, "SRC", depth == 0);
            out.columns[1].set_rows(level1, cat,
                        src == 0 ? "BANK" : src == 1 ? "KIT" : src == 2 ? "CAT" : src == 4 ? "ENG" : "TYPE",
                        depth == 1);
            out.columns[2].set_rows(level2, itm,
                        src == 0 ? "PATCH" : src == 2 ? "INSTRUMENT" : "PRESET",
                        depth == 2);
        } else {
            out.columns[0].set_rows(level1, cat, "CAT", depth == 1);
            out.columns[1].set_rows(level2, itm, "INST", depth == 2);
            out.columns[2].set_rows(level3, pset, "PRESET", depth == 3);
        }

        out.breadcrumb = std::string("ENG > ") + source_names[src];
        if (!level1.empty()) out.breadcrumb += " > " + level1[cat].label;
        if (depth == 3 && lv2_ptr) out.breadcrumb += " > " + lv2_ptr->name;

        EngTarget target;
        if (src == 0) {
            const int pid = amy_banks[cat].first_patch + itm;
            target.kind = EngTarget::Kind::Amy;
            target.engine = ENGINE_AMY;
            target.patch = pid;
            target.display_name = amy_patch_row_label(pid);
            const int cost = amy_patch_oscs(pid);
            const int voices = (!cur_plugin && track.engine == ENGINE_AMY) ? track.voices :
                (part.voice == VoiceMode::Poly && lab_resources_fit(&settings, slot, pid, LAB_DEFAULT_AMY_VOICES) ? LAB_DEFAULT_AMY_VOICES : 1);
            const bool fits = lab_resources_fit(&settings, slot, pid, voices);
            const auto fam = amy_patch_family(pid);
            const char* fam_name = fam == AMY_FAMILY_DX7 ? "DX-7 FM" :
                fam == AMY_FAMILY_PIANO ? "DPWE Piano" :
                fam == AMY_FAMILY_AMYBOARD ? "AMYBoard" : "Juno-106";
            out.detail_title = target.display_name;
            out.detail_family = "AMY";
            out.detail_status = fits ? "READY" : "BUDGET";
            out.detail_available = fits;
            out.summary_line1 = std::string(fam_name) + " | " + std::to_string(cost) + " osc/v | " +
                std::to_string(lab_oscillators(&settings)) + "/" + std::to_string(LAB_OSCS) + "O " +
                std::to_string(lab_voices(&settings)) + "/" + std::to_string(LAB_MAX_VOICES) + "V";
            out.detail_lines.push_back(std::string("Family: ") + amy_banks[cat].label + " (" + fam_name + ")");
            out.detail_lines.push_back("Cost:   " + std::to_string(cost) + " osc/voice | " +
                std::to_string(voices) + "v = " + std::to_string(cost * voices) + " oscs");
            out.detail_lines.push_back("Budget: " + std::to_string(lab_voices(&settings)) + "/" +
                std::to_string(LAB_MAX_VOICES) + "V  " + std::to_string(lab_oscillators(&settings)) + "/" +
                std::to_string(LAB_OSCS) + "O  " + (fits ? "[FITS]" : "[EXCEEDS]"));
            unsigned pcnt = 0;
            const auto* panels = amy_panels(pid, &pcnt);
            std::string pnames;
            for (unsigned pi = 0; pi < pcnt; ++pi) {
                if (pi) pnames += ", ";
                pnames += panels[pi].name;
            }
            wrap_detail_lines(out.detail_lines, "Panels: ", pnames);
        } else if (src == 1) {
            const auto& m = drum_machines[cat];
            target.kind = EngTarget::Kind::Drum;
            target.engine = m.engine;
            target.display_name = m.label;
            out.detail_title = m.label;
            out.detail_family = "DRM";
            out.detail_status = "READY";
            out.summary_line1 = std::string(m.label) + " | " + m.detail;
            out.detail_lines.push_back(std::string("Engine: ") + m.detail);
            if (m.engine == ENGINE_PCM) {
                const auto* name = unsigned(b.item) < factory_kits.size() ? factory_kits[b.item] : "Empty kit";
                out.detail_lines.push_back(std::string("Kit: ") + name);
                out.detail_lines.push_back("16 pads | stereo | 5 pages each");
            } else out.detail_lines.push_back("Preset: Factory Kit (no extra ROM banks)");
        } else if (src == 2) {
            if (!lv2_ptr) {
                out.detail_title = "No LV2 instruments";
                out.detail_family = "LV2";
                out.detail_status = "EMPTY";
                out.detail_available = false;
                out.summary_line1 = "No installed LV2 instruments found";
                out.detail_lines.push_back("Install LV2 instrument bundles in ~/.lv2 or /usr/lib/lv2.");
            } else {
                target.kind = EngTarget::Kind::Lv2;
                target.engine = ENGINE_MIDI;
                target.plugin = lv2_ptr;
                target.available = lv2_ptr->unavailable.empty();
                target.unavailable_reason = lv2_ptr->unavailable;
                target.display_name = lv2_ptr->name;
                const bool user_preset = depth == 3 && saved && pset > int(lv2_ptr->presets.size());
                if (user_preset) {
                    target.preset_label = saved->user[pset - 1 - lv2_ptr->presets.size()].name;
                    target.preset_uri = saved->user[pset - 1 - lv2_ptr->presets.size()].file.path.string();
                } else if (depth == 3 && pset > 0 && pset <= int(lv2_ptr->presets.size())) {
                    const auto& ps = lv2_ptr->presets[pset - 1];
                    target.preset_uri = ps.uri;
                    target.preset_label = ps.label;
                    target.preset_bank = ps.bank;
                }
                const bool smp = !lv2_ptr->file_property.empty();
                const auto health = instrument::lv2_probe_health(lv2_ptr->uri);
                const char* health_str = !target.available ? "Unavailable" :
                    health == instrument::Lv2ProbeHealth::Verified ? "Verified (probe OK)" :
                    health == instrument::Lv2ProbeHealth::Failed ? "Probe failed" : "Unchecked (probed on load)";
                out.detail_title = target.preset_label.empty() ? lv2_ptr->name :
                    (lv2_ptr->name + " / " + target.preset_label);
                out.detail_family = "LV2";
                out.detail_status = !target.available ? "UNAVAIL" : smp ? "SMP" :
                    health == instrument::Lv2ProbeHealth::Verified ? "OK" : "READY";
                out.detail_available = target.available;
                out.summary_line1 = (lv2_ptr->classification.empty() ? std::string("Instrument") : lv2_ptr->classification) +
                    " | " + std::to_string(lv2_ptr->parameters.size()) + "p | " +
                    std::to_string(lv2_ptr->audio_outputs) + "out" +
                    (lv2_ptr->presets.empty() ? "" : " | " + std::to_string(lv2_ptr->presets.size()) + " pset") +
                    (smp ? " | SMP" : "");
                out.detail_lines.push_back("Cat:    " +
                    (lv2_ptr->classification.empty() ? std::string("Instrument") : lv2_ptr->classification) +
                    (lv2_ptr->author.empty() ? "" : " | By " + lv2_ptr->author));
                out.detail_lines.push_back("Preset: " +
                    (target.preset_label.empty() ? std::string("Default (Init)") : target.preset_label) +
                    " (" + std::to_string(lv2_ptr->presets.size()) + " ROM)");
                if (!target.preset_bank.empty())
                    out.detail_lines.push_back("Bank:   " + target.preset_bank);
                out.detail_lines.push_back("Ports:  MIDI In | " + std::to_string(lv2_ptr->audio_outputs) +
                    " Audio Out | " + std::to_string(lv2_ptr->parameters.size()) + " Ctrl" +
                    (lv2_ptr->state ? " | State" : "") + (lv2_ptr->worker ? " | Worker" : ""));
                out.detail_lines.push_back(std::string("Sample: ") +
                    (smp ? "Sample-capable (WAV loader, 8 MiB max)" : "No sample file input"));
                wrap_detail_lines(out.detail_lines, "Health: ",
                    target.available ? std::string(health_str) : ("Unavailable: " + lv2_ptr->unavailable));
                wrap_detail_lines(out.detail_lines, "URI:    ", lv2_ptr->uri);
                if (!lv2_ptr->description.empty())
                    wrap_detail_lines(out.detail_lines, "Desc:   ", lv2_ptr->description);
            }
        } else if (src == 4) {
            out.detail_title = "User patches";
            out.detail_family = "USR";
            if (!b.library.empty()) {
                const auto& engine = b.library[cat];
                out.detail_title = engine.user[itm].name;
                out.detail_family = engine.family;
                out.summary_line1 = engine.name + " | " + engine.user[itm].name;
                const bool same = s.patch_engine_id(slot) == engine.id;
                out.detail_lines.push_back("Engine: " + engine.name);
                out.detail_lines.push_back(same ? "Impact: Recall instrument sound" : "Impact: Replace track instrument");
            } else {
                out.summary_line1 = "No saved patches";
                out.detail_lines.push_back("Save a sound with Ctrl+P and 4 SAVE.");
            }
        } else if (src == 5) {
            target.kind = EngTarget::Kind::Audio;
            target.engine = ENGINE_MIDI;
            target.display_name = "Audio (Streamed WAV)";
            out.detail_title = "Audio (Streamed WAV)";
            out.detail_family = "AUD";
            out.detail_status = "WAV";
            out.summary_line1 = "Per-pattern mono/stereo WAV streaming + Track FX";
            out.detail_lines.push_back("Format: PCM 8/16/24/32-bit & 32-bit float WAV");
            out.detail_lines.push_back("Bounds: Per-pattern Start/Stop, Loop range & toggle");
            out.detail_lines.push_back("Signal: Routed through Track FX, Mixer & Master WAV");
        } else {
            target.kind = EngTarget::Kind::Midi;
            target.engine = ENGINE_MIDI;
            target.display_name = "External MIDI";
            out.detail_title = "External MIDI";
            out.detail_family = "MID";
            out.detail_status = "MIDI";
            out.summary_line1 = "External MIDI | Send Ch, Out Port, PC & 4 CCs";
            out.detail_lines.push_back("Route:  External MIDI output track (no internal audio)");
            out.detail_lines.push_back("FX:     Audio insert FX apply only to audio tracks");
        }

        const auto impact = evaluate_impact(s, slot, target);
        if (impact.is_current) out.detail_status = "CURRENT";
        if (target.kind != EngTarget::Kind::None) {
            wrap_detail_lines(out.detail_lines, "Impact: ",
                              target.available ? impact.loss : ("Unavailable: " + target.unavailable_reason));
        }
        out.summary_line2 = !b.notice.empty() ? b.notice :
            !target.available ? ("Unavailable: " + target.unavailable_reason) : impact.loss;

        constexpr int kDetailVisible = 7;
        const int max_scroll = std::max(0, int(out.detail_lines.size()) - kDetailVisible);
        out.detail_scroll = std::clamp(b.detail_scroll, 0, max_scroll);
        if (b.details_expanded) {
            v.page_back = out.detail_scroll > 0;
            v.page_forward = out.detail_scroll < max_scroll;
        } else {
            const auto& active_col = out.columns[depth - window_start];
            v.page_back = active_col.first > 0;
            v.page_forward = active_col.first + active_col.count < active_col.total;
        }
    });
}

void TrackViewModel::native_picker_action(app::InputCommand command) {
    const int key = command.value;
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, native_picker_track_);
        if (slot < 0 || (!native_engine(s, slot) && !s.is_plugin(slot)) || selected_ != native_picker_track_) { browser_ = Browser::None; return; }
        const auto& track = s.seq.project.tracks[slot];
        auto& part = s.tracks->parts[slot];
        const bool plugin = s.is_plugin(slot);
        const int count = plugin ? 3 : voice_choices;
        if (command.action == InputAction::PageStep) {
            native_choice_ = command.page_target(native_choice_, count - 1, 4);
            return;
        }
        if (key == 'f' || key == 'x') {
            native_choice_ = std::clamp(native_choice_ + (key == 'x' ? 1 : -1), 0, count - 1);
            return;
        }
        if (key != '\n') return;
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
}

void TrackViewModel::native_picker_view(TrackView& v) {
    app_.inspect_polyphonic([&](const auto& s) {
        const int slot = lab_track_find(&s.seq.project, native_picker_track_);
        if (slot < 0 || (!native_engine(s, slot) && !s.is_plugin(slot))) return;
        const auto& track = s.seq.project.tracks[slot];
        const auto& part = s.tracks->parts[slot];
        const int count = s.is_plugin(slot) ? 3 : voice_choices;
        v.track_label = track.name;
        v.type = part.engine.type;
        v.rows[0] = "VOICE & CAPTURE";
        v.list_total = count;
        const int first = std::clamp(native_choice_ - 1, 0, std::max(0, count - 4));
        v.list_first = first;
        for (int row = 0; row < 4 && first + row < count; ++row) {
            const int i = first + row;
            std::string label;
            if (i < 2) {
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
    const int first = panels ? 0 : first_card(d, page);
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
        const bool sample_drums = d.engine == ENGINE_PCM;
        popup.title = sample_drums ? "Sample Drums / Pages" : "ENG CATEGORY";
        popup.total = sample_drums ? 1 + PCM_PADS * pad_page_count : categories;
        popup.focus = std::clamp(*native_category_, 0, popup.total - 1);
        popup.first = std::clamp(popup.focus - 3, 0, std::max(0, popup.total - int(popup.names.size())));
        for (int i = 0; i < int(popup.names.size()) && popup.first + i < popup.total; ++i) {
            const int row = popup.first + i;
            if (!sample_drums) popup.names[i] = panels ? panels[row].name : scope_name(d, row - 1);
            else if (!row) popup.names[i] = "KIT     Output level and pan";
            else {
                const int lane = (row - 1) / pad_page_count;
                const auto& entry = pad_pages[(row - 1) % pad_page_count];
                const auto label = s.drum_label(slot, lane);
                std::string prefix = (lane < 9 ? "0" : "") + std::to_string(lane + 1);
                if (label != prefix) prefix += " " + label.substr(0, 7);
                popup.names[i] = prefix + "  " + entry.title + "  " + entry.purpose;
            }
        }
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
        const auto fam = amy_patch_family(track.patch);
        view.patch = (fam == AMY_FAMILY_JUNO ? std::string("Juno ") : "") + (patch ? patch->name : d.name);
        view.scope = panels[category].name;
        if (const auto* name = panels[category].page_name[page])
            view.scope += std::string(" ") + (std::string_view(name) == "Segments" ? "Seg" : name);
        if (category > 0) view.previous_scope = "< " + amy_neighbor(panels[category - 1]);
        if (category + 1 < categories) view.next_scope = amy_neighbor(panels[category + 1]) + " >";
        view.info = std::to_string(lab_voices(&s.seq.project)) + "/" + std::to_string(LAB_MAX_VOICES) +
            "V " + std::to_string(lab_oscillators(&s.seq.project)) + "O";
        if (fam == AMY_FAMILY_DX7 && category == 0) {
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
    if (d.engine == ENGINE_PCM) {
        using namespace instrument;
        const auto& kit = s.tracks->parts[slot].pcm;
        if (!kit) return;
        const auto label = [&](int lane) {
            const auto& pad = kit->pads[lane];
            std::string row = (lane < 9 ? "0" : "") + std::to_string(lane + 1);
            if (!pad.path.empty() || !pad.name.empty()) row += " " + s.drum_label(slot, lane);
            if (pad.path.empty()) row += " EMPTY";
            else if (!pad.audio) row += " MISSING";
            return row;
        };
        if (voice < 0) {
            const int ready = std::count_if(kit->pads.begin(), kit->pads.end(), [](auto& p) { return bool(p.audio); });
            view.summary = std::to_string(ready) + " / 16 pads loaded";
            return;
        }
        const auto& pad = kit->pads[voice];
        const int offset = voice * PCM_STRIDE;
        const auto text = [&](int field) { return int(s.control_value(slot, offset + field)); };
        const double pitch = text(Coarse) - 24 + (text(Fine) - 100) / 100.;
        const double speed = std::exp2(pitch / 12.);
        const double length = pad.rate ? double(pad.end - pad.start) / pad.rate : 0;
        const auto ms = [](double sec) { return std::to_string(std::lround(sec * 1000)) + " ms"; };
        const bool preparing = pad_job_ && pad_job_->owner == selected_ && pad_job_->lane == voice;
        const std::string state = preparing ? "Preparing..." : pad.audio ? "Ready" : pad.path.empty() ? "EMPTY" : "MISSING";
        view.scope = label(voice);
        view.previous_scope = "< " + std::string(voice ? std::to_string(voice) : "KIT");
        if (voice + 1 < PCM_PADS) view.next_scope = std::to_string(voice+2) + " >";
        view.info = pad_pages[page].title;
        const auto card = [&](int cell, const std::string& value) {
            auto& c = view.cards[cell];
            c.asset = true;
            c.value = value;
        };
        if (page == 0) {
            card(0, pad.audio ? std::filesystem::path(pad.path).filename().string() : state);
            card(2, pad.rate ? format_wav_time(pad.start, pad.rate) : "-");
            card(4, pad.rate ? format_wav_time(pad.end, pad.rate) : "-");
        }
        if (page == 0 || page == 2) view.cards[page ? 1 : 7].active = !pad.gated;
        if (page == 3) {
            card(0, pad.gated ? "GATED" : "ONE-SHOT");
            card(1, pad.stretch ? "STRETCH" : "REPITCH");
            card(2, std::to_string(pad.duration) + "%");
            // TIME readouts occupy the right column outside keyboard focus.
            view.cards[4] = view.cards[2];
            view.cards[2] = view.cards[1];
            view.focus = time_cells[std::clamp(focus.card, 0, int(time_cells.size()) - 1)];
            const auto readout = [&](int row, const char* title, std::string value) {
                auto& c = view.cards[2*row+1];
                c = {};
                c.asset = true;
                c.name = title;
                c.value = std::move(value);
            };
            readout(0, "Source", ms(length));
            readout(1, "Result", ms(length * pad.duration / (100 * speed)));
            readout(2, "Pitch", std::to_string(int(std::round(100 * (pitch - (pad.stretch ? 0 : 12*std::log2(pad.duration/100.)))))) + " ct");
            auto& name = view.cards[6];
            name = {};
            name.asset = true;
            name.name = "Name - Enter edits";
            name.value = pad.name.empty() ? "Auto: " + s.drum_label(slot, voice) : pad.name;
            readout(3, "Choke group", pad.choke ? std::to_string(pad.choke) : "Off");
            if (view.notice.empty()) view.notice = state;
        }
        if (!pad.audio && !pad.path.empty() && page == 0 && view.focus == 0) {
            view.cards[0].name = "MISSING - Enter relinks";
            view.cards[0].value = std::filesystem::path(pad.path).filename().string();
        }
        if (preparing) view.notice = "Preparing - Esc cancels";
        else if (!pad.audio && !pad.path.empty()) view.notice = "MISSING " + pad.path;
        return;
    }
    if (!view.scope_focus && view.focus >= 0) {
        const auto index = view.cards[view.focus].index;
        if (s.learning_cc(slot, index))
            view.notice = s.learn_all_channels() ? "LRN CC ALL" : "LRN CC CH" + std::to_string(track.channel);
        else if (view.notice.empty()) {
            if (s.writing()) view.notice = "WRT";
            else if (s.control_overridden(slot, index)) view.notice = "OVR";
            else if (s.control_cc(slot, index)) {
                CcRoute route{};
                if (s.control_route(slot, index, route) && route.channel && route.channel != track.channel)
                    view.notice = "CH" + std::to_string(route.channel) + " CC" + std::to_string(route.cc);
                else view.notice = "CC " + std::to_string(s.control_cc(slot, index) - 1);
            }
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
                                      bool& open_browser, bool& open_learn) {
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
        if (command.action == InputAction::PageStep) {
            *plugin_category_ = command.page_target(*plugin_category_, int(cards.groups.size()) - 1, ControlChooserView::rows);
            return true;
        }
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
    } else if (softkey(6) && second_pane_) {
        open_learn = true;
        return true;
    } else if (softkey(4)) {
        if (pending || s.track_transport.taking() || s.track_transport.pending_take()) {
            engine_notice_ = pending ? "SAMPLE PENDING" : "STOP TO REPLACE";
            return true;
        }
        open_browser = true;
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
    } else if (command.list_key()) {
        const int stride = command.edge() ? 1 : 2;
        const int column = page.cell % 2;
        const int start = key < 0 ? (command.edge() ? 0 : column) : (command.edge() ? 7 : 6 + column);
        for (int i = start; i >= 0 && i < 8; i -= key * stride) {
            if (page.indices[i] < 0) continue;
            page.cell = i;
            plugin_cell_ = i;
            plugin_symbol_ = part.plugin_controls[page.indices[i]].symbol;
            second_pane_ = false;
            break;
        }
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
                view.notice = s.learn_all_channels() ? "LRN CC ALL" :
                    "LRN CC CH" + std::to_string(s.seq.project.tracks[slot].channel);
            else if (!view.scope_focus && i == view.focus && view.notice.empty()) {
                if (s.writing()) view.notice = "WRT";
                else if (s.control_overridden(slot, index)) view.notice = "OVR";
                else if (s.control_cc(slot, index)) {
                    CcRoute route{};
                    const int track_ch = s.seq.project.tracks[slot].channel;
                    if (s.control_route(slot, index, route) && route.channel && route.channel != track_ch)
                        view.notice = "CH" + std::to_string(route.channel) + " CC" + std::to_string(route.cc);
                    else view.notice = "CC " + std::to_string(s.control_cc(slot, index) - 1);
                }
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
                append(index, voice < 0 ? scope_name(d, voice) : s.drum_label(slot, voice));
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
        if (index < 0) return;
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
