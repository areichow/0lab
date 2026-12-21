// SPDX-License-Identifier: MIT
#include "pattern_playback.h"

#include "pattern.h"
#include "audio_constants.h"
#include "audio_queue_depth.h"
#include "audio_residency.h"
#include "audio_thread_priority.h"
#include "audio_trace_log.h"
#include "master_recording.h"
#include "performance_trace.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>

#if USE_DESKTOP
#include <SDL.h>
#else
#include <dlfcn.h>
#define MA_ENABLE_ONLY_SPECIFIC_BACKENDS
#define MA_ENABLE_PULSEAUDIO
#define MA_ENABLE_ALSA
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_NODE_GRAPH
#define MA_NO_GENERATION
#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>
#endif

namespace {

using Clock = std::chrono::steady_clock;

constexpr int kProducerPriority = 6;
constexpr int kCallbackPriority = 7;
constexpr uint32_t kCatchupBlocks = 2;

#if USE_DESKTOP
constexpr unsigned kPeriodFrames = 512;
constexpr uint32_t kQueueTargetFrames = 4 * kPeriodFrames;
#else
// Use a one-block callback on Zero, with extra queue headroom for bursts
// of backend requests and slower renders.
constexpr unsigned kPeriodFrames = 256;
constexpr unsigned kDevicePeriods = 3;
constexpr uint32_t kQueueTargetFrames = 7 * kPeriodFrames;
#endif

// One producer owns writes, and the device callback owns reads. Publish complete
// blocks with release/acquire before handing their slots to the other side.
class AudioQueue {
public:
    static constexpr uint32_t kCapacity = 4096;
    AudioQueue(platform::MasterRecording& recording, model::MidiTimeline& timeline, bool polyphonic,
               platform::WavAudition& audition, const platform::AudioWake& wake)
        : channels(polyphonic ? 2 : 1), recording_(recording), timeline_(timeline), audition_(audition),
          wake_(wake), first_(timeline.rendered.load()), measure_(polyphonic) {}

    const unsigned channels;

    uint32_t queued_for_producer() const {
        return write_.load(std::memory_order_relaxed) - read_.load(std::memory_order_acquire);
    }

    void push(const int16_t* samples, const int16_t* master, uint32_t count, bool capture_end) {
        const auto write = write_.load(std::memory_order_relaxed);
        const auto index = write % kCapacity;
        const auto first = std::min(count, kCapacity - index);
        std::copy_n(samples, first * channels, data_.data() + index * channels);
        std::copy_n(samples + first * channels, (count - first) * channels, data_.data());
        if (master) {
            std::copy_n(master, first * channels, master_.data() + index * channels);
            std::copy_n(master + first * channels, (count - first) * channels, master_.data());
        }
        if (capture_end && recording_.active()) {
            capture_frame_.store(write + count, std::memory_order_relaxed);
            capture_generation_.store(recording_.generation(), std::memory_order_release);
        }
        if (trace_midi()) {
            const auto& notes = performance_trace::midi_notes;
            auto& stamp = midi_notes_[index / model::kAudioBlockFrames];
            stamp.count = notes.count;
            std::copy_n(notes.read_us.begin(), notes.count, stamp.read_us.begin());
#ifdef ZEROACID_PERF_TRACE
            const auto pushed = performance_trace::now_us();
            for (size_t i = 0; i < notes.count; ++i)
                performance_trace::value(performance_trace::MidiToPush, pushed - notes.read_us[i]);
#endif
        }
        write_.store(write + count, std::memory_order_release);
    }

