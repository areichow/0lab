// SPDX-License-Identifier: MIT
#pragma once
#include <array>
#include <string>

namespace model {

struct DrumRoute {
    int receive = 0; // 0 inherits the kit channel
    int send = 0;
    int receive_note = 0;
    int send_note = 0;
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
    std::array<int, 3> receive{1, 2, 10};
    std::array<int, 3> send{1, 2, 10};
    std::array<DrumRoute, 8> drums{};
    ExternalSettings() {
        constexpr int notes[] = {36, 38, 42, 46, 47, 50, 37, 39};
        for (int i = 0; i < 8; ++i) drums[i].receive_note = drums[i].send_note = notes[i];
    }
};

}
