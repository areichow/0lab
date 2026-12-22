// SPDX-License-Identifier: MIT
#pragma once

#include "midi_timeline.h"
#include "midi_input_ring.h"
#include "polyphonic/session.h"
#include <atomic>
#include "../platform/audio_wake.h"
#include "../platform/audio_event_trace.h"
#include "../platform/performance_trace.h"

#include <memory>
#include <mutex>

#ifdef ZEROACID_PERF_TRACE
#define PATTERN_TRACE_SITE , performance_trace::LockSite site = performance_trace::LockSite::current()
#define PATTERN_TRACE_HOLD LockSpan hold_span(*this, site)
#else
#define PATTERN_TRACE_SITE
#define PATTERN_TRACE_HOLD
#endif

namespace model {

class Pattern {
public:
    explicit Pattern(bool device_wake = false);

    bool activate_polyphonic(bool active);
    bool polyphonic() const { return poly_active_.load(); }
    bool needs_audio();
    bool is_playing();
    template <typename Action>
    void with_polyphonic(Action action PATTERN_TRACE_SITE) {
        PolyphonicSession::RetiredResources retired;
        {
            std::lock_guard lock(mutex_);
            PATTERN_TRACE_HOLD;
            if (poly_) {
                stage_external_midi();
                poly_->prepare_realtime(true);
                action(*poly_);
                poly_->prepare_realtime(true);
                poly_->take_retired(retired);
            }
        }
    }
    template <typename Action>
    void inspect_polyphonic(Action action PATTERN_TRACE_SITE) {
        std::lock_guard lock(mutex_);
        PATTERN_TRACE_HOLD;
        if (poly_) action(static_cast<const PolyphonicSession&>(*poly_));
    }
    template <typename Action>
    bool try_midi_output(Action action PATTERN_TRACE_SITE) {
        std::unique_lock lock(mutex_, std::try_to_lock);
        if (!lock.owns_lock()) return false;
        PATTERN_TRACE_HOLD;
        if (!poly_) return false;
        action(*poly_);
        return true;
    }

    MidiTimeline midi;
    MidiInputRing external_midi;
    platform::MidiMonitorLog midi_monitor;
    platform::AudioWake audio_wake;
    void prepare_audio_transition() {
        audio_transition_.fetch_add(1, std::memory_order_relaxed);
        audio_wake.signal();
    }
    uint32_t audio_transition() const { return audio_transition_.load(std::memory_order_relaxed); }
    bool try_render(int16_t* samples, size_t frames, bool* capture_end, unsigned channels,
                    int16_t* recording = nullptr, bool* transport_playing = nullptr
#ifdef ZEROACID_PERF_TRACE
                    , unsigned* trace_lock_miss = nullptr
#endif
                    );

#ifdef ZEROACID_PERF_TRACE
    performance_trace::PatternHolds lock_holds;
    std::atomic<bool> trace_holds{false};
#endif

private:
#ifdef ZEROACID_PERF_TRACE
    class LockSpan {
    public:
        LockSpan(Pattern& pattern, performance_trace::LockSite site)
            : holds_(pattern.trace_holds.load(std::memory_order_relaxed) ? &pattern.lock_holds : nullptr),
              record_{holds_ ? performance_trace::now_us() : 0, 0, site.file, site.line, 0} {}
        ~LockSpan() {
            if (!holds_) return;
#if defined(__linux__)
            static thread_local const long tid = syscall(SYS_gettid);
            record_.tid = tid;
#endif
            record_.releasing = performance_trace::now_us();
            holds_->push(record_);
        }

    private:
        performance_trace::PatternHolds* holds_;
        performance_trace::PatternHold record_;
    };
#endif
    std::mutex mutex_;
    void stage_external_midi();
    std::unique_ptr<PolyphonicSession> poly_;
    std::atomic<bool> poly_active_{false};
    std::atomic<uint32_t> audio_transition_{0};
};

} // namespace model

#undef PATTERN_TRACE_SITE
#undef PATTERN_TRACE_HOLD