    void pop(int16_t* samples, uint32_t frames) {
        const auto start = measure_ ? Clock::now() : Clock::time_point{};
#ifdef ZEROACID_PERF_TRACE
        performance_trace::Scope callback_time(performance_trace::Callback);
        performance_trace::value(performance_trace::QueueDepth, write_.load(std::memory_order_acquire) - read_.load(std::memory_order_relaxed));
#endif
        const auto read = read_.load(std::memory_order_relaxed);
        const auto queued = write_.load(std::memory_order_acquire) - read;
        const auto count = std::min(frames, queued);
#ifdef ZEROACID_PERF_TRACE
        auto& metrics = performance_trace::samples;
        ++metrics.callbacks;
        const auto missing = frames - count;
        metrics.missing_frames += missing;
        if (missing) {
            if (!metrics.first_missing_callback) metrics.first_missing_callback = metrics.callbacks;
            metrics.last_missing_callback = metrics.callbacks;
        }
        performance_trace::value(performance_trace::MissingFrames, missing);
#endif
        if (trace_midi()) {
            constexpr uint32_t block = model::kAudioBlockFrames;
            for (uint32_t offset = (block - read % block) % block; offset < count; offset += block) {
                const auto& stamp = midi_notes_[((read + offset) % kCapacity) / block];
                if (!stamp.count) continue;
                const auto popped = performance_trace::now_us();
                for (size_t i = 0; i < stamp.count; ++i) {
#ifdef ZEROACID_PERF_TRACE
                    performance_trace::value(performance_trace::MidiToCallback, popped - stamp.read_us[i]);
#endif
                    if (trace) trace->midi(stamp.read_us[i], popped);
                }
            }
        }
        const auto index = read % kCapacity;
        const auto first = std::min(count, kCapacity - index);
        std::copy_n(data_.data() + index * channels, first * channels, samples);
        std::copy_n(data_.data(), (count - first) * channels, samples + first * channels);
        std::fill(samples + count * channels, samples + frames * channels, 0);
        if (frames != count) missing_frames_.fetch_add(frames - count, std::memory_order_relaxed);
        if (measure_) timeline_.present_clock(first_ + read, count);
        timeline_.presented.store(first_ + read + count, std::memory_order_release);
        const auto generation = capture_generation_.load(std::memory_order_acquire);
        const auto until_end = capture_frame_.load(std::memory_order_relaxed) - read;
        const bool end = generation && until_end <= count && generation == recording_.generation();
        if (generation && until_end <= count)
            capture_generation_.store(0, std::memory_order_relaxed);
        if (recording_.ready()) {
            if (measure_) {
                const auto captured = end ? until_end : count;
                const auto head = std::min(captured, first);
                if (head) recording_.capture(master_.data() + index * channels, head, channels);
                if (captured > head) recording_.capture(master_.data(), captured - head, channels);
                if (!end && frames > count)
                    recording_.capture(samples + count * channels, frames - count, channels);
            } else recording_.capture(samples, end ? until_end : frames, channels);
            if (end) recording_.stop();
        }
        audition_.mix(samples, frames, channels);
        read_.store(read + count, std::memory_order_release);
#ifdef ZEROACID_PERF_TRACE
        const auto signal = events ? performance_trace::now_us() : 0;
#endif
        wake_.signal();
#ifdef ZEROACID_PERF_TRACE
        if (events) {
            const auto start_us = std::chrono::duration_cast<std::chrono::microseconds>(start.time_since_epoch()).count();
            events->callbacks.push({static_cast<uint64_t>(start_us), signal, performance_trace::now_us(), queued, frames, count});
        }
#endif
        if (measure_) {
            callback_peak_ = std::max(callback_peak_, Clock::now() - start);
            ++callbacks_;
        }
    }

