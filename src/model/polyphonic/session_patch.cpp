// SPDX-License-Identifier: MIT
#include "session.h"
#include "../../instrument/amy_driver.h"
#include <algorithm>
#include <cmath>

namespace model {
namespace {
bool idle(const PolyphonicSession& session, std::string& error) {
    if (!session.playing() && !session.track_transport.taking() &&
        !session.track_transport.pending_take() && !session.sample_pending()) return true;
    error = "Stop playback and finish pending work";
    return false;
}

bool sound_control(const InstrumentParameter& p) {
    return p.native_control != MIX_NATIVE_LEVEL && p.native_control != MIX_NATIVE_PAN;
}
}

struct PolyphonicSession::PatchStage::Impl {
    TrackId owner = 0;
    unsigned revision = 0;
    std::string factory_uri;
    TrackPart candidate;
    std::shared_ptr<instrument::Lv2Instance> source;
    instrument::Lv2State previous;
    PluginSlot staged;
};

PolyphonicSession::PatchStage::PatchStage() = default;
PolyphonicSession::PatchStage::~PatchStage() = default;

bool PolyphonicSession::PatchStage::prepare(std::string& error) {
    auto& p = *impl_;
    if (p.source && !p.source->failed() && !p.source->save_instrument_state(p.previous, error)) return false;
    p.staged = PolyphonicSession::prepare_plugin(p.candidate, p.factory_uri);
    if (!p.staged.instance) { error = p.staged.error; return false; }
    for (size_t i = 0; i < p.candidate.plugin_controls.size(); ++i) {
        auto& control = p.candidate.plugin_controls[i];
        const int port = p.staged.ports[i];
        if (!control.base) continue;
        if (port < 0) { error = "Preset control unavailable"; return false; }
        const auto& parameter = p.staged.instance->plugin().parameters[port];
        control.base = parameter.clamp(*control.base);
        p.staged.instance->control(port, *control.base);
    }
    return true;
}

std::string PolyphonicSession::patch_engine_id(int t) const {
    if (!tracks || t < 0 || t >= LAB_TRACKS || !tracks->parts[t].owner) return {};
    const auto& track = seq.project.tracks[t];
    return patch_engine(track.engine, track.patch, tracks->parts[t].engine.plugin_uri);
}

bool PolyphonicSession::PatchCapture::finish(std::string& error) {
    return !source || (!source->failed() && source->save_instrument_state(preset.state, error));
}

std::optional<PolyphonicSession::PatchCapture> PolyphonicSession::capture_patch(
        TrackId owner, const std::string& engine, std::string& error) const {
    if (!tracks) return {};
    const int t = lab_track_find(&seq.project, owner);
    if (engine.empty() || patch_engine_id(t) != engine) { error = "Patch target changed"; return {}; }
    PatchCapture capture;
    auto& p = capture.preset;
    p.engine = engine;
    const auto& track = seq.project.tracks[t];
    const auto& part = tracks->parts[t];
    if (is_plugin(t)) {
        if (!idle(*this, error)) return {};
        capture.source = plugins_[t].instance;
        if (!capture.source || capture.source->failed()) { error = "LV2 instrument unavailable"; return {}; }
        p.state = part.plugin_state;
        for (size_t i = 0; i < part.plugin_controls.size(); ++i)
            if (plugin_parameter(t, i)) p.base.emplace(part.plugin_controls[i].symbol, control_base(t, i));
    } else {
        p.rom = track.patch;
        p.dx7 = part.dx7_voice;
        const auto* bytes = lab_base_const(&seq.project, t);
        const auto& desc = descriptor(t);
        // Preserve unset Base values so a factory patch still uses its exact ROM defaults.
        for (unsigned i = 0; i < desc.parameter_count; ++i) {
            if (!control_available(t, i) || !sound_control(desc.parameters[i])) continue;
            const bool edited = track.engine == ENGINE_AMY && i >= AMY_LEGACY_PARAMS ?
                lab_amy_edit(&seq.project, t, i) != AMY_UNSET_EDIT : bytes[i] != 0;
            if (edited) p.base.emplace(patch_parameter(desc.parameters[i]), control_base(t, i));
        }
    }
    return capture;
}

std::optional<Dx7Voice> PolyphonicSession::export_dx7(TrackId owner, Dx7Base& base, std::string& name) const {
    const int slot = lab_track_find(&seq.project, owner);
    if (patch_engine_id(slot) != "amy-dx7") return {};
    for (int i = AMY_DX_ALGORITHM; i < AMY_PARAMS; ++i) base[i] = control_base(slot, i);
    base[AMY_PARAM_FM_FEEDBACK] = seq.project.synth_base[slot][AMY_PARAM_FM_FEEDBACK] ?
        control_base(slot, AMY_PARAM_FM_FEEDBACK) : amy_driver_rom_value(slot, AMY_PARAM_FM_FEEDBACK);
    base[AMY_PARAM_FM_ENVELOPE] = control_base(slot, AMY_PARAM_FM_ENVELOPE);
    const auto& original = tracks->parts[slot].dx7_voice;
    name = original ? dx7_name(*original) : lab_patch(seq.project.tracks[slot].patch)->name;
    return original;
}

bool PolyphonicSession::recall_native_patch(TrackId owner, const PatchPreset& preset, std::string& error) {
    if (!tracks || !idle(*this, error)) return false;
    const int t = lab_track_find(&seq.project, owner);
    if (patch_engine_id(t) != preset.engine || preset.engine.empty() || is_plugin(t)) {
        error = "Patch target changed";
        return false;
    }
    auto& settings = seq.project;
    auto& track = settings.tracks[t];
    const auto& desc = descriptor(t);
    const auto* rom = std::find_if(desc.patches, desc.patches + desc.patch_count,
        [&](const auto& patch) { return patch.id == preset.rom; });
    if (rom == desc.patches + desc.patch_count || patch_engine(track.engine, rom->id, {}) != preset.engine) {
        error = "Patch ROM unavailable";
        return false;
    }
    std::vector<std::pair<int, int>> base;
    base.reserve(preset.base.size());
    for (unsigned i = 0; i < desc.parameter_count; ++i) {
        const auto& parameter = desc.parameters[i];
        if (!sound_control(parameter) || (track.engine == ENGINE_AMY && !amy_parameter_available(rom->id, i))) continue;
        const auto value = preset.base.find(patch_parameter(parameter));
        if (value == preset.base.end()) continue;
        if (!std::isfinite(value->second) || value->second < parameter.minimum || value->second > parameter.maximum ||
            std::trunc(value->second) != value->second) { error = "Invalid Base parameter"; return false; }
        base.emplace_back(i, int(value->second));
    }
    if (base.size() != preset.base.size()) { error = "Unknown Base parameter"; return false; }
    const auto previous_revision = seq.revision;
    if (track.engine == ENGINE_AMY && track.patch != rom->id) {
        const auto bank = settings.synth_controls[t].bank;
        if (!lab_change_patch(&seq, t, rom->id)) { error = "AMY voice allocation unavailable"; return false; }
        settings.synth_controls[t].bank = bank;
    } else {
        release_engine_auditions(t);
        if (track.kind == TRACK_DRUM) track.patch = rom->id;
    }
    auto* bytes = track.kind == TRACK_DRUM ? settings.base[lab_kit_bank(&track)] : settings.synth_base[t];
    for (unsigned i = 0; i < desc.parameter_count; ++i) {
        if (!sound_control(desc.parameters[i])) continue;
        if (track.engine == ENGINE_AMY && i >= AMY_LEGACY_PARAMS)
            settings.synth_edits[t][i - AMY_LEGACY_PARAMS] = 0;
        else bytes[i] = 0;
        track_overrides_[t].set.reset(i);
    }
    for (const auto& [index, value] : base) set_parameter(t, index, value);
    tracks->parts[t].dx7_voice = preset.dx7;
    live_[t].fill(-1);
    parameters_[t].step = -2;
    seq.revision = previous_revision + 1;
    history.describe("Recall patch");
    return true;
}

bool PolyphonicSession::begin_patch_stage(TrackId owner, PatchPreset preset, const std::string& factory_uri,
                                           PatchStage& stage, std::string& error) const {
    if (!tracks || !idle(*this, error)) return false;
    const int t = lab_track_find(&seq.project, owner);
    if (patch_engine_id(t) != preset.engine || preset.engine.empty() || !is_plugin(t)) {
        error = "Patch target changed";
        return false;
    }
    size_t assets = 0;
    if (!valid_lv2_state(preset.state, assets)) { error = "Invalid LV2 state"; return false; }
    const auto& part = tracks->parts[t];
    auto impl = std::make_unique<PatchStage::Impl>();
    impl->owner = owner;
    impl->revision = seq.revision;
    impl->factory_uri = factory_uri;
    impl->candidate.engine = part.engine;
    impl->candidate.plugin_controls = part.plugin_controls;
    impl->candidate.plugin_state = std::move(preset.state);
    size_t mapped = 0;
    for (auto& control : impl->candidate.plugin_controls) {
        const auto found = preset.base.find(control.symbol);
        control.base.reset();
        if (found != preset.base.end()) { control.base = found->second; ++mapped; }
    }
    if (mapped != preset.base.size()) { error = "Preset control unavailable"; return false; }
    impl->source = plugins_[t].instance;
    impl->previous = part.plugin_state;
    stage.impl_ = std::move(impl);
    return true;
}

bool PolyphonicSession::commit_patch_stage(PatchStage& stage, std::string& error) {
    auto& p = *stage.impl_;
    if (!tracks || !idle(*this, error)) return false;
    const int t = lab_track_find(&seq.project, p.owner);
    if (t < 0 || !p.staged.instance || p.staged.instance->failed() || p.revision != seq.revision ||
        !is_plugin(t) || plugins_[t].instance != p.source) { error = "Patch target changed or unavailable"; return false; }
    size_t assets = 0;
    const auto add_assets = [&](const auto& state) {
        for (const auto& asset : state.assets) assets += asset.bytes.size();
    };
    for (int slot = 0; slot < LAB_TRACKS; ++slot) {
        const auto& part = tracks->parts[slot];
        if (slot != t) add_assets(part.plugin_state);
        for (const auto& fx : part.fx_slots) add_assets(fx.lv2_state);
    }
    if (!valid_lv2_state(p.candidate.plugin_state, assets)) { error = "Project asset limit"; return false; }
    history.save_plugin_state(t, p.previous);
    release_engine_auditions(t);
    auto& part = tracks->parts[t];
    std::swap(part.plugin_controls, p.candidate.plugin_controls);
    std::swap(part.plugin_state, p.candidate.plugin_state);
    std::swap(plugins_[t], p.staged);
    for (int i = 0; i < track_engine_parameters_max; ++i) track_overrides_[t].set.reset(i);
    parameters_[t] = {};
    if (sample_status_slot_ == t) sample_status_.clear();
    ++seq.revision;
    history.describe("Recall patch");
    return true;
}
}
