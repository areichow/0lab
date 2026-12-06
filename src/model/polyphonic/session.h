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
    bool install(const LabProject&);
    int add_track(EngineId, const char*, int source = -1);
    void keys_for_track(uint32_t id, int note, int velocity);
    void panic();
    bool render(int16_t*, size_t, unsigned channels = 1);
    void midi(const uint8_t*, size_t);
    void disconnect_midi();
    void enable_midi();
    int parameter_value(int track, int index) const;
    bool automated(int track, int index) const;
    bool set_parameter(int track, int index, int value);
    void reset_parameters(int track, int index);
    const LabControlBank& control_bank(int track) const;
    void change_bank(int track, int delta);
    void encoder_frame(const uint8_t (&counters)[LAB_ENCODERS * 4],
                       std::array<int32_t, LAB_ENCODERS>& previous, bool seeded);
    void select_encoder_track(int track) { encoder_track_ = seq.project.tracks[track].id; }
    void learn_cc(int track, int parameter);
    void clear_cc(int track, int parameter);
    void set_write(bool enabled);
    void resume_automation();
    bool writing() const { return write_automation_; }
    bool overridden(int track, int index) const;
    const char* parameter_status() const { return parameter_status_; }
    void change_channel(int track, int channel);
    void keys(int track, int note, int velocity);
    void release_keyboard();
    bool recent_attack(int track) const { return frame_ < activity_until_[track]; }
    unsigned overflows() const { return overflows_; }
    LabSequencer seq{};

private:
    static void midi_cc(void*, int channel, int cc, int value);
    LabControlBank& editable_bank(int track);
    void clear_live();
    static void output(void*, LabSound, int, int, int);
    struct Event {
        enum Kind { Byte, Key, MidiLost, KeyboardLost } kind;
        uint32_t track;
        int pitch, value;
    };
    void queue(Event);
    void consume();
    void parameters(int track, int step);
    bool prepare_kit(int instance, EngineId);
    instrument::Instrument& active_drum(int track);
    std::array<std::unique_ptr<instrument::Instrument>, LAB_KIT_BANKS> drums_;
    std::array<std::array<int, DRUM_CONTROLS>, LAB_KIT_BANKS> applied_{};
    struct ParameterState {
        int step = -2, engine = 0, pattern = -1, level = -1;
        unsigned revision = 0;
    };
    std::array<ParameterState, LAB_TRACKS> parameters_{};
    std::array<std::array<int, AMY_PARAMS>, LAB_TRACKS> synth_applied_{};
    std::array<std::array<int, DRUM_CONTROLS>, LAB_TRACKS> live_{};
    bool write_automation_ = false;
    uint64_t live_cycle_ = 0;
    int live_pattern_ = -1, learn_parameter_ = -1;
    uint32_t encoder_track_ = 1, learn_track_ = 0;
    const char* parameter_status_ = "";
    std::array<int, LAB_KIT_BANKS> tempo_{};
    std::array<uint64_t, LAB_TRACKS> activity_until_{};
    uint64_t tail_end_ = 0;
    std::array<uint32_t, LAB_KIT_BANKS> drum_mutes_{};
    float synth_left_[PHRASE_BLOCK]{}, synth_right_[PHRASE_BLOCK]{}, drum_[PHRASE_BLOCK]{};

    std::unique_ptr<instrument::Instrument> engine_;
    MidiBytesParser parser_{};
    std::array<Event, 512> events_{};
    unsigned read_ = 0, write_ = 0, overflows_ = 0;
    bool recover_ = false;
    uint64_t frame_ = 0;
    int16_t block_[2 * PHRASE_BLOCK]{};
    size_t position_ = PHRASE_BLOCK;
};
}
