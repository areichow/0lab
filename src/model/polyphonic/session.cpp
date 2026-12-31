// SPDX-License-Identifier: MIT
#include "session.h"
#include "../../platform/performance_trace.h"
#include "../../instrument/amy_driver.h"
#include <algorithm>
#include <filesystem>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <thread>
#include <utility>
#include <sstream>
#include <iomanip>
#include <fstream>

namespace model {

struct PolyphonicSession::SampleStage::Impl {
    int slot = -1;
    TrackId owner = 0;
    std::string uri;
    TrackPart candidate;
    std::filesystem::path path;
    std::vector<uint8_t> bytes;
    PluginSlot staged;
    instrument::Lv2State state;
    std::chrono::steady_clock::time_point poll_at;
    std::chrono::steady_clock::time_point deadline;
    bool ready = false;
};

PolyphonicSession::SampleStage::SampleStage() = default;
PolyphonicSession::SampleStage::~SampleStage() = default;
PolyphonicSession::SampleStage::SampleStage(SampleStage&&) noexcept = default;
PolyphonicSession::SampleStage& PolyphonicSession::SampleStage::operator=(SampleStage&&) noexcept = default;

bool PolyphonicSession::SampleStage::prepare(std::string& error) {
    error.clear();
    if (!impl_) { error = "Sample stage unavailable"; return false; }
    // Runs on the main thread completely outside Pattern::mutex_.
    auto staged = PolyphonicSession::prepare_plugin(impl_->candidate);
    if (!staged.instance) { error = std::move(staged.error); return false; }
    if (!staged.instance->sample(impl_->path, error)) return false;
    impl_->staged = std::move(staged);
    impl_->poll_at = std::chrono::steady_clock::now();
    impl_->deadline = impl_->poll_at + std::chrono::seconds(5);
    return true;
}

PolyphonicSession::SampleStage::Poll PolyphonicSession::SampleStage::poll() {
    if (!impl_ || !impl_->staged.instance) return Poll::Failed;
    const auto now = std::chrono::steady_clock::now();
    if (now < impl_->poll_at) return Poll::Pending;
    impl_->poll_at = now + std::chrono::milliseconds(50);
    auto& instance = *impl_->staged.instance;
    float left[PHRASE_BLOCK], right[PHRASE_BLOCK];
    instance.run(left, right, {});
    instrument::Lv2State state;
    std::string error;
    const bool saved = instance.save(state, error);
    if (saved && std::any_of(state.assets.begin(), state.assets.end(), [&](const auto& asset) {
        return asset.bytes == impl_->bytes;
    })) {
        impl_->state = std::move(state);
        impl_->ready = true;
        return Poll::Ready;
    }
    if (!instance.failed() && now < impl_->deadline &&
        (saved || error.find("pending") != std::string::npos)) {
        return Poll::Pending;
    }
    return Poll::Failed;
}

struct PolyphonicSession::RetiredResources::Impl {
    std::vector<PluginSlot> plugins;
};

PolyphonicSession::RetiredResources::RetiredResources() = default;
PolyphonicSession::RetiredResources::~RetiredResources() = default;
PolyphonicSession::RetiredResources::RetiredResources(RetiredResources&&) noexcept = default;
PolyphonicSession::RetiredResources& PolyphonicSession::RetiredResources::operator=(RetiredResources&&) noexcept = default;

void PolyphonicSession::take_retired(RetiredResources& out) {
    if (!retired_) return;
    out.impl_ = std::move(retired_);
}

PolyphonicSession::PolyphonicSession(std::unique_ptr<instrument::Instrument> instrument,
                                     platform::MidiMonitorLog* monitor)
    : midi_monitor_(monitor), engine_(std::move(instrument)) {}

PolyphonicSession::~PolyphonicSession() {
    sample_stage_.reset();
    retired_.reset();
}

bool PolyphonicSession::prepare() {
    if (!engine_->prepare(44100)) return false;
    if (!prepare_kit(0, ENGINE_6W6)) return false;
    lab_init(&seq, output, this);
    seq.drum_control = output;
    seq.midi_cc = midi_cc;
    seq.transport_output = transport_output;
    seq.can_allocate = [](void* context, int track, int patch, int voices) {
        return static_cast<PolyphonicSession*>(context)->engine_->can_allocate(track, patch, voices);
    };
    seq.prepare_kit = [](void* context, int instance, EngineId engine) {
        return static_cast<PolyphonicSession*>(context)->prepare_kit(instance, engine);
    };
    clear_live();
    return true;
}

bool PolyphonicSession::prepare_kit(int instance, EngineId engine) {
    const int index = instance * DRUM_KITS + drum_index(engine);
    if (drums_[index]) return true;
    auto kit = instrument::make_drum(engine);
    if (!kit || !kit->prepare(44100)) return false;
    drums_[index] = std::move(kit);
    applied_[index].fill(-1);
    return true;
}

void PolyphonicSession::discard_inactive_kits() {
    std::array<bool, LAB_KIT_BANKS> active{};
    for (const auto& track : seq.project.tracks)
        if (track.kind == TRACK_DRUM) active[lab_kit_bank(&track)] = true;
    for (int k = 0; k < LAB_KIT_BANKS; ++k) {
        if (active[k]) continue;
        drums_[k].reset();
        tempo_[k] = 0;
        drum_mutes_[k] = UINT32_MAX;
    }
}

bool PolyphonicSession::delete_track(int slot) {
    if (slot < 0 || slot >= LAB_TRACKS) return false;
    if (tracks && (playing() || track_transport.taking() || track_transport.pending_take())) return false;
    if (tracks) track_transport.panic(*tracks);
    const auto owner = seq.project.tracks[slot].id;
    if (!lab_delete_track(&seq, slot)) return false;
    if (learn_track_ == owner) {
        learn_track_ = 0;
        learn_conflict_ = {};
    }
    if (tracks) tracks->erase(slot);
    plugins_[slot] = {};
    fx_racks_[slot] = {};
    discard_inactive_kits();
    return true;
}

bool PolyphonicSession::change_kit(int slot, EngineId kit) {
    if (!lab_change_engine(&seq, slot, kit)) return false;
    if (tracks) tracks->parts[slot].pcm_active = kit == ENGINE_PCM;
    if (tracks && kit == ENGINE_PCM && !tracks->parts[slot].pcm)
        tracks->parts[slot].pcm = std::make_shared<instrument::PcmKit>();
    discard_inactive_kits();
    return true;
}

bool PolyphonicSession::change_track_patch(int t, int patch, bool discard) {
    if (!tracks) return lab_change_patch(&seq, t, patch);
    if (playing() || track_transport.taking() || track_transport.pending_take() || sample_pending()) return false;
    auto& part = tracks->parts[t];
    const auto incompatible = [&](const TrackPoint& point) {
        return point.parameter < track_engine_parameters_max && !amy_parameter_available(patch, point.parameter);
    };
    if (!discard && std::any_of(part.patterns.begin(), part.patterns.end(), [&](const auto& pattern) {
        return std::any_of(pattern.points.begin(), pattern.points.end(), incompatible);
    })) return false;
    if (!lab_change_patch(&seq, t, patch)) return false;
    part.dx7_voice.reset();
    if (learn_track_ == seq.project.tracks[t].id) {
        learn_track_ = 0;
        learn_conflict_ = {};
        parameter_status_ = "";
    }
    part.cc_routes.remove_if([&](const CcRoute& route) {
        return route.address < track_engine_parameters_max && !amy_parameter_available(patch, route.address);
    });
    for (auto& pattern : part.patterns) {
        pattern.points.erase(std::remove_if(pattern.points.begin(), pattern.points.end(), incompatible), pattern.points.end());
        pattern.prepare();
    }
    return true;
}

instrument::Instrument& PolyphonicSession::active_drum(int track) {
    return *drums_[lab_kit_bank(&seq.project.tracks[track])];
}

void PolyphonicSession::track_automation(void* context, int slot, int address, float value) {
    auto& self = *static_cast<PolyphonicSession*>(context);
    const auto& track = self.seq.project.tracks[slot];
    if (self.midi_monitor_) self.midi_monitor_->automation(track.id, track.channel, address, value);
}

void PolyphonicSession::track_audio_launch(void* context, int slot, PatternId id, bool relaunch) {
    auto& self = *static_cast<PolyphonicSession*>(context);
    if (!self.tracks || slot < 0 || slot >= LAB_TRACKS) return;
    if (!id) {
        self.audio_streams_.stop(slot);
        return;
    }
    if (!relaunch && self.audio_streams_.active(slot)) return;
    const auto* pat = self.tracks->parts[slot].find(id);
    if (!pat || pat->audio.path.empty()) {
        self.audio_streams_.stop(slot);
        return;
    }
    const auto update_stretch = [&](int s, const PatternAudio& a) {
        const float tempo_ratio = (a.stretch_mode != AudioStretchMode::Free && a.source_bpm > 0.0f && self.seq.project.bpm > 0)
            ? float(double(self.seq.project.bpm) / double(a.source_bpm)) : 1.0f;
        const float pitch_ratio = float(std::pow(2.0, double(self.tracks->parts[s].transpose) / 12.0));
        self.audio_streams_.set_stretch_params(s, tempo_ratio, pitch_ratio, a.stretch_mode);
    };
    update_stretch(slot, pat->audio);
    AudioStreamSpec spec{pat->id, pat->audio.path, pat->audio.start_frame, pat->audio.end_frame,
                         pat->audio.loop_start, pat->audio.loop_end, pat->audio.loop};
    self.audio_streams_.launch(slot, spec);
}

void PolyphonicSession::prepare_audio_standby() {
    if (!tracks) return;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const auto& part = tracks->parts[t];
        if (!part.owner || part.engine.type != TrackType::Audio) continue;
        audio_streams_.ensure_slot(t);
        const auto info = resolve_start_pattern(*tracks, t, 0);
        const auto* pat = info.start_pattern ? part.find(info.start_pattern) : nullptr;
        if (pat && !pat->audio.path.empty()) {
            const float tempo_ratio = (pat->audio.stretch_mode != AudioStretchMode::Free && pat->audio.source_bpm > 0.0f && seq.project.bpm > 0)
                ? float(double(seq.project.bpm) / double(pat->audio.source_bpm)) : 1.0f;
            const float pitch_ratio = float(std::pow(2.0, double(part.transpose) / 12.0));
            audio_streams_.set_stretch_params(t, tempo_ratio, pitch_ratio, pat->audio.stretch_mode);
            AudioStreamSpec spec{pat->id, pat->audio.path, pat->audio.start_frame, pat->audio.end_frame,
                                 pat->audio.loop_start, pat->audio.loop_end, pat->audio.loop};
            audio_streams_.prepare_standby(t, spec);
        }
    }
}

void PolyphonicSession::prepare_audio_transitions() {
    if (!tracks || !playing()) return;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const auto& part = tracks->parts[t];
        if (!part.owner || part.engine.type != TrackType::Audio) continue;
        const auto& cur = track_transport.cursor(t);
        PatternId next_id = 0;
        if (cur.queued) {
            next_id = cur.queued;
        } else if (tracks->song && track_transport.section() >= 0 && !tracks->sections.empty()) {
            const int sec_idx = track_transport.section();
            const auto& sec = tracks->sections[sec_idx];
            const uint64_t sec_end = track_transport.section_start() + uint64_t(sec.steps) * LAB_STEP;
            if (sec_end > seq.position && (sec_end - seq.position) <= double(LAB_BAR)) {
                const int next_sec = (sec_idx + 1 < int(tracks->sections.size())) ? (sec_idx + 1) :
                                     (tracks->loop ? 0 : -1);
                if (next_sec >= 0) {
                    for (const auto& a : tracks->sections[next_sec].assignments) {
                        if (a.track == part.owner) {
                            if (a.mode == SectionMode::Pattern) next_id = a.pattern;
                            else if (a.mode == SectionMode::Chain && !part.chain.empty()) next_id = part.chain.front().pattern;
                            break;
                        }
                    }
                }
            }
        }
        if (next_id) {
            if (const auto* pat = part.find(next_id); pat && !pat->audio.path.empty()) {
                AudioStreamSpec spec{pat->id, pat->audio.path, pat->audio.start_frame, pat->audio.end_frame,
                                     pat->audio.loop_start, pat->audio.loop_end, pat->audio.loop};
                audio_streams_.prepare_standby(t, spec);
            }
        }
    }
}

void PolyphonicSession::track_output(void* context, LabSound event, int t, int item, int velocity) {
    auto& self = *static_cast<PolyphonicSession*>(context);
    const auto& target = self.seq.project.tracks[t];
    // Wire output is logged by the I/O worker after a complete message is sent.
    if (self.sequence_dispatch_ && self.midi_monitor_ && (target.engine != ENGINE_MIDI || self.is_plugin(t))) {
        const int kind = event == LAB_ATTACK ? 0x90 : event == LAB_RELEASE ? 0x80 : event == LAB_CC ? 0xb0 : 0;
        if (kind) self.midi_monitor_->sequence(target.id, kind | (target.channel - 1), item, velocity);
    }
    if (self.is_plugin(t)) {
        auto& plugin = self.plugins_[t].instance;
        if (!plugin) return;
        if (event == LAB_PARAMETERS || event == LAB_ATTACK)
            self.parameters(t, self.track_transport.cursor(t).step);
        if (event == LAB_ATTACK) self.activity_until_[t] = self.frame_ + 6615;
        if (event == LAB_ATTACK || event == LAB_RELEASE) plugin->note(item, velocity);
        if (event == LAB_CC) plugin->cc(item, velocity);
        return;
    }
    if (event == LAB_DRUM_MIDI_ON || event == LAB_DRUM_MIDI_OFF) {
        const int lane = instrument_voice(&self.descriptor(t), item);
        if (lane >= 0 && (event == LAB_DRUM_MIDI_OFF ||
                          !(self.seq.project.tracks[t].lane_mutes & (1u << drum_lane(item)))))
            self.drum_midi_event(t, lane, velocity);
        return;
    }
    if (event == LAB_ATTACK) {
        const auto& track = self.seq.project.tracks[t];
        if (track.kind == TRACK_DRUM) {
            const int lane = drum_lane(item);
            if (lane < 0 || (track.lane_mutes & (1u << lane)) ||
                instrument_voice(lab_descriptor(&self.seq.project, t), item) < 0) return;
        }
        self.parameters(t, self.track_transport.cursor(t).step);
    }
    output(context, event, t, item, velocity);
}

void PolyphonicSession::output(void* context, LabSound event, int track, int item, int velocity) {
    auto& session = *static_cast<PolyphonicSession*>(context);
    const auto& target = session.seq.project.tracks[track];
    if (target.engine == ENGINE_MIDI) {
        session.external_event(event, track, item, velocity);
        return;
    }
    const bool drum = target.kind == TRACK_DRUM;
    auto& engine = drum ? session.active_drum(track) : *session.engine_;
    switch (event) {
        case LAB_ATTACK:
            session.activity_until_[track] = session.frame_ + 6615;
            if (target.engine == ENGINE_PCM && session.tracks)
                engine.samples(session.tracks->parts[track].pcm.get());
            engine.note_on(track, item, velocity);
            break;
        case LAB_PANIC: engine.release(track); break;
        case LAB_RELEASE: engine.note_off(track, item); break;
        case LAB_PATCH:
            if (session.tracks) session.release_engine_auditions(track);
            engine.allocate(track, item, velocity);
            session.parameters_[track].step = -2;
            session.parameters_[track].level = -1;
            session.synth_applied_[track].fill(INT_MAX);
            session.live_[track].fill(-1);
            break;
        case LAB_LEVEL:
            engine.level(track, item);
            session.parameters_[track].level = item;
            break;
        case LAB_PARAMETERS: session.parameters(track, item); break;
        case LAB_DRUM_RESET:
            engine.release(track);
            session.parameters_[track].step = -2;
            session.live_[track].fill(-1);
            break;
        case LAB_FREE:
            if (drum) {
                const int first = target.kit_slot * DRUM_KITS;
                for (int k = first; k < first + DRUM_KITS; ++k) {
                    session.tempo_[k] = 0;
                    session.drum_mutes_[k] = UINT32_MAX;
                }
            } else engine.unallocate(track);
            session.parameters_[track] = ParameterState{};
            session.activity_until_[track] = 0;
            session.live_[track].fill(-1);
            break;
    }
}

void PolyphonicSession::parameters(int t, int step) {
    const auto& track = seq.project.tracks[t];
    if (!track.id) return;
    const auto& pattern = seq.project.patterns[seq.sound];
    auto& state = parameters_[t];
    auto& cursor = track_transport.cursor(t);
    const bool independent = track_mode();
    if ((!independent || !cursor.automation_dirty) && state.step == step && state.engine == track.engine && state.pattern == seq.sound &&
        state.revision == seq.revision) return;
    state.step = step;
    state.engine = track.engine;
    state.pattern = seq.sound;
    state.revision = seq.revision;
    if (independent) apply_fx_parameters(t);
    if (is_plugin(t)) {
        cursor.automation_dirty = false;
        auto& runtime = plugins_[t];
        if (!runtime.instance) return;
        for (unsigned i = 0; i < runtime.ports.size(); ++i) if (runtime.ports[i] >= 0)
            runtime.instance->control(runtime.ports[i], control_value(t, i));
        return;
    }
    int values[DRUM_CONTROLS];
    const auto evaluate = [&](const LabKit& lane, const uint8_t* base, unsigned count, int position) {
        if (!independent) { lab_automation_values(&lane, base, count, position, values); return; }
        for (unsigned i = 0; i < count; ++i)
            values[i] = track_override(t, i) ? int(track_overrides_[t].values[i]) :
                position >= 0 && cursor.has_automation[i] ? int(cursor.automation[i]) : int(base[i]) - 1;
    };
    cursor.automation_dirty = false;
    if (track.engine == ENGINE_MIDI) {
        const auto channel = track.send_channel - 1;
        if (sent_program_[t] != track.program) send_program(t);
        const int external_step = lab_sequence_audible(&seq.project, t) ? step : -1;
        evaluate(pattern.levels[t], seq.project.synth_base[t], LAB_MIDI_CCS, external_step);
        for (int i = 0; i < LAB_MIDI_CCS; ++i) {
            if (!independent && overridden(t, i)) values[i] = live_[t][i];
            if (values[i] < 0 && sent_cc_[t][i] < 0) continue;
            const int value = std::max(0, values[i]);
            if (value == sent_cc_[t][i]) continue;
            midi_output(track.output, track.id, frame_, 0xb0 | channel, track.send_cc[i], value);
            sent_cc_[t][i] = value;
        }
        return;
    }
    if (track.kind != TRACK_DRUM) {
        evaluate(pattern.levels[t], seq.project.synth_base[t], AMY_LEGACY_PARAMS, step);
        if (live_pattern_ == seq.sound && live_cycle_ == seq.cycle && seq.playing)
            for (int i = 0; i < AMY_LEGACY_PARAMS; ++i)
                if (live_[t][i] >= 0) values[i] = live_[t][i];
        const int level = values[0] < 0 ? track.level : values[0];
        if (state.level != level) engine_->level(t, level);
        state.level = level;
        for (int i = 1; i < AMY_LEGACY_PARAMS; ++i) {
            if (!amy_parameter_available(track.patch, i)) continue;
            const int value = amy_parameter_wide(i)
                ? (independent && track_override(t, i) ? int(track_overrides_[t].values[i])
                    : independent && step >= 0 && cursor.has_automation[i] ? int(cursor.automation[i])
                    : lab_amy_edit(&seq.project, t, i))
                : (i == AMY_PARAM_PAN && values[i] < 0 ? track.pan + 50 : values[i]);
            if (value == synth_applied_[t][i]) continue;
            engine_->parameter(t, i, value);
            synth_applied_[t][i] = value;
        }
        if (independent) {
            const auto family = amy_patch_family(track.patch);
            const int first = family == AMY_FAMILY_DX7 ? AMY_DX_ALGORITHM : AMY_JUNO_RANGE;
            const int last = family == AMY_FAMILY_PIANO ? first :
                family == AMY_FAMILY_DX7 ? AMY_PARAMS : AMY_DX_ALGORITHM;
            for (int i = first; i < last; ++i) {
                if (!amy_parameter_available(track.patch, i)) continue;
                const int value = track_override(t, i) ? int(track_overrides_[t].values[i]) :
                    step >= 0 && cursor.has_automation[i] ? int(cursor.automation[i]) : lab_amy_edit(&seq.project, t, i);
                if (value == synth_applied_[t][i]) continue;
                engine_->parameter(t, i, value);
                synth_applied_[t][i] = value;
            }
        }
        return;
    }
    auto& drum = active_drum(t);

    const int index = lab_kit_bank(&track);
    if (tempo_[index] != seq.project.bpm) {
        tempo_[index] = seq.project.bpm;
        drum.tempo(tempo_[index]);
    }
    if (drum_mutes_[index] != track.lane_mutes) {
        drum_mutes_[index] = track.lane_mutes;
        drum.mute_lanes(drum_mutes_[index]);
    }
    const auto count = drum.descriptor().parameter_count;
    auto& applied = applied_[index];
    evaluate(pattern.kits[index], seq.project.base[index], count, step);
    for (unsigned i = 0; i < count; ++i) {
        if (!independent && overridden(t, i)) values[i] = live_[t][i];
        const auto native = drum.descriptor().parameters[i].native_control;
        if (native == MIX_NATIVE_LEVEL) { state.level = values[i] < 0 ? track.level : values[i]; continue; }
        if (native == MIX_NATIVE_PAN) { state.pan = values[i] < 0 ? track.pan + 50 : values[i]; continue; }
        if (values[i] == applied[i]) continue;
        drum.set(i, values[i]);
        applied[i] = values[i];
    }
}

bool PolyphonicSession::automated(int t, int index) const {
    if (tracks) {
        const int address = control_address(t, index);
        return playing() && address >= 0 && control_available(t, index) &&
            !track_override(t, address) && track_transport.cursor(t).has_automation[address];
    }
    if (!seq.playing || overridden(t, index)) return false;
    const auto& lane = *lab_parameter_lane_const(&seq.project, t, seq.sound);
    const int step = lab_playing_step(&seq, t);
    for (int i = 0; i < lane.count; ++i)
        if (lane.events[i].parameter == index && lane.events[i].step <= step) return true;
    return false;
}

int PolyphonicSession::parameter_value(int t, int index) const {
    if (tracks) return int(control_value(t, index));
    int value = lab_parameter_base(&seq.project, t, index);
    if (overridden(t, index)) return live_[t][index];
    if (!seq.playing) return value;
    const auto& lane = *lab_parameter_lane_const(&seq.project, t, seq.sound);
    const int step = lab_playing_step(&seq, t);
    int latest = -1;
    for (int i = 0; i < lane.count; ++i) {
        const auto& point = lane.events[i];
        if (point.parameter != index || point.step <= latest || point.step > step) continue;
        latest = point.step;
        value = point.value;
    }
    return value;
}

bool PolyphonicSession::set_parameter(int t, int index, int value) {
    auto& p = seq.project;
    if (!lab_parameter_available(&p, t, index) ||
        (!tracks && p.tracks[t].engine == ENGINE_AMY && index >= AMY_LEGACY_PARAMS)) return false;
    const auto& control = descriptor(t).parameters[index];
    value = lab_clamp(value, control.minimum, control.maximum);
    if (!tracks && write_automation_) {
        if (!seq.playing) { parameter_status_ = "Play before writing"; return false; }
        if (!control.automatable) { parameter_status_ = "Control cannot be automated"; return false; }
        const int step = lab_playing_step(&seq, t);
        if (parameter_value(t, index) == value) return true;
        if (!lab_automation_set(lab_parameter_lane(&p, t, seq.sound), index, step, value)) {
            parameter_status_ = "Automation full";
            return false;
        }
        ++seq.revision;
        parameter_status_ = "Writing automation";
        return true;
    }
    if (!tracks && parameter_value(t, index) == value) return true;
    if (!tracks && seq.playing && control.automatable) {
        live_pattern_ = seq.sound;
        live_cycle_ = seq.cycle;
        live_[t][index] = value;
        parameters_[t].step = -2;
    }
    if (control.native_control == MIX_NATIVE_PAN) {
        if (p.tracks[t].pan != value - 50) { p.tracks[t].pan = value - 50; ++seq.revision; }
        return true;
    }
    if (control.native_control == MIX_NATIVE_LEVEL) {
        if (p.tracks[t].level != value) lab_level(&seq, t, value);
        return true;
    }
    if (p.tracks[t].engine == ENGINE_AMY && amy_parameter_wide(index)) {
        auto& stored = p.synth_edits[t][index];
        const auto encoded = uint32_t(value - control.minimum + 1);
        if (stored != encoded) { stored = encoded; ++seq.revision; }
        return true;
    }
    auto& base = p.tracks[t].kind == TRACK_DRUM ? p.base[lab_kit_bank(&p.tracks[t])][index] : p.synth_base[t][index];
    if (base != value + 1) {
        base = value + 1;
        ++seq.revision;
    }
    return true;
}

void PolyphonicSession::reset_parameters(int t, int index) {
    const int address = control_address(t, index);
    if (address < 0) return;
    if (address >= track_fx_base) {
        if (reset_fx_parameter(t, address)) ++seq.revision;
        return;
    }
    if (is_plugin(t)) {
        if (!plugin_parameter(t, index)) return;
        auto& control = tracks->parts[t].plugin_controls[index];
        control.base.reset();
        track_overrides_[t].set.reset(index);
        parameters_[t].step = -2;
        ++seq.revision;
        return;
    }
    auto& p = seq.project;
    live_[t].fill(-1);
    parameters_[t].step = -2;
    if (tracks) track_overrides_[t].set.reset(index);
    if (p.tracks[t].kind == TRACK_DRUM) p.base[lab_kit_bank(&p.tracks[t])][index] = 0;
    else if (p.tracks[t].engine == ENGINE_AMY && amy_parameter_wide(index)) p.synth_edits[t][index] = 0;
    else if (tracks) p.synth_base[t][index] = 0;
    else {
        if (std::none_of(std::begin(p.synth_base[t]), std::end(p.synth_base[t]), [](auto value) { return value; }) &&
            std::none_of(std::begin(p.synth_edits[t]), std::end(p.synth_edits[t]), [](auto value) { return value; })) return;
        std::fill_n(p.synth_base[t], AMY_LEGACY_PARAMS, 0);
        std::fill_n(p.synth_edits[t], AMY_PARAMS, 0);
    }
    ++seq.revision;
}

bool PolyphonicSession::restore_native_base(const LabProject& saved, TrackId owner, const std::vector<int>& controls) {
    const int t = lab_track_find(&seq.project, owner);
    const int source = lab_track_find(&saved, owner);
    if (t < 0 || source < 0 || is_plugin(t)) return false;
    auto& track = seq.project.tracks[t];
    const auto& old = saved.tracks[source];
    if (track.engine != old.engine || track.patch != old.patch || track.engine == ENGINE_MIDI) return false;
    auto* bases = track.kind == TRACK_DRUM ? seq.project.base[lab_kit_bank(&track)] : seq.project.synth_base[t];
    const auto* values = lab_base_const(&saved, source);
    if (std::any_of(controls.begin(), controls.end(), [&](int i) {
        return unsigned(i) >= descriptor(t).parameter_count;
    })) return false;
    for (const int index : controls) {
        const auto control = descriptor(t).parameters[index].native_control;
        if (control == MIX_NATIVE_LEVEL) lab_level(&seq, t, old.level);
        else if (control == MIX_NATIVE_PAN) track.pan = old.pan;
        else if (track.engine == ENGINE_AMY && amy_parameter_wide(index))
            seq.project.synth_edits[t][index] = saved.synth_edits[source][index];
        else bases[index] = values[index];
        track_overrides_[t].set.reset(index);
    }
    parameters_[t].step = -2;
    ++seq.revision;
    return true;
}

