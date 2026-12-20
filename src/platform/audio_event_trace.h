// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <atomic>
#include <cstdint>

namespace performance_trace {

// Each ring has one writer (Pattern lock records are serialized by the model
// mutex) and one logger. A stalled logger can lose records but cannot stall audio.
template <typename Record, uint32_t Capacity>
class AudioEventRing {
public:
    void push(const Record& record) {
        const auto write = write_.load(std::memory_order_relaxed);
        if (write - read_.load(std::memory_order_acquire) == Capacity) {
            dropped_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        entries_[write % Capacity] = record;
        write_.store(write + 1, std::memory_order_release);
    }

    template <typename Sink>
    void drain(Sink sink) {
        auto read = read_.load(std::memory_order_relaxed);
        const auto end = write_.load(std::memory_order_acquire);
        while (read != end) {
            const auto entry = entries_[read++ % Capacity];
            read_.store(read, std::memory_order_release);
            sink(entry);
        }
    }

    unsigned dropped() const { return dropped_.load(std::memory_order_relaxed); }

private:
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    std::array<Record, Capacity> entries_{};
    std::atomic<uint32_t> read_{0}, write_{0}, dropped_{0};
};

#ifdef ZEROACID_PERF_TRACE
struct LockSite {
    const char* file;
    unsigned line;

    // These C++17 compiler builtins use the outer caller's location in defaults.
#if defined(__GNUC__) || defined(__clang__)
    static LockSite current(const char* file = __builtin_FILE(), unsigned line = __builtin_LINE()) {
        return {file, line};
    }
#else
    static LockSite current() { return {"unknown", 0}; }
#endif
};

struct PatternHold {
    uint64_t acquired, releasing;
    const char* file;
    unsigned line;
    long tid;
};

struct AudioEvents {
    struct Callback { uint64_t start, signal, end; unsigned queued, requested, supplied; };
    struct Render { uint64_t start, end; unsigned queued, completed, lock_miss; };
    struct Wake { uint64_t waiting, returned; bool signaled; };
    AudioEventRing<Callback, 2048> callbacks;
    AudioEventRing<Render, 2048> renders;
    AudioEventRing<Wake, 2048> wakes;
    AudioEventRing<uint64_t, 128> pulse;
    std::atomic<unsigned> alsa_poll_xruns{0}, alsa_broken_pipe_writes{0};
};
using PatternHolds = AudioEventRing<PatternHold, 2048>;
#endif
}
