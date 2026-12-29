// SPDX-License-Identifier: MIT
#include "track_commands.h"
#include "session.h"
#include <algorithm>
#include <cstring>

namespace model {
namespace {
size_t state_storage(const instrument::Lv2State& state) {
    size_t bytes = state.assets.capacity() * sizeof(instrument::Lv2Asset) +
        state.properties.capacity() * sizeof(instrument::Lv2Property);
    for (const auto& asset : state.assets) bytes += asset.name.capacity() + asset.bytes.capacity();
    for (const auto& property : state.properties)
        bytes += property.key.capacity() + property.type.capacity() + property.bytes.capacity();
    return bytes;
}

size_t project_storage(const TrackProject& project) {
    size_t bytes = project.sections.capacity() * sizeof(SongSection);
    for (const auto& section : project.sections)
        bytes += section.name.capacity() + section.assignments.capacity() * sizeof(SectionAssignment);
    for (const auto& part : project.parts) {
        bytes += part.engine.plugin_uri.capacity() + part.patterns.size() * sizeof(TrackPattern) +
                 part.chain.capacity() * sizeof(ChainEntry) + part.plugin_controls.capacity() * sizeof(PluginControl);
        for (const auto& p : part.patterns)
            bytes += p.name.capacity() + p.notes.capacity() * sizeof(TrackNote) + p.points.capacity() * sizeof(TrackPoint);
        for (const auto& control : part.plugin_controls) bytes += control.symbol.capacity();
        bytes += state_storage(part.plugin_state);
        for (const auto& fx : part.fx_slots)
            bytes += fx.lv2_uri.capacity() + fx.params.capacity() * sizeof(float) + state_storage(fx.lv2_state);
    }
    return bytes;
}

size_t settings_storage(const LabProject& settings) {
    size_t bytes = 0;
    for (const auto& pattern : settings.patterns) {
        for (const auto count : pattern.used) bytes += count * sizeof(LabNote);
        for (const auto& kit : pattern.kits) if (kit.events) bytes += LAB_AUTOMATION * sizeof(LabAutomation);
        for (const auto& kit : pattern.levels) if (kit.events) bytes += LAB_AUTOMATION * sizeof(LabAutomation);
    }
    return bytes;
}

size_t performance_storage(const std::shared_ptr<const PerformanceState>& state) {
    if (!state) return 0;
    size_t bytes = sizeof(*state) + settings_storage(state->settings);
    for (const auto& part : state->parts) {
        bytes += part.plugin.capacity() + part.controls.capacity() * sizeof(PluginControl);
        for (const auto& control : part.controls) bytes += control.symbol.capacity();
    }
    for (const auto& chain : state->effects) for (const auto& fx : chain)
        bytes += fx.lv2_uri.capacity() + fx.params.capacity() * sizeof(float) + state_storage(fx.lv2_state);
    return bytes;
}

void omit_playback_events(TrackPart& part) {
    for (auto& pattern : part.patterns) std::vector<TrackEvent>().swap(pattern.events);
}
}

TrackHistory::Entry::Entry(const PolyphonicSession& session, std::string description, uint64_t id)
    : settings(session.seq.project), project(*session.tracks), label(std::move(description)), token(id) {
    for (auto& part : project.parts) omit_playback_events(part);
    bytes = sizeof(Entry) + project_storage(project) + settings_storage(settings) + label.capacity();
}

void TrackHistory::reset(const PolyphonicSession& session, bool clean) {
    entries_.clear();
    pending_native_ = {};
    pending_pcm_ = 0;
    pending_midi_import_ = false;
    pending_routing_only_ = false;
    pending_performance_ = {};
    cursor_ = bytes_ = 0;
    pending_.clear();
    gesture_.clear();
    previous_gesture_.clear();
    revision_ = session.seq.revision;
    if (session.tracks) {
        entries_.emplace_back(session, "", next_++);
        bytes_ = entries_.back().bytes;
    }
    saved_ = clean ? token() : 0;
}

uint64_t TrackHistory::token() const { return entries_.empty() ? 0 : entries_[cursor_].token; }
bool TrackHistory::dirty() const { return token() != saved_; }

void TrackHistory::describe(std::string label, std::string gesture) {
    pending_native_ = {};
    pending_pcm_ = 0;
    pending_midi_import_ = false;
    pending_routing_only_ = false;
    pending_performance_ = {};
    pending_ = std::move(label);
    gesture_ = std::move(gesture);
}

void TrackHistory::describe_routing(std::string label, std::string gesture) {
    describe(std::move(label), std::move(gesture));
    pending_routing_only_ = true;
}

void TrackHistory::describe_pad(TrackId owner, int lane) {
    describe("Edit Sample Drums pad " + std::to_string(lane + 1));
    pending_pcm_ = owner;
}

void TrackHistory::describe_midi_import() {
    describe("Import MIDI");
    pending_midi_import_ = true;
}

void TrackHistory::describe_performance(std::shared_ptr<const PerformanceState> before,
                                        std::shared_ptr<const PerformanceState> after) {
    describe("Recall performance snapshot");
    pending_performance_ = {std::move(before), std::move(after)};
}

void TrackHistory::describe_native_base(TrackId owner, std::vector<int> controls, std::string label, std::string gesture) {
    describe(std::move(label), std::move(gesture));
    pending_native_ = {owner, std::move(controls)};
}

void TrackHistory::collect(const PolyphonicSession& session) {
    if (!session.tracks || entries_.empty()) return;
    if (revision_ != session.seq.revision) {
        const auto now = std::chrono::steady_clock::now();
        if (pending_.empty()) {
            pending_ = "Control gesture";
            gesture_ = "external";
        }
        const bool merge = cursor_ && cursor_ + 1 == entries_.size() && token() != saved_ && !gesture_.empty() &&
            gesture_ == previous_gesture_ && now - last_ <= std::chrono::milliseconds(450);
        while (entries_.size() > cursor_ + (merge ? 0 : 1)) {
            bytes_ -= entries_.back().bytes;
            entries_.pop_back();
        }
        entries_.emplace_back(session, std::move(pending_), next_++);
        entries_.back().native = std::move(pending_native_);
        entries_.back().pcm_owner = pending_pcm_;
        entries_.back().midi_import = pending_midi_import_;
        entries_.back().routing_only = pending_routing_only_;
        entries_.back().performance = std::move(pending_performance_);
        const auto& e = entries_.back();
        entries_.back().bytes += e.native.controls.capacity() * sizeof(int) +
            performance_storage(e.performance.before) + performance_storage(e.performance.after);
        bytes_ += entries_.back().bytes;
        cursor_ = entries_.size() - 1;
        enforce_budget();
        revision_ = session.seq.revision;
        last_ = now;
        previous_gesture_ = gesture_;
    }
    pending_native_ = {};
    pending_pcm_ = 0;
    pending_midi_import_ = false;
    pending_routing_only_ = false;
    pending_performance_ = {};
    pending_.clear();
    gesture_.clear();
}

void TrackHistory::enforce_budget() {
    while (entries_.size() > 1 && (entries_.size() > levels + 1 || bytes_ > budget)) {
        if (cursor_) {
            bytes_ -= entries_.front().bytes;
            entries_.pop_front();
            --cursor_;
        } else {
            bytes_ -= entries_.back().bytes;
            entries_.pop_back();
        }
    }
}

std::string TrackHistory::label(bool redo) const {
    if (redo) return cursor_ + 1 < entries_.size() ? entries_[cursor_ + 1].label : "";
    return cursor_ ? entries_[cursor_].label : "";
}

void TrackHistory::save_state(const PolyphonicSession& session) {
    if (entries_.empty()) return;
    auto& e = entries_[cursor_];
    for (int i = 0; i < LAB_TRACKS; ++i) {
        auto& saved = e.project.parts[i];
        const auto& current = session.tracks->parts[i];
        saved.plugin_state = current.plugin_state;
        for (int s = 0; s < instrument::kTrackFxSlots; ++s)
            saved.fx_slots[s].lv2_state = current.fx_slots[s].lv2_state;
    }
    update_state_bytes();
}

void TrackHistory::save_plugin_state(int slot, const instrument::Lv2State& state) {
    if (entries_.empty()) return;
    entries_[cursor_].project.parts[slot].plugin_state = state;
    update_state_bytes();
}

void TrackHistory::save_fx_state(const PolyphonicSession& session, int track, int first, int end) {
    if (entries_.empty()) return;
    auto& saved = entries_[cursor_].project.parts[track].fx_slots;
    const auto& current = session.tracks->parts[track].fx_slots;
    for (int slot = first; slot < end; ++slot) saved[slot].lv2_state = current[slot].lv2_state;
    update_state_bytes();
}

void TrackHistory::update_state_bytes() {
    auto& e = entries_[cursor_];
    bytes_ -= e.bytes;
    e.bytes = sizeof(Entry) + project_storage(e.project) + settings_storage(e.settings) + e.label.capacity() +
              e.native.controls.capacity() * sizeof(int) +
              performance_storage(e.performance.before) + performance_storage(e.performance.after);
    bytes_ += e.bytes;
    enforce_budget();
}

void TrackHistory::mark_saved(uint64_t token) {
    saved_ = token;
    previous_gesture_.clear();
}

std::shared_ptr<const PerformanceState> TrackHistory::performance_target(bool redo) const {
    if (redo) return cursor_ + 1 < entries_.size() ? entries_[cursor_ + 1].performance.after : nullptr;
    return cursor_ > 0 ? entries_[cursor_].performance.before : nullptr;
}

bool TrackHistory::is_routing_only(bool redo) const {
    if (label(redo).empty()) return false;
    const auto& edit = entries_[redo ? cursor_ + 1 : cursor_];
    return edit.routing_only;
}

std::unique_ptr<PreparedFxRecall> TrackHistory::prepare_restore_fx(const PolyphonicSession& session, bool redo,
                                                                 std::string& error) const {
    if (auto state = performance_target(redo))
        return session.prepare_fx_recall(state->settings, state->effects, error);
    if (label(redo).empty()) {
        error = redo ? "Nothing to redo" : "Nothing to undo";
        return {};
    }
    const auto& entry = entries_[redo ? cursor_ + 1 : cursor_ - 1];
    std::array<PolyphonicSession::FxChain, LAB_TRACKS> chains;
    for (int slot = 0; slot < LAB_TRACKS; ++slot) chains[slot] = entry.project.parts[slot].fx_slots;
    return session.prepare_fx_recall(entry.settings, chains, error);
}

bool TrackHistory::restore(PolyphonicSession& session, bool redo, std::string& message, PreparedFxRecall* prepared) {
    const auto operation = label(redo);
    if (operation.empty()) { message = redo ? "Nothing to redo" : "Nothing to undo"; return false; }
    if (session.track_transport.taking() || session.track_transport.pending_take() || session.sample_pending()) {
        message = "Stop and finish the take before using history";
        return false;
    }
    const auto next = redo ? cursor_ + 1 : cursor_ - 1;
    const auto& entry = entries_[next];
    const auto& edit = entries_[redo ? next : cursor_];
    const auto& performance = redo ? edit.performance.after : edit.performance.before;
    if (performance) {
        if (!session.restore_performance(*performance, message, prepared)) return false;
    } else if (edit.routing_only && session.tracks) {
        // Routing/I2C/LED-only history entries restore instantaneously without disturbing transport or FX.
        for (int slot = 0; slot < LAB_TRACKS; ++slot)
            session.tracks->parts[slot].cc_routes = entry.project.parts[slot].cc_routes;
        session.tracks->i2c_midi_routes = entry.project.i2c_midi_routes;
        session.tracks->i2c_unit_prefs = entry.project.i2c_unit_prefs;
        session.tracks->control_bindings = entry.project.control_bindings;
        session.tracks->next_i2c_midi_route =
            std::max(entry.project.next_i2c_midi_route, session.tracks->next_i2c_midi_route);
        session.tracks->next_control_binding =
            std::max(entry.project.next_control_binding, session.tracks->next_control_binding);
        session.clear_i2c_led_preview();
        ++session.seq.revision;
    } else if (session.playing()) {
        if (edit.pcm_owner) {
            auto* part = session.tracks->find(edit.pcm_owner);
            const auto* saved = entry.project.find(edit.pcm_owner);
            if (!part || !saved || !part->pcm_active || !saved->pcm_active) {
                message = "Sample Drums track changed";
                return false;
            }
            // Keep the playhead and any ringing hit on its original buffer.
            part->pcm = saved->pcm;
            ++session.seq.revision;
        } else if (edit.native.owner) {
            if (!session.restore_native_base(entry.settings, edit.native.owner, edit.native.controls)) {
                message = "Engine control no longer available";
                return false;
            }
        } else if (!session.restore_live_project(entry.settings, entry.project, message, prepared, edit.midi_import)) return false;
    } else {
        // Keep identity allocators monotonic even on a new branch.
        auto settings = entry.settings;
        auto project = entry.project;
        settings.next_track = std::max(settings.next_track, session.seq.project.next_track);
        project.next_pattern = std::max(project.next_pattern, session.tracks->next_pattern);
        project.next_i2c_midi_route = std::max(project.next_i2c_midi_route, session.tracks->next_i2c_midi_route);
        project.next_control_binding = std::max(project.next_control_binding, session.tracks->next_control_binding);
        if (!session.install_tracks(settings, std::move(project), true, -1, true)) {
            message = "Unable to prepare history state";
            return false;
        }
    }
    cursor_ = next;
    revision_ = session.seq.revision;
    previous_gesture_.clear();
    message = (redo ? "Redid " : "Undid ") + operation;
    return true;
}

const char* TrackClipboard::label() const {
    switch (kind_) {
    case ClipboardKind::Track: return "Track";
    case ClipboardKind::Configuration: return "Configuration";
    case ClipboardKind::Pattern: return "Pattern";
    case ClipboardKind::Empty: return "Empty";
    }
    return "Empty";
}

bool TrackClipboard::copy(PolyphonicSession& session, int slot, ClipboardKind kind, std::string& message) {
    if (!session.tracks || slot < 0 || slot >= LAB_TRACKS || !session.tracks->parts[slot].owner ||
        kind == ClipboardKind::Empty) return false;
    TrackClipboard next;
    next.kind_ = kind;
    next.track_ = session.seq.project.tracks[slot];
    const auto& source = session.tracks->parts[slot];
    if (kind == ClipboardKind::Pattern) {
        next.part_.engine = source.engine;
        next.part_.pcm = source.pcm;
        next.part_.pcm_active = source.pcm_active;
        for (const auto& control : source.plugin_controls) next.part_.plugin_controls.push_back({control.symbol, {}, 0});
        next.part_.patterns.push_back(*source.find(source.selected));
        for (int s = 0; s < instrument::kTrackFxSlots; ++s) {
            const auto& fx = source.fx_slots[s];
            auto& identity = next.part_.fx_slots[s];
            identity.kind = fx.kind;
            identity.internal_id = fx.internal_id;
            identity.lv2_uri = fx.lv2_uri;
        }
    } else {
        next.part_ = source;
        if (!session.capture_plugin_state(slot, next.part_.plugin_state, message) ||
            !session.capture_fx_state(slot, next.part_.fx_slots, message)) return false;
        if (kind == ClipboardKind::Configuration) {
            next.part_.patterns.clear();
            next.part_.chain.clear();
            next.part_.use_chain = false;
        }
        const auto& settings = session.seq.project;
        std::copy_n(settings.synth_base[slot], AMY_LEGACY_PARAMS, next.synth_base_.begin());
        std::copy_n(settings.synth_edits[slot], AMY_PARAMS, next.synth_edits_.begin());
        next.synth_controls_ = settings.synth_controls[slot];
        if (next.track_.kind == TRACK_DRUM) {
            for (int k = 0; k < DRUM_KITS; ++k) {
                const int bank = next.track_.kit_slot * DRUM_KITS + k;
                std::copy_n(settings.base[bank], DRUM_CONTROLS, next.drum_base_[k].begin());
                next.drum_controls_[k] = settings.drum_controls[bank];
            }
        }
    }
    omit_playback_events(next.part_);
    *this = std::move(next);
    message = std::string("Copied ") + label();
    return true;
}

bool TrackClipboard::paste(PolyphonicSession& session, int slot, TrackId& selected, std::string& message) const {
    if (kind_ == ClipboardKind::Empty) { message = "Clipboard empty"; return false; }
    if (!session.tracks || session.playing() || session.track_transport.taking() || session.track_transport.pending_take() || session.sample_pending()) {
        message = "Stop and finish the take before pasting"; return false;
    }
    auto& project = *session.tracks;
    auto& settings = session.seq.project;
    if (kind_ == ClipboardKind::Pattern) {
        if (slot < 0 || slot >= LAB_TRACKS || !project.parts[slot].owner) return false;
        auto& target = project.parts[slot];
        auto pattern = part_.patterns.front();
        const bool drums = part_.engine.type == TrackType::Drums;
        const bool audio = part_.engine.type == TrackType::Audio;
        if (audio != (target.engine.type == TrackType::Audio)) {
            message = "Audio patterns can only paste onto Audio tracks"; return false;
        }
        if (!pattern.notes.empty() && (drums != (target.engine.type == TrackType::Drums) ||
                                       (drums && track_.engine != settings.tracks[slot].engine))) {
            message = "Pattern notes use a different instrument or kit"; return false;
        }
        for (auto& point : pattern.points) {
            if (track_cc_parameter(point.parameter)) continue;
            if (point.parameter >= track_fx_base) {
                const int fx = (point.parameter - track_fx_base) / instrument::kFxMaxParams;
                const auto& from = part_.fx_slots[fx];
                const auto& to = target.fx_slots[fx];
                if (from.kind != to.kind || from.internal_id != to.internal_id || from.lv2_uri != to.lv2_uri ||
                    !session.control_available(slot, session.control_index(slot, point.parameter), true)) {
                    message = "Destination lacks the automated FX parameter";
                    return false;
                }
                continue;
            }
            if (part_.engine.type != target.engine.type || track_.engine != settings.tracks[slot].engine ||
                part_.engine.plugin_uri != target.engine.plugin_uri) {
                message = "Pattern automation uses a different instrument"; return false;
            }
            if (target.engine.type != TrackType::Plugin) {
                if (!session.control_available(slot, point.parameter, true)) {
                    message = "Destination patch lacks an automated parameter";
                    return false;
                }
                continue;
            }
            const auto& symbol = part_.plugin_controls[point.parameter].symbol;
            const auto port = std::find_if(target.plugin_controls.begin(), target.plugin_controls.end(),
                [&](const auto& control) { return control.symbol == symbol; });
            if (port == target.plugin_controls.end()) { message = "Destination lacks the automated LV2 port"; return false; }
            point.parameter = port - target.plugin_controls.begin();
        }
        if (pattern.notes.size() + pattern.points.size() > project.content_room()) {
            message = "Project event capacity exhausted"; return false;
        }
        pattern.continued_from = pattern.continues_to = 0;
        pattern.prepare();
        const auto id = project.create(target.owner, pattern.name, pattern.steps);
        if (!id) { message = "Pattern bank or ID capacity exhausted"; return false; }
        pattern.id = id;
        target.patterns.back() = std::move(pattern);
        selected = target.owner;
        ++session.seq.revision;
    } else {
        auto setup = settings;
        auto candidate = project;
        const int added = lab_track_add_config(&setup, &track_);
        if (added < 0) { message = "Track, voice or instrument capacity exhausted"; return false; }
        auto& dest = setup.tracks[added];
        if (dest.kind == TRACK_DRUM) {
            for (int k = 0; k < DRUM_KITS; ++k) {
                const int bank = dest.kit_slot * DRUM_KITS + k;
                std::copy(drum_base_[k].begin(), drum_base_[k].end(), setup.base[bank]);
                setup.drum_controls[bank] = drum_controls_[k];
            }
        } else {
            std::copy(synth_base_.begin(), synth_base_.end(), setup.synth_base[added]);
            std::copy(synth_edits_.begin(), synth_edits_.end(), setup.synth_edits[added]);
            setup.synth_controls[added] = synth_controls_;
        }
        auto& part = candidate.parts[added];
        part = part_;
        part.owner = dest.id;
        const auto needed = kind_ == ClipboardKind::Configuration ? 1 : part.patterns.size();
        if (UINT32_MAX - candidate.next_pattern < needed) { message = "Pattern IDs exhausted"; return false; }
        if (kind_ == ClipboardKind::Configuration) {
            part.launch = candidate.create(part.owner, "Pattern 1", 16);
        } else {
            for (auto& pattern : part.patterns) {
                const auto old = pattern.id;
                const auto fresh = candidate.next_pattern++;
                for (auto& entry : part.chain) if (entry.pattern == old) entry.pattern = fresh;
                pattern.id = fresh;
            }
            const auto remap = [&](PatternId original) -> PatternId {
                for (size_t i = 0; i < part_.patterns.size(); ++i)
                    if (part_.patterns[i].id == original) return part.patterns[i].id;
                return 0;
            };
            part.selected = remap(part_.selected);
            part.launch = remap(part_.launch);
            for (auto& pattern : part.patterns) {
                pattern.continued_from = remap(pattern.continued_from);
                pattern.continues_to = remap(pattern.continues_to);
            }
        }
        const auto* plugin = part.engine.type == TrackType::Plugin ? instrument::lv2_plugin(part.engine.plugin_uri) : nullptr;
        const int required = plugin && plugin->unavailable.empty() ? added : -1;
        if (!session.install_tracks(setup, std::move(candidate), true, required)) {
            message = "Paste exceeds project capacity or has incompatible routing";
            return false;
        }
        selected = dest.id;
    }
    message = std::string("Pasted ") + label();
    return true;
}
}
