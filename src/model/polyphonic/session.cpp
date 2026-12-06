// SPDX-License-Identifier: MIT
#include "session.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace model {

PolyphonicSession::PolyphonicSession(std::unique_ptr<instrument::Instrument> instrument)
    : engine_(std::move(instrument)) {}

bool PolyphonicSession::prepare() {
    if (!engine_->prepare(44100)) return false;
    for (int k = 0; k < DRUM_KITS; ++k) {
        drums_[k] = instrument::make_drum(static_cast<EngineId>(ENGINE_6W6 + k));
        if (!drums_[k]->prepare(44100)) return false;
        applied_[k].fill(-1);
    }
    lab_init(&seq, output, this);
    seq.drum_control = output;
    seq.midi_cc = midi_cc;
    clear_live();
    return true;
}

instrument::Instrument& PolyphonicSession::active_drum() {
    return *drums_[seq.project.tracks[LAB_DRUM].engine - ENGINE_6W6];
}

void PolyphonicSession::output(void* context, LabSound event, int track, int item, int velocity) {
    auto& session = *static_cast<PolyphonicSession*>(context);
    auto& engine = track == LAB_DRUM ? session.active_drum() : *session.engine_;
    switch (event) {
        case LAB_ATTACK: engine.note_on(track, item, velocity); break;
        case LAB_RELEASE: engine.note_off(track, item); break;
        case LAB_PATCH:
            engine.patch(track, item);
            session.parameters_[track].step = -2;
            session.parameters_[track].level = -1;
            session.synth_applied_[track].fill(-2);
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
            session.tempo_ = 0;
            session.drum_mutes_ = 0;
            break;
    }
}

void PolyphonicSession::parameters(int t, int step) {
    const auto& track = seq.project.tracks[t];
    const auto& pattern = seq.project.patterns[seq.sound];
    auto& state = parameters_[t];
    if (state.step == step && state.engine == track.engine && state.pattern == seq.sound &&
        state.revision == seq.revision) return;
    state.step = step;
    state.engine = track.engine;
    state.pattern = seq.sound;
    state.revision = seq.revision;
    int values[DRUM_CONTROLS];
    if (t < LAB_SYNTHS) {
        lab_automation_values(&pattern.levels[t], seq.project.synth_base[t], AMY_PARAMS, step, values);
        if (live_pattern_ == seq.sound && live_cycle_ == seq.cycle && seq.playing)
            for (int i = 0; i < AMY_PARAMS; ++i)
                if (live_[t][i] >= 0) values[i] = live_[t][i];
        const int level = values[0] < 0 ? track.level : values[0];
        if (state.level != level) engine_->level(t, level);
        state.level = level;
        for (int i = 1; i < AMY_PARAMS; ++i) {
            if (!amy_parameter_available(track.patch, i) || values[i] == synth_applied_[t][i]) continue;
            engine_->parameter(t, i, values[i]);
            synth_applied_[t][i] = values[i];
        }
        return;
    }
    auto& drum = active_drum();
    if (tempo_ != seq.project.bpm) {
        tempo_ = seq.project.bpm;
        drum.tempo(tempo_);
    }
    if (drum_mutes_ != track.lane_mutes) {
        drum_mutes_ = track.lane_mutes;
        drum.mute_lanes(drum_mutes_);
    }
    const int index = track.engine - ENGINE_6W6;
    const auto count = drum.descriptor().parameter_count;
    auto& applied = applied_[index];
    lab_automation_values(&pattern.kits[index], seq.project.base[index], count, step, values);
    for (unsigned i = 0; i < count; ++i) {
        if (overridden(t, i)) values[i] = live_[t][i];
        if (values[i] == applied[i]) continue;
        drum.set(i, values[i]);
        applied[i] = values[i];
    }
}

