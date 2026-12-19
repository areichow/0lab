// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <cmath>

namespace model {

// Fixed master output trim calibrated from the WP 5.6c gain-staging measurements.
// 10 dB = 3.16227766..., -3 dBFS knee = 0.70794578..., -1 dBFS ceiling = 0.89125094...
constexpr float master_trim_db = 10.0f;
constexpr float master_trim_gain = 3.1622776601683795f;
constexpr float master_knee = 0.7079457843841379f;
constexpr float master_ceiling = 0.8912509381337456f;
constexpr int master_ceiling_pcm = 29205;
constexpr float master_limiter_release = 0.9998f;
constexpr int track_master_level_min = -24;
constexpr int track_master_level_max = 6;

inline float master_level_gain(int level) {
    return std::pow(10.0f, float(level) * 0.05f);
}

// The envelope tracks only excursions above the knee. Its release shapes
// over-knee peaks while quiet samples always pass through at unity.
class MasterLimiter {
public:
    void reset() { envelope_ = 0.0f; }

    // Limits left/right in place and returns the pre-limiter stereo peak.
    float process(float& left, float& right) {
        const float peak = std::max(std::abs(left), std::abs(right));
        const float over = std::max(0.0f, peak - master_knee);
        if (envelope_ > 0.0f) {
            envelope_ *= master_limiter_release;
            if (envelope_ < 1e-6f) envelope_ = 0.0f;
        }
        envelope_ = std::max(envelope_, over);
        if (over > 0.0f) {
            constexpr float span = master_ceiling - master_knee;
            const float limited_peak = master_knee + span * (over / (envelope_ + span));
            const float gain = limited_peak / peak;
            left *= gain;
            right *= gain;
        }
        return peak;
    }

private:
    float envelope_ = 0.0f;
};

} // namespace model
