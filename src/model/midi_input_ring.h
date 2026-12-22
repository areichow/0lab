// SPDX-License-Identifier: MIT
#pragma once

#include "polyphonic/project.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <string_view>

namespace model {

// The external I/O worker publishes complete reads. Pattern serializes the
// consumer with project edits so queued bytes keep their original ownership.
class MidiInputRing {
public:
    static constexpr size_t packet_size = 64;
    static constexpr uint32_t capacity = 8;
    struct Packet {
        std::array<uint8_t, packet_size> bytes{};
        std::array<char, LAB_MIDI_PORT> source{};
        size_t size = 0; // A zero-size packet is a disconnect, in stream order.
        uint64_t read_us = 0;
        bool dedicated = false;
    };

    void push(const uint8_t* bytes, size_t size, std::string_view source, uint64_t read_us = 0,
              bool dedicated = false) {
        const auto write = write_.load(std::memory_order_relaxed);
        if (size > packet_size || write - read_.load(std::memory_order_acquire) == capacity) {
            overflows_.fetch_add(1, std::memory_order_release);
            return;
        }
        auto& packet = packets_[write % capacity];
        packet.size = size;
        if (size) std::copy_n(bytes, size, packet.bytes.data());
        const auto length = std::min(source.size(), packet.source.size() - 1);
        if (length) std::copy_n(source.data(), length, packet.source.data());
        packet.source[length] = 0;
        packet.read_us = read_us;
        packet.dedicated = dedicated;
        write_.store(write + 1, std::memory_order_release);
    }

    unsigned overflows() const { return overflows_.load(std::memory_order_acquire); }

    template <typename Receive, typename Recover>
    void drain(Receive receive, Recover recover) {
        const auto lost = overflows();
        const auto end = write_.load(std::memory_order_acquire);
        auto read = read_.load(std::memory_order_relaxed);
        if (lost != observed_overflows_) {
            // A missing status or release makes the backlog unsafe to replay.
            read_.store(end, std::memory_order_release);
            observed_overflows_ = lost;
            recover();
            return;
        }
        while (read != end) receive(packets_[read++ % capacity]);
        read_.store(read, std::memory_order_release);
    }

private:
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    std::array<Packet, capacity> packets_{};
    std::atomic<uint32_t> read_{0}, write_{0}, overflows_{0};
    uint32_t observed_overflows_ = 0;
};

} // namespace model
