// SPDX-License-Identifier: MIT
#include "session.h"
#include <algorithm>

namespace model {
namespace {
constexpr int slot_of(int address) { return (address - track_fx_base) / instrument::kFxMaxParams; }
constexpr int param_of(int address) { return (address - track_fx_base) % instrument::kFxMaxParams; }

bool same_effect(const instrument::FxSlotConfig& a, const instrument::FxSlotConfig& b) {
    return a.kind == b.kind && a.internal_id == b.internal_id && a.lv2_uri == b.lv2_uri;
}
}

bool PolyphonicSession::audio_track(int t) const {
    return tracks && unsigned(t) < LAB_TRACKS && tracks->parts[t].owner &&
        tracks->parts[t].engine.type != TrackType::Midi;
}
bool PolyphonicSession::fx_editable(int t) const {
    return audio_track(t) && !sample_pending() && !track_transport.taking() && !track_transport.pending_take();
}

size_t PolyphonicSession::fx_asset_bytes(int track, int omit_slot) const {
    size_t bytes = 0;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const auto& part = tracks->parts[t];
        for (const auto& asset : part.plugin_state.assets) bytes += asset.bytes.size();
        for (int s = 0; s < instrument::kTrackFxSlots; ++s) {
            if (t == track && s == omit_slot) continue;
            for (const auto& asset : part.fx_slots[s].lv2_state.assets) bytes += asset.bytes.size();
        }
    }
    return bytes;
}

bool PolyphonicSession::set_fx_slot(int t, int slot, instrument::FxSlotConfig config, std::string& error) {
    if (!fx_editable(t) || unsigned(slot) >= instrument::kTrackFxSlots) { error = "FX slot unavailable"; return false; }
    auto assets = fx_asset_bytes(t, slot);
    if (!valid_fx_slot(config, assets)) { error = "Invalid FX configuration or asset limit exceeded"; return false; }
    prepare_realtime();
    auto& part = tracks->parts[t];
    auto& current = part.fx_slots[slot];
    if (!fx_racks_[t].configure(slot, config, error)) return false;
    if (!same_effect(current, config)) {
        for (auto& pattern : part.patterns) {
            auto& points = pattern.points;
            const auto end = std::remove_if(points.begin(), points.end(), [&](const auto& point) {
                return point.parameter >= track_fx_base && slot_of(point.parameter) == slot;
            });
            if (end == points.end()) continue;
            points.erase(end, points.end());
            pattern.prepare();
        }
        for (auto& macro : part.macros)
            if (macro.source == MacroBinding::Source::FxSlot && macro.slot == slot) macro = {};
    }
    current = std::move(config);
    if (playing()) track_transport.refresh(*tracks, seq.project, t, false);
    refresh_performance_controls(t);
    ++seq.revision;
    return true;
}

bool PolyphonicSession::recall_fx(const LabProject& from, const std::array<FxChain, LAB_TRACKS>& saved,
                                std::string& error) {
    if (!tracks || sample_pending() || track_transport.taking() || track_transport.pending_take()) {
        error = "FX slots unavailable";
        return false;
    }
    std::array<std::optional<FxChain>, LAB_TRACKS> changed;
    std::array<instrument::TrackFxRack, LAB_TRACKS> staged;
    std::bitset<LAB_TRACKS> rebuild;
    size_t assets = 0;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const auto& part = tracks->parts[t];
        if (!part.owner) continue;
        for (const auto& asset : part.plugin_state.assets) assets += asset.bytes.size();
        const int source = lab_track_find(&from, part.owner);
        const auto& chain = source >= 0 ? saved[source] : part.fx_slots;
        for (const auto& fx : chain) if (!valid_fx_slot(fx, assets)) {
            error = "Invalid FX configuration or asset limit exceeded";
            return false;
        }
        if (chain == part.fx_slots) continue;
        changed[t] = chain;
        if (!audio_track(t)) continue;
        const bool same_instances = std::equal(chain.begin(), chain.end(), part.fx_slots.begin(), [](const auto& a, const auto& b) {
            return same_effect(a, b) && a.lv2_state == b.lv2_state;
        });
        if (same_instances) continue;
        rebuild.set(t);
        for (int s = 0; s < instrument::kTrackFxSlots; ++s)
            if (!staged[t].configure(s, (*changed[t])[s], error)) return false;
    }
    for (int t = 0; t < LAB_TRACKS; ++t) if (changed[t]) {
        auto& chain = tracks->parts[t].fx_slots;
        if (rebuild[t]) fx_racks_[t] = std::move(staged[t]);
        else for (int s = 0; s < instrument::kTrackFxSlots; ++s)
            if (chain[s].bypassed != (*changed[t])[s].bypassed)
                fx_racks_[t].bypass(s, (*changed[t])[s].bypassed);
        chain = std::move(*changed[t]);
        refresh_performance_controls(t);
        ++seq.revision;
    }
    return true;
}

bool PolyphonicSession::bypass_fx_slot(int t, int slot, bool bypass) {
    if (!fx_editable(t) || unsigned(slot) >= instrument::kTrackFxSlots) return false;
    auto& fx = tracks->parts[t].fx_slots[slot];
    if (fx.kind == instrument::FxKind::None) return false;
    if (fx.bypassed != bypass) {
        fx.bypassed = bypass;
        fx_racks_[t].bypass(slot, bypass);
        ++seq.revision;
    }
    return true;
}