    uint32_t missing_frames() const { return missing_frames_.load(std::memory_order_relaxed); }
    platform::AudioTraceLog* trace = nullptr;
    bool trace_midi() const {
#ifdef ZEROACID_PERF_TRACE
        return true;
#else
        return trace != nullptr;
#endif
    }
#ifdef ZEROACID_PERF_TRACE
    performance_trace::AudioEvents* events = nullptr;
#endif
    bool pulse_monitored = false;
    bool alsa_monitored = false;
    std::atomic<unsigned> pulse_underflows{0};
    std::atomic<unsigned> alsa_xruns{0};
    unsigned callbacks() const { return callbacks_; }
    double callback_peak_us() const { return std::chrono::duration<double, std::micro>(callback_peak_).count(); }

private:
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    platform::MasterRecording& recording_;
    model::MidiTimeline& timeline_;
    platform::WavAudition& audition_;
    const platform::AudioWake& wake_;
    const uint32_t first_;
    std::array<int16_t, 2 * kCapacity> data_{};
    std::array<int16_t, 2 * kCapacity> master_{};
    std::atomic<uint32_t> read_{0};
    std::atomic<uint32_t> capture_frame_{0}, capture_generation_{0};
    std::atomic<uint32_t> write_{0};
    std::atomic<uint32_t> missing_frames_{0};
    std::array<performance_trace::MidiNotes, kCapacity / model::kAudioBlockFrames> midi_notes_{};
    const bool measure_;
    unsigned callbacks_ = 0;
    Clock::duration callback_peak_{};
};

#if USE_DESKTOP
void render(void* source, Uint8* output, int bytes) {
    auto& queue = *static_cast<AudioQueue*>(source);
    queue.pop(reinterpret_cast<int16_t*>(output), bytes / (queue.channels * sizeof(int16_t)));
}

class Output {
public:
    bool start(AudioQueue& queue, const std::string& sink) {
        initialized_ = SDL_InitSubSystem(SDL_INIT_AUDIO) == 0;
        if (initialized_) {
            SDL_AudioSpec requested{}, callback{};
            requested.freq = model::kAudioSampleRate;
            requested.format = AUDIO_S16SYS;
            requested.channels = queue.channels;
            requested.samples = kPeriodFrames;
            requested.callback = render;
            requested.userdata = &queue;
            // SDL converts to the hardware format internally when no changes are allowed.
            device_ = SDL_OpenAudioDevice(sink.empty() ? nullptr : sink.c_str(), 0, &requested, &callback, 0);
            if (device_) {
                std::fprintf(stderr, "SDL %s callback: %d Hz, S16, %u channel, %u frames\n",
                             SDL_GetCurrentAudioDriver(), callback.freq,
                             unsigned(callback.channels), unsigned(callback.samples));
                SDL_PauseAudioDevice(device_, 0);
                return true;
            }
        }
        std::fprintf(stderr, "SDL playback failed: %s\n", SDL_GetError());
        return false;
    }

