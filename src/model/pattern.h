// SPDX-License-Identifier: MIT
#pragma once

#include "miniacid_engine.h"
#include "midi_timeline.h"
#include "midi_input_ring.h"
#include "polyphonic/session.h"
#include <atomic>
#include "../platform/audio_wake.h"
#include "../platform/performance_trace.h"

#include <mutex>

namespace model {

class Pattern {
public:
    explicit Pattern(SceneStorage* storage = nullptr, bool device_wake = false);
    void start();
    void stop();
    void render(int16_t* samples, size_t frames);
    unsigned frames_per_loop() const;

    // Entire instrument interactions are serialized, including reads that return
    // pointers into the engine. The DSP producer skips a busy lock.
    template <typename Action>
    decltype(auto) with_engine(Action action) {
#ifdef ZEROACID_PERF_TRACE
        const auto before = performance_trace::Clock::now();
#endif
        std::lock_guard lock(mutex_);
#ifdef ZEROACID_PERF_TRACE
        performance_trace::elapsed(performance_trace::LockWait, before);
        performance_trace::Scope hold(performance_trace::LockHold);
#endif
        return action(*engine_);
    }
    template <typename Action>
    void with_prepared_legacy(Action action) {
        std::lock_guard lock(mutex_);
        if (engine_) action(*engine_);
    }
    bool activate_polyphonic(bool active);
    bool polyphonic() const { return poly_active_.load(); }
    bool needs_audio();
    bool is_playing();
    template <typename Action>
    void with_polyphonic(Action action) {
        PolyphonicSession::RetiredResources retired;
        {
            std::lock_guard lock(mutex_);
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
    void inspect_polyphonic(Action action) {
        std::lock_guard lock(mutex_);
        if (poly_) action(static_cast<const PolyphonicSession&>(*poly_));
    }
    template <typename Legacy, typename Poly>
    void with_active(Legacy legacy, Poly polyphonic) {
        std::lock_guard lock(mutex_);
        if (poly_) polyphonic(*poly_);
        else if (engine_) legacy(*engine_);
    }
    template <typename Action>
    bool try_midi_output(Action action) {
        std::unique_lock lock(mutex_, std::try_to_lock);
        if (!lock.owns_lock() || !poly_) return false;
        action(*poly_);
        return true;
    }

    MidiTimeline midi;
    MidiInputRing external_midi;
    platform::AudioWake audio_wake;
    void prepare_audio_transition() {
        audio_transition_.fetch_add(1, std::memory_order_relaxed);
        audio_wake.signal();
    }
    uint32_t audio_transition() const { return audio_transition_.load(std::memory_order_relaxed); }
    bool try_render(int16_t* samples, size_t frames, bool* capture_end, unsigned channels,
                    int16_t* recording = nullptr, bool* transport_playing = nullptr);

private:
    std::mutex mutex_;
    void prepare_legacy();
    void stage_external_midi();
    SceneStorage* storage_;
    std::unique_ptr<MiniAcid> engine_;
    std::unique_ptr<PolyphonicSession> poly_;
    std::atomic<bool> poly_active_{false};
    std::atomic<uint32_t> audio_transition_{0};
};

} // namespace model