bool PolyphonicSession::restore_live_project(const LabProject& saved, TrackProject project,
                                             std::string& error, PreparedFxRecall* prepared, bool midi_import) {
    auto& settings = seq.project;
    if (tracks->song != project.song || track_transport.section() >= int(project.sections.size())) {
        error = "Stop before changing the current song structure";
        return false;
    }
    std::bitset<LAB_TRACKS> changed_slots;
    for (int slot = 0; slot < LAB_TRACKS; ++slot) {
        const auto& before = settings.tracks[slot];
        const auto& after = saved.tracks[slot];
        // Only an import history entry can add or remove inactive-engine MIDI slots live.
        if (midi_import && ((!before.id && after.id && after.engine == ENGINE_MIDI) ||
                            (!after.id && before.id && before.engine == ENGINE_MIDI))) {
            changed_slots.set(slot);
            continue;
        }
        const auto& old = tracks->parts[slot];
        const auto& next = project.parts[slot];
        if (before.id != after.id || before.engine != after.engine || before.patch != after.patch ||
            before.voices != after.voices || before.kit_slot != after.kit_slot ||
            old.engine.type != next.engine.type ||
            old.engine.plugin_uri != next.engine.plugin_uri || !(old.plugin_state == next.plugin_state)) {
            error = "Stop before restoring tracks or instruments";
            return false;
        }
    }
    if (!midi_import || prepared) project.prepare();
    if (prepared) {
        if (!publish_fx_recall(*prepared, error)) return false;
    } else if (!midi_import) {
        std::array<FxChain, LAB_TRACKS> chains;
        for (int slot = 0; slot < LAB_TRACKS; ++slot) chains[slot] = project.parts[slot].fx_slots;
        if (!recall_fx(saved, chains, error)) return false;
    }
    std::bitset<LAB_TRACKS> refresh_gates;
    for (int slot = 0; slot < LAB_TRACKS; ++slot) {
        const auto& before = settings.tracks[slot];
        if (changed_slots[slot]) {
            if (before.id) {
                track_transport.silence(*tracks, slot);
                finish_play_dubs(before.id);
                track_transport.release_track_source(*tracks, slot, TrackTransport::Keyboard);
                track_transport.release_track_source(*tracks, slot, TrackTransport::Midi);
                lab_panic_track(&seq, slot);
            }
            seq.playback[slot] = {};
            seq.effective[slot] = saved.tracks[slot].swing ? saved.tracks[slot].swing : saved.swing;
            drum_input_held_[slot].fill(0);
            track_overrides_[slot].set.reset();
            reset_external_parameters(slot);
            parameters_[slot].step = -2;
            continue;
        }
        if (!before.id) continue;
        const auto& after = saved.tracks[slot];
        const auto& old = tracks->parts[slot];
        auto& next = project.parts[slot];
        if (next.find(old.selected)) next.selected = old.selected;
        const bool output_changed = std::strcmp(before.output, after.output) ||
            before.send_channel != after.send_channel || old.drum_route.port != next.drum_route.port ||
            old.drum_route.channel != next.drum_route.channel || old.drum_route.notes != next.drum_route.notes;
        const bool input_changed = before.channel != after.channel || before.monitor != after.monitor ||
            old.drum_input != next.drum_input;
        const bool plugin_base_changed = !std::equal(old.plugin_controls.begin(), old.plugin_controls.end(),
            next.plugin_controls.begin(), next.plugin_controls.end(), [](const auto& a, const auto& b) {
                return a.symbol == b.symbol && a.base == b.base;
            });
        const bool native_base_changed = before.kind == TRACK_DRUM ? old.pcm != next.pcm ||
            std::memcmp(settings.base[lab_kit_bank(&before)], saved.base[lab_kit_bank(&after)], DRUM_CONTROLS) != 0 :
            std::memcmp(settings.synth_base[slot], saved.synth_base[slot], sizeof settings.synth_base[slot]) != 0 ||
            std::memcmp(settings.synth_edits[slot], saved.synth_edits[slot], sizeof settings.synth_edits[slot]) != 0;
        if (plugin_base_changed || native_base_changed || before.level != after.level || before.pan != after.pan)
            track_overrides_[slot].set.reset();
        if (output_changed || old.voice != next.voice) {
            track_transport.silence(*tracks, slot);
            finish_play_dubs(old.owner);
            track_transport.release_track_source(*tracks, slot, TrackTransport::Keyboard);
            refresh_gates.set(slot);
        }
        if (output_changed || input_changed || old.voice != next.voice) {
            track_transport.release_track_source(*tracks, slot, TrackTransport::Midi);
            drum_input_held_[slot].fill(0);
            reset_external_parameters(slot);
        }
        if (lab_sequence_audible(&settings, slot) != lab_sequence_audible(&saved, slot))
            refresh_gates.set(slot);
        parameters_[slot].step = -2;
    }
    const bool sync_changed = settings.sync_mode != saved.sync_mode || std::strcmp(settings.sync_output, saved.sync_output);
    if (sync_changed && !track_transport.preroll()) transport_output(this, false, -1);
    if (settings.bpm != saved.bpm) lab_tempo(&seq, saved.bpm);
    const auto next_track = settings.next_track;
    settings = saved;
    settings.next_track = std::max(next_track, settings.next_track);
    project.next_pattern = std::max(project.next_pattern, tracks->next_pattern);
    project.next_i2c_midi_route = std::max(project.next_i2c_midi_route, tracks->next_i2c_midi_route);
    project.next_control_binding = std::max(project.next_control_binding, tracks->next_control_binding);
    std::swap(project, *tracks);
    for (int slot = 0; slot < LAB_TRACKS; ++slot) {
        if (settings.tracks[slot].engine == ENGINE_MIDI) refresh_midi_monitor(slot);
        if (refresh_gates[slot] && !lab_sequence_audible(&settings, slot)) track_transport.silence(*tracks, slot);
    }
    track_transport.rebind(project, *tracks, settings, refresh_gates);
    learn_track_ = 0;
    learn_i2c_midi_route_ = 0;
    learn_control_binding_ = 0;
    if (sync_changed && !track_transport.preroll()) transport_output(this, true, seq.position >= LAB_STEP ? 1 : -1);
    ++seq.revision;
    return true;
}

bool PolyphonicSession::reset_parameters(int t, const std::vector<int>& indices) {
    if (!tracks || seq.project.tracks[t].engine == ENGINE_MIDI) return false;
    auto& p = seq.project;
    auto& track = p.tracks[t];
    auto* bases = track.kind == TRACK_DRUM ? p.base[lab_kit_bank(&track)] : p.synth_base[t];
    const auto revision = seq.revision;
    bool changed = false;
    for (const int index : indices) {
        if (unsigned(index) >= engine_control_count(t) || !control_available(t, index)) continue;
        track_overrides_[t].set.reset(index);
        const auto& param = descriptor(t).parameters[index];
        if (param.native_control == MIX_NATIVE_LEVEL) {
            if (track.level != param.initial) {
                lab_level(&seq, t, param.initial);
                changed = true;
            }
        } else if (param.native_control == MIX_NATIVE_PAN) {
            changed |= track.pan != param.initial - 50;
            track.pan = param.initial - 50;
        } else {
            if (track.engine == ENGINE_AMY && amy_parameter_wide(index)) {
                auto& edit = p.synth_edits[t][index];
                changed |= std::exchange(edit, 0) != 0;
            } else changed |= std::exchange(bases[index], 0) != 0;
        }
    }
    parameters_[t].step = -2;
    if (changed && seq.revision == revision) ++seq.revision;
    return changed;
}

bool PolyphonicSession::overridden(int track, int index) const {
    if (tracks) return track_override(track, index);
    return seq.playing && live_cycle_ == seq.cycle && live_pattern_ == seq.sound && live_[track][index] >= 0;
}

void PolyphonicSession::clear_live() {
    last_engine_write_.reset();
    for (auto& row : live_) row.fill(-1);
    for (auto& row : track_overrides_) row.set.reset();
    for (auto& state : parameters_) state.step = -2;
    live_pattern_ = -1;
}

void PolyphonicSession::resume_automation() {
    clear_live();
    parameter_status_ = "Stored automation resumed";
}

void PolyphonicSession::prepare_realtime(bool defer_retire) {
    // Called under the host lock on UI/IO workers, never from render(). New
    // tracks/patterns must be ready before that lock publishes the edit.
    if (tracks) {
        if (dub_note_count_ || track_write_count_) publish_overdub();
        track_transport.commit_take(*tracks);
        if (track_transport.take_published()) {
            history.describe("Recorded take");
            ++take_serial;
            ++seq.revision;
        }
        if (learn_assigned_) {
            learn_assigned_ = false;
            history.describe_routing("Learn MIDI CC");
        }
        if (sample_pending() && !sample_external_ && !playing() && sample_stage_) {
            const auto state = sample_stage_->poll();
            if (state != SampleStage::Poll::Pending) {
                auto stage = std::move(sample_stage_);
                RetiredResources local_retired;
                commit_sample_stage(*stage, local_retired);
                if (defer_retire && local_retired.impl_) {
                    if (!retired_) retired_ = std::make_unique<RetiredResources::Impl>();
                    for (auto& p : local_retired.impl_->plugins) retired_->plugins.push_back(std::move(p));
                }
            }
        }
        history.collect(*this);
        return;
    }
    if (!write_automation_) return;
    for (int i = 0; i < LAB_PATTERNS; ++i) {
        if (!seq.project.patterns[i].id) continue;
        for (int n = 0; n < seq.project.track_count; ++n) {
            const int t = seq.project.order[n];
            if (!lab_kit_reserve(lab_parameter_lane(&seq.project, t, i))) {
                write_automation_ = false;
                parameter_status_ = "Cannot reserve automation memory";
                return;
            }
        }
    }
}

void PolyphonicSession::set_write(bool enabled) {
    write_automation_ = enabled;
    prepare_realtime();
    if (enabled && !write_automation_) return;
    clear_live();
    parameter_status_ = enabled ? "Automation write armed" : "Automation write off";
}

const LabControlBank& PolyphonicSession::control_bank(int t) const {
    return *lab_control_bank(&seq.project, t);
}

LabControlBank& PolyphonicSession::editable_bank(int t) {
    return const_cast<LabControlBank&>(control_bank(t));
}

void PolyphonicSession::change_bank(int t, int delta) {
    cancel_learn(t);
    if (is_plugin(t)) {
        auto& current = tracks->parts[t].plugin_bank;
        const int count = std::max(1u, (engine_control_count(t) + LAB_ENCODERS - 1) / LAB_ENCODERS);
        const unsigned next = (current + delta + count) % count;
        if (current != next) { current = next; ++seq.revision; }
        return;
    }
    auto& current = editable_bank(t).bank;
    const int count = lab_control_bank_count(&seq.project, t);
    const int next = (current + delta + count) % count;
    if (current != next) { current = next; ++seq.revision; }
}

void PolyphonicSession::encoder_frame(const uint8_t (&counters)[LAB_ENCODERS * 4],
                                      std::array<int32_t, LAB_ENCODERS>& previous, bool seeded) {
    const int t = lab_track_find(&seq.project, encoder_track_);
    if (t < 0) return;
    for (int i = 0; i < LAB_ENCODERS; ++i) {
        const auto* bytes = counters + 4 * i;
        const uint32_t raw = uint32_t(bytes[0]) | uint32_t(bytes[1]) << 8 |
                             uint32_t(bytes[2]) << 16 | uint32_t(bytes[3]) << 24;
        const int32_t delta = static_cast<int32_t>(raw - uint32_t(previous[i]));
        previous[i] = static_cast<int32_t>(raw);
        if (!seeded || !delta) continue;
        if (tracks) {
            prepare_realtime();
            adjust_macro(t, i, std::clamp(delta, -32, 32));
            prepare_realtime();
            continue;
        }
        const int parameter = lab_encoder_parameter(&seq.project, t, i);
        if (parameter >= 0)
            set_parameter(t, parameter, parameter_value(t, parameter) + std::clamp(delta, -32, 32));
    }
}

bool PolyphonicSession::learning_address(int t, int address) const {
    return address >= 0 && unsigned(t) < LAB_TRACKS && seq.project.tracks[t].id &&
           learn_track_ == seq.project.tracks[t].id && learn_address_ == address;
}

bool PolyphonicSession::learning_cc(int t, int parameter) const {
    return learning_address(t, control_address(t, parameter));
}

void PolyphonicSession::learn_cc_address(int t, int address, bool from_eng) {
    const int index = control_index(t, address);
    if (index >= 0) learn_cc(t, index, from_eng);
}

void PolyphonicSession::learn_cc(int t, int parameter, bool from_eng) {
    if (!control_available(t, parameter, tracks != nullptr)) return;
    const bool cancel = learning_cc(t, parameter);
    learn_track_ = cancel ? 0 : seq.project.tracks[t].id;
    learn_address_ = control_address(t, parameter);
    learn_from_eng_ = from_eng;
    learn_i2c_midi_route_ = 0;
    learn_control_binding_ = 0;
    learn_conflict_ = {};
    parameter_status_ = cancel ? "Learn cancelled" :
        tracks && learn_all_channels_ ? "Move CC (any ch) or 8ENC dial" : "Move CC or 8ENC dial";
}

void PolyphonicSession::leave_eng(TrackId owner) {
    if (learn_from_eng_ && learn_track_ && learn_track_ == owner) {
        learn_track_ = 0;
        learn_conflict_ = {};
        parameter_status_ = "";
    }
}

void PolyphonicSession::cancel_learn(int t) {
    if (learn_track_ && learn_track_ == seq.project.tracks[t].id) {
        learn_track_ = 0;
        learn_conflict_ = {};
        parameter_status_ = "";
    }
}

void PolyphonicSession::clear_cc(int t, int parameter) {
    const int address = control_address(t, parameter);
    if (address < 0) return;
    if (tracks) {
        if (tracks->parts[t].cc_routes.remove(address)) ++seq.revision;
        cancel_learn(t);
        parameter_status_ = "MIDI assignment cleared";
        return;
    }
    const auto clear = [&](auto& binding) {
        if (binding) { binding = 0; ++seq.revision; }
    };
    if (address >= track_fx_base) {
        const int relative = address - track_fx_base;
        clear(tracks->parts[t].fx_cc[relative / instrument::kFxMaxParams][relative % instrument::kFxMaxParams]);
    } else if (is_plugin(t)) clear(tracks->parts[t].plugin_controls[parameter].cc);
    else clear(editable_bank(t).cc[parameter]);
    cancel_learn(t);
    parameter_status_ = "MIDI assignment cleared";
}

void PolyphonicSession::midi_cc(void* context, int channel, int cc, int value) {
    static_cast<PolyphonicSession*>(context)->apply_midi_cc(channel, cc, value, 0);
}

uint32_t PolyphonicSession::apply_midi_cc(int channel, int cc, int value, uint32_t excluded_tracks) {
    auto& s = *this;
    auto& p = s.seq.project;
    if (s.tracks && s.learn_control_binding_ != 0 && !s.sample_pending()) {
        if (!lab_cc_allowed(cc)) { s.parameter_status_ = "CC reserved for MIDI notes"; return 0; }
        auto* b = s.tracks->control_bindings.find(s.learn_control_binding_);
        if (!b) { s.learn_control_binding_ = 0; return 0; }
        const auto parsed = parse_control_path(b->target.data());
        if (!parsed || !control_source_matches_kind(ControlSourceKind::MidiCc, parsed.kind)) {
            s.parameter_status_ = "MIDI CC only binds range controls";
            return 0;
        }
        const char* src = s.midi_input_dedicated_ ? s.midi_input_port_.data() : "";
        if (s.set_control_binding_source(s.learn_control_binding_, ControlSourceKind::MidiCc, src, channel, cc)) {
            s.learn_assigned_ = true;
            s.parameter_status_ = "MIDI CC assigned";
        }
        return 0;
    }
    const int learned = lab_track_find(&p, s.learn_track_);
    if (learned >= 0 && !s.sample_pending()) {
        const int t = learned, index = s.control_index(t, s.learn_address_);
        if (excluded_tracks & (uint32_t{1} << t)) return 0;
        if (s.learn_conflict_.track && s.learn_conflict_.track == s.learn_track_) return 0;
        if (channel != p.tracks[t].channel && !(s.tracks && s.learn_all_channels_)) {
            s.parameter_status_ = "Use the selected track channel";
            return 0;
        }
        if (!lab_cc_allowed(cc)) { s.parameter_status_ = "CC reserved for MIDI notes"; return 0; }
        if (!s.control_available(t, index, bool(s.tracks))) { s.learn_track_ = 0; return 0; }
        if (s.tracks) { s.assign_learned_route(t, index, cc, channel); return 0; }
        if (s.cc_in_use(t, index, cc)) {
            s.parameter_status_ = "CC already assigned on this channel";
            return 0;
        }
        const auto assign = [&](auto& binding) {
            if (binding != cc + 1) { binding = cc + 1; ++s.seq.revision; }
        };
        if (s.learn_address_ >= track_fx_base) {
            const int relative = s.learn_address_ - track_fx_base;
            assign(s.tracks->parts[t].fx_cc[relative / instrument::kFxMaxParams][relative % instrument::kFxMaxParams]);
        } else if (s.is_plugin(t)) assign(s.tracks->parts[t].plugin_controls[index].cc);
        else {
            auto& binding = s.editable_bank(t).cc[index];
            const auto before = binding;
            binding = cc + 1;
            if (!lab_cc_valid(&p)) {
                binding = before;
                s.parameter_status_ = "CC already assigned on this channel";
                return 0;
            }
            if (binding != before) ++s.seq.revision;
        }
        s.learn_track_ = 0;
        s.parameter_status_ = "MIDI CC assigned";
        return 0;
    }
    if (!lab_cc_allowed(cc)) return 0;
    uint32_t handled = 0;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        if ((excluded_tracks & (uint32_t{1} << t)) || !p.tracks[t].id) continue;
        if (s.tracks) {
            if (s.apply_track_routes(t, channel, cc, value)) handled |= uint32_t{1} << t;
            continue;
        }
        if (channel != p.tracks[t].channel ||
            (p.tracks[t].engine == ENGINE_MIDI && !s.is_plugin(t) && s.seq.playback[t].monitor_blocked)) continue;
        const auto& bank = s.control_bank(t);
        const auto& d = s.descriptor(t);
        for (unsigned index = 0; index < d.parameter_count; ++index) {
            if (bank.cc[index] != cc + 1 || !lab_parameter_available(&p, t, index)) continue;
            const auto& control = d.parameters[index];
            s.set_parameter(t, index, control.minimum +
                (value * (control.maximum - control.minimum) + 63) / 127);
            return uint32_t{1} << t;
        }
    }
    if (s.tracks) {
        for (const auto& b : s.tracks->control_bindings) {
            if (b.source_kind != ControlSourceKind::MidiCc || b.code != cc) continue;
            if (b.channel != 0 && b.channel != channel) continue;
            if (b.source[0] && std::strcmp(b.source.data(), s.midi_input_port_.data()) != 0) continue;
            s.dispatch_control_range(b.target.data(), b.amount(value));
        }
    }
    return handled;
}

void PolyphonicSession::set_primary_midi_source(const char* port) {
    primary_midi_port_.fill(0);
    if (port && port[0]) std::strncpy(primary_midi_port_.data(), port, primary_midi_port_.size() - 1);
    for (int t = 0; t < LAB_TRACKS; ++t)
        if (seq.project.tracks[t].engine == ENGINE_MIDI) refresh_midi_monitor(t);
}

int PolyphonicSession::route_channel(int t, const CcRoute& route) const {
    return route.channel ? route.channel : seq.project.tracks[t].channel;
}

bool PolyphonicSession::control_route(int t, int index, CcRoute& out) const {
    const int address = tracks ? control_address(t, index) : -1;
    const auto* route = address < 0 ? nullptr : tracks->parts[t].cc_routes.find(address);
    if (route) out = *route;
    return route != nullptr;
}

bool PolyphonicSession::set_route_shape(int t, int index, float depth, float offset) {
    return set_route_shape_address(t, tracks ? control_address(t, index) : -1, depth, offset);
}

bool PolyphonicSession::set_route_shape_address(int t, int address, float depth, float offset) {
    if (!tracks || unsigned(t) >= LAB_TRACKS || !seq.project.tracks[t].id || address < 0) return false;
    auto* route = tracks->parts[t].cc_routes.find(address);
    if (!route || !std::isfinite(depth) || !std::isfinite(offset)) return false;
    const auto hundredths = [](float value, float limit) {
        return std::clamp(std::round(value * 100.0f) / 100.0f, -limit, limit);
    };
    const float next_depth = hundredths(depth, cc_depth_limit), next_offset = hundredths(offset, cc_offset_limit);
    if (route->depth != next_depth || route->offset != next_offset) {
        route->depth = next_depth;
        route->offset = next_offset;
        ++seq.revision;
    }
    return true;
}

bool PolyphonicSession::clear_cc_address(int t, int address) {
    if (!tracks || unsigned(t) >= LAB_TRACKS || !seq.project.tracks[t].id || address < 0) return false;
    const bool removed = tracks->parts[t].cc_routes.remove(address);
    if (removed) ++seq.revision;
    if (learning_address(t, address)) cancel_learn(t);
    parameter_status_ = "MIDI assignment cleared";
    return removed;
}

namespace {
bool cc_sources_overlap(const char* a, const char* b) {
    if (!a || !a[0] || !b || !b[0]) return true;
    return !std::strcmp(a, b);
}
bool cc_source_matches(const char* route_source, const char* incoming) {
    if (!route_source || !route_source[0]) return true;
    return incoming && !std::strcmp(route_source, incoming);
}
}

int PolyphonicSession::route_collision_count(int t, int address, int cc, int channel, const char* source,
                                             bool* cross_track, CcRouteSource source_kind) const {
    if (!tracks || unsigned(t) >= LAB_TRACKS || !seq.project.tracks[t].id || address < 0) return 0;
    if (source_kind == CcRouteSource::I2cEncoder) {
        if (cc < 0 || cc >= LAB_ENCODERS) return 0;
        return int(route_collisions(t, address, cc, 0, source ? source : "", cross_track, source_kind));
    }
    if (!lab_cc_allowed(cc) || channel < 0 || channel > 16) return 0;
    return int(route_collisions(t, address, cc, channel, source ? source : "", cross_track, source_kind));
}

bool PolyphonicSession::set_route_scope_address(int t, int address, CcRouteScope scope) {
    if (!tracks || unsigned(t) >= LAB_TRACKS || !seq.project.tracks[t].id || address < 0 ||
        scope > CcRouteScope::Global) return false;
    auto* route = tracks->parts[t].cc_routes.find(address);
    if (!route) return false;
    if (route->scope == scope) return true;
    if (scope == CcRouteScope::Track) {
        bool cross = false;
        route_collisions(t, address, route->cc, route->channel, route->source.data(), &cross, route->source_kind);
        if (cross) {
            parameter_status_ = "Multi-track route must stay Global";
            return false;
        }
    }
    route->scope = scope;
    ++seq.revision;
    return true;
}

bool PolyphonicSession::reassign_route_address(int t, int address, int cc, int channel, bool replace_others,
                                               const char* source, std::optional<CcRouteScope> scope,
                                               std::optional<CcRouteSource> source_kind) {
    if (!tracks || unsigned(t) >= LAB_TRACKS || !seq.project.tracks[t].id || address < 0) return false;
    const auto* existing = tracks->parts[t].cc_routes.find(address);
    if (!existing) return false;
    const CcRouteSource kind = source_kind.value_or(existing->source_kind);
    const char* next_source = source ? source : existing->source.data();
    if (kind == CcRouteSource::I2cEncoder) {
        if (cc < 0 || cc >= LAB_ENCODERS || std::strlen(next_source) >= LAB_MIDI_PORT || !valid_i2c_unit_id(next_source))
            return false;
        channel = 0;
    } else {
        if (!lab_cc_allowed(cc) || channel < 0 || channel > 16 ||
            std::strlen(next_source) >= LAB_MIDI_PORT || !lab_port_valid(next_source))
            return false;
    }
    const CcRouteScope target_scope = scope.value_or(existing->scope);
    if (target_scope > CcRouteScope::Global) return false;
    bool cross = false;
    route_collisions(t, address, cc, channel, next_source, &cross, kind);
    if (!replace_others && cross && target_scope == CcRouteScope::Track) {
        parameter_status_ = "TRK macro: same track only (set GLB)";
        return false;
    }
    if (!commit_route(t, address, cc, channel, replace_others, next_source, target_scope,
                      !replace_others && target_scope == CcRouteScope::Global, kind)) return false;
    if (learning_address(t, address)) cancel_learn(t);
    return true;
}

size_t PolyphonicSession::route_collisions(int t, int address, int cc, int channel, const char* source,
                                           bool* cross_track, CcRouteSource source_kind) const {
    const int effective = channel ? channel : seq.project.tracks[t].channel;
    size_t count = 0;
    bool cross = false;
    for (int u = 0; u < LAB_TRACKS; ++u) {
        if (!seq.project.tracks[u].id) continue;
        for (const auto& route : tracks->parts[u].cc_routes) {
            if (route.source_kind != source_kind || route.cc != cc || (u == t && route.address == address)) continue;
            if (source_kind == CcRouteSource::MidiCc && route_channel(u, route) != effective) continue;
            if (cc_sources_overlap(route.source.data(), source)) {
                ++count;
                if (u != t) cross = true;
            }
        }
    }
    if (cross_track) *cross_track = cross;
    return count;
}

size_t PolyphonicSession::remove_collisions(int t, int address, int cc, int channel, const char* source,
                                            CcRouteSource source_kind) {
    const int effective = channel ? channel : seq.project.tracks[t].channel;
    size_t removed = 0;
    for (int u = 0; u < LAB_TRACKS; ++u) {
        if (!seq.project.tracks[u].id) continue;
        removed += tracks->parts[u].cc_routes.remove_if([&](const CcRoute& route) {
            if (route.source_kind != source_kind || route.cc != cc || (u == t && route.address == address)) return false;
            if (source_kind == CcRouteSource::MidiCc && route_channel(u, route) != effective) return false;
            return cc_sources_overlap(route.source.data(), source);
        });
    }
    return removed;
}

void PolyphonicSession::promote_collisions_global(int t, int address, int cc, int channel, const char* source,
                                                  CcRouteSource source_kind) {
    const int effective = channel ? channel : seq.project.tracks[t].channel;
    for (int u = 0; u < LAB_TRACKS; ++u) {
        if (!seq.project.tracks[u].id) continue;
        for (auto& route : tracks->parts[u].cc_routes) {
            if (route.source_kind != source_kind || route.cc != cc || (u == t && route.address == address)) continue;
            if (source_kind == CcRouteSource::MidiCc && route_channel(u, route) != effective) continue;
            if (cc_sources_overlap(route.source.data(), source)) route.scope = CcRouteScope::Global;
        }
    }
}