bool PolyphonicSession::automated(int t, int index) const {
    if (!seq.playing || overridden(t, index)) return false;
    const auto& pattern = seq.project.patterns[seq.sound];
    const auto& lane = t == LAB_DRUM ? pattern.kits[seq.project.tracks[t].engine - ENGINE_6W6] : pattern.levels[t];
    const int step = lab_playing_step(&seq, t);
    for (int i = 0; i < lane.count; ++i)
        if (lane.events[i].parameter == index && lane.events[i].step <= step) return true;
    return false;
}

int PolyphonicSession::parameter_value(int t, int index) const {
    int value = lab_parameter_base(&seq.project, t, index);
    if (overridden(t, index)) return live_[t][index];
    if (!seq.playing) return value;
    const auto& pattern = seq.project.patterns[seq.sound];
    const auto& lane = t == LAB_DRUM ? pattern.kits[seq.project.tracks[t].engine - ENGINE_6W6] : pattern.levels[t];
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
    if (!lab_parameter_available(&p, t, index)) return false;
    const auto& control = descriptor(t).parameters[index];
    value = lab_clamp(value, control.minimum, control.maximum);
    if (write_automation_) {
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
    if (parameter_value(t, index) == value) return true;
    if (seq.playing && control.automatable) {
        live_pattern_ = seq.sound;
        live_cycle_ = seq.cycle;
        live_[t][index] = value;
        parameters_[t].step = -2;
    }
    if (t < LAB_SYNTHS && index == AMY_PARAM_LEVEL) {
        if (p.tracks[t].level != value) lab_level(&seq, t, value);
        return true;
    }
    auto& base = t == LAB_DRUM ? p.base[p.tracks[t].engine - ENGINE_6W6][index] : p.synth_base[t][index];
    if (base != value + 1) {
        base = value + 1;
        ++seq.revision;
    }
    return true;
}

void PolyphonicSession::reset_parameters(int t, int index) {
    auto& p = seq.project;
    live_[t].fill(-1);
    parameters_[t].step = -2;
    if (t == LAB_DRUM) p.base[p.tracks[t].engine - ENGINE_6W6][index] = 0;
    else {
        if (std::none_of(std::begin(p.synth_base[t]), std::end(p.synth_base[t]), [](auto value) { return value; })) return;
        std::fill_n(p.synth_base[t], AMY_PARAMS, 0);
    }
    ++seq.revision;
}

bool PolyphonicSession::overridden(int track, int index) const {
    return seq.playing && live_cycle_ == seq.cycle && live_pattern_ == seq.sound && live_[track][index] >= 0;
}

void PolyphonicSession::clear_live() {
    for (auto& row : live_) row.fill(-1);
    for (auto& state : parameters_) state.step = -2;
    live_pattern_ = -1;
}

void PolyphonicSession::resume_automation() {
    clear_live();
    parameter_status_ = "Stored automation resumed";
}

void PolyphonicSession::set_write(bool enabled) {
    write_automation_ = enabled;
    clear_live();
    parameter_status_ = enabled ? "Automation write armed" : "Automation write off";
}

const LabControlBank& PolyphonicSession::control_bank(int t) const {
    const auto& p = seq.project;
    return t == LAB_DRUM ? p.drum_controls[p.tracks[t].engine - ENGINE_6W6] : p.synth_controls[t];
}

LabControlBank& PolyphonicSession::editable_bank(int t) {
    const auto& p = seq.project;
    return t == LAB_DRUM ? seq.project.drum_controls[p.tracks[t].engine - ENGINE_6W6] :
        seq.project.synth_controls[t];
}

void PolyphonicSession::change_bank(int t, int delta) {
    auto& current = editable_bank(t).bank;
    const int count = lab_control_bank_count(&seq.project, t);
    const int next = (current + delta + count) % count;
    if (current != next) { current = next; ++seq.revision; }
}

void PolyphonicSession::encoder_frame(const uint8_t (&counters)[LAB_ENCODERS * 4],
                                      std::array<int32_t, LAB_ENCODERS>& previous, bool seeded) {
    const int t = encoder_track_;
    for (int i = 0; i < LAB_ENCODERS; ++i) {
        const auto* bytes = counters + 4 * i;
        const uint32_t raw = uint32_t(bytes[0]) | uint32_t(bytes[1]) << 8 |
                             uint32_t(bytes[2]) << 16 | uint32_t(bytes[3]) << 24;
        const int32_t delta = static_cast<int32_t>(raw - uint32_t(previous[i]));
        previous[i] = static_cast<int32_t>(raw);
        if (!seeded || !delta) continue;
        const int parameter = lab_encoder_parameter(&seq.project, t, i);
        if (parameter >= 0)
            set_parameter(t, parameter, parameter_value(t, parameter) + std::clamp(delta, -32, 32));
    }
}

void PolyphonicSession::learn_cc(int t, int parameter) {
    learn_track_ = learn_track_ == t && learn_parameter_ == parameter ? -1 : t;
    learn_parameter_ = parameter;
    parameter_status_ = learn_track_ < 0 ? "MIDI learn cancelled" : "Move a CC on the track channel";
}

void PolyphonicSession::clear_cc(int t, int parameter) {
    auto& binding = editable_bank(t).cc[parameter];
    if (binding) { binding = 0; ++seq.revision; }
    learn_track_ = -1;
    parameter_status_ = "MIDI assignment cleared";
}

void PolyphonicSession::midi_cc(void* context, int channel, int cc, int value) {
    auto& s = *static_cast<PolyphonicSession*>(context);
    auto& p = s.seq.project;
    if (s.learn_track_ >= 0) {
        const int t = s.learn_track_, index = s.learn_parameter_;
        if (channel != p.tracks[t].channel) { s.parameter_status_ = "Use the selected track channel"; return; }
        if (!lab_cc_allowed(cc)) { s.parameter_status_ = "CC reserved for MIDI notes"; return; }
        if (!lab_parameter_available(&p, t, index)) { s.learn_track_ = -1; return; }
        auto& binding = s.editable_bank(t).cc[index];
        const auto before = binding;
        binding = cc + 1;
        if (!lab_cc_valid(&p)) {
            binding = before;
            s.parameter_status_ = "CC already assigned on this channel";
            return;
        }
        if (binding != before) ++s.seq.revision;
        s.learn_track_ = -1;
        s.parameter_status_ = "MIDI CC assigned";
        return;
    }
    if (!lab_cc_allowed(cc)) return;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        if (channel != p.tracks[t].channel) continue;
        const auto& bank = s.control_bank(t);
        const auto& d = s.descriptor(t);
        for (unsigned index = 0; index < d.parameter_count; ++index) {
            if (bank.cc[index] != cc + 1 || !lab_parameter_available(&p, t, index)) continue;
            const auto& control = d.parameters[index];
            s.set_parameter(t, index, control.minimum +
                (value * (control.maximum - control.minimum) + 63) / 127);
            return;
        }
    }
}

