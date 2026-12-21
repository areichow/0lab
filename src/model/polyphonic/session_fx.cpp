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

constexpr bool fx_route(const CcRoute& route) { return route.address >= track_fx_base; }

// Removes the routes of one FX slot, or only those past the slot's current parameter count.
void drop_fx_routes(TrackPart& part, int slot, size_t keep_params = 0) {
    part.cc_routes.remove_if([&](const CcRoute& route) {
        return fx_route(route) && slot_of(route.address) == slot && size_t(param_of(route.address)) >= keep_params;
    });
}
}

bool PolyphonicSession::audio_track(int t) const {
    return tracks && unsigned(t) < LAB_TRACKS && tracks->parts[t].owner &&
        tracks->parts[t].engine.type != TrackType::Midi;
}
bool PolyphonicSession::fx_editable(int t) const {
    return audio_track(t) && !sample_pending() && !track_transport.taking() && !track_transport.pending_take();
}

bool PolyphonicSession::fx_slot_available(int t, int slot) const {
    return audio_track(t) && fx_racks_[t].available(slot);
}

size_t PolyphonicSession::fx_asset_bytes(int track, int first, int end) const {
    size_t bytes = 0;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const auto& part = tracks->parts[t];
        for (const auto& asset : part.plugin_state.assets) bytes += asset.bytes.size();
        for (int s = 0; s < instrument::kTrackFxSlots; ++s) {
            if (t == track && first <= s && s < end) continue;
            for (const auto& asset : part.fx_slots[s].lv2_state.assets) bytes += asset.bytes.size();
        }
    }
    return bytes;
}

std::optional<PolyphonicSession::FxCapture> PolyphonicSession::fx_capture(int t, int first, int end) const {
    if (!fx_editable(t) || first < 0 || first >= end || end > instrument::kTrackFxSlots)
        return std::nullopt;
    FxCapture capture;
    capture.project = tracks.get();
    capture.owner = tracks->parts[t].owner;
    capture.first = first;
    capture.end = end;
    for (int slot = first; slot < end; ++slot)
        capture.sources[slot] = fx_racks_[t].state_source(slot);
    return capture;
}

bool PolyphonicSession::FxCapture::save(std::string& error, FxChain* copy) {
    saved = false;
    for (int slot = first; slot < end; ++slot)
        if (sources[slot] && !sources[slot]->save_effect_state(states[slot], error)) return false;
    if (copy) {
        for (int slot = first; slot < end; ++slot)
            if (sources[slot]) (*copy)[slot].lv2_state = std::move(states[slot]);
    } else saved = true;
    return true;
}

bool PolyphonicSession::remember_fx_state(int t, int first, int end, FxCapture* prepared, std::string& error) {
    auto local = prepared ? std::nullopt : fx_capture(t, first, end);
    if (!prepared) {
        if (!local || !local->save(error)) return false;
        prepared = &*local;
    }
    auto& part = tracks->parts[t];
    if (!prepared->saved || prepared->project != tracks.get() || prepared->owner != part.owner ||
        prepared->first != first || prepared->end != end) {
        error = "FX target changed";
        return false;
    }
    const auto& sources = prepared->sources;
    auto assets = fx_asset_bytes(t, first, end);
    for (int slot = first; slot < end; ++slot) {
        if (sources[slot] != fx_racks_[t].state_source(slot)) {
            error = "FX target changed";
            return false;
        }
        const auto& state = sources[slot] ? prepared->states[slot] : part.fx_slots[slot].lv2_state;
        if (!valid_lv2_state(state, assets)) {
            error = "FX state exceeds project limits";
            return false;
        }
    }
    bool changed = false;
    for (int slot = first; slot < end; ++slot) {
        if (sources[slot] && !(part.fx_slots[slot].lv2_state == prepared->states[slot])) {
            std::swap(part.fx_slots[slot].lv2_state, prepared->states[slot]);
            changed = true;
        }
    }
    prepared->saved = false;
    if (changed) history.save_fx_state(*this, t, first, end);
    return true;
}

