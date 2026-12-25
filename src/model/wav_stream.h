// SPDX-License-Identifier: MIT
#pragma once

#include "audio_constants.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace model {

struct WavInfo {
    uint32_t sample_rate = 0;
    uint16_t channels = 0;
    uint16_t bits_per_sample = 0;
    uint16_t block_align = 0;
    bool is_float = false;
    uint64_t data_offset = 0;
    uint64_t total_frames = 0;
    uintmax_t file_bytes = 0;
};

// Inspects a WAV file header and validates that it is a supported mono/stereo
// uncompressed PCM (8/16/24/32-bit) or 32-bit IEEE float WAV (including
// WAVE_FORMAT_EXTENSIBLE). Populates `error` with an actionable message on failure.
void decode_frame(const uint8_t*, const WavInfo&, float&, float&);
std::optional<WavInfo> inspect_wav(const std::filesystem::path& path, std::string* error = nullptr);

// Formats a source sample frame position as "M:SS.mmm" (e.g. "0:00.000", "12:34.567").
std::string format_wav_time(uint64_t frames, uint32_t sample_rate);

// Estimates BPM off-callback from up to 24 s of the given source frame range [start_frame, end_frame).
// Returns 0.0f if the file cannot be read or is silent.
float detect_wav_bpm(const std::filesystem::path& path, uint64_t start_frame = 0, uint64_t end_frame = 0);

// Computes exact BPM for a phrase of `bars` (4/4) spanning `frames` at `sample_rate`.
float bpm_for_bars(uint64_t frames, uint32_t sample_rate, int bars);

// Computes frame length for `bars` (4/4) at `bpm` and `sample_rate`.
uint64_t frames_for_bars(float bpm, uint32_t sample_rate, int bars);

enum class AudioStretchMode : uint8_t {
    Free = 0,    // Original tempo (TRACKS transpose applies varispeed pitch/speed)
    Repitch = 1, // Real-time varispeed tempo sync (pitch follows BPM + transpose)
    Wsola = 2,   // Real-time pitch-preserving WSOLA tempo sync (+ optional transpose pitch shift)
};

struct OfflineStretchRequest {
    std::filesystem::path source_path;
    std::filesystem::path output_path;
    uint64_t start_frame = 0;
    uint64_t end_frame = 0;
    double tempo_ratio = 1.0; // target_bpm / source_bpm
    int semitones = 0;
    bool loop_wrap = false;
};

// Renders a studio-quality offline time-stretched / pitch-shifted stereo 16-bit 44.1 kHz WAV
// using SignalsmithStretch. Safe to run on a background worker thread.
bool render_stretched_wav(const OfflineStretchRequest& req,
                          uint64_t& out_frames,
                          std::string& error,
                          const std::function<void(float)>& progress = {},
                          const std::atomic<bool>* cancel = nullptr);

struct AudioStreamSpec {
    uint32_t pattern_id = 0;
    std::string path;
    uint64_t start_frame = 0;
    uint64_t end_frame = 0;
    uint64_t loop_start = 0;
    uint64_t loop_end = 0;
    bool loop = false;

    bool operator==(const AudioStreamSpec& rhs) const {
        return pattern_id == rhs.pattern_id && path == rhs.path &&
               start_frame == rhs.start_frame && end_frame == rhs.end_frame &&
               loop_start == rhs.loop_start && loop_end == rhs.loop_end &&
               loop == rhs.loop;
    }
    bool operator!=(const AudioStreamSpec& rhs) const { return !(*this == rhs); }
};

// Off-callback WAV streaming pool for Audio tracks.
// - Lazily allocates fixed-size SPSC ring buffers only for slots that use Audio.
// - All file I/O, decoding, loop seeking, and sample-rate conversion run on a
//   dedicated background worker thread.
// - render_block() is strictly lock-free, allocation-free, and non-blocking.
class AudioStreamPool {
public:
    static constexpr int kMaxTracks = 32;
    static constexpr uint32_t kRingFrames = 8192; // power of 2 (~186 ms @ 44.1 kHz)
    static_assert((kRingFrames & (kRingFrames - 1)) == 0);

    AudioStreamPool();
    ~AudioStreamPool();

    AudioStreamPool(const AudioStreamPool&) = delete;
    AudioStreamPool& operator=(const AudioStreamPool&) = delete;

    // Allocates per-track ring storage off-callback (safe to call repeatedly).
    void ensure_slot(int slot);

    // Releases per-track ring storage when a track is no longer Audio (call off-callback).
    void release_slot(int slot);

    // Prepares a standby buffer ahead of launch / section transition (non-blocking).
    void prepare_standby(int slot, const AudioStreamSpec& spec);

    // Launches playback on `slot` (non-blocking, safe from audio render thread).
    // Uses standby buffer immediately if it matches `spec`.
    void launch(int slot, const AudioStreamSpec& spec);

    // Updates real-time playback tempo & pitch multipliers and stretch mode atomically
    // without restarting the stream.
    void set_stretch_params(int slot, float tempo_ratio, float pitch_ratio, AudioStretchMode mode);

    // Immediately silences `slot` and releases its active stream (non-blocking).
    void stop(int slot);

    // Immediately silences all slots (non-blocking).
    void stop_all();

    // Lock-free, allocation-free render into stereo float buffers.
    // Preserves L/R for stereo and writes identical L/R for mono.
    void render_block(int slot, float* left, float* right, uint32_t frames);

    // Diagnostics & status (thread-safe).
    uint64_t underruns() const { return underruns_.load(std::memory_order_relaxed); }
    void reset_underruns() { underruns_.store(0, std::memory_order_relaxed); }
    bool active(int slot) const;
    bool eof(int slot) const;
    std::string last_error(int slot) const;

    // Test/offline helper: waits until the worker thread has primed the active
    // stream (or reached EOF/error) for `slot`. Never call from real-time audio.
    void wait_primed(int slot, uint32_t min_frames = 256, int timeout_ms = 500);

private:
    struct Channel;
    struct TrackSlot;

    void worker_loop();
    void notify_worker();

    std::array<std::atomic<TrackSlot*>, kMaxTracks> slots_{};
    std::mutex alloc_mutex_;
    std::atomic<uint64_t> next_gen_{1};
    std::atomic<uint64_t> underruns_{0};
    std::atomic<bool> work_pending_{false};
    std::atomic<bool> quitting_{false};
    std::mutex wake_mutex_;
    std::condition_variable wake_cv_;
    std::thread worker_;
};

} // namespace model