void PolyphonicSession::install(const LabProject& project) {
    if (!lab_project_valid(&project)) return;
    panic();
    lab_install(&seq, &project);
    encoder_track_ = 0;
}

void PolyphonicSession::panic() {
    clear_live();
    write_automation_ = false;
    learn_track_ = -1;
    parameter_status_ = "";
    seq.armed = seq.recording = -1;
    lab_stop(&seq);
    lab_midi_disconnect(&seq, &parser_);
    for (int t = 0; t < LAB_SYNTHS; ++t) {
        lab_release_source(&seq, t, LAB_KEYBOARD);
        engine_->release(t);
    }
    read_ = write_;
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
    events_[write_++ % events_.size()] = event;
}

void PolyphonicSession::midi(const uint8_t* bytes, size_t count) {
    if (!seq.project.midi) return;
    for (size_t i = 0; i < count; ++i) queue({Event::Byte, 0, 0, bytes[i]});
}

void PolyphonicSession::disconnect_midi() { queue({Event::MidiLost, 0, 0, 0}); }

void PolyphonicSession::enable_midi() {
    if (seq.project.midi) lab_midi_disconnect(&seq, &parser_);
    seq.project.midi ^= 1;
    ++seq.revision;
}

void PolyphonicSession::change_channel(int track, int channel) {
    lab_release_source(&seq, track, LAB_MIDI);
    auto& current = seq.project.tracks[track].channel;
    const auto old = current;
    current = channel;
    if (!lab_cc_valid(&seq.project)) {
        current = old;
        parameter_status_ = "Channel conflicts with a CC assignment";
        return;
    }
    ++seq.revision;
}