bool PolyphonicSession::FxReplacement::prepare(int target, instrument::FxSlotConfig requested, std::string& error) {
    slot = -1;
    size_t assets = 0;
    if (unsigned(target) >= instrument::kTrackFxSlots || !valid_fx_slot(requested, assets)) {
        error = "Invalid FX slot or configuration";
        return false;
    }
    if (!rack.configure(target, requested, error)) return false;
    slot = target;
    config = std::move(requested);
    return true;
}

bool PolyphonicSession::set_fx_slot(int t, int slot, instrument::FxSlotConfig config, std::string& error) {
    if (!fx_editable(t)) { error = "FX slot unavailable"; return false; }
    FxReplacement replacement;
    return replacement.prepare(slot, std::move(config), error) && replace_fx_slot(t, replacement, error);
}

bool PolyphonicSession::replace_fx_slot(int t, FxReplacement& replacement, std::string& error, FxCapture* capture) {
    const int slot = replacement.slot;
    if (!fx_editable(t) || unsigned(slot) >= instrument::kTrackFxSlots) { error = "FX slot unavailable"; return false; }
    auto& config = replacement.config;
    auto assets = fx_asset_bytes(t, slot, slot + 1);
    if (!valid_fx_slot(config, assets)) { error = "Invalid FX configuration or asset limit exceeded"; return false; }
    prepare_realtime();
    if (!remember_fx_state(t, slot, slot + 1, capture, error)) return false;
    auto& part = tracks->parts[t];
    auto& current = part.fx_slots[slot];
    fx_racks_[t].exchange_slot(slot, replacement.rack);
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
        drop_fx_routes(part, slot);
        if (learn_address_ >= track_fx_base && slot_of(learn_address_) == slot) cancel_learn(t);
        for (auto& macro : part.macros)
            if (macro.source == MacroBinding::Source::FxSlot && macro.slot == slot)
                macro = {MacroBinding::Source::Unmapped};
    }
    drop_fx_routes(part, slot, config.params.size());
    std::swap(current, config);
    replacement.slot = -1;
    for (int param = 0; param < instrument::kFxMaxParams; ++param)
        track_overrides_[t].set.reset(track_fx_parameter(slot, param));
    if (playing()) track_transport.refresh(*tracks, seq.project, t, false);
    ++seq.revision;
    return true;
}

std::unique_ptr<PreparedFxRecall> PolyphonicSession::prepare_fx_recall(const LabProject& from,
    const std::array<FxChain, LAB_TRACKS>& saved, std::string& error) const {
    if (!tracks || sample_pending() || track_transport.taking() || track_transport.pending_take()) {
        error = "FX slots unavailable";
        return {};
    }
    auto prepared = std::make_unique<PreparedFxRecall>();
    prepared->project_ = tracks.get();
    prepared->revision_ = seq.revision;
    size_t assets = 0;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const auto& part = tracks->parts[t];
        if (!part.owner) continue;
        for (const auto& asset : part.plugin_state.assets) assets += asset.bytes.size();
        const int source = lab_track_find(&from, part.owner);
        const auto& chain = source >= 0 ? saved[source] : part.fx_slots;
        for (const auto& fx : chain) if (!valid_fx_slot(fx, assets)) {
            error = "Invalid FX configuration or asset limit exceeded";
            return {};
        }
        if (chain == part.fx_slots) continue;
        const bool same_instances = std::equal(chain.begin(), chain.end(), part.fx_slots.begin(), [](const auto& a, const auto& b) {
            return same_effect(a, b) && a.lv2_state == b.lv2_state;
        });
        prepared->changed_[t] = PreparedFxRecall::Change{chain, audio_track(t) && !same_instances};
    }
    return prepared;
}

bool PreparedFxRecall::prepare(std::string& error) {
    ready_ = false;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        auto& change = changed_[t];
        if (!change || !change->rebuild) continue;
        for (int slot = 0; slot < instrument::kTrackFxSlots; ++slot)
            if (!racks_[t].configure(slot, change->config[slot], error)) return false;
    }
    ready_ = true;
    return true;
}