    bool started() const { return device_ && SDL_GetAudioDeviceStatus(device_) == SDL_AUDIO_PLAYING; }
    bool realtime_callback() const { return false; }
    ~Output() {
        if (device_) SDL_CloseAudioDevice(device_);
        if (initialized_) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

private:
    SDL_AudioDeviceID device_ = 0;
    bool initialized_ = false;
};
#else
void log_audio(void* context, ma_uint32 level, const char* message) {
    auto& queue = *static_cast<AudioQueue*>(context);
    if (std::strstr(message, "EPIPE (write)")) {
        queue.alsa_xruns.fetch_add(1, std::memory_order_relaxed);
#ifdef ZEROACID_PERF_TRACE
        if (queue.events) queue.events->alsa_broken_pipe_writes.fetch_add(1, std::memory_order_relaxed);
#endif
        return;
    }
#ifdef ZEROACID_PERF_TRACE
    if (queue.events && std::strstr(message, "[ALSA] POLLERR detected. status = 4")) {
        queue.events->alsa_poll_xruns.fetch_add(1, std::memory_order_relaxed);
        return;
    }
#endif
    if (level <= MA_LOG_LEVEL_WARNING || std::strstr(message, "Playback actual attr:")) {
        std::fputs(message, stderr);
    }
}

void render(ma_device* device, void* output, const void*, ma_uint32 frames) {
    static_cast<AudioQueue*>(device->pUserData)->pop(static_cast<int16_t*>(output), frames);
}

class Output {
public:
    bool start(AudioQueue& queue, const std::string& sink) {
        const bool alsa = sink.rfind("alsa:", 0) == 0;
        const ma_backend backend = alsa ? ma_backend_alsa : ma_backend_pulseaudio;
        const auto name = alsa ? sink.substr(5) : sink;
        if ((!sink.empty() && name.empty()) || name.size() >= sizeof(ma_device_id{}.alsa)) return false;
        auto context = ma_context_config_init();
        context.pulse.pApplicationName = "0lab";
        log_initialized_ = ma_log_init(nullptr, &log_) == MA_SUCCESS;
        if (log_initialized_) {
            ma_log_register_callback(&log_, ma_log_callback_init(log_audio, &queue));
            context.pLog = &log_;
        }
        auto config = ma_device_config_init(ma_device_type_playback);
        config.sampleRate = model::kAudioSampleRate;
        config.playback.format = ma_format_s16;
        config.playback.channels = queue.channels;
        ma_device_id device_id{};
        if (!name.empty()) {
            std::memcpy(alsa ? device_id.alsa : device_id.pulse, name.c_str(), name.size() + 1);
            config.playback.pDeviceID = &device_id;
        }
        config.periodSizeInFrames = kPeriodFrames;
        config.periods = kDevicePeriods;
        config.pulse.pStreamNamePlayback = "0lab";
        config.dataCallback = render;
        config.pUserData = &queue;
        ma_result result = ma_device_init_ex(&backend, 1, &context, &config, &device_);
        if (result == MA_SUCCESS) {
            initialized_ = true;
            if (alsa && log_initialized_) queue.alsa_monitored = true;
            if (alsa) {
                if (const auto* symbol = dlsym(device_.pContext->alsa.asoundSO, "snd_pcm_writei"))
                    residency_.acquire("ALSA", symbol);
            } else if (const auto* symbol = dlsym(device_.pContext->pulse.pulseSO, "pa_stream_write")) {
                residency_.acquire("PulseAudio", symbol);
            }
            if (!alsa && device_.pulse.pStreamPlayback) {
                using Notify = void (*)(ma_pa_stream*, ma_pa_stream_notify_cb_t, void*);
                const auto notify = reinterpret_cast<Notify>(
                    dlsym(device_.pContext->pulse.pulseSO, "pa_stream_set_underflow_callback"));
                if (notify) {
                    notify(static_cast<ma_pa_stream*>(device_.pulse.pStreamPlayback), [](ma_pa_stream*, void* context) {
                        auto& queue = *static_cast<AudioQueue*>(context);
                        ++queue.pulse_underflows;
#ifdef ZEROACID_PERF_TRACE
                        if (queue.events) queue.events->pulse.push(performance_trace::now_us());
#endif
                    }, &queue);
                    queue.pulse_monitored = true;
                }
            }
#if defined(__linux__)
            // PulseAudio and ALSA use miniaudio's own worker. Set its
            // priority before start, outside both the render and callback.
            if (queue.channels == 2 && !ma_context_is_backend_asynchronous(device_.pContext))
                callback_priority_.raise("Audio callback", kCallbackPriority, device_.thread);
#endif
            result = ma_device_start(&device_);
            if (result == MA_SUCCESS) {
                const auto& format = device_.playback;
                std::fprintf(stderr, "0lab engine: %d Hz, S16, %u channels. %s stream: %u Hz, %s, %u channels.\n",
                             model::kAudioSampleRate, queue.channels, alsa ? "ALSA" : "PulseAudio", format.internalSampleRate, ma_get_format_name(format.internalFormat),
                             format.internalChannels);
                return true;
            }
        }
        std::fprintf(stderr, "%s playback (%s) failed: %s (%d)\n",
                     alsa ? "ALSA" : "PulseAudio", name.empty() ? "default" : name.c_str(), ma_result_description(result), int(result));
        return false;
    }

