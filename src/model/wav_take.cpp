// SPDX-License-Identifier: MIT
#include "wav_take.h"

#include <array>
#include <cstring>

namespace model {
namespace {
uint32_t le(const unsigned char* bytes, unsigned size) {
    uint32_t result = 0;
    for (unsigned i = 0; i < size; ++i) result |= uint32_t(bytes[i]) << (8 * i);
    return result;
}
}

std::optional<WavTake> read_wav_take(std::istream& input) {
    input.seekg(0, std::ios::end);
    const auto length = input.tellg();
    if (length < 12) return {};
    input.seekg(0);
    std::array<unsigned char, 16> header{};
    const auto read = [&](unsigned count) {
        return bool(input.read(reinterpret_cast<char*>(header.data()), count));
    };
    if (!read(12) || std::memcmp(header.data(), "RIFF", 4) ||
        std::memcmp(header.data() + 8, "WAVE", 4)) return {};
    const uint64_t end = uint64_t(le(header.data() + 4, 4)) + 8;
    if (end > uint64_t(length)) return {};

    WavTake take{0, 0, 0, uintmax_t(length)};
    uint64_t data_offset = 0;
    uint32_t data_bytes = 0;
    uint64_t offset = 12;
    for (unsigned chunk = 0; chunk < 4096 && offset + 8 <= end; ++chunk) {
        if (!read(8)) return {};
        const auto size = le(header.data() + 4, 4);
        offset += 8;
        const uint64_t next = offset + uint64_t(size) + (size % 2);
        if (next > end) return {};
        if (!take.rate && !std::memcmp(header.data(), "fmt ", 4)) {
            if (size < 16 || !read(16) || le(header.data(), 2) != 1 || le(header.data() + 14, 2) != 16) return {};
            take.channels = le(header.data() + 2, 2);
            take.rate = le(header.data() + 4, 4);
            if (!take.rate || (take.channels != 1 && take.channels != 2) ||
                le(header.data() + 12, 2) != 2 * take.channels ||
                le(header.data() + 8, 4) != uint64_t(take.rate) * 2 * take.channels) return {};
        } else if (!data_offset && !std::memcmp(header.data(), "data", 4)) {
            data_offset = offset;
            data_bytes = size;
        }
        if (data_offset && take.rate) {
            if (!data_bytes || data_bytes % (2 * take.channels)) return {};
            take.frames = data_bytes / (2 * take.channels);
            input.seekg(data_offset);
            return input ? std::optional<WavTake>(take) : std::nullopt;
        }
        input.seekg(next);
        offset = next;
    }
    return {};
}
}