bool PolyphonicSession::publish_fx_recall(PreparedFxRecall& prepared, std::string& error) {
    if (!prepared.ready_ || tracks.get() != prepared.project_ || seq.revision != prepared.revision_ ||
        sample_pending() || track_transport.taking() || track_transport.pending_take()) {
        error = "Performance target changed";
        return false;
    }
    for (int t = 0; t < LAB_TRACKS; ++t) if (auto& change = prepared.changed_[t]) {
        auto& part = tracks->parts[t];
        auto& chain = part.fx_slots;
        if (change->rebuild) std::swap(fx_racks_[t], prepared.racks_[t]);
        else for (int s = 0; s < instrument::kTrackFxSlots; ++s)
            if (chain[s].bypassed != change->config[s].bypassed)
                fx_racks_[t].bypass(s, change->config[s].bypassed);
        for (int slot = 0; slot < instrument::kTrackFxSlots; ++slot) {
            const auto& next = change->config[slot];
            if (!same_effect(chain[slot], next)) {
                drop_fx_routes(part, slot);
                if (learn_address_ >= track_fx_base && slot_of(learn_address_) == slot) cancel_learn(t);
            } else drop_fx_routes(part, slot, next.params.size());
        }
        std::swap(chain, change->config);
        refresh_performance_controls(t);
        ++seq.revision;
    }
    prepared.ready_ = false;
    return true;
}

bool PolyphonicSession::recall_fx(const LabProject& from, const std::array<FxChain, LAB_TRACKS>& saved,
                                std::string& error) {
    auto prepared = prepare_fx_recall(from, saved, error);
    return prepared && prepared->prepare(error) && publish_fx_recall(*prepared, error);
}

std::shared_ptr<const PerformanceState> PolyphonicSession::PerformanceCapture::finish(std::string& error) {
    for (int t = 0; t < LAB_TRACKS; ++t)
        if (effects[t] && !effects[t]->save(error, &state->effects[t])) return {};
    return std::move(state);
}

PolyphonicSession::PerformanceCapture PolyphonicSession::performance_capture() {
    PerformanceCapture capture;
    capture.state = std::make_shared<PerformanceState>();
    auto& snapshot = *capture.state;
    snapshot.settings = seq.project;
    snapshot.playing = playing();
    for (int i = 0; i < LAB_TRACKS; ++i) {
        const auto& part = tracks->parts[i];
        if (!part.owner) continue;
        auto& saved = snapshot.parts[i];
        saved.plugin = part.engine.plugin_uri;
        saved.controls = part.plugin_controls;
        saved.macros = part.macros;
        for (const auto& route : part.cc_routes) if (fx_route(route)) saved.fx_routes.push_back(route);
        saved.launch = part.launch;
        saved.chain = part.use_chain;
        saved.live = track_transport.launch_state(i);
        const auto& overrides = track_overrides_[i];
        if (snapshot.playing && saved.live.active && overrides.origin == track_transport.cursor(i).origin)
            saved.overrides = overrides;
        snapshot.effects[i] = part.fx_slots;
        capture.effects[i] = fx_capture(i, 0, instrument::kTrackFxSlots);
    }
    return capture;
}

std::shared_ptr<const PerformanceState> PolyphonicSession::capture_performance(std::string& error) {
    return performance_capture().finish(error);
}