bool PolyphonicSession::commit_route(int t, int address, int cc, int channel, bool replace_others,
                                     const char* source, CcRouteScope scope, bool promote_colliding,
                                     CcRouteSource source_kind) {
    auto& list = tracks->parts[t].cc_routes;
    const auto before = list.find(address) ? std::optional<CcRoute>(*list.find(address)) : std::nullopt;
    CcRoute route = before.value_or(CcRoute{});
    route.address = uint16_t(address);
    route.cc = uint8_t(cc);
    route.channel = uint8_t(source_kind == CcRouteSource::I2cEncoder ? 0 : channel);
    route.scope = scope;
    route.source_kind = source_kind;
    route.source.fill(0);
    if (source && source[0]) std::strncpy(route.source.data(), source, route.source.size() - 1);
    const size_t removed = replace_others ? remove_collisions(t, address, cc, route.channel, route.source.data(), source_kind) : 0;
    if (promote_colliding) promote_collisions_global(t, address, cc, route.channel, route.source.data(), source_kind);
    if (before && *before == route) {
        if (removed || promote_colliding) ++seq.revision;
        return true;
    }
    if (!list.set(route)) return false;
    if (before && before->source_kind == CcRouteSource::I2cEncoder && source_kind == CcRouteSource::I2cEncoder)
        carry_i2c_dial_color(before->source.data(), before->cc, route.source.data(), route.cc);
    ++seq.revision;
    return true;
}

void PolyphonicSession::assign_learned_route(int t, int index, int cc, int channel) {
    const int address = control_address(t, index);
    const int stored = learn_all_channels_ ? channel : 0;
    std::array<char, LAB_MIDI_PORT> source{};
    const auto* existing = tracks->parts[t].cc_routes.find(address);
    const bool dedicated_input = midi_input_dedicated_;
    if (dedicated_input) source = midi_input_port_;
    else if (existing && existing->source_kind == CcRouteSource::MidiCc) source = existing->source;
    bool cross_track = false;
    if (const size_t others = route_collisions(t, address, cc, stored, source.data(), &cross_track, CcRouteSource::MidiCc)) {
        learn_conflict_ = {seq.project.tracks[t].id, address, cc, stored, int(others), cross_track, source, CcRouteSource::MidiCc};
        parameter_status_ = cross_track ? "CC in use on other track" : "CC in use: Replace or Add";
        return;
    }
    learn_track_ = 0;
    learn_conflict_ = {};
    const CcRouteScope scope = existing ? existing->scope : CcRouteScope::Track;
    const bool ok = commit_route(t, address, cc, stored, false, source.data(), scope, false, CcRouteSource::MidiCc);
    parameter_status_ = ok ? "MIDI CC assigned" : "Map list full";
    if (ok) learn_assigned_ = true;
}

void PolyphonicSession::assign_learned_i2c_route(int t, int index, const char* unit_id, int dial) {
    if (!tracks || !unit_id || dial < 0 || dial >= LAB_ENCODERS) return;
    const int address = control_address(t, index);
    std::array<char, LAB_MIDI_PORT> source{};
    std::strncpy(source.data(), unit_id, source.size() - 1);
    const auto* existing = tracks->parts[t].cc_routes.find(address);
    bool cross_track = false;
    if (const size_t others = route_collisions(t, address, dial, 0, source.data(), &cross_track, CcRouteSource::I2cEncoder)) {
        learn_conflict_ = {seq.project.tracks[t].id, address, dial, 0, int(others), cross_track, source, CcRouteSource::I2cEncoder};
        parameter_status_ = cross_track ? "8ENC dial in use on other track" : "8ENC dial in use: Replace or Add";
        return;
    }
    learn_track_ = 0;
    learn_conflict_ = {};
    const CcRouteScope scope = existing ? existing->scope : CcRouteScope::Track;
    const bool ok = commit_route(t, address, dial, 0, false, source.data(), scope, false, CcRouteSource::I2cEncoder);
    if (ok) {
        // Seed virtual dial from target so turning does not jump.
        auto it = std::find_if(i2c_dials_.begin(), i2c_dials_.end(),
            [&](const I2cDialBank& b) { return b.unit == unit_id; });
        if (it == i2c_dials_.end()) {
            i2c_dials_.push_back(I2cDialBank{unit_id});
            it = std::prev(i2c_dials_.end());
        }
        it->values[dial] = std::clamp(control_normal(t, index, control_value(t, index)) * 127.0f, 0.0f, 127.0f);
        it->initialized[dial] = true;
        learn_assigned_ = true;
    }
    parameter_status_ = ok ? "8ENC dial assigned" : "Map list full";
}

bool PolyphonicSession::learn_conflict(LearnConflict& out) const {
    const auto& c = learn_conflict_;
    const int t = tracks && c.track && c.track == learn_track_ ? lab_track_find(&seq.project, c.track) : -1;
    if (t < 0) return false;
    out = c;
    bool cross = false;
    out.others = int(route_collisions(t, c.address, c.cc, c.channel, c.source.data(), &cross, c.source_kind));
    out.cross_track = cross;
    return true;
}

bool PolyphonicSession::resolve_learn_conflict(bool replace) {
    LearnConflict c;
    if (!learn_conflict(c)) return false;
    const int t = lab_track_find(&seq.project, c.track);
    learn_track_ = 0;
    learn_conflict_ = {};
    if (!control_available(t, control_index(t, c.address), true)) {
        parameter_status_ = "Control no longer available";
        return false;
    }
    const CcRouteScope scope = replace ? CcRouteScope::Track
        : c.cross_track ? CcRouteScope::Global : CcRouteScope::Track;
    const bool ok = commit_route(t, c.address, c.cc, c.channel, replace, c.source.data(), scope,
                                 !replace && c.cross_track, c.source_kind);
    const char* what = c.source_kind == CcRouteSource::I2cEncoder ? "8ENC dial" : "MIDI CC";
    parameter_status_ = !ok ? "Map list full"
        : replace ? (c.source_kind == CcRouteSource::I2cEncoder ? "8ENC dial replaced" : "MIDI CC replaced")
        : c.cross_track ? "Added to Global macro" : "Added to Track macro";
    history.describe_routing(replace ? (std::string("Replace ") + what)
        : c.cross_track ? (std::string("Add Global ") + what) : (std::string("Add Track ") + what));
    return ok;
}

void PolyphonicSession::cancel_learn_conflict() {
    if (!learn_conflict_.track) return;
    learn_conflict_ = {};
    learn_track_ = 0;
    parameter_status_ = "Learn cancelled";
}

bool PolyphonicSession::apply_route_value(int t, const CcRoute& route, int value) {
    const int index = control_index(t, route.address);
    if (index < 0 || !control_available(t, index)) return false;
    const float amount = route.amount(value);
    if (const auto* fx = internal_fx_parameter(t, route.address)) {
        const float native = fx->logarithmic && fx->minimum > 0
            ? fx->minimum * std::pow(fx->maximum / fx->minimum, amount)
            : fx->minimum + amount * (fx->maximum - fx->minimum);
        set_control(t, index, fx->clamp(native));
    } else if (const auto* parameter = route.address >= track_fx_base
        ? lv2_fx_parameter(t, route.address) : plugin_parameter(t, index)) {
        set_control(t, index, parameter->from_normal(amount));
    } else {
        const auto& d = descriptor(t).parameters[index];
        set_control(t, index, route.plain()
            ? d.minimum + (value * (d.maximum - d.minimum) + 63) / 127
            : d.minimum + int(std::lround(amount * (d.maximum - d.minimum))));
    }
    return true;
}

bool PolyphonicSession::apply_track_routes(int t, int channel, int cc, int value) {
    const auto& list = tracks->parts[t].cc_routes;
    const auto& track = seq.project.tracks[t];
    if (!list.count) return false;
    if (track.engine == ENGINE_MIDI && !is_plugin(t) && track.output[0] &&
        !std::strcmp(track.output, midi_input_port_.data())) return false;
    bool matched = false;
    for (const auto& route : list) {
        if (route.source_kind != CcRouteSource::MidiCc || route.cc != cc || route_channel(t, route) != channel ||
            !cc_source_matches(route.source.data(), midi_input_port_.data())) continue;
        matched |= apply_route_value(t, route, value);
    }
    return matched;
}

uint8_t PolyphonicSession::i2c_unit_step(const char* unit_id) const {
    if (!tracks || !unit_id || !unit_id[0]) return 2;
    if (const auto* p = tracks->i2c_unit_prefs.find(unit_id)) return p->step;
    return 2;
}

bool PolyphonicSession::set_i2c_unit_step(const char* unit_id, uint8_t step) {
    if (!tracks || !unit_id || !unit_id[0]) return false;
    if (step != 1 && step != 2 && step != 4) return false;
    if (i2c_unit_step(unit_id) == step) return true;
    if (!tracks->i2c_unit_prefs.set(unit_id, step)) return false;
    ++seq.revision;
    return true;
}

int PolyphonicSession::i2c_dial_value(const char* unit_id, int dial) const {
    if (!unit_id || dial < 0 || dial >= LAB_ENCODERS) return 64;
    for (const auto& b : i2c_dials_)
        if (b.unit == unit_id) return int(std::lround(b.values[dial]));
    return 64;
}

void PolyphonicSession::set_default_midi_output(const char* port) {
    default_midi_out_.fill(0);
    if (port && port[0]) std::strncpy(default_midi_out_.data(), port, default_midi_out_.size() - 1);
}

uint32_t PolyphonicSession::add_i2c_midi_route(const char* unit_id, int dial, const char* port, int channel, int cc) {
    if (!tracks || dial < 0 || dial >= LAB_ENCODERS || channel < 1 || channel > 16 || cc < 0 || cc >= 120) return 0;
    if (unit_id && !valid_i2c_unit_id(unit_id)) return 0;
    if (port && !lab_port_valid(port)) return 0;
    I2cMidiRoute route{};
    route.id = tracks->next_i2c_midi_route;
    if (unit_id && unit_id[0]) std::strncpy(route.unit.data(), unit_id, route.unit.size() - 1);
    route.dial = uint8_t(dial);
    route.cc = uint8_t(cc);
    route.channel = uint8_t(channel);
    if (port && port[0]) std::strncpy(route.port.data(), port, route.port.size() - 1);
    if (!tracks->i2c_midi_routes.add(route)) return 0;
    ++tracks->next_i2c_midi_route;
    ++seq.revision;
    return route.id;
}

bool PolyphonicSession::remove_i2c_midi_route(uint32_t id) {
    if (!tracks || !id) return false;
    if (!tracks->i2c_midi_routes.remove(id)) return false;
    if (learn_i2c_midi_route_ == id) learn_i2c_midi_route_ = 0;
    i2c_midi_dedup_.erase(std::remove_if(i2c_midi_dedup_.begin(), i2c_midi_dedup_.end(),
        [id](const I2cMidiDedup& d) { return d.id == id; }), i2c_midi_dedup_.end());
    ++seq.revision;
    return true;
}

bool PolyphonicSession::set_i2c_midi_route_shape(uint32_t id, float depth, float offset) {
    if (!tracks || !std::isfinite(depth) || !std::isfinite(offset)) return false;
    auto* r = tracks->i2c_midi_routes.find(id);
    if (!r) return false;
    depth = std::clamp(depth, -cc_depth_limit, cc_depth_limit);
    offset = std::clamp(offset, -cc_offset_limit, cc_offset_limit);
    if (r->depth == depth && r->offset == offset) return true;
    r->depth = depth;
    r->offset = offset;
    ++seq.revision;
    return true;
}

bool PolyphonicSession::set_i2c_midi_route_target(uint32_t id, const char* port, int channel, int cc) {
    if (!tracks || channel < 1 || channel > 16 || cc < 0 || cc >= 120) return false;
    if (port && !lab_port_valid(port)) return false;
    auto* r = tracks->i2c_midi_routes.find(id);
    if (!r) return false;
    std::array<char, LAB_MIDI_PORT> next_port{};
    if (port && port[0]) std::strncpy(next_port.data(), port, next_port.size() - 1);
    if (r->port == next_port && r->channel == channel && r->cc == cc) return true;
    r->port = next_port;
    r->channel = uint8_t(channel);
    r->cc = uint8_t(cc);
    ++seq.revision;
    return true;
}

bool PolyphonicSession::set_i2c_midi_route_source(uint32_t id, const char* unit_id, int dial) {
    if (!tracks || dial < 0 || dial >= LAB_ENCODERS) return false;
    if (unit_id && !valid_i2c_unit_id(unit_id)) return false;
    auto* r = tracks->i2c_midi_routes.find(id);
    if (!r) return false;
    std::array<char, LAB_MIDI_PORT> next_unit{};
    if (unit_id && unit_id[0]) std::strncpy(next_unit.data(), unit_id, next_unit.size() - 1);
    if (r->unit == next_unit && r->dial == dial) return true;
    const auto old_unit = r->unit;
    const int old_dial = r->dial;
    r->unit = next_unit;
    r->dial = uint8_t(dial);
    carry_i2c_dial_color(old_unit.data(), old_dial, r->unit.data(), r->dial);
    if (learn_i2c_midi_route_ == id) learn_i2c_midi_route_ = 0;
    ++seq.revision;
    return true;
}

void PolyphonicSession::learn_i2c_midi_route(uint32_t id) {
    if (!tracks || !tracks->i2c_midi_routes.find(id)) return;
    const bool cancel = learn_i2c_midi_route_ == id;
    learn_i2c_midi_route_ = cancel ? 0 : id;
    learn_track_ = 0;
    learn_control_binding_ = 0;
    learn_conflict_ = {};
    parameter_status_ = cancel ? "Learn cancelled" : "Turn an 8ENC dial";
}

void PolyphonicSession::cancel_i2c_midi_learn() {
    if (!learn_i2c_midi_route_) return;
    learn_i2c_midi_route_ = 0;
    parameter_status_ = "Learn cancelled";
}

void PolyphonicSession::enqueue_ui_control_event(const char* path, float value, bool has_value,
                                                 int16_t delta, bool is_relative, bool fine) {
    if (!path || !path[0]) return;
    const uint8_t count = uint8_t(ui_control_write_ - ui_control_read_);
    if ((has_value || is_relative) && count > 0) {
        auto& prev = ui_control_events_[(ui_control_write_ - 1u) % ui_control_events_.size()];
        if (prev.is_relative == is_relative && prev.has_value == has_value &&
            std::strcmp(prev.path.data(), path) == 0) {
            if (is_relative) {
                prev.delta = int16_t(std::clamp(int(prev.delta) + int(delta), -127, 127));
                prev.fine = fine;
            } else {
                prev.value = value;
            }
            return;
        }
    }
    if (count >= ui_control_events_.size()) ++ui_control_read_;
    auto& ev = ui_control_events_[ui_control_write_++ % ui_control_events_.size()];
    ev.path.fill(0);
    std::strncpy(ev.path.data(), path, ev.path.size() - 1);
    ev.value = value;
    ev.delta = delta;
    ev.has_value = has_value;
    ev.is_relative = is_relative;
    ev.fine = fine;
}

std::vector<PolyphonicSession::UiControlEvent> PolyphonicSession::drain_ui_control_events() {
    std::vector<UiControlEvent> out;
    while (ui_control_read_ != ui_control_write_)
        out.push_back(ui_control_events_[ui_control_read_++ % ui_control_events_.size()]);
    return out;
}

std::vector<PolyphonicSession::ShiftMidiNote> PolyphonicSession::drain_shift_midi_notes() {
    std::vector<ShiftMidiNote> out;
    while (shift_midi_read_ != shift_midi_write_) {
        out.push_back(shift_midi_notes_[shift_midi_read_]);
        shift_midi_read_ = uint8_t((shift_midi_read_ + 1) % shift_midi_notes_.size());
    }
    return out;
}

float PolyphonicSession::control_path_normal(const char* path) const {
    if (!tracks || !path) return 0.5f;
    const auto p = parse_control_path(path);
    using Op = ParsedControlPath::Op;
    switch (p.op) {
        case Op::MasterLevel:
            return float(tracks->master_level - track_master_level_min) /
                   float(track_master_level_max - track_master_level_min);
        case Op::TransportBpm:
            return float(seq.project.bpm - 40) / 200.0f;
        case Op::TransportSwing:
            return float(seq.project.swing - 50) / 25.0f;
        case Op::TrackLevel: {
            const int slot = lab_track_find(&seq.project, p.track_id);
            return slot >= 0 ? float(seq.project.tracks[slot].level) / 100.0f : 0.5f;
        }
        case Op::TrackPan: {
            const int slot = lab_track_find(&seq.project, p.track_id);
            return slot >= 0 ? float(seq.project.tracks[slot].pan + 50) / 100.0f : 0.5f;
        }
        case Op::TrackTranspose: {
            const int slot = lab_track_find(&seq.project, p.track_id);
            return slot >= 0 ? float(tracks->parts[slot].transpose - track_transpose_min) /
                               float(track_transpose_max - track_transpose_min) : 0.5f;
        }
        default: return 0.5f;
    }
}

bool PolyphonicSession::dispatch_control_range(const char* path, float norm) {
    if (!tracks || !path) return false;
    const auto parsed = parse_control_path(path);
    if (!parsed || parsed.kind != ControlKind::Range) return false;
    norm = std::clamp(std::isfinite(norm) ? norm : 0.0f, 0.0f, 1.0f);
    using Op = ParsedControlPath::Op;
    switch (parsed.op) {
        case Op::MasterLevel: {
            const int next = lab_clamp(track_master_level_min +
                int(std::lround(norm * float(track_master_level_max - track_master_level_min))),
                track_master_level_min, track_master_level_max);
            if (tracks->master_level != next) { tracks->master_level = next; ++seq.revision; }
            return true;
        }
        case Op::TransportBpm: {
            const int bpm = lab_clamp(40 + int(std::lround(norm * 200.0f)), 40, 240);
            if (seq.project.bpm != bpm) lab_tempo(&seq, bpm);
            return true;
        }
        case Op::TransportSwing: {
            const int sw = lab_clamp(50 + int(std::lround(norm * 25.0f)), 50, 75);
            if (seq.project.swing != sw) { seq.project.swing = sw; lab_swing(&seq); ++seq.revision; }
            return true;
        }
        case Op::PlayVelocity:
        case Op::SeqPitch:
        case Op::SeqVelocity:
        case Op::SeqGate:
        case Op::SeqMicro:
        case Op::SeqProb:
        case Op::NavCursorX:
        case Op::NavCursorY:
            enqueue_ui_control_event(path, norm, true);
            return true;
        case Op::TrackLevel: {
            const int slot = lab_track_find(&seq.project, parsed.track_id);
            if (slot < 0) return false;
            const int lv = lab_clamp(int(std::lround(norm * 100.0f)), 0, 100);
            if (seq.project.tracks[slot].level != lv) lab_level(&seq, slot, lv);
            return true;
        }
        case Op::TrackPan: {
            const int slot = lab_track_find(&seq.project, parsed.track_id);
            if (slot < 0) return false;
            const int pan = lab_clamp(-50 + int(std::lround(norm * 100.0f)), -50, 50);
            if (seq.project.tracks[slot].pan != pan) { seq.project.tracks[slot].pan = pan; ++seq.revision; }
            return true;
        }
        case Op::TrackTranspose: {
            const int slot = lab_track_find(&seq.project, parsed.track_id);
            if (slot < 0) return false;
            const int tr = lab_clamp(track_transpose_min +
                int(std::lround(norm * float(track_transpose_max - track_transpose_min))),
                track_transpose_min, track_transpose_max);
            return set_track_transpose(parsed.track_id, tr);
        }
        default: return false;
    }
}

bool PolyphonicSession::dispatch_control_relative(const char* path, int delta, bool fine) {
    if (!tracks || !path || delta == 0) return false;
    const auto parsed = parse_control_path(path);
    if (!parsed || parsed.kind != ControlKind::Range) return false;
    using Op = ParsedControlPath::Op;
    switch (parsed.op) {
        case Op::TrackTranspose: {
            const int slot = lab_track_find(&seq.project, parsed.track_id);
            if (slot < 0) return false;
            const int cur = tracks->parts[slot].transpose;
            const int next = lab_clamp(cur + std::clamp(delta, -12, 12), track_transpose_min, track_transpose_max);
            return set_track_transpose(parsed.track_id, next);
        }
        case Op::SeqPitch:
        case Op::SeqVelocity:
        case Op::SeqGate:
        case Op::SeqMicro:
        case Op::SeqProb:
        case Op::NavCursorX:
        case Op::NavCursorY:
            enqueue_ui_control_event(path, 0.0f, false, int16_t(std::clamp(delta, -32, 32)), true, fine);
            return true;
        default:
            return false;
    }
}

bool PolyphonicSession::dispatch_control_action(const char* path) {
    if (!tracks || !path) return false;
    const auto parsed = parse_control_path(path);
    if (!parsed || parsed.kind == ControlKind::Range) return false;
    using Op = ParsedControlPath::Op;
    switch (parsed.op) {
        case Op::TrackMute: {
            const int slot = lab_track_find(&seq.project, parsed.track_id);
            if (slot < 0) return false;
            seq.project.tracks[slot].mute ^= 1;
            for (int t = 0; t < LAB_TRACKS; ++t)
                if (!lab_sequence_audible(&seq.project, t)) track_transport.silence(*tracks, t);
            ++seq.revision;
            return true;
        }
        case Op::TrackSolo: {
            const int slot = lab_track_find(&seq.project, parsed.track_id);
            if (slot < 0) return false;
            seq.project.tracks[slot].solo ^= 1;
            for (int t = 0; t < LAB_TRACKS; ++t)
                if (!lab_sequence_audible(&seq.project, t)) track_transport.silence(*tracks, t);
            ++seq.revision;
            return true;
        }
        case Op::TrackFxBypass: {
            const int slot = lab_track_find(&seq.project, parsed.track_id);
            if (slot < 0 || !fx_editable(slot) || parsed.index < 0 || parsed.index >= instrument::kTrackFxSlots)
                return false;
            auto& fx = tracks->parts[slot].fx_slots[parsed.index];
            if (fx.kind == instrument::FxKind::None) return false;
            fx.bypassed = !fx.bypassed;
            fx_racks_[slot].bypass(parsed.index, fx.bypassed);
            ++seq.revision;
            return true;
        }
        case Op::TrackPadMute: {
            const int slot = lab_track_find(&seq.project, parsed.track_id);
            if (slot < 0 || seq.project.tracks[slot].kind != TRACK_DRUM ||
                parsed.index < 0 || parsed.index >= 16) return false;
            seq.project.tracks[slot].lane_mutes ^= (1u << parsed.index);
            ++seq.revision;
            return true;
        }
        case Op::TrackPatternQueue: {
            const int slot = lab_track_find(&seq.project, parsed.track_id);
            if (slot < 0) return false;
            auto& part = tracks->parts[slot];
            if (parsed.index < 0 || size_t(parsed.index) >= part.patterns.size()) return false;
            const PatternId pid = part.patterns[parsed.index].id;
            if (playing()) {
                track_transport.queue(*tracks, slot, pid);
            } else {
                part.selected = pid;
                part.launch = pid;
                part.use_chain = false;
                ++seq.revision;
            }
            return true;
        }
        case Op::SongMode:
            if (playing()) { parameter_status_ = "Stop transport to switch Song mode"; return true; }
            if (!tracks->song && !song_ready()) { parameter_status_ = "Add song sections first"; return true; }
            tracks->song = !tracks->song;
            ++seq.revision;
            return true;
        case Op::SongLoop:
            tracks->loop = !tracks->loop;
            ++seq.revision;
            return true;
        case Op::MixerUnmuteAll:
            for (int t = 0; t < LAB_TRACKS; ++t) {
                seq.project.tracks[t].mute = 0;
                seq.project.tracks[t].solo = 0;
            }
            ++seq.revision;
            return true;
        case Op::TransportPanic:
            panic();
            return true;
        case Op::TrackTransposeUp:
        case Op::TrackTransposeDown:
        case Op::TrackTransposeOctUp:
        case Op::TrackTransposeOctDown:
        case Op::TrackTransposeReset: {
            const int slot = lab_track_find(&seq.project, parsed.track_id);
            if (slot < 0) return false;
            const int cur = tracks->parts[slot].transpose;
            const int next = parsed.op == Op::TrackTransposeReset ? 0
                : cur + (parsed.op == Op::TrackTransposeUp ? 1
                         : parsed.op == Op::TrackTransposeDown ? -1
                         : parsed.op == Op::TrackTransposeOctUp ? 12 : -12);
            return set_track_transpose(parsed.track_id, next);
        }
        case Op::TransportPlay:
        case Op::TransportStop:
        case Op::TransportDub:
        case Op::TransportTake:
        case Op::TransportWavRec:
        case Op::TransportTapTempo:
        case Op::PerfSnapCapture:
        case Op::PerfSnapRecall:
        case Op::SongSectionLaunch:
        case Op::SeqScope:
        case Op::NavTrackPrev:
        case Op::NavTrackNext:
        case Op::NavUp:
        case Op::NavDown:
        case Op::NavLeft:
        case Op::NavRight:
        case Op::NavOk:
        case Op::NavBack:
        case Op::NavScreen:
        case Op::TrackSelect:
        case Op::ScriptHook:
            enqueue_ui_control_event(path, 0.0f, false);
            return true;
        default:
            return false;
    }
}

uint32_t PolyphonicSession::add_control_binding(const char* target, ControlSourceKind source_kind,
                                                const char* source, int channel, int code) {
    if (!tracks || !target || !valid_control_path(target)) return 0;
    ControlBinding b{};
    b.id = tracks->next_control_binding;
    b.source_kind = source_kind;
    if (source_kind != ControlSourceKind::Unassigned) {
        if (source && source[0]) std::strncpy(b.source.data(), source, b.source.size() - 1);
        b.channel = uint8_t(std::clamp(channel, 0, 16));
        b.code = uint8_t(std::clamp(code, 0, 255));
    }
    std::strncpy(b.target.data(), target, b.target.size() - 1);
    if (!valid_control_binding(b) || !tracks->control_bindings.add(b)) return 0;
    ++tracks->next_control_binding;
    ++seq.revision;
    return b.id;
}

bool PolyphonicSession::remove_control_binding(uint32_t id) {
    if (!tracks || !id) return false;
    if (!tracks->control_bindings.remove(id)) return false;
    if (learn_control_binding_ == id) learn_control_binding_ = 0;
    ++seq.revision;
    return true;
}

bool PolyphonicSession::set_control_binding_shape(uint32_t id, float depth, float offset) {
    if (!tracks || !std::isfinite(depth) || !std::isfinite(offset)) return false;
    auto* b = tracks->control_bindings.find(id);
    if (!b) return false;
    const auto parsed = parse_control_path(b->target.data());
    if (!parsed || parsed.kind != ControlKind::Range) return false;
    depth = std::clamp(std::round(depth * 100.0f) / 100.0f, -cc_depth_limit, cc_depth_limit);
    offset = std::clamp(std::round(offset * 100.0f) / 100.0f, -cc_offset_limit, cc_offset_limit);
    if (b->depth == depth && b->offset == offset) return true;
    b->depth = depth;
    b->offset = offset;
    ++seq.revision;
    return true;
}