    bool started() const { return initialized_ && ma_device_is_started(&device_); }
    bool realtime_callback() const { return callback_priority_.raised(); }
    ~Output() {
        // Return the worker to its original policy before thread-exit
        // instrumentation prints its samples.
        callback_priority_.restore();
        if (initialized_) {
            // Stop the worker before unlocking, and unlock before uninit unloads the library.
            if (ma_device_is_started(&device_)) ma_device_stop(&device_);
            residency_.reset();
            ma_device_uninit(&device_);
        }
        if (log_initialized_) ma_log_uninit(&log_);
    }

private:
    platform::AudioResidency residency_;
    platform::AudioThreadPriority callback_priority_;
    ma_log log_{};
    bool log_initialized_ = false;
    ma_device device_{};
    bool initialized_ = false;
};
#endif

} // namespace

namespace platform {

PatternPlayback::PatternPlayback(model::Pattern& pattern, MasterRecording& recording)
    : pattern_(pattern), recording_(recording), worker_(&PatternPlayback::run, this) {}

PatternPlayback::~PatternPlayback() {
    {
        std::lock_guard lock(mutex_);
        quitting_ = true;
    }
    changed_.notify_one();
    pattern_.audio_wake.signal();
    worker_.join();
}

void PatternPlayback::set_playing(bool playing) {
    {
        std::lock_guard lock(mutex_);
        if (requested_ == playing) return;
        requested_ = playing;
    }
    changed_.notify_one();
    pattern_.audio_wake.signal();
}

void PatternPlayback::suspend() {
    std::unique_lock lock(mutex_);
    requested_ = false;
    changed_.notify_one();
    pattern_.audio_wake.signal();
    changed_.wait(lock, [this] {
        return state_ == PlaybackState::Stopped || state_ == PlaybackState::Error;
    });
}

PlaybackState PatternPlayback::state() const {
    std::lock_guard lock(mutex_);
    return state_;
}

void PatternPlayback::set_external_sink(std::string sink) {
    std::lock_guard lock(mutex_);
    if (sink_ == sink) return;
    sink_ = std::move(sink);
    ++route_version_;
    changed_.notify_one();
    pattern_.audio_wake.signal();
}

bool PatternPlayback::reconfigure_external_sink(std::string sink, std::string& error) {
    error.clear();
    if (sink.empty()) {
        set_external_sink("");
        return true;
    }
    std::unique_lock lock(mutex_);
    const std::string previous = sink_;
    const bool already_same = (sink_ == sink && routed_ && state_ == PlaybackState::Playing);
    if (already_same) return true;
    sink_ = sink;
    const unsigned target = ++route_version_;
    changed_.notify_one();
    pattern_.audio_wake.signal();
    if (!requested_) {
        // Stream is stopped; validate against known devices if any.
        lock.unlock();
        const auto sinks = available_sinks();
        if (!sinks.empty() && std::find(sinks.begin(), sinks.end(), sink) == sinks.end()) {
            set_external_sink(previous);
            error = "Audio sink unavailable";
            return false;
        }
        return true;
    }
    const bool completed = changed_.wait_for(lock, std::chrono::milliseconds(800), [this, target] {
        return quitting_ || !requested_ || route_applied_version_ >= target;
    });
    const bool ok = completed && routed_ && state_ == PlaybackState::Playing;
    if (!ok) {
        sink_ = previous;
        ++route_version_;
        changed_.notify_one();
        pattern_.audio_wake.signal();
        error = "Audio sink unavailable - rolled back";
        return false;
    }
    return true;
}

bool PatternPlayback::external_connected() const {
    std::lock_guard lock(mutex_);
    return routed_;
}

std::vector<std::string> PatternPlayback::available_sinks() {
    std::vector<std::string> result;
#if USE_DESKTOP
    if (SDL_WasInit(SDL_INIT_AUDIO) || SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) {
        const int count = SDL_GetNumAudioDevices(0);
        for (int i = 0; i < count; ++i) {
            if (const char* name = SDL_GetAudioDeviceName(i, 0); name && *name) {
                result.emplace_back(name);
            }
        }
    }
#endif
    return result;
}

void PatternPlayback::run() {
    constexpr uint32_t block_frames = model::kAudioBlockFrames;
    AudioThreadPriority priority;
    std::unique_lock lock(mutex_);
    while (!quitting_) {
        changed_.wait(lock, [this] { return quitting_ || requested_; });
        if (quitting_) break;

        state_ = PlaybackState::Opening;
        const auto version = route_version_;
        const auto sink = sink_;
        lock.unlock();
        const bool measure = pattern_.polyphonic();
        const bool event_driven = pattern_.audio_wake.available();
        const bool adaptive = measure && event_driven;
        AudioQueue queue(recording_, pattern_.midi, measure, audition_, pattern_.audio_wake);
        AudioQueueDepth depth(Clock::now());
        auto transition = pattern_.audio_transition();
        uint32_t observed_misses = 0;
        uint32_t last_target = 0;
        bool was_playing = false;
        bool retry = false;
        const auto block_budget = std::chrono::microseconds(block_frames * 1000000u / model::kAudioSampleRate);
        uint32_t opening_floor = 0;
        const auto target_frames = [&] {
            return adaptive ? std::max(depth.blocks(), opening_floor) * block_frames : kQueueTargetFrames;
        };
        Clock::duration render_total{}, render_peak{};
        unsigned rendered = 0;
        std::unique_ptr<AudioTraceLog> trace;
        if (measure && std::getenv("ZEROACID_TRACE_AUDIO")) {
            try {
#ifdef ZEROACID_PERF_TRACE
                trace = std::make_unique<AudioTraceLog>(pattern_.lock_holds);
                queue.events = &trace->events;
                pattern_.trace_holds.store(true, std::memory_order_relaxed);
#else
                trace = std::make_unique<AudioTraceLog>();
#endif
                queue.trace = trace.get();
            } catch (const std::exception& error) {
                std::fprintf(stderr, "Audio trace unavailable: %s\n", error.what());
            }
        }
        auto window = trace ? Clock::now() : Clock::time_point{};
        const auto time_us = [](auto duration) {
            return std::chrono::duration_cast<std::chrono::microseconds>(duration).count();
        };
#if defined(ZEROACID_PERF_TRACE) && defined(__linux__)
        performance_trace::Scheduling producer_scheduling;
#endif
        Clock::duration window_peak{};
        unsigned window_renders = 0, window_busy = 0;
        uint32_t reported_misses = 0;
        uint32_t reported_underflows = 0;
        uint32_t reported_xruns = 0;
        auto reported_midi_lost = pattern_.external_midi.overflows();
        const auto report_window = [&](bool last = false) {
            if (!trace) return;
            const auto now = Clock::now();
            if (!last && now - window < std::chrono::milliseconds(50)) return;
            const auto misses = queue.missing_frames();
            AudioTraceLog::Window entry{time_us(window.time_since_epoch()), time_us(now.time_since_epoch()),
                                        time_us(window_peak), window_renders, window_busy, misses - reported_misses};
            const auto underflows = queue.pulse_underflows.load(std::memory_order_relaxed);
            const auto xruns = queue.alsa_xruns.load(std::memory_order_relaxed);
            const auto midi_lost = pattern_.external_midi.overflows();
            entry.pulse_underflows = underflows - reported_underflows;
            entry.alsa_xruns = xruns - reported_xruns;
            entry.target = target_frames();
            entry.midi_ring_overflows = midi_lost - reported_midi_lost;
            reported_underflows = underflows;
            reported_xruns = xruns;
            reported_midi_lost = midi_lost;
            trace->push(entry);
            window = now;
            window_renders = window_busy = 0;
            window_peak = {};
            reported_misses = misses;
        };
        std::array<int16_t, 2 * block_frames> block{};
        std::array<int16_t, 2 * block_frames> master{};
        const auto fill = [&](uint32_t max_blocks) {
#ifdef ZEROACID_PERF_TRACE
            performance_trace::Scope fill_time(performance_trace::QueueFill);
#endif
            retry = false;
            if (adaptive) {
                const auto now = Clock::now();
                const auto current = pattern_.audio_transition();
                const auto misses = queue.missing_frames();
                if (current != transition) depth.transition(now);
                else if (misses != observed_misses) depth.late(now, AudioQueueDepth::steady_limit);
                else depth.update(now);
                transition = current;
                observed_misses = misses;
            }
            for (uint32_t i = 0; i < max_blocks; ++i) {
                const auto queued = queue.queued_for_producer();
                if (queued > target_frames() - block_frames) break;
                const auto start = measure ? Clock::now() : Clock::time_point{};
                bool capture_end = false;
                auto* recording = measure ? master.data() : nullptr;
                bool transport_playing = false;
                if (queue.trace_midi()) performance_trace::midi_notes.count = 0;
#ifdef ZEROACID_PERF_TRACE
#if defined(__linux__)
                const auto cpu_start = performance_trace::thread_cpu_us();
#endif
#endif
#ifdef ZEROACID_PERF_TRACE
                unsigned lock_miss = 0;
#endif
                const bool complete = pattern_.try_render(block.data(), block_frames, &capture_end, queue.channels, recording, &transport_playing
#ifdef ZEROACID_PERF_TRACE
                                                          , &lock_miss
#endif
                                                          );
                if (!complete) {
#ifdef ZEROACID_PERF_TRACE
                    if (queue.events) queue.events->renders.push({static_cast<uint64_t>(time_us(start.time_since_epoch())),
                                                                 performance_trace::now_us(), queued, 0, lock_miss});
#endif
                    if (trace) ++window_busy;
                    retry = true;
                    // One missed lock with two blocks still queued has time
                    // to retry. Grow when the device is approaching starvation.
                    if (adaptive && queue.queued_for_producer() < 2 * block_frames)
                        depth.late(Clock::now());
                    break;
                }
#if defined(ZEROACID_PERF_TRACE) && defined(__linux__)
                const auto cpu_us = performance_trace::thread_cpu_us() - cpu_start;
                performance_trace::value(performance_trace::RenderCpu, cpu_us);
                if (measure) {
                    const auto wall_us = static_cast<uint64_t>(time_us(Clock::now() - start));
                    performance_trace::value(performance_trace::RenderOffCpu, wall_us > cpu_us ? wall_us - cpu_us : 0);
                }
#endif
                if (transport_playing && audition_.active()) audition_.stop();
                queue.push(block.data(), recording, block_frames, capture_end);
#ifdef ZEROACID_PERF_TRACE
                if (queue.events) queue.events->renders.push({static_cast<uint64_t>(time_us(start.time_since_epoch())),
                                                             performance_trace::now_us(), queued, 1, 0});
#endif
                if (measure) {
                    const auto now = Clock::now();
                    const auto elapsed = now - start;
                    if (adaptive) {
                        if (transport_playing && !was_playing) depth.transition(now);
                        else if (elapsed > block_budget) depth.late(now, elapsed / block_budget);
                        was_playing = transport_playing;
                    }
                    render_peak = std::max(render_peak, elapsed);
                    render_total += elapsed;
                    ++rendered;
                    if (trace) {
                        ++window_renders;
                        window_peak = std::max(window_peak, elapsed);
                    }
                }
            }
            if (trace && last_target != target_frames()) {
                last_target = target_frames();
                trace->push(AudioTraceLog::Depth{time_us(Clock::now().time_since_epoch()),
                                                last_target, queue.queued_for_producer()});
            }
        };
        if (adaptive) {
            // Device start can request audio before the producer resumes.
            // Prime one extra block and let short project-lock holds clear
            // before starting the device clock.
            opening_floor = AudioQueueDepth::floor + 1;
#if !USE_DESKTOP
            // A raw PCM can request its entire device buffer during start,
            // before the producer resumes. Leave the steady floor behind it.
            if (sink.rfind("alsa:hw:", 0) == 0)
                opening_floor = std::min(AudioQueueDepth::ceiling,
                    AudioQueueDepth::floor + kDevicePeriods * kPeriodFrames / block_frames);
#endif
            const auto deadline = Clock::now() + std::chrono::milliseconds(25);
            do {
                fill(AudioQueueDepth::ceiling);
                if (queue.queued_for_producer() >= opening_floor * block_frames) break;
                pattern_.audio_wake.wait(1);
            } while (Clock::now() < deadline);
        } else fill(kQueueTargetFrames / block_frames);

        bool opened;
        {
            auto output = std::make_unique<Output>();
            bool routed = !sink.empty() && output->start(queue, sink);
            if (!routed) output = std::make_unique<Output>();
            opened = routed || output->start(queue, "");
            opening_floor = 0;
            lock.lock();
            routed_ = routed;
            route_applied_version_ = version;
            if (opened) {
                if (output->realtime_callback()) priority.raise("Audio producer", kProducerPriority);
#if defined(ZEROACID_PERF_TRACE) && defined(__linux__)
                producer_scheduling = performance_trace::current_scheduling();
#endif
                state_ = PlaybackState::Playing;
                changed_.notify_all();
                while (!quitting_ && requested_ && route_version_ == version) {
                    lock.unlock();
                    if (!output->started() && routed) {
                        priority.restore();
                        output = std::make_unique<Output>();
                        routed = false;
                        opened = output->start(queue, "");
                        if (opened && output->realtime_callback()) priority.raise("Audio producer", kProducerPriority);
#if defined(ZEROACID_PERF_TRACE) && defined(__linux__)
                        producer_scheduling = performance_trace::current_scheduling();
#endif
                    }
                    // Cap catch-up after each wake so one refill cannot
                    // monopolize the CPU. Retry quickly if still below target.
                    if (opened && output->started()) {
                        fill(adaptive ? kCatchupBlocks : kQueueTargetFrames / block_frames);
                        if (adaptive && queue.queued_for_producer() <= target_frames() - block_frames)
                            retry = true;
                    } else if (!routed) opened = false;
                    report_window();
                    lock.lock();
                    routed_ = routed;
                    if (!opened) break;
                    if (event_driven && !quitting_ && requested_ && route_version_ == version) {
                        lock.unlock();
#ifdef ZEROACID_PERF_TRACE
                        const auto waiting = queue.events ? performance_trace::now_us() : 0;
                        const bool signaled = pattern_.audio_wake.wait(retry ? 1 : 12);
                        if (queue.events) queue.events->wakes.push({waiting, performance_trace::now_us(), signaled});
#else
                        pattern_.audio_wake.wait(retry ? 1 : 12);
#endif
                        lock.lock();
                    } else if (!event_driven) changed_.wait_for(lock, std::chrono::milliseconds(3),
                                      [this,version] { return quitting_ || !requested_ || route_version_ != version; });
                }
                priority.restore();
                state_ = PlaybackState::Stopping;
            }
            if (!opened) requested_ = false;
            routed_ = false;
            lock.unlock();
        }
        report_window(true);
#ifdef ZEROACID_PERF_TRACE
        pattern_.trace_holds.store(false, std::memory_order_relaxed);
#endif
        trace.reset();
#if defined(ZEROACID_PERF_TRACE) && defined(__linux__)
        if (producer_scheduling.thread) producer_scheduling.report("audio_producer");
#endif
        if (opened) std::fprintf(stderr, "Audio queue missed %u engine frames\n", queue.missing_frames());
        if (queue.alsa_monitored) std::fprintf(stderr, "Audio ALSA PCM xruns=%u\n", queue.alsa_xruns.load());
        if (measure && rendered) {
            const auto us = [](auto value) { return std::chrono::duration<double, std::micro>(value).count(); };
            std::fprintf(stderr, "Polyphonic audio: renders=%u render_mean_us=%.2f render_max_us=%.2f callbacks=%u callback_max_us=%.2f missing_frames=%u pulse_underflows=%s\n",
                         rendered, us(render_total) / rendered, us(render_peak), queue.callbacks(), queue.callback_peak_us(),
                         queue.missing_frames(),
                         queue.pulse_monitored ? std::to_string(queue.pulse_underflows).c_str() : "unavailable");
        }
        lock.lock();
        state_ = opened ? PlaybackState::Stopped : PlaybackState::Error;
        changed_.notify_all();
    }
}

} // namespace platform