void PolyphonicSession::keys(int track, int note, int velocity) {
    queue({Event::Key, track, note, velocity});
}

void PolyphonicSession::release_keyboard() { queue({Event::KeyboardLost, 0, 0, 0}); }

void PolyphonicSession::consume() {
    if (recover_) {
        seq.armed = seq.recording = -1;
        lab_midi_disconnect(&seq, &parser_);
        for (int t = 0; t < LAB_TRACKS; ++t) lab_release_source(&seq, t, LAB_KEYBOARD);
        recover_ = false;
    }
    for (int i = 0; i < 48 && read_ != write_; ++i) {
        auto event = events_[read_++ % events_.size()];
        switch (event.kind) {
            case Event::Byte: lab_midi_byte(&seq, &parser_, event.value); break;
            case Event::Key: lab_live(&seq, event.track, LAB_KEYBOARD, event.pitch, event.value); break;
            case Event::MidiLost: lab_midi_disconnect(&seq, &parser_); break;
            case Event::KeyboardLost:
                for (int t = 0; t < LAB_TRACKS; ++t) lab_release_source(&seq, t, LAB_KEYBOARD);
                break;
        }
    }
}

bool PolyphonicSession::render(int16_t* output, size_t frames, unsigned channels) {
    constexpr uint64_t tail_frames = ((44100 + PHRASE_BLOCK - 1) / PHRASE_BLOCK) * PHRASE_BLOCK;
    bool capture_end = false;
    while (frames) {
        if (position_ == PHRASE_BLOCK) {
            lab_advance(&seq, frame_);
            if (live_pattern_ >= 0 && (!seq.playing || live_pattern_ != seq.sound || live_cycle_ != seq.cycle))
                clear_live();
            consume();
            lab_dispatch(&seq);
            if (!seq.song_finished) tail_end_ = 0;
            else if (!tail_end_) tail_end_ = frame_ + tail_frames;
            if (tail_end_ && frame_ >= tail_end_) {
                seq.song_finished = false;
                tail_end_ = 0;
            }
            if (!seq.playing && !tail_end_)
                for (int t = 0; t < LAB_TRACKS; ++t) parameters(t, -1);
            engine_->render_stereo(synth_left_, synth_right_, PHRASE_BLOCK);
            active_drum().render(drum_, PHRASE_BLOCK);
            const auto& track = seq.project.tracks[LAB_DRUM];
            const float drum_gain = track.mute ? 0.0f : .24f * track.level / 100;
            for (unsigned i = 0; i < PHRASE_BLOCK; ++i) {
                const auto pcm = [](float sample) {
                    return static_cast<int16_t>(std::lround(std::clamp(sample, -1.0f, 32767.0f/32768) * 32768));
                };
                const float drums = drum_gain * drum_[i];
                block_[2*i] = pcm(.68f * synth_left_[i] + drums);
                block_[2*i+1] = pcm(.68f * synth_right_[i] + drums);
            }
            position_ = 0;
            frame_ += PHRASE_BLOCK;
        }
        const auto count = std::min(frames, PHRASE_BLOCK - position_);
        if (channels == 2) {
            std::copy_n(block_ + 2 * position_, 2 * count, output);
        } else {
            for (size_t i = 0; i < count; ++i) {
                const auto offset = 2 * (position_ + i);
                output[i] = (int(block_[offset]) + block_[offset + 1]) / 2;
            }
        }
        position_ += count;
        if (tail_end_ && frame_ == tail_end_ && position_ == PHRASE_BLOCK) capture_end = true;
        output += count * channels;
        frames -= count;
    }
    return capture_end;
}
}
