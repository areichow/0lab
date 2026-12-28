// SPDX-License-Identifier: MIT
#include "dx7_patch.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace model {
namespace {
constexpr std::array<uint8_t, 3> single_header{0, 1, 27}, bank_header{9, 32, 0};
constexpr int yamaha_globals = 126;

Dx7Voice unpack(const uint8_t* bytes) {
    Dx7Voice voice{};
    for (int i = 0; i < 6; ++i) {
        const auto* p = bytes + i * 17;
        auto* v = voice.data() + i * 21;
        std::copy_n(p, 11, v);
        v[11] = p[11] & 3;
        v[12] = (p[11] >> 2) & 3;
        v[13] = p[12] & 7;
        v[14] = p[13] & 3;
        v[15] = (p[13] >> 2) & 7;
        v[16] = p[14];
        v[17] = p[15] & 1;
        v[18] = p[15] >> 1;
        v[19] = p[16];
        v[20] = p[12] >> 3;
    }
    const auto* p = bytes + 102;
    auto* v = voice.data() + yamaha_globals;
    std::copy_n(p, 8, v);
    v[8] = p[8] & 31;
    v[9] = p[9] & 7;
    v[10] = (p[9] >> 3) & 1;
    std::copy_n(p + 10, 4, v + 11);
    v[15] = p[14] & 1;
    v[16] = (p[14] >> 1) & 7;
    v[17] = p[14] >> 4;
    std::copy_n(p + 15, 11, v + 18);
    return voice;
}

void pack(const Dx7Voice& voice, std::vector<uint8_t>& bytes) {
    for (int i = 0; i < 6; ++i) {
        const auto* v = voice.data() + i * 21;
        bytes.insert(bytes.end(), v, v + 11);
        bytes.insert(bytes.end(), {uint8_t((v[11] & 3) | ((v[12] & 3) << 2)),
            uint8_t((v[13] & 7) | ((v[20] & 15) << 3)),
            uint8_t((v[14] & 3) | ((v[15] & 7) << 2)), v[16],
            uint8_t((v[17] & 1) | ((v[18] & 31) << 1)), v[19]});
    }
    const auto* v = voice.data() + yamaha_globals;
    bytes.insert(bytes.end(), v, v + 8);
    bytes.insert(bytes.end(), {uint8_t(v[8] & 31), uint8_t((v[9] & 7) | ((v[10] & 1) << 3))});
    bytes.insert(bytes.end(), v + 11, v + 15);
    bytes.push_back((v[15] & 1) | ((v[16] & 7) << 1) | ((v[17] & 7) << 4));
    bytes.insert(bytes.end(), v + 18, v + 29);
}

// These conversions follow AMY's fm.py ROM conversion, in the editor's units.
int level(int value) { return std::min(value, 99); }
double gain(int value) { return std::exp2((level(value) - 99) / 8.0); }
int feedback(int value) { return std::lround(.125 * std::exp2(value)); }
int shape(int value) {
    constexpr int shapes[]{1, 3, 2, 4, 0, 5};
    return value < 6 ? shapes[value] : 0;
}
int pitch(int value) {
    int delta = level(value) - 50;
    const int magnitude = std::abs(delta);
    const double steps = magnitude > 36 ? 34 + (magnitude - 34) * (magnitude - 34) * 93.0 / 225 : magnitude;
    return std::lround(std::copysign(steps * 120 / 32, delta));
}
int duration(int rate, int start, int end, bool release, bool pitch_eg) {
    double seconds;
    if (!pitch_eg && end > start) {
        seconds = .008 * std::exp2((65 - rate) / 6.0) *
            std::log((109.0 - std::max(34, start)) / (109.0 - std::max(34, end)));
    } else {
        const int distance = release && end == start ? 60 : std::abs(end - start);
        const double speed = pitch_eg ? 11 * std::exp2(rate / 20.0) - 6 : .5 + .5 * std::exp2(rate / 6.0);
        seconds = distance / speed;
    }
    return std::min(60000, int(seconds * 1000));
}
int frequency(int mode, int coarse, int fine, int detune) {
    const double adjustment = (fine + (detune - 7) / 8.0) / 100;
    return mode ? std::clamp(int(std::lround(10 * std::pow(10., (coarse & 3) + adjustment))), 10, 200000)
                : std::clamp(int(std::lround(1000 * (coarse ? coarse : .5) * (1 + adjustment))), 250, 64000);
}
double amp_sensitivity(int value) {
    constexpr double amplitudes[]{0, 66 / 255., 109 / 255., 1};
    return amplitudes[value];
}
int lfo_speed(int rate) {
    const double hz = rate == 0 ? .064 : rate <= 64 ? rate / 6.0 : rate <= 85 ? rate - 64 * 5.0 / 6
                                                                                        : 31.67 + (rate - 85) * 1.33;
    return std::lround(hz * 100);
}
int lfo_delay(int delay) {
    if (!delay) return 0;
    const int a = 99 - delay;
    return std::min(5000l, std::lround((1000.0 * 2147483648 / 25190424) / ((16 + (a & 15)) << (1 + (a >> 4)))));
}
int pitch_lfo(int depth, int sensitivity) {
    return sensitivity ? std::lround(120 * .6 * std::pow(1.7, sensitivity - 1) * depth / 1188.0) : 0;
}

template<class Convert>
int nearest(int end, int value, Convert convert) {
    int best = 0;
    int distance = std::numeric_limits<int>::max();
    for (int i = 0; i <= end; ++i) {
        const int difference = std::abs(value - convert(i));
        if (difference < distance) { best = i; distance = difference; }
    }
    return best;
}
}