bool PolyphonicSession::set_control_binding_source(uint32_t id, ControlSourceKind source_kind,
                                                   const char* source, int channel, int code) {
    if (!tracks || !id) return false;
    auto* b = tracks->control_bindings.find(id);
    if (!b) return false;
    ControlBinding candidate = *b;
    candidate.source_kind = source_kind;
    candidate.source.fill(0);
    if (source_kind == ControlSourceKind::Unassigned) {
        candidate.channel = 0;
        candidate.code = 0;
    } else {
        if (source && source[0]) std::strncpy(candidate.source.data(), source, candidate.source.size() - 1);
        candidate.channel = uint8_t(control_source_is_i2c(source_kind) ? 0 : std::clamp(channel, 0, 16));
        candidate.code = uint8_t(std::clamp(code, 0, 255));
    }
    if (!valid_control_binding(candidate)) return false;
    if (*b == candidate) {
        if (learn_control_binding_ == id) learn_control_binding_ = 0;
        return true;
    }
    const auto old = *b;
    *b = candidate;
    if ((old.source_kind == ControlSourceKind::I2cDial || old.source_kind == ControlSourceKind::I2cButton) &&
        (candidate.source_kind == ControlSourceKind::I2cDial || candidate.source_kind == ControlSourceKind::I2cButton)) {
        carry_i2c_dial_color(old.source.data(), old.code, candidate.source.data(), candidate.code);
    }
    if (learn_control_binding_ == id) learn_control_binding_ = 0;
    ++seq.revision;
    return true;
}

void PolyphonicSession::learn_control_binding(uint32_t id) {
    if (!tracks) return;
    const auto* b = tracks->control_bindings.find(id);
    if (!b) return;
    const bool cancel = learn_control_binding_ == id;
    learn_control_binding_ = cancel ? 0 : id;
    learn_track_ = 0;
    learn_i2c_midi_route_ = 0;
    learn_conflict_ = {};
    if (cancel) {
        parameter_status_ = "Learn cancelled";
        return;
    }
    const auto parsed = parse_control_path(b->target.data());
    parameter_status_ = (parsed && parsed.kind == ControlKind::Range)
        ? "Move CC or 8ENC dial"
        : "Press 8ENC btn, CardKB or MIDI note";
}

void PolyphonicSession::cancel_control_binding_learn() {
    if (!learn_control_binding_) return;
    learn_control_binding_ = 0;
    parameter_status_ = "Learn cancelled";
}

void PolyphonicSession::i2c_cardkb_key(const char* unit_id, uint8_t key) {
    if (!tracks || key == 0) return;
    const std::string unit = unit_id ? unit_id : "";
    if (!sample_pending()) {
        if (learn_control_binding_ != 0) {
            const auto* b = tracks->control_bindings.find(learn_control_binding_);
            if (!b) { learn_control_binding_ = 0; return; }
            const auto parsed = parse_control_path(b->target.data());
            if (!parsed || !control_source_matches_kind(ControlSourceKind::I2cCardKb, parsed.kind)) {
                parameter_status_ = "CardKB keys only bind toggles/triggers";
                return;
            }
            if (set_control_binding_source(learn_control_binding_, ControlSourceKind::I2cCardKb, unit.c_str(), 0, key)) {
                learn_assigned_ = true;
                parameter_status_ = "CardKB key assigned";
            }
            return;
        }
        if (learn_track_ != 0 || learn_i2c_midi_route_ != 0) {
            parameter_status_ = "CardKB keys only bind toggles/triggers";
            return;
        }
    }
    for (const auto& b : tracks->control_bindings) {
        if (b.source_kind != ControlSourceKind::I2cCardKb || b.code != key) continue;
        if (!cc_source_matches(b.source.data(), unit.c_str())) continue;
        dispatch_control_action(b.target.data());
    }
}

uint32_t PolyphonicSession::i2c_dial_color(const char* unit_id, int dial) const {
    if (!tracks || dial < 0 || dial >= LAB_ENCODERS) return kI2cLedAuto;
    if (unit_id && unit_id[0]) {
        if (const auto* p = tracks->i2c_unit_prefs.find(unit_id))
            if (p->dial_colors[dial] != kI2cLedAuto) return p->dial_colors[dial];
    }
    if (const auto* any = tracks->i2c_unit_prefs.find(""))
        if (any->dial_colors[dial] != kI2cLedAuto) return any->dial_colors[dial];
    return kI2cLedAuto;
}

uint32_t PolyphonicSession::i2c_dial_effective_color(const char* unit_id, int dial,
                                                     bool has_internal, bool has_midi_out) const {
    const uint32_t configured = i2c_dial_color(unit_id, dial);
    if (i2c_led_is_custom(configured)) return configured;
    if (has_internal && has_midi_out) return pack_i2c_led_rgb(240, 160, 48); // Amber (mixed)
    if (has_internal) return pack_i2c_led_rgb(72, 160, 255);                 // Cobalt (internal)
    if (has_midi_out) return pack_i2c_led_rgb(176, 64, 255);                 // Purple (MIDI out)
    return kI2cLedAuto;
}

bool PolyphonicSession::set_i2c_dial_color(const char* unit_id, int dial, uint32_t color) {
    if (!tracks || dial < 0 || dial >= LAB_ENCODERS || !valid_i2c_led_color(color)) return false;
    const char* key = unit_id ? unit_id : "";
    if (!valid_i2c_unit_id(key)) return false;
    const auto* existing = tracks->i2c_unit_prefs.find(key);
    const uint32_t cur = existing ? existing->dial_colors[dial] : kI2cLedAuto;
    if (cur == color) return true;
    if (!tracks->i2c_unit_prefs.set_color(key, dial, color)) return false;
    ++seq.revision;
    return true;
}

void PolyphonicSession::set_i2c_led_preview(const char* unit_id, int dial, uint32_t color) {
    i2c_led_preview_.active = (dial >= 0 && dial < LAB_ENCODERS && valid_i2c_led_color(color));
    i2c_led_preview_.unit = unit_id ? unit_id : "";
    i2c_led_preview_.dial = dial;
    i2c_led_preview_.color = color;
}

void PolyphonicSession::clear_i2c_led_preview() {
    i2c_led_preview_ = {};
}

void PolyphonicSession::carry_i2c_dial_color(const char* old_unit, int old_dial,
                                             const char* new_unit, int new_dial) {
    if (!tracks || old_dial < 0 || old_dial >= LAB_ENCODERS || new_dial < 0 || new_dial >= LAB_ENCODERS) return;
    const std::string ou = old_unit ? old_unit : "";
    const std::string nu = new_unit ? new_unit : "";
    if (ou == nu && old_dial == new_dial) return;
    const uint32_t old_color = i2c_dial_color(ou.c_str(), old_dial);
    if (!i2c_led_is_custom(old_color)) return;
    const auto* dst_pref = tracks->i2c_unit_prefs.find(nu.c_str());
    const uint32_t dst_color = dst_pref ? dst_pref->dial_colors[new_dial] : kI2cLedAuto;
    if (dst_color == kI2cLedAuto)
        tracks->i2c_unit_prefs.set_color(nu.c_str(), new_dial, old_color);
    bool old_still_used = false;
    for (int t = 0; t < LAB_TRACKS && !old_still_used; ++t) {
        if (!seq.project.tracks[t].id) continue;
        for (const auto& r : tracks->parts[t].cc_routes) {
            if (r.source_kind == CcRouteSource::I2cEncoder && r.cc == old_dial &&
                std::string(r.source.data()) == ou) {
                old_still_used = true;
                break;
            }
        }
    }
    for (const auto& r : tracks->i2c_midi_routes) {
        if (r.dial == old_dial && std::string(r.unit.data()) == ou) {
            old_still_used = true;
            break;
        }
    }
    for (const auto& b : tracks->control_bindings) {
        if ((b.source_kind == ControlSourceKind::I2cDial || b.source_kind == ControlSourceKind::I2cButton) &&
            b.code == old_dial && std::string(b.source.data()) == ou) {
            old_still_used = true;
            break;
        }
    }
    if (!old_still_used)
        tracks->i2c_unit_prefs.set_color(ou.c_str(), old_dial, kI2cLedAuto);
}

void PolyphonicSession::i2c_encoder_frame(const char* unit_id,
                                          const std::array<int32_t, LAB_ENCODERS>& deltas,
                                          std::array<bool, LAB_ENCODERS>& fine,
                                          const std::array<bool, LAB_ENCODERS>& clicks,
                                          std::array<std::array<uint8_t, 3>, LAB_ENCODERS>& led_colors,
                                          int& last_dial_out, int& last_value_out) {
    const std::string unit = unit_id ? unit_id : "";
    auto bank_it = std::find_if(i2c_dials_.begin(), i2c_dials_.end(),
        [&](const I2cDialBank& b) { return b.unit == unit; });
    if (bank_it == i2c_dials_.end()) {
        i2c_dials_.push_back(I2cDialBank{unit});
        bank_it = std::prev(i2c_dials_.end());
    }
    auto& bank = *bank_it;

    int first_moved = -1;
    for (int d = 0; d < LAB_ENCODERS; ++d) {
        if (clicks[d]) {
            bool consumed = false;
            if (tracks && !sample_pending() &&
                (learn_control_binding_ != 0 || learn_track_ != 0 || learn_i2c_midi_route_ != 0)) {
                consumed = true;
                if (learn_control_binding_ != 0) {
                    const auto* b = tracks->control_bindings.find(learn_control_binding_);
                    const auto parsed = b ? parse_control_path(b->target.data()) : ParsedControlPath{};
                    if (b && parsed && control_source_matches_kind(ControlSourceKind::I2cButton, parsed.kind)) {
                        if (set_control_binding_source(learn_control_binding_, ControlSourceKind::I2cButton, unit.c_str(), 0, d)) {
                            learn_assigned_ = true;
                            parameter_status_ = "8ENC button assigned";
                        }
                    } else {
                        parameter_status_ = "Buttons only bind toggles/triggers";
                    }
                } else {
                    parameter_status_ = "Buttons only bind toggles/triggers";
                }
            } else if (tracks) {
                for (const auto& b : tracks->control_bindings) {
                    if (b.source_kind != ControlSourceKind::I2cButton || b.code != d) continue;
                    if (!cc_source_matches(b.source.data(), unit.c_str())) continue;
                    consumed = true;
                    dispatch_control_action(b.target.data());
                }
            }
            if (consumed) fine[d] = !fine[d]; // Revert poller's Fine toggle when button is bound or used for Learn.
            if (midi_monitor_) midi_monitor_->i2c_encoder(unit, uint8_t(d), 0, true, fine[d]);
        }
        if (deltas[d] != 0) {
            if (first_moved < 0) first_moved = d;
            last_i2c_unit_ = unit;
            last_i2c_dial_ = d;
            last_dial_out = d;
        }
    }

    if (tracks && first_moved >= 0 && !sample_pending()) {
        if (learn_control_binding_ != 0) {
            const auto* b = tracks->control_bindings.find(learn_control_binding_);
            const auto parsed = b ? parse_control_path(b->target.data()) : ParsedControlPath{};
            if (b && parsed && control_source_matches_kind(ControlSourceKind::I2cDial, parsed.kind)) {
                const std::string target_copy(b->target.data());
                if (set_control_binding_source(learn_control_binding_, ControlSourceKind::I2cDial, unit.c_str(), 0, first_moved)) {
                    bank.values[first_moved] = std::clamp(control_path_normal(target_copy.c_str()) * 127.0f, 0.0f, 127.0f);
                    bank.initialized[first_moved] = true;
                    learn_assigned_ = true;
                    parameter_status_ = "8ENC dial assigned";
                }
            } else {
                parameter_status_ = "Dials only bind range controls";
            }
            first_moved = -2; // Consumed by Learn.
        } else if (learn_i2c_midi_route_ != 0) {
            if (set_i2c_midi_route_source(learn_i2c_midi_route_, unit.c_str(), first_moved)) {
                parameter_status_ = "8ENC dial assigned";
                learn_assigned_ = true;
            }
            first_moved = -2; // Consumed by Learn.
        } else if (learn_track_ != 0) {
            const int learned = lab_track_find(&seq.project, learn_track_);
            if (learned >= 0 && !(learn_conflict_.track && learn_conflict_.track == learn_track_)) {
                const int idx = control_index(learned, learn_address_);
                if (control_available(learned, idx, true))
                    assign_learned_i2c_route(learned, idx, unit.c_str(), first_moved);
                else learn_track_ = 0;
            }
            first_moved = -2; // Consumed by Learn.
        }
    }

    if (tracks && first_moved >= 0) {
        const float base_step = float(i2c_unit_step(unit.c_str()));
        bool touched_internal = false;
        for (int d = 0; d < LAB_ENCODERS; ++d) {
            if (deltas[d] == 0) continue;
            // Count matching internal, control-registry, & outgoing MIDI routes for this dial (explicit routes only).
            int internal_count = 0, sole_t = -1, sole_idx = -1;
            for (int t = 0; t < LAB_TRACKS; ++t) {
                if (!seq.project.tracks[t].id) continue;
                for (const auto& r : tracks->parts[t].cc_routes) {
                    if (r.source_kind != CcRouteSource::I2cEncoder || r.cc != d ||
                        !cc_source_matches(r.source.data(), unit.c_str())) continue;
                    ++internal_count;
                    sole_t = t;
                    sole_idx = control_index(t, r.address);
                }
            }
            int ctl_count = 0;
            const char* sole_ctl_target = nullptr;
            for (const auto& b : tracks->control_bindings) {
                if (b.source_kind != ControlSourceKind::I2cDial || b.code != d ||
                    !cc_source_matches(b.source.data(), unit.c_str())) continue;
                ++ctl_count;
                sole_ctl_target = b.target.data();
            }
            int out_count = 0;
            for (const auto& r : tracks->i2c_midi_routes)
                if (r.dial == d && cc_source_matches(r.unit.data(), unit.c_str())) ++out_count;

            const float step = fine[d] ? 1.0f : base_step;
            if (!bank.initialized[d]) {
                if (internal_count == 1 && ctl_count == 0 && out_count == 0 && sole_t >= 0 && sole_idx >= 0 &&
                    control_available(sole_t, sole_idx))
                    bank.values[d] = std::clamp(control_normal(sole_t, sole_idx, control_value(sole_t, sole_idx)) * 127.0f, 0.0f, 127.0f);
                else if (ctl_count == 1 && internal_count == 0 && out_count == 0 && sole_ctl_target)
                    bank.values[d] = std::clamp(control_path_normal(sole_ctl_target) * 127.0f, 0.0f, 127.0f);
                else bank.values[d] = 64.0f;
                bank.initialized[d] = true;
            }
            bank.values[d] = std::clamp(bank.values[d] + float(std::clamp(deltas[d], -32, 32)) * step, 0.0f, 127.0f);
            const int dial_val = int(std::lround(bank.values[d]));
            last_value_out = dial_val;
            if (midi_monitor_) midi_monitor_->i2c_encoder(unit, uint8_t(d), uint8_t(dial_val), false, fine[d]);

            if (internal_count == 0 && ctl_count == 0 && out_count == 0) continue; // Explicit routes only!
            if (internal_count > 0) {
                if (!touched_internal) { prepare_realtime(); touched_internal = true; }
                for (int t = 0; t < LAB_TRACKS; ++t) {
                    if (!seq.project.tracks[t].id) continue;
                    for (const auto& r : tracks->parts[t].cc_routes) {
                        if (r.source_kind != CcRouteSource::I2cEncoder || r.cc != d ||
                            !cc_source_matches(r.source.data(), unit.c_str())) continue;
                        apply_route_value(t, r, dial_val);
                    }
                }
            }
            if (ctl_count > 0) {
                const int raw_d = std::clamp(deltas[d], -32, 32);
                for (const auto& b : tracks->control_bindings) {
                    if (b.source_kind != ControlSourceKind::I2cDial || b.code != d ||
                        !cc_source_matches(b.source.data(), unit.c_str())) continue;
                    const auto parsed = parse_control_path(b.target.data());
                    if (parsed && control_path_uses_relative_dial(parsed.op)) {
                        const int dir_d = b.depth < 0.0f ? -raw_d : raw_d;
                        dispatch_control_relative(b.target.data(), dir_d, fine[d]);
                    } else {
                        dispatch_control_range(b.target.data(), b.amount(dial_val));
                    }
                }
            }
            if (out_count > 0) {
                for (const auto& r : tracks->i2c_midi_routes) {
                    if (r.dial != d || !cc_source_matches(r.unit.data(), unit.c_str())) continue;
                    const char* dest = r.port[0] ? r.port.data() : default_midi_out_.data();
                    if (!dest || !dest[0]) continue;
                    const int cc_val = std::clamp(r.midi_value(dial_val), 0, 127);
                    auto dit = std::find_if(i2c_midi_dedup_.begin(), i2c_midi_dedup_.end(),
                        [&](const I2cMidiDedup& item) { return item.id == r.id; });
                    if (dit == i2c_midi_dedup_.end()) {
                        i2c_midi_dedup_.push_back({r.id, -1});
                        dit = std::prev(i2c_midi_dedup_.end());
                    }
                    if (dit->last_cc_value == cc_val) continue;
                    dit->last_cc_value = cc_val;
                    midi_output(dest, 0, frame_, uint8_t(0xB0 | ((r.channel - 1) & 0x0F)), r.cc, uint8_t(cc_val));
                }
            }
        }
        if (touched_internal) prepare_realtime();
    } else if (last_dial_out >= 0 && last_dial_out < LAB_ENCODERS) {
        last_value_out = int(std::lround(bank.values[last_dial_out]));
    }

    // Update RGB LEDs: unmapped dials are strictly OFF; mapped dials scale brightness with MIDI value 0..127.
    const auto scale_led = [](uint32_t packed, int midi_val) -> std::array<uint8_t, 3> {
        if (!i2c_led_is_custom(packed)) return {0, 0, 0};
        const uint8_t r = i2c_led_r(packed), g = i2c_led_g(packed), b = i2c_led_b(packed);
        if ((r | g | b) == 0) return {0, 0, 0};
        const float norm = std::clamp(float(midi_val) / 127.0f, 0.0f, 1.0f);
        // Smooth brightness ramp: 8% visible floor at MIDI 0 up to safe WS2812B cap (128/255) at MIDI 127.
        const float gain = (128.0f / 255.0f) * (0.08f + 0.92f * std::pow(norm, 1.35f));
        std::array<uint8_t, 3> out{
            uint8_t(std::clamp(int(std::lround(r * gain)), 0, 128)),
            uint8_t(std::clamp(int(std::lround(g * gain)), 0, 128)),
            uint8_t(std::clamp(int(std::lround(b * gain)), 0, 128)),
        };
        if ((out[0] | out[1] | out[2]) == 0) {
            if (r >= g && r >= b) out[0] = 2;
            else if (g >= r && g >= b) out[1] = 2;
            else out[2] = 2;
        }
        return out;
    };

    for (int d = 0; d < LAB_ENCODERS; ++d) {
        int n_int = 0, n_out = 0;
        int first_t = -1, first_idx = -1;
        const char* first_ctl_target = nullptr;
        if (tracks) {
            for (int t = 0; t < LAB_TRACKS; ++t) {
                if (!seq.project.tracks[t].id) continue;
                for (const auto& r : tracks->parts[t].cc_routes) {
                    if (r.source_kind == CcRouteSource::I2cEncoder && r.cc == d &&
                        cc_source_matches(r.source.data(), unit.c_str())) {
                        if (first_t < 0) { first_t = t; first_idx = control_index(t, r.address); }
                        ++n_int;
                    }
                }
            }
            for (const auto& b : tracks->control_bindings) {
                if ((b.source_kind == ControlSourceKind::I2cDial || b.source_kind == ControlSourceKind::I2cButton) &&
                    b.code == d && cc_source_matches(b.source.data(), unit.c_str())) {
                    if (!first_ctl_target && b.source_kind == ControlSourceKind::I2cDial)
                        first_ctl_target = b.target.data();
                    ++n_int;
                }
            }
            for (const auto& r : tracks->i2c_midi_routes)
                if (r.dial == d && cc_source_matches(r.unit.data(), unit.c_str())) ++n_out;
        }

        if (i2c_led_preview_.active && i2c_led_preview_.dial == d &&
            cc_source_matches(i2c_led_preview_.unit.c_str(), unit.c_str())) {
            const uint32_t preview_rgb = i2c_led_is_custom(i2c_led_preview_.color)
                ? i2c_led_preview_.color
                : (n_int > 0 && n_out > 0 ? pack_i2c_led_rgb(240, 160, 48)
                   : n_int > 0 ? pack_i2c_led_rgb(72, 160, 255)
                   : n_out > 0 ? pack_i2c_led_rgb(176, 64, 255)
                   : pack_i2c_led_rgb(72, 160, 255));
            led_colors[d] = scale_led(preview_rgb, 112);
            continue;
        }

        if (n_int == 0 && n_out == 0) {
            led_colors[d] = {0, 0, 0};
            continue;
        }
        int val = 64;
        if (bank.initialized[d]) {
            val = std::clamp(int(std::lround(bank.values[d])), 0, 127);
        } else if (first_t >= 0 && first_idx >= 0 && control_available(first_t, first_idx)) {
            val = std::clamp(int(std::lround(control_normal(first_t, first_idx, control_value(first_t, first_idx)) * 127.0f)), 0, 127);
        } else if (first_ctl_target) {
            val = std::clamp(int(std::lround(control_path_normal(first_ctl_target) * 127.0f)), 0, 127);
        }
        const uint32_t base_rgb = i2c_dial_effective_color(unit.c_str(), d, n_int > 0, n_out > 0);
        led_colors[d] = scale_led(base_rgb, val);
    }
}

bool PolyphonicSession::install_settings(const LabProject& project) {
    if (!lab_project_valid(&project)) return false;
    for (const auto& track : project.tracks) {
        if (track.kind == TRACK_DRUM && !prepare_kit(track.kit_slot, track.engine)) {
            discard_inactive_kits();
            return false;
        }
    }
    panic();
    tracks.reset();
    lab_install(&seq, &project);
    discard_inactive_kits();
    for (int t = 0; t < LAB_TRACKS; ++t)
        if (project.tracks[t].engine == ENGINE_MIDI) {
            refresh_midi_monitor(t);
            reset_external_parameters(t);
        }
    select_encoder_track(project.order[0]);
    return true;
}

PolyphonicSession::PluginSlot PolyphonicSession::prepare_plugin(TrackPart& part, const std::string& preset_uri) {
    PluginSlot slot;
    const auto* info = instrument::lv2_plugin(part.engine.plugin_uri);
    if (!info || !info->is_instrument) { slot.error = "LV2 instrument unavailable"; return slot; }
    slot.instance = instrument::make_lv2(part.engine.plugin_uri, slot.error);
    if (!slot.instance) return slot;
    std::vector<std::pair<std::string, float>> preset_controls;
    if (!preset_uri.empty()) {
        if (!slot.instance->apply_preset(preset_uri, preset_controls, part.plugin_state, slot.error)) {
            slot.instance.reset();
            return slot;
        }
    } else if (!slot.instance->restore(part.plugin_state, slot.error)) {
        slot.instance.reset();
        return slot;
    }
    const auto& params = slot.instance->plugin().parameters;
    slot.ports.assign(part.plugin_controls.size(), -1);
    for (unsigned i = 0; i < params.size(); ++i) {
        auto found = std::find_if(part.plugin_controls.begin(), part.plugin_controls.end(), [&](const auto& c) {
            return c.symbol == params[i].symbol;
        });
        std::optional<float> preset_val;
        for (const auto& pv : preset_controls)
            if (pv.first == params[i].symbol) preset_val = pv.second;
        if (found == part.plugin_controls.end()) {
            if (part.plugin_controls.size() >= track_engine_parameters_max) {
                slot.error = "Plugin control capacity exceeded";
                slot.instance.reset();
                return slot;
            }
            part.plugin_controls.push_back({params[i].symbol, preset_val, 0});
            slot.ports.push_back(i);
            if (preset_val) slot.instance->control(i, *preset_val);
        } else {
            slot.ports[found - part.plugin_controls.begin()] = i;
            if (preset_val) {
                found->base = *preset_val;
                slot.instance->control(i, *preset_val);
            } else if (found->base) {
                slot.instance->control(i, *found->base);
            }
        }
    }
    return slot;
}

int PolyphonicSession::add_plugin(const std::string& uri, std::string& error) {
    if (!tracks || playing() || track_transport.taking() || track_transport.pending_take()) {
        error = "Stop before adding an instrument";
        return -1;
    }
    TrackPart candidate;
    candidate.engine = {TrackType::Plugin, uri};
    auto plugin = prepare_plugin(candidate);
    if (!plugin.instance) { error = std::move(plugin.error); return -1; }
    const int t = add_track(ENGINE_MIDI, "LV2");
    if (t < 0) { error = "Track limit reached"; return -1; }
    auto& track = seq.project.tracks[t];
    std::bitset<17> used;
    for (const auto& other : seq.project.tracks) if (other.id && other.id != track.id) used.set(other.channel);
    for (int ch = 1; ch <= 16; ++ch) if (!used[ch]) { track.channel = ch; break; }
    auto& part = tracks->parts[t];
    part.engine = std::move(candidate.engine);
    part.plugin_controls = std::move(candidate.plugin_controls);
    plugins_[t] = std::move(plugin);
    return t;
}

bool PolyphonicSession::replace_plugin(int t, const std::string& uri, bool discard, std::string& error,
                                       const std::string& preset_uri) {
    if (!tracks || t < 0 || t >= LAB_TRACKS || !seq.project.tracks[t].id || playing() ||
        track_transport.taking() || track_transport.pending_take() || sample_pending()) {
        error = "Stop before changing an instrument";
        return false;
    }
    if (!is_plugin(t)) {
        const auto* descriptor = instrument::lv2_plugin(uri);
        if (!descriptor || !descriptor->is_instrument || !descriptor->unavailable.empty()) {
            error = descriptor && descriptor->is_instrument ? descriptor->unavailable : "LV2 instrument not installed";
            return false;
        }
        error.clear();
        if (change_track_type(t, ENGINE_MIDI, discard, uri, -1, &error, preset_uri)) return true;
        if (error.empty()) error = "Could not assign LV2 instrument";
        return false;
    }
    if (tracks->parts[t].engine.plugin_uri == uri && preset_uri.empty()) {
        if (plugins_[t].instance && !plugins_[t].instance->failed()) return true;
        return reset_plugin_state(t, error);
    }
    auto candidate = *tracks;
    if (tracks->parts[t].engine.plugin_uri == uri) {
        auto& part = candidate.parts[t];
        part.plugin_state = {};
        for (auto& c : part.plugin_controls) c.base.reset();
        auto staged = prepare_plugin(part, preset_uri);
        if (!staged.instance) { error = std::move(staged.error); return false; }
        release_engine_auditions(t);
        tracks->parts[t] = std::move(part);
        plugins_[t] = std::move(staged);
        parameters_[t] = {};
        track_overrides_[t].set.reset();
        if (learn_track_ == seq.project.tracks[t].id) learn_track_ = 0;
        if (sample_status_slot_ == t) sample_status_.clear();
        ++seq.revision;
        return true;
    }
    if (!candidate.assign(candidate.parts[t].owner, {TrackType::Plugin, uri}, discard)) {
        error = "Shift+Enter discards incompatible automation";
        return false;
    }
    auto& part = candidate.parts[t];
    auto staged = prepare_plugin(part, preset_uri);
    if (!staged.instance) { error = std::move(staged.error); return false; }
    release_engine_auditions(t);
    tracks->parts[t] = std::move(part);
    plugins_[t] = std::move(staged);
    parameters_[t] = {};
    track_overrides_[t].set.reset();
    if (learn_track_ == seq.project.tracks[t].id) learn_track_ = 0;
    if (sample_status_slot_ == t) sample_status_.clear();
    ++seq.revision;
    return true;
}

