// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"

#include <algorithm>

namespace viewmodel {
using namespace instrument;
using namespace model;
using app::InputAction;

namespace {
constexpr std::string_view internal_signals[]{"SAT", "CHR", "DLY", "RVB", "FLT", "CMP", "BIT"};
constexpr int internal_count = int(InternalFxId::BitcrushEq);
static_assert(std::size(internal_signals) == internal_count);

std::string effect_name(const FxSlotConfig& config) {
    if (const auto* effect = internal_fx(config.internal_id)) return effect->name;
    if (config.kind == FxKind::Lv2Effect) {
        const auto* plugin = lv2_plugin(config.lv2_uri);
        return plugin ? plugin->name : config.lv2_uri;
    }
    return "Empty";
}

std::string slot_name(int slot) { return "Slot " + std::to_string(slot + 1); }

int parameter_count(const PolyphonicSession& s, int track, int slot) {
    return s.fx_slot_available(track, slot) ? int(s.tracks->parts[track].fx_slots[slot].params.size()) : 0;
}

struct FxLoss {
    int points = 0, macros = 0, cc = 0;
    bool operator==(const FxLoss& rhs) const { return points == rhs.points && macros == rhs.macros && cc == rhs.cc; }
    std::string text() const {
        return std::to_string(points) + (points == 1 ? " automation point, " : " automation points, ") +
            std::to_string(macros) + (macros == 1 ? " macro unmapped" : " macros unmapped") +
            (cc ? ", " + std::to_string(cc) + " MIDI CC" : "");
    }
};

FxLoss slot_loss(const TrackPart& part, int slot) {
    const int first = track_fx_parameter(slot, 0);
    const int end = first + kFxMaxParams;
    FxLoss loss;
    for (const auto& pattern : part.patterns)
        loss.points += std::count_if(pattern.points.begin(), pattern.points.end(), [&](const auto& point) {
            return first <= point.parameter && point.parameter < end;
        });
    loss.macros = std::count_if(part.macros.begin(), part.macros.end(), [&](const auto& macro) {
        return macro.source == MacroBinding::Source::FxSlot && macro.slot == slot;
    });
    loss.cc = std::count_if(part.cc_routes.begin(), part.cc_routes.end(), [&](const auto& route) {
        return first <= route.address && route.address < end;
    });
    return loss;
}
}

int TrackViewModel::fx_track(const PolyphonicSession& s, const FxTarget& target) const {
    if (target.owner != selected_ || !s.tracks) return -1;
    const int track = lab_track_find(&s.seq.project, target.owner);
    if (track < 0) return -1;
    const auto& part = s.tracks->parts[track];
    const auto& config = part.fx_slots[target.slot];
    return part.engine.type != TrackType::Midi && target.kind == config.kind &&
        target.internal_id == config.internal_id && target.uri == config.lv2_uri ? track : -1;
}

void TrackViewModel::with_fx_capture(const FxTarget& target, int first, int end,
    const std::function<void(PolyphonicSession&, int, PolyphonicSession::FxCapture&)>& apply) {
    std::optional<PolyphonicSession::FxCapture> capture;
    app_.with_polyphonic([&](auto& session) {
        const int track = fx_track(session, target);
        if (track >= 0) capture = session.fx_capture(track, first, end);
    });
    if (!capture) { fx_notice_ = "FX target unavailable"; return; }
    if (!capture->save(fx_notice_)) return;
    app_.with_polyphonic([&](auto& session) {
        const int track = fx_track(session, target);
        if (track >= 0) apply(session, track, *capture);
        else fx_notice_ = "FX target changed";
    });
}

void TrackViewModel::close_fx_overlay() {
    if (browser_ == Browser::Fx || browser_ == Browser::Macro) browser_ = Browser::None;
    macro_choices_.clear();
    fx_destination_ = -1;
    fx_target_ = {};
}

bool TrackViewModel::fx_input(app::InputCommand command) {
    const auto action = command.action;
    const int key = command.value;
    if (browser_ == Browser::Fx || browser_ == Browser::Macro || fx_destination_ >= 0) {
        if (action == InputAction::PageStep) {
            if (fx_destination_ >= 0)
                fx_destination_ = command.page_target(fx_destination_, kTrackFxSlots - 1, kTrackFxSlots);
            else {
                const int count = browser_ == Browser::Macro ? int(macro_choices_.size()) :
                    internal_count + int(lv2_effects().size());
                fx_choice_ = command.page_target(fx_choice_, count - 1, FxRackView::choice_rows);
                fx_detail_offset_ = 0;
                fx_notice_.clear();
            }
            return true;
        }
        if (action == InputAction::Steer) {
            if (browser_ == Browser::Macro) macro_overlay_key(key);
            else fx_overlay_key(key);
            return true;
        }
        if (action == InputAction::Unwind) { close_fx_overlay(); fx_notice_.clear(); return true; }
        if (action == InputAction::Reset || action == InputAction::Panic || action == InputAction::QuitRequested ||
            action == InputAction::System) {
            close_fx_overlay();
            fx_notice_.clear();
            return false;
        }
        if (action == InputAction::NoteUp || ((action == InputAction::TrackMute || action == InputAction::PadMute) &&
            (command.mute_phase == app::MutePhase::Finish || command.mute_phase == app::MutePhase::Restore))) return false;
        return true;
    }
    if (page_ != Screen::RouteFx || confirming() || naming() || help_.visible || browsing()) return false;
    if (action == InputAction::PageStep) {
        if (command.list_key() && fx_page_ == 0 && fx_parameter_focus_) {
            app_.inspect_polyphonic([&](const auto& s) {
                const int track = lab_track_find(&s.seq.project, selected_);
                if (track >= 0 && s.tracks)
                    fx_parameter_ = command.page_target(fx_parameter_, parameter_count(s, track, fx_slot_) - 1, FxRackView::parameter_rows);
            });
            return true;
        }
        if (command.edge() || (command.list_key() && fx_page_ == 0)) {
            if (fx_page_ == 0) {
                fx_slot_ = command.page_target(fx_slot_, kTrackFxSlots - 1, kTrackFxSlots);
                fx_parameter_ = 0;
            }
            return true;
        }
        const int next = std::clamp(fx_page_ + key, 0, 2);
        if (fx_page_ != next) {
            routing_cc_ = false;
            routing_notice_.clear();
        }
        fx_page_ = next;
        second_pane_ = fx_page_ == 2;
        fx_notice_.clear();
        return true;
    }

    if (fx_page_ == 1) return macro_input(command);
    if (fx_page_ != 0) return false;
    if (action == InputAction::Edit) return true;
    if (action == InputAction::Unwind && fx_parameter_focus_) {
        fx_parameter_focus_ = false;
        return true;
    }
    if (action != InputAction::Steer && action != InputAction::Pane && action != InputAction::Softkey &&
        action != InputAction::Property) return false;

    std::optional<FxTarget> bypass;
    app_.with_polyphonic([&](auto& s) {
        const int track = lab_track_find(&s.seq.project, selected_);
        if (track < 0 || !s.tracks || s.tracks->parts[track].engine.type == TrackType::Midi) return;
        if (action == InputAction::Pane) {
            fx_parameter_focus_ = !fx_parameter_focus_;
            return;
        }
        if (action == InputAction::Softkey) {
            if (key == 4) {
                const auto& fx = s.tracks->parts[track].fx_slots[fx_slot_];
                bypass = FxTarget{selected_, fx_slot_, fx.kind, fx.internal_id, fx.lv2_uri};
            } else fx_softkey(s, track, key);
            return;
        }
        const int count = parameter_count(s, track, fx_slot_);
        if (action == InputAction::Steer && (key == 'f' || key == 'x')) {
            const int delta = key == 'f' ? -1 : 1;
            fx_notice_.clear();
            if (fx_parameter_focus_) fx_parameter_ = std::clamp(fx_parameter_ + delta, 0, std::max(0, count - 1));
            else {
                const int next = std::clamp(fx_slot_ + delta, 0, kTrackFxSlots - 1);
                if (next != fx_slot_) fx_parameter_ = 0;
                fx_slot_ = next;
            }
        } else if (action == InputAction::Property && fx_parameter_focus_ && count) {
            const int param = std::min(fx_parameter_, count - 1);
            const int index = s.control_index(track, track_fx_parameter(fx_slot_, param));
            if (!s.control_available(track, index)) return;
            const int steps = key == 'k' ? 10 : key == 'n' ? -10 : key == 'm' ? 1 : -1;
            const bool writing = s.writing() || s.track_transport.recording_points(track);
            const auto start = writing ? s.control_value(track, index) : s.control_base(track, index);
            const auto value = s.control_adjust(track, index, start, steps);
            fx_notice_.clear();
            if (value == start) return;
            if (s.set_control(track, index, value))
                s.history.describe("Adjust " + s.control_name(track, index), "fx/" + std::to_string(selected_) + "/" +
                    std::to_string(s.control_address(track, index)));
            else fx_notice_ = s.writing() && !s.playing() ? "Play before writing" : "FX edit unavailable";
        }
    });
    if (browser_ == Browser::Fx) {
        ensure_lv2_catalog();
        lv2_effects();
    }
    if (bypass) {
        fx_notice_.clear();
        if (bypass->kind == FxKind::None) fx_notice_ = "Empty slot";
        else with_fx_capture(*bypass, bypass->slot, bypass->slot + 1, [&](auto& s, int track, auto& capture) {
            const bool enabled = !s.tracks->parts[track].fx_slots[bypass->slot].bypassed;
            if (s.bypass_fx_slot(track, bypass->slot, enabled, &fx_notice_, &capture))
                s.history.describe("Toggle FX bypass");
            else if (fx_notice_.empty()) fx_notice_ = "FX slot unavailable";
        });
    }
    return true;
}

void TrackViewModel::fx_softkey(PolyphonicSession& s, int track, int key) {
    const auto& part = s.tracks->parts[track];
    const auto& current = part.fx_slots[fx_slot_];
    const FxTarget target{selected_, fx_slot_, current.kind, current.internal_id, current.lv2_uri};
    fx_notice_.clear();
    if (key == 5) {
        fx_target_ = target;
        fx_choice_ = 0;
        fx_detail_offset_ = 0;
        browser_ = Browser::Fx;
        return;
    }
    if (current.kind == FxKind::None) { fx_notice_ = "Empty slot"; return; }
    switch (key) {
        case 6:
            fx_target_ = target;
            fx_destination_ = target.slot;
            break;
        case 7: {
            const int count = parameter_count(s, track, target.slot);
            if (!count) { fx_notice_ = "No available parameters"; return; }
            ask("Reset FX Base", slot_name(target.slot) + " / " + effect_name(current),
                "Stored Base values replaced by factory defaults", [this, target] {
                    with_fx_capture(target, target.slot, target.slot + 1, [&](auto& session, int track, auto& capture) {
                        if (session.reset_fx_slot(track, target.slot, fx_notice_, &capture))
                            session.history.describe("Reset FX Base");
                    });
                });
            dialog_.scope_label = std::string(s.seq.project.tracks[track].name) + " / " + std::to_string(count) + " controls";
            break;
        }
        case 8: {
            const auto loss = slot_loss(part, target.slot);
            ask("Remove FX", slot_name(target.slot) + " / " + effect_name(current),
                "Effect state, " + loss.text(), [this, target, loss] {
                    PolyphonicSession::FxReplacement replacement;
                    if (!replacement.prepare(target.slot, {}, fx_notice_)) return;
                    with_fx_capture(target, target.slot, target.slot + 1, [&](auto& session, int track, auto& capture) {
                        if (!(slot_loss(session.tracks->parts[track], target.slot) == loss)) {
                            fx_notice_ = "FX target or automation changed";
                            return;
                        }
                        if (session.replace_fx_slot(track, replacement, fx_notice_, &capture)) {
                            session.history.describe("Remove FX slot");
                            fx_parameter_ = 0;
                        }
                    });
                });
            dialog_.scope_label = std::string(s.seq.project.tracks[track].name) + " / all patterns";
            break;
        }
    }
}

void TrackViewModel::fx_overlay_key(int key) {
    if (fx_destination_ >= 0) {
        if (key == 'f' || key == 'x')
            fx_destination_ = std::clamp(fx_destination_ + (key == 'f' ? -1 : 1), 0, kTrackFxSlots - 1);
        if (key != '\n') return;
        const auto target = fx_target_;
        const int destination = fx_destination_;
        close_fx_overlay();
        if (target.slot == destination) return;
        with_fx_capture(target, std::min(target.slot, destination), std::max(target.slot, destination) + 1,
                        [&](auto& s, int track, auto& capture) {
            if (s.move_fx_slot(track, target.slot, destination, &fx_notice_, &capture)) {
                s.history.describe("Move FX slot");
                fx_slot_ = destination;
            } else if (fx_notice_.empty()) fx_notice_ = "FX move unavailable";
        });
        return;
    }

    const auto& effects = lv2_effects();
    const auto* plugin = fx_choice_ < internal_count ? nullptr : &effects[fx_choice_ - internal_count];
    if (key == 'f' || key == 'x') {
        fx_choice_ = std::clamp(fx_choice_ + (key == 'f' ? -1 : 1), 0, internal_count + int(effects.size()) - 1);
        fx_detail_offset_ = 0;
        fx_notice_.clear();
    } else if (key == 'z') fx_detail_offset_ = fx_detail_offset_ > 25 ? fx_detail_offset_ - 25 : 0;
    else if (key == 'c') {
        const auto detail = !fx_notice_.empty() ? std::string_view(fx_notice_) : !plugin ? std::string_view{} :
            std::string_view(plugin->unavailable.empty() ? plugin->uri : plugin->unavailable);
        if (fx_detail_offset_ + 2 * FxRackView::detail_columns < detail.size()) fx_detail_offset_ += 25;
    } else if (key == '\n') {
        FxSlotConfig config;
        if (plugin) {
            if (!plugin->unavailable.empty()) return;
            config.kind = FxKind::Lv2Effect;
            config.lv2_uri = plugin->uri;
        } else {
            config.kind = FxKind::Internal;
            config.internal_id = InternalFxId(fx_choice_ + 1);
        }
        load_fx(fx_target_, std::move(config));
    }
}

void TrackViewModel::load_fx(FxTarget target, FxSlotConfig config) {
    const auto publish = [this, target](FxSlotConfig requested, FxLoss loss, bool replacing) {
        PolyphonicSession::FxReplacement replacement;
        if (!replacement.prepare(target.slot, std::move(requested), fx_notice_)) return;
        with_fx_capture(target, target.slot, target.slot + 1, [&](auto& s, int track, auto& capture) {
            if (!(slot_loss(s.tracks->parts[track], target.slot) == loss)) {
                fx_notice_ = "FX target or automation changed";
                return;
            }
            if (s.replace_fx_slot(track, replacement, fx_notice_, &capture)) {
                s.history.describe(replacing ? "Replace FX slot" : "Load FX slot");
                fx_parameter_ = 0;
                close_fx_overlay();
            }
        });
    };
    std::optional<FxLoss> load;
    app_.with_polyphonic([&](auto& s) {
        const int track = fx_track(s, target);
        if (track < 0) { close_fx_overlay(); fx_notice_ = "FX target changed"; return; }
        const auto& part = s.tracks->parts[track];
        const auto& current = part.fx_slots[target.slot];
        const auto loss = slot_loss(part, target.slot);
        if (current.kind == config.kind && current.internal_id == config.internal_id && current.lv2_uri == config.lv2_uri) {
            if (s.fx_slot_available(track, target.slot)) { close_fx_overlay(); fx_notice_.clear(); return; }
            config = current;
        } else if (current.kind != FxKind::None) {
            const auto incoming = effect_name(config);
            const auto outgoing = slot_name(target.slot) + " / " + effect_name(current);
            close_fx_overlay();
            ask("Replace FX", outgoing, "Effect state, " + loss.text(),
                [publish, loss, config = std::move(config)]() mutable { publish(std::move(config), loss, true); });
            dialog_.scope_label = std::string(s.seq.project.tracks[track].name) + " / load " + incoming;
            return;
        }
        load = loss;
    });
    if (load) publish(std::move(config), *load, false);
}

void TrackViewModel::fx_view(TrackView& view, const PolyphonicSession& s, int track) const {
    auto& fx = view.fx;
    fx.visible = true;
    fx.selected = fx_slot_;
    fx.parameter_focus = fx_parameter_focus_;
    fx.destination = fx_destination_;
    fx.notice = fx_notice_;
    const auto& part = s.tracks->parts[track];
    fx.routing_only = part.engine.type == TrackType::Midi;
    if (fx.routing_only) return;

    for (int slot = 0; slot < kTrackFxSlots; ++slot) {
        const auto& config = part.fx_slots[slot];
        auto& row = fx.slots[slot];
        row.name = effect_name(config);
        const bool available = s.fx_slot_available(track, slot);
        row.active = available && !config.bypassed;
        if (config.kind == FxKind::None) { row.label = "--"; row.signal = "---"; }
        else {
            row.label = config.bypassed ? "BYP" : !available ? "ERR" : config.kind == FxKind::Internal ? "INT" : "LV2";
            row.signal = config.kind == FxKind::Internal ? std::string(internal_signals[int(config.internal_id) - 1]) : row.name.substr(0, 3);
        }
    }

    const auto& config = part.fx_slots[fx_slot_];
    const bool available = s.fx_slot_available(track, fx_slot_);
    fx.state = config.kind == FxKind::None ? "EMPTY" : !available ? "UNAVAILABLE" : config.bypassed ? "BYPASSED" : "ACTIVE";
    if (!available && config.kind == FxKind::Lv2Effect && fx.notice.empty()) {
        const auto* plugin = lv2_plugin(config.lv2_uri);
        fx.notice = !plugin ? "LV2 effect missing" : plugin->unavailable.empty() ? "LV2 effect could not start" : plugin->unavailable;
    }
    const int count = parameter_count(s, track, fx_slot_);
    const int selected = std::clamp(fx_parameter_, 0, std::max(0, count - 1));
    const int visible = int(fx.sliders.size());
    const int first = std::clamp(selected - visible + 1, 0, std::max(0, count - visible));
    fx.parameter_first = first;
    fx.parameter_total = count;
    for (int i = 0; i < visible && first + i < count; ++i) {
        auto& slider = fx.sliders[i];
        slider.index = s.control_index(track, track_fx_parameter(fx_slot_, first + i));
        if (!s.control_available(track, slider.index)) { slider.index = -1; continue; }
        const float base = s.control_base(track, slider.index);
        const float value = s.control_value(track, slider.index);
        slider.name = s.control_name(track, slider.index).substr(3);
        slider.value = s.control_text(track, slider.index, base);
        slider.base = s.control_normal(track, slider.index, base);
        slider.effective = s.control_normal(track, slider.index, value);
        if (first + i == selected && fx_parameter_focus_) fx.focus = i;
    }

    if (browser_ != Browser::Fx) return;
    const auto& effects = lv2_effects();
    const int choices = internal_count + int(effects.size());
    const int rows = int(fx.choices.size());
    const int first_choice = std::clamp(fx_choice_ - rows / 2, 0, std::max(0, choices - rows));
    fx.choice_first = first_choice;
    fx.choice_total = choices;
    fx.choice = fx_choice_ - first_choice;
    fx.browser_position = std::to_string(fx_choice_ + 1) + "/" + std::to_string(choices);
    for (int i = 0; i < rows && first_choice + i < choices; ++i) {
        const int index = first_choice + i;
        auto& row = fx.choices[i];
        if (index < internal_count) row = {internal_fx(InternalFxId(index + 1))->name, "INT", true};
        else {
            const auto& plugin = effects[index - internal_count];
            row = {plugin.name, "LV2", plugin.unavailable.empty()};
            if (index == fx_choice_) fx.detail = plugin.unavailable.empty() ? plugin.uri : plugin.unavailable;
        }
    }
    if (!fx.notice.empty()) fx.notice.erase(0, fx_detail_offset_);
    else fx.detail.erase(0, fx_detail_offset_);
}
namespace {
std::string macro_name(int macro) { return "M" + std::to_string(macro + 1); }

int shared_macros(const PolyphonicSession& s, int track, int index) {
    int count = 0;
    for (int macro = 0; macro < LAB_ENCODERS; ++macro)
        count += s.macro_control(track, macro) == index;
    return count;
}

int binding_index(const PolyphonicSession& s, int track, MacroBinding binding) {
    return binding.source == MacroBinding::Source::FxSlot
        ? s.fx_slot_parameter(track, binding.slot, binding.param)
        : s.control_index(track, binding.param);
}
}

bool TrackViewModel::macro_input(app::InputCommand command) {
    const auto action = command.action;
    const int key = command.value;
    if (action == InputAction::Pane) {
        open_learn_manager();
        return true;
    }
    if (action == InputAction::Steer) {
        if (key == 'f' && macro_focus_ >= 2) macro_focus_ -= 2;
        if (key == 'x' && macro_focus_ < LAB_ENCODERS - 2) macro_focus_ += 2;
        if (key == 'z' && macro_focus_ % 2) --macro_focus_;
        if (key == 'c' && !(macro_focus_ % 2)) ++macro_focus_;
        fx_notice_.clear();
        return true;
    }
    if (action == InputAction::Edit && key != '\n') return true;
    if (action != InputAction::Property && action != InputAction::Softkey && action != InputAction::Edit)
        return false;

    app_.with_polyphonic([&](PolyphonicSession& s) {
        const int track = lab_track_find(&s.seq.project, selected_);
        if (track < 0 || !s.tracks) return;
        const int index = s.macro_control(track, macro_focus_);
        fx_notice_.clear();
        if (action == InputAction::Property) {
            if (s.control_available(track, index))
                s.adjust_macro(track, macro_focus_, key == 'k' ? 10 : key == 'n' ? -10 : key == 'm' ? 1 : -1);
            return;
        }
        if (key == 4 || key == '\n') {
            macro_choices_.clear();
            fx_choice_ = 0;
            for (unsigned i = 0; i < s.control_count(track); ++i) {
                if (!s.control_available(track, i, true)) continue;
                const int address = s.control_address(track, i);
                if (int(i) == index) fx_choice_ = macro_choices_.size();
                const int relative = address - track_fx_base;
                if (relative < 0) macro_choices_.push_back({MacroBinding::Source::Engine, 0, uint16_t(address)});
                else macro_choices_.push_back({MacroBinding::Source::FxSlot,
                    uint8_t(relative / kFxMaxParams), uint16_t(relative % kFxMaxParams)});
            }
            if (macro_choices_.empty()) { fx_notice_ = "No available targets"; return; }
            macro_owner_ = selected_;
            browser_ = Browser::Macro;
        } else if (key == 5) {
            if (!s.control_available(track, index)) return;
            s.learn_cc(track, index);
        } else if (key == 6) macro_clear(s, track);
        else if (key == 7) {
            s.select_encoder_track(track);
            const auto bank = s.bank(track);
            s.change_bank(track, 1);
            if (s.bank(track) != bank) s.history.describe("Cycle encoder bank");
        } else if (key == 8) {
            const auto before = s.tracks->parts[track].macros;
            const auto owner = selected_;
            if (before == decltype(TrackPart::macros){}) return;
            ask("Restore macro defaults", s.seq.project.tracks[track].name,
                "Custom macro targets and unmapped slots reset", [this, owner, before] {
                    app_.with_polyphonic([&](PolyphonicSession& session) {
                        const int track = lab_track_find(&session.seq.project, owner);
                        if (!session.tracks || track < 0 || selected_ != owner ||
                            session.tracks->parts[track].macros != before) return;
                        if (session.reset_macros(track)) session.history.describe("Restore macro defaults");
                    });
                });
            dialog_.scope_label = "M1-M8 / current engine bank";
        }
    });
    return true;
}

void TrackViewModel::macro_clear(PolyphonicSession& s, int track) {
    const int macro = macro_focus_;
    const auto binding = s.tracks->parts[track].macros[macro];
    if (binding.source == MacroBinding::Source::Unmapped) return;
    const auto owner = selected_;
    const int index = s.macro_control(track, macro);
    const int address = s.control_address(track, index);
    const int cc = s.control_cc(track, index);
    const int shared = cc ? shared_macros(s, track, index) : 0;
    const auto target = macro_name(macro) + (index >= 0 ? " / " + s.control_name(track, index) : "");
    std::string loss = "Macro target";
    if (cc) {
        loss += " and CC " + std::to_string(cc - 1);
        if (shared > 1) loss += " shared by " + std::to_string(shared) + " macros";
    }
    ask("Clear macro", target, loss, [this, owner, macro, binding, address, cc, shared] {
        app_.with_polyphonic([&](PolyphonicSession& session) {
            const int track = lab_track_find(&session.seq.project, owner);
            if (!session.tracks || track < 0 || selected_ != owner ||
                !(session.tracks->parts[track].macros[macro] == binding)) return;
            const int index = session.macro_control(track, macro);
            if (session.control_address(track, index) != address || session.control_cc(track, index) != cc ||
                (cc && shared_macros(session, track, index) != shared)) return;
            if (session.clear_macro(track, macro)) session.history.describe("Clear macro");
        });
    });
    dialog_.scope_label = s.seq.project.tracks[track].name;
}

void TrackViewModel::macro_overlay_key(int key) {
    if (key == 'f' || key == 'x' || key == 'z' || key == 'c') {
        const int delta = key == 'z' ? -5 : key == 'c' ? 5 : key == 'f' ? -1 : 1;
        fx_choice_ = std::clamp(fx_choice_ + delta, 0, int(macro_choices_.size()) - 1);
        return;
    }
    if (key != '\n') return;
    const auto binding = macro_choices_[fx_choice_];
    close_fx_overlay();
    app_.with_polyphonic([&](PolyphonicSession& s) {
        const int track = lab_track_find(&s.seq.project, macro_owner_);
        if (!s.tracks || track < 0 || selected_ != macro_owner_ ||
            !s.control_available(track, binding_index(s, track, binding))) return;
        if (s.set_macro_binding(track, macro_focus_, binding)) s.history.describe("Assign macro target");
    });
}

void TrackViewModel::macro_view(TrackView& view, const PolyphonicSession& s, int track) const {
    auto& macros = view.macros;
    const auto& part = s.tracks->parts[track];
    const auto& route = s.seq.project.tracks[track];
    macros.focus = macro_focus_;
    macros.route = "MACROS / 8EN " + std::to_string(s.bank(track) + 1) + "  IN:CH" +
        std::to_string(route.channel) + "  TAB:MAP";
    for (int i = 0; i < LAB_ENCODERS; ++i) {
        const int index = s.macro_control(track, i);
        const int cc = s.control_cc(track, index);
        auto& card = macros.cards[i];
        CcRoute cc_route{};
        const bool has_route = s.control_route(track, index, cc_route);
        const bool multi = has_route && s.route_collision_count(track, cc_route.address, cc_route.cc, cc_route.channel, cc_route.source.data()) > 0;
        if (cc) macros.cc[i] = "CC" + std::to_string(cc - 1) + (shared_macros(s, track, index) > 1 || multi ? "*" : "");
        if (!s.control_available(track, index)) {
            card.name = part.macros[i].source == MacroBinding::Source::Unmapped ||
                (index < 0 && part.macros[i].source == MacroBinding::Source::Auto) ? "Unmapped" : "Missing";
            continue;
        }
        card.index = index;
        card.name = s.control_name(track, index);
        const float value = s.control_value(track, index);
        card.value = s.control_text(track, index, value);
        card.base = s.control_normal(track, index, s.control_base(track, index));
        card.effective = s.control_normal(track, index, value);
        if (s.learning_cc(track, index)) macros.cc[i] = "LEARN";
    }

    if (browser_ != Browser::Macro) {
        const int focus = s.macro_control(track, macro_focus_);
        view.status = fx_notice_;
        if (s.learning_cc(track, focus)) view.status = s.parameter_status();
        return;
    }
    auto& picker = view.fx;
    picker.browser_title = "TARGET / " + macro_name(macro_focus_);
    const int count = macro_choices_.size();
    const int rows = picker.choices.size();
    const int first = std::clamp(fx_choice_ - rows / 2, 0, std::max(0, count - rows));
    picker.choice_first = first;
    picker.choice_total = count;
    picker.choice = fx_choice_ - first;
    picker.browser_position = std::to_string(fx_choice_ + 1) + "/" + std::to_string(count);
    for (int i = 0; i < rows && first + i < count; ++i) {
        const auto binding = macro_choices_[first + i];
        const int index = binding_index(s, track, binding);
        const bool available = s.control_available(track, index);
        const bool fx = binding.source == MacroBinding::Source::FxSlot;
        picker.choices[i] = {available ? s.control_name(track, index) : "Missing target", fx ? "FX" : "ENG", available};
        if (fx && i == picker.choice) picker.detail = effect_name(part.fx_slots[binding.slot]);
    }
}

}