std::vector<Dx7Voice> read_dx7(const uint8_t* bytes, size_t length) {
    const bool single = length == 163;
    if ((!single && length != dx7_bank_bytes) || bytes[0] != 0xf0 || bytes[1] != 0x43 ||
        bytes[2] > 15 || bytes[length - 1] != 0xf7) return {};
    const auto& header = single ? single_header : bank_header;
    if (!std::equal(header.begin(), header.end(), bytes + 3) ||
        std::any_of(bytes + 6, bytes + length - 1, [](uint8_t b) { return b > 127; }) ||
        (std::accumulate(bytes + 6, bytes + length - 1, 0) & 127)) return {};
    std::vector<Dx7Voice> voices(single ? 1 : 32);
    if (single) std::copy_n(bytes + 6, voices.front().size(), voices.front().begin());
    else for (size_t i = 0; i < voices.size(); ++i) voices[i] = unpack(bytes + 6 + 128 * i);
    return voices;
}

std::vector<uint8_t> write_dx7(const std::vector<Dx7Voice>& voices) {
    const bool single = voices.size() == 1;
    if (!single && voices.size() != 32) return {};
    std::vector<uint8_t> bytes{0xf0, 0x43, 0};
    bytes.reserve(single ? 163 : dx7_bank_bytes);
    const auto& header = single ? single_header : bank_header;
    bytes.insert(bytes.end(), header.begin(), header.end());
    for (const auto& voice : voices) {
        if (std::any_of(voice.begin(), voice.end(), [](uint8_t b) { return b > 127; })) return {};
        if (single) bytes.insert(bytes.end(), voice.begin(), voice.end());
        else pack(voice, bytes);
    }
    bytes.push_back(-std::accumulate(bytes.begin() + 6, bytes.end(), 0) & 127);
    bytes.push_back(0xf7);
    return bytes;
}

std::string dx7_name(const Dx7Voice& voice) {
    std::string name(voice.begin() + 145, voice.end());
    for (auto& c : name) if (c < 32 || c > 126) c = ' ';
    const auto end = name.find_last_not_of(' ');
    return end == name.npos ? std::string{} : name.substr(0, end + 1);
}

