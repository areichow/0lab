// SPDX-License-Identifier: MIT
#pragma once

#include "audio_constants.h"

#include <array>
#include <cstdint>

namespace model {

constexpr uint32_t max_wav_frames(unsigned channels) {
    return (UINT32_MAX - 36u) / (2u * channels);
}

inline std::array<char, 44> pcm_header(uint32_t frames, unsigned channels) {
    const auto frame_bytes = 2 * channels;
    std::array<char, 44> header{};
    const auto tag = [&](unsigned offset, const char* text) {
        for (unsigned i = 0; i < 4; ++i) header[offset + i] = text[i];
    };
    const auto le = [&](unsigned offset, uint32_t value, unsigned bytes) {
        for (unsigned i = 0; i < bytes; ++i) header[offset + i] = static_cast<char>(value >> (8u * i));
    };
    tag(0, "RIFF");
    le(4, 36 + frames * frame_bytes, 4);
    tag(8, "WAVE");
    tag(12, "fmt ");
    le(16, 16, 4);
    le(20, 1, 2); // PCM
    le(22, channels, 2);
    le(24, kAudioSampleRate, 4);
    le(28, kAudioSampleRate * frame_bytes, 4);
    le(32, frame_bytes, 2); // block alignment
    le(34, 16, 2);
    tag(36, "data");
    le(40, frames * frame_bytes, 4);
    return header;
}

inline std::array<char, 44> mono_pcm_header(uint32_t frames) {
    return pcm_header(frames, 1);
}

} // namespace model
