// SPDX-License-Identifier: MIT
#include "wav_export.h"

#include "pattern.h"
#include "wav_pcm.h"

#include <algorithm>
#include <array>
#include <fstream>

namespace model {
namespace {

void write_le(std::ostream& stream, uint32_t value, unsigned bytes) {
    for (unsigned byte = 0; byte < bytes; ++byte) {
        stream.put(static_cast<char>((value >> (8 * byte)) & 0xff));
    }
}

} // namespace

bool export_pattern_wav(const char* path) {
    Pattern pattern;
    pattern.activate_polyphonic(false);
    constexpr unsigned bytes_per_sample = sizeof(int16_t);
    const uint32_t frames = pattern.frames_per_loop();
    const auto header = mono_pcm_header(frames);
    std::ofstream output(path, std::ios::binary);
    if (!output) return false;
    output.write(header.data(), header.size());

    std::array<int16_t, AUDIO_BUFFER_SAMPLES> block{};
    pattern.start();
    for (size_t remaining = frames; remaining && output;) {
        const auto count = std::min(remaining, block.size());
        pattern.render(block.data(), count);
        for (size_t index = 0; index < count; ++index) {
            write_le(output, static_cast<uint16_t>(block[index]), bytes_per_sample);
        }
        remaining -= count;
    }
    pattern.stop();
    output.close();
    return bool(output);
}

} // namespace model
