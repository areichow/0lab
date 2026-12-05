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
            session.parameters_[track].level = -1;
            break;
        case LAB_LEVEL:
            engine.level(track, item);
            session.parameters_[track].level = item;
            break;
        case LAB_PARAMETERS: session.parameters(track, item); break;
        case LAB_DRUM_RESET:
            engine.release(track);
            session.parameters_[track].step = -2;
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
        lab_automation_values(&pattern.levels[t], nullptr, 1, step, values);
        const int level = values[0] < 0 ? track.level : values[0];
        if (state.level != level) engine_->level(t, level);
        state.level = level;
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
        if (values[i] == applied[i]) continue;
        drum.set(i, values[i]);
        applied[i] = values[i];
    }
}

void PolyphonicSession::install(const LabProject& project) {
    if (!lab_project_valid(&project)) return;
    panic();
    lab_install(&seq, &project);
}

void PolyphonicSession::panic() {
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
    seq.project.tracks[track].channel = channel;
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

bool PolyphonicSession::render(int16_t* output, size_t frames) {
    constexpr uint64_t tail_frames = ((44100 + PHRASE_BLOCK - 1) / PHRASE_BLOCK) * PHRASE_BLOCK;
    bool capture_end = false;
    while (frames) {
        if (position_ == PHRASE_BLOCK) {
            lab_advance(&seq, frame_);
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
            engine_->render(synth_, PHRASE_BLOCK);
            active_drum().render(drum_, PHRASE_BLOCK);
            const auto& track = seq.project.tracks[LAB_DRUM];
            const float drum_gain = track.mute ? 0.0f : .24f * track.level / 100;
            for (unsigned i = 0; i < PHRASE_BLOCK; ++i) {
                const float sample = .68f * synth_[i] + drum_gain * drum_[i];
                block_[i] = static_cast<int16_t>(std::lround(std::clamp(sample, -1.0f, 32767.0f/32768) * 32768));
            }
            position_ = 0;
            frame_ += PHRASE_BLOCK;
        }
        const auto count = std::min(frames, PHRASE_BLOCK - position_);
        std::copy_n(block_ + position_, count, output);
        position_ += count;
        if (tail_end_ && frame_ == tail_end_ && position_ == PHRASE_BLOCK) capture_end = true;
        output += count;
        frames -= count;
    }
    return capture_end;
}
}
