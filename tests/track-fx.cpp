// SPDX-License-Identifier: MIT
#include "../src/instrument/track_fx.h"
#include "../src/model/polyphonic/musical_time.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>

using namespace instrument;
using Block = std::array<float, PHRASE_BLOCK>;

static FxSlotConfig internal(InternalFxId id) {
    FxSlotConfig config;
    config.kind = FxKind::Internal;
    config.internal_id = id;
    return config;
}

static void process(TrackFxRack& rack, Block& left, Block& right, int block = 0) {
    rack.process(left.data(), right.data(), uint64_t(block) * PHRASE_BLOCK, 0, true, 120.f);
}

static void built_ins() {
    constexpr InternalFxId ids[] = {InternalFxId::DriveSaturator, InternalFxId::JunoChorus, InternalFxId::TapeDelay,
        InternalFxId::PlateReverb, InternalFxId::SvfFilter, InternalFxId::Compressor, InternalFxId::BitcrushEq};
    TrackFxRack rack;
    std::string error;
    assert(!rack.enabled() && rack.delay_bytes(0) == 0);
    for (auto id : ids) {
        auto config = internal(id);
        const auto* descriptor = internal_fx(id);
        assert(descriptor && descriptor->count <= kFxMaxParams);
        if (id == InternalFxId::TapeDelay) config.params = {9, 60, 12000, 0, 1, 100, 20};
        assert(rack.configure(0, config, error));
        assert(config.params.size() == descriptor->count);
        const bool stereo = id == InternalFxId::JunoChorus || id == InternalFxId::TapeDelay || id == InternalFxId::PlateReverb;
        assert((rack.delay_bytes(0) > 0) == stereo);
        float peak = 0, difference = 0, spread = 0;
        for (int block = 0; block < 32; ++block) {
            Block dry{};
            if (block < 6) for (unsigned i = 0; i < dry.size(); ++i)
                dry[i] = .7f * std::sin(.17f * (block * PHRASE_BLOCK + i));
            auto left = dry, right = dry;
            process(rack, left, right, block);
            for (unsigned i = 0; i < dry.size(); ++i) {
                assert(std::isfinite(left[i]) && std::isfinite(right[i]));
                peak = std::max(peak, std::abs(left[i]));
                difference = std::max(difference, std::abs(left[i] - dry[i]));
                spread = std::max(spread, std::abs(left[i] - right[i]));
            }
        }
        assert(peak > .01f && difference > .01f);
        if (stereo) assert(spread > .01f);
        rack.bypass(0, true);
        Block dry{};
        dry[0] = -.0f;
        dry[17] = .625f;
        auto left = dry, right = dry;
        for (int i = 0; i < 70; ++i) process(rack, left, right);
        assert(!rack.enabled() && !rack.asleep(0));
        assert(!std::memcmp(left.data(), dry.data(), sizeof dry));
        assert(!std::memcmp(right.data(), dry.data(), sizeof dry));
        FxSlotConfig empty;
        assert(rack.configure(0, empty, error));
        assert(rack.delay_bytes(0) == 0);
    }
}

static void gate() {
    TrackFxRack rack;
    std::string error;
    auto config = internal(InternalFxId::DriveSaturator);
    assert(rack.configure(0, config, error));
    Block left{}, right{};
    left[0] = right[0] = .01f;
    process(rack, left, right);
    for (int i = 0; i < 63; ++i) {
        left.fill(0);
        right.fill(0);
        process(rack, left, right);
        assert(!rack.asleep(0));
    }
    left.fill(0);
    right.fill(0);
    process(rack, left, right);
    assert(rack.asleep(0));
    left[0] = right[0] = 1.e-6f;
    process(rack, left, right);
    assert(rack.asleep(0) && left[0] == 1.e-6f && right[0] == 1.e-6f);
    rack.parameter(0, 0, 28);
    assert(!rack.asleep(0));
    for (int i = 0; i < 64; ++i) {
        left.fill(0);
        right.fill(0);
        process(rack, left, right);
    }
    assert(rack.asleep(0));
    left[0] = right[0] = .25f;
    process(rack, left, right);
    assert(!rack.asleep(0) && left[0] != .25f && right[0] != .25f);

    // A two-second echo must survive a gap longer than the idle threshold.
    config = internal(InternalFxId::TapeDelay);
    config.params = {9, 70, 12000, 0, 1, 100, 2000};
    assert(rack.configure(0, config, error));
    float first_echo = 0, second_echo = 0;
    for (int block = 0; block < 725; ++block) {
        left.fill(0);
        right.fill(0);
        if (block == 0) left[0] = right[0] = 1;
        process(rack, left, right, block);
        if (block >= 344 && block < 350) first_echo = std::max(first_echo, *std::max_element(left.begin(), left.end()));
        if (block >= 689) second_echo = std::max(second_echo, *std::max_element(right.begin(), right.end()));
    }
    assert(first_echo > .1f && second_echo > .1f);
}

int main() {
    built_ins();
    gate();
    std::cout << "Seven stereo effects, bit-identical bypass, buffer lifetime and 64-block tail gate passed\n";
}
