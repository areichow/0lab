// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>

namespace platform {

// The producer owns the target. Shrinking defers renders until the consumer
// reaches the new target, leaving already published PCM and its timeline intact.
class AudioQueueDepth {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr uint32_t floor = 2;
    static constexpr uint32_t ceiling = 9;
    static constexpr uint32_t steady_limit = ceiling - 1;

    explicit AudioQueueDepth(Clock::time_point now) : decay_after_(now + quiet) {}

    uint32_t blocks() const { return blocks_; }

    void transition(Clock::time_point now) {
        blocks_ = ceiling;
        decay_after_ = now + quiet;
    }

    void late(Clock::time_point now, uint32_t extra = 1) {
        if (blocks_ < steady_limit) blocks_ = std::min(blocks_ + extra, steady_limit);
        decay_after_ = now + quiet;
    }

    void update(Clock::time_point now) {
        if (blocks_ > floor && now >= decay_after_) {
            --blocks_;
            decay_after_ = now + quiet;
        }
    }

private:
    static constexpr auto quiet = std::chrono::seconds(1);
    uint32_t blocks_ = floor;
    Clock::time_point decay_after_;
};

} // namespace platform
