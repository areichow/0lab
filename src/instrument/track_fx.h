// SPDX-License-Identifier: MIT
#pragma once
#include "lv2_host.h"
#include <array>

namespace instrument {

constexpr int kTrackFxSlots = 4;
constexpr int kFxMaxParams = 16;

enum class FxKind : uint8_t { None, Internal, Lv2Effect };
enum class InternalFxId : uint8_t { None, DriveSaturator, JunoChorus, TapeDelay, PlateReverb, SvfFilter, Compressor, BitcrushEq };

struct FxParamDescriptor {
    const char* name;
    const char* unit;
    float minimum, maximum, initial;
    bool integer = false, toggle = false, logarithmic = false;
    const char* const* choices = nullptr;

    float clamp(float) const;
    float adjust(float, int steps) const;
    std::string format(float) const;
};

struct InternalFxDescriptor {
    const char* name;
    const FxParamDescriptor* parameters;
    unsigned count;
};
const InternalFxDescriptor* internal_fx(InternalFxId);

struct FxSlotConfig {
    FxKind kind = FxKind::None;
    InternalFxId internal_id = InternalFxId::None;
    std::string lv2_uri;
    bool bypassed = false;
    std::vector<float> params;
    Lv2State lv2_state;
    bool operator==(const FxSlotConfig& rhs) const {
        return kind == rhs.kind && internal_id == rhs.internal_id && lv2_uri == rhs.lv2_uri &&
            bypassed == rhs.bypassed && params == rhs.params && lv2_state == rhs.lv2_state;
    }
};

class TrackFxRack {
public:
    TrackFxRack();
    ~TrackFxRack();
    TrackFxRack(TrackFxRack&&) noexcept;
    TrackFxRack& operator=(TrackFxRack&&) noexcept;

    // Prepare or replace a slot away from the render path.
    bool configure(int slot, FxSlotConfig&, std::string& error);
    void exchange_slot(int slot, TrackFxRack& prepared);
    std::shared_ptr<Lv2Instance> state_source(int slot) const;
    void bypass(int slot, bool);
    void move(int from, int to);
    void parameter(int slot, int param, float value);
    bool available(int slot) const;
    bool enabled() const { return enabled_ != 0; }
    void process(float* left, float* right, uint64_t frame, double beat, bool playing, float bpm);
    size_t delay_bytes(int slot) const;
    bool asleep(int slot) const;
    const Lv2Parameter* lv2_parameter(int slot, int param) const;
    bool capture_state(int slot, Lv2State&, std::string& error);

private:
    struct Slot;
    std::array<std::unique_ptr<Slot>, kTrackFxSlots> slots_{};
    unsigned enabled_ = 0;
    void count_enabled();
};
}
