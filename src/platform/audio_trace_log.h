// SPDX-License-Identifier: MIT
#pragma once

#include "audio_event_trace.h"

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
        unsigned pulse_underflows = 0, target = 0, midi_ring_overflows = 0;
        unsigned alsa_xruns = 0;
    };

    struct Depth {
        int64_t time_us = 0;
        unsigned target = 0, queued = 0;
    };

    using Entry = std::variant<Window, Depth>;

#ifdef ZEROACID_PERF_TRACE
    explicit AudioTraceLog(performance_trace::PatternHolds& holds) : holds_(holds), worker_(&AudioTraceLog::run, this) {}
    performance_trace::AudioEvents events;
#else
    AudioTraceLog() : worker_(&AudioTraceLog::run, this) {}
#endif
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

    void midi(uint64_t ingress, uint64_t callback) { midi_.push({ingress, callback}); }

private:
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    static_assert(std::atomic<bool>::is_always_lock_free);

    static void print(const Window& window) {
        std::fprintf(stderr, "Audio window start_us=%lld end_us=%lld renders=%u busy=%u peak_us=%lld missed=%u\n",
                     static_cast<long long>(window.start_us), static_cast<long long>(window.end_us),
                     window.renders, window.busy, static_cast<long long>(window.peak_us), window.missed);
        std::fprintf(stderr, "Audio health end_us=%lld pulse_underflows=%u target=%u midi_ring_overflows=%u\n",
                     static_cast<long long>(window.end_us), window.pulse_underflows, window.target,
                     window.midi_ring_overflows);
        if (window.alsa_xruns)
            std::fprintf(stderr, "Audio ALSA end_us=%lld xruns=%u\n",
                         static_cast<long long>(window.end_us), window.alsa_xruns);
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
        midi_.drain([](const auto& note) {
            std::fprintf(stderr, "Audio MIDI ingress=%llu callback=%llu\n",
                         static_cast<unsigned long long>(note.ingress), static_cast<unsigned long long>(note.callback));
        });
    }

#ifdef ZEROACID_PERF_TRACE
    void drain_events() {
        using Time = unsigned long long;
        holds_.drain([](const auto& entry) {
            std::fprintf(stderr, "Audio hold acquired=%llu releasing=%llu tid=%ld site=%s:%u\n",
                         Time(entry.acquired), Time(entry.releasing), entry.tid, entry.file, entry.line);
        });
        events.renders.drain([](const auto& entry) {
            std::fprintf(stderr, "Audio render start=%llu end=%llu queued=%u complete=%u lock_miss=%u\n",
                         Time(entry.start), Time(entry.end), entry.queued, entry.completed, entry.lock_miss);
        });
        events.wakes.drain([](const auto& entry) {
            std::fprintf(stderr, "Audio wake waiting=%llu returned=%llu signaled=%u\n",
                         Time(entry.waiting), Time(entry.returned), unsigned(entry.signaled));
        });
        events.callbacks.drain([](const auto& entry) {
            std::fprintf(stderr, "Audio callback start=%llu signal=%llu end=%llu queued=%u requested=%u supplied=%u\n",
                         Time(entry.start), Time(entry.signal), Time(entry.end), entry.queued, entry.requested, entry.supplied);
        });
        events.pulse.drain([](auto time) { std::fprintf(stderr, "Audio pulse underflow time=%llu\n", Time(time)); });
    }

    performance_trace::PatternHolds& holds_;
#endif

    void run() {
        while (!done_.load(std::memory_order_acquire)) {
            drain();
#ifdef ZEROACID_PERF_TRACE
            drain_events();
#endif
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        drain();
#ifdef ZEROACID_PERF_TRACE
        drain_events();
        std::fprintf(stderr, "Audio events dropped holds_total=%u renders=%u wakes=%u callbacks=%u pulse=%u ALSA poll_xruns=%u broken_pipe_writes=%u\n",
                     holds_.dropped(), events.renders.dropped(), events.wakes.dropped(), events.callbacks.dropped(),
                     events.pulse.dropped(), events.alsa_poll_xruns.load(), events.alsa_broken_pipe_writes.load());
#endif
        if (dropped_) std::fprintf(stderr, "Audio trace dropped %u diagnostic records\n", dropped_);
        if (midi_.dropped()) std::fprintf(stderr, "Audio trace dropped %u MIDI timings\n", midi_.dropped());
    }

    std::array<Entry, 256> entries_{};
    std::atomic<uint32_t> read_{0}, write_{0};
    std::atomic<bool> done_{false};
    unsigned dropped_ = 0;
    struct MidiTiming { uint64_t ingress, callback; };
    performance_trace::AudioEventRing<MidiTiming, 512> midi_;
    std::thread worker_;
};

} // namespace platform