bool PolyphonicSession::reset_plugin_state(int t, std::string& error) {
    if (!is_plugin(t) || playing() || track_transport.pending_take() || track_transport.taking() || sample_pending()) {
        error = "Stop before resetting LV2 state";
        return false;
    }
    auto part = tracks->parts[t];
    const bool retry = !plugins_[t].instance || plugins_[t].instance->failed();
    if (!retry) {
        part.plugin_state = {};
        for (auto& c : part.plugin_controls) c.base.reset();
    }
    auto staged = prepare_plugin(part);
    if (!staged.instance) { error = std::move(staged.error); return false; }
    release_engine_auditions(t);
    tracks->parts[t] = std::move(part);
    plugins_[t] = std::move(staged);
    parameters_[t] = {};
    track_overrides_[t].set.reset();
    if (learn_track_ == seq.project.tracks[t].id) learn_track_ = 0;
    if (sample_status_slot_ == t) sample_status_.clear();
    ++seq.revision;
    return true;
}

bool PolyphonicSession::read_sample_wav(const std::filesystem::path& path, std::vector<uint8_t>& bytes, std::string& error) {
    error.clear();
    bytes.clear();
    std::error_code ec;
    const auto regular = std::filesystem::is_regular_file(path, ec);
    const auto size = ec || !regular ? 0 : std::filesystem::file_size(path, ec);
    if (ec || size < 44 || size > instrument::lv2_asset_max) {
        error = "Use a readable WAV up to 8 MiB";
        return false;
    }
    bytes.resize(size);
    std::ifstream file(path, std::ios::binary);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), bytes.size()) ||
        std::memcmp(bytes.data(), "RIFF", 4) || std::memcmp(bytes.data() + 8, "WAVE", 4)) {
        bytes.clear();
        error = "Invalid WAV file";
        return false;
    }
    return true;
}

bool PolyphonicSession::can_load_sample(int t, std::string& error) const {
    error.clear();
    if (t < 0 || t >= LAB_TRACKS || !is_plugin(t) || !plugins_[t].instance || plugins_[t].instance->failed()) {
        error = "LV2 instrument unavailable";
        return false;
    }
    if (sample_pending() || playing() || track_transport.taking() || track_transport.pending_take()) {
        error = "Stop and finish pending work before loading a sample";
        return false;
    }
    return true;
}

bool PolyphonicSession::begin_sample_stage(int t, const std::filesystem::path& path,
                                           std::vector<uint8_t> bytes, SampleStage& stage, std::string& error) {
    if (!can_load_sample(t, error)) return false;
    if (bytes.size() < 44 || bytes.size() > instrument::lv2_asset_max) {
        error = "Use a readable WAV up to 8 MiB";
        return false;
    }
    auto impl = std::make_unique<SampleStage::Impl>();
    impl->slot = t;
    impl->owner = tracks->parts[t].owner;
    impl->uri = tracks->parts[t].engine.plugin_uri;
    impl->candidate = tracks->parts[t];
    impl->path = path;
    impl->bytes = std::move(bytes);
    stage.impl_ = std::move(impl);
    history.save_state(*this);
    sample_slot_ = sample_status_slot_ = t;
    sample_external_ = true;
    sample_status_.clear();
    return true;
}

void PolyphonicSession::abort_sample_stage(int t, const std::string& status) {
    if (sample_slot_ != t) return;
    sample_slot_ = -1;
    sample_external_ = false;
    sample_stage_.reset();
    sample_status_slot_ = t;
    sample_status_ = status;
}

bool PolyphonicSession::commit_sample_stage(SampleStage& stage, RetiredResources& retired) {
    if (!stage.impl_) {
        sample_slot_ = -1;
        sample_external_ = false;
        return false;
    }
    const auto& s = *stage.impl_;
    const int slot = s.slot;
    const bool same_target = tracks && sample_slot_ == slot && slot >= 0 && slot < LAB_TRACKS && !playing() &&
        tracks->parts[slot].owner == s.owner && tracks->parts[slot].engine.plugin_uri == s.uri;
    bool ok = false;
    if (s.ready && same_target) {
        auto& stored = tracks->parts[slot].plugin_state;
        std::swap(stored, stage.impl_->state);
        if (tracks->valid(seq.project)) {
            release_engine_auditions(slot);
            if (!retired.impl_) retired.impl_ = std::make_unique<RetiredResources::Impl>();
            if (plugins_[slot].instance) retired.impl_->plugins.push_back(std::move(plugins_[slot]));
            plugins_[slot] = std::move(stage.impl_->staged);
            parameters_[slot] = {};
            sample_status_ = "Sample ready";
            history.describe("Load LV2 sample");
            ++seq.revision;
            ok = true;
        } else {
            std::swap(stored, stage.impl_->state);
            sample_status_ = "Project asset limit";
        }
    } else if (sample_slot_ == slot) {
        sample_status_ = "Sample load failed";
    }
    if (sample_slot_ == slot) {
        sample_slot_ = -1;
        sample_external_ = false;
    }
    return ok;
}

bool PolyphonicSession::plugin_sample(int t, const std::filesystem::path& path, std::string& error) {
    if (!can_load_sample(t, error)) return false;
    std::vector<uint8_t> bytes;
    if (!read_sample_wav(path, bytes, error)) return false;
    auto stage = std::make_unique<SampleStage>();
    if (!begin_sample_stage(t, path, std::move(bytes), *stage, error)) return false;
    if (!stage->prepare(error)) {
        abort_sample_stage(t, {});
        return false;
    }
    sample_external_ = false;
    sample_stage_ = std::move(stage);
    return true;
}

bool PolyphonicSession::capture_plugin_state(int t, instrument::Lv2State& state, std::string& error) {
    auto& slot = plugins_[t];
    return !slot.instance || slot.instance->failed() || slot.instance->save(state, error);
}

void PolyphonicSession::cache_plugin_states(const TrackProject& copy) {
    for (int t = 0; t < LAB_TRACKS; ++t) {
        if (is_plugin(t)) tracks->parts[t].plugin_state = copy.parts[t].plugin_state;
        for (int slot = 0; slot < instrument::kTrackFxSlots; ++slot)
            tracks->parts[t].fx_slots[slot].lv2_state = copy.parts[t].fx_slots[slot].lv2_state;
    }
    history.save_state(*this);
}

std::string PolyphonicSession::plugin_error(int t) const {
    if (plugins_[t].instance && plugins_[t].instance->failed()) return "LV2 process stopped responding";
    return plugins_[t].error;
}

unsigned PolyphonicSession::plugin_overflows() const {
    unsigned total = 0;
    for (const auto& slot : plugins_) if (slot.instance) total += slot.instance->overflows();
    return total;
}

const instrument::Lv2Parameter* PolyphonicSession::plugin_parameter(int t, int index) const {
    const auto& slot = plugins_[t];
    if (!slot.instance || index < 0 || size_t(index) >= slot.ports.size() || slot.ports[index] < 0) return nullptr;
    return &slot.instance->plugin().parameters[slot.ports[index]];
}
unsigned PolyphonicSession::engine_control_count(int t) const {
    if (is_audio(t)) return 0;
    if (is_plugin(t)) return tracks->parts[t].plugin_controls.size();
    if (!tracks && descriptor(t).engine == ENGINE_AMY) return AMY_LEGACY_PARAMS;
    return descriptor(t).parameter_count;
}
unsigned PolyphonicSession::control_count(int t) const {
    unsigned count = engine_control_count(t);
    if (audio_track(t)) for (const auto& fx : tracks->parts[t].fx_slots) count += fx.params.size();
    return count;
}
unsigned PolyphonicSession::bank(int t) const {
    return is_plugin(t) ? tracks->parts[t].plugin_bank : control_bank(t).bank;
}
int PolyphonicSession::control_cc(int t, int index) const {
    const int address = control_address(t, index);
    if (address < 0) return 0;
    if (tracks) {
        const auto* route = tracks->parts[t].cc_routes.find(address);
        return route ? route->cc + 1 : 0;
    }
    if (address >= track_fx_base) {
        const int relative = address - track_fx_base;
        return tracks->parts[t].fx_cc[relative / instrument::kFxMaxParams][relative % instrument::kFxMaxParams];
    }
    return is_plugin(t) ? tracks->parts[t].plugin_controls[index].cc : control_bank(t).cc[index];
}
bool PolyphonicSession::control_available(int t, int index, bool automate) const {
    const int address = control_address(t, index);
    if (address < 0) return false;
    if (address >= track_fx_base) return internal_fx_parameter(t, address) || lv2_fx_parameter(t, address);
    if (is_plugin(t)) return plugin_parameter(t, index) != nullptr;
    return lab_parameter_available(&seq.project, t, index) &&
        (!automate || (descriptor(t).parameters[index].automatable && control_active(t, index)));
}

bool PolyphonicSession::control_active(int t, int index) const {
    if (tracks && seq.project.tracks[t].engine == ENGINE_PCM && unsigned(index) < PCM_PADS * PCM_STRIDE) {
        const int lane = index / PCM_STRIDE;
        const auto& kit = tracks->parts[t].pcm;
        if (!kit) return false;
        const auto& pad = kit->pads[lane];
        const int field = index % PCM_STRIDE;
        if (field == instrument::Hold || field == instrument::FilterHold) return !pad.gated;
        if (field == instrument::Start || field == instrument::End) return bool(pad.audio);
    }
    if (is_plugin(t) || seq.project.tracks[t].engine != ENGINE_AMY || index < AMY_DX_OP1 || index >= AMY_DX_PITCH_EG)
        return true;
    const int field = (index - AMY_DX_OP1) % AMY_OP_PARAMS;
    if (field != AMY_OP_RATIO && field != AMY_OP_FIXED) return true;
    return int(control_base(t, index - field)) == (field == AMY_OP_FIXED ? 1 : 0);
}
bool PolyphonicSession::cc_in_use(int slot, int index, int cc) const {
    for (int t = 0; t < LAB_TRACKS; ++t) {
        if (!seq.project.tracks[t].id || seq.project.tracks[t].channel != seq.project.tracks[slot].channel) continue;
        for (unsigned i = 0; i < control_count(t); ++i)
            if ((t != slot || int(i) != index) && control_cc(t, i) == cc + 1) return true;
        if (tracks && !audio_track(t))
            for (const auto& row : tracks->parts[t].fx_cc)
                if (std::find(row.begin(), row.end(), cc + 1) != row.end()) return true;
    }
    return false;
}
bool PolyphonicSession::track_override(int t, int index) const {
    const auto& cursor = track_transport.cursor(t);
    const auto& row = track_overrides_[t];
    return playing() && cursor.pattern && row.origin == cursor.origin && row.set[index];
}
float PolyphonicSession::control_value(int t, int index) const {
    if (!control_available(t, index)) return 0;
    const int address = control_address(t, index);
    if (!control_active(t, index)) return control_base(t, index);
    if (tracks && track_override(t, address)) return track_overrides_[t].values[address];
    const auto& cursor = track_transport.cursor(t);
    if (tracks && playing() && cursor.has_automation[address])
        return address >= track_fx_base ? control_adjust(t, index, cursor.automation[address], 0) : cursor.automation[address];
    return control_base(t, index);
}
bool PolyphonicSession::control_overridden(int t, int index) const {
    const int address = control_address(t, index);
    return tracks && address >= 0 && track_override(t, address);
}
float PolyphonicSession::control_base(int t, int index) const {
    if (!control_available(t, index)) return 0;
    const int address = control_address(t, index);
    if (address >= track_fx_base) {
        const int relative = address - track_fx_base;
        return tracks->parts[t].fx_slots[relative / instrument::kFxMaxParams].params[relative % instrument::kFxMaxParams];
    }
    if (const auto* param = plugin_parameter(t, index))
        return tracks->parts[t].plugin_controls[index].base.value_or(param->initial);
    if (seq.project.tracks[t].engine == ENGINE_AMY) {
        if (amy_parameter_wide(index)) {
            const int edited = lab_amy_edit(&seq.project, t, index);
            return edited == AMY_UNSET_EDIT ? amy_driver_rom_value(t, index) : edited;
        }
        if (index != AMY_PARAM_LEVEL && index != AMY_PARAM_PAN &&
            seq.project.synth_base[t][index] == 0 &&
            (index == AMY_PARAM_SUSTAIN || index == AMY_PARAM_WAVE || index == AMY_PARAM_FM_FEEDBACK))
            return amy_driver_rom_value(t, index);
    }
    return lab_parameter_base(&seq.project, t, index);
}
float PolyphonicSession::control_normal(int t, int index, float value) const {
    if (!control_available(t, index)) return 0;
    const int address = control_address(t, index);
    const auto fraction = [value](float min, float max, bool logarithmic) {
        if (max <= min) return 0.f;
        const float clamped = std::clamp(value, min, max);
        if (logarithmic && min > 0) return std::log(clamped / min) / std::log(max / min);
        return (clamped - min) / (max - min);
    };
    if (const auto* param = internal_fx_parameter(t, address))
        return fraction(param->minimum, param->maximum, param->logarithmic);
    if (const auto* param = address >= track_fx_base ? lv2_fx_parameter(t, address) : plugin_parameter(t, index))
        return fraction(param->minimum, param->maximum, param->logarithmic);
    const auto& param = descriptor(t).parameters[index];
    if (seq.project.tracks[t].engine == ENGINE_AMY && param.unit &&
        std::string_view(param.unit) == "ms" && param.minimum == 0 && param.maximum > 0) {
        const float clamped = std::clamp(value, 0.f, float(param.maximum));
        return std::log1p(clamped / 10.f) / std::log1p(float(param.maximum) / 10.f);
    }
    return fraction(param.minimum, param.maximum, false);
}
float PolyphonicSession::control_adjust(int t, int index, float value, int steps) const {
    const int address = control_address(t, index);
    if (address < 0) return value;
    if (address >= track_fx_base) {
        if (const auto* p = internal_fx_parameter(t, address)) return p->adjust(value, steps);
        if (const auto* p = lv2_fx_parameter(t, address)) return steps ? p->adjust(value, steps) : p->clamp(value);
        return value;
    }
    if (const auto* param = plugin_parameter(t, index)) return param->adjust(value, steps);
    if (is_plugin(t)) return value;
    const auto& d = descriptor(t).parameters[index];
    if (seq.project.tracks[t].engine == ENGINE_AMY) {
        if (d.choices) steps = (steps > 0) - (steps < 0);
        if (amy_parameter_wide(index))
            return lab_clamp(int(std::round(value)) + steps, d.minimum, d.maximum);
    }
    return lab_clamp(int(value) + steps, d.minimum, d.maximum);
}
float PolyphonicSession::engine_control_adjust(int t, int index, float value, int direction, bool coarse) const {
    if (seq.project.tracks[t].engine == ENGINE_PCM && unsigned(index) < descriptor(t).parameter_count &&
        descriptor(t).parameters[index].choices) return control_adjust(t, index, value, direction);
    if (!coarse) return control_adjust(t, index, value, direction);
    if (const auto* port = plugin_parameter(t, index)) {
        if (port->semitones) return port->clamp(value + 12 * direction);
    } else if (!is_plugin(t) && unsigned(index) < descriptor(t).parameter_count) {
        const auto unit = std::string_view(descriptor(t).parameters[index].unit);
        if (unit == "st") {
            const int precision = seq.project.tracks[t].engine == ENGINE_AMY ? amy_parameter_precision(index) : 1;
            return control_adjust(t, index, value, 12 * direction * precision);
        }
        if (seq.project.tracks[t].engine == ENGINE_AMY && unit == "ms") {
            const int ref = int(std::round(value)) + (direction > 0 ? 0 : -1);
            const int step = ref < 200 ? 10 : ref < 2000 ? 50 : ref < 10000 ? 250 : 1000;
            return control_adjust(t, index, value, step * direction);
        }
    }
    return control_adjust(t, index, value, 10 * direction);
}
std::string PolyphonicSession::control_name(int t, int index) const {
    const int address = control_address(t, index);
    if (address < 0) return {};
    if (address >= track_fx_base) {
        const auto label = "S" + std::to_string((address - track_fx_base) / instrument::kFxMaxParams + 1) + " ";
        if (const auto* p = internal_fx_parameter(t, address)) return label + p->name;
        if (const auto* p = lv2_fx_parameter(t, address)) return label + p->name;
        return label + "Unavailable";
    }
    if (const auto* p = plugin_parameter(t, index)) return p->name;
    if (is_plugin(t)) return tracks->parts[t].plugin_controls[index].symbol;
    return descriptor(t).parameters[index].name;
}
std::string PolyphonicSession::control_text(int t, int index, float value) const {
    const int address = control_address(t, index);
    if (address < 0) return {};
    if (const auto* p = internal_fx_parameter(t, address)) return p->format(value);
    const auto* p = address >= track_fx_base ? lv2_fx_parameter(t, address) : plugin_parameter(t, index);
    if (p) {
        for (const auto& choice : p->choices) if (choice.first == value) return choice.second;
        if (p->toggle) return value == p->maximum ? "On" : "Off";
        std::ostringstream text;
        text << std::setprecision(5) << value;
        if (!p->unit.empty()) text << ' ' << p->unit;
        return text.str();
    }
    if (address >= track_fx_base || is_plugin(t)) return {};
    const auto& control = descriptor(t).parameters[index];
    if (seq.project.tracks[t].engine == ENGINE_PCM && descriptor(t).parameters[index].voice) {
        using namespace instrument;
        const int raw = int(value);
        if (index >= PCM_LFO_BASE) {
            if ((index - PCM_LFO_BASE) % PCM_LFO_STRIDE >= LfoFrequency)
                return std::to_string(raw / 10) + "." + std::to_string(raw % 10) + " Hz";
        } else switch (index % PCM_STRIDE) {
            case Coarse: return std::to_string(raw - 24) + " st";
            case Fine: return std::to_string(raw - 100) + " ct";
            case Pan: return std::to_string(raw - 50) + "%";
            case Amount: return std::to_string(raw - 100) + "%";
            case Cutoff: return std::to_string(int(20 * std::exp2(raw / 20.0))) + " Hz";
            case Crush: return raw ? std::to_string(16 - raw) + " bit" : "Off";
            case Hold: case FilterHold: if (raw == 200) return "Sample"; break;
        }
        if (std::string_view(control.unit) == "ms") return std::to_string(pcm_ms(raw)) + " ms";
    }
    if (control.choices && value >= control.minimum && value <= control.maximum)
        return control.choices[int(value) - control.minimum];
    if (seq.project.tracks[t].engine == ENGINE_AMY && index == AMY_PARAM_CUTOFF)
        return std::to_string(int(value) - 48) + "st";
    if (seq.project.tracks[t].engine == ENGINE_AMY && index == AMY_PARAM_PAN) {
        const int pan = int(value) - 50;
        return pan == 0 ? "C" : std::string(pan < 0 ? "L" : "R") + std::to_string(std::abs(pan));
    }
    if (seq.project.tracks[t].engine == ENGINE_AMY && index >= AMY_LEGACY_PARAMS) {
        if (index >= AMY_DX_OP1 && index < AMY_DX_PITCH_EG && (index - AMY_DX_OP1) % AMY_OP_PARAMS == AMY_OP_BREAKPOINT) {
            const int pitch = int(value) + 9; // DX7 39 = C3 (MIDI 48).
            return std::string(pitch_names[pitch % 12]) + std::to_string(pitch / 12 - 1);
        }
        const int precision = amy_parameter_precision(index);
        std::ostringstream text;
        text << std::fixed << std::setprecision(precision == 1000 ? 3 : precision == 100 ? 2 : precision == 10 ? 1 : 0)
             << value / precision << control.unit;
        return text.str();
    }
    return std::to_string(int(value)) + (control.unit ? control.unit : "");
}

bool PolyphonicSession::pattern_control(int t, PatternId id, int step, int index, std::optional<float> value) {
    if (!tracks || !control_available(t, index, true)) return false;
    auto* pattern = tracks->parts[t].find(id);
    if (!pattern || track_transport.protects(id) || sample_pending()) return false;
    if (value) {
        if (!std::isfinite(*value)) return false;
        if (const auto* param = plugin_parameter(t, index)) *value = param->clamp(*value);
        else *value = control_adjust(t, index, *value, 0);
    }
    index = control_address(t, index);
    if (step < 0 || step >= pattern->steps) return false;
    uint32_t tick = unsigned(step) * LAB_STEP;
    for (auto point : pattern->points)
        if (point.tick / LAB_STEP == unsigned(step) && point.parameter == index) tick = std::max(tick, point.tick);
    if (value && !tracks->content_room() && std::none_of(pattern->points.begin(), pattern->points.end(),
        [&](auto point) { return point.tick == tick && point.parameter == index; })) return false;
    if (!pattern->point_at(tick, index, value)) return false;
    if (playing() && track_transport.cursor(t).active == id)
        track_transport.refresh(*tracks, seq.project, t, false);
    ++seq.revision;
    return true;
}

void PolyphonicSession::publish_overdub() {
    std::array<std::pair<TrackPattern*, int>, 512> changed{};
    unsigned count = 0;
    auto room = tracks->content_room();
    const auto mark = [&](TrackPattern* pattern, int slot) {
        const auto end = changed.begin() + count;
        if (std::none_of(changed.begin(), end, [pattern](const auto& entry) { return entry.first == pattern; })) {
            *end = {pattern, slot};
            ++count;
        }
    };
    bool overdubbed = false;
    for (unsigned i = 0; i < dub_note_count_; ++i) {
        const auto& captured = dub_notes_[i];
        auto* pattern = tracks->parts[captured.slot].find(captured.pattern);
        if (!pattern || captured.note.start >= pattern->duration() || pattern->notes.size() == track_notes_max || !room) {
            parameter_status_ = "Overdub note could not be stored";
            continue;
        }
        auto note = captured.note;
        if (!tracks->parts[captured.slot].pcm_active) note.duration = std::min(note.duration, pattern->duration() - note.start);
        pattern->notes.push_back(note);
        --room;
        mark(pattern, captured.slot);
        overdubbed = true;
    }
    for (unsigned i = 0; i < track_write_count_; ++i) {
        const auto& point = track_writes_[i];
        auto* pattern = tracks->parts[point.slot].find(point.pattern);
        if (!pattern || track_transport.pending_take() ||
            (!room && std::none_of(pattern->points.begin(), pattern->points.end(), [&](auto p) {
                return p.tick == point.tick && p.parameter == point.index;
            }))) {
            parameter_status_ = "Automation point could not be stored";
            continue;
        }
        const auto previous = pattern->points.size();
        if (!pattern->edit_point(point.tick, point.index, point.value)) {
            parameter_status_ = "Automation point could not be stored";
            continue;
        }
        room -= pattern->points.size() - previous;
        mark(pattern, point.slot);
    }
    dub_note_count_ = track_write_count_ = 0;
    for (unsigned i = 0; i < count; ++i) {
        const auto [pattern, slot] = changed[i];
        pattern->prepare();
        if (track_transport.cursor(slot).active == pattern->id)
            track_transport.refresh(*tracks, seq.project, slot, false);
    }
    if (overdubbed) history.describe("Overdub note");
    if (count) ++seq.revision;
}
void PolyphonicSession::refresh_performance_controls(int track) {
    track_overrides_[track].set.reset();
    track_transport.cursor(track).automation_dirty = true;
    parameters_[track].step = -2;
}

bool PolyphonicSession::dubbing(int slot) const {
    if (!dub_ || !playing() || track_transport.preroll() || sample_pending() ||
        track_transport.taking() || track_transport.pending_take())
        return false;
    const auto& part = tracks->parts[slot];
    return part.owner == encoder_track_ && track_transport.cursor(slot).active == part.selected;
}

bool PolyphonicSession::recording_control(int slot, int index) const {
    return control_available(slot, index, true) && (track_transport.recording_points(slot) || dubbing(slot));
}

void PolyphonicSession::record_dub_note(int slot, int pitch, int velocity) {
    if (!velocity || pitch < 0 || pitch > 127 || !dubbing(slot) || dub_note_count_ == dub_notes_.size()) return;
    const auto& cursor = track_transport.cursor(slot);
    const auto snap = track_transport.capture_snap(*tracks, slot);
    if (snap.wrapped)
        track_transport.suppress_zero_attack(slot, cursor.active, pitch, cursor.origin + cursor.pattern->duration());
    const auto duration = seq.project.tracks[slot].kind == TRACK_DRUM && !tracks->parts[slot].pcm_active ? 1u : dub_length_;
    dub_notes_[dub_note_count_++] = {slot, cursor.active,
        {snap.tick, std::min(duration, cursor.pattern->duration() - snap.tick), uint8_t(pitch), uint8_t(velocity)}};
}

void PolyphonicSession::start_play_dub(int slot, int pitch, int velocity, int key_slot) {
    if (!dubbing(slot)) return;
    auto& held = play_dubs_[key_slot];
    const auto& cursor = track_transport.cursor(slot);
    const int swing = cursor.pattern->straight_time ? 50 : cursor.swing;
    const auto snap = track_transport.capture_snap(*tracks, slot);
    if (snap.wrapped)
        track_transport.suppress_zero_attack(slot, cursor.active, pitch, cursor.origin + cursor.pattern->duration());
    const bool quantized = effective_input_quantize(*tracks, slot) != InputQuantize::Off;
    held = {tracks->parts[slot].owner,
        {slot, cursor.active, {snap.tick, 0, uint8_t(pitch), uint8_t(velocity)}},
        swing, phrase_unwarp(track_transport.position(), swing), quantized};
}

void PolyphonicSession::finish_play_dub(PlayDub& held) {
    if (!held.owner) return;
    const auto capture = std::exchange(held, {});
    if (dub_note_count_ == dub_notes_.size()) return;
    auto note = capture.captured;
    const auto& part = tracks->parts[note.slot];
    const auto* pattern = part.owner == capture.owner ? part.find(note.pattern) : nullptr;
    if (!pattern || note.note.start >= pattern->duration()) return;
    const auto elapsed = std::llround(phrase_unwarp(track_transport.position(), capture.swing) - capture.down_tick);
    const int64_t min_gate = capture.quantized ? int64_t(input_quantize_min_gate) : 1;
    const auto maximum = part.pcm_active ? pattern->duration() : pattern->duration() - note.note.start;
    note.note.duration = uint32_t(std::clamp<int64_t>(elapsed, min_gate, maximum));
    dub_notes_[dub_note_count_++] = note;
}

void PolyphonicSession::finish_play_dubs(TrackId owner) {
    for (auto& row : midi_pad_dubs_) for (auto& held : row)
        if (held.owner && (!owner || held.owner == owner)) finish_play_dub(held);
    for (auto& held : play_dubs_)
        if (!owner || held.owner == owner) finish_play_dub(held);
}

bool PolyphonicSession::arm_track_take(int slot, PatternId id, unsigned count_in_ticks) {
    if (!track_transport.arm(*tracks, slot, id, count_in_ticks)) return false;
    if (track_transport.taking()) finish_play_dubs(tracks->parts[slot].owner);
    return true;
}

