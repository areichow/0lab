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
    int points = 0, macros = 0;
    bool operator==(const FxLoss& rhs) const { return points == rhs.points && macros == rhs.macros; }
    std::string text() const {
        return std::to_string(points) + (points == 1 ? " automation point, " : " automation points, ") +
            std::to_string(macros) + (macros == 1 ? " macro binding" : " macro bindings");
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

void TrackViewModel::close_fx_overlay() {
    if (browser_ == Browser::Fx) browser_ = Browser::None;
    fx_destination_ = -1;
    fx_target_ = {};
}

bool TrackViewModel::fx_input(app::InputCommand command) {
    const auto action = command.action;
    const int key = command.value;
    if (browser_ == Browser::Fx || fx_destination_ >= 0) {
        if (action == InputAction::Steer) { fx_overlay_key(key); return true; }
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
    if (page_ != Screen::RouteFx || confirming() || naming() || help_ || browsing()) return false;
    if (action == InputAction::PageStep) {
        fx_page_ = std::clamp(fx_page_ + key, 0, 2);
        second_pane_ = fx_page_ == 2;
        fx_notice_.clear();
        return true;
    }
    if (action == InputAction::Unwind && fx_page_ == 2) { show(Screen::Seq); return true; }
    if (fx_page_ != 0) return false;
    if (action == InputAction::Edit) return true;
    if (action == InputAction::Unwind && fx_parameter_focus_) {
        fx_parameter_focus_ = false;
        return true;
    }
    if (action != InputAction::Steer && action != InputAction::Pane && action != InputAction::Softkey &&
        action != InputAction::Property) return false;

    app_.with_polyphonic([&](auto& s) {
        const int track = lab_track_find(&s.seq.project, selected_);
        if (track < 0 || !s.tracks || s.tracks->parts[track].engine.type == TrackType::Midi) return;
        if (action == InputAction::Pane) {
            fx_parameter_focus_ = !fx_parameter_focus_;
            return;
        }
        if (action == InputAction::Softkey) { fx_softkey(s, track, key); return; }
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
    return true;
}

void TrackViewModel::fx_softkey(PolyphonicSession& s, int track, int key) {
    const auto& part = s.tracks->parts[track];
    const auto& current = part.fx_slots[fx_slot_];
    const FxTarget target{selected_, fx_slot_, current.kind, current.internal_id, current.lv2_uri};
    fx_notice_.clear();
    if (key == 5) {
        // Discover once at browser entry, before any snapshots display the list.
        lv2_effects();
        fx_target_ = target;
        fx_choice_ = 0;
        fx_detail_offset_ = 0;
        browser_ = Browser::Fx;
        return;
    }
    if (current.kind == FxKind::None) { fx_notice_ = "Empty slot"; return; }
    switch (key) {
        case 4:
            if (s.bypass_fx_slot(track, target.slot, !current.bypassed, &fx_notice_)) s.history.describe("Toggle FX bypass");
            else if (fx_notice_.empty()) fx_notice_ = "FX slot unavailable";
            break;
        case 6:
            fx_target_ = target;
            fx_destination_ = target.slot;
            break;
        case 7: {
            const int count = parameter_count(s, track, target.slot);
            if (!count) { fx_notice_ = "No available parameters"; return; }
            ask("Reset FX Base", slot_name(target.slot) + " / " + effect_name(current),
                "Stored Base values replaced by factory defaults", [this, target] {
                    app_.with_polyphonic([&](auto& session) {
                        const int track = fx_track(session, target);
                        if (track < 0) { fx_notice_ = "FX target changed"; return; }
                        if (session.reset_fx_slot(track, target.slot, fx_notice_)) session.history.describe("Reset FX Base");
                    });
                });
            dialog_.scope_label = std::string(s.seq.project.tracks[track].name) + " / " + std::to_string(count) + " controls";
            break;
        }
        case 8: {
            const auto loss = slot_loss(part, target.slot);
            ask("Remove FX", slot_name(target.slot) + " / " + effect_name(current),
                "Effect state, " + loss.text(), [this, target, loss] {
                    app_.with_polyphonic([&](auto& session) {
                        const int track = fx_track(session, target);
                        if (track < 0 || !(slot_loss(session.tracks->parts[track], target.slot) == loss)) {
                            fx_notice_ = "FX target or automation changed";
                            return;
                        }
                        if (session.set_fx_slot(track, target.slot, {}, fx_notice_)) {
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
        app_.with_polyphonic([&](auto& s) {
            const int track = fx_track(s, target);
            if (track >= 0 && s.move_fx_slot(track, target.slot, destination, &fx_notice_)) {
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
    app_.with_polyphonic([&](auto& s) {
        const int track = fx_track(s, target);
        if (track < 0) { close_fx_overlay(); fx_notice_ = "FX target changed"; return; }
        const auto& part = s.tracks->parts[track];
        const auto& current = part.fx_slots[target.slot];
        if (current.kind == config.kind && current.internal_id == config.internal_id && current.lv2_uri == config.lv2_uri) {
            if (s.fx_slot_available(track, target.slot)) { close_fx_overlay(); fx_notice_.clear(); return; }
            config = current;
        } else if (current.kind != FxKind::None) {
            const auto loss = slot_loss(part, target.slot);
            const auto incoming = effect_name(config);
            const auto outgoing = slot_name(target.slot) + " / " + effect_name(current);
            close_fx_overlay();
            ask("Replace FX", outgoing, "Effect state, " + loss.text(),
                [this, target, loss, config = std::move(config)]() mutable {
                    app_.with_polyphonic([&](auto& session) {
                        const int track = fx_track(session, target);
                        if (track < 0 || !(slot_loss(session.tracks->parts[track], target.slot) == loss)) {
                            fx_notice_ = "FX target or automation changed";
                            return;
                        }
                        if (session.set_fx_slot(track, target.slot, std::move(config), fx_notice_)) {
                            session.history.describe("Replace FX slot");
                            fx_parameter_ = 0;
                        }
                    });
                });
            dialog_.scope_label = std::string(s.seq.project.tracks[track].name) + " / load " + incoming;
            return;
        }
        if (s.set_fx_slot(track, target.slot, std::move(config), fx_notice_)) {
            s.history.describe("Load FX slot");
            fx_parameter_ = 0;
            close_fx_overlay();
        }
    });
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
    fx.more_above = first > 0;
    fx.more_below = first + visible < count;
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
}
