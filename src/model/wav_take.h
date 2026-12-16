// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <istream>
#include <optional>

namespace model {

struct WavTake {
    uint32_t rate;
    uint32_t frames;
    unsigned channels;
    uintmax_t bytes;
};

// On success, the input is positioned at the first PCM frame.
std::optional<WavTake> read_wav_take(std::istream&);

}
