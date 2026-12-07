// SPDX-License-Identifier: MIT
#include "track_transport.h"
#include <algorithm>

namespace model {
void TrackTransport::reconcile(const TrackProject& p, int t, int pitch) {
    auto& gates = gates_[t];
    if (p.parts[t].voice == VoiceMode::Mono) {
        int next = -1, velocity = 0;
        uint64_t newest = 0;
        for (const auto& source : gates.held) for (int key = 0; key < 128; ++key) {
            const auto& held = source[key];
            if (held.count && held.order > newest) {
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
    int velocity = 0;
    for (auto& source : gates.held)
        if (source[pitch].count) velocity = source[pitch].velocity;
    if (gates.sounding[pitch] == (velocity != 0)) return;
    gates.sounding[pitch] = velocity != 0;
    send_(context_, velocity ? LAB_ATTACK : LAB_RELEASE, t, pitch, velocity);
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
    if (source == Midi) { gates.pedal = false; gates.sustained.reset(); gates.midi_down.reset(); }
    auto& held = gates.held[source];
    if (p.parts[t].voice == VoiceMode::Mono) {
        for (auto& key : held) key.count = 0;
        reconcile(p, t, 0);
    } else {
        for (int pitch = 0; pitch < 128; ++pitch) if (held[pitch].count) {
            held[pitch].count = 0;
            reconcile(p, t, pitch);
        }
    }
}

void TrackTransport::silence(const TrackProject& p, int t) { clear(p, t, Sequence); }
void TrackTransport::release(const TrackProject& p, Source source) {
    for (int t = 0; t < LAB_TRACKS; ++t) if (p.parts[t].owner) clear(p, t, source);
}
void TrackTransport::panic(const TrackProject& p) {
    release(p, Sequence);
    release(p, Keyboard);
    release(p, Midi);
    for (int t = 0; t < LAB_TRACKS; ++t) gates_[t] = {};
}

void TrackTransport::live(const TrackProject& p, int t, Source source, int pitch, int velocity, bool monitor) {
    if (t < 0 || t >= LAB_TRACKS || !p.parts[t].owner) return;
    if (pitch < 0 || pitch > 127 || velocity < 0 || velocity > 127) {
        if (take_slot_ == t && !take_armed_ && source != Sequence) take_full_ = true;
        return;
    }
    if (source == Midi && take_slot_ == t && !take_armed_ && p.parts[t].engine.type != TrackType::Drums) {
        if (!velocity && gates_[t].pedal && take_held_[Midi - 1][pitch] >= 0) take_pedaled_.set(pitch);
        else {
            take_pedaled_.reset(pitch);
            capture(p, t, source, pitch, velocity);
        }
    } else capture(p, t, source, pitch, velocity);
    if (!monitor) return;
    if (p.parts[t].engine.type == TrackType::Drums) {
        if (velocity) send_(context_, LAB_ATTACK, t, pitch, velocity);
        return;
    }
    auto& gates = gates_[t];
    if (source == Midi) {
        if (!velocity && !gates.midi_down[pitch]) return;
        gates.midi_down[pitch] = velocity > 0;
        if (!velocity && gates.pedal) { gates.sustained[pitch] = true; return; }
        gates.sustained[pitch] = false;
    }
    set(p, t, source, pitch, velocity, false);
}
void TrackTransport::pedal(const TrackProject& p, int t, bool down) {
    auto& gates = gates_[t];
    gates.pedal = down;
    if (down) return;
    if (take_slot_ == t && !take_armed_) {
        for (int pitch = 0; pitch < 128; ++pitch)
            if (take_pedaled_[pitch]) capture(p, t, Midi, pitch, 0);
        take_pedaled_.reset();
    }
    for (int pitch = 0; pitch < 128; ++pitch) if (gates.sustained[pitch]) {
        gates.sustained[pitch] = false;
        if (!gates.midi_down[pitch]) gates.held[Midi][pitch].count = 0;
        if (p.parts[t].voice == VoiceMode::Poly) reconcile(p, t, pitch);
    }
    if (p.parts[t].voice == VoiceMode::Mono) reconcile(p, t, 0);
}

void TrackTransport::enter(const TrackProject& p, int t, PatternId id, uint64_t origin) {
    auto& cursor = cursors_[t];
    clear(p, t, Sequence);
    cursor.active = id;
    cursor.pattern = p.parts[t].find(id);
    cursor.origin = origin;
    cursor.event = 0;
    cursor.step = id ? 0 : -1;
    cursor.has_automation.reset();
    cursor.automation_dirty = true;
    if (take_armed_ && take_slot_ == t && take_pattern_ == id) {
        take_armed_ = false;
        take_origin_ = origin;
    }
}

bool TrackTransport::start(const TrackProject& p, const LabProject& settings, int section) {
    if (playing_ || (p.song && (section < 0 || section >= int(p.sections.size())))) return false;
    section_origin_ = 0;
    section_ = p.song ? section : -1;
    section_repeat_ = 0;
    for (int i = 0; i < section_; ++i)
        section_origin_ += uint64_t(p.sections[i].steps) * p.sections[i].repeats * LAB_STEP;
    now_ = double(section_origin_);
    playing_ = true;
    if (take_slot_ >= 0) {
        const int swing = settings.tracks[take_slot_].swing;
        take_swing_ = swing ? swing : settings.swing;
    }
    for (int t = 0; t < LAB_TRACKS; ++t) {
        cursors_[t].queued = 0;
        cursors_[t].chain = -1;
    }
    assign(p, true);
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
        if (event.kind == TrackEvent::Point) {
            c.automation[event.item] = event.value;
            c.has_automation.set(event.item);
        }
    }
    const auto& track = settings.tracks[slot];
    now_ = phrase_warp(tick, track.swing ? track.swing : settings.swing);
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

bool TrackTransport::queue(const TrackProject& p, int t, PatternId id) {
    if (!playing_ || !cursors_[t].pattern || (id && !p.parts[t].find(id))) return false;
    cursors_[t].queued = id;
    return true;
}

void TrackTransport::track_until(TrackProject& p, const LabProject& settings, int t, double ticks, bool inclusive) {
    auto& c = cursors_[t];
    const auto& track = settings.tracks[t];
    const int swing = track.swing ? track.swing : settings.swing;
    if (t == take_slot_) take_swing_ = swing;
    const bool audible = lab_sequence_audible(&settings, t);
    const bool drums = p.parts[t].engine.type == TrackType::Drums;
    const auto due = [&](uint64_t tick) {
        const double warped = phrase_warp(double(tick), swing);
        return inclusive ? warped <= ticks : warped < ticks;
    };
    while (c.pattern) {
        const auto& pattern = *c.pattern;
        while (c.event < pattern.events.size()) {
            const auto& e = pattern.events[c.event];
            if (!due(c.origin + e.tick)) break;
            ++c.event;
            if (e.kind == TrackEvent::Point) {
                c.automation[e.item] = e.value;
                c.has_automation.set(e.item);
                c.automation_dirty = true;
                send_(context_, LAB_PARAMETERS, t, int(e.tick / LAB_STEP), 0);
            } else if (!drums) {
                if (e.kind == TrackEvent::Release || audible)
                    set(p, t, Sequence, e.item, int(e.value), true);
            } else if (e.kind == TrackEvent::Attack && audible) send_(context_, LAB_ATTACK, t, e.item, int(e.value));
        }
        const uint64_t next = c.origin + pattern.duration();
        if (!due(next)) {
            c.step = std::clamp(int((phrase_unwarp(ticks, swing) - c.origin) / LAB_STEP), 0, pattern.steps - 1);
            break;
        }
        if (take_slot_ == t && !take_armed_) finish_take();
        auto id = pattern.id;
        if (c.queued) {
            id = c.queued;
            c.queued = 0;
            c.chain = -1;
        } else if (c.chain >= 0) {
            const auto& chain = p.parts[t].chain;
            if (++c.repeat >= chain[c.chain].repeats) {
                c.chain = (c.chain + 1) % chain.size();
                c.repeat = 0;
            }
            id = chain[c.chain].pattern;
        }
        if (take_armed_ && take_slot_ == t) { id = take_pattern_; c.chain = -1; }
        if (staged_take_ && id == take_pattern_) publish_take(*p.parts[t].find(id));
        enter(p, t, id, next);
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
    }
    if (cancel_take) { take_slot_ = -1; take_armed_ = false; }
    playing_ = false;
    section_ = -1;
}

void TrackTransport::cancel_take() {
    take_slot_ = -1;
    take_armed_ = take_ready_ = staged_take_ = false;
}

bool TrackTransport::arm(const TrackProject& p, int slot, PatternId id) {
    if (take_slot_ >= 0 || pending_take()) {
        cancel_take();
        return true;
    }
    if (slot < 0 || slot >= LAB_TRACKS) return false;
    const auto* pattern = p.parts[slot].find(id);
    if (!pattern) return false;
    take_.clear();
    take_pedaled_.reset();
    take_.reserve(track_notes_max);
    for (auto& notes : take_held_) notes.fill(-1);
    take_slot_ = slot;
    take_armed_ = true;
    take_full_ = false;
    take_pattern_ = id;
    take_length_ = pattern->duration();
    return true;
}
void TrackTransport::capture(const TrackProject& p, int slot, Source source, int pitch, int velocity) {
    if (take_slot_ != slot || take_armed_ || !playing_ || source == Sequence) return;
    const auto elapsed = uint32_t(std::clamp(phrase_unwarp(now_, take_swing_) - take_origin_, 0.0, double(take_length_ - 1)));
    auto& open = take_held_[source - 1][pitch];
    if (open >= 0) {
        auto& n = take_[open];
        n.duration = std::max(1u, elapsed - n.start);
        open = -1;
    }
    if (!velocity) return;
    if (take_.size() == track_notes_max) { take_full_ = true; return; }
    const bool drums = p.parts[slot].engine.type == TrackType::Drums;
    if (!drums) open = int(take_.size());
    take_.push_back({elapsed, drums ? 1u : 0u, uint8_t(pitch), uint8_t(velocity)});
}
void TrackTransport::finish_take() {
    if (!take_full_ && !take_.empty()) {
        for (auto& n : take_) if (!n.duration) n.duration = take_length_ - n.start;
        take_ready_ = true;
    }
    take_slot_ = -1;
}
void TrackTransport::publish_take(TrackPattern& pattern) {
    pattern.notes.swap(replacement_.notes);
    pattern.events.swap(replacement_.events);
    staged_take_ = false;
    published_take_ = true;
}

bool TrackTransport::commit_take(TrackProject& p) {
    if (!pending_take()) return false;
    for (auto& part : p.parts) if (auto* pattern = part.find(take_pattern_)) {
        if (take_ready_) {
            take_ready_ = false;
            if (take_length_ != pattern->duration() ||
                take_.size() > p.content_room() + pattern->notes.size()) return false;
            replacement_ = *pattern;
            replacement_.notes.assign(take_.begin(), take_.end());
            replacement_.prepare();
            staged_take_ = true;
        }
        if (playing_) return false;
        publish_take(*pattern);
        return true;
    }
    take_ready_ = staged_take_ = false;
    return false;
}
}
