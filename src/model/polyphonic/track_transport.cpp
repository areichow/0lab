// SPDX-License-Identifier: MIT
#include "track_transport.h"
#include <algorithm>
#include <cmath>

namespace model {
void TrackTransport::reconcile(const TrackProject& p, int t, int pitch) {
    auto& gates = gates_[t];
    if (p.parts[t].voice == VoiceMode::Mono && p.parts[t].engine.type != TrackType::Drums) {
        int next = -1, velocity = 0;
        uint64_t newest = 0;
        for (const auto& source : gates.held) for (int key = 0; key < 128; ++key) {
            const auto& held = source[key];
            const bool sustained = (&source == &gates.held[Sequence] && gates.sequence_up[key]) ||
                                   (&source == &gates.held[Midi] && gates.sustained[key]);
            if ((held.count || sustained) && held.order > newest) {
                newest = held.order;
                next = key;
                velocity = held.velocity;
            }
        }
        if (gates.mono == next) return;
        if (gates.mono >= 0) send_(context_, LAB_RELEASE, t, gates.mono, 0);
        gates.mono = next;
        if (next >= 0) send_(context_, LAB_ATTACK, t, next, velocity);
        return;
    }
    int velocity = gates.sequence_up[pitch] ? gates.held[Sequence][pitch].velocity :
                   gates.sustained[pitch] ? gates.held[Midi][pitch].velocity : 0;
    for (auto& source : gates.held)
        if (source[pitch].count) velocity = source[pitch].velocity;
    if (gates.sounding[pitch] == (velocity != 0)) return;
    gates.sounding[pitch] = velocity != 0;
    if (p.parts[t].engine.type == TrackType::Drums) {
        if (!velocity) send_(context_, LAB_DRUM_MIDI_OFF, t, pitch, 0);
    } else send_(context_, velocity ? LAB_ATTACK : LAB_RELEASE, t, pitch, velocity);
}

void TrackTransport::set(const TrackProject& p, int t, Source source, int pitch, int velocity, bool stacked) {
    auto& h = gates_[t].held[source][pitch];
    if (velocity) {
        h.count = stacked ? h.count + 1 : 1;
        h.order = ++order_;
        h.velocity = velocity;
    } else if (h.count) h.count = stacked ? h.count - 1 : 0;
    else return;
    reconcile(p, t, pitch);
}

void TrackTransport::clear(const TrackProject& p, int t, Source source) {
    auto& gates = gates_[t];
    for (int lane = 0; p.parts[t].pcm_active && lane < PCM_PADS; ++lane) {
        auto& strike = gates.strikes[lane];
        if (strike.owner < 0 || strike.owner / 256 != int(source)) continue;
        send_(context_, LAB_RELEASE, t, drum_note(lane), 0);
        strike = {};
    }
    if (source == Keyboard) {
        gates.key_sounding.fill(0);
        for (int key = 0; key < int(keyboard_.size()); ++key) {
            auto& gate = keyboard_[key];
            if (gate.track != t) continue;
            capture(p, t, Keyboard, gate.pitch, 0, key);
            gate = {};
        }
    }
    if (source == Midi) {
        gates.pedal = false;
        gates.midi_down.reset();
        gates.midi_sounding.fill(0);
        if (take_slot_ == t) pre_take_midi_.fill(0);
        for (int pitch = 0; pitch < 128; ++pitch) if (gates.sustained[pitch]) {
            gates.sustained.reset(pitch);
            reconcile(p, t, pitch);
        }
    }
    if (source == Sequence) {
        gates.seq_hold_count = 0;
        gates.carried.reset();
        if (gates.sequence_pedal) send_(context_, LAB_CC, t, 64, 0);
        gates.sequence_pedal = false;
        for (int pitch = 0; pitch < 128; ++pitch) if (gates.sequence_up[pitch]) {
            gates.sequence_up.reset(pitch);
            reconcile(p, t, pitch);
        }
    }
    auto& held = gates.held[source];
    if (p.parts[t].voice == VoiceMode::Mono && p.parts[t].engine.type != TrackType::Drums) {
        for (auto& key : held) key.count = 0;
        reconcile(p, t, 0);
    } else {
        for (int pitch = 0; pitch < 128; ++pitch) if (held[pitch].count) {
            held[pitch].count = 0;
            reconcile(p, t, pitch);
        }
    }
}

void TrackTransport::silence(const TrackProject& p, int t) {
    clear(p, t, Sequence);
    if (audio_launch_ && p.parts[t].engine.type == TrackType::Audio) audio_launch_(context_, t, 0, true);
}
void TrackTransport::release(const TrackProject& p, Source source) {
    for (int t = 0; t < LAB_TRACKS; ++t) if (p.parts[t].owner) clear(p, t, source);
}
void TrackTransport::panic(const TrackProject& p) {
    release(p, Sequence);
    release(p, Keyboard);
    release(p, Midi);
    for (int t = 0; t < LAB_TRACKS; ++t) {
        gates_[t] = {};
        if (p.parts[t].pcm_active) send_(context_, LAB_PANIC, t, 0, 0);
        if (audio_launch_ && p.parts[t].engine.type == TrackType::Audio) audio_launch_(context_, t, 0, true);
    }
}

void TrackTransport::drum_hit(const TrackProject& p, int t, Source source, int pitch, int velocity, bool mirror) {
    if (velocity) {
        send_(context_, LAB_ATTACK, t, pitch, velocity);
        if (mirror && p.parts[t].drum_route.port[0]) {
            set(p, t, source, pitch, velocity, source == Sequence && !p.parts[t].pcm_active);
            send_(context_, LAB_DRUM_MIDI_ON, t, pitch, velocity);
        }
    } else set(p, t, source, pitch, 0, source == Sequence);
}

void TrackTransport::live(const TrackProject& p, int t, Source source, int pitch, int velocity, bool monitor,
                          bool mirror_drums, int key_slot, bool pre_count, bool play_key) {
    if (t < 0 || t >= LAB_TRACKS || !p.parts[t].owner) return;
    if (pitch < 0 || pitch > 127 || velocity < 0 || velocity > 127) {
        if (take_slot_ == t && !take_armed_ && source != Sequence) take_full_ = true;
        return;
    }
    const bool drums = p.parts[t].engine.type == TrackType::Drums;
    const int sounding = !monitor ? -1 : drums ? pitch : transposed_pitch(pitch, p.parts[t].transpose);
    const bool owned_key = source == Keyboard && unsigned(key_slot) < keyboard_.size();
    int release_sounding = -1;
    if (owned_key) {
        auto& gate = keyboard_[key_slot];
        if (velocity) {
            if (gate.track >= 0) return;
            gate = {t, pitch, sounding, -1, 0, 0, play_key};
        } else {
            if (gate.track != t || gate.pitch != pitch) return;
            release_sounding = gate.sounding;
        }
    }
    capture(p, t, source, pitch, velocity, owned_key ? key_slot : -1, pre_count);
    if (owned_key && !velocity) keyboard_[key_slot] = {};
    if (!monitor) return;
    if (drums) {
        const int lane = drum_lane(pitch);
        if (p.parts[t].pcm_active && unsigned(lane) < PCM_PADS) {
            auto& strike = gates_[t].strikes[lane];
            // Unslotted MIDI and hardware keys use disjoint source ranges.
            const int owner = int(source) * 256 + (key_slot < -1 ? -key_slot : key_slot + 1);
            if (velocity) {
                if ((!p.parts[t].pcm || !p.parts[t].pcm->pads[lane].audio) && !p.parts[t].drum_route.port[0]) return;
                if (strike.end) set(p, t, Sequence, pitch, 0, false);
                strike = {owner, 0};
            } else if (strike.owner == owner) {
                send_(context_, LAB_RELEASE, t, pitch, 0);
                strike = {};
            }
        }
        drum_hit(p, t, source, pitch, velocity, mirror_drums);
        return;
    }
    auto& gates = gates_[t];
    if (source == Midi) {
        if (!velocity) {
            if (!gates.midi_down[pitch]) return;
            gates.midi_down[pitch] = false;
            const int prev = std::exchange(gates.midi_sounding[pitch], 0) - 1;
            if (prev < 0) return;
            if (gates.pedal) {
                auto& hold = gates.held[Midi][prev];
                if (hold.count && !--hold.count) gates.sustained.set(prev);
                return;
            }
            gates.sustained.reset(prev);
            set(p, t, Midi, prev, 0, true);
            return;
        }
        if (gates.midi_down[pitch]) {
            const int prev = std::exchange(gates.midi_sounding[pitch], 0) - 1;
            if (prev >= 0) set(p, t, Midi, prev, 0, true);
        }
        gates.midi_down[pitch] = true;
        gates.midi_sounding[pitch] = sounding >= 0 ? uint8_t(sounding + 1) : 0;
        if (sounding < 0) return;
        gates.sustained.reset(sounding);
        set(p, t, Midi, sounding, velocity, true);
        return;
    }
    if (owned_key) {
        if (!velocity) {
            if (release_sounding < 0) return;
            auto& held = gates.held[Keyboard][release_sounding];
            if (held.count > 1) {
                const KeyboardGate* newest = nullptr;
                for (const auto& gate : keyboard_)
                    if (gate.track == t && gate.sounding == release_sounding && (!newest || gate.order > newest->order))
                        newest = &gate;
                if (newest) {
                    held.order = newest->order;
                    held.velocity = newest->velocity;
                }
            }
            set(p, t, Keyboard, release_sounding, 0, true);
            return;
        }
        if (sounding < 0) return;
        set(p, t, Keyboard, sounding, velocity, true);
        auto& gate = keyboard_[key_slot];
        gate.order = order_;
        gate.velocity = velocity;
        return;
    }
    if (!velocity) {
        const int prev = std::exchange(gates.key_sounding[pitch], 0) - 1;
        if (prev >= 0) set(p, t, Keyboard, prev, 0, true);
        return;
    }
    const int prev = std::exchange(gates.key_sounding[pitch], sounding >= 0 ? uint8_t(sounding + 1) : 0) - 1;
    if (prev >= 0) set(p, t, Keyboard, prev, 0, true);
    if (sounding >= 0) set(p, t, Keyboard, sounding, velocity, true);
}
void TrackTransport::pedal(const TrackProject& p, int t, bool down) {
    auto& gates = gates_[t];
    gates.pedal = down;
    if (down) return;
    for (int pitch = 0; pitch < 128; ++pitch) if (gates.sustained[pitch]) {
        gates.sustained.reset(pitch);
        if (p.parts[t].voice == VoiceMode::Poly) reconcile(p, t, pitch);
    }
    if (p.parts[t].voice == VoiceMode::Mono && p.parts[t].engine.type != TrackType::Drums) reconcile(p, t, 0);
}

void TrackTransport::release_keyboard_capture(const TrackProject& p, int slot, int pitch, int key_slot) {
    if (unsigned(key_slot) >= keyboard_.size()) return;
    const auto& gate = keyboard_[key_slot];
    if (gate.track == slot && gate.pitch == pitch) capture(p, slot, Keyboard, pitch, 0, key_slot);
}

void TrackTransport::enter(const TrackProject& p, int t, PatternId id, uint64_t origin, bool relaunch) {
    auto& cursor = cursors_[t];
    const auto* previous = cursor.pattern;
    const auto* next = p.parts[t].find(id);
    const bool adjacent = previous && next && previous != next && previous->continues_to == id &&
        next->continued_from == previous->id && origin == cursor.origin + previous->duration();
    if (p.parts[t].pcm_active && next) {
        auto& gates = gates_[t];
        gates.carried.reset();
        for (int lane = 0; lane < PCM_PADS; ++lane) {
            auto& strike = gates.strikes[lane];
            if (!strike.tie_out || strike.end != origin) continue;
            strike.tie_out = false;
            if (adjacent && next->tie_starts[drum_note(lane)]) {
                gates.carried.set(drum_note(lane));
                strike.end = 0;
            }
        }
    } else if (adjacent && p.parts[t].engine.type != TrackType::Drums) {
        auto& gates = gates_[t];
        gates.carried.reset();
        auto& held = gates.held[Sequence];
        if (gates.sequence_pedal) send_(context_, LAB_CC, t, 64, 0);
        gates.sequence_pedal = false;
        gates.sequence_up.reset();
        uint16_t kept = 0;
        for (uint16_t i = 0; i < gates.seq_hold_count; ++i) {
            auto hold = gates.seq_holds[i];
            if (hold.tie_out && next->tie_starts[hold.raw] && !gates.carried[hold.raw]) {
                gates.carried.set(hold.raw);
                gates.seq_holds[kept++] = hold;
            } else if (hold.sounding >= 0 && held[hold.sounding].count) {
                --held[hold.sounding].count;
            }
        }
        gates.seq_hold_count = kept;
        if (p.parts[t].voice == VoiceMode::Mono) reconcile(p, t, 0);
        else for (int pitch = 0; pitch < 128; ++pitch)
            if (gates.sounding[pitch]) reconcile(p, t, pitch);
    } else {
        clear(p, t, Sequence);
    }
    cursor.active = id;
    cursor.pattern = next;
    cursor.origin = origin;
    cursor.event = 0;
    cursor.step = id ? 0 : -1;
    cursor.has_automation.reset();
    cursor.automation_dirty = true;
    if (audio_launch_ && p.parts[t].engine.type == TrackType::Audio)
        audio_launch_(context_, t, id, relaunch || !previous || previous->id != id);
    if (take_armed_ && take_slot_ == t && take_pattern_ == id && origin >= take_not_before_) {
        take_armed_ = false;
        take_origin_ = origin;
    }
}

std::optional<uint64_t> TrackTransport::count_end() const {
    if (preroll() && (!take_preroll_ || taking())) return preroll_end_;
    if (playing_ && taking() && take_armed_ && take_count_in_) return take_not_before_;
    return {};
}

bool TrackTransport::count_click(uint64_t tick) const {
    const auto end = count_end();
    const auto start = preroll() ? section_origin_ : take_count_start_;
    return end && tick >= start && tick < *end;
}

int TrackTransport::count_beats() const {
    const auto end = count_end();
    if (!end) return 0;
    const auto start = preroll() ? section_origin_ : take_count_start_;
    return int(std::ceil(std::max(0.0, *end - std::max(now_, double(start))) / PHRASE_BEAT));
}

// A note and its release share one draw, including when refresh rebuilds held gates.
bool TrackTransport::triggers(const TrackEvent& event, int slot, uint64_t origin) const {
    if (event.probability == 100) return true;
    if (!event.probability) return false;
    // SplitMix64 finalizer, bounded and local to the transport.
    uint64_t x = origin + play_pass_ * 0x9e3779b97f4a7c15ULL;
    x ^= (uint64_t(slot) << 48) | (uint64_t(event.note_index) << 32);
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    x ^= x >> 31;
    return x % 100 < event.probability;
}

bool TrackTransport::start(const TrackProject& p, const LabProject& settings, int section,
                           unsigned dub_count, std::optional<unsigned> take_count) {
    if (playing_ || (p.song && (section < 0 || section >= int(p.sections.size())))) return false;
    ++play_pass_;
    section_origin_ = 0;
    section_ = p.song ? section : -1;
    section_repeat_ = 0;
    for (int i = 0; i < section_; ++i)
        section_origin_ += uint64_t(p.sections[i].steps) * p.sections[i].repeats * LAB_STEP;
    now_ = double(section_origin_);
    playing_ = true;
    if (take_slot_ >= 0) {
        const int swing = settings.tracks[take_slot_].swing;
        take_effective_swing_ = swing ? swing : settings.swing;
        take_swing_ = take_straight_time_ ? 50 : take_effective_swing_;
    }
    for (int t = 0; t < LAB_TRACKS; ++t) {
        cursors_[t].queued = 0;
        cursors_[t].launch_at.reset();
        cursors_[t].chain = -1;
        cursors_[t].swing_pair = UINT64_MAX;
    }
    take_preroll_ = taking();
    const auto count = take_preroll_ ? take_count.value_or(take_not_before_) : dub_count;
    if (take_preroll_) {
        take_count_in_ = count != 0;
        take_count_start_ = section_origin_;
        take_not_before_ = section_origin_ + count;
    }
    if (count) preroll_end_ = section_origin_ + count;
    else assign(p, true);
    return true;
}

bool TrackTransport::start_at(const TrackProject& p, const LabProject& settings, int slot, PatternId id, int step) {
    const auto* pattern = p.parts[slot].find(id);
    if (p.song || taking() || pending_take() || !pattern || step < 0 || step >= pattern->steps ||
        !start(p, settings, 0)) return false;
    const unsigned tick = unsigned(step) * LAB_STEP;
    for (int t = 0; t < LAB_TRACKS; ++t) if (t != slot) cursors_[t].origin = tick;
    enter(p, slot, id, 0);
    auto& c = cursors_[slot];
    c.chain = -1;
    c.step = step;
    for (; c.event < pattern->events.size() && pattern->events[c.event].tick < tick; ++c.event) {
        const auto& event = pattern->events[c.event];
        if (event.kind == TrackEvent::Point && !track_cc_parameter(event.item)) {
            c.automation[event.item] = event.value;
            c.has_automation.set(event.item);
        }
    }
    const auto& track = settings.tracks[slot];
    now_ = phrase_warp(tick, pattern->straight_time ? 50 : track.swing ? track.swing : settings.swing);
    return true;
}

void TrackTransport::assign(const TrackProject& p, bool first) {
    for (int t = 0; t < LAB_TRACKS; ++t) {
        const auto& part = p.parts[t];
        if (!part.owner) continue;
        auto& cursor = cursors_[t];
        SectionMode mode = part.use_chain ? SectionMode::Chain : SectionMode::Pattern;
        auto id = part.launch;
        if (section_ >= 0) {
            mode = SectionMode::Stop;
            for (auto a : p.sections[section_].assignments) if (a.track == part.owner) {
                mode = a.mode;
                id = mode == SectionMode::Pattern ? a.pattern : part.launch;
                break;
            }
        }
        // Continue is silent when starting directly at that section.
        if (mode == SectionMode::Continue && !first) continue;
        cursor.chain = mode == SectionMode::Chain && !part.chain.empty() ? 0 : -1;
        cursor.repeat = 0;
        cursor.queued = 0;
        cursor.launch_at.reset();
        if (cursor.chain >= 0) id = part.chain.front().pattern;
        if (mode == SectionMode::Stop || mode == SectionMode::Continue) id = 0;
        if (first && take_armed_ && t == take_slot_) { id = take_pattern_; cursor.chain = -1; }
        if (!first && take_slot_ == t && !take_armed_) {
            take_slot_ = -1;
            take_ready_ = false;
        }
        enter(p, t, id, section_origin_);
    }
}

bool TrackTransport::queue(const TrackProject& p, int t, PatternId id,
                           std::optional<LaunchQuantize> quantize) {
    if (t < 0 || t >= LAB_TRACKS || !playing_ || !cursors_[t].pattern ||
        (id && !p.parts[t].find(id)) || (quantize && take_slot_ == t)) return false;
    auto& cursor = cursors_[t];
    cursor.queued = id;
    cursor.launch_at.reset();
    if (!id || !quantize) return true;
    if (*quantize == LaunchQuantize::Imm) {
        cursor.queued = 0;
        cursor.chain = -1;
        enter(p, t, id, uint64_t(now_));
        send_(context_, LAB_PARAMETERS, t, 0, 0);
    } else {
        const unsigned unit = *quantize == LaunchQuantize::Beat ? PHRASE_BEAT : LAB_BAR;
        cursor.launch_at = (uint64_t(now_) / unit + 1) * unit;
        cursor.launch_quantize = *quantize;
    }
    return true;
}

TrackTransport::LaunchState TrackTransport::launch_state(int slot) const {
    const auto& c = cursors_[slot];
    return {c.active, c.queued, c.launch_at, c.chain, c.repeat, c.launch_quantize};
}

void TrackTransport::restore_launch(const TrackProject& p, int slot, LaunchState launch) {
    const auto& part = p.parts[slot];
    if (!playing_ || (launch.active && !part.find(launch.active))) return;
    auto& c = cursors_[slot];
    if (c.active != launch.active) enter(p, slot, launch.active, uint64_t(now_));
    c.queued = part.find(launch.queued) ? launch.queued : 0;
    c.launch_at.reset();
    if (c.queued && launch.launch_at) {
        const unsigned unit = launch.quantize == LaunchQuantize::Beat ? PHRASE_BEAT : LAB_BAR;
        c.launch_at = *launch.launch_at > now_ ? *launch.launch_at : (uint64_t(now_) / unit + 1) * unit;
        c.launch_quantize = launch.quantize;
    }
    const bool chained = unsigned(launch.chain) < part.chain.size() &&
        part.chain[launch.chain].pattern == c.active;
    c.chain = chained ? launch.chain : -1;
    c.repeat = chained ? std::min(launch.repeat, part.chain[c.chain].repeats - 1) : 0;
}

void TrackTransport::track_until(TrackProject& p, const LabProject& settings, int t, double ticks, bool inclusive) {
    auto& c = cursors_[t];
    const auto& track = settings.tracks[t];
    const auto pair = uint64_t(ticks / (2 * LAB_STEP));
    if (c.swing_pair != pair) {
        c.swing_pair = pair;
        c.swing = track.swing ? track.swing : settings.swing;
    }
    const bool audible = lab_sequence_audible(&settings, t);
    const bool drums = p.parts[t].engine.type == TrackType::Drums;
    auto& gates = gates_[t];
    while (c.pattern) {
        const auto& pattern = *c.pattern;
        if (take_ready_ && t == finished_slot_ && pattern.id == take_pattern_) return;
        const int swing = pattern.straight_time ? 50 : c.swing;
        if (t == take_slot_) {
            take_effective_swing_ = c.swing;
            take_swing_ = swing;
        }
        const auto due = [&](uint64_t tick) {
            const double warped = phrase_warp(double(tick), swing);
            return inclusive ? warped <= ticks : warped < ticks;
        };
        const uint64_t cycle_end = c.origin + pattern.duration();
        const bool queued_boundary = c.queued && c.launch_at && *c.launch_at <= cycle_end;
        auto next = queued_boundary ? *c.launch_at : cycle_end;
        const bool take_boundary = take_armed_ && take_count_in_ && take_slot_ == t && take_not_before_ <= next;
        if (take_boundary) next = take_not_before_;
        // Absolute deadlines survive pattern changes. Only an accepted
        // attack replaces the previous deadline for this lane.
        const auto end_gates = [&](uint64_t until) {
            if (track.engine != ENGINE_PCM) return;
            for (int lane = 0; lane < PCM_PADS; ++lane) {
                auto& strike = gates.strikes[lane];
                // enter() resolves a split MIDI gate against the actual next pattern.
                if (strike.tie_out && strike.end == cycle_end) continue;
                if (strike.end && strike.end <= until && due(strike.end)) {
                    send_(context_, LAB_RELEASE, t, drum_note(lane), 0);
                    drum_hit(p, t, Sequence, drum_note(lane), 0, true);
                    strike = {};
                }
            }
        };
        while (!recording_points(t) && c.event < pattern.events.size()) {
            const auto& e = pattern.events[c.event];
            if ((queued_boundary || take_boundary) && c.origin + e.tick >= next) break;
            if (!due(c.origin + e.tick)) break;
            ++c.event;
            end_gates(c.origin + e.tick);
            if (e.kind == TrackEvent::Point && track_cc_parameter(e.item)) {
                const int cc = e.item - track_cc_base;
                if (!audible) continue;
                if (cc == 64 && !drums) {
                    gates.sequence_pedal = e.value >= 64;
                    if (!gates.sequence_pedal) {
                        for (int pitch = 0; pitch < 128; ++pitch) if (gates.sequence_up[pitch]) {
                            gates.sequence_up.reset(pitch);
                            reconcile(p, t, pitch);
                        }
                    }
                }
                send_(context_, LAB_CC, t, cc, int(e.value));
            } else if (e.kind == TrackEvent::Point) {
                c.automation[e.item] = e.value;
                c.has_automation.set(e.item);
                c.automation_dirty = true;
                if (automation_) automation_(context_, t, e.item, e.value);
                send_(context_, LAB_PARAMETERS, t, int(e.tick / LAB_STEP), 0);
            } else if (!drums) {
                if (e.kind == TrackEvent::Attack) {
                    if (!audible) continue;
                    if ((e.ties & TieIn) && gates.carried[e.item]) {
                        gates.carried.reset(e.item);
                        for (uint16_t i = 0; i < gates.seq_hold_count; ++i) {
                            auto& hold = gates.seq_holds[i];
                            if (hold.raw == e.item) { hold.tie_out = e.ties & TieOut; hold.note_index = e.note_index; break; }
                        }
                        continue;
                    }
                    if (e.tick == 0 && consume_suppress_zero(t, pattern.id, e.item, c.origin)) continue;
                    const int sounding = triggers(e, t, c.origin) ? transposed_pitch(e.item, p.parts[t].transpose) : -1;
                    if (gates.seq_hold_count < gates.seq_holds.size())
                        gates.seq_holds[gates.seq_hold_count++] = {uint8_t(e.item), int8_t(sounding), bool(e.ties & TieOut), e.note_index};
                    if (sounding >= 0) {
                        gates.sequence_up.reset(sounding);
                        set(p, t, Sequence, sounding, int(e.value), true);
                    }
                } else {
                    int sounding = -1;
                    bool found = false;
                    for (uint16_t i = 0; i < gates.seq_hold_count; ++i) {
                        if (gates.seq_holds[i].raw == e.item && gates.seq_holds[i].note_index == e.note_index) {
                            sounding = gates.seq_holds[i].sounding;
                            for (uint16_t j = i + 1; j < gates.seq_hold_count; ++j)
                                gates.seq_holds[j - 1] = gates.seq_holds[j];
                            --gates.seq_hold_count;
                            found = true;
                            break;
                        }
                    }
                    if (!found || sounding < 0) continue;
                    if (gates.sequence_pedal) {
                        auto& hold = gates.held[Sequence][sounding];
                        if (hold.count && !--hold.count) gates.sequence_up.set(sounding);
                    } else {
                        gates.sequence_up.reset(sounding);
                        set(p, t, Sequence, sounding, 0, true);
                    }
                }
            } else if (e.kind == TrackEvent::Release || audible) {
                if (e.kind == TrackEvent::Attack && e.tick == 0 && consume_suppress_zero(t, pattern.id, e.item, c.origin))
                    continue;
                if (track.engine == ENGINE_PCM) {
                    const int lane = drum_lane(e.item);
                    if (e.kind != TrackEvent::Attack || unsigned(lane) >= PCM_PADS) continue;
                    auto& strike = gates.strikes[lane];
                    if ((e.ties & TieIn) && gates.carried[e.item]) {
                        gates.carried.reset(e.item);
                        strike.end = c.origin + e.duration;
                        strike.tie_out = e.ties & TieOut;
                        continue;
                    }
                    if ((track.lane_mutes & (1u << lane)) || !triggers(e, t, c.origin)) continue;
                    if ((!p.parts[t].pcm || !p.parts[t].pcm->pads[lane].audio) && !p.parts[t].drum_route.port[0]) continue;
                    strike = {int(Sequence) * 256, c.origin + e.tick + e.duration, bool(e.ties & TieOut)};
                    drum_hit(p, t, Sequence, e.item, int(e.value), true);
                } else if (triggers(e, t, c.origin)) drum_hit(p, t, Sequence, e.item, int(e.value), true);
            }
        }
        end_gates(next);
        if (!due(next)) {
            c.step = std::clamp(int((phrase_unwarp(ticks, swing) - c.origin) / LAB_STEP), 0, pattern.steps - 1);
            break;
        }
        if (take_slot_ == t && !take_armed_) finish_take();
        auto id = pattern.id;
        bool relaunch = false;
        if (take_boundary || queued_boundary || (c.queued && !c.launch_at)) {
            id = take_boundary ? take_pattern_ : c.queued;
            c.queued = 0;
            c.launch_at.reset();
            c.chain = -1;
            relaunch = true;
        } else if (c.chain >= 0) {
            const auto& chain = p.parts[t].chain;
            if (++c.repeat >= chain[c.chain].repeats) {
                const int prev_chain = c.chain;
                c.chain = (c.chain + 1) % chain.size();
                c.repeat = 0;
                if (c.chain != prev_chain) relaunch = true;
            }
            id = chain[c.chain].pattern;
        }
        if (take_armed_ && take_slot_ == t && next >= take_not_before_) { id = take_pattern_; c.chain = -1; relaunch = true; }
        if (take_ready_ && staged_take_ && id == take_pattern_) publish_take(*p.parts[t].find(id));
        enter(p, t, id, next, relaunch || id != pattern.id);
        send_(context_, LAB_PARAMETERS, t, 0, 0);
    }
}

void TrackTransport::until(TrackProject& p, const LabProject& settings, double ticks, bool inclusive) {
    for (int t = 0; t < LAB_TRACKS; ++t)
        if (cursors_[t].pattern) track_until(p, settings, t, ticks, inclusive);
}
bool TrackTransport::advance(TrackProject& p, const LabProject& settings, double ticks) {
    if (!playing_) return false;
    now_ = ticks;
    if (preroll_end_) {
        const bool cancelled = take_preroll_ && !taking();
        if (!cancelled && ticks < *preroll_end_) return false;
        section_origin_ = cancelled ? uint64_t(ticks) : *preroll_end_;
        preroll_end_.reset();
        assign(p, true);
    }
    while (section_ >= 0) {
        const auto& s = p.sections[section_];
        const uint64_t next = section_origin_ + unsigned(s.steps) * LAB_STEP;
        if (next > ticks) break;
        until(p, settings, double(next), false);
        section_origin_ = next;
        if (++section_repeat_ >= s.repeats) {
            section_repeat_ = 0;
            if (++section_ >= int(p.sections.size())) {
                if (!p.loop) { stop(p); return true; }
                section_ = 0;
            }
        }
        assign(p, false);
    }
    until(p, settings, ticks, true);
    return false;
}

void TrackTransport::stop(const TrackProject& p, bool cancel_take) {
    for (int t = 0; t < LAB_TRACKS; ++t) {
        if (p.parts[t].owner) enter(p, t, 0, 0);
        cursors_[t].queued = 0;
        cursors_[t].launch_at.reset();
    }
    if (cancel_take) {
        take_slot_ = -1;
        take_armed_ = false;
        wrapped_hold_count_ = wrapped_update_count_ = 0;
    }
    suppress_zero_count_ = 0;
    playing_ = false;
    preroll_end_.reset();
    section_ = -1;
}

void TrackTransport::rebind(const TrackProject& previous, const TrackProject& project, const LabProject& settings,
                            const std::bitset<LAB_TRACKS>& refresh_gates) {
    for (int slot = 0; slot < LAB_TRACKS; ++slot) {
        auto& cursor = cursors_[slot];
        const auto& part = project.parts[slot];
        if (cursor.queued && !part.find(cursor.queued)) {
            cursor.queued = 0;
            cursor.launch_at.reset();
        }
        if (!cursor.active) continue;
        const auto& old_part = previous.parts[slot];
        const auto* old = old_part.find(cursor.active);
        cursor.pattern = part.find(cursor.active);
        if (!cursor.pattern) {
            cursor.chain = -1;
            enter(project, slot, section_ < 0 ? part.launch : 0, uint64_t(now_));
            continue;
        }
        if (cursor.chain >= 0 && (cursor.chain >= int(part.chain.size()) ||
            part.chain[cursor.chain].pattern != cursor.active)) cursor.chain = -1;
        const bool timing_changed = !old || old->steps != cursor.pattern->steps ||
            old->straight_time != cursor.pattern->straight_time ||
            old->continued_from != cursor.pattern->continued_from || old->continues_to != cursor.pattern->continues_to;
        const bool notes_changed = refresh_gates[slot] || timing_changed || old->notes != cursor.pattern->notes;
        if (notes_changed || old->points != cursor.pattern->points) refresh(project, settings, slot, notes_changed);
        if (audio_launch_ && part.engine.type == TrackType::Audio && (!old || old->audio != cursor.pattern->audio)) {
            audio_launch_(context_, slot, cursor.active, true);
        }
    }
}

void TrackTransport::cancel_take() {
    take_slot_ = -1;
    take_armed_ = take_ready_ = staged_take_ = false;
    wrapped_hold_count_ = wrapped_update_count_ = 0;
}

bool TrackTransport::arm(const TrackProject& p, int slot, PatternId id, unsigned count_in_ticks) {
    if (take_slot_ >= 0 || pending_take()) {
        cancel_take();
        return true;
    }
    if (slot < 0 || slot >= LAB_TRACKS) return false;
    const auto* pattern = p.parts[slot].find(id);
    if (!pattern) return false;
    take_.clear();
    take_.reserve(track_notes_max);
    take_down_.clear();
    take_down_.reserve(track_notes_max);
    take_can_cross_.clear();
    take_can_cross_.reserve(track_notes_max);
    take_points_.clear();
    take_points_.reserve(track_points_max);
    take_held_ = {};
    pre_take_midi_.fill(0);
    wrapped_hold_count_ = wrapped_update_count_ = 0;
    for (auto& gate : keyboard_) gate.take_note = -1;
    take_quantized_ = pattern->quantized;
    take_straight_time_ = pattern->straight_time;
    take_input_quantize_ = effective_input_quantize(p, slot);
    take_slot_ = slot;
    take_armed_ = true;
    take_full_ = false;
    take_changed_ = true;
    take_pattern_ = id;
    take_length_ = pattern->duration();
    take_count_in_ = count_in_ticks != 0;
    // A count-in starts at the next beat if the transport is already running.
    take_count_start_ = playing_ ? (uint64_t(now_) / PHRASE_BEAT + 1) * PHRASE_BEAT : 0;
    take_not_before_ = (take_count_in_ ? take_count_start_ : playing_ ? uint64_t(now_) : 0) + count_in_ticks;
    return true;
}

namespace {
TrackTransport::CaptureSnap snap_input_tick(double now, uint64_t origin, uint32_t length,
                                            int effective_swing, bool straight_time, InputQuantize iq) {
    const uint32_t grid = input_quantize_grid(iq);
    if (!grid || !length) return {0, false};
    const int target_swing = effective_swing;
    const int output_swing = straight_time ? 50 : effective_swing;
    const double straight_now = std::clamp(phrase_unwarp(now, target_swing) - double(origin), 0.0, double(length));
    const uint32_t last_grid_idx = (length - 1) / grid;
    const uint32_t k0 = std::min(last_grid_idx, uint32_t(straight_now / double(grid)));
    const double t0 = phrase_warp(double(origin) + double(k0) * grid, target_swing);
    const bool next_wraps = uint64_t(k0 + 1) * grid >= length;
    const double t1 = next_wraps
        ? phrase_warp(double(origin) + double(length), output_swing)
        : phrase_warp(double(origin) + double(k0 + 1) * grid, target_swing);
    const double d0 = std::abs(now - t0);
    const double d1 = std::abs(t1 - now);
    const bool pick_next = d1 <= d0 && (!next_wraps || (double(length) - straight_now <= double(grid) * 0.5 + 1e-6));
    if (pick_next && next_wraps) return {0u, true};
    const uint32_t chosen_k = pick_next ? (k0 + 1) : k0;
    if (!straight_time) return {chosen_k * grid, false};
    const double chosen_audible = pick_next ? t1 : t0;
    const uint32_t stored = uint32_t(std::clamp<long long>(
        std::llround(chosen_audible - double(origin)), 0LL, static_cast<long long>(length - 1)));
    return {stored, false};
}
}

uint32_t TrackTransport::take_tick(bool endpoint) const {
    const auto elapsed = std::clamp(phrase_unwarp(now_, take_swing_) - take_origin_, 0.0, double(take_length_));
    const auto limit = take_length_ - (endpoint ? 0 : take_quantized_ ? LAB_STEP : 1);
    const auto tick = take_quantized_ ? std::llround(elapsed / LAB_STEP) * LAB_STEP : std::llround(elapsed);
    return std::min(uint32_t(tick), limit);
}

TrackTransport::CaptureSnap TrackTransport::take_snap(bool endpoint) const {
    if (take_input_quantize_ == InputQuantize::Off) return {take_tick(endpoint), false};
    return snap_input_tick(now_, take_origin_, take_length_, take_effective_swing_, take_straight_time_, take_input_quantize_);
}

uint32_t TrackTransport::capture_tick(int slot) const {
    const auto& c = cursors_[slot];
    const int swing = c.pattern->straight_time ? 50 : c.swing;
    const double local = std::clamp(phrase_unwarp(now_, swing) - c.origin, 0.0, double(c.pattern->duration() - 1));
    if (!c.pattern->quantized) return uint32_t(std::llround(local));
    return std::min(uint32_t(std::llround(local / LAB_STEP)) * LAB_STEP, c.pattern->duration() - LAB_STEP);
}

TrackTransport::CaptureSnap TrackTransport::capture_snap(const TrackProject& p, int slot) const {
    const auto iq = effective_input_quantize(p, slot);
    if (iq == InputQuantize::Off) return {capture_tick(slot), false};
    const auto& c = cursors_[slot];
    if (!c.pattern) return {0, false};
    return snap_input_tick(now_, c.origin, c.pattern->duration(), c.swing, c.pattern->straight_time, iq);
}

void TrackTransport::suppress_zero_attack(int slot, PatternId pattern, int pitch, uint64_t next_origin) {
    if (pitch < 0 || pitch > 127) return;
    for (unsigned i = 0; i < suppress_zero_count_; ++i) {
        const auto& e = suppress_zero_[i];
        if (e.slot == slot && e.pattern == pattern && e.pitch == pitch && e.origin == next_origin) return;
    }
    if (suppress_zero_count_ == suppress_zero_.size()) {
        for (unsigned i = 1; i < suppress_zero_count_; ++i) suppress_zero_[i - 1] = suppress_zero_[i];
        --suppress_zero_count_;
    }
    suppress_zero_[suppress_zero_count_++] = {slot, pattern, uint8_t(pitch), next_origin};
}

bool TrackTransport::consume_suppress_zero(int slot, PatternId pattern, int pitch, uint64_t origin) {
    for (unsigned i = 0; i < suppress_zero_count_; ++i) {
        const auto& e = suppress_zero_[i];
        if (e.slot == slot && e.pattern == pattern && e.pitch == pitch && e.origin == origin) {
            for (unsigned j = i + 1; j < suppress_zero_count_; ++j) suppress_zero_[j - 1] = suppress_zero_[j];
            --suppress_zero_count_;
            return true;
        }
    }
    return false;
}

bool TrackTransport::record_point(int slot, int parameter, float value, std::optional<uint32_t> tick) {
    if (!recording_points(slot)) return false;
    if (take_points_.size() == track_points_max) take_full_ = true;
    else take_points_.push_back({tick.value_or(take_tick(false)), uint16_t(parameter), value});
    take_changed_ = true;
    return true;
}

void TrackTransport::record_cc(int slot, int cc, int value) {
    if (cc >= 0 && cc < track_cc_end - track_cc_base) record_point(slot, track_cc_base + cc, float(value));
}

void TrackTransport::capture(const TrackProject& p, int slot, Source source, int pitch, int velocity, int key_slot, bool pre_count) {
    if (source == Sequence) return;
    if (take_slot_ != slot) {
        if (!velocity && wrapped_hold_count_ > 0) {
            for (unsigned i = 0; i < wrapped_hold_count_; ++i) {
                const auto h = wrapped_holds_[i];
                if (h.slot == slot && h.source == source && h.pitch == pitch && h.key_slot == key_slot) {
                    const auto held = std::llround(phrase_unwarp(now_, h.swing) - h.down_tick);
                    const uint32_t dur = uint32_t(std::clamp<int64_t>(held, p.parts[slot].pcm_active ? 1 : int64_t(input_quantize_min_gate), int64_t(h.length)));
                    if (take_ready_ && take_pattern_ == h.pattern && h.note_index < take_.size()) {
                        take_[h.note_index].duration = dur;
                        take_changed_ = true;
                    } else if (wrapped_update_count_ < wrapped_updates_.size()) {
                        wrapped_updates_[wrapped_update_count_++] = {slot, h.pattern, h.note_index, dur};
                    }
                    for (unsigned j = i + 1; j < wrapped_hold_count_; ++j) wrapped_holds_[j - 1] = wrapped_holds_[j];
                    --wrapped_hold_count_;
                    break;
                }
            }
        }
        return;
    }
    if (source == Midi) {
        auto& prior = pre_take_midi_[pitch];
        if (!velocity && prior) { --prior; return; }
        if (velocity && (take_armed_ || pre_count) && prior < UINT16_MAX) ++prior;
    }
    if (take_armed_ || pre_count || !playing_) return;
    auto& open = take_held_[source - 1][pitch];
    if (!velocity) {
        auto* gate = key_slot >= 0 ? &keyboard_[key_slot] : nullptr;
        const int index = gate ? std::exchange(gate->take_note, -1) : open.first;
        if (index < 0) return;
        auto& note = take_[index];
        if (key_slot < 0) {
            open.first = take_next_[index];
            if (open.first < 0) open.last = -1;
        }
        if (p.parts[slot].pcm_active) {
            const auto held = std::llround(phrase_unwarp(now_, take_swing_) - take_down_[index]);
            note.duration = uint32_t(std::clamp<int64_t>(held, 1, take_length_));
        } else if (take_input_quantize_ != InputQuantize::Off) {
            const auto held = std::llround(phrase_unwarp(now_, take_swing_) - take_down_[index]);
            note.duration = uint32_t(std::clamp<int64_t>(
                held, int64_t(input_quantize_min_gate), int64_t(take_length_ - note.start)));
        } else if (gate && gate->play_key) {
            const auto held = std::llround(phrase_unwarp(now_, take_swing_) - gate->take_down);
            note.duration = uint32_t(std::clamp<int64_t>(held, 1, take_length_ - note.start));
        } else {
            const uint32_t minimum = take_quantized_ ? LAB_STEP : 1;
            note.duration = uint32_t(std::max(int64_t(minimum), int64_t(take_tick(true)) - note.start));
        }
        take_changed_ = true;
        return;
    }
    if (take_.size() == track_notes_max) { take_full_ = true; return; }
    const bool drums = p.parts[slot].engine.type == TrackType::Drums && !p.parts[slot].pcm_active;
    const double down_unwarped = phrase_unwarp(now_, take_swing_);
    const auto snap = take_snap(false);
    if (!drums && key_slot >= 0) {
        auto& gate = keyboard_[key_slot];
        gate.take_note = int(take_.size());
        if (gate.play_key || p.parts[slot].pcm_active) gate.take_down = down_unwarped;
    }
    else if (!drums) {
        const int next = int(take_.size());
        take_next_[next] = -1;
        if (open.last >= 0) take_next_[open.last] = next;
        else open.first = next;
        open.last = next;
    }
    if (snap.wrapped) suppress_zero_attack(slot, take_pattern_, pitch, take_origin_ + take_length_);
    take_.push_back({snap.tick, drums ? 1u : 0u, uint8_t(pitch), uint8_t(velocity)});
    take_down_.push_back(down_unwarped);
    take_can_cross_.push_back(snap.wrapped || p.parts[slot].pcm_active);
    take_changed_ = true;
}
void TrackTransport::finish_take() {
    if (!take_full_ && (!take_.empty() || !take_points_.empty())) {
        wrapped_hold_count_ = 0;
        for (int ks = 0; ks < int(keyboard_.size()); ++ks) {
            auto& gate = keyboard_[ks];
            if (gate.track == take_slot_ && gate.take_note >= 0) {
                const int idx = std::exchange(gate.take_note, -1);
                if (idx < int(take_.size()) && take_can_cross_[idx] && !take_[idx].duration &&
                    wrapped_hold_count_ < wrapped_holds_.size()) {
                    wrapped_holds_[wrapped_hold_count_++] = {take_slot_, take_pattern_, Keyboard, gate.pitch, ks,
                        size_t(idx), take_swing_, take_length_, take_down_[idx]};
                }
            }
        }
        for (int src = 0; src < 2; ++src) {
            for (int pitch = 0; pitch < 128; ++pitch) {
                for (int idx = take_held_[src][pitch].first; idx >= 0; idx = take_next_[idx]) {
                    if (idx < int(take_.size()) && take_can_cross_[idx] && !take_[idx].duration &&
                        wrapped_hold_count_ < wrapped_holds_.size()) {
                        wrapped_holds_[wrapped_hold_count_++] = {take_slot_, take_pattern_, Source(src + 1), pitch, -1,
                            size_t(idx), take_swing_, take_length_, take_down_[idx]};
                    }
                }
            }
        }
        finished_slot_ = take_slot_;
        take_ready_ = true;
        if (take_changed_) staged_take_ = false;
    } else {
        staged_take_ = false;
    }
    take_slot_ = -1;
}

void TrackTransport::refresh(const TrackProject& p, const LabProject& settings, int slot, bool notes) {
    auto& c = cursors_[slot];
    if (!playing_ || !c.pattern) return;
    const int swing = c.pattern->straight_time ? 50 : c.swing;
    c.has_automation.reset();
    c.automation_dirty = true;
    c.event = 0;
    const auto type = p.parts[slot].engine.type;
    auto& gates = gates_[slot];
    const bool rebuild = notes && type != TrackType::Drums;
    if (notes && type == TrackType::Drums && p.parts[slot].drum_route.port[0]) clear(p, slot, Sequence);
    const bool previous_pedal = gates.sequence_pedal;
    if (rebuild) {
        gates.carried.reset();
        gates.seq_hold_count = 0;
        gates.sequence_up.reset();
        gates.sequence_pedal = false;
        for (auto& hold : gates.held[Sequence]) hold.count = 0;
    }
    std::array<int, track_cc_end - track_cc_base> cc;
    if (notes) cc.fill(-1);
    const bool audible = lab_sequence_audible(&settings, slot);
    while (c.event < c.pattern->events.size() &&
           phrase_warp(c.origin + c.pattern->events[c.event].tick, swing) <= now_) {
        const auto& event = c.pattern->events[c.event++];
        if (event.kind == TrackEvent::Point) {
            if (!track_cc_parameter(event.item)) {
                c.automation[event.item] = event.value;
                c.has_automation.set(event.item);
            } else if (notes && audible) {
                const int index = event.item - track_cc_base;
                cc[index] = int(event.value);
                if (rebuild && index == 64) {
                    gates.sequence_pedal = event.value >= 64;
                    if (!gates.sequence_pedal) gates.sequence_up.reset();
                }
            }
        } else if (rebuild && audible) {
            if (event.kind == TrackEvent::Attack) {
                const int sounding = triggers(event, slot, c.origin) ? transposed_pitch(event.item, p.parts[slot].transpose) : -1;
                if (gates.seq_hold_count < gates.seq_holds.size())
                    gates.seq_holds[gates.seq_hold_count++] = {uint8_t(event.item), int8_t(sounding), bool(event.ties & TieOut), event.note_index};
                if (sounding >= 0) {
                    auto& hold = gates.held[Sequence][sounding];
                    ++hold.count;
                    hold.order = ++order_;
                    hold.velocity = int(event.value);
                    gates.sequence_up.reset(sounding);
                }
            } else {
                int sounding = -1;
                bool found = false;
                for (uint16_t i = 0; i < gates.seq_hold_count; ++i) {
                    if (gates.seq_holds[i].raw == event.item && gates.seq_holds[i].note_index == event.note_index) {
                        sounding = gates.seq_holds[i].sounding;
                        for (uint16_t j = i + 1; j < gates.seq_hold_count; ++j)
                            gates.seq_holds[j - 1] = gates.seq_holds[j];
                        --gates.seq_hold_count;
                        found = true;
                        break;
                    }
                }
                if (found && sounding >= 0) {
                    auto& hold = gates.held[Sequence][sounding];
                    if (hold.count && !--hold.count && gates.sequence_pedal)
                        gates.sequence_up.set(sounding);
                }
            }
        }
    }
    if (notes) {
        if (previous_pedal && cc[64] < 0) cc[64] = 0;
        for (unsigned index = 0; index < cc.size(); ++index)
            if (cc[index] >= 0) send_(context_, LAB_CC, slot, index, cc[index]);
    }
    if (rebuild) {
        if (p.parts[slot].voice == VoiceMode::Mono) reconcile(p, slot, 0);
        else for (int pitch = 0; pitch < 128; ++pitch) reconcile(p, slot, pitch);
    }
}
StartPatternInfo TrackTransport::resolve_start_pattern(const TrackProject& p, int slot, int start_section) const {
    auto info = model::resolve_start_pattern(p, slot, start_section);
    if (slot < 0 || slot >= LAB_TRACKS || !p.parts[slot].owner) return info;
    if (take_armed_ && take_slot_ == slot && p.parts[slot].find(take_pattern_)) {
        info.start_pattern = take_pattern_;
        info.source = StartPatternInfo::Source::Take;
        info.chained = false;
        info.song_stopped = false;
    }
    if (playing_) {
        const auto& c = cursors_[slot];
        info.active_pattern = c.active;
        info.queued_pattern = c.queued;
        if (c.chain >= 0 && c.chain < int(p.parts[slot].chain.size())) info.chained = true;
    }
    return info;
}

void TrackTransport::publish_take(TrackPattern& pattern) {
    pattern.notes.swap(replacement_.notes);
    pattern.events.swap(replacement_.events);
    pattern.points.swap(replacement_.points);
    pattern.tie_starts = replacement_.tie_starts;
    take_ready_ = staged_take_ = false;
    published_take_ = true;
}

bool TrackTransport::commit_take(TrackProject& p) {
    bool applied_wrap = false;
    if (wrapped_update_count_ > 0) {
        for (unsigned i = 0; i < wrapped_update_count_; ++i) {
            const auto& u = wrapped_updates_[i];
            if (u.slot < 0 || u.slot >= LAB_TRACKS) continue;
            if (auto* pattern = p.parts[u.slot].find(u.pattern)) {
                if (u.note_index < pattern->notes.size()) {
                    auto& note = pattern->notes[u.note_index];
                    note.duration = p.parts[u.slot].pcm_active ? u.duration : std::min(u.duration, pattern->duration() - note.start);
                    pattern->prepare();
                    applied_wrap = true;
                }
            }
        }
        wrapped_update_count_ = 0;
        if (applied_wrap) published_take_ = true;
    }
    const bool capturing = take_slot_ >= 0 && !take_armed_;
    if (!take_ready_ && (!capturing || !take_changed_)) return applied_wrap;
    for (auto& part : p.parts) if (auto* pattern = part.find(take_pattern_)) {
        if (!staged_take_ || take_changed_) {
            take_changed_ = false;
            if (take_full_ || take_length_ != pattern->duration()) {
                take_ready_ = staged_take_ = false;
                return false;
            }
            replacement_.steps = pattern->steps;
            replacement_.continued_from = pattern->continued_from;
            replacement_.continues_to = pattern->continues_to;
            replacement_.notes = take_.empty() ? pattern->notes : take_;
            for (size_t i = 0; i < replacement_.notes.size(); ++i) {
                auto& note = replacement_.notes[i];
                if (!note.duration) {
                    if (!take_.empty() && i < take_can_cross_.size() && take_can_cross_[i]) {
                        const auto held = std::llround(double(take_origin_ + take_length_) - take_down_[i]);
                        note.duration = uint32_t(std::clamp<int64_t>(
                            held, part.pcm_active ? 1 : int64_t(input_quantize_min_gate), int64_t(take_length_)));
                    } else {
                        note.duration = take_length_ - note.start;
                    }
                }
            }
            std::bitset<track_parameters_max> written;
            for (auto point : take_points_) written.set(point.parameter);
            auto& points = replacement_.points;
            points = pattern->points;
            points.erase(std::remove_if(points.begin(), points.end(),
                [&](auto point) { return written[point.parameter]; }), points.end());
            points.insert(points.end(), take_points_.begin(), take_points_.end());
            if (points.size() > track_points_max || points.size() + replacement_.notes.size() >
                p.content_room() + pattern->notes.size() + pattern->points.size()) {
                staged_take_ = take_ready_ = false;
                return false;
            }
            replacement_.prepare();
            staged_take_ = true;
        }
        if (!take_ready_) return false;
        publish_take(*pattern);
        return true;
    }
    take_ready_ = staged_take_ = false;
    return false;
}
}
