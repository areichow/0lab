// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <thread>

namespace platform {

class WavAudition {
public:
    WavAudition();
    ~WavAudition();
    void start(const std::filesystem::path&); // UI thread
    void stop() { requested_.store(0); }
    bool active() const { return requested_.load() != 0; }
    bool failed() const { return serial_ && failed_.load() == serial_; } // UI thread
    void mix(int16_t* output, uint32_t frames, unsigned channels); // audio callback

private:
    void run();
    static constexpr uint32_t kCapacity = 16384;
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    std::array<std::array<int16_t, 2>, kCapacity> ring_{};
    std::atomic<uint32_t> read_{0}, write_{0}, generation_{0}, requested_{0}, failed_{0};
    std::mutex mutex_;
    std::condition_variable changed_;
    std::filesystem::path path_;
    uint32_t serial_ = 0;
    bool quitting_ = false;
    std::thread reader_;
};

}