bool PolyphonicSession::restore_performance(const PerformanceState& snapshot, std::string& error,
                                            PreparedFxRecall* prepared) {
    if (prepared ? !publish_fx_recall(*prepared, error) : !recall_fx(snapshot.settings, snapshot.effects, error))
        return false;
    auto& settings = seq.project;
    if (settings.bpm != snapshot.settings.bpm) lab_tempo(&seq, snapshot.settings.bpm);
    std::array<int, LAB_TRACKS> fx_bindings;
    fx_bindings.fill(-1);
    for (int i = 0; i < LAB_TRACKS; ++i) {
        auto& track = settings.tracks[i];
        const int from = lab_track_find(&snapshot.settings, track.id);
        if (!track.id || from < 0) continue;
        const auto& saved = snapshot.settings.tracks[from];
        const auto& state = snapshot.parts[from];
        auto& part = tracks->parts[i];
        track.mute = saved.mute;
        track.solo = saved.solo;
        track.pan = saved.pan;
        if (track.level != saved.level) lab_level(&seq, i, saved.level);
        const bool same_engine = saved.engine == track.engine && part.engine.plugin_uri == state.plugin;
        if (same_engine) {
            track.lane_mutes = saved.lane_mutes;
            if (track.kind == TRACK_DRUM) {
                std::copy_n(snapshot.settings.base[lab_kit_bank(&saved)], DRUM_CONTROLS,
                    settings.base[lab_kit_bank(&track)]);
            } else if (track.engine != ENGINE_AMY || amy_patch_family(track.patch) == amy_patch_family(saved.patch)) {
                std::copy_n(snapshot.settings.synth_base[from], AMY_LEGACY_PARAMS, settings.synth_base[i]);
                std::copy_n(snapshot.settings.synth_edits[from], AMY_EDIT_PARAMS, settings.synth_edits[i]);
            }
            for (auto& control : part.plugin_controls) {
                const auto match = std::find_if(state.controls.begin(), state.controls.end(),
                    [&](const auto& stored) { return stored.symbol == control.symbol; });
                if (match != state.controls.end()) control.base = match->base;
            }
            part.macros = state.macros;
        }
        if (audio_track(i) && track.channel == saved.channel) {
            part.cc_routes.remove_if(fx_route);
            fx_bindings[i] = from;
        }
        if (part.find(state.launch)) {
            part.launch = state.launch;
            part.use_chain = state.chain && !part.chain.empty();
        }
        const auto launch = snapshot.playing ? state.live : TrackTransport::LaunchState{part.launch};
        track_transport.restore_launch(*tracks, i, launch);
        refresh_performance_controls(i);
        if (same_engine && playing() && track_transport.cursor(i).active == launch.active) {
            track_overrides_[i] = state.overrides;
            track_overrides_[i].origin = track_transport.cursor(i).origin;
        }
    }
    for (int t = 0; t < LAB_TRACKS; ++t) if (fx_bindings[t] >= 0) {
        auto& part = tracks->parts[t];
        for (const auto& route : snapshot.parts[fx_bindings[t]].fx_routes)
            if (size_t(param_of(route.address)) < part.fx_slots[slot_of(route.address)].params.size())
                part.cc_routes.set(route);
    }
    for (int i = 0; i < LAB_TRACKS; ++i)
        if (settings.tracks[i].id && !lab_sequence_audible(&settings, i)) track_transport.silence(*tracks, i);
    ++seq.revision;
    return true;
}

bool PolyphonicSession::bypass_fx_slot(int t, int slot, bool bypass, std::string* error, FxCapture* capture) {
    if (!fx_editable(t) || unsigned(slot) >= instrument::kTrackFxSlots) return false;
    auto& fx = tracks->parts[t].fx_slots[slot];
    if (fx.kind == instrument::FxKind::None) return false;
    if (fx.bypassed != bypass) {
        std::string ignored;
        if (!remember_fx_state(t, slot, slot + 1, capture, error ? *error : ignored)) return false;
        fx.bypassed = bypass;
        fx_racks_[t].bypass(slot, bypass);
        ++seq.revision;
    }
    return true;
}

bool PolyphonicSession::move_fx_slot(int t, int from, int to, std::string* error, FxCapture* capture) {
    if (!fx_editable(t) || unsigned(from) >= instrument::kTrackFxSlots || unsigned(to) >= instrument::kTrackFxSlots)
        return false;
    if (from == to) return true;
    prepare_realtime();
    auto& part = tracks->parts[t];
    const int first = std::min(from, to), last = std::max(from, to);
    std::string ignored;
    if (!remember_fx_state(t, first, last + 1, capture, error ? *error : ignored)) return false;
    const auto destination = [&](int slot) {
        if (slot == from) return to;
        return slot < first || slot > last ? slot : slot + (from < to ? -1 : 1);
    };
    auto slots = part.fx_slots.begin();
    std::rotate(slots + first, slots + (from < to ? from + 1 : from), slots + last + 1);
    for (auto& route : part.cc_routes)
        if (fx_route(route))
            route.address = uint16_t(track_fx_parameter(destination(slot_of(route.address)), param_of(route.address)));
    if (learn_track_ == part.owner && learn_address_ >= track_fx_base)
        learn_address_ = track_fx_parameter(destination(slot_of(learn_address_)), param_of(learn_address_));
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
    auto& overrides = track_overrides_[t];
    const auto previous = overrides;
    for (int slot = first; slot <= last; ++slot) for (int param = 0; param < instrument::kFxMaxParams; ++param) {
        const int from_address = track_fx_parameter(slot, param);
        const int to_address = track_fx_parameter(destination(slot), param);
        overrides.set.set(to_address, previous.set[from_address]);
        overrides.values[to_address] = previous.values[from_address];
    }
    if (playing()) track_transport.refresh(*tracks, seq.project, t, false);
    ++seq.revision;
    return true;
}

