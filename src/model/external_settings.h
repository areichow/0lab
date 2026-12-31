// SPDX-License-Identifier: MIT
#pragma once
#include <array>
#include <cstdint>
#include <string>

namespace model {

struct DrumRoute {
    int receive = 0; // 0 inherits the kit channel
    int send = 0;
    int receive_note = 0;
    int send_note = 0;
};

enum class StepEntryMode : uint8_t {
    Step = 0, // Advance cursor by 1 step (1/16th)
    Gate = 1, // Advance cursor to the end of the entered note's gate length
};

struct SeqSettings {
    int gate_normal_div = 8;        // Denominator of 1 step (1, 2, 4, 8, 16, 32, 64) -> default 1/8
    int gate_fine_div = 32;         // Denominator of 1 step -> default 1/32
    int micro_normal_ticks = 1200;  // Ticks per normal step (24000 ticks = 1 step, 240 = 1%) -> default 1200 (5%)
    int micro_fine_ticks = 240;     // Ticks per fine step -> default 240 (1%)
    StepEntryMode step_entry_mode = StepEntryMode::Step;

    bool operator==(const SeqSettings& o) const {
        return gate_normal_div == o.gate_normal_div &&
               gate_fine_div == o.gate_fine_div &&
               micro_normal_ticks == o.micro_normal_ticks &&
               micro_fine_ticks == o.micro_fine_ticks &&
               step_entry_mode == o.step_entry_mode;
    }
    bool operator!=(const SeqSettings& o) const { return !(*this == o); }
};

struct ExternalSettings {
    bool midi_in = false;
    bool midi_out = false;
    bool usb_audio = false;
    bool encoder = false;
    bool midi_learn_all_channels = false;
    std::string source;
    std::string destination;
    std::string audio_sink;
    std::string encoder_bus = "/dev/i2c-1";
    SeqSettings seq;
    std::array<int, 3> receive{1, 2, 10};
    std::array<int, 3> send{1, 2, 10};
    std::array<DrumRoute, 8> drums{};
    ExternalSettings() {
        constexpr int notes[] = {36, 38, 42, 46, 47, 50, 37, 39};
        for (int i = 0; i < 8; ++i) drums[i].receive_note = drums[i].send_note = notes[i];
    }
};

}
