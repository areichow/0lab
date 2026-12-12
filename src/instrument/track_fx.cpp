// SPDX-License-Identifier: MIT
#include "track_fx.h"
#include "../model/polyphonic/musical_time.h"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>

namespace instrument {
namespace {
constexpr float rate = 44100.f;
constexpr float pi = 3.14159265358979323846f;
constexpr float silence = 6.3e-5f;
constexpr unsigned idle_blocks = 64;

constexpr const char* chorus_modes[] = {"I", "II", "I+II"};
constexpr const char* divisions[] = {"1/16", "1/8T", "1/8", "1/8D", "1/4T", "1/4", "1/4D", "1/2", "1/1", "Free"};
constexpr float beats[] = {.25f, 1.f/3, .5f, .75f, 2.f/3, 1, 1.5f, 2, 4};
constexpr const char* filters[] = {"LP12", "HP12", "BP12", "Notch"};
constexpr FxParamDescriptor drive[] = {
    {"Drive", " dB", 0, 36, 12}, {"Tone", " Hz", 200, 18000, 6500, false, false, true},
    {"Bias", "", -.5f, .5f, .1f}, {"Mix", "%", 0, 100, 70}, {"Output", " dB", -24, 12, -3}
};
constexpr FxParamDescriptor chorus[] = {
    {"Mode", "", 0, 2, 0, true, false, false, chorus_modes}, {"Rate", " Hz", .1f, 8, .6f},
    {"Depth", "%", 0, 100, 65}, {"Mix", "%", 0, 100, 50}
};
constexpr FxParamDescriptor delay[] = {
    {"Division", "", 0, 9, 5, true, false, false, divisions}, {"Feedback", "%", 0, 95, 40},
    {"High cut", " Hz", 200, 18000, 4500, false, false, true}, {"Wow", "%", 0, 100, 15},
    {"Ping-pong", "", 0, 1, 0, false, true}, {"Mix", "%", 0, 100, 40}, {"Free time", " ms", 1, 2000, 350}
};
constexpr FxParamDescriptor plate[] = {
    {"Decay", " s", .1f, 8, 2}, {"Pre-delay", " ms", 0, 150, 20},
    {"Damping", " Hz", 500, 18000, 6000, false, false, true}, {"Width", "%", 0, 100, 100},
    {"Mix", "%", 0, 100, 35}
};
constexpr FxParamDescriptor filter[] = {
    {"Type", "", 0, 3, 0, true, false, false, filters},
    {"Cutoff", " Hz", 20, 18000, 1800, false, false, true}, {"Resonance", " Q", .5f, 16, .707f},
    {"Pre-drive", " dB", 0, 24, 0}, {"Mix", "%", 0, 100, 100}
};
constexpr FxParamDescriptor compressor[] = {
    {"Threshold", " dB", -60, 0, -18}, {"Ratio", ":1", 1, 20, 4},
    {"Attack", " ms", .1f, 150, 8}, {"Release", " ms", 5, 1000, 100},
    {"Makeup", " dB", 0, 24, 0}, {"Mix", "%", 0, 100, 100}
};
constexpr FxParamDescriptor bitcrush[] = {
    {"Bits", "", 4, 16, 8, true}, {"Rate divider", "", 1, 32, 4, true},
    {"Tilt", " dB", -12, 12, 3}, {"Mix", "%", 0, 100, 100}
};
template<size_t N>
constexpr InternalFxDescriptor describe(const char* name, const FxParamDescriptor (&params)[N]) {
    return {name, params, N};
}
constexpr InternalFxDescriptor effects[] = {
    describe("Drive Saturator", drive), describe("Juno Chorus", chorus), describe("Tape Delay", delay),
    describe("Plate Reverb", plate), describe("SVF Filter", filter), describe("Compressor", compressor),
    describe("Bitcrush EQ", bitcrush)
};
float gain(float db) { return std::pow(10.f, db * .05f); }
float lowpass(float hz) { return 1.f - std::exp(-2.f * pi * hz / rate); }
float smooth(float input, float& state, float amount) {
    state += amount * (input - state);
    return state;
}
float mix(float dry, float wet, float amount) { return dry + amount * (wet - dry); }
float peak(const float* left, const float* right) {
    float value = 0;
    for (int i = 0; i < PHRASE_BLOCK; ++i)
        value = std::max(value, std::max(std::abs(left[i]), std::abs(right[i])));
    return value;
}

struct DelayLine {
    std::vector<float> samples;
    unsigned write = 0;
    float read(float distance) const {
        const auto whole = unsigned(distance);
        const auto size = samples.size();
        const auto index = write >= whole ? write - whole : write + size - whole;
        const auto previous = index ? index - 1 : size - 1;
        return mix(samples[index], samples[previous], distance - whole);
    }
    float oldest() const { return samples[write]; }
    void push(float value) {
        samples[write] = value;
        if (++write == samples.size()) write = 0;
    }
};
}

float FxParamDescriptor::clamp(float value) const {
    value = std::clamp(std::isfinite(value) ? value : initial, minimum, maximum);
    return integer || toggle || choices ? std::round(value) : value;
}
float FxParamDescriptor::adjust(float value, int steps) const {
    value = clamp(value);
    if (integer || toggle || choices) return clamp(value + steps);
    if (logarithmic) return clamp(value * std::pow(maximum / minimum, steps * .01f));
    return clamp(value + (maximum - minimum) * steps * .01f);
}
std::string FxParamDescriptor::format(float value) const {
    value = clamp(value);
    if (choices) return choices[int(value - minimum)];
    if (toggle) return value ? "On" : "Off";
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(4) << value << unit;
    return out.str();
}
const InternalFxDescriptor* internal_fx(InternalFxId id) {
    const unsigned index = unsigned(id) - 1;
    return index < std::size(effects) ? &effects[index] : nullptr;
}

struct TrackFxRack::Slot {
    InternalFxId id = InternalFxId::None;
    bool bypassed = false;
    unsigned quiet = 0, latency = 0;
    std::array<float, kFxMaxParams> target{}, values{};
    std::array<DelayLine, 6> lines;
    std::array<float, 4> low{}, integrator{};
    std::array<float, 2> held{};
    float phase = 0, envelope = 0;
    int decimation = 0;
    std::shared_ptr<Lv2Instance> plugin;