Dx7Base dx7_base(const Dx7Voice& voice) {
    Dx7Base base{};
    const auto* g = voice.data() + yamaha_globals;
    base[AMY_DX_ALGORITHM] = (g[8] & 31) + 1;
    base[AMY_PARAM_FM_FEEDBACK] = feedback(g[9] & 7);
    base[AMY_PARAM_FM_ENVELOPE] = 100;
    base[AMY_DX_SHAPE] = shape(g[16]);
    base[AMY_DX_RATE] = lfo_speed(level(g[11]));
    base[AMY_DX_DELAY] = lfo_delay(level(g[12]));
    base[AMY_DX_PITCH_LFO] = pitch_lfo(level(g[13]), g[17] & 7);
    // Yamaha orders operators OP6 through OP1.
    for (int op = 0; op < 6; ++op) {
        const auto* v = voice.data() + (5 - op) * 21;
        auto* b = base.data() + AMY_DX_OP1 + op * AMY_OP_PARAMS;
        b[AMY_OP_MODE] = v[17] & 1;
        b[AMY_OP_RATIO] = b[AMY_OP_MODE] ? 1000 : frequency(0, v[18] & 31, level(v[19]), std::min(14, int(v[20])));
        b[AMY_OP_FIXED] = b[AMY_OP_MODE] ? frequency(1, v[18], level(v[19]), std::min(14, int(v[20]))) : 4400;
        b[AMY_OP_LEVEL] = level(v[16]);
        b[AMY_OP_AMP_LFO] = std::lround(100 * gain(g[14]) * amp_sensitivity(v[14] & 3));
        b[AMY_OP_VEL] = v[15] & 7;
        b[AMY_OP_RATE] = v[13] & 7;
        b[AMY_OP_L0] = level(v[7]);
        b[AMY_OP_BREAKPOINT] = level(v[8]);
        b[AMY_OP_LEFT_DEPTH] = level(v[9]);
        b[AMY_OP_RIGHT_DEPTH] = level(v[10]);
        b[AMY_OP_LEFT_CURVE] = v[11] & 3;
        b[AMY_OP_RIGHT_CURVE] = v[12] & 3;
        for (int seg = 0; seg < 4; ++seg) {
            b[AMY_OP_T1 + 2 * seg] = duration(level(v[seg]), level(v[4 + ((seg + 3) % 4)]), level(v[4 + seg]), seg == 3, false);
            b[AMY_OP_L1 + 2 * seg] = level(v[4 + seg]);
        }
    }
    base[AMY_DX_PITCH_EG + 8] = pitch(g[7]);
    for (int seg = 0; seg < 4; ++seg) {
        base[AMY_DX_PITCH_EG + 2 * seg] = duration(level(g[seg]), level(g[4 + ((seg + 3) % 4)]), level(g[4 + seg]), seg == 3, true);
        base[AMY_DX_PITCH_EG + 2 * seg + 1] = pitch(g[4 + seg]);
    }
    const auto* descriptor = amy_descriptor();
    for (int i = AMY_DX_ALGORITHM; i < AMY_PARAMS; ++i)
        base[i] = std::clamp(base[i], descriptor->parameters[i].minimum, descriptor->parameters[i].maximum);
    return base;
}