bool PolyphonicSession::move_fx_slot(int t, int from, int to) {
    if (!fx_editable(t) || unsigned(from) >= instrument::kTrackFxSlots || unsigned(to) >= instrument::kTrackFxSlots)
        return false;
    if (from == to) return true;
    prepare_realtime();
    auto& part = tracks->parts[t];
    const int first = std::min(from, to), last = std::max(from, to);
    const auto destination = [&](int slot) {
        if (slot == from) return to;
        return slot < first || slot > last ? slot : slot + (from < to ? -1 : 1);
    };
    auto slots = part.fx_slots.begin();
    std::rotate(slots + first, slots + (from < to ? from + 1 : from), slots + last + 1);
    fx_racks_[t].move(from, to);
    for (auto& macro : part.macros) if (macro.source == MacroBinding::Source::FxSlot) macro.slot = destination(macro.slot);
    for (auto& pattern : part.patterns) {
        bool changed = false;
        for (auto& point : pattern.points) if (point.parameter >= track_fx_base) {
            const int address = track_fx_parameter(destination(slot_of(point.parameter)), param_of(point.parameter));
            changed |= address != point.parameter;
            point.parameter = address;
        }
        if (changed) pattern.prepare();
    }
    if (playing()) track_transport.refresh(*tracks, seq.project, t, false);
    refresh_performance_controls(t);
    ++seq.revision;
    return true;
}

bool PolyphonicSession::capture_fx_state(int t, FxChain& config, std::string& error) {
    for (int s = 0; s < instrument::kTrackFxSlots; ++s)
        if (!fx_racks_[t].capture_state(s, config[s].lv2_state, error)) return false;
    return true;
}

int PolyphonicSession::fx_slot_parameter(int t, int slot, int param) const {
    if (!audio_track(t) || unsigned(slot) >= instrument::kTrackFxSlots) return -1;
    const auto& slots = tracks->parts[t].fx_slots;
    if (unsigned(param) >= slots[slot].params.size()) return -1;
    int index = engine_control_count(t) + param;
    for (int s = 0; s < slot; ++s) index += slots[s].params.size();
    return index;
}

int PolyphonicSession::control_address(int t, int index) const {
    if (index < 0) return -1;
    const int engine_count = engine_control_count(t);
    if (index < engine_count) return index;
    if (!audio_track(t)) return -1;
    index -= engine_count;
    const auto& slots = tracks->parts[t].fx_slots;
    for (int s = 0; s < instrument::kTrackFxSlots; ++s) {
        const int count = slots[s].params.size();
        if (index < count) return track_fx_parameter(s, index);
        index -= count;
    }
    return -1;
}

int PolyphonicSession::control_index(int t, int address) const {
    if (address >= track_fx_base && address < track_parameters_max)
        return fx_slot_parameter(t, slot_of(address), param_of(address));
    return unsigned(address) < engine_control_count(t) ? address : -1;
}

const instrument::FxParamDescriptor* PolyphonicSession::internal_fx_parameter(int t, int address) const {
    if (address < track_fx_base) return nullptr;
    const auto& fx = tracks->parts[t].fx_slots[slot_of(address)];
    const auto* info = instrument::internal_fx(fx.internal_id);
    return info && unsigned(param_of(address)) < info->count ? &info->parameters[param_of(address)] : nullptr;
}
const instrument::Lv2Parameter* PolyphonicSession::lv2_fx_parameter(int t, int address) const {
    return address < track_fx_base ? nullptr : fx_racks_[t].lv2_parameter(slot_of(address), param_of(address));
}

bool PolyphonicSession::set_macro_binding(int t, int macro, MacroBinding binding) {
    if (!tracks || unsigned(t) >= LAB_TRACKS || !tracks->parts[t].owner || unsigned(macro) >= LAB_ENCODERS ||
        !valid_macro(binding)) return false;
    auto& target = tracks->parts[t].macros[macro];
    if (!(target == binding)) { target = binding; ++seq.revision; }
    return true;
}
int PolyphonicSession::macro_control(int t, int macro) const {
    if (unsigned(macro) >= LAB_ENCODERS || unsigned(t) >= LAB_TRACKS) return -1;
    if (tracks) {
        const auto& binding = tracks->parts[t].macros[macro];
        if (binding.source == MacroBinding::Source::Engine)
            return unsigned(binding.param) < engine_control_count(t) ? binding.param : -1;
        if (binding.source == MacroBinding::Source::FxSlot) return fx_slot_parameter(t, binding.slot, binding.param);
    }
    if (!is_plugin(t)) return lab_encoder_parameter(&seq.project, t, macro);
    const unsigned index = bank(t) * LAB_ENCODERS + macro;
    return index < engine_control_count(t) ? int(index) : -1;
}

void PolyphonicSession::apply_fx_parameters(int t) {
    if (!fx_racks_[t].enabled()) return;
    const auto& cursor = track_transport.cursor(t);
    const auto& slots = tracks->parts[t].fx_slots;
    for (int s = 0; s < instrument::kTrackFxSlots; ++s) {
        const auto& fx = slots[s];
        if (fx.bypassed) continue;
        for (unsigned p = 0; p < fx.params.size(); ++p) {
            const int address = track_fx_parameter(s, p);
            const float value = track_override(t, address) ? track_overrides_[t].values[address] :
                playing() && cursor.has_automation[address] ? cursor.automation[address] : fx.params[p];
            fx_racks_[t].parameter(s, p, value);
        }
    }
}

void PolyphonicSession::amy_bus_fx(int t, float* left, float* right, uint16_t frames, void* user) {
    auto& s = *static_cast<PolyphonicSession*>(user);
    if (frames == PHRASE_BLOCK)
        s.fx_racks_[t].process(left, right, s.frame_, s.seq.position / PHRASE_BEAT, s.playing(), s.seq.project.bpm);
}
}
