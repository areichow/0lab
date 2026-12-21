// SPDX-License-Identifier: MIT
#include "wav_audition.h"

#include "wav_take.h"
#include "audio_constants.h"
#include <algorithm>
#include <chrono>
#include <fstream>

namespace platform {

WavAudition::WavAudition() : reader_([this] { run(); }) {}

WavAudition::~WavAudition() {
    {
        std::lock_guard lock(mutex_);
        quitting_ = true;
        stop();
    }
    changed_.notify_one();
    reader_.join();
}

void WavAudition::start(const std::filesystem::path& path) {
    std::lock_guard lock(mutex_);
    path_ = path;
    if (++serial_ == 0) ++serial_;
    failed_.store(0);
    requested_.store(serial_);
    changed_.notify_one();
}

void WavAudition::mix(int16_t* output, uint32_t frames, unsigned channels) {
    const auto read = read_.load(std::memory_order_relaxed);
    const auto write = write_.load(std::memory_order_acquire);
    const auto generation = generation_.load(std::memory_order_relaxed);
    if (generation != requested_.load(std::memory_order_acquire)) {
        read_.store(write, std::memory_order_release);
        return;
    }
    const auto count = std::min(frames, write - read);
    for (uint32_t frame = 0; frame < count; ++frame) {
        if (generation != requested_.load(std::memory_order_relaxed)) break;
        const auto& pcm = ring_[(read + frame) % kCapacity];
        for (unsigned channel = 0; channel < channels; ++channel) {
            const int sample = channels == 2 ? pcm[channel] : (int(pcm[0]) + pcm[1]) / 2;
            auto& out = output[frame * channels + channel];
            out = int16_t(std::clamp(int(out) + sample, -32768, 32767));
        }
    }
    read_.store(read + count, std::memory_order_release);
}

void WavAudition::run() {
    using namespace std::chrono_literals;
    std::unique_lock lock(mutex_);
    while (!quitting_) {
        changed_.wait(lock, [this] { return quitting_ || active(); });
        if (quitting_) break;
        const auto id = requested_.load();
        if (!id) continue;
        const auto path = path_;
        lock.unlock();

        std::ifstream file(path, std::ios::binary);
        const auto take = model::read_wav_take(file);
        bool error = !take || take->rate != model::kAudioSampleRate;
        if (!error) {
            auto write = write_.load(std::memory_order_relaxed);
            const auto pause = [] { std::this_thread::sleep_for(2ms); };
            // The callback discards slots from the previous generation before we reuse them.
            while (id == requested_.load() && write != read_.load(std::memory_order_acquire)) pause();
            generation_.store(id, std::memory_order_relaxed);
            uint32_t remaining = take->frames;
            const unsigned stride = 2 * take->channels;
            std::array<unsigned char, 4096> bytes{};
            while (remaining && id == requested_.load()) {
                const auto room = kCapacity - (write - read_.load(std::memory_order_acquire));
                const auto count = std::min({room, remaining, uint32_t(bytes.size() / stride)});
                if (!count) { pause(); continue; }
                if (!file.read(reinterpret_cast<char*>(bytes.data()), count * stride)) {
                    error = true;
                    break;
                }
                const auto sample = [&](unsigned offset) {
                    const int word = bytes[offset] | (int(bytes[offset + 1]) << 8);
                    return int16_t(word < 32768 ? word : word - 65536);
                };
                for (uint32_t i = 0; i < count; ++i) {
                    auto& out = ring_[(write + i) % kCapacity];
                    out[0] = sample(i * stride);
                    out[1] = take->channels == 1 ? out[0] : sample(i * stride + 2);
                }
                remaining -= count;
                write += count;
                write_.store(write, std::memory_order_release);
            }
            while (!error && id == requested_.load() && write != read_.load(std::memory_order_acquire)) pause();
        }
        file.close();
        auto expected = id;
        if (requested_.compare_exchange_strong(expected, 0) && error) failed_.store(id);
        lock.lock();
    }
}

}