    void allocate() {
        switch (id) {
            case InternalFxId::JunoChorus:
                for (int i = 0; i < 2; ++i) lines[i].samples.resize(1200);
                break;
            case InternalFxId::TapeDelay:
                for (int i = 0; i < 2; ++i) lines[i].samples.resize(unsigned(2 * rate) + 2);
                break;
            case InternalFxId::PlateReverb:
                for (int i = 0; i < 2; ++i) lines[i].samples.resize(unsigned(.15f * rate) + 2);
                for (int i = 0; i < 4; ++i)
                    lines[i + 2].samples.resize(std::array<unsigned, 4>{1277, 1601, 1867, 2131}[i]);
                break;
            default: break;
        }
    }
    float lfo(float hz) {
        phase += hz / rate;
        if (phase >= 1) phase -= 1;
        return std::sin(2 * pi * phase);
    }
    void run(float* left, float* right, const Lv2Position& time, bool input) {
        if (plugin) { plugin->run_effect(left, right, time); return; }
        const auto* info = internal_fx(id);
        for (unsigned i = 0; i < info->count; ++i) {
            const auto& p = info->parameters[i];
            if (p.integer || p.toggle || p.choices) values[i] = target[i];
            else values[i] += .35f * (target[i] - values[i]);
        }
        const auto& p = values;
        float* channels[] = {left, right};
        switch (id) {
            case InternalFxId::DriveSaturator: {
                const float amount = gain(p[0]), tone = lowpass(p[1]), bias = std::tanh(p[2]), trim = gain(p[4]);
                for (int c = 0; c < 2; ++c) for (int i = 0; i < PHRASE_BLOCK; ++i) {
                    auto& sample = channels[c][i];
                    const float shaped = std::tanh(sample * amount + p[2]) - bias;
                    sample = trim * mix(sample, smooth(shaped, low[c], tone), p[3] * .01f);
                }
                break;
            }
            case InternalFxId::JunoChorus: {
                const int mode = int(p[0]);
                const float hz = p[1] * (mode == 0 ? 1.f : mode == 1 ? 1.8f : 2.6f);
                for (int i = 0; i < PHRASE_BLOCK; ++i) {
                    const float modulation = lfo(hz) * p[2] * 2.4f;
                    for (int c = 0; c < 2; ++c) {
                        auto& sample = channels[c][i];
                        const float wet = lines[c].read(330.f + c * 39.f + (c ? -modulation : modulation));
                        lines[c].push(sample);
                        sample = mix(sample, wet, p[3] * .01f);
                    }
                }
                break;
            }
            case InternalFxId::TapeDelay: {
                const int division = int(p[0]);
                const float delay_frames = std::clamp(division == 9 ? p[6] * rate / 1000 :
                    beats[division] * 60 * rate / std::max(1.f, time.bpm), 1.f, 2 * rate);
                if (input) latency = std::max(latency, unsigned(delay_frames + 50));
                const float cut = lowpass(p[2]), feedback = p[1] * .01f;
                const bool ping_pong = p[4] != 0;
                float feedback_peak = 0;
                for (int i = 0; i < PHRASE_BLOCK; ++i) {
                    const auto offset = std::clamp(delay_frames + lfo(.7f) * p[3] * .45f, 1.f, 2 * rate);
                    const float wet_l = smooth(lines[0].read(offset), low[0], cut);
                    const float wet_r = smooth(lines[1].read(offset), low[1], cut);
                    feedback_peak = std::max(feedback_peak, std::max(std::abs(wet_l), std::abs(wet_r)));
                    lines[0].push(left[i] + feedback * (ping_pong ? wet_r : wet_l));
                    lines[1].push((ping_pong ? .5f * (right[i] - left[i]) : right[i]) + feedback * (ping_pong ? wet_l : wet_r));
                    left[i] = mix(left[i], wet_l, p[5] * .01f);
                    right[i] = mix(right[i], wet_r, p[5] * .01f);
                }
                // A long feedback echo can recur after more than 64 quiet blocks.
                if (feedback * feedback_peak >= silence)
                    latency = std::max(latency, unsigned(delay_frames + 50));
                break;
            }
            case InternalFxId::PlateReverb: {
                const float pre = p[1] * rate / 1000, cut = lowpass(p[2]);
                const float width = p[3] * .01f, wet_mix = p[4] * .01f;
                float feedback[4];
                for (int c = 0; c < 4; ++c) feedback[c] = std::pow(.001f, lines[c + 2].samples.size() / (p[0] * rate));
                for (int i = 0; i < PHRASE_BLOCK; ++i) {
                    const float a = pre < 1 ? left[i] : lines[0].read(pre);
                    const float b = pre < 1 ? right[i] : lines[1].read(pre);
                    lines[0].push(left[i]);
                    lines[1].push(right[i]);
                    float tank[4], sum = 0;
                    for (int c = 0; c < 4; ++c) {
                        tank[c] = smooth(lines[c + 2].oldest(), low[c], cut);
                        sum += tank[c];
                    }
                    for (int c = 0; c < 4; ++c)
                        lines[c + 2].push(.25f * (c % 2 ? b : a) + feedback[c] * (tank[c] - .5f * sum));
                    const float mid = .5f * (tank[0] + tank[1] - tank[2] - tank[3]);
                    const float side = .5f * (tank[0] - tank[1] + tank[2] - tank[3]) * width;
                    left[i] = mix(left[i], mid + side, wet_mix);
                    right[i] = mix(right[i], mid - side, wet_mix);
                }
                break;
            }
            case InternalFxId::SvfFilter: {
                const float g = std::tan(pi * p[1] / rate), k = 1 / p[2], a = 1 / (1 + g * (g + k));
                const float drive_gain = gain(p[3]);
                for (int c = 0; c < 2; ++c) for (int i = 0; i < PHRASE_BLOCK; ++i) {
                    auto& sample = channels[c][i];
                    const float driven = p[3] > 0 ? std::tanh(sample * drive_gain) : sample;
                    const float band = a * (integrator[c] + g * (driven - low[c]));
                    const float lowpass = low[c] + g * band;
                    const float high = driven - k * band - lowpass;
                    integrator[c] = 2 * band - integrator[c];
                    low[c] = 2 * lowpass - low[c];
                    const float outputs[] = {lowpass, high, band, lowpass + high};
                    sample = mix(sample, outputs[int(p[0])], p[4] * .01f);
                }
                break;
            }
            case InternalFxId::Compressor: {
                const float attack = 1 - std::exp(-1000 / (p[2] * rate));
                const float release = 1 - std::exp(-1000 / (p[3] * rate));
                const float makeup = gain(p[4]), threshold = gain(p[0]), exponent = 1 / p[1] - 1;
                for (int i = 0; i < PHRASE_BLOCK; ++i) {
                    const float amplitude = std::max(std::abs(left[i]), std::abs(right[i]));
                    smooth(amplitude, envelope, amplitude > envelope ? attack : release);
                    const float reduction = envelope > threshold ? std::pow(envelope / threshold, exponent) : 1.f;
                    const float level = mix(1, makeup * reduction, p[5] * .01f);
                    left[i] *= level;
                    right[i] *= level;
                }
                break;
            }
            case InternalFxId::BitcrushEq: {
                const float steps = float(1U << (int(p[0]) - 1));
                const float pivot = lowpass(1000), bass = gain(-p[2]), treble = gain(p[2]);
                for (int i = 0; i < PHRASE_BLOCK; ++i) {
                    for (int c = 0; c < 2; ++c) {
                        auto& sample = channels[c][i];
                        if (!decimation) held[c] = std::round(sample * steps) / steps;
                        const float bottom = smooth(held[c], low[c], pivot);
                        sample = mix(sample, bottom * bass + (held[c] - bottom) * treble, p[3] * .01f);
                    }
                    if (++decimation >= int(p[1])) decimation = 0;
                }
                break;
            }
            default: break;
        }
    }
};

TrackFxRack::TrackFxRack() = default;
TrackFxRack::~TrackFxRack() = default;
TrackFxRack::TrackFxRack(TrackFxRack&& other) noexcept { *this = std::move(other); }
TrackFxRack& TrackFxRack::operator=(TrackFxRack&& other) noexcept {
    if (this != &other) {
        slots_ = std::move(other.slots_);
        enabled_ = other.enabled_;
        other.enabled_ = 0;
    }
    return *this;
}

bool TrackFxRack::configure(int index, FxSlotConfig& config, std::string& error) {
    if (unsigned(index) >= kTrackFxSlots) return false;
    error.clear();
    std::unique_ptr<Slot> slot;
    if (config.kind != FxKind::None) {
        slot = std::make_unique<Slot>();
        slot->bypassed = config.bypassed;
        if (config.kind == FxKind::Internal) {
            const auto* info = internal_fx(config.internal_id);
            if (!info) { error = "Unknown internal effect"; return false; }
            slot->id = config.internal_id;
            const auto supplied = config.params.size();
            config.params.resize(info->count);
            for (unsigned i = 0; i < info->count; ++i) {
                const auto& p = info->parameters[i];
                config.params[i] = i < supplied ? p.clamp(config.params[i]) : p.initial;
                slot->target[i] = slot->values[i] = config.params[i];
            }
            slot->allocate();
        } else if (config.kind == FxKind::Lv2Effect) {
            const auto* info = lv2_plugin(config.lv2_uri);
            if (!info || !info->is_effect) { error = "LV2 effect unavailable"; return false; }
            slot->plugin = make_lv2(config.lv2_uri, error);
            if (!slot->plugin || !slot->plugin->restore(config.lv2_state, error)) return false;
            const auto supplied = config.params.size();
            config.params.resize(std::min<size_t>(kFxMaxParams, info->parameters.size()));
            for (unsigned i = 0; i < config.params.size(); ++i) {
                const auto& p = info->parameters[i];
                config.params[i] = i < supplied ? p.clamp(config.params[i]) : p.initial;
                slot->plugin->control(i, config.params[i]);
                slot->target[i] = config.params[i];
            }
        } else return false;
    }
    slots_[index] = std::move(slot);
    count_enabled();
    return true;
}
void TrackFxRack::exchange_slot(int index, TrackFxRack& prepared) {
    slots_[index].swap(prepared.slots_[index]);
    count_enabled();
    prepared.count_enabled();
}

std::shared_ptr<Lv2Instance> TrackFxRack::state_source(int index) const {
    const auto& slot = slots_[index];
    if (slot && slot->plugin && slot->plugin->plugin().state && !slot->plugin->failed()) return slot->plugin;
    return {};
}

void TrackFxRack::count_enabled() {
    enabled_ = std::count_if(slots_.begin(), slots_.end(), [](const auto& slot) { return slot && !slot->bypassed; });
}
void TrackFxRack::bypass(int index, bool bypassed) {
    if (unsigned(index) >= kTrackFxSlots) return;
    if (auto& slot = slots_[index]) {
        slot->bypassed = bypassed;
        if (!bypassed) slot->quiet = 0;
    }
    count_enabled();
}
void TrackFxRack::move(int from, int to) {
    if (unsigned(from) >= kTrackFxSlots || unsigned(to) >= kTrackFxSlots || from == to) return;
    auto slot = std::move(slots_[from]);
    if (from < to) std::move(slots_.begin() + from + 1, slots_.begin() + to + 1, slots_.begin() + from);
    else if (from > to) std::move_backward(slots_.begin() + to, slots_.begin() + from, slots_.begin() + from + 1);
    slots_[to] = std::move(slot);
}
void TrackFxRack::parameter(int index, int param, float value) {
    if (unsigned(index) >= kTrackFxSlots || unsigned(param) >= kFxMaxParams) return;
    auto& slot = slots_[index];
    if (!slot) return;
    if (slot->plugin) {
        const auto* descriptor = lv2_parameter(index, param);
        if (!descriptor) return;
        value = descriptor->clamp(value);
    } else {
        const auto* descriptor = internal_fx(slot->id);
        if (unsigned(param) >= descriptor->count) return;
        value = descriptor->parameters[param].clamp(value);
    }
    if (slot->target[param] == value) return;
    slot->target[param] = value;
    if (slot->plugin) slot->plugin->control(param, value);
    slot->quiet = 0;
}
void TrackFxRack::process(float* left, float* right, uint64_t frame, double beat, bool playing, float bpm) {
    if (!enabled_) return;
    for (auto& slot : slots_) {
        if (!slot || slot->bypassed) continue;
        const bool input = peak(left, right) >= silence;
        if (!input && slot->quiet >= idle_blocks) continue;
        slot->run(left, right, {frame, beat, bpm, playing}, input);
        slot->latency -= std::min(slot->latency, unsigned(PHRASE_BLOCK));
        if (input || peak(left, right) >= silence || slot->latency) slot->quiet = 0;
        else ++slot->quiet;
    }
}
size_t TrackFxRack::delay_bytes(int index) const {
    if (unsigned(index) >= kTrackFxSlots) return 0;
    size_t bytes = 0;
    if (const auto& slot = slots_[index])
        for (const auto& line : slot->lines) bytes += line.samples.capacity() * sizeof(float);
    return bytes;
}
bool TrackFxRack::asleep(int index) const {
    return unsigned(index) < kTrackFxSlots && slots_[index] && slots_[index]->quiet >= idle_blocks;
}
const Lv2Parameter* TrackFxRack::lv2_parameter(int index, int param) const {
    if (unsigned(index) >= kTrackFxSlots) return nullptr;
    const auto& slot = slots_[index];
    if (!slot || !slot->plugin || unsigned(param) >= slot->plugin->plugin().parameters.size()) return nullptr;
    return &slot->plugin->plugin().parameters[param];
}
bool TrackFxRack::available(int index) const {
    if (unsigned(index) >= slots_.size()) return false;
    const auto& slot = slots_[index];
    return slot && (!slot->plugin || !slot->plugin->failed());
}
bool TrackFxRack::capture_state(int index, Lv2State& state, std::string& error) {
    if (unsigned(index) >= kTrackFxSlots) return false;
    const auto& slot = slots_[index];
    return !slot || !slot->plugin || slot->plugin->failed() || slot->plugin->save(state, error);
}
}