Dx7Voice dx7_voice(const Dx7Base& base, const std::string& name, const Dx7Voice* original) {
    Dx7Voice voice = original ? *original : Dx7Voice{};
    const auto previous = dx7_base(voice);
    const auto changed = [&](int p) { return !original || base[p] != previous[p]; };
    auto* g = voice.data() + yamaha_globals;
    if (!original) g[18] = 24;
    if (changed(AMY_DX_ALGORITHM)) g[8] = base[AMY_DX_ALGORITHM] - 1;
    if (changed(AMY_PARAM_FM_FEEDBACK)) g[9] = nearest(7, base[AMY_PARAM_FM_FEEDBACK], feedback);
    if (changed(AMY_DX_SHAPE)) g[16] = nearest(5, base[AMY_DX_SHAPE], shape);
    if (changed(AMY_DX_RATE)) g[11] = nearest(99, base[AMY_DX_RATE], lfo_speed);
    if (changed(AMY_DX_DELAY)) g[12] = nearest(99, base[AMY_DX_DELAY], lfo_delay);
    if (changed(AMY_DX_PITCH_LFO)) {
        g[17] = base[AMY_DX_PITCH_LFO] ? 7 : 0;
        g[13] = nearest(99, base[AMY_DX_PITCH_LFO], [&](int v) { return pitch_lfo(v, g[17]); });
    }
    bool amp_changed = false;
    for (int op = 0; op < 6; ++op) amp_changed |= changed(AMY_DX_OP1 + op * AMY_OP_PARAMS + AMY_OP_AMP_LFO);
    if (amp_changed) {
        int best_score = std::numeric_limits<int>::max();
        for (int depth = 0; depth <= 99; ++depth) {
            int score = 0;
            std::array<int, 6> sensitivity{};
            const auto convert = [&](int s) { return std::lround(100 * gain(depth) * amp_sensitivity(s)); };
            for (int op = 0; op < 6; ++op) {
                const int target = base[AMY_DX_OP1 + op * AMY_OP_PARAMS + AMY_OP_AMP_LFO];
                sensitivity[op] = nearest(3, target, convert);
                const int delta = target - convert(sensitivity[op]);
                score += delta * delta;
            }
            if (score < best_score) {
                best_score = score;
                g[14] = depth;
                for (int op = 0; op < 6; ++op) voice[(5 - op) * 21 + 14] = sensitivity[op];
            }
        }
    }

    for (int op = 0; op < 6; ++op) {
        auto* v = voice.data() + (5 - op) * 21;
        const int p = AMY_DX_OP1 + op * AMY_OP_PARAMS;
        const auto set = [&](int byte, int field) { if (changed(p + field)) v[byte] = base[p + field]; };
        set(8, AMY_OP_BREAKPOINT);
        set(9, AMY_OP_LEFT_DEPTH);
        set(10, AMY_OP_RIGHT_DEPTH);
        set(11, AMY_OP_LEFT_CURVE);
        set(12, AMY_OP_RIGHT_CURVE);
        set(13, AMY_OP_RATE);
        set(15, AMY_OP_VEL);
        set(16, AMY_OP_LEVEL);
        const int mode = base[p + AMY_OP_MODE];
        const int tuning = p + (mode ? AMY_OP_FIXED : AMY_OP_RATIO);
        if (changed(p + AMY_OP_MODE) || changed(tuning)) {
            int best = std::numeric_limits<int>::max();
            v[17] = mode;
            for (int coarse = 0; coarse < (mode ? 4 : 32); ++coarse) {
                for (int fine = 0; fine <= 99; ++fine) {
                    for (int detune = 0; detune <= 14; ++detune) {
                        const int distance = std::abs(base[tuning] - frequency(mode, coarse, fine, detune));
                        if (distance >= best) continue;
                        best = distance;
                        v[18] = coarse;
                        v[19] = fine;
                        v[20] = detune;
                    }
                }
            }
        }
        for (int seg = 0; seg < 4; ++seg) set(4 + seg, AMY_OP_L1 + 2 * seg);
        if (!changed(p + AMY_OP_L4)) set(7, AMY_OP_L0);
        for (int seg = 0; seg < 4; ++seg) {
            const int time = p + AMY_OP_T1 + 2 * seg;
            const int start = 4 + ((seg + 3) % 4);
            const int end = 4 + seg;
            if (changed(time) || !original || v[start] != (*original)[(5 - op) * 21 + start] ||
                v[end] != (*original)[(5 - op) * 21 + end])
                v[seg] = nearest(99, base[time], [&](int rate) {
                    return duration(rate, level(v[start]), level(v[end]), seg == 3, false);
                });
        }
    }
    for (int seg = 0; seg < 4; ++seg) {
        const int address = AMY_DX_PITCH_EG + 2 * seg + 1;
        if (changed(address)) g[4 + seg] = nearest(99, base[address], pitch);
    }
    if (!changed(AMY_DX_PITCH_EG + 7) && changed(AMY_DX_PITCH_EG + 8))
        g[7] = nearest(99, base[AMY_DX_PITCH_EG + 8], pitch);
    for (int seg = 0; seg < 4; ++seg) {
        const int time = AMY_DX_PITCH_EG + 2 * seg;
        const int start = 4 + ((seg + 3) % 4);
        const int end = 4 + seg;
        if (changed(time) || !original || g[start] != (*original)[yamaha_globals + start] ||
            g[end] != (*original)[yamaha_globals + end])
            g[seg] = nearest(99, base[time], [&](int rate) {
                return duration(rate, level(g[start]), level(g[end]), seg == 3, true);
            });
    }
    if (!original || (!name.empty() && name != dx7_name(*original))) {
        std::fill_n(g + 19, 10, ' ');
        for (size_t i = 0; i < std::min(name.size(), size_t{10}); ++i)
            if (name[i] >= 32 && name[i] <= 126) g[19 + i] = name[i];
    }
    return voice;
}
}
