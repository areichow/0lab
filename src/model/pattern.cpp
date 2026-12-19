// SPDX-License-Identifier: MIT
#include "pattern.h"

#include <cmath>
#include <cstdio>

namespace model {

Pattern::Pattern(SceneStorage* storage, bool device_wake) : audio_wake(device_wake), storage_(storage) {}

void Pattern::prepare_legacy() {
    if (engine_) return;
    engine_ = std::make_unique<MiniAcid>(SAMPLE_RATE, storage_);
    engine_->init();
    engine_->setStepObserver([](void* context, uint32_t frame, const SynthStep* notes, uint8_t hits, bool accent) {
        auto& timeline = *static_cast<MidiTimeline*>(context);
        if (!timeline.playing.load(std::memory_order_relaxed)) return;
        timeline.push({frame, {notes[0].note, notes[1].note}, {notes[0].accent, notes[1].accent},
                       {notes[0].slide, notes[1].slide}, hits, accent});
    }, &midi);
}

bool Pattern::activate_polyphonic(bool active) {
    std::lock_guard lock(mutex_);
#ifdef ZEROACID_PERF_TRACE
    LockSpan hold_span(*this, {__FILE__, __LINE__});
#endif
    if (active == bool(poly_)) {
        if (!active) prepare_legacy();
        return true;
    }
    if (active) {
        auto session = std::make_unique<PolyphonicSession>(instrument::make_amy());
        if (!session->prepare()) return false;
        if (engine_) {
            engine_->stop();
            engine_->setExternalMonitor(false);
        }
        midi.transport(false);
        poly_ = std::move(session);
    } else {
        std::fprintf(stderr, "Polyphonic input overflows: %u\n", poly_->overflows());
        std::fprintf(stderr, "LV2 queue overflows/timeouts: %u\n", poly_->plugin_overflows());
        poly_->panic();
        poly_.reset();
        prepare_legacy();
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
    return poly_ || (engine_ && engine_->needsAudio());
}

bool Pattern::is_playing() {
    std::lock_guard lock(mutex_);
#ifdef ZEROACID_PERF_TRACE
    LockSpan hold_span(*this, {__FILE__, __LINE__});
#endif
    return poly_ ? poly_->playing() : engine_ && engine_->isPlaying();
}

void Pattern::start() {
    prepare_legacy();
    engine_->start();
}

void Pattern::stop() {
    engine_->stop();
}

void Pattern::render(int16_t* samples, size_t frames) {
    engine_->generateAudioBuffer(samples, frames);
}

void Pattern::stage_external_midi() {
    external_midi.drain([this](const MidiInputRing::Packet& packet) {
        if (packet.size) {
            poly_->midi(packet.bytes.data(), packet.size, packet.source.data()
#ifdef ZEROACID_PERF_TRACE
                       , packet.read_us
#endif
            );
        } else poly_->disconnect_midi();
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
    if (!poly_ && (!engine_ || !engine_->needsAudio())) return false;
    midi.transport(!poly_ && engine_->isPlaying());
#ifdef ZEROACID_PERF_TRACE
    performance_trace::Scope render_time(performance_trace::Render);
#endif
    if (capture_end) *capture_end = false;
    if (poly_) {
        stage_external_midi();
        poly_->align_midi_output(midi.rendered.load(std::memory_order_relaxed));
        const bool end = poly_->render(samples, frames, channels, recording);
        if (capture_end) *capture_end = end;
    } else engine_->generateAudioBuffer(samples, frames);
    if (transport_playing) *transport_playing = poly_ ? poly_->playing() : engine_->isPlaying();
    midi.rendered.fetch_add(static_cast<uint32_t>(frames));
    return true;
}

unsigned Pattern::frames_per_loop() const {
    return static_cast<unsigned>(std::ceil(SEQ_STEPS * SAMPLE_RATE * 60.0 / (engine_->bpm() * 4.0)));
}

} // namespace model
