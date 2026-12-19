// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <thread>
#include <variant>

namespace platform {

// Created before raising the producer's priority. Only this normal-priority
// worker formats and writes periodic audio diagnostics.
class AudioTraceLog {
public:
    struct Window {
        int64_t start_us = 0, end_us = 0, peak_us = 0;
        unsigned renders = 0, busy = 0, missed = 0;
#ifdef ZEROACID_PERF_TRACE
        unsigned pulse_underflows = 0, target = 0, midi_ring_overflows = 0;
#endif
    };

    struct Depth {
        int64_t time_us = 0;
        unsigned target = 0, queued = 0;
    };

    using Entry = std::variant<Window, Depth>;

    AudioTraceLog() : worker_(&AudioTraceLog::run, this) {}
    ~AudioTraceLog() {
        done_.store(true, std::memory_order_release);
        worker_.join();
    }

    // Single producer. Saturation drops diagnostic records instead of waiting
    // for the logger or backing storage.
    void push(const Entry& entry) {
        const auto write = write_.load(std::memory_order_relaxed);
        if (write - read_.load(std::memory_order_acquire) == entries_.size()) {
            ++dropped_;
            return;
        }
        entries_[write % entries_.size()] = entry;
        write_.store(write + 1, std::memory_order_release);
    }

private:
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    static_assert(std::atomic<bool>::is_always_lock_free);

    static void print(const Window& window) {
        std::fprintf(stderr, "Audio window start_us=%lld end_us=%lld renders=%u busy=%u peak_us=%lld missed=%u\n",
                     static_cast<long long>(window.start_us), static_cast<long long>(window.end_us),
                     window.renders, window.busy, static_cast<long long>(window.peak_us), window.missed);
#ifdef ZEROACID_PERF_TRACE
        std::fprintf(stderr, "Audio health end_us=%lld pulse_underflows=%u target=%u midi_ring_overflows=%u\n",
                     static_cast<long long>(window.end_us), window.pulse_underflows, window.target,
                     window.midi_ring_overflows);
#endif
    }

    static void print(const Depth& depth) {
        std::fprintf(stderr, "Audio depth time_us=%lld target=%u queued=%u\n",
                     static_cast<long long>(depth.time_us), depth.target, depth.queued);
    }

    void drain() {
        auto read = read_.load(std::memory_order_relaxed);
        const auto end = write_.load(std::memory_order_acquire);
        while (read != end) {
            auto entry = entries_[read++ % entries_.size()];
            read_.store(read, std::memory_order_release);
            std::visit([](const auto& value) { print(value); }, entry);
        }
    }

    void run() {
        while (!done_.load(std::memory_order_acquire)) {
            drain();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        drain();
        if (dropped_) std::fprintf(stderr, "Audio trace dropped %u diagnostic records\n", dropped_);
    }

    std::array<Entry, 256> entries_{};
    std::atomic<uint32_t> read_{0}, write_{0};
    std::atomic<bool> done_{false};
    unsigned dropped_ = 0;
    std::thread worker_;
};

} // namespace platform
