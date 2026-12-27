// SPDX-License-Identifier: MIT
#pragma once
#include "instrument.h"
#include <algorithm>
#include <cmath>

namespace instrument {
class PcmDrum final : public Instrument {
    struct Envelope {
        unsigned age = 0, elapsed = 0;
        float level = 0, from = 0;
        bool released = false;

        void lift() {
            if (!released) { from = level; released = true; }
        }
        float advance(const int* p, int offset, bool gated, unsigned length) {
            const unsigned attack = pcm_ms(p[Attack + offset]) * 44.1;
            const unsigned decay = pcm_ms(p[Decay + offset]) * 44.1;
            const unsigned release = pcm_ms(p[Release + offset]) * 44.1;
            const int hold = p[offset ? FilterHold : Hold];
            if (!gated && !released && (hold == 200 ? age + release >= length :
                    age >= attack + decay + pcm_ms(hold) * 44.1)) lift();
            const float sustain = p[Sustain + offset] * .01f;
            if (released) level = elapsed >= release ? 0 : from * (1 - float(elapsed++) / release);
            else if (age < attack) level = float(age + 1) / attack;
            else if (age < attack + decay) level = 1 + (sustain - 1) * float(age - attack) / decay;
            else level = sustain;
            ++age;
            return level;
        }
    };
    struct FilterState {
        float ic1 = 0, ic2 = 0;
        float run(float x, int kind, float g, float k) {
            if (!kind) return x;
            const float band = (ic1 + g * (x - ic2)) / (1 + g * (g + k));
            const float low = ic2 + g * band;
            ic1 = 2 * band - ic1;
            ic2 = 2 * low - ic2;
            switch (kind) {
                case 1: return low;
                case 2: return x - k * band - low;
                case 3: return band;
                default: return x - k * band;
            }
        }
    };
    struct Lfo {
        unsigned phase = 0;
        uint32_t random = 0;
        float sample(const int* control) {
            // Integer increments give exact periods for rates in tenths of Hz.
            constexpr unsigned cycle = 44100 * 10;
            const float t = float(phase) / cycle;
            phase += control[LfoFrequency];
            const bool wrapped = phase >= cycle;
            if (wrapped) phase -= cycle;
            switch (control[LfoWave]) {
                case 1: return 1 - 4 * std::abs(t - .5f);
                case 2: return 2 * t - 1;
                case 3: return 1 - 2 * t;
                case 4: return t < .5f ? 1.f : -1.f;
                case 5: {
                    const float held = float(random >> 8) / 8388608.f - 1;
                    if (wrapped) random = 1664525u * random + 1013904223u;
                    return held;
                }
                default: return std::sin(6.28318531f * t);
            }
        }
    };
    struct Modulation {
        float pitch = 0, level = 0, pan = 0, cutoff = 0, resonance = 0;
        void add(Lfo& lfo, const int* control) {
            const float amount = lfo.sample(control) * control[LfoDepth] * .01f;
            switch (control[LfoDest]) {
                case 1: pitch += amount; break;
                case 2: level += amount; break;
                case 3: pan += amount; break;
                case 4: cutoff += amount; break;
                case 5: resonance += amount; break;
            }
        }
    };
    struct Hit {
        std::shared_ptr<const PcmBuffer> buffer;
        double position = 0, step = 1;
        unsigned length = 0;
        bool gated = false;
        float velocity = 0, cutoff = 0, damping = 0;
        Envelope amp, filter;
        Lfo lfos[2];
        FilterState channel[2];
        std::array<float, 2> last{}, tail{};
        unsigned fade = 0;
    };
    std::array<Hit, PCM_PADS> hits_{};
    std::array<int, DRUM_CONTROLS> controls_{};
    const PcmKit* kit_ = nullptr; // Borrowed only during the synchronous note_on call.
    uint32_t muted_ = 0;
public:
    const Descriptor& descriptor() const override { return *instrument_descriptor(ENGINE_PCM); }
    bool prepare(unsigned rate) override {
        for (unsigned i = 0; i < descriptor().parameter_count; ++i) set(i, -1);
        return rate == 44100;
    }
    bool patch(int, int id) override { return id == 0; }
    void samples(const PcmKit* kit) override { kit_ = kit; }
    bool set(unsigned index, int value) override {
        if (index >= controls_.size()) return false;
        controls_[index] = value < 0 ? descriptor().parameters[index].initial : value;
        return true;
    }
    void mute_lanes(uint32_t mask) override { muted_ = mask; }
    void note_on(int, int pitch, int velocity) override {
        const int lane = drum_lane(pitch);
        if (!kit_ || unsigned(lane) >= PCM_PADS || (muted_ & (1u << lane))) return;
        const auto& pad = kit_->pads[lane];
        if (!pad.audio || velocity <= 0) return;
        // Chokes bypass both one-shot hold and gated release, including retrigger tails.
        if (pad.choke) {
            for (int other = 0; other < PCM_PADS; ++other)
                if (other != lane && kit_->pads[other].choke == pad.choke) hits_[other] = {};
        }
        auto& hit = hits_[lane];
        const auto* p = controls_.data() + lane * PCM_STRIDE;
        const auto tail = hit.last;
        hit = {};
        hit.tail = tail;
        hit.fade = (tail[0] || tail[1]) ? 64 : 0;
        // Each accepted strike restarts both phases. Independent deterministic
        // seeds keep sample-and-hold repeatable and local to this pad.
        hit.lfos[0].random = 0x9e3779b9u * (2 * lane + 1);
        hit.lfos[1].random = 0x9e3779b9u * (2 * lane + 2);
        hit.buffer = pad.audio;
        hit.gated = pad.gated;
        hit.velocity = velocity / 127.f;
        hit.step = pad.audio->rate / 44100.0 * (pad.stretch ? 1 : 100.0 / pad.duration) *
            std::exp2((p[Coarse] - 24 + (p[Fine] - 100) * .01) / 12);
        hit.length = unsigned(std::ceil(hit.buffer->stereo.size() / (2 * hit.step)));
        hit.cutoff = p[Cutoff];
        hit.damping = p[Resonance];
    }
    void note_off(int, int pitch) override {
        const int lane = drum_lane(pitch);
        if (unsigned(lane) >= PCM_PADS || !hits_[lane].gated) return;
        hits_[lane].amp.lift();
        hits_[lane].filter.lift();
    }
    void release(int) override { hits_ = {}; }
    void render(float* mono, unsigned frames) override {
        std::fill_n(mono, frames, 0.f);
    }
    void render_stereo(float* left, float* right, unsigned frames) override {
        std::fill_n(left, frames, 0.f);
        std::fill_n(right, frames, 0.f);
        for (int lane = 0; lane < PCM_PADS; ++lane) {
            auto& h = hits_[lane];
            if (!h.buffer) continue;
            const auto* p = controls_.data() + lane * PCM_STRIDE;
            const auto& data = h.buffer->stereo;
            const size_t end = data.size() / 2;
            const float gain = h.velocity * p[Level] * .01f;
            const int* lfo = controls_.data() + pcm_lfo_index(lane, 0);
            const bool first = lfo[LfoDest] && lfo[LfoDepth];
            const bool second = lfo[LfoDest + 1] && lfo[LfoDepth + 1];
            const bool pitch_lfo = (first && lfo[LfoDest] == 1) || (second && lfo[LfoDest + 1] == 1);
            const float drive = 1 + p[Drive] * .15f;
            const int bits = 1 << (16 - p[Crush]);
            for (unsigned i = 0; i < frames; ++i) {
                const size_t a = size_t(h.position);
                if (a >= end) { h = {}; break; }
                const size_t b = std::min(a + 1, end - 1);
                const float frac = h.position - a;
                Modulation mod;
                if (first) mod.add(h.lfos[0], lfo);
                if (second) mod.add(h.lfos[1], lfo + 1);
                const double step = mod.pitch ? h.step * std::exp2(std::clamp(mod.pitch, -1.f, 1.f)) : h.step;
                // Sample-length holds follow the unread source when playback speed varies.
                const unsigned length = pitch_lfo ? h.amp.age + unsigned(std::ceil((end - h.position) / step)) : h.length;
                float amp = h.amp.advance(p, 0, h.gated, length);
                if (h.amp.released && !amp) { h = {}; break; }
                const float env = h.filter.advance(p, 1, h.gated, length);
                h.cutoff += .01f * (p[Cutoff] - h.cutoff);
                h.damping += .01f * (p[Resonance] - h.damping);
                const float octaves = h.cutoff / 20 + env * (p[Amount] - 100) * .08f + mod.cutoff * 4;
                const float hz = std::clamp(20.f * std::exp2(octaves), 20.f, 19000.f);
                const float resonance = std::clamp(h.damping + 50 * mod.resonance, 0.f, 100.f);
                const float g = p[Filter] ? std::tan(3.14159265f * hz / 44100) : 0;
                const float fade = h.fade / 64.f;
                const float balance = std::clamp(p[Pan] + mod.pan * 50, 0.f, 100.f);
                const float pan[] = {std::min(1.f, (100 - balance) * .02f), std::min(1.f, balance * .02f)};
                amp *= gain * std::clamp(1 + mod.level, 0.f, 2.f) * std::min(1.0, (end - h.position) / (64 * step));
                for (int c = 0; c < 2; ++c) {
                    float x = data[2*a+c] + frac * (data[2*b+c] - data[2*a+c]);
                    x = h.channel[c].run(x, p[Filter], g, 2 - resonance * .019f) * amp;
                    if (p[Mix] && (p[Drive] || p[Crush])) {
                        float wet = p[Drive] ? std::tanh(x * drive) : x;
                        if (p[Crush]) wet = std::round(wet * bits) / bits;
                        x += (wet - x) * (p[Mix] * .01f);
                    }
                    h.last[c] = h.tail[c] * fade + x * pan[c] * (1 - fade);
                    if (!(muted_ & (1u << lane))) (c ? right : left)[i] += h.last[c];
                }
                if (h.fade) --h.fade;
                h.position += step;
            }
        }
    }
};
}