bool PolyphonicSession::set_control(int t, int index, float value, bool engine_gesture) {
    if (sample_pending() || !control_available(t, index) || !control_active(t, index) || !std::isfinite(value)) return false;
    if (!tracks) return set_parameter(t, index, int(value));
    auto& cursor = track_transport.cursor(t);
    const int address = control_address(t, index);
    const auto* plugin = plugin_parameter(t, index);
    value = plugin ? plugin->clamp(value) : control_adjust(t, index, value, 0);
    const bool take = track_transport.recording_points(t) && control_available(t, index, true);
    const bool dub = engine_gesture && dubbing(t) && control_available(t, index, true);
    if (track_transport.owns_take(t) && !take) {
        parameter_status_ = "Wait for TAKE capture";
        return false;
    }
    const bool manual = !plugin && address < track_engine_parameters_max && seq.project.tracks[t].engine == ENGINE_AMY &&
        !descriptor(t).parameters[index].automatable;
    if (take || dub || (write_automation_ && !manual)) {
        if (!playing() || !cursor.pattern) { parameter_status_ = "Play before writing"; return false; }
        if (!control_available(t, index, true)) { parameter_status_ = "Control cannot be automated"; return false; }
        if (control_value(t, index) == value) return true;
        if (!take && (track_write_count_ == track_writes_.size() || track_transport.pending_take())) {
            parameter_status_ = "Automation write queue unavailable";
            return false;
        }
        const auto tick = track_transport.recording_tick(t);
        const auto store = [&](uint32_t at, float sample) {
            if (take) track_transport.record_point(t, address, sample, at);
            else track_writes_[track_write_count_++] = {t, cursor.active, at, address, sample};
        };
        const bool continuous = plugin ? !(plugin->integer || plugin->toggle || plugin->enumeration) :
            address < track_engine_parameters_max && !descriptor(t).parameters[index].choices &&
                (seq.project.tracks[t].engine != ENGINE_AMY || index != AMY_DX_ALGORITHM);
        if (engine_gesture && (take || dub) && continuous) {
            if (const auto& previous = last_engine_write_; previous && previous->origin == cursor.origin &&
                previous->point.slot == t && previous->point.pattern == cursor.active &&
                previous->point.index == address && previous->point.tick < tick) {
                const auto distance = tick - previous->point.tick;
                const auto stride = unsigned(PHRASE_BEAT / 32);
                const auto intermediate = (distance - 1) / stride;
                if (distance <= PHRASE_BEAT && (take || track_write_count_ + intermediate < track_writes_.size())) {
                    for (unsigned offset = stride; offset < distance; offset += stride) {
                        const auto sample = previous->point.value +
                            (value - previous->point.value) * (float(offset) / distance);
                        store(previous->point.tick + offset, plugin ? sample : std::round(sample));
                    }
                }
            }
            last_engine_write_ = EngineWrite{{t, cursor.active, tick, address, value}, cursor.origin};
        }
        store(tick, value);
        cursor.automation[address] = value;
        cursor.has_automation.set(address);
        cursor.automation_dirty = true;
        parameter_status_ = "Writing automation";
        return true;
    }
    if (address >= track_fx_base) {
        const int relative = address - track_fx_base;
        auto& fx = tracks->parts[t].fx_slots[relative / instrument::kFxMaxParams];
        auto& base = fx.params[relative % instrument::kFxMaxParams];
        if (base != value) { base = value; ++seq.revision; }
    } else if (plugin) {
        auto& base = tracks->parts[t].plugin_controls[index].base;
        if (base != value) { base = value; ++seq.revision; }
    } else if (!set_parameter(t, index, int(value))) return false;
    if (playing() && cursor.pattern && control_available(t, index, true)) {
        auto& row = track_overrides_[t];
        if (row.origin != cursor.origin) row.set.reset();
        row.origin = cursor.origin;
        row.set.set(address);
        row.values[address] = value;
    }
    parameters_[t].step = -2;
    return true;
}

bool PolyphonicSession::install(const LabProject& settings) {
    if (!install_settings(settings)) return false;
    sample_stage_.reset();
    sample_slot_ = -1;
    sample_external_ = false;
    retired_.reset();
    for (auto& plugin : plugins_) plugin = {};
    for (auto& rack : fx_racks_) rack = {};
    sample_status_.clear();
    history.reset(*this, true);
    return true;
}

bool PolyphonicSession::install_tracks(const LabProject& settings, TrackProject project, bool reuse, int required_plugin,
                                       bool restore_state, std::string* plugin_error) {
    if (sample_pending() && reuse) return false;
    auto prepared = prepare_tracks(settings, std::move(project), reuse ? this : nullptr, required_plugin, restore_state,
        plugin_error);
    return prepared && install_tracks(settings, *prepared);
}

std::unique_ptr<PolyphonicSession::PreparedTracks> PolyphonicSession::prepare_tracks(const LabProject& settings,
    TrackProject project, LoadProgress progress, const std::atomic<bool>* cancel) {
    return prepare_tracks(settings, std::move(project), nullptr, -1, false, nullptr, std::move(progress), cancel);
}

std::unique_ptr<PolyphonicSession::PreparedTracks> PolyphonicSession::prepare_tracks(const LabProject& settings,
    TrackProject project, const PolyphonicSession* previous, int required_plugin, bool restore_state, std::string* plugin_error,
    LoadProgress progress, const std::atomic<bool>* cancel, PluginSlot* ready) {
    if (!project.valid(settings)) return {};
    const auto cancelled = [&] { return cancel && cancel->load(std::memory_order_acquire); };
    if (cancelled()) return {};

    // Count LV2 instruments and effects to report truthful multi-phase progress.
    int total_lv2 = 0;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const auto& part = project.parts[t];
        if (!part.owner) continue;
        if (part.engine.type != TrackType::Midi) {
            const bool retain_rack = previous && previous->audio_track(t) &&
                part.owner == previous->tracks->parts[t].owner && part.fx_slots == previous->tracks->parts[t].fx_slots;
            if (!retain_rack) {
                for (const auto& fx : part.fx_slots)
                    if (fx.kind == instrument::FxKind::Lv2Effect && !fx.lv2_uri.empty()) ++total_lv2;
            }
        }
        if (part.engine.type == TrackType::Plugin) {
            const bool retain_plugin = previous && t != required_plugin && previous->is_plugin(t) &&
                previous->tracks->parts[t].owner == part.owner &&
                previous->tracks->parts[t].engine.plugin_uri == part.engine.plugin_uri &&
                (!restore_state || previous->tracks->parts[t].plugin_state == part.plugin_state);
            if (!retain_plugin) ++total_lv2;
        }
    }
    int done_lv2 = 0;
    float max_progress = 0.0f;
    auto emit_phase = [&](const std::string& status, float sub) {
        if (!progress) return;
        const float base = total_lv2 > 0 ? float(done_lv2) / float(total_lv2) : 0.5f;
        const float span = total_lv2 > 0 ? 1.0f / float(total_lv2) : 0.5f;
        const float frac = std::clamp(0.05f + 0.90f * (base + span * std::clamp(sub, 0.0f, 1.0f)), 0.0f, 0.99f);
        max_progress = std::max(max_progress, frac);
        progress(status, max_progress);
    };

    auto prepared = std::make_unique<PreparedTracks>();
    for (int t = 0; t < LAB_TRACKS; ++t) {
        if (cancelled()) return {};
        auto& part = project.parts[t];
        if (previous && previous->audio_track(t) && part.engine.type != TrackType::Midi &&
            part.owner == previous->tracks->parts[t].owner && part.fx_slots == previous->tracks->parts[t].fx_slots) {
            prepared->retained_racks.set(t);
        } else if (part.owner && part.engine.type != TrackType::Midi) {
            for (int s = 0; s < instrument::kTrackFxSlots; ++s) {
                if (cancelled()) return {};
                const bool lv2_fx = part.fx_slots[s].kind == instrument::FxKind::Lv2Effect && !part.fx_slots[s].lv2_uri.empty();
                std::string error;
                if (lv2_fx && progress) {
                    instrument::ScopedLv2Progress scoped([&](const std::string& msg, float sub) { emit_phase(msg, sub); });
                    prepared->racks[t].configure(s, part.fx_slots[s], error);
                    ++done_lv2;
                } else {
                    // Keep an unavailable effect's configuration so a project can be reopened on another host.
                    prepared->racks[t].configure(s, part.fx_slots[s], error);
                }
            }
        }
        if (part.engine.type != TrackType::Plugin) continue;
        if (ready && t == required_plugin) {
            prepared->plugins[t] = *ready;
            continue;
        }
        if (previous && t != required_plugin && previous->is_plugin(t) && previous->tracks->parts[t].owner == part.owner &&
            previous->tracks->parts[t].engine.plugin_uri == part.engine.plugin_uri) {
            const auto& old = previous->tracks->parts[t].plugin_state;
            if (!restore_state || old == part.plugin_state) {
                prepared->retained_plugins.set(t);
                continue;
            }
        }
        if (cancelled()) return {};
        if (progress) {
            instrument::ScopedLv2Progress scoped([&](const std::string& msg, float sub) { emit_phase(msg, sub); });
            prepared->plugins[t] = prepare_plugin(part);
            ++done_lv2;
        } else {
            prepared->plugins[t] = prepare_plugin(part);
        }
        if (!prepared->plugins[t].instance) {
            const auto* descriptor = instrument::lv2_plugin(part.engine.plugin_uri);
            if (t == required_plugin || (restore_state && descriptor && descriptor->unavailable.empty())) {
                if (plugin_error) *plugin_error = std::move(prepared->plugins[t].error);
                return {};
            }
        }
    }
    if (cancelled()) return {};
    project.prepare();
    prepared->project = std::make_unique<TrackProject>(std::move(project));
    if (progress) progress("Ready", 1.0f);
    return prepared;
}

bool PolyphonicSession::install_tracks(const LabProject& settings, PreparedTracks& prepared) {
    if (!prepared.project || !install_settings(settings)) return false;
    sample_stage_.reset();
    sample_slot_ = -1;
    sample_external_ = false;
    retired_.reset();
    tracks = std::move(prepared.project);
    learn_track_ = 0;
    learn_conflict_ = {};
    learn_assigned_ = false;
    sample_status_.clear();
    for (int t = 0; t < LAB_TRACKS; ++t) {
        if (!prepared.retained_plugins[t]) std::swap(plugins_[t], prepared.plugins[t]);
        if (!prepared.retained_racks[t]) std::swap(fx_racks_[t], prepared.racks[t]);
    }
    audio_streams_.stop_all();
    prepare_audio_standby();
    for (auto& state : parameters_) state.step = -2;
    return true;
}

bool PolyphonicSession::edit_track_pattern(TrackId owner, PatternId id, PatternAction action,
                                           std::string& status, PatternRange range, QuantizeOptions options,
                                           int length, TransposeOptions transpose) {
    const int slot = lab_track_find(&seq.project, owner);
    if (!tracks || slot < 0) return false;
    auto& part = tracks->parts[slot];
    auto* pattern = part.find(id);
    if (!pattern) return false;
    if (action == PatternAction::Transpose && (part.engine.type == TrackType::Drums || part.engine.type == TrackType::Audio)) {
        status = part.engine.type == TrackType::Audio ? "Audio cannot transpose" : "Drums cannot transpose";
        return false;
    }
    if (track_transport.protects(id) || sample_pending()) {
        status = sample_pending() ? "Finish the sample load first" : "Finish or cancel the take first";
        return false;
    }
    int swing = seq.project.tracks[slot].swing;
    if (!swing) swing = seq.project.swing;
    auto candidate = *pattern;
    if (const auto* error = edit_pattern(candidate, action, tracks->content_room(), swing, range, options, length, transpose)) {
        status = error; return false;
    }
    if (candidate.steps == pattern->steps && candidate.straight_time == pattern->straight_time &&
        candidate.notes == pattern->notes && candidate.points == pattern->points) {
        status = "Pattern unchanged";
        return true;
    }
    *pattern = std::move(candidate);
    switch (action) {
    case PatternAction::Clear: status = "Clear pattern"; break;
    case PatternAction::Double: status = "Double pattern"; break;
    case PatternAction::Halve: status = "Halve pattern"; break;
    case PatternAction::Trim: status = "Trim pattern"; break;
    case PatternAction::Quantize: status = "Quantize pattern"; break;
    case PatternAction::Transpose:
        status = "Transpose pattern " + std::string(transpose.semitones > 0 ? "+" : "") +
            std::to_string(transpose.semitones) + " st";
        break;
    }
    history.describe(status);
    ++seq.revision;
    if (track_transport.cursor(slot).active == id) track_transport.refresh(*tracks, seq.project, slot, true);
    return true;
}

bool PolyphonicSession::capture_mode(TrackId owner, PatternId id, bool quantized) {
    auto* part = tracks ? tracks->find(owner) : nullptr;
    if (!part || track_transport.taking() || track_transport.pending_take()) return false;
    if (id) {
        auto* pattern = part->find(id);
        if (!pattern || pattern->quantized == quantized) return false;
        pattern->quantized = quantized;
    } else {
        part->quantized = quantized;
        for (auto& pattern : part->patterns) pattern.quantized = quantized;
    }
    history.describe(quantized ? "Quantized capture" : "Unquantized capture");
    ++seq.revision;
    return true;
}

bool PolyphonicSession::rename_track(TrackId id, const std::string& name) {
    const int slot = lab_track_find(&seq.project, id);
    if (slot < 0 || !track_name_valid(name)) return false;
    std::snprintf(seq.project.tracks[slot].name, sizeof seq.project.tracks[slot].name, "%s", name.c_str());
    ++seq.revision;
    return true;
}
bool PolyphonicSession::move_track(TrackId id, int delta) {
    if (!lab_track_move(&seq.project, lab_track_find(&seq.project, id), delta)) return false;
    ++seq.revision;
    return true;
}
bool PolyphonicSession::set_voice_mode(TrackId id, VoiceMode mode) {
    auto* part = tracks ? tracks->find(id) : nullptr;
    if (!part || playing() || part->engine.type == TrackType::Drums || part->engine.type == TrackType::Audio) return false;
    if (part->voice == mode) return true;
    track_transport.panic(*tracks);
    part->voice = mode;
    ++seq.revision;
    return true;
}
bool PolyphonicSession::set_track_transpose(TrackId id, int transpose) {
    if (!tracks) return false;
    auto* part = tracks->find(id);
    if (!part || part->engine.type == TrackType::Drums) return false;
    const int8_t clamped = static_cast<int8_t>(std::clamp(transpose, track_transpose_min, track_transpose_max));
    if (part->transpose == clamped) return true;
    part->transpose = clamped;
    ++seq.revision;
    return true;
}

int PolyphonicSession::add_audio_track(const char* name) {
    if (!tracks || playing() || track_transport.taking() || track_transport.pending_take()) return -1;
    const int t = add_track(ENGINE_MIDI, name && *name ? name : "Audio");
    if (t < 0) return -1;
    auto& part = tracks->parts[t];
    part.pcm.reset();
    part.pcm_active = false;
    part.engine = {TrackType::Audio, {}};
    part.voice = VoiceMode::Poly;
    part.transpose = 0;
    audio_streams_.ensure_slot(t);
    ++seq.revision;
    return t;
}

bool PolyphonicSession::change_track_type_audio(int slot, bool discard) {
    if (!tracks || playing() || track_transport.pending_take() || track_transport.taking() || sample_pending() ||
        slot < 0 || slot >= LAB_TRACKS || !seq.project.tracks[slot].id) return false;
    if (is_audio(slot)) return true;
    auto changed = *tracks;
    auto settings = std::make_unique<LabProject>(seq.project);
    auto& t = settings->tracks[slot];
    const auto old = t;
    t = {};
    std::copy_n(old.name, sizeof old.name, t.name);
    t.id = old.id;
    t.level = old.level;
    t.pan = old.pan;
    t.channel = old.channel;
    t.swing = old.swing;
    t.mute = old.mute;
    t.solo = old.solo;
    t.engine = ENGINE_MIDI;
    t.kind = TRACK_MELODIC;
    t.patch = instrument_descriptor(ENGINE_MIDI)->patches[0].id;
    t.send_channel = t.channel;
    const uint8_t cc[] = {1, 7, 10, 74};
    std::copy_n(cc, LAB_MIDI_CCS, t.send_cc);
    std::fill_n(settings->synth_base[slot], AMY_LEGACY_PARAMS, 0);
    std::fill_n(settings->synth_edits[slot], AMY_PARAMS, 0);
    settings->synth_controls[slot] = {};
    if (!changed.assign(t.id, {TrackType::Audio, {}}, discard)) return false;
    changed.parts[slot].pcm_active = false;
    return install_tracks(*settings, std::move(changed), true);
}

bool PolyphonicSession::set_pattern_audio(TrackId owner, PatternId id, const PatternAudio& audio, std::string* error) {
    if (!tracks) return false;
    const int slot = lab_track_find(&seq.project, owner);
    if (slot < 0 || !is_audio(slot)) {
        if (error) *error = "Track is not an Audio track";
        return false;
    }
    auto* pattern = tracks->parts[slot].find(id);
    if (!pattern) {
        if (error) *error = "Pattern not found";
        return false;
    }
    if (!valid_pattern_audio(audio)) {
        if (error) *error = "Invalid WAV bounds";
        return false;
    }
    if (pattern->audio == audio) return true;
    pattern->audio = audio;
    audio_streams_.ensure_slot(slot);
    if (playing() && track_transport.cursor(slot).active == id) {
        track_audio_launch(this, slot, id, true);
    } else if (!playing()) {
        const auto info = resolve_start_pattern(*tracks, slot, 0);
        if (info.start_pattern == id && !audio.path.empty()) {
            AudioStreamSpec spec{id, audio.path, audio.start_frame, audio.end_frame,
                                 audio.loop_start, audio.loop_end, audio.loop};
            audio_streams_.prepare_standby(slot, spec);
        }
    }
    ++seq.revision;
    return true;
}

bool PolyphonicSession::change_track_type(int slot, EngineId engine, bool discard, const std::string& uri, int patch,
    std::string* plugin_error, const std::string& preset_uri) {
    const auto* descriptor = instrument_descriptor(engine);
    if (!tracks || playing() || track_transport.pending_take() || track_transport.taking() || sample_pending() || !descriptor ||
        slot < 0 || slot >= LAB_TRACKS || !seq.project.tracks[slot].id) return false;
    if (seq.project.tracks[slot].engine == engine && !is_plugin(slot) && !is_audio(slot) && uri.empty()) return true;
    auto changed = *tracks;
    auto settings = std::make_unique<LabProject>(seq.project);
    if (!build_track_replacement(*settings, changed, slot, engine, discard, uri, patch, plugin_error)) return false;
    if (!uri.empty() && !preset_uri.empty()) {
        auto staged = prepare_plugin(changed.parts[slot], preset_uri);
        if (!staged.instance) {
            if (plugin_error) *plugin_error = std::move(staged.error);
            return false;
        }
        std::string error;
        const bool installed = install_plugin_patch(*settings, std::move(changed), slot, staged, error);
        if (!installed && plugin_error) *plugin_error = std::move(error);
        return installed;
    }
    return install_tracks(*settings, std::move(changed), true, uri.empty() ? -1 : slot, false, plugin_error);
}

bool PolyphonicSession::install_plugin_patch(LabProject& settings, TrackProject project, int slot,
                                            PluginSlot& staged, std::string& error) {
    auto ready = prepare_tracks(settings, std::move(project), this, slot, false, &error, {}, nullptr, &staged);
    return ready && install_tracks(settings, *ready);
}

bool PolyphonicSession::build_track_replacement(LabProject& settings, TrackProject& changed, int slot,
                                                 EngineId engine, bool discard, const std::string& uri,
                                                 int patch, std::string* plugin_error) const {
    const auto* descriptor = instrument_descriptor(engine);
    auto& t = settings.tracks[slot];
    if (t.engine == ENGINE_PCM && engine != ENGINE_PCM && descriptor->kind != TRACK_DRUM && !discard &&
        changed.parts[slot].pcm && std::any_of(changed.parts[slot].pcm->pads.begin(),
            changed.parts[slot].pcm->pads.end(), [](auto& pad) { return !pad.path.empty(); })) return false;
    const auto old = t;
    t = {};
    std::copy_n(old.name, sizeof old.name, t.name);
    t.id = old.id;
    t.level = old.level;
    t.pan = old.pan;
    t.channel = old.channel;
    t.swing = old.swing;
    t.mute = old.mute;
    t.solo = old.solo;
    t.engine = engine;
    t.kind = descriptor->kind;
    t.patch = patch < 0 ? (engine == ENGINE_AMY ? lab_default_patch(0) : descriptor->patches[0].id) : patch;
    std::fill_n(settings.synth_base[slot], AMY_LEGACY_PARAMS, 0);
    std::fill_n(settings.synth_edits[slot], AMY_PARAMS, 0);
    settings.synth_controls[slot] = {};
    if (engine == ENGINE_AMY) t.voices = 1;
    if (engine == ENGINE_MIDI) {
        t.send_channel = t.channel;
        const uint8_t cc[] = {1, 7, 10, 74};
        std::copy_n(cc, LAB_MIDI_CCS, t.send_cc);
    }
    if (t.kind == TRACK_DRUM) {
        std::bitset<LAB_DRUM_INSTANCES> used;
        for (int other = 0; other < LAB_TRACKS; ++other)
            if (other != slot && settings.tracks[other].kind == TRACK_DRUM) used.set(settings.tracks[other].kit_slot);
        while (t.kit_slot < LAB_DRUM_INSTANCES && used[t.kit_slot]) ++t.kit_slot;
        if (t.kit_slot == LAB_DRUM_INSTANCES) return false;
        if (old.kind == TRACK_DRUM) t.kit_slot = old.kit_slot;
        for (int k = 0; k < DRUM_KITS; ++k) {
            if (k == drum_index(ENGINE_PCM) && old.kind == TRACK_DRUM) continue;
            const int bank = t.kit_slot * DRUM_KITS + k;
            std::fill_n(settings.base[bank], DRUM_CONTROLS, 0);
            settings.drum_controls[bank] = {};
        }
    }
    if (track_type(t) == track_type(old) && t.kind == TRACK_DRUM) {
        changed.parts[slot].drum_input.fill(0);
        changed.parts[slot].drum_route.notes.fill(0);
        // Native parameter indices cannot be translated between different kits.
        auto& part = changed.parts[slot];
        const auto engine_point = [](const TrackPoint& point) { return point.parameter < track_fx_base; };
        for (auto& macro : part.macros) if (macro.source == MacroBinding::Source::Engine) macro = {};
        part.cc_routes.remove_if([](const CcRoute& r) { return r.address < track_engine_parameters_max; });
        for (auto& pattern : part.patterns) {
            if (!discard && (std::any_of(pattern.points.begin(), pattern.points.end(), engine_point) ||
                std::any_of(pattern.notes.begin(), pattern.notes.end(),
                    [&](auto n) { return instrument_voice(descriptor, n.pitch) < 0; }))) return false;
            pattern.points.erase(std::remove_if(pattern.points.begin(), pattern.points.end(), engine_point), pattern.points.end());
            pattern.notes.erase(std::remove_if(pattern.notes.begin(), pattern.notes.end(),
                [&](auto n) { return instrument_voice(descriptor, n.pitch) < 0; }), pattern.notes.end());
        }
    } else if (!changed.assign(t.id, {uri.empty() ? track_type(t) : TrackType::Plugin, uri}, discard)) {
        if (plugin_error && !discard) *plugin_error = "Shift+Enter discards incompatible edits";
        return false;
    }
    if (t.kind != TRACK_DRUM) changed.parts[slot].pcm.reset();
    changed.parts[slot].pcm_active = engine == ENGINE_PCM;
    if (engine == ENGINE_PCM) t.lane_mutes &= (1u << PCM_PADS) - 1;
    if (engine == ENGINE_PCM && !changed.parts[slot].pcm) changed.parts[slot].pcm = std::make_shared<instrument::PcmKit>();
    if (engine == ENGINE_AMY && changed.parts[slot].voice == VoiceMode::Poly &&
        lab_resources_fit(&settings, slot, t.patch, LAB_DEFAULT_AMY_VOICES))
        t.voices = LAB_DEFAULT_AMY_VOICES;
    return true;
}

bool PolyphonicSession::start_entry(int entry) {
    if (!tracks) return lab_start_entry(&seq, entry);
    if (seq.song_finished ||
        !track_transport.start(*tracks, seq.project, entry, dub_ ? count_in_ticks_.value_or(0) : 0,
                               count_in_ticks_)) return false;
    clear_live();
    master_limiter_.reset();
    seq.position = seq.anchor = track_transport.position();
    seq.anchor_frame = frame_;
    seq.playing = true;
    seq.entry = track_transport.section();
    click_left_ = 0;
    transport_lead_in_ = 0;
    if (!track_transport.preroll()) transport_output(this, true, tracks->song ? entry : -1);
    return true;
}

bool PolyphonicSession::start_track_at(int t, PatternId pattern, int step) {
    if (!tracks || seq.song_finished || seq.project.sync_mode || !track_transport.start_at(*tracks, seq.project, t, pattern, step))
        return false;
    clear_live();
    master_limiter_.reset();
    seq.position = seq.anchor = track_transport.position();
    seq.anchor_frame = frame_;
    seq.playing = true;
    click_left_ = 0;
    transport_lead_in_ = 0;
    transport_output(this, true, -1);
    return true;
}

bool PolyphonicSession::song_ready() const {
    return !seq.song_finished && !playing() && (tracks ? tracks->song && !tracks->sections.empty() :
        seq.project.song_mode && seq.project.entry_count && seq.armed < 0);
}

void PolyphonicSession::toggle_transport() {
    if (!tracks) { lab_transport(&seq); return; }
    if (!playing()) {
        // Space can explicitly restart a finished arrangement while its audio tail drains.
        seq.song_finished = false;
        tail_end_ = 0;
        start_entry(0);
        return;
    }
    const bool preroll = track_transport.preroll();
    finish_play_dubs();
    track_transport.stop(*tracks);
    for (int t = 0; t < LAB_TRACKS; ++t)
        if (seq.project.tracks[t].engine == ENGINE_PCM) active_drum(t).release(t);
    audio_streams_.stop_all();
    prepare_audio_standby();
    seq.playing = false;
    seq.entry = -1;
    if (!preroll) transport_output(this, false, -1);
    restart_monitor_clock();
    prepare_realtime();
}

int PolyphonicSession::add_track(EngineId engine, const char* name, int source) {
    if (tracks && playing()) return -1;
    const int track = lab_track_add(&seq.project, engine, name, source);
    if (track < 0) return -1;
    const auto& candidate = seq.project.tracks[track];
    const bool ready = candidate.engine == ENGINE_MIDI ? true : candidate.kind == TRACK_DRUM ? prepare_kit(candidate.kit_slot, candidate.engine) :
                       engine_->allocate(track, candidate.patch, candidate.voices);
    if (!ready) {
        lab_track_delete(&seq.project, track);
        return -1;
    }
    seq.playback[track] = {};
    if (candidate.engine == ENGINE_MIDI) {
        refresh_midi_monitor(track);
        reset_external_parameters(track);
    }
    seq.effective[track] = candidate.swing ? candidate.swing : seq.project.swing;
    lab_refresh_track(&seq, track);
    if (tracks) {
        tracks->add(track, candidate);
        if (unsigned(source) < LAB_TRACKS && candidate.kind == TRACK_DRUM) {
            const auto& from = tracks->parts[source];
            auto& to = tracks->parts[track];
            to.pcm = from.pcm;
            to.drum_input = from.drum_input;
            to.drum_route = from.drum_route;
        }
    }
    ++seq.revision;
    return track;
}

