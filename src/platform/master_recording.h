// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <thread>

namespace platform {

class MasterRecording {
public:
    struct Result {
        bool success;
        std::string message;
    };

    ~MasterRecording();
    bool start(); // UI thread only
    void stop();
    bool active() const;
    bool ready() const { return state_.load() == State::Active; }
    uint32_t generation() const { return generation_.load(); }
    void capture(const int16_t* samples, uint32_t frames); // playback callback only
    std::optional<Result> take_result();
    void finish(); // after playback has closed

private:
    enum class State : uint32_t { Idle, Opening, Active };
    static constexpr uint32_t kCapacity = 65536;
    static_assert(std::atomic<uint32_t>::is_always_lock_free &&
                  std::atomic<State>::is_always_lock_free &&
                  std::atomic<bool>::is_always_lock_free);

    void write_file();
    std::array<int16_t, kCapacity> queue_{};
    std::atomic<uint32_t> write_{0};
    std::atomic<uint32_t> read_{0};
    std::atomic<uint32_t> generation_{0};
    std::atomic<State> state_{State::Idle};
    std::atomic<bool> in_callback_{false};
    std::atomic<bool> overflow_{false};
    std::atomic<bool> finished_{false};
    std::optional<Result> result_;
    std::thread writer_;
};

} // namespace platform
