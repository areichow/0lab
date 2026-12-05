// SPDX-License-Identifier: MIT
#pragma once
#include "editor.h"
#include "midi_route.h"
#include "../../instrument/instrument.h"
#include <array>
#include <cstddef>

namespace model {

class PolyphonicSession {
public:
    explicit PolyphonicSession(std::unique_ptr<instrument::Instrument>);
    bool prepare();
    const instrument::Descriptor& descriptor() const { return engine_->descriptor(); }
    bool playing() const { return seq.playing; }
    void install(const LabProject&);
    void panic();
    void render(int16_t*, size_t);
    void midi(const uint8_t*, size_t);
    void disconnect_midi();
    void enable_midi();
    void change_channel(int track, int channel);
    void keys(int track, int note, int velocity);
    void release_keyboard();
    unsigned overflows() const { return overflows_; }
    LabSequencer seq{};

private:
    static void output(void*, LabSound, int, int, int);
    struct Event {
        enum Kind { Byte, Key, MidiLost, KeyboardLost } kind;
        int track, pitch, value;
    };
    void queue(Event);
    void consume();

    std::unique_ptr<instrument::Instrument> engine_;
    MidiBytesParser parser_{};
    std::array<Event, 512> events_{};
    unsigned read_ = 0, write_ = 0, overflows_ = 0;
    bool recover_ = false;
    uint64_t frame_ = 0;
    int16_t block_[PHRASE_BLOCK]{};
    size_t position_ = PHRASE_BLOCK;
};
}
