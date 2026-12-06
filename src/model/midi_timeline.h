// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <atomic>
#include <cstdint>

namespace model {
struct MidiStep {
    std::uint32_t frame = 0;
    std::array<int,2> note{-1,-1};
    std::array<bool,2> accent{}, slide{};
    std::uint8_t drums = 0;
    bool drum_accent = false;
};

struct MidiTimeline {
    std::atomic<uint32_t> rendered{0}, presented{0}, generation{0};
    std::atomic<bool> playing{false};
    std::atomic<bool> overflow{false};

    void present_clock(uint32_t first, uint32_t count) {
        clock_revision.fetch_add(1);
        clock_first.store(first, std::memory_order_relaxed);
        clock_count.store(count, std::memory_order_relaxed);
        clock_ns.store(now_ns(), std::memory_order_relaxed);
        clock_revision.fetch_add(1);
    }

    uint32_t audible_frame() const {
        const auto before = clock_revision.load();
        const auto first = clock_first.load(std::memory_order_relaxed);
        const auto count = clock_count.load(std::memory_order_relaxed);
        const auto time = clock_ns.load(std::memory_order_relaxed);
        if (!before || (before & 1) || before != clock_revision.load()) return presented.load();
        const auto elapsed = std::clamp<int64_t>(now_ns() - time, 0, 1000000000);
        return first + std::min<int64_t>(count, elapsed * 44100 / 1000000000);
    }

    void push(const MidiStep& step) {
        const auto w = write.load(std::memory_order_relaxed);
        if (w - read.load(std::memory_order_acquire) >= steps.size()) {
            overflow.store(true);
            return;
        }
        steps[w % steps.size()] = {step, generation.load()};
        write.store(w + 1, std::memory_order_release);
    }
    bool pop(MidiStep& step) {
        auto r = read.load(std::memory_order_relaxed);
        const auto w = write.load(std::memory_order_acquire);
        while (r != w) {
            const auto& item = steps[r % steps.size()];
            if (item.generation == generation.load() && playing.load()) {
                if (static_cast<int32_t>(presented.load() - item.step.frame) < 0) return false;
                step = item.step;
                read.store(r + 1, std::memory_order_release);
                return true;
            }
            read.store(++r, std::memory_order_release);
        }
        return false;
    }
    void transport(bool on) {
        if (playing.exchange(on) != on) generation.fetch_add(1);
    }
private:
    static int64_t now_ns() {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    std::atomic<uint32_t> clock_revision{0}, clock_first{0}, clock_count{0};
    std::atomic<int64_t> clock_ns{0};
    struct Entry { MidiStep step; uint32_t generation; };
    std::array<Entry,128> steps{};
    std::atomic<uint32_t> read{0}, write{0};
};
}
