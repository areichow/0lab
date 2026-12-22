// SPDX-License-Identifier: MIT
#include "pattern.h"

#include <cstdio>

namespace model {

Pattern::Pattern(bool device_wake) : audio_wake(device_wake) {}

bool Pattern::activate_polyphonic(bool active) {
    std::lock_guard lock(mutex_);
#ifdef ZEROACID_PERF_TRACE
    LockSpan hold_span(*this, {__FILE__, __LINE__});
#endif
    if (active == bool(poly_)) {
        return true;
    }
    if (active) {
        auto session = std::make_unique<PolyphonicSession>(instrument::make_amy(), &midi_monitor);
        if (!session->prepare()) return false;
        midi.transport(false);
        poly_ = std::move(session);
    } else if (poly_) {
        std::fprintf(stderr, "Polyphonic input overflows: %u\n", poly_->overflows());
        std::fprintf(stderr, "LV2 queue overflows/timeouts: %u\n", poly_->plugin_overflows());
        poly_->panic();
        poly_.reset();
    }
    external_midi.drain([](const auto&) {}, [] {});
    poly_active_ = active;
    return true;
}

bool Pattern::needs_audio() {
    std::lock_guard lock(mutex_);
#ifdef ZEROACID_PERF_TRACE
    LockSpan hold_span(*this, {__FILE__, __LINE__});
#endif
    return bool(poly_);
}

bool Pattern::is_playing() {
    std::lock_guard lock(mutex_);
#ifdef ZEROACID_PERF_TRACE
    LockSpan hold_span(*this, {__FILE__, __LINE__});
#endif
    return poly_ && poly_->playing();
}

void Pattern::stage_external_midi() {
    external_midi.drain([this](const MidiInputRing::Packet& packet) {
        if (packet.size) {
            poly_->midi(packet.bytes.data(), packet.size, packet.source.data(), packet.read_us, packet.dedicated);
        } else poly_->disconnect_midi_source(packet.source.data(), packet.dedicated);
    }, [this] { poly_->disconnect_midi(); });
}

bool Pattern::try_render(int16_t* samples, size_t frames, bool* capture_end, unsigned channels, int16_t* recording, bool* transport_playing
#ifdef ZEROACID_PERF_TRACE
                         , unsigned* trace_lock_miss
#endif
                         ) {
    std::unique_lock lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock()) {
#ifdef ZEROACID_PERF_TRACE
        ++performance_trace::samples.lock_misses;
        if (trace_lock_miss) *trace_lock_miss = 1;
#endif
        return false;
    }
    if (!poly_) return false;
    midi.transport(false);
#ifdef ZEROACID_PERF_TRACE
    performance_trace::Scope render_time(performance_trace::Render);
#endif
    if (capture_end) *capture_end = false;
    stage_external_midi();
    poly_->align_midi_output(midi.rendered.load(std::memory_order_relaxed));
    const bool end = poly_->render(samples, frames, channels, recording);
    if (capture_end) *capture_end = end;
    if (transport_playing) *transport_playing = poly_->playing();
    midi.rendered.fetch_add(static_cast<uint32_t>(frames));
    return true;
}

} // namespace model
