// SPDX-License-Identifier: MIT
#include "master_recording.h"
#include "performance_trace.h"

#include "data_home.h"
#include "wav_pcm.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <utility>

namespace platform {
namespace fs = std::filesystem;
using namespace std::chrono_literals;

MasterRecording::~MasterRecording() { finish(); }

bool MasterRecording::start(unsigned channels) {
    if (writer_.joinable() || (channels != 1 && channels != 2)) return false;
    channels_ = channels;
    read_.store(0, std::memory_order_relaxed);
    write_.store(0, std::memory_order_relaxed);
    overflow_.store(false, std::memory_order_relaxed);
    finished_.store(false, std::memory_order_relaxed);
    if (++generation_ == 0) ++generation_;
    state_.store(State::Opening);
    try {
        writer_ = std::thread([this, channels] {
            write_file(channels);
            finished_.store(true, std::memory_order_release);
        });
    } catch (const std::system_error&) {
        stop();
        return false;
    }
    return true;
}

void MasterRecording::stop() { state_.store(State::Idle); }

bool MasterRecording::active() const { return state_.load() != State::Idle; }

void MasterRecording::capture(const int16_t* samples, uint32_t frames, unsigned channels) {
    if (state_.load() != State::Active) return;
    in_callback_.store(true);
    if (state_.load() == State::Active && channels_ == channels) {
        const uint32_t write = write_.load(std::memory_order_relaxed);
        const uint32_t used = write - read_.load(std::memory_order_acquire);
#ifdef ZEROACID_PERF_TRACE
        performance_trace::value(performance_trace::RecorderDepth, used + frames);
#endif
        if (frames > kCapacity - used) {
#ifdef ZEROACID_PERF_TRACE
            ++performance_trace::samples.recorder_overflows;
#endif
            overflow_.store(true, std::memory_order_release);
            stop();
        } else {
            const uint32_t index = write % kCapacity;
            const uint32_t first = std::min(frames, kCapacity - index);
            std::copy_n(samples, first * channels, queue_.data() + index * channels);
            std::copy_n(samples + first * channels, (frames - first) * channels, queue_.data());
            write_.store(write + frames, std::memory_order_release);
        }
    }
    in_callback_.store(false);
}

std::optional<MasterRecording::Result> MasterRecording::take_result() {
    if (!finished_.exchange(false, std::memory_order_acquire)) return {};
    if (writer_.joinable()) writer_.join();
    return std::exchange(result_, {});
}

void MasterRecording::finish() {
    stop();
    if (writer_.joinable()) writer_.join();
}

void MasterRecording::write_file(unsigned channels) {
    const auto frame_bytes = 2 * channels;
    const auto root = model::data_home();
    const auto folder = root / "recordings";
    std::error_code error;
    if (!root.empty()) fs::create_directories(folder, error);
    FILE* file = nullptr;
    fs::path path;
    if (!root.empty() && !error) {
        const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        const auto stem = "zeroacid-" + std::to_string(seconds);
        for (unsigned suffix = 0; suffix < 1000; ++suffix) {
            path = folder / (stem + (suffix ? "-" + std::to_string(suffix) : "") + ".wav");
            file = std::fopen(path.string().c_str(), "wbx");
            if (file || errno != EEXIST) break;
        }
    }
    if (!file) {
        stop();
        result_ = Result{false, "Cannot open recordings folder"};
        return;
    }

    const auto write_header = [&](uint32_t frames) {
        const auto header = model::pcm_header(frames, channels);
        return std::fwrite(header.data(), 1, header.size(), file) == header.size();
    };
    bool ok = write_header(0);
    auto opening = State::Opening;
    const bool started = ok && state_.compare_exchange_strong(opening, State::Active);
    uint32_t frames = 0;
    std::array<unsigned char, 8192> bytes{};
    while (started && ok && !overflow_.load(std::memory_order_acquire)) {
        // Check the stop gate before reading the queue. A callback that saw
        // Active either publishes its frames before clearing the flag or is
        // still in flight and keeps this writer alive.
        const bool closed = state_.load() == State::Idle && !in_callback_.load();
        const uint32_t read = read_.load(std::memory_order_relaxed);
        const uint32_t count = std::min(write_.load(std::memory_order_acquire) - read,
                                       static_cast<uint32_t>(bytes.size() / frame_bytes));
        if (!count) {
            if (closed) break;
            std::this_thread::sleep_for(5ms);
            continue;
        }
        if (count > model::max_wav_frames(channels) - frames) {
            ok = false;
            break;
        }
        for (uint32_t i = 0; i < count * channels; ++i) {
            const auto sample = static_cast<uint16_t>(queue_[(read * channels + i) % (kCapacity * channels)]);
            bytes[2 * i] = static_cast<unsigned char>(sample);
            bytes[2 * i + 1] = static_cast<unsigned char>(sample >> 8);
        }
        ok = std::fwrite(bytes.data(), frame_bytes, count, file) == count;
        frames += count;
        read_.store(read + count, std::memory_order_release);
    }

    stop();
    while (in_callback_.load()) std::this_thread::sleep_for(1ms);
    const bool overflow = overflow_.load(std::memory_order_acquire);
    if (ok && !overflow && frames) ok = std::fseek(file, 0, SEEK_SET) == 0 && write_header(frames);
    if (std::fclose(file) != 0) ok = false;
    if (!ok || overflow || !frames) fs::remove(path, error);

    if (overflow) result_ = Result{false, "Recording queue full. Take failed"};
    else if (!ok) result_ = Result{false, "Recording write failed. Check disk"};
    else if (!frames) result_ = Result{false, "No audio recorded"};
    else result_ = Result{true, "Recorded " + path.filename().string()};
}

} // namespace platform