void PolyphonicSession::panic() {
    dub_ = false;
    dub_note_count_ = 0;
    play_dubs_ = {};
    restart_monitor_clock();
    if (tracks) {
        track_transport.stop(*tracks);
        track_transport.panic(*tracks);
        audio_streams_.stop_all();
        prepare_audio_standby();
        track_transport.cancel_take();
        track_write_count_ = 0;
        for (auto& plugin : plugins_) if (plugin.instance) plugin.instance->all_notes_off();
        for (int t = 0; t < LAB_TRACKS; ++t) {
            const auto& route = tracks->parts[t].drum_route;
            if (!route.port[0]) continue;
            const int status = 0xb0 | (route.channel - 1);
            midi_output(route.port.data(), seq.project.tracks[t].id, frame_, status, 123, 0);
            midi_output(route.port.data(), seq.project.tracks[t].id, frame_, status, 120, 0);
        }
    }
    clear_live();
    write_automation_ = false;
    learn_track_ = 0;
    learn_i2c_midi_route_ = 0;
    learn_control_binding_ = 0;
    learn_conflict_ = {};
    parameter_status_ = "";
    seq.armed = seq.recording = -1;
    lab_stop(&seq);
    lab_midi_disconnect(&seq, &parser_);
    reset_meters();
    for (int t = 0; t < LAB_TRACKS; ++t) lab_panic_track(&seq, t);
    read_ = write_;
    drum_input_held_ = {};
    reset_active_midi_stream();
    clear_parked_midi_streams();
    staged_midi_port_.fill(0);
    staged_midi_dedicated_ = false;
    staged_midi_valid_ = false;
    recover_ = false;
    position_ = PHRASE_BLOCK;
    tail_end_ = 0;
}

void PolyphonicSession::queue(Event event) {
    if (recover_) return;
    if (write_ - read_ == events_.size()) {
        read_ = write_;
        recover_ = true;
        ++overflows_;
        return;
    }
    event.pre_count = tracks && track_transport.counting_in();
    events_[write_++ % events_.size()] = event;
}

void PolyphonicSession::reset_active_midi_stream() {
    parser_ = {};
    midi_excluded_tracks_ = 0;
    midi_explicit_status_ = midi_pre_count_ = false;
    midi_input_port_.fill(0);
    midi_input_dedicated_ = false;
    midi_stream_active_ = false;
    midi_streams_[midi_stream_] = {};
}

void PolyphonicSession::clear_parked_midi_streams() {
    for (int i = 0; i < int(midi_streams_.size()); ++i)
        if (!midi_stream_active_ || i != midi_stream_) midi_streams_[i] = {};
}

void PolyphonicSession::change_midi_source(const std::array<char, LAB_MIDI_PORT>& source, bool dedicated) {
    if (midi_stream_active_ && midi_input_dedicated_ == dedicated &&
        !std::strncmp(midi_input_port_.data(), source.data(), source.size())) return;
    // Park the outgoing stream untouched: split messages, running status, and held
    // notes owned by one input must survive interleaved traffic from another source.
    if (midi_stream_active_) {
        auto& outgoing = midi_streams_[midi_stream_];
        outgoing.port = midi_input_port_;
        outgoing.dedicated = midi_input_dedicated_;
        outgoing.used = true;
        outgoing.parser = parser_;
        outgoing.excluded = midi_excluded_tracks_;
        outgoing.explicit_status = midi_explicit_status_;
        outgoing.pre_count = midi_pre_count_;
    } else {
        midi_streams_[midi_stream_] = {};
    }
    if (!dedicated) {
        // Switching the primary MIDI input to a different primary port releases
        // notes owned by the previous primary port without disturbing dedicated inputs.
        bool primary_switched = false;
        for (int i = 0; i < int(midi_streams_.size()); ++i) {
            auto& stream = midi_streams_[i];
            if (!stream.used || stream.dedicated) continue;
            if (std::strncmp(stream.port.data(), source.data(), source.size()) != 0) {
                stream = {};
                primary_switched = true;
            }
        }
        if (primary_switched) {
            if (tracks) {
                track_transport.release(*tracks, TrackTransport::Midi);
                drum_input_held_ = {};
            } else {
                MidiBytesParser scratch{};
                lab_midi_disconnect(&seq, &scratch);
            }
        }
    }
    int slot = -1, vacant = -1, idle_dedicated = -1, any_dedicated = -1, fallback = -1;
    for (int i = 0; i < int(midi_streams_.size()); ++i) {
        const auto& stream = midi_streams_[i];
        if (stream.used && stream.dedicated == dedicated &&
            !std::strncmp(stream.port.data(), source.data(), source.size())) {
            slot = i;
            break;
        }
        if (!stream.used && vacant < 0) vacant = i;
        if (!midi_stream_active_ || i != midi_stream_) {
            if (fallback < 0) fallback = i;
            if (stream.dedicated) {
                if (any_dedicated < 0) any_dedicated = i;
                if (!stream.parser.count && idle_dedicated < 0) idle_dedicated = i;
            }
        }
    }
    if (slot < 0) {
        slot = vacant >= 0 ? vacant : idle_dedicated >= 0 ? idle_dedicated
            : any_dedicated >= 0 ? any_dedicated : fallback;
        midi_streams_[slot] = {};
        midi_streams_[slot].port = source;
        midi_streams_[slot].dedicated = dedicated;
        midi_streams_[slot].used = true;
    }
    midi_stream_ = slot;
    midi_stream_active_ = true;
    const auto& incoming = midi_streams_[slot];
    parser_ = incoming.parser;
    midi_excluded_tracks_ = incoming.excluded;
    midi_explicit_status_ = incoming.explicit_status;
    midi_pre_count_ = incoming.pre_count;
    midi_input_port_ = source;
    midi_input_dedicated_ = dedicated;
    if (!primary_midi_port_[0] && !dedicated) {
        for (int t = 0; t < LAB_TRACKS; ++t)
            if (seq.project.tracks[t].engine == ENGINE_MIDI) refresh_midi_monitor(t);
    }
}

// A dedicated disconnect drops only that controller's parser state. A primary
// disconnect follows the disconnecting primary (named or unnamed) regardless of
// which primary has since been published, clearing its parser and releasing
// MIDI-owned notes without disturbing dedicated controllers.
void PolyphonicSession::lose_midi(const Event& event) {
    const auto scope = static_cast<MidiLostScope>(event.value);
    const auto port_matches = [&](const std::array<char, LAB_MIDI_PORT>& port) {
        return !std::strncmp(port.data(), event.source.data(), event.source.size());
    };
    const auto matches = [&](const std::array<char, LAB_MIDI_PORT>& port, bool dedicated) {
        switch (scope) {
            case MidiLostScope::All: return true;
            case MidiLostScope::Dedicated: return dedicated && port_matches(port);
            case MidiLostScope::Primary:
                if (dedicated) return false;
                return !event.source[0] || port_matches(port);
            case MidiLostScope::Auto:
                if (!event.source[0]) return !dedicated;
                return port_matches(port);
        }
        return false;
    };
    bool matched_primary = false;
    bool other_primary_present = false;
    if (midi_stream_active_) {
        if (matches(midi_input_port_, midi_input_dedicated_)) {
            if (!midi_input_dedicated_) matched_primary = true;
            reset_active_midi_stream();
        } else if (!midi_input_dedicated_) {
            other_primary_present = true;
        }
    }
    for (int i = 0; i < int(midi_streams_.size()); ++i) {
        if (midi_stream_active_ && i == midi_stream_) continue;
        if (!midi_streams_[i].used) continue;
        if (matches(midi_streams_[i].port, midi_streams_[i].dedicated)) {
            if (!midi_streams_[i].dedicated) matched_primary = true;
            midi_streams_[i] = {};
        } else if (!midi_streams_[i].dedicated) {
            other_primary_present = true;
        }
    }
    bool release_notes = false;
    switch (scope) {
        case MidiLostScope::All: release_notes = true; break;
        case MidiLostScope::Dedicated: release_notes = false; break;
        case MidiLostScope::Primary:
            release_notes = matched_primary || !event.source[0] || !other_primary_present;
            break;
        case MidiLostScope::Auto:
            release_notes = matched_primary || !event.source[0] ||
                (!other_primary_present && primary_midi_port_[0] && port_matches(primary_midi_port_));
            break;
    }
    if (!release_notes) return;
    if (tracks) {
        track_transport.release(*tracks, TrackTransport::Midi);
        drum_input_held_ = {};
    } else {
        MidiBytesParser scratch{};
        lab_midi_disconnect(&seq, &scratch);
    }
}

void PolyphonicSession::midi(const uint8_t* bytes, size_t count, const char* source, uint64_t read_us,
                             std::optional<bool> dedicated) {
    if (!seq.project.midi) return;
    if (!source) source = "";
    const bool is_dedicated = dedicated.has_value()
        ? *dedicated
        : (source[0] && primary_midi_port_[0] && std::strcmp(source, primary_midi_port_.data()) != 0);
    if (!recover_ && (!staged_midi_valid_ ||
                      std::strncmp(source, staged_midi_port_.data(), staged_midi_port_.size()) ||
                      is_dedicated != staged_midi_dedicated_)) {
        Event change{Event::MidiSource, 0, 0, 0};
        change.dedicated = is_dedicated;
        std::strncpy(change.source.data(), source, change.source.size() - 1);
        queue(change);
        if (!recover_) {
            staged_midi_port_ = change.source;
            staged_midi_dedicated_ = is_dedicated;
            staged_midi_valid_ = true;
        }
    }
    for (size_t i = 0; i < count; ++i) {
        Event event{Event::Byte, 0, 0, bytes[i]};
        event.read_us = read_us;
        queue(event);
    }
    midi_written_ = write_;
}

void PolyphonicSession::disconnect_midi() {
    queue({Event::MidiLost, 0, 0, int(MidiLostScope::All)});
    if (!recover_) {
        staged_midi_port_.fill(0);
        staged_midi_dedicated_ = false;
        staged_midi_valid_ = false;
    }
    midi_written_ = write_;
}

void PolyphonicSession::disconnect_midi_source(const char* source, std::optional<bool> dedicated) {
    Event event{Event::MidiLost, 0, 0, 0};
    if (!dedicated.has_value()) {
        event.value = (source && source[0]) ? int(MidiLostScope::Auto) : int(MidiLostScope::Primary);
    } else {
        event.value = *dedicated ? int(MidiLostScope::Dedicated) : int(MidiLostScope::Primary);
        event.dedicated = *dedicated;
    }
    if (source) std::strncpy(event.source.data(), source, event.source.size() - 1);
    queue(event);
    if (!recover_) {
        staged_midi_port_.fill(0);
        staged_midi_dedicated_ = false;
        staged_midi_valid_ = false;
    }
    midi_written_ = write_;
}

void PolyphonicSession::enable_midi() {
    if (seq.project.midi) {
        if (tracks) track_disconnect();
        else {
            lab_midi_disconnect(&seq, &parser_);
            reset_active_midi_stream();
            clear_parked_midi_streams();
            staged_midi_port_.fill(0);
            staged_midi_dedicated_ = false;
            staged_midi_valid_ = false;
        }
    }
    seq.project.midi ^= 1;
    ++seq.revision;
}

void PolyphonicSession::change_channel(int track, int channel) {
    auto& current = seq.project.tracks[track].channel;
    const auto old = current;
    parameter_status_ = "";
    if (channel == old || channel < 1 || channel > 16) return;
    for (int t = 0; t < LAB_TRACKS; ++t)
        if (t != track && seq.project.tracks[t].id && seq.project.tracks[t].channel == channel) {
            parameter_status_ = "Receive channel already assigned";
            return;
        }
    current = channel;
    if (!lab_cc_valid(&seq.project)) {
        current = old;
        parameter_status_ = "Channel conflicts with a CC assignment";
        return;
    }
    if (tracks) {
        track_transport.release_track_source(*tracks, track, TrackTransport::Midi);
        drum_input_held_[track].fill(0);
    } else lab_release_source(&seq, track, LAB_MIDI);
    ++seq.revision;
}

void PolyphonicSession::release_engine_auditions(int slot) {
    const auto owner = seq.project.tracks[slot].id;
    finish_play_dubs(owner);
    track_transport.release_track_source(*tracks, slot, TrackTransport::Keyboard);
    track_transport.release_track_source(*tracks, slot, TrackTransport::Midi);
    // Keep queued MIDI bytes in order for the parser and the other tracks.
    const auto excluded = is_plugin(slot) ? uint32_t{1} << slot : 0;
    if (midi_stream_active_ && (parser_.count || midi_explicit_status_)) midi_excluded_tracks_ |= excluded;
    for (int i = 0; i < int(midi_streams_.size()); ++i)
        if ((!midi_stream_active_ || i != midi_stream_) && midi_streams_[i].used &&
            (midi_streams_[i].parser.count || midi_streams_[i].explicit_status))
            midi_streams_[i].excluded |= excluded;
    for (auto i = read_; i != write_; ++i) {
        auto& event = events_[i % events_.size()];
        if ((event.kind == Event::Key || event.kind == Event::KeyCaptureRelease) && event.track == owner) event.track = 0;
        if (event.kind == Event::Byte) event.excluded_tracks |= excluded;
    }
}

void PolyphonicSession::keys(int track, int note, int velocity) {
    keys_for_track(seq.project.tracks[track].id, note, velocity);
}

void PolyphonicSession::keys_for_track(uint32_t id, int note, int velocity, int key_slot, bool play_key) {
    if (id) queue({Event::Key, id, note, velocity, 0, key_slot, false, play_key});
}

void PolyphonicSession::release_keyboard_capture(TrackId id, int pitch, int key_slot) {
    if (id) queue({Event::KeyCaptureRelease, id, pitch, 0, 0, key_slot});
}

void PolyphonicSession::release_keyboard() { queue({Event::KeyboardLost, 0, 0, 0}); }

void PolyphonicSession::track_disconnect() {
    track_transport.release(*tracks, TrackTransport::Midi);
    drum_input_held_ = {};
    reset_active_midi_stream();
    clear_parked_midi_streams();
    staged_midi_port_.fill(0);
    staged_midi_dedicated_ = false;
    staged_midi_valid_ = false;
}

void PolyphonicSession::track_midi_byte(uint8_t byte, uint32_t excluded_tracks, bool pre_count,
                                      uint64_t read_us) {
    if (!seq.project.midi || byte >= 0xf8) return;
    // An explicit status starts a message. Running status survives completion,
    // but the exclusions belong only to the message that carried them.
    if (byte & 0x80) {
        midi_explicit_status_ = byte < 0xf0;
        midi_excluded_tracks_ = excluded_tracks;
        midi_pre_count_ = pre_count;
    } else if (parser_.status) {
        midi_excluded_tracks_ |= excluded_tracks;
        midi_pre_count_ |= pre_count;
    }
    MidiBytesMessage message;
    if (!midi_bytes_feed(&parser_, byte, &message)) return;
    excluded_tracks = std::exchange(midi_excluded_tracks_, 0);
    pre_count = std::exchange(midi_pre_count_, false);
    midi_explicit_status_ = false;
    const int channel = (message.status & 15) + 1;
    const int kind = message.status & 0xf0;
    const bool dedicated_input = midi_input_dedicated_;
    const uint32_t cc_handled = ((!pre_count || track_transport.counting_in()) && kind == 0xb0)
        ? apply_midi_cc(channel, message.first, message.second, excluded_tracks) : 0;
    if (tracks && kind == 0x90 && message.second > 0) {
        if (learn_control_binding_ != 0 && !sample_pending()) {
            const auto* b = tracks->control_bindings.find(learn_control_binding_);
            const auto parsed = b ? parse_control_path(b->target.data()) : ParsedControlPath{};
            if (b && parsed && control_source_matches_kind(ControlSourceKind::MidiNote, parsed.kind)) {
                const char* src = dedicated_input ? midi_input_port_.data() : "";
                if (set_control_binding_source(learn_control_binding_, ControlSourceKind::MidiNote, src, channel, message.first)) {
                    learn_assigned_ = true;
                    parameter_status_ = "MIDI note assigned";
                }
            } else {
                parameter_status_ = "MIDI notes only bind toggles/triggers";
            }
            return;
        }
        bool note_bound = false;
        for (const auto& b : tracks->control_bindings) {
            if (b.source_kind != ControlSourceKind::MidiNote || b.code != message.first) continue;
            if (b.channel != 0 && b.channel != channel) continue;
            if (b.source[0] && std::strcmp(b.source.data(), midi_input_port_.data()) != 0) continue;
            dispatch_control_action(b.target.data());
            note_bound = true;
        }
        if (note_bound) return;
    }
    if (dedicated_input) return;
    if (shift_step_track_ && tracks && (kind == 0x90 || kind == 0x80)) {
        const int st = lab_track_find(&seq.project, shift_step_track_);
        if (st >= 0) {
            const auto& track = seq.project.tracks[st];
            if (tracks->parts[st].engine.type != TrackType::Audio) {
                int pitch = message.first;
                const int velocity = kind == 0x90 ? message.second : 0;
                bool valid = true;
                if (track.kind == TRACK_DRUM) {
                    const auto& d = this->descriptor(st);
                    int mapped = -1;
                    for (unsigned lane = 0; lane < d.voice_count; ++lane) {
                        if (message.first == drum_input_note(st, lane)) { mapped = d.voices[lane].note; break; }
                    }
                    if (mapped < 0) {
                        for (unsigned lane = 0; lane < d.voice_count; ++lane) {
                            if (message.first == d.voices[lane].note) { mapped = d.voices[lane].note; break; }
                        }
                    }
                    if (mapped < 0) valid = false;
                    else pitch = mapped;
                }
                if (valid) {
                    const bool monitor = is_plugin(st) || track.engine != ENGINE_MIDI ||
                        (track.monitor && track.output[0] && std::strcmp(track.output, midi_input_port_.data()));
                    const bool mirror = track.kind != TRACK_DRUM ||
                        std::strcmp(midi_destination(st), midi_input_port_.data()) != 0;
                    track_transport.live(*tracks, st, TrackTransport::Midi, pitch, velocity, monitor, mirror,
                                         track.engine == ENGINE_PCM ? -2 - message.first : -1, false);
                    if (velocity > 0) {
                        const uint8_t next_w = uint8_t((shift_midi_write_ + 1) % shift_midi_notes_.size());
                        if (next_w != shift_midi_read_) {
                            shift_midi_notes_[shift_midi_write_] = {uint8_t(pitch), uint8_t(velocity)};
                            shift_midi_write_ = next_w;
                        }
                    }
                    return;
                }
            }
        }
    }
    if (kind == 0x90 && message.second) performance_trace::note_on(read_us);
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const auto& track = seq.project.tracks[t];
        if ((excluded_tracks & (uint32_t{1} << t)) || !track.id || track.channel != channel) continue;
        const bool monitor = is_plugin(t) || track.engine != ENGINE_MIDI || (track.monitor && track.output[0] &&
                             std::strcmp(track.output, midi_input_port_.data()));
        if (kind == 0xb0) {
            if (!pre_count) track_transport.record_cc(t, message.first, message.second);
            if (monitor && message.first < 120 && message.first != 64 &&
                !(track.engine == ENGINE_MIDI && !is_plugin(t) && (cc_handled & (uint32_t{1} << t))))
                track_output(this, LAB_CC, t, message.first, message.second);
        }
        if (kind == 0x90 || kind == 0x80) {
            int pitch = message.first;
            const int velocity = kind == 0x90 ? message.second : 0;
            bool mirror = true;
            if (track.kind == TRACK_DRUM) {
                const auto& descriptor = this->descriptor(t);
                auto& input_notes = drum_input_held_[t];
                auto& held = input_notes[message.first];
                mirror = std::strcmp(midi_destination(t), midi_input_port_.data()) != 0;
                const auto still_held = [&](int note) {
                    return std::find(input_notes.begin(), input_notes.end(), note + 1) != input_notes.end();
                };
                if (!velocity) {
                    if (!held) continue;
                    pitch = std::exchange(held, 0) - 1;
                    if (track.engine != ENGINE_PCM && still_held(pitch)) continue;
                } else {
                    pitch = -1;
                    for (unsigned lane = 0; lane < descriptor.voice_count; ++lane)
                        if (message.first == drum_input_note(t, lane)) {
                            pitch = descriptor.voices[lane].note;
                            break;
                        }
                    if (pitch < 0) continue;
                    const int previous = std::exchange(held, pitch + 1) - 1;
                    if (previous >= 0 && previous != pitch && !still_held(previous))
                        track_transport.live(*tracks, t, TrackTransport::Midi, previous, 0, true, true, -2 - message.first);
                }
            }
            track_transport.live(*tracks, t, TrackTransport::Midi, pitch, velocity, monitor, mirror,
                                 track.engine == ENGINE_PCM ? -2 - message.first : -1, pre_count);
            if (track.engine == ENGINE_PCM && !pre_count) {
                const int lane = drum_lane(pitch);
                if (unsigned(lane) >= PCM_PADS) continue;
                auto& held = midi_pad_dubs_[t][message.first];
                finish_play_dub(held);
                if (velocity && dubbing(t)) {
                    const auto& c = track_transport.cursor(t);
                    auto snap = track_transport.capture_snap(*tracks, t);
                    int swing = c.pattern->straight_time ? 50 : c.swing;
                    held = {track.id, {t, c.active, {snap.tick, 0, uint8_t(pitch), uint8_t(velocity)}},
                            swing, phrase_unwarp(track_transport.position(), swing),
                            effective_input_quantize(*tracks, t) != InputQuantize::Off};
                }
            } else if (!pre_count) record_dub_note(t, pitch, velocity);
        } else if (kind == 0xb0 && message.first == 64) {
            track_transport.pedal(*tracks, t, message.second >= 64);
        } else if (kind == 0xb0 && message.first >= 120 && message.first <= 123) {
            track_transport.release_track_source(*tracks, t, TrackTransport::Midi);
            drum_input_held_[t].fill(0);
        }
    }
}

void PolyphonicSession::consume() {
    if (recover_) {
        if (tracks) {
            track_disconnect();
            finish_play_dubs();
            track_transport.release(*tracks, TrackTransport::Keyboard);
        }
        seq.armed = seq.recording = -1;
        lab_midi_disconnect(&seq, &parser_);
        reset_active_midi_stream();
        clear_parked_midi_streams();
        for (int t = 0; t < LAB_TRACKS; ++t) lab_release_source(&seq, t, LAB_KEYBOARD);
        staged_midi_port_.fill(0);
        staged_midi_dedicated_ = false;
        staged_midi_valid_ = false;
        recover_ = false;
    }
    // Keep the shared FIFO order with keyboard edits/releases. Process the
    // bounded MIDI snapshot in this block even when it exceeds the key budget.
    const auto pending = write_ - read_;
    const auto midi_pending = midi_written_ - read_;
    const auto budget = midi_pending <= pending ? std::max(48u, midi_pending) : 48u;
    for (unsigned i = 0; i < budget && read_ != write_; ++i) {
        const auto event = events_[read_++ % events_.size()];
        if (tracks) {
            switch (event.kind) {
                case Event::Byte:
                    track_midi_byte(event.value, event.excluded_tracks, event.pre_count, event.read_us);
                    break;
                case Event::MidiLost: lose_midi(event); break;
                case Event::MidiSource: change_midi_source(event.source, event.dedicated); break;
                case Event::KeyboardLost:
                    finish_play_dubs();
                    track_transport.release(*tracks, TrackTransport::Keyboard);
                    break;
                case Event::KeyCaptureRelease:
                case Event::Key: {
                    const int slot = lab_track_find(&seq.project, event.track);
                    if (slot < 0) break;
                    const bool key_slot = unsigned(event.key_slot) < play_dubs_.size();
                    if (key_slot && !event.value) {
                        auto& held = play_dubs_[event.key_slot];
                        if (held.owner == event.track && held.captured.note.pitch == event.pitch) finish_play_dub(held);
                    }
                    if (event.kind == Event::KeyCaptureRelease) {
                        track_transport.release_keyboard_capture(*tracks, slot, event.pitch, event.key_slot);
                    } else {
                        track_transport.live(*tracks, slot, TrackTransport::Keyboard, event.pitch, event.value,
                                             true, true, event.key_slot, event.pre_count, event.play_key);
                        if (event.value && !event.pre_count) {
                            if (key_slot && ((event.play_key && seq.project.tracks[slot].kind != TRACK_DRUM) || seq.project.tracks[slot].engine == ENGINE_PCM))
                                start_play_dub(slot, event.pitch, event.value, event.key_slot);
                            else record_dub_note(slot, event.pitch, event.value);
                        }
                    }
                    break;
                }
            }
            continue;
        }
        switch (event.kind) {
            case Event::Byte:
                if (!midi_input_dedicated_)
                    lab_midi_byte(&seq, &parser_, event.value);
                break;
            case Event::Key: {
                const int track = lab_track_find(&seq.project, event.track);
                if (track >= 0) lab_live(&seq, track, LAB_KEYBOARD, event.pitch, event.value);
                break;
            }
            case Event::MidiLost: lose_midi(event); break;
            case Event::MidiSource: change_midi_source(event.source, event.dedicated); break;
            case Event::KeyCaptureRelease: break;
            case Event::KeyboardLost:
                for (int t = 0; t < LAB_TRACKS; ++t) lab_release_source(&seq, t, LAB_KEYBOARD);
                break;
        }
    }
}

void PolyphonicSession::align_midi_output(uint32_t rendered) {
    midi_frame_base_ = rendered - static_cast<uint32_t>(frame_ - (position_ == PHRASE_BLOCK ? 0 : PHRASE_BLOCK - position_));
}

bool PolyphonicSession::midi_output(const char* port, uint32_t track, uint64_t frame,
                                   uint8_t status, uint8_t a, uint8_t b) {
    if (!port[0]) return false;
    if (midi_output_write_ - midi_output_read_ == midi_output_queue_.size()) {
        midi_output_read_ = midi_output_write_;
        ++midi_output_overflows_;
        return false;
    }
    auto& packet = midi_output_queue_[midi_output_write_++ % midi_output_queue_.size()];
    std::strcpy(packet.port.data(), port);
    packet.track = track;
    packet.frame = midi_frame_base_ + static_cast<uint32_t>(frame);
    packet.bytes = {status, a, b};
    packet.size = status >= 0xf8 ? 1 : (status & 0xf0) == 0xc0 ? 2 : 3;
    return true;
}

bool PolyphonicSession::pop_midi_output(uint32_t presented, GrooveMidiPacket& packet) {
    while (midi_output_read_ != midi_output_write_) {
        const auto& next = midi_output_queue_[midi_output_read_ % midi_output_queue_.size()];
        if (next.size && static_cast<int32_t>(presented - next.frame) < 0) return false;
        ++midi_output_read_;
        if (!next.size) continue;
        packet = next;
        return true;
    }
    return false;
}

void PolyphonicSession::reset_midi_output(const char* port) {
    for (unsigned i = midi_output_read_; i != midi_output_write_; ++i) {
        auto& event = midi_output_queue_[i % midi_output_queue_.size()];
        if (!std::strcmp(port, event.port.data())) event.size = 0;
    }
    for (int t = 0; t < LAB_TRACKS; ++t) {
        if (std::strcmp(port, midi_destination(t))) continue;
        if (seq.project.tracks[t].engine == ENGINE_MIDI) reset_external_parameters(t);
        else {
            drum_output_held_[t].fill(0);
            output_notes_[t].reset();
        }
    }
}

void PolyphonicSession::reset_external_parameters(int t) {
    parameters_[t].step = -2;
    sent_cc_[t].fill(-1);
    sent_program_[t] = -1;
}

