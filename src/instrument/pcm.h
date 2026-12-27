// SPDX-License-Identifier: MIT
#pragma once
#include "catalog.h"
#include <array>
#include <memory>
#include <string>
#include <vector>
#include <atomic>

namespace instrument {
// Stable per-lane parameter order. Adjacent envelope pairs use offsets
// 0 and 1 for the amplitude and filter envelopes, respectively.
enum PcmControl {
    Wav, Pan, Start, Coarse, End, Fine, Level, Hold,
    Attack, FilterAttack, Decay, FilterDecay, Sustain, FilterSustain, Release, FilterRelease,
    Filter, FilterHold, Cutoff, Drive, Resonance, Crush, Amount, Mix,
    Trigger, Mode, Duration
};
static_assert(Duration + 1 == PCM_STRIDE);
enum PcmLfoControl { LfoDest = 0, LfoWave = 2, LfoDepth = 4, LfoFrequency = 6 };
static_assert(LfoFrequency + 2 == PCM_LFO_STRIDE);
constexpr int pcm_lfo_index(int lane, int lfo) {
    return PCM_LFO_BASE + lane * PCM_LFO_STRIDE + lfo;
}
struct PcmBuffer {
    std::vector<float> stereo;
    double rate = 0;
    std::string key;
    std::shared_ptr<const std::string> original;
};
struct PcmPad {
    std::string path;
    std::string name;
    int choke = 0; // Off or one of 16 groups in this kit.
    uint64_t start = 0, end = 0, frames = 0;
    unsigned rate = 0;
    bool stretch = false, gated = false;
    int duration = 100;
    std::shared_ptr<const PcmBuffer> audio;
    std::shared_ptr<const std::string> original;
};
struct PcmKit {
    std::array<PcmPad, PCM_PADS> pads;
    bool portable = false;
};
using PcmState = std::shared_ptr<const PcmKit>;
inline int pcm_ms(int value) {
    return value <= 100 ? value : 100 + (value - 100) * (value - 100);
}
}