bool PolyphonicSession::reset_fx_parameter(int t, int address) {
    const auto* internal = internal_fx_parameter(t, address);
    const auto* plugin = lv2_fx_parameter(t, address);
    if (!internal && !plugin) return false;
    auto& base = tracks->parts[t].fx_slots[slot_of(address)].params[param_of(address)];
    const float initial = internal ? internal->initial : plugin->initial;
    const bool changed = base != initial;
    base = initial;
    track_overrides_[t].set.reset(address);
    return changed;
}

bool PolyphonicSession::reset_fx_slot(int t, int slot, std::string& error, FxCapture* capture) {
    if (!fx_editable(t) || !fx_slot_available(t, slot)) { error = "FX slot unavailable"; return false; }
    if (!remember_fx_state(t, slot, slot + 1, capture, error)) return false;
    const int count = tracks->parts[t].fx_slots[slot].params.size();
    bool changed = false;
    for (int param = 0; param < count; ++param) changed |= reset_fx_parameter(t, track_fx_parameter(slot, param));
    if (changed) ++seq.revision;
    return true;
}

bool PolyphonicSession::capture_fx_state(int t, FxChain& config, std::string& error) {
    return capture_fx_state(t, config, error, 0, instrument::kTrackFxSlots);
}

bool PolyphonicSession::capture_fx_state(int t, FxChain& config, std::string& error, int first, int end) {
    for (int s = first; s < end; ++s)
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
    if (!(target == binding)) { cancel_learn(t); target = binding; ++seq.revision; }
    return true;
}
int PolyphonicSession::macro_control(int t, int macro) const {
    if (unsigned(macro) >= LAB_ENCODERS || unsigned(t) >= LAB_TRACKS) return -1;
    if (tracks) {
        const auto& binding = tracks->parts[t].macros[macro];
        if (binding.source == MacroBinding::Source::Unmapped) return -1;
        if (binding.source == MacroBinding::Source::Engine)
            return unsigned(binding.param) < engine_control_count(t) && control_available(t, binding.param, true) ?
                binding.param : -1;
        if (binding.source == MacroBinding::Source::FxSlot) return fx_slot_parameter(t, binding.slot, binding.param);
    }
    if (!is_plugin(t)) return lab_encoder_parameter(&seq.project, t, macro);
    const unsigned index = bank(t) * LAB_ENCODERS + macro;
    return index < engine_control_count(t) ? int(index) : -1;
}

bool PolyphonicSession::clear_macro(int t, int macro) {
    if (!tracks || unsigned(t) >= LAB_TRACKS || !tracks->parts[t].owner || unsigned(macro) >= LAB_ENCODERS)
        return false;
    clear_cc(t, macro_control(t, macro));
    return set_macro_binding(t, macro, {MacroBinding::Source::Unmapped});
}

bool PolyphonicSession::reset_macros(int t) {
    if (!tracks || unsigned(t) >= LAB_TRACKS || !tracks->parts[t].owner) return false;
    auto& macros = tracks->parts[t].macros;
    if (macros == decltype(TrackPart::macros){}) return false;
    macros = {};
    cancel_learn(t);
    ++seq.revision;
    return true;
}

void PolyphonicSession::adjust_macro(int t, int macro, int steps) {
    const int index = macro_control(t, macro);
    if (!control_available(t, index)) return;
    const bool writing = this->writing() || track_transport.recording_points(t);
    const float start = writing ? control_value(t, index) : control_base(t, index);
    const float value = control_adjust(t, index, start, steps);
    const auto revision = seq.revision;
    if (value != start && set_control(t, index, value) && (writing || seq.revision != revision))
        history.describe("Adjust macro", "macro/" + std::to_string(seq.project.tracks[t].id) +
            "/" + std::to_string(control_address(t, index)));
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
