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
    const instrument::Descriptor& descriptor(int track) const {
        return *instrument_descriptor(seq.project.tracks[track].engine);
    }
    bool playing() const { return seq.playing; }
    void install(const LabProject&);
    void panic();
    bool render(int16_t*, size_t);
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
    void parameters(int track, int step);
    instrument::Instrument& active_drum();
    std::array<std::unique_ptr<instrument::Instrument>, DRUM_KITS> drums_;
    std::array<std::array<int, DRUM_CONTROLS>, DRUM_KITS> applied_{};
    struct ParameterState {
        int step = -2, engine = 0, pattern = -1, level = -1;
        unsigned revision = 0;
    };
    std::array<ParameterState, LAB_TRACKS> parameters_{};
    int tempo_ = 0;
    uint64_t tail_end_ = 0;
    uint32_t drum_mutes_ = 0;
    float synth_[PHRASE_BLOCK]{}, drum_[PHRASE_BLOCK]{};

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
