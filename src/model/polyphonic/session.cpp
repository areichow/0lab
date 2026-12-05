// SPDX-License-Identifier: MIT
#include "session.h"
#include <algorithm>
#include <utility>

namespace model {

PolyphonicSession::PolyphonicSession(std::unique_ptr<instrument::Instrument> instrument)
    : engine_(std::move(instrument)) {}

bool PolyphonicSession::prepare() {
    if (!engine_->prepare(44100)) return false;
    lab_init(&seq, output, engine_.get());
    return true;
}

void PolyphonicSession::output(void* context, LabSound event, int track, int item, int velocity) {
    auto& engine = *static_cast<instrument::Instrument*>(context);
    switch (event) {
        case LAB_ATTACK: engine.note_on(track, item, velocity); break;
        case LAB_RELEASE: engine.note_off(track, item); break;
        case LAB_PATCH: engine.patch(track, item); break;
        case LAB_LEVEL: engine.set(track, instrument::ParameterId::Level, item); break;
    }
}

void PolyphonicSession::install(const LabProject& project) {
    panic();
    lab_install(&seq, &project);
}

void PolyphonicSession::panic() {
    seq.armed = seq.recording = -1;
    lab_stop(&seq);
    lab_midi_disconnect(&seq, &parser_);
    for (int t = 0; t < LAB_TRACKS; ++t) {
        lab_release_source(&seq, t, LAB_KEYBOARD);
        engine_->release(t);
    }
    read_ = write_;
    recover_ = false;
    position_ = PHRASE_BLOCK;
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

void PolyphonicSession::render(int16_t* output, size_t frames) {
    while (frames) {
        if (position_ == PHRASE_BLOCK) {
            lab_advance(&seq, frame_);
            consume();
            lab_dispatch(&seq);
            engine_->render(block_);
            position_ = 0;
            frame_ += PHRASE_BLOCK;
        }
        const auto count = std::min(frames, PHRASE_BLOCK - position_);
        std::copy_n(block_ + position_, count, output);
        position_ += count;
        output += count;
        frames -= count;
    }
}
}