void PolyphonicSession::refresh_midi_monitor(int t) {
    const auto& track = seq.project.tracks[t];
    const char* primary = primary_midi_port_[0] ? primary_midi_port_.data() : midi_input_port_.data();
    seq.playback[t].monitor_blocked = !track.monitor || !track.output[0] ||
        !std::strcmp(track.output, primary);
}

bool PolyphonicSession::change_output(int t, const char* port, int channel, bool monitor) {
    auto& track = seq.project.tracks[t];
    if (track.engine != ENGINE_MIDI || std::strlen(port) >= sizeof track.output ||
        channel < 1 || channel > 16) return false;
    const auto old = track;
    LabTrack proposed = track;
    std::strcpy(proposed.output, port);
    proposed.send_channel = channel;
    proposed.monitor = monitor;
    track = proposed;
    const bool valid = lab_output_valid(&seq.project, t);
    track = old;
    if (!valid) return false;
    const bool destination_changed = std::strcmp(old.output, proposed.output) || old.send_channel != channel;
    if (!destination_changed && old.monitor == monitor) return true;
    if (destination_changed) {
        if (tracks) {
            track_transport.silence(*tracks, t);
            track_transport.release_track_source(*tracks, t, TrackTransport::Midi);
            finish_play_dubs(track.id);
            track_transport.release_track_source(*tracks, t, TrackTransport::Keyboard);
        }
        lab_panic_track(&seq, t);
    } else if (!monitor) {
        if (tracks) track_transport.release_track_source(*tracks, t, TrackTransport::Midi);
        else lab_release_source(&seq, t, LAB_MIDI);
    }
    track = proposed;
    refresh_midi_monitor(t);
    if (destination_changed) reset_external_parameters(t);
    ++seq.revision;
    return true;
}

bool PolyphonicSession::change_output_cc(int t, int index, int delta) {
    auto& track = seq.project.tracks[t];
    if (index < 0 || index >= LAB_MIDI_CCS || track.engine != ENGINE_MIDI || !delta) return false;
    auto& cc = track.send_cc[index];
    const int before = cc;
    int candidate = (before + delta % 120 + 120) % 120;
    const int direction = delta < 0 ? -1 : 1;
    for (int attempts = 0; attempts < 120; ++attempts) {
        cc = candidate;
        if (lab_output_valid(&seq.project, t)) break;
        cc = before;
        candidate = (candidate + direction + 120) % 120;
    }
    if (before == cc) return false;
    reset_external_parameters(t);
    ++seq.revision;
    return true;
}

void PolyphonicSession::change_program(int t, int program) {
    auto& track = seq.project.tracks[t];
    program = lab_clamp(program, 0, 128);
    if (track.engine != ENGINE_MIDI || track.program == program) return;
    track.program = program;
    parameters_[t].step = -2;
    sent_program_[t] = -1;
    ++seq.revision;
}

bool PolyphonicSession::send_program(int t) {
    const auto& track = seq.project.tracks[t];
    if (track.engine != ENGINE_MIDI || !track.output[0] || !track.program) return false;
    if (!midi_output(track.output, track.id, frame_, 0xc0 | (track.send_channel - 1), track.program - 1)) return false;
    sent_program_[t] = track.program;
    return true;
}

std::string PolyphonicSession::drum_label(int slot, int lane) const {
    const auto& d = descriptor(slot);
    if (unsigned(lane) >= d.voice_count) return {};
    if (d.engine != ENGINE_PCM) return d.voices[lane].name;
    const auto& kit = tracks->parts[slot].pcm;
    if (kit) {
        const auto& pad = kit->pads[lane];
        if (!pad.name.empty()) return pad.name;
        if (!pad.path.empty()) return std::filesystem::path(pad.path).stem().string();
    }
    return (lane < 9 ? "0" : "") + std::to_string(lane + 1);
}

int PolyphonicSession::drum_input_note(int t, int lane) const {
    const int mapped = tracks->parts[t].drum_input[lane];
    return mapped ? mapped - 1 : descriptor(t).voices[lane].note;
}

bool PolyphonicSession::change_drum_input(int t, int lane, int pitch) {
    if (!tracks || tracks->parts[t].engine.type != TrackType::Drums || lane < 0 ||
        lane >= descriptor(t).voice_count || pitch < 0 || pitch > 127) return false;
    for (int other = 0; other < descriptor(t).voice_count; ++other)
        if (other != lane && drum_input_note(t, other) == pitch) return false;
    auto& mapped = tracks->parts[t].drum_input[lane];
    const auto next = pitch == descriptor(t).voices[lane].note ? 0 : pitch + 1;
    if (mapped != next) {
        mapped = next;
        ++seq.revision;
    }
    return true;
}

int PolyphonicSession::drum_output_note(int t, int lane) const {
    const int mapped = tracks->parts[t].drum_route.notes[lane];
    return mapped ? mapped - 1 : descriptor(t).voices[lane].note;
}

bool PolyphonicSession::change_drum_output_note(int t, int lane, int pitch) {
    if (!tracks || tracks->parts[t].engine.type != TrackType::Drums || lane < 0 ||
        lane >= descriptor(t).voice_count || pitch < 0 || pitch > 127) return false;
    auto& mapped = tracks->parts[t].drum_route.notes[lane];
    const auto next = pitch == descriptor(t).voices[lane].note ? 0 : pitch + 1;
    if (mapped != next) {
        mapped = next;
        ++seq.revision;
    }
    return true;
}

bool PolyphonicSession::change_drum_destination(int t, const char* port, int channel) {
    if (!tracks || tracks->parts[t].engine.type != TrackType::Drums ||
        std::strlen(port) >= LAB_MIDI_PORT || channel < 1 || channel > 16) return false;
    auto& route = tracks->parts[t].drum_route;
    std::array<char, LAB_MIDI_PORT> destination{};
    std::strcpy(destination.data(), port);
    if (!lab_port_valid(destination.data())) return false;
    if (route.port == destination && route.channel == channel) return true;
    for (int lane = 0; lane < DRUM_LANES; ++lane) drum_midi_event(t, lane, 0);
    route.port = destination;
    route.channel = channel;
    ++seq.revision;
    return true;
}

const char* PolyphonicSession::midi_destination(int t) const {
    const auto& track = seq.project.tracks[t];
    if (track.engine == ENGINE_MIDI) return track.output;
    if (tracks && tracks->parts[t].engine.type == TrackType::Drums)
        return tracks->parts[t].drum_route.port.data();
    return "";
}

int PolyphonicSession::midi_send_channel(int t) const {
    if (seq.project.tracks[t].engine == ENGINE_MIDI) return seq.project.tracks[t].send_channel;
    return tracks ? tracks->parts[t].drum_route.channel : 1;
}

bool PolyphonicSession::shares_midi_destination(int t, int other) const {
    const auto* port = midi_destination(t);
    return other != t && port[0] && midi_send_channel(other) == midi_send_channel(t) &&
        !std::strcmp(midi_destination(other), port);
}

bool PolyphonicSession::other_midi_owner(int t, int pitch) const {
    for (int other = 0; other < LAB_TRACKS; ++other)
        if (output_notes_[other][pitch] && shares_midi_destination(t, other)) return true;
    return false;
}

void PolyphonicSession::drum_midi_event(int t, int lane, int velocity) {
    auto& held = drum_output_held_[t];
    const auto* port = midi_destination(t);
    const int channel = midi_send_channel(t) - 1;
    const auto owner = seq.project.tracks[t].id;
    if (velocity && port[0]) {
        if (!held[lane]) held[lane] = drum_output_note(t, lane) + 1;
        const int note = held[lane] - 1;
        if (!other_midi_owner(t, note)) {
            // A repeated drum strike retriggers the wire note. The final release
            // still belongs to the last source holding any lane mapped to it.
            if (output_notes_[t][note]) midi_output(port, owner, frame_, 0x80 | channel, note, 0);
            midi_output(port, owner, frame_, 0x90 | channel, note, velocity);
        }
        output_notes_[t].set(note);
    } else if (held[lane]) {
        const int key = std::exchange(held[lane], 0);
        if (std::find(held.begin(), held.end(), key) != held.end()) return;
        const int note = key - 1;
        output_notes_[t].reset(note);
        if (!other_midi_owner(t, note)) midi_output(port, owner, frame_, 0x80 | channel, note, 0);
    }
}

bool PolyphonicSession::change_sync(const char* port, int mode) {
    if (mode < 0 || mode > 2) return false;
    char destination[LAB_MIDI_PORT]{};
    if (mode) {
        if (!port[0] || std::strlen(port) >= sizeof destination) return false;
        std::strcpy(destination, port);
        if (!lab_port_valid(destination)) return false;
    }
    auto& project = seq.project;
    if (project.sync_mode == mode && !std::strcmp(project.sync_output, destination)) return false;
    if (playing() && !track_transport.preroll()) transport_output(this, false, -1);
    project.sync_mode = mode;
    std::strcpy(project.sync_output, destination);
    if (playing() && !track_transport.preroll()) transport_output(this, true, seq.position >= LAB_STEP ? 1 : -1);
    ++seq.revision;
    return true;
}

void PolyphonicSession::external_event(LabSound event, int t, int item, int velocity) {
    const auto& track = seq.project.tracks[t];
    const auto channel = track.send_channel - 1;
    switch (event) {
    case LAB_ATTACK:
        parameters(t, tracks ? track_transport.cursor(t).step : lab_playing_step(&seq, t));
        activity_until_[t] = frame_ + 6615;
        output_notes_[t][item] = true;
        if (!other_midi_owner(t, item)) midi_output(track.output, track.id, frame_, 0x90 | channel, item, velocity);
        break;
    case LAB_RELEASE:
        output_notes_[t][item] = false;
        if (!other_midi_owner(t, item)) midi_output(track.output, track.id, frame_, 0x80 | channel, item, 0);
        break;
    case LAB_PANIC:
        // The sequencer has already released this track's sources. A channel-wide
        // panic would cut off notes still owned by another track.
        for (int other = 0; other < LAB_TRACKS; ++other)
            if (shares_midi_destination(t, other)) return;
        for (unsigned i = midi_output_read_; i != midi_output_write_; ++i) {
            auto& packet = midi_output_queue_[i % midi_output_queue_.size()];
            if (packet.track == track.id && (packet.bytes[0] & 0xf0) == 0x90) packet.size = 0;
        }
        midi_output(track.output, track.id, frame_, 0xb0 | channel, 123, 0);
        break;
    case LAB_CC: midi_output(track.output, track.id, frame_, 0xb0 | channel, item, velocity); break;
    case LAB_PARAMETERS: parameters(t, item); break;
    case LAB_FREE: output_notes_[t].reset(); reset_external_parameters(t); activity_until_[t] = 0; break;
    default: break;
    }
}

void PolyphonicSession::transport_output(void* context, bool playing, int entry) {
    auto& session = *static_cast<PolyphonicSession*>(context);
    const auto& p = session.seq.project;
    if (playing) {
        const auto at = session.seq.position - session.transport_lead_in_;
        session.next_clock_ = session.tracks ? uint64_t(at) / (PHRASE_BEAT / 24) : 0;
    }
    if (p.sync_mode != 2) return;
    if (!playing || entry <= 0) {
        session.midi_output(p.sync_output, 0, session.frame_, playing ? 0xfa : 0xfc);
        return;
    }
    unsigned sixteenths = session.tracks ? unsigned((session.seq.position - session.transport_lead_in_) / LAB_STEP) : 0;
    for (int i = 0; !session.tracks && i < entry; ++i) {
        const auto& part = p.entries[i];
        sixteenths += part.repeats * p.patterns[lab_pattern_find(&p, part.pattern)].bars * LAB_STEPS;
    }
    // MIDI song position contains 14 bits, in units of six clocks (a sixteenth).
    if (sixteenths >= 16384) {
        session.parameter_status_ = "Song position exceeds MIDI seek range";
        return;
    }
    session.midi_output(p.sync_output, 0, session.frame_, 0xf2, sixteenths & 127, sixteenths >> 7);
    session.midi_output(p.sync_output, 0, session.frame_, 0xfb);
}

void PolyphonicSession::midi_clock() {
    if (!playing() || track_transport.preroll() || !seq.project.sync_mode) return;
    constexpr unsigned ticks_per_clock = PHRASE_BEAT / 24;
    const double frames_per_tick = 44100.0 * 60 / (PHRASE_BEAT * seq.project.bpm);
    while (next_clock_ * ticks_per_clock + transport_lead_in_ <= seq.position) {
        const double delta = (next_clock_ * ticks_per_clock + transport_lead_in_ - seq.anchor) * frames_per_tick;
        const int64_t due = static_cast<int64_t>(seq.anchor_frame) + std::llround(delta);
        midi_output(seq.project.sync_output, 0, std::max<int64_t>(0, due), 0xf8);
        ++next_clock_;
    }
}

void PolyphonicSession::restart_monitor_clock() {
    click_left_ = 0;
    monitor_beat_frame_ = double(frame_);
    monitor_period_ = 0;
    monitor_beat_ = 0;
}

void PolyphonicSession::set_metronome(MetronomeMode mode) {
    if (metronome_ == mode) return;
    metronome_ = mode;
    if (!playing()) restart_monitor_clock();
    if (mode == MetronomeMode::Off || mode == MetronomeMode::CountIn) click_left_ = 0;
}

void PolyphonicSession::mix_metronome() {
    const bool running = playing();
    if (!tracks || metronome_ == MetronomeMode::Off ||
        (!running && metronome_ != MetronomeMode::Always) ||
        (metronome_ == MetronomeMode::Record && !dub_ && !track_transport.taking())) {
        click_left_ = 0;
        return;
    }
    constexpr unsigned length = 264;
    const double frames_per_beat = 44100.0 * 60 / seq.project.bpm;
    const double frames_per_tick = frames_per_beat / PHRASE_BEAT;
    auto beat = monitor_beat_;
    uint64_t tick = 0;
    int64_t onset;
    if (running) {
        const auto origin = track_transport.preroll() ? track_transport.section_start() : 0;
        beat = uint64_t(std::max(0.0, std::ceil((seq.position - origin - 0.5 / frames_per_tick) / PHRASE_BEAT)));
        tick = origin + beat * PHRASE_BEAT;
        onset = int64_t(seq.anchor_frame) + std::llround((tick - seq.anchor) * frames_per_tick);
    } else {
        if (monitor_period_ && monitor_period_ != frames_per_beat)
            monitor_beat_frame_ = frame_ + (monitor_beat_frame_ - frame_) * frames_per_beat / monitor_period_;
        monitor_period_ = frames_per_beat;
        onset = std::llround(monitor_beat_frame_);
    }
    const auto offset = onset - int64_t(frame_);
    const bool starts_in_block = offset >= 0 && offset < PHRASE_BLOCK &&
        (metronome_ != MetronomeMode::CountIn || track_transport.count_click(tick));
    if (!running && starts_in_block) {
        monitor_beat_frame_ += frames_per_beat;
        ++monitor_beat_;
    }
    if (!click_left_ && !starts_in_block) return;
    for (unsigned i = 0; i < PHRASE_BLOCK; ++i) {
        if (starts_in_block && i == unsigned(offset)) {
            click_left_ = length;
            click_period_ = beat % (LAB_BAR / PHRASE_BEAT) == 0 ? 28 : 44;
        }
        if (!click_left_) continue;
        const float phase = float((length - click_left_) % click_period_) / click_period_;
        const float envelope = float(click_left_--) / length;
        const float click = .20f * (1.f - 4.f * std::abs(phase - .5f)) * envelope * envelope;
        const int left = block_[2*i], right = block_[2*i+1];
        // Both channels share the available click headroom so the program
        // stereo difference and the recording tap stay intact.
        const int offset = std::clamp(int(std::lround(click * 32768)),
            -master_ceiling_pcm - std::min(left, right),
             master_ceiling_pcm - std::max(left, right));
        block_[2*i] = int16_t(left + offset);
        block_[2*i+1] = int16_t(right + offset);
    }
}

namespace {
constexpr float kMeterScale = 16384.0f;

uint32_t encode_meter_peak(float peak) {
    if (!(peak > 0.0f) || !std::isfinite(peak)) return 0u;
    const float scaled = peak * kMeterScale;
    return scaled >= 65535.0f ? 65535u : static_cast<uint32_t>(scaled);
}

float decode_meter_peak(uint32_t encoded) {
    return static_cast<float>(encoded) / kMeterScale;
}
} // namespace

PolyphonicSession::MeterSnapshot PolyphonicSession::meters() const {
    MeterSnapshot snap;
    for (int t = 0; t < LAB_TRACKS; ++t)
        snap.track_peak[t] = decode_meter_peak(meter_track_peak_[t].load(std::memory_order_relaxed));
    snap.master_left = decode_meter_peak(meter_master_left_.load(std::memory_order_relaxed));
    snap.master_right = decode_meter_peak(meter_master_right_.load(std::memory_order_relaxed));
    snap.clip_count = meter_clip_count_.load(std::memory_order_relaxed);
    snap.render_serial = meter_render_serial_.load(std::memory_order_relaxed);
    return snap;
}

void PolyphonicSession::reset_clip_count() {
    clipped_frames_ = 0;
    meter_clip_count_.store(0, std::memory_order_relaxed);
}

void PolyphonicSession::reset_meters() {
    peak_ = 0.0f;
    master_left_peak_ = 0.0f;
    master_right_peak_ = 0.0f;
    master_limiter_.reset();
    track_peak_.fill(0.0f);
    for (auto& p : meter_track_peak_) p.store(0, std::memory_order_relaxed);
    meter_master_left_.store(0, std::memory_order_relaxed);
    meter_master_right_.store(0, std::memory_order_relaxed);
}

bool PolyphonicSession::render(int16_t* output, size_t frames, unsigned channels, int16_t* recording) {
    constexpr uint64_t tail_frames = ((44100 + PHRASE_BLOCK - 1) / PHRASE_BLOCK) * PHRASE_BLOCK;
    bool capture_end = false;
    while (frames) {
        if (position_ == PHRASE_BLOCK) {
            if (!tracks) lab_advance(&seq, frame_);
            else {
                seq.frame = frame_;
                if (playing()) {
                    seq.position = seq.anchor + (frame_ - seq.anchor_frame) *
                        (PHRASE_BEAT / (44100.0 * 60)) * seq.project.bpm;
                    const bool preroll = track_transport.preroll();
                    const auto start = track_transport.section_start();
                    sequence_dispatch_ = true;
                    const bool ended = track_transport.advance(*tracks, seq.project, seq.position);
                    sequence_dispatch_ = false;
                    if (!ended) prepare_audio_transitions();
                    seq.entry = track_transport.section();
                    if (preroll && !track_transport.preroll()) {
                        transport_lead_in_ = track_transport.section_start() - start;
                        transport_output(this, true, seq.entry);
                    }
                    if (ended) {
                        finish_play_dubs();
                        seq.playing = false;
                        seq.song_finished = true;
                        transport_output(this, false, -1);
                        restart_monitor_clock();
                    }
                }
            }
            if (live_pattern_ >= 0 && (!seq.playing || live_pattern_ != seq.sound || live_cycle_ != seq.cycle))
                clear_live();
            consume();
            midi_clock();
            if (!tracks) lab_dispatch(&seq);
            if (!seq.song_finished) tail_end_ = 0;
            else if (!tail_end_) tail_end_ = frame_ + tail_frames;
            if (tail_end_ && frame_ >= tail_end_) {
                seq.song_finished = false;
                tail_end_ = 0;
            }
            if (tracks || (!seq.playing && !tail_end_))
                for (int t = 0; t < LAB_TRACKS; ++t)
                    parameters(t, tracks ? track_transport.cursor(t).step : -1);
            uint32_t fx_mask = 0;
            if (tracks) for (int t = 0; t < LAB_TRACKS; ++t)
                if (seq.project.tracks[t].engine == ENGINE_AMY && fx_racks_[t].enabled()) fx_mask |= uint32_t(1) << t;
            if (fx_mask) {
                amy_driver_set_bus_fx_hook(amy_bus_fx, this);
                amy_driver_set_bus_fx_mask(fx_mask);
            }
            engine_->render_stereo(synth_left_, synth_right_, PHRASE_BLOCK);
            if (fx_mask) amy_driver_set_bus_fx_hook(nullptr, nullptr);
            std::array<float, LAB_TRACKS> block_track_peak{};
            for (int t = 0; t < LAB_TRACKS; ++t) {
                if (seq.project.tracks[t].id && seq.project.tracks[t].engine == ENGINE_AMY)
                    block_track_peak[t] = amy_driver_take_bus_peak(t) * .68f;
            }
            for (unsigned i = 0; i < PHRASE_BLOCK; ++i) {
                synth_left_[i] *= .68f;
                synth_right_[i] *= .68f;
            }
            const bool transport_running = playing() && !track_transport.preroll();
            const double transport_beat = (track_transport.preroll() ? track_transport.section_start() :
                seq.position - transport_lead_in_) / PHRASE_BEAT;
            for (int t = 0; t < LAB_TRACKS; ++t) {
                const auto& track = seq.project.tracks[t];
                auto& plugin = plugins_[t].instance;
                const bool audio_trk = is_audio(t);
                if (track.kind != TRACK_DRUM && !plugin && !audio_trk) continue;
                if (plugin) {
                    plugin->run(drum_, plugin_right_,
                        {frame_, transport_beat, float(seq.project.bpm), transport_running});
                } else if (audio_trk) {
                    const auto& cur_a = track_transport.cursor(t);
                    AudioStretchMode sm = AudioStretchMode::Free;
                    float tempo_ratio = 1.0f;
                    if (cur_a.pattern) {
                        sm = cur_a.pattern->audio.stretch_mode;
                        if (sm != AudioStretchMode::Free && cur_a.pattern->audio.source_bpm > 0.0f && seq.project.bpm > 0)
                            tempo_ratio = float(double(seq.project.bpm) / double(cur_a.pattern->audio.source_bpm));
                    }
                    const float pitch_ratio = float(std::pow(2.0, double(tracks->parts[t].transpose) / 12.0));
                    audio_streams_.set_stretch_params(t, tempo_ratio, pitch_ratio, sm);
                    audio_streams_.render_block(t, drum_, plugin_right_, PHRASE_BLOCK);
                } else if (track.engine == ENGINE_PCM) {
                    active_drum(t).render_stereo(drum_, plugin_right_, PHRASE_BLOCK);
                } else active_drum(t).render(drum_, PHRASE_BLOCK);
                const bool wet = fx_racks_[t].enabled();
                if (wet) {
                    if (!plugin && !audio_trk && track.engine != ENGINE_PCM) std::copy_n(drum_, PHRASE_BLOCK, plugin_right_);
                    fx_racks_[t].process(drum_, plugin_right_, frame_, transport_beat,
                                         transport_running, seq.project.bpm);
                }
                auto& mix = parameters_[t];
                // Leave headroom for the AMY bus and ramp changes for one block.
                const bool stereo_src = plugin || audio_trk;
                const float gain = stereo_src ? (lab_sequence_audible(&seq.project, t) ? .32f * track.level / 100 : 0) :
                    .16f * std::max(0, mix.level) / 100;
                const int pan = stereo_src ? track.pan + 50 : mix.pan;
                const float left = gain * std::min(1.0f, (100 - pan) * .02f);
                const float right = gain * std::min(1.0f, pan * .02f);
                const float left_step = (left - mix.left) / PHRASE_BLOCK;
                const float right_step = (right - mix.right) / PHRASE_BLOCK;
                float t_peak = 0.0f;
                for (unsigned i = 0; i < PHRASE_BLOCK; ++i) {
                    mix.left += left_step;
                    mix.right += right_step;
                    const float l = mix.left * drum_[i];
                    const float r = mix.right * (stereo_src || track.engine == ENGINE_PCM || wet ? plugin_right_[i] : drum_[i]);
                    synth_left_[i] += l;
                    synth_right_[i] += r;
                    const float mag = std::max(std::abs(l), std::abs(r));
                    if (mag > t_peak) t_peak = mag;
                }
                block_track_peak[t] = t_peak;
                mix.left = left;
                mix.right = right;
            }
            for (int t = 0; t < LAB_TRACKS; ++t) {
                float p = std::max(track_peak_[t] * .94f, block_track_peak[t]);
                if (p < 1e-5f) p = 0.0f;
                track_peak_[t] = p;
                meter_track_peak_[t].store(encode_meter_peak(p), std::memory_order_relaxed);
            }
            peak_ *= .94f;
            float block_left_peak = 0.0f, block_right_peak = 0.0f;
            uint32_t block_clips = 0;
            const float master_gain = master_trim_gain * master_level_gain(tracks ? tracks->master_level : 0);
            for (unsigned i = 0; i < PHRASE_BLOCK; ++i) {
                synth_left_[i] *= master_gain;
                synth_right_[i] *= master_gain;
                if (std::abs(synth_left_[i]) < 1e-30f) synth_left_[i] = 0.0f;
                if (std::abs(synth_right_[i]) < 1e-30f) synth_right_[i] = 0.0f;
                const float pre_limiter_peak = master_limiter_.process(synth_left_[i], synth_right_[i]);
                if (pre_limiter_peak > master_ceiling) {
                    ++clipped_frames_;
                    ++block_clips;
                }
                const float al = std::abs(synth_left_[i]);
                const float ar = std::abs(synth_right_[i]);
                if (al > block_left_peak) block_left_peak = al;
                if (ar > block_right_peak) block_right_peak = ar;
                peak_ = std::max(peak_, std::max(al, ar));
                const auto pcm = [](float sample) {
                    return static_cast<int16_t>(std::lround(std::clamp(sample, -1.0f, 32767.0f/32768) * 32768));
                };
                block_[2*i] = pcm(synth_left_[i]);
                block_[2*i+1] = pcm(synth_right_[i]);
            }
            master_left_peak_ = std::max(master_left_peak_ * .94f, block_left_peak);
            if (master_left_peak_ < 1e-5f) master_left_peak_ = 0.0f;
            master_right_peak_ = std::max(master_right_peak_ * .94f, block_right_peak);
            if (master_right_peak_ < 1e-5f) master_right_peak_ = 0.0f;
            meter_master_left_.store(encode_meter_peak(master_left_peak_), std::memory_order_relaxed);
            meter_master_right_.store(encode_meter_peak(master_right_peak_), std::memory_order_relaxed);
            if (block_clips) meter_clip_count_.fetch_add(block_clips, std::memory_order_relaxed);
            meter_render_serial_.fetch_add(1, std::memory_order_relaxed);
            std::copy_n(block_, 2 * PHRASE_BLOCK, recording_block_);
            mix_metronome();
            position_ = 0;
            frame_ += PHRASE_BLOCK;
        }
        const auto count = std::min(frames, PHRASE_BLOCK - position_);
        if (channels == 2) {
            std::copy_n(block_ + 2 * position_, 2 * count, output);
            if (recording) std::copy_n(recording_block_ + 2 * position_, 2 * count, recording);
        } else {
            for (size_t i = 0; i < count; ++i) {
                const auto offset = 2 * (position_ + i);
                output[i] = (int(block_[offset]) + block_[offset + 1]) / 2;
                if (recording)
                    recording[i] = (int(recording_block_[offset]) + recording_block_[offset + 1]) / 2;
            }
        }
        position_ += count;
        if (tail_end_ && frame_ == tail_end_ && position_ == PHRASE_BLOCK) capture_end = true;
        output += count * channels;
        if (recording) recording += count * channels;
        frames -= count;
    }
    return capture_end;
}
}
