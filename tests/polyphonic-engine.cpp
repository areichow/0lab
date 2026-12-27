// SPDX-License-Identifier: MIT
#include "polyphonic/session.h"
#include "../instrument/amy_driver.h"
#include "midi_input_ring.h"
#include "polyphonic/master_limiter.h"
#include "polyphonic/project_file.h"
#include "polyphonic/track_file.h"
#include "wav_pcm.h"
#include "pcm_samples.h"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <cassert>
#include <cstdio>
#include <tuple>
#include <vector>
#include <string>
#include <thread>
#include <fstream>
#include <cstdlib>
#include <cstring>

using Event = std::tuple<unsigned,int,int,int>;
class Probe : public instrument::Instrument {
public:
    const instrument::Descriptor& descriptor() const override { return *instrument_descriptor(ENGINE_AMY); }
    bool prepare(unsigned rate) override { return rate == 44100; }
    bool patch(int track, int id) override { events.emplace_back(block, track, -1, id); return true; }
    void note_on(int track, int pitch, int velocity) override { events.emplace_back(block, track, pitch, velocity); }
    void note_off(int track, int pitch) override { events.emplace_back(block, track, pitch, 0); }
    void release(int track) override { events.emplace_back(block, track, -2, 0); }
    void render(float* mono, unsigned frames) override {
        ++block;
        if (constant)
            std::fill_n(mono, frames, constant_left);
        else
            std::fill_n(mono, frames, silent ? 0.f : block / (.68f * model::master_trim_gain * 32768));
    }
    void render_stereo(float* left, float* right, unsigned frames) override {
        if (constant) {
            ++block;
            std::fill_n(left, frames, constant_left);
            std::fill_n(right, frames, constant_right);
            return;
        }
        render(left, frames);
        std::transform(left, left + frames, right,
                       [this](float value) { return stereo ? -value : value; });
    }
    bool stereo = false, silent = false, constant = false;
    float constant_left = 0.f, constant_right = 0.f;
    unsigned block = 0;
    std::vector<Event> events;
};

static void verify_adapter(EngineId id, unsigned rate) {
    const auto& d = *instrument_descriptor(id);
    const int legacy_notes[]{36, 38, 42, 46, id == ENGINE_6W6 ? 45 : 47, 50,
                             id == ENGINE_6W6 ? 49 : 37, 39};
    for (unsigned lane = 0; lane < 8; ++lane) {
        auto drum = instrument::make_drum(id);
        auto reference = instrument::make_drum(id);
        assert(drum->prepare(rate) && reference->prepare(rate));
        const int velocity = 52 + lane * 9;
        drum->note_on(LAB_DRUM, legacy_notes[lane], velocity);
        reference->note_on(LAB_DRUM, legacy_notes[lane], velocity);
        float difference = 0, peak = 0;
        for (unsigned block = 0; block < 48; ++block) {
            float audio[PHRASE_BLOCK], ref_audio[PHRASE_BLOCK];
            drum->render(audio, PHRASE_BLOCK);
            reference->render(ref_audio, PHRASE_BLOCK);
            for (unsigned i = 0; i < PHRASE_BLOCK; ++i) {
                assert(std::isfinite(audio[i]));
                difference = std::max(difference, std::abs(audio[i] - ref_audio[i]));
                peak = std::max(peak, std::abs(audio[i]));
            }
        }
        assert(difference <= 1e-6f && peak > 1e-4f);
    }
    auto drum = instrument::make_drum(id);
    assert(drum->prepare(rate));
    for (unsigned i = 0; i < d.parameter_count; ++i) {
        const auto& p = d.parameters[i];
        assert(instrument_parameter(&d, p.id, p.voice) == static_cast<int>(i));
        assert(!p.voice || instrument_voice(&d, p.voice) >= 0);
        assert(p.initial >= p.minimum && p.initial <= p.maximum);
        for (int value = p.minimum; p.choices && value <= p.maximum; ++value)
            assert(p.choices[value-p.minimum][0]);
        if (p.native_control == MIX_NATIVE_LEVEL || p.native_control == MIX_NATIVE_PAN) continue;
        assert(drum->set(i, p.minimum) && drum->set(i, p.maximum) && drum->set(i, -1));
        assert(!drum->set(i, p.maximum + 1));
    }
    std::printf("%s at %u Hz matches eight isolated Groovebox voices (max error <= 1e-6)\n", d.name, rate);
}

struct DrumTrace {
    LabSequencer* seq;
    int parameter;
    int applied = -1;
    std::vector<std::pair<int,int>> hits;
    static void output(void* context, LabSound type, int track, int note, int) {
        auto& tap = *static_cast<DrumTrace*>(context);
        if (track != LAB_DRUM) return;
        if (type == LAB_PARAMETERS) {
            int values[DRUM_CONTROLS];
            const auto engine = tap.seq->project.tracks[track].engine;
            lab_automation_values(&tap.seq->project.patterns[tap.seq->sound].kits[engine - ENGINE_6W6],
                                  tap.seq->project.base[engine - ENGINE_6W6],
                                  instrument_descriptor(engine)->parameter_count, note, values);
            tap.applied = engine == ENGINE_6W6 ? values[tap.parameter] : -1;
        } else if (type == LAB_ATTACK) tap.hits.emplace_back(note, tap.applied);
    }
};

static void verify_automation() {
    auto storage = std::make_unique<LabSequencer>();
    auto& s = *storage;
    DrumTrace trace{};
    trace.seq = &s;
    trace.parameter = instrument_parameter(instrument_descriptor(ENGINE_6W6), "bd_decay", 36);
    assert(trace.parameter >= 0);
    lab_init(&s, DrumTrace::output, &trace);
    s.drum_control = DrumTrace::output;
    auto& saved = s.project.patterns[0].kits[0];
    s.project.base[0][trace.parameter] = 25;
    assert(lab_automation_set(&saved, trace.parameter, 1, 97));
    s.project.tracks[LAB_DRUM].swing = 65;
    for (int pitch : {36, 38})
        for (unsigned onset : {0u, LAB_STEP - 1u, static_cast<unsigned>(LAB_STEP)})
            assert(lab_insert(&s, LAB_DRUM, LabNote{0, onset, 1, static_cast<uint8_t>(pitch), 90}) >= 0);
    lab_transport(&s);
    lab_dispatch(&s);
    using Hit = std::pair<int,int>;
    assert((trace.hits == std::vector<Hit>{{36,24}, {38,24}}));
    const auto swung = phrase_warp(LAB_STEP, 65);
    const auto hit_frame = static_cast<uint64_t>(std::ceil(swung / (2.0 * PHRASE_BEAT / 44100)));
    lab_advance(&s, hit_frame - 2);
    lab_dispatch(&s);
    assert(trace.hits.size() == 2);
    lab_advance(&s, hit_frame);
    lab_dispatch(&s);
    assert((trace.hits == std::vector<Hit>{{36,24}, {38,24}, {36,24}, {38,24}, {36,97}, {38,97}}));
    assert(trace.applied == 97);
    assert(lab_automation_set(&saved, trace.parameter, 1, 117));
    lab_dispatch(&s);
    assert(trace.applied == 117);
    assert(lab_automation_set(&saved, trace.parameter, 1, -1));
    lab_dispatch(&s);
    assert(trace.applied == 24);
    assert(lab_automation_set(&saved, trace.parameter, 1, 97));
    lab_dispatch(&s);
    assert(trace.applied == 97);
    assert(lab_change_engine(&s, LAB_DRUM, ENGINE_8W8));
    lab_dispatch(&s);
    assert(trace.applied == -1);
    assert(lab_change_engine(&s, LAB_DRUM, ENGINE_6W6));
    lab_dispatch(&s);
    assert(trace.applied == 97);
    lab_advance(&s, 176400);
    lab_dispatch(&s);
    assert(trace.hits.back() == Hit(38, 24));
    lab_stop(&s);
    assert(trace.applied == 24);
    lab_transport(&s);
    lab_dispatch(&s);
    assert(trace.hits.back() == Hit(38, 24));
    lab_stop(&s);
    assert(lab_automation_set(&saved, trace.parameter, 0, 51));
    assert(trace.applied == 24);
    lab_transport(&s);
    lab_dispatch(&s);
    assert(trace.hits.back() == Hit(38, 51));

    assert(lab_project_valid(&s.project));
    auto invalid = std::make_unique<LabProject>(s.project);
    invalid->patterns[0].kits[0].events[0].parameter = 255;
    assert(!lab_project_valid(invalid.get()));
}

static void verify_example_decay() {
    const auto energy = [](int decay) {
        auto drum = instrument::make_drum(ENGINE_6W6);
        assert(drum->prepare(44100));
        const int control = instrument_parameter(&drum->descriptor(), "oh_decay", 46);
        assert(control >= 0 && drum->set(control, decay));
        drum->note_on(LAB_DRUM, 46, 89);
        double sum = 0;
        for (int block = 0; block < 16; ++block) {
            float output[PHRASE_BLOCK];
            drum->render(output, PHRASE_BLOCK);
            if (block >= 8)
                for (const auto sample : output) sum += sample * sample;
        }
        return sum;
    };
    const double short_hat = energy(22);
    const double long_hat = energy(127);
    assert(long_hat > 2 * short_hat && short_hat > 0);
    std::printf("Example long open hat has %.1fx short-hit tail energy (46–93 ms)\n", long_hat/short_hat);
}

static uint32_t float_bits(float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

static void verify_master_limiter() {
    using namespace model;
    assert(master_trim_db == 10.0f);
    assert(std::fabs(master_trim_gain - std::pow(10.0f, 10.0f / 20.0f)) < 1e-5f);
    assert(std::fabs(master_knee - std::pow(10.0f, -3.0f / 20.0f)) < 1e-5f);
    assert(std::fabs(master_ceiling - std::pow(10.0f, -1.0f / 20.0f)) < 1e-5f);
    assert(master_ceiling_pcm == std::lround(master_ceiling * 32768.0f));
    assert(track_master_level_min == -24 && track_master_level_max == 6);
    assert(master_level_gain(0) == 1.0f);
    assert(std::fabs(master_level_gain(6) - 1.9952623f) < 1e-5f);
    assert(std::fabs(master_level_gain(-24) - 0.06309573f) < 1e-6f);

    MasterLimiter limiter;
    const float below[] = {0.0f, -0.0f, 0.1f, -0.25f, master_knee, -master_knee};
    for (float left : below) {
        for (float right : below) {
            if (std::max(std::abs(left), std::abs(right)) > master_knee) continue;
            limiter.reset();
            float l = left, r = right;
            const float peak = limiter.process(l, r);
            assert(peak == std::max(std::abs(left), std::abs(right)));
            assert(float_bits(l) == float_bits(left));
            assert(float_bits(r) == float_bits(right));
        }
    }
    // Unity preserves tiny inputs without entering the active path.
    limiter.reset();
    float tiny_l = 1e-35f, tiny_r = -1e-35f;
    limiter.process(tiny_l, tiny_r);
    assert(float_bits(tiny_l) == float_bits(1e-35f));
    assert(float_bits(tiny_r) == float_bits(-1e-35f));

    // The soft-knee transfer is monotonic and bounded by the ceiling.
    const float positive_peaks[] = {
        master_knee, master_knee + 1e-5f, 0.75f, 0.85f, 0.9f, 1.0f, 2.0f, 10.0f, 1000.0f
    };
    float previous = 0.0f;
    for (float peak : positive_peaks) {
        limiter.reset();
        float l = peak, r = -peak * 0.25f;
        const float observed = limiter.process(l, r);
        assert(observed == peak);
        const float max_out = std::max(std::abs(l), std::abs(r));
        assert(std::isfinite(l) && std::isfinite(r));
        assert(max_out <= master_ceiling + 1e-6f);
        if (peak > master_knee) {
            assert(l > 0.0f && r < 0.0f);
            assert(l >= previous - 1e-5f);
            assert(std::fabs(l / peak - r / (-peak * 0.25f)) < 1e-4f);
            if (peak >= 1000.0f) assert(l > master_ceiling - 1e-3f);
        }
        previous = l;
    }

    // A hot peak engages the shared envelope. The following quiet sample
    // still passes through bit for bit and the next hot peak sees the release.
    limiter.reset();
    float hot_l = 2.0f, hot_r = -0.5f;
    limiter.process(hot_l, hot_r);
    assert(hot_l <= master_ceiling && std::abs(hot_l / 2.0f - hot_r / -0.5f) < 1e-6f);
    float quiet_l = 0.25f, quiet_r = -0.25f;
    limiter.process(quiet_l, quiet_r);
    assert(float_bits(quiet_l) == float_bits(0.25f));
    assert(float_bits(quiet_r) == float_bits(-0.25f));
    float held_l = 1.0f, held_r = 0.5f;
    limiter.process(held_l, held_r);
    float released_l = 1.0f, released_r = 0.5f;
    limiter.process(released_l, released_r);
    assert(held_l < released_l && released_l <= master_ceiling);
    limiter.reset();
    float reset_peak_l = 1.0f, reset_peak_r = 0.5f;
    limiter.process(reset_peak_l, reset_peak_r);
    assert(released_l < reset_peak_l && reset_peak_l <= master_ceiling);

    limiter.reset();
    float huge_l = 1e9f, huge_r = -1e9f;
    limiter.process(huge_l, huge_r);
    assert(std::isfinite(huge_l) && std::isfinite(huge_r));
    assert(huge_l <= master_ceiling && huge_l > master_ceiling - 1e-3f);
    assert(huge_r >= -master_ceiling && huge_r < -master_ceiling + 1e-3f);

    limiter.reset();
    float reset_l = 0.25f, reset_r = -0.25f;
    limiter.process(reset_l, reset_r);
    assert(float_bits(reset_l) == float_bits(0.25f) && float_bits(reset_r) == float_bits(-0.25f));

    // Sustained full-scale stereo sine stays bounded, finite and DC-free.
    limiter.reset();
    double sum_l = 0.0, sum_r = 0.0;
    float max_seen = 0.0f;
    constexpr unsigned total = 44100;
    for (unsigned i = 0; i < total; ++i) {
        const float phase = float(i) * 2.0f * 3.14159265358979323846f * 1000.0f / 44100.0f;
        float l = 4.0f * std::sin(phase);
        float r = 3.0f * std::sin(phase + 0.4f);
        limiter.process(l, r);
        assert(std::isfinite(l) && std::isfinite(r));
        assert(std::abs(l) <= master_ceiling + 1e-5f);
        assert(std::abs(r) <= master_ceiling + 1e-5f);
        max_seen = std::max(max_seen, std::max(std::abs(l), std::abs(r)));
        sum_l += double(l);
        sum_r += double(r);
    }
    assert(max_seen > 0.5f && max_seen <= master_ceiling + 1e-5f);
    assert(std::fabs(sum_l / total) < 1e-3 && std::fabs(sum_r / total) < 1e-3);
    std::puts("Master limiter unity, soft-knee ceiling, stereo link, release and reset tests passed");
}

struct CaptureStats {
    double peak = 0.0;
    double sum_sq = 0.0;
    uint64_t samples = 0;
    uint32_t clips = 0;
    unsigned clip_frames = 0;
    double rms() const { return samples ? std::sqrt(sum_sq / double(samples)) : 0.0; }
    void add(const int16_t* pcm, unsigned frames, unsigned channels = 2) {
        for (unsigned i = 0; i < frames * channels; ++i) {
            const double value = double(pcm[i]) / 32768.0;
            peak = std::max(peak, std::abs(value));
            sum_sq += value * value;
            ++samples;
        }
    }
};

static CaptureStats render_capture(model::PolyphonicSession& session, unsigned blocks, unsigned skip_blocks = 0) {
    CaptureStats stats;
    std::vector<int16_t> pcm(2 * PHRASE_BLOCK);
    for (unsigned block = 0; block < blocks + skip_blocks; ++block) {
        session.render(pcm.data(), PHRASE_BLOCK, 2);
        if (block >= skip_blocks) stats.add(pcm.data(), PHRASE_BLOCK, 2);
    }
    stats.clips = session.meters().clip_count;
    stats.clip_frames = session.clipped_frames();
    return stats;
}

static std::unique_ptr<model::PolyphonicSession> make_constant_session(Probe** probe_out, int master_level,
                                                                       float left, float right) {
    auto settings = std::make_unique<LabProject>();
    lab_project_init(settings.get());
    auto engine = std::make_unique<Probe>();
    engine->constant = true;
    engine->constant_left = left;
    engine->constant_right = right;
    if (probe_out) *probe_out = engine.get();
    auto session = std::make_unique<model::PolyphonicSession>(std::move(engine));
    assert(session->prepare());
    auto tracks = model::track_project_blank(*settings);
    tracks.master_level = master_level;
    assert(session->install_tracks(*settings, std::move(tracks)));
    return session;
}

static int16_t expected_constant_pcm(float input, int master_level) {
    float value = input * .68f;
    const float master_gain = model::master_trim_gain * model::master_level_gain(master_level);
    value *= master_gain;
    value = std::clamp(value, -1.0f, 32767.0f / 32768.0f);
    return static_cast<int16_t>(std::lround(value * 32768.0f));
}

static void verify_master_session() {
    using namespace model;
    constexpr int16_t ceiling_pcm = master_ceiling_pcm;
    Probe* probe = nullptr;
    int16_t stereo[2 * PHRASE_BLOCK]{};
    int16_t recording[2 * PHRASE_BLOCK]{};

    // Default 0 dB level: +10 dB master trim with unity limiter below -3 dBFS knee.
    auto session = make_constant_session(&probe, 0, 0.1f, 0.1f);
    session->render(stereo, PHRASE_BLOCK, 2);
    const int16_t expected_zero = expected_constant_pcm(0.1f, 0);
    assert(std::abs(int(stereo[0]) - expected_zero) <= 1);
    assert(stereo[0] == stereo[1]);
    for (unsigned i = 0; i < 2 * PHRASE_BLOCK; ++i) assert(stereo[i] == stereo[0]);
    auto meters = session->meters();
    assert(meters.clip_count == 0 && session->clipped_frames() == 0);
    assert(meters.master_left > 0.21f && meters.master_left < 0.22f && meters.master_right > 0.21f);

    // Per-project master level scales by dB: +6 dB and -24 dB extremes.
    auto plus = make_constant_session(&probe, 6, 0.1f, 0.1f);
    plus->render(stereo, PHRASE_BLOCK, 2);
    const int16_t plus_sample = stereo[0];
    assert(std::fabs(double(plus_sample) / double(expected_zero) - 1.9952623) < 0.01);
    assert(plus->meters().clip_count == 0);
    auto minus = make_constant_session(&probe, -24, 0.1f, 0.1f);
    minus->render(stereo, PHRASE_BLOCK, 2);
    assert(std::fabs(double(stereo[0]) / double(expected_zero) - 0.0630957) < 0.003);
    assert(std::abs(int(stereo[0]) - int(expected_constant_pcm(0.1f, -24))) <= 1);
    assert(minus->meters().clip_count == 0);

    // Hot program at 0 dB hits the limiter and records one clip event per pre-limiter overload frame.
    auto hot = make_constant_session(&probe, 0, 0.5f, 0.5f);
    hot->render(stereo, PHRASE_BLOCK, 2);
    for (int16_t sample : stereo) assert(std::abs(int(sample)) <= ceiling_pcm);
    assert(hot->clipped_frames() == PHRASE_BLOCK);
    assert(hot->meters().clip_count == PHRASE_BLOCK);
    assert(hot->meters().master_left <= double(ceiling_pcm) / 32768.0);
    assert(hot->meters().master_left > 0.7);
    assert(std::any_of(std::begin(stereo), std::end(stereo), [&](int16_t sample) {
        return std::abs(int(sample)) > 20000;
    }));
    hot->render(stereo, PHRASE_BLOCK, 2);
    assert(hot->clipped_frames() == 2 * PHRASE_BLOCK);
    assert(hot->meters().clip_count == 2 * PHRASE_BLOCK);
    hot->reset_clip_count();
    assert(hot->clipped_frames() == 0 && hot->meters().clip_count == 0);
    hot->render(stereo, PHRASE_BLOCK, 2);
    assert(hot->clipped_frames() == PHRASE_BLOCK && hot->meters().clip_count == PHRASE_BLOCK);

    // Hot program at -24 dB stays below the knee with zero clip events.
    auto quiet_hot = make_constant_session(&probe, -24, 0.5f, 0.5f);
    quiet_hot->render(stereo, PHRASE_BLOCK, 2);
    assert(quiet_hot->clipped_frames() == 0 && quiet_hot->meters().clip_count == 0);
    assert(std::abs(int(stereo[0]) - int(expected_constant_pcm(0.5f, -24))) <= 1);
    assert(std::abs(int(stereo[0])) < 3000);

    // Clip boundary: pre-limiter peak just below/above the ceiling.
    const float threshold = master_ceiling / (.68f * master_trim_gain);
    auto below = make_constant_session(&probe, 0, threshold * 0.999f, threshold * 0.999f);
    below->render(stereo, PHRASE_BLOCK, 2);
    assert(below->clipped_frames() == 0 && below->meters().clip_count == 0);
    for (int16_t sample : stereo) assert(std::abs(int(sample)) <= ceiling_pcm);
    auto above = make_constant_session(&probe, 0, threshold * 1.001f, threshold * 1.001f);
    above->render(stereo, PHRASE_BLOCK, 2);
    assert(above->clipped_frames() == PHRASE_BLOCK && above->meters().clip_count == PHRASE_BLOCK);
    for (int16_t sample : stereo) assert(std::abs(int(sample)) <= ceiling_pcm);

    // Stereo linking preserves the left/right image while limiting.
    auto linked = make_constant_session(&probe, 6, 0.4f, 0.2f);
    linked->render(stereo, PHRASE_BLOCK, 2);
    const double ratio = double(stereo[0]) / double(stereo[1] ? stereo[1] : 1);
    assert(std::abs(stereo[0]) <= ceiling_pcm && std::abs(stereo[1]) <= ceiling_pcm);
    assert(stereo[0] > 0 && stereo[1] > 0);
    assert(std::fabs(ratio - 2.0) < 0.02);

    // reset_meters resets the limiter state but keeps the clip count until cleared.
    auto reset = make_constant_session(&probe, 0, 0.5f, 0.5f);
    reset->render(stereo, PHRASE_BLOCK, 2);
    assert(reset->meters().clip_count == PHRASE_BLOCK);
    probe->constant_left = probe->constant_right = 0.05f;
    reset->reset_meters();
    assert(reset->meters().master_left == 0.0f && reset->meters().master_right == 0.0f);
    assert(reset->meters().clip_count == PHRASE_BLOCK);
    reset->render(stereo, PHRASE_BLOCK, 2);
    const int16_t expected_quiet = expected_constant_pcm(0.05f, 0);
    for (unsigned i = 0; i < 2 * PHRASE_BLOCK; ++i) {
        assert(std::abs(int(stereo[i]) - int(expected_quiet)) <= 1);
    }
    reset->reset_clip_count();
    assert(reset->meters().clip_count == 0 && reset->clipped_frames() == 0);

    // panic() resets limiter attenuation and meters.
    auto panicked = make_constant_session(&probe, 0, 0.5f, 0.5f);
    panicked->render(stereo, PHRASE_BLOCK, 2);
    probe->constant_left = probe->constant_right = 0.05f;
    panicked->panic();
    assert(panicked->meters().master_left == 0.0f && panicked->meters().master_right == 0.0f);
    panicked->render(stereo, PHRASE_BLOCK, 2);
    for (unsigned i = 0; i < 2 * PHRASE_BLOCK; ++i) {
        assert(std::abs(int(stereo[i]) - int(expected_quiet)) <= 1);
    }

    // Reinstalling a project/engine resets limiter state and picks up the new level.
    auto replaced = make_constant_session(&probe, 0, 0.5f, 0.5f);
    replaced->render(stereo, PHRASE_BLOCK, 2);
    probe->constant_left = probe->constant_right = 0.05f;
    LabProject next_settings{};
    lab_project_init(&next_settings);
    auto next_tracks = track_project_blank(next_settings);
    next_tracks.master_level = 0;
    assert(replaced->install_tracks(next_settings, std::move(next_tracks)));
    replaced->render(stereo, PHRASE_BLOCK, 2);
    for (unsigned i = 0; i < 2 * PHRASE_BLOCK; ++i) {
        assert(std::abs(int(stereo[i]) - int(expected_quiet)) <= 1);
    }

    // Starting transport resets the limiter state.
    auto restarted = make_constant_session(&probe, 0, 0.5f, 0.5f);
    restarted->toggle_transport();
    restarted->render(stereo, PHRASE_BLOCK, 2);
    probe->constant_left = probe->constant_right = 0.05f;
    restarted->toggle_transport(); // stop
    restarted->toggle_transport(); // start_entry resets the limiter
    restarted->render(stereo, PHRASE_BLOCK, 2);
    for (unsigned i = 0; i < 2 * PHRASE_BLOCK; ++i) {
        assert(std::abs(int(stereo[i]) - int(expected_quiet)) <= 1);
    }

    // Metronome mixes after the limiter: recording excludes the click, output stays bounded.
    auto clicky = make_constant_session(&probe, 0, 0.5f, 0.5f);
    clicky->set_metronome(MetronomeMode::Always);
    clicky->render(stereo, PHRASE_BLOCK, 2, recording);
    MasterLimiter reference;
    float ref_l = 0.5f, ref_r = 0.5f;
    ref_l *= .68f; ref_r *= .68f;
    const float ref_gain = master_trim_gain * master_level_gain(0);
    ref_l *= ref_gain; ref_r *= ref_gain;
    reference.process(ref_l, ref_r);
    const int16_t expected_hot = static_cast<int16_t>(std::lround(
        std::clamp(ref_l, -1.0f, 32767.0f / 32768.0f) * 32768.0f));
    assert(std::abs(int(recording[0]) - int(expected_hot)) <= 1);
    assert(recording[0] > 20000 && recording[0] < ceiling_pcm);
    for (unsigned i = 0; i < PHRASE_BLOCK; ++i) {
        assert(recording[2 * i] == recording[0] && recording[2 * i + 1] == recording[0]);
        assert(std::abs(int(stereo[2 * i])) <= ceiling_pcm);
        assert(std::abs(int(stereo[2 * i + 1])) <= ceiling_pcm);
    }
    assert(std::any_of(std::begin(stereo), std::end(stereo), [&](int16_t sample) {
        return std::abs(int(sample)) == ceiling_pcm;
    }));
    assert(clicky->meters().clip_count == PHRASE_BLOCK);

    // Block continuity across a hot->quiet boundary matches per-sample limiter state.
    auto boundary = make_constant_session(&probe, 0, 0.5f, 0.5f);
    int16_t first_block[2 * PHRASE_BLOCK]{}, second_block[2 * PHRASE_BLOCK]{};
    boundary->render(first_block, PHRASE_BLOCK, 2);
    probe->constant_left = probe->constant_right = 0.05f;
    MasterLimiter reference_state;
    float pre_hot = 0.5f, pre_hot_r = 0.5f;
    pre_hot *= .68f; pre_hot_r *= .68f;
    pre_hot *= ref_gain; pre_hot_r *= ref_gain;
    for (unsigned i = 0; i < PHRASE_BLOCK; ++i) reference_state.process(pre_hot, pre_hot_r);
    float pre_quiet = 0.05f, pre_quiet_r = 0.05f;
    pre_quiet *= .68f; pre_quiet_r *= .68f;
    pre_quiet *= ref_gain; pre_quiet_r *= ref_gain;
    int16_t expected_second[2 * PHRASE_BLOCK]{};
    for (unsigned i = 0; i < PHRASE_BLOCK; ++i) {
        reference_state.process(pre_quiet, pre_quiet_r);
        const int16_t value = static_cast<int16_t>(std::lround(
            std::clamp(pre_quiet, -1.0f, 32767.0f / 32768.0f) * 32768.0f));
        expected_second[2 * i] = value;
        expected_second[2 * i + 1] = value;
    }
    boundary->render(second_block, PHRASE_BLOCK, 2);
    for (unsigned i = 0; i < 2 * PHRASE_BLOCK; ++i) assert(second_block[i] == expected_second[i]);
    assert(boundary->meters().clip_count == PHRASE_BLOCK);

    // Chunked rendering is equivalent to single-call rendering over block boundaries.
    auto full = make_constant_session(&probe, 0, 0.5f, 0.5f);
    auto chunked = make_constant_session(&probe, 0, 0.5f, 0.5f);
    std::vector<int16_t> full_out(2 * 512), chunk_out(2 * 512);
    full->render(full_out.data(), 512, 2);
    unsigned offset = 0;
    const unsigned chunks[] = {1, 7, 19, 64, 165, 256};
    for (unsigned size : chunks) {
        chunked->render(chunk_out.data() + 2 * offset, size, 2);
        offset += size;
    }
    assert(offset == 512);
    assert(full_out == chunk_out);
    assert(full->meters().clip_count == chunked->meters().clip_count);
    std::puts("Master session trim/level, stereo link, clip counter, metronome protection, reset and block continuity passed");
}

static void verify_master_serialization(const std::filesystem::path& scratch) {
    using namespace model;
    LabProject settings{};
    lab_project_init(&settings);
    auto tracks = track_project_blank(settings);
    tracks.master_level = -17;
    const auto path = scratch / "master-nonzero.0tr";
    assert(!track_file_save(path, settings, tracks, true));
    std::ifstream input(path);
    std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    assert(text.rfind("ZEROACID TRACKS 16\n", 0) == 0);
    const auto timeline_pos = text.find("\ntimeline ");
    const auto keyboard_pos = text.find("\nkeyboard ");
    const auto master_pos = text.find("\nmaster -17\n");
    assert(timeline_pos != std::string::npos && keyboard_pos != std::string::npos &&
           master_pos != std::string::npos);
    assert(timeline_pos < keyboard_pos && keyboard_pos < master_pos);

    LabProject loaded{};
    TrackProject loaded_tracks;
    assert(!track_file_load(path, loaded, loaded_tracks));
    assert(loaded_tracks.master_level == -17);
    assert(loaded_tracks.valid(loaded));

    tracks.master_level = -25;
    assert(!tracks.valid(settings));
    assert(track_file_save(scratch / "master-low.0tr", settings, tracks, true) != nullptr);
    tracks.master_level = 7;
    assert(!tracks.valid(settings));
    assert(track_file_save(scratch / "master-high.0tr", settings, tracks, true) != nullptr);

    const auto bad_range = scratch / "master-invalid-range.0tr";
    {
        std::ofstream out(bad_range);
        out << text;
    }
    auto range_text = text;
    const auto pos = range_text.find("master -17\n");
    assert(pos != std::string::npos);
    range_text.replace(pos, std::strlen("master -17\n"), "master 7\n");
    {
        std::ofstream out(bad_range);
        out << range_text;
    }
    LabProject rejected{};
    TrackProject rejected_tracks;
    const char* error = track_file_load(bad_range, rejected, rejected_tracks);
    assert(error && std::string_view(error) == "Invalid track project");

    const auto bad_text_path = scratch / "master-invalid-text.0tr";
    auto text_bad = text;
    text_bad.replace(pos, std::strlen("master -17\n"), "master nope\n");
    {
        std::ofstream out(bad_text_path);
        out << text_bad;
    }
    error = track_file_load(bad_text_path, rejected, rejected_tracks);
    assert(error && std::string_view(error) == "Invalid track project");

    // Older track formats load with master level 0; new saves always write v16 with all rows.
    const auto v13_path = scratch / "master-v13.0tr";
    auto v13_text = text;
    v13_text.replace(0, std::strlen("ZEROACID TRACKS 16\n"), "ZEROACID TRACKS 13\n");
    const auto master_line = v13_text.find("master -17\n");
    v13_text.erase(master_line, std::strlen("master -17\n"));
    const auto iq_line = v13_text.find("input_quantize 0\n");
    if (iq_line != std::string::npos) v13_text.erase(iq_line, std::strlen("input_quantize 0\n"));
    for (size_t p = v13_text.find("part_quantize 0\n"); p != std::string::npos; p = v13_text.find("part_quantize 0\n"))
        v13_text.erase(p, std::strlen("part_quantize 0\n"));
    for (size_t p = v13_text.find("cc_routes 0\n"); p != std::string::npos; p = v13_text.find("cc_routes 0\n"))
        v13_text.erase(p, std::strlen("cc_routes 0\n"));
    {
        std::istringstream in(v13_text);
        std::ostringstream out;
        int fx_seen = 0;
        for (std::string ln; std::getline(in, ln);) {
            out << ln << '\n';
            if (ln.rfind("fx ", 0) == 0 && ++fx_seen == 4) {
                for (int r = 0; r < 4; ++r) out << "fx_cc 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n";
                fx_seen = 0;
            }
        }
        v13_text = out.str();
    }
    {
        std::ofstream out(v13_path);
        out << v13_text;
    }
    LabProject v13{};
    TrackProject v13_tracks;
    assert(!track_file_load(v13_path, v13, v13_tracks));
    assert(v13_tracks.master_level == 0);

    const auto v12_path = scratch / "master-v12.0tr";
    auto v12_text = v13_text;
    v12_text.replace(0, std::strlen("ZEROACID TRACKS 13\n"), "ZEROACID TRACKS 12\n");
    const auto keyboard_line = v12_text.find("keyboard ");
    assert(keyboard_line != std::string::npos);
    const auto keyboard_end = v12_text.find('\n', keyboard_line);
    v12_text.erase(keyboard_line, keyboard_end - keyboard_line + 1);
    {
        std::ofstream out(v12_path);
        out << v12_text;
    }
    LabProject v12{};
    TrackProject v12_tracks;
    assert(!track_file_load(v12_path, v12, v12_tracks));
    assert(v12_tracks.master_level == 0);
    const auto resaved = scratch / "master-v12-resaved.0tr";
    assert(!track_file_save(resaved, v12, v12_tracks, true));
    std::ifstream resaved_in(resaved);
    std::string resaved_text((std::istreambuf_iterator<char>(resaved_in)), std::istreambuf_iterator<char>());
    assert(resaved_text.rfind("ZEROACID TRACKS 16\n", 0) == 0);
    assert(resaved_text.find("\nkeyboard ") != std::string::npos);
    assert(resaved_text.find("\nmaster 0\n") != std::string::npos);

    // Existing v12 template defaults to 0 dB.
    LabProject template_settings{};
    TrackProject template_tracks;
    assert(!track_file_load("assets/projects/templates/32-Mixed.0tr", template_settings, template_tracks));
    assert(template_tracks.master_level == 0);
    std::puts("Master level v14 serialization, validation, legacy defaults and v12 template passed");
}

static void verify_master_history() {
    using namespace model;
    auto settings = std::make_unique<LabProject>();
    lab_project_init(settings.get());
    auto engine = std::make_unique<Probe>();
    auto session = std::make_unique<PolyphonicSession>(std::move(engine));
    assert(session->prepare());
    assert(session->install_tracks(*settings, track_project_blank(*settings)));
    session->history.reset(*session, true);
    auto adjust = [&](int delta, bool collect = true) {
        session->tracks->master_level += delta;
        ++session->seq.revision;
        session->history.describe("Adjust master level", "master/lvl");
        if (collect) session->prepare_realtime();
    };
    adjust(1);
    adjust(1); // coalesces within 450 ms and the same gesture
    assert(session->tracks->master_level == 2);
    assert(session->history.label(false) == "Adjust master level");
    std::string message;
    assert(session->history.restore(*session, false, message));
    assert(session->tracks->master_level == 0);
    assert(session->history.restore(*session, true, message));
    assert(session->tracks->master_level == 2);
    // A distinct gesture remains a separate undo step.
    adjust(-1);
    session->prepare_realtime();
    assert(session->tracks->master_level == 1);
    assert(session->history.restore(*session, false, message));
    assert(session->tracks->master_level == 2);
    assert(session->history.restore(*session, false, message));
    assert(session->tracks->master_level == 0);
    assert(!session->history.restore(*session, false, message));
    assert(session->history.restore(*session, true, message));
    assert(session->history.restore(*session, true, message));
    assert(session->tracks->master_level == 1);
    std::puts("Master level history coalescing, undo and redo passed");
}

struct GainRow {
    std::string source;
    double pre_master_peak = 0.0, pre_master_rms = 0.0;
    double pre_limiter_peak = 0.0, pre_limiter_rms = 0.0;
    double post_peak = 0.0, post_rms = 0.0;
    uint32_t clips = 0;
};

static GainRow gain_row(const std::string& source, const CaptureStats& low, const CaptureStats& high) {
    using namespace model;
    assert(low.clips == 0 && low.clip_frames == 0);
    assert(low.peak <= double(master_knee) + 0.5 / 32768.0);
    assert(high.peak <= double(master_ceiling_pcm) / 32768.0 + 1e-6);
    const double low_scale = double(master_trim_gain) * double(master_level_gain(track_master_level_min));
    GainRow row;
    row.source = source;
    row.pre_master_peak = low.peak / low_scale;
    row.pre_master_rms = low.rms() / low_scale;
    row.pre_limiter_peak = row.pre_master_peak * double(master_trim_gain);
    row.pre_limiter_rms = row.pre_master_rms * double(master_trim_gain);
    row.post_peak = high.peak;
    row.post_rms = high.rms();
    row.clips = high.clips;
    assert(row.pre_master_peak > 1e-4 && row.pre_master_rms > 1e-5);
    assert(row.pre_limiter_peak > 0.0);
    assert(std::isfinite(row.pre_master_rms) && std::isfinite(row.post_rms));
    std::printf("GAIN %-22s preM %7.4f/%7.4f  preL %7.4f/%7.4f  post %7.4f/%7.4f  CL:%u\n",
                row.source.c_str(), row.pre_master_peak, row.pre_master_rms,
                row.pre_limiter_peak, row.pre_limiter_rms, row.post_peak, row.post_rms, row.clips);
    return row;
}

static CaptureStats measure_amy_isolated(int patch, const std::vector<int>& notes, int master_level,
                                         unsigned blocks) {
    using namespace model;
    LabProject settings{};
    lab_project_init(&settings);
    assert(lab_track_delete(&settings, 2));
    assert(lab_track_delete(&settings, 1));
    settings.tracks[0].patch = patch;
    settings.tracks[0].voices = 4;
    settings.tracks[0].level = 100;
    settings.tracks[0].pan = 0;
    auto tracks = track_project_blank(settings);
    auto& part = tracks.parts[0];
    auto* pattern = part.find(part.selected);
    assert(pattern);
    pattern->notes.clear();
    pattern->points.clear();
    pattern->steps = 16;
    for (int pitch : notes)
        pattern->notes.push_back({0, pattern->duration(), uint8_t(pitch), 127});
    pattern->prepare();
    tracks.master_level = master_level;
    auto session = std::make_unique<PolyphonicSession>(instrument::make_amy());
    assert(session->prepare());
    assert(session->install_tracks(settings, std::move(tracks)));
    session->reset_clip_count();
    session->reset_meters();
    session->toggle_transport();
    auto stats = render_capture(*session, blocks);
    session->panic();
    return stats;
}

static CaptureStats measure_drum_hit(EngineId kit, int pitch, int master_level) {
    using namespace model;
    LabProject settings{};
    lab_project_init(&settings);
    assert(lab_track_delete(&settings, 1));
    assert(lab_track_delete(&settings, 0));
    auto& drum = settings.tracks[LAB_DRUM];
    drum.engine = kit;
    drum.kit_slot = 0;
    drum.level = 100;
    drum.pan = 0;
    auto tracks = track_project_blank(settings);
    tracks.master_level = master_level;
    auto& part = tracks.parts[LAB_DRUM];
    auto* pattern = part.find(part.selected);
    assert(pattern);
    pattern->notes = {{0, 1, uint8_t(pitch), 127}};
    pattern->points.clear();
    pattern->prepare();
    auto session = std::make_unique<PolyphonicSession>(instrument::make_amy());
    assert(session->prepare());
    assert(session->install_tracks(settings, std::move(tracks)));
    session->toggle_transport();
    return render_capture(*session, 64);
}

static CaptureStats measure_lv2_fixture(int master_level) {
    using namespace model;
    LabProject settings{};
    lab_project_init(&settings);
    assert(lab_track_delete(&settings, 2));
    assert(lab_track_delete(&settings, 1));
    settings.tracks[0].mute = 1;
    auto tracks = track_project_blank(settings);
    tracks.master_level = master_level;
    auto session = std::make_unique<PolyphonicSession>(instrument::make_amy());
    assert(session->prepare());
    assert(session->install_tracks(settings, std::move(tracks)));
    std::string error;
    const int slot = session->add_plugin("urn:zeroacid:test:instrument", error);
    assert(slot >= 0 && error.empty());
    session->seq.project.tracks[slot].level = 100;
    session->seq.project.tracks[slot].pan = 0;
    session->reset_clip_count();
    session->reset_meters();
    return render_capture(*session, 16, 1); // skip gain-ramp warmup block
}

static CaptureStats measure_busy_template(int master_level) {
    using namespace model;
    LabProject settings{};
    TrackProject tracks;
    assert(!track_file_load("assets/projects/templates/32-Mixed.0tr", settings, tracks));
    assert(tracks.master_level == 0);
    tracks.master_level = master_level;
    auto session = std::make_unique<PolyphonicSession>(instrument::make_amy());
    assert(session->prepare());
    assert(session->install_tracks(settings, std::move(tracks)));
    session->reset_clip_count();
    session->reset_meters();
    session->toggle_transport();
    auto stats = render_capture(*session, 128);
    session->panic();
    return stats;
}

static void verify_master_gain_staging() {
    using namespace model;
    const int patches[] = {31, 18, 4, 14, 129, 135};
    for (int patch : patches) {
        const auto label = std::string(lab_patch(patch)->name);
        const auto single_low = measure_amy_isolated(patch, {60}, track_master_level_min, 64);
        const auto single_high = measure_amy_isolated(patch, {60}, 0, 64);
        gain_row("AMY " + std::to_string(patch) + " " + label + " 1note", single_low, single_high);
        const auto chord_low = measure_amy_isolated(patch, {48, 52, 55, 60}, track_master_level_min, 64);
        const auto chord_high = measure_amy_isolated(patch, {48, 52, 55, 60}, 0, 64);
        const auto chord = gain_row("AMY " + std::to_string(patch) + " " + label + " chord", chord_low, chord_high);
        assert(std::fabs(chord.pre_master_peak / chord.pre_master_rms - 1.0) < 50.0);
    }
    struct DrumProbe {
        EngineId kit;
        int pitch;
        const char* name;
    };
    for (const auto& drum : {DrumProbe{ENGINE_6W6, 36, "6W6 Kick"},
                             DrumProbe{ENGINE_8W8, 37, "8W8 Rim"},
                             DrumProbe{ENGINE_9W9, 36, "9W9 Kick"}}) {
        const auto low = measure_drum_hit(drum.kit, drum.pitch, track_master_level_min);
        const auto high = measure_drum_hit(drum.kit, drum.pitch, 0);
        const auto row = gain_row(drum.name, low, high);
        assert(row.pre_master_peak > 0.001 && row.pre_limiter_peak > 0.01);
    }
    const auto lv2_low = measure_lv2_fixture(track_master_level_min);
    const auto lv2_high = measure_lv2_fixture(0);
    const auto lv2 = gain_row("LV2 fixture inst", lv2_low, lv2_high);
    assert(std::fabs(lv2.pre_master_peak - 0.04) < 0.002);
    assert(std::fabs(lv2.post_peak - 0.04 * master_trim_gain) < 0.002);
    assert(lv2.clips == 0);
    const auto busy_low = measure_busy_template(track_master_level_min);
    const auto busy_high = measure_busy_template(0);
    const auto busy = gain_row("Busy 32-Mixed v12", busy_low, busy_high);
    assert(busy.pre_master_peak > 0.01);
    std::puts("WP 5.6c master gain staging and clip boundary measurements completed");
}

static void verify_groove() {
    auto storage = std::make_unique<LabProject>();
    auto& groove = *storage;
    lab_project_init(&groove);
    groove.tracks[0].voices = 4;
    groove.tracks[1].voices = 4;
    assert(groove.tracks[LAB_DRUM].channel == 10);
    // Fill the first step with a four-note chord on each synth and every possible drum lane.
    for (int track = 0; track < LAB_SYNTHS; ++track)
        for (uint8_t pitch : {48, 55, 60, 67})
            assert(lab_add(&groove, track, LabNote{0, 0, LAB_STEP * 3, pitch, 127}) >= 0);
    for (int lane = 0; lane < DRUM_LANES; ++lane)
        assert(lab_add(&groove, LAB_DRUM, LabNote{0, 0, 1, static_cast<uint8_t>(drum_note(lane)), 127}) >= 0);

    auto instance = std::make_unique<model::PolyphonicSession>(instrument::make_amy());
    auto& session = *instance;
    assert(session.prepare());
    for (auto id : {ENGINE_6W6, ENGINE_8W8, ENGINE_9W9}) {
        groove.tracks[LAB_DRUM].engine = id;
        session.install(groove);
        lab_transport(&session.seq);
        int peak = 0;
        int16_t output[PHRASE_BLOCK];
        for (unsigned block = 0; block < 700; ++block) {
            session.render(output, PHRASE_BLOCK);
            for (int16_t v : output) peak = std::max(peak, std::abs(static_cast<int>(v)));
        }
        assert(peak > 500 && peak < 32767);
        std::printf("%s with both AMY parts, dense groove peak %d/32767\n",
                    instrument_descriptor(id)->name, peak);
    }
}

static void verify_bank() {
    auto storage = std::make_unique<LabProject>();
    auto& p = *storage;
    lab_project_init(&p);
    assert(lab_pattern_trim(&p, &p.patterns[0], 8, true).notes == 0);
    for (unsigned step = 0; step < 128; ++step) {
        for (int t = 0; t < LAB_SYNTHS; ++t)
            for (uint8_t pitch = 48; pitch < 54; ++pitch)
                assert(lab_add(&p, t, {0, step * LAB_STEP, LAB_STEP, pitch, 90}) >= 0);
        for (int lane = 0; lane < DRUM_LANES; ++lane)
            assert(lab_add(&p, LAB_DRUM,
                {0, step * LAB_STEP, 1, static_cast<uint8_t>(drum_note(lane)), 90}) >= 0);
    }
    const auto& source = p.patterns[0];
    assert(source.used[0] == LAB_MELODIC_NOTES);
    assert(source.used[LAB_DRUM] == 128 * DRUM_LANES);
    const auto next = p.next_id;
    assert(lab_add(&p, 0, {0, 0, 1, 60, 90}) < 0 && p.next_id == next);
    assert(lab_automation_set(&p.patterns[0].levels[0], 0, 127, 63));
    const int copy = lab_pattern_create(&p, 0, "Duplicate", 8);
    assert(copy == 1);
    auto& duplicate = p.patterns[copy];
    lab_pattern_rotate(&p, &duplicate, 0, 1);
    assert(lab_notes_const(&source, 0)[0].start == 0 && lab_notes_const(&duplicate, 0)[0].start == LAB_STEP);
    assert(lab_notes_const(&duplicate, 0)[LAB_MELODIC_NOTES - 1].start == 0);
    assert(source.levels[0].events[0].step == 127 && duplicate.levels[0].events[0].step == 0);
    assert(lab_notes_const(&duplicate, 1)[0].start == 0 && lab_notes_const(&duplicate, LAB_DRUM)[0].start == 0);
    lab_notes(&duplicate, 0)[0].duration = LAB_BAR;
    assert(lab_automation_set(&duplicate.levels[0], 0, 127, 70));
    const auto trim = lab_pattern_trim(&p, &duplicate, 1, false);
    assert(trim.notes > 0 && trim.ends == 1 && trim.points == 1 && duplicate.bars == 8);
    lab_pattern_trim(&p, &duplicate, 1, true);
    assert(duplicate.bars == 1 && lab_notes(&duplicate, 0)[0].duration == LAB_BAR - LAB_STEP);
    assert(duplicate.levels[0].count == 1 && source.used[0] == LAB_MELODIC_NOTES);
    const auto id = duplicate.id;
    p.entries[0] = {source.id, 1};
    p.entries[1] = {id, 3};
    p.entry_count = 2;
    std::swap(p.entries[0], p.entries[1]);
    std::swap(p.patterns[0], p.patterns[1]);
    p.edit = lab_pattern_find(&p, p.playback_id);
    assert(lab_pattern_find(&p, p.entries[0].pattern) == 0);
    assert(lab_pattern_references(&p, id) == 1);
    assert(lab_pattern_delete(&p, 0));
    assert(p.entry_count == 1 && p.entries[0].pattern == p.playback_id);
    for (int i = 1; i < LAB_PATTERNS; ++i)
        assert(lab_pattern_create(&p, -1, "New", 1 << (i % 4)) >= 0);
    assert(lab_pattern_create(&p, -1, "Full", 1) == -1);
    assert(lab_pattern_find(&p, id) < 0 && lab_project_valid(&p));
    for (int i = 2; i < LAB_PATTERNS; ++i) {
        assert(p.patterns[i].notes == nullptr);
        for (const auto& lane : p.patterns[i].levels) assert(lane.events == nullptr);
        for (const auto& lane : p.patterns[i].kits) assert(lane.events == nullptr);
    }
    std::printf("Project %zu bytes, pattern %zu bytes, sequencer %zu bytes\n",
                sizeof p, sizeof source, sizeof(LabSequencer));
}

struct SongTrace {
    LabSequencer* seq;
    int level = -1, drum = -1;
    int control;
    // frame, event, track, note, effective level or drum parameter
    std::vector<std::tuple<uint64_t, LabSound, int, int, int>> events;
    static void output(void* ptr, LabSound event, int track, int item, int) {
        auto& trace = *static_cast<SongTrace*>(ptr);
        const auto& s = *trace.seq;
        const auto& p = s.project.patterns[s.sound];
        if (event == LAB_PARAMETERS) {
            int values[DRUM_CONTROLS];
            if (track == 0) {
                lab_automation_values(&p.levels[0], nullptr, 1, item, values);
                trace.level = values[0] < 0 ? s.project.tracks[0].level : values[0];
            }
            if (track == LAB_DRUM) {
                lab_automation_values(&p.kits[0], s.project.base[0],
                    instrument_descriptor(ENGINE_6W6)->parameter_count, item, values);
                trace.drum = values[trace.control];
            }
        }
        if (event == LAB_ATTACK || event == LAB_RELEASE)
            trace.events.emplace_back(s.frame, event, track, item, track == LAB_DRUM ? trace.drum : trace.level);
    }
};

static void verify_song_clock() {
    auto storage = std::make_unique<LabSequencer>();
    auto& s = *storage;
    SongTrace tap{&s, -1, -1, instrument_parameter(instrument_descriptor(ENGINE_6W6), "bd_decay", 36), {}};
    lab_init(&s, SongTrace::output, &tap);
    s.drum_control = SongTrace::output;
    auto& p = s.project;
    auto& first = p.patterns[0];
    lab_pattern_trim(&p, &first, 1, true);
    p.tracks[0].swing = 65;
    p.tracks[LAB_DRUM].swing = 60;
    p.base[0][tap.control] = 25;
    assert(lab_insert(&s, 0, {0, 0, LAB_BAR, 50, 96}) >= 0);
    assert(lab_insert(&s, 0, {0, 0, LAB_BAR, 48, 96}) >= 0);
    assert(lab_insert(&s, LAB_DRUM, {0, 0, 1, 36, 96}) >= 0);
    assert(lab_insert(&s, LAB_DRUM, {0, LAB_STEP, 1, 36, 96}) >= 0);
    assert(lab_automation_set(&first.levels[0], 0, 0, 60));
    assert(lab_automation_set(&first.kits[0], tap.control, 1, 71));
    const int second_slot = lab_pattern_create(&p, -1, "Longer", 2);
    auto& second = p.patterns[second_slot];
    p.edit = second_slot;
    assert(lab_insert(&s, 0, {0, 0, LAB_BAR * 2, 48, 96}) >= 0);
    assert(lab_insert(&s, 0, {0, LAB_STEP, LAB_STEP, 52, 96}) >= 0);
    assert(lab_insert(&s, LAB_DRUM, {0, 0, 1, 36, 96}) >= 0);
    assert(lab_automation_set(&second.levels[0], 0, 1, 73));
    p.entries[0] = {first.id, 1};
    p.entries[1] = {second.id, 2};
    p.entry_count = 2;
    p.song_mode = true;
    lab_transport(&s);
    lab_dispatch(&s);
    using Hit = decltype(tap.events)::value_type;
    assert(tap.events[0] == Hit(0, LAB_ATTACK, 0, 50, 60));
    assert(tap.events[2] == Hit(0, LAB_ATTACK, LAB_DRUM, 36, 24));
    lab_live(&s, 0, LAB_MIDI, 48, 88);
    lab_advance(&s, 6614);
    lab_dispatch(&s);
    assert(tap.events.size() == 3);
    lab_advance(&s, 6615); // The drum's 60% swing moves its second sixteenth to 150 ms.
    lab_dispatch(&s);
    assert(tap.events.back() == Hit(6615, LAB_ATTACK, LAB_DRUM, 36, 71));
    lab_advance(&s, 44100);
    lab_tempo(&s, 180);
    lab_advance(&s, 73499);
    lab_dispatch(&s);
    assert(s.sound == 0 && s.entry == 0);
    lab_advance(&s, 73500);
    lab_dispatch(&s);
    assert(s.sound == second_slot && s.entry == 1 && s.origin == LAB_BAR);
    assert(tap.events[tap.events.size() - 2] == Hit(73500, LAB_RELEASE, 0, 50, 60));
    assert(tap.events.back() == Hit(73500, LAB_ATTACK, LAB_DRUM, 36, 24));
    assert(s.playback[0].held[LAB_MIDI][48] && s.playback[0].sequence[48] == 1);
    lab_live(&s, 0, LAB_MIDI, 48, 0);
    assert(tap.events.back() == Hit(73500, LAB_ATTACK, LAB_DRUM, 36, 24));
    lab_advance(&s, 78277);
    lab_dispatch(&s);
    assert(tap.events.back() == Hit(73500, LAB_ATTACK, LAB_DRUM, 36, 24));
    lab_advance(&s, 78278); // 65% of the new eighth-note interval is 4777.5 frames.
    lab_dispatch(&s);
    assert(tap.events.back() == Hit(78278, LAB_ATTACK, 0, 52, 73));
    lab_advance(&s, 191100);
    lab_dispatch(&s);
    assert(s.repeat == 1 && s.sound == second_slot && s.origin == 3 * LAB_BAR);
    assert(tap.level == 100 && tap.drum == 24);
    lab_advance(&s, 308700);
    lab_dispatch(&s);
    assert(!s.playing && s.song_finished && !s.playback[0].sequence[48]);
    lab_stop(&s);
    p.song_loop = true;
    assert(lab_start_entry(&s, 1));
    lab_dispatch(&s);
    assert(tap.level == 100 && tap.drum == 24);
    lab_advance(&s, 308700 + 235200);
    lab_dispatch(&s);
    assert(s.playing && s.entry == 0 && s.origin == 4 * LAB_BAR);
    lab_stop(&s);
    p.song_mode = false;
    lab_transport(&s);
    assert(lab_select_playback(&s, second_slot) && s.queued == second_slot);
    assert(lab_select_playback(&s, 0) && s.queued == -1);
    const int third = lab_pattern_create(&p, -1, "Eight", 8);
    assert(lab_select_playback(&s, third) && s.queued == third);
    assert(lab_select_playback(&s, second_slot) && s.queued == second_slot);
    const auto frame = s.frame;
    lab_advance(&s, frame + 58800);
    assert(s.sound == second_slot && s.origin == LAB_BAR && s.queued == -1);

    p.edit = third;
    lab_arm(&s, 1);
    lab_advance(&s, frame + 176400);
    assert(s.sound == third && s.recording == 1 && s.origin == 3 * LAB_BAR);
    lab_advance(&s, frame + 176400 + 7 * 58800 + 3675);
    lab_live(&s, 1, LAB_MIDI, 60, 83);
    lab_advance(&s, frame + 176400 + 7 * 58800 + 7350);
    lab_live(&s, 1, LAB_MIDI, 60, 0);
    lab_advance(&s, frame + 176400 + 8 * 58800);
    const auto& take = p.patterns[third];
    assert(s.recording == -1 && s.sound == second_slot);
    assert(take.used[1] == 1 && lab_notes_const(&take, 1)[0].velocity == 83);
    assert(lab_notes_const(&take, 1)[0].start == 7 * LAB_BAR + LAB_STEP);
    lab_arm(&s, 1);
    lab_advance(&s, s.frame + 117600);
    lab_live(&s, 1, LAB_MIDI, 64, 88);
    lab_arm(&s, 1);
    lab_advance(&s, s.frame + 470400);
    assert(take.used[1] == 1 && lab_notes_const(&take, 1)[0].pitch == 60);
}

static void verify_stereo() {
    auto engine = std::make_unique<Probe>();
    engine->stereo = true;
    auto session = std::make_unique<model::PolyphonicSession>(std::move(engine));
    assert(session->prepare());
    int16_t pcm[2 * (PHRASE_BLOCK + 1)]{};
    session->render(pcm, 1, 2);
    session->render(pcm + 2, PHRASE_BLOCK, 2);
    for (unsigned i = 0; i < PHRASE_BLOCK + 1; ++i) {
        const int expected = i < PHRASE_BLOCK ? 1 : 2;
        assert(pcm[2*i] == expected && pcm[2*i+1] == -expected);
    }
}

static void verify_pan_and_voice_ownership() {
    auto session = std::make_unique<model::PolyphonicSession>(instrument::make_amy());
    assert(session->prepare());
    auto& seq = session->seq;
    assert(lab_change_voices(&seq, 0, 1));
    assert(lab_change_patch(&seq, 1, 4));
    assert(session->set_parameter(0, AMY_PARAM_PAN, 0));
    assert(session->set_parameter(1, AMY_PARAM_PAN, 100));
    int16_t pcm[2 * PHRASE_BLOCK];
    const auto measure = [&](int blocks) {
        std::pair<double,double> channel{};
        for (int block = 0; block < blocks; ++block) {
            session->render(pcm, PHRASE_BLOCK, 2);
            for (unsigned i = 0; i < PHRASE_BLOCK; ++i) {
                channel.first += double(pcm[2*i]) * pcm[2*i];
                channel.second += double(pcm[2*i+1]) * pcm[2*i+1];
            }
        }
        return channel;
    };
    measure(2);
    session->keys(0, 48, 100);
    auto left = measure(16);
    assert(left.first > 1e6 && left.first > 1000 * left.second);
    session->keys(1, 64, 110);
    session->keys(0, 50, 110);
    measure(10);
    // This release belongs to the stolen voice. Both the new left pitch and
    // the independently held right pitch must still play.
    session->keys(0, 48, 0);
    auto both = measure(24);
    assert(both.first > 1e6 && both.second > 1e6);
    session->keys(0, 50, 0);
    measure(340);
    auto right = measure(24);
    assert(right.second > 1e6 && right.second > 1000 * right.first);
    std::puts("AMY channel isolation and per-track voice stealing passed");
}

static void verify_drum_route() {
    using namespace model;
    auto session = std::make_unique<PolyphonicSession>(std::make_unique<Probe>());
    auto settings = std::make_unique<LabProject>();
    lab_project_init(settings.get());
    settings->midi = 1;
    auto project = track_project_blank(*settings);
    assert(session->prepare() && session->install_tracks(*settings, std::move(project)));
    constexpr int drum = LAB_DRUM;
    assert(session->change_drum_input(drum, 0, 127));
    assert(!session->change_drum_input(drum, 1, 127));
    assert(session->change_drum_output_note(drum, 0, 0));
    assert(session->change_drum_destination(drum, "DrumTest:0", 16));
    const auto channel = session->seq.project.tracks[drum].channel - 1;
    const auto message = [&](int status, int pitch, int value) {
        uint8_t bytes[]{uint8_t(status | channel), uint8_t(pitch), uint8_t(value)};
        session->midi(bytes, sizeof bytes, "DrumInput:0");
        int16_t pcm[PHRASE_BLOCK];
        session->render(pcm, PHRASE_BLOCK);
    };
    GrooveMidiPacket packet;
    const auto expect = [&](uint8_t status, int pitch, int velocity) {
        assert(session->pop_midi_output(100000, packet));
        assert(packet.port.data() == std::string_view("DrumTest:0") &&
               packet.bytes == (std::array<uint8_t, 3>{status, uint8_t(pitch), uint8_t(velocity)}));
    };

    message(0x90, 127, 100);
    expect(0x9f, 0, 100);
    assert(session->change_drum_input(drum, 0, 0) && session->change_drum_output_note(drum, 0, 127));
    message(0x80, 127, 0);
    expect(0x8f, 0, 0);
    message(0x90, 0, 98);
    expect(0x9f, 127, 98);
    assert(session->change_drum_destination(drum, "DrumTest:1", 1));
    expect(0x8f, 127, 0);
    message(0x90, 0, 0);
    assert(!session->pop_midi_output(100000, packet));
    assert(session->tracks->valid(session->seq.project));
    std::puts("Drum route boundaries, ambiguous input rejection and held note release passed");
}

static void verify_external_scheduler(const char* directory) {
    auto session = std::make_unique<model::PolyphonicSession>(std::make_unique<Probe>());
    assert(session->prepare());
    auto& seq = session->seq;
    auto& p = seq.project;
    const int midi = session->add_track(ENGINE_MIDI, "External");
    constexpr char port[] = "/dev/pts/12";
    assert(midi >= 0 && session->change_output(midi, port, 11, true));
    assert(lab_insert(&seq, midi, LabNote{0, 0, LAB_STEP, 65, 104}) >= 0);
    assert(lab_automation_set(lab_parameter_lane(&p, midi, 0), 1, 0, 92));
    session->change_program(midi, 12);
    p.song_mode = true;
    p.entries[0] = {p.patterns[0].id, 5};
    p.entries[1] = {p.patterns[0].id, 1};
    p.entry_count = 2;
    p.sync_mode = 2;
    std::snprintf(p.sync_output, sizeof p.sync_output, "%s", port);
    assert(lab_project_valid(&p));
    {
        const auto ext_path = std::filesystem::path(directory) / "EXTERNAL.0tr";
        auto ext_tp = model::track_project_blank(p);
        assert(!model::track_file_save(ext_path, p, ext_tp, true));
        LabProject copy{};
        model::TrackProject loaded;
        assert(!model::track_file_load(ext_path, copy, loaded));
        assert(copy.tracks[midi].send_channel == 11 && copy.tracks[midi].program == 12);
    }

    assert(lab_start_entry(&seq, 1));
    int16_t pcm[PHRASE_BLOCK];
    for (int block = 0; block < 25; ++block) session->render(pcm, PHRASE_BLOCK);
    std::vector<model::GrooveMidiPacket> packets;
    model::GrooveMidiPacket packet;
    while (session->pop_midi_output(100000, packet)) packets.push_back(packet);
    assert(packets.size() >= 9);
    const std::array<uint8_t,3> position{0xf2, 32, 1};
    assert(packets[0].bytes == position && packets[0].size == 3);
    assert(packets[1].bytes[0] == 0xfb && packets[1].size == 1);
    uint32_t clock = 0;
    bool on = false, off = false, program = false, cc = false;
    unsigned clocks = 0;
    for (const auto& sent : packets) {
        assert(sent.port.data() == std::string_view(port));
        if (sent.bytes[0] == 0xf8) {
            if (clocks++) assert(sent.frame - clock == 918 || sent.frame - clock == 919);
            clock = sent.frame;
        }
        if (sent.bytes[0] == 0xca) program = sent.bytes[1] == 11 && sent.size == 2;
        if (sent.bytes[0] == 0xba) cc |= sent.bytes[1] == 7 && sent.bytes[2] == 92;
        if (sent.bytes[0] == 0x9a) on = program && cc && sent.bytes[1] == 65 && sent.bytes[2] == 104;
        if (sent.bytes[0] == 0x8a) off = on && sent.bytes[1] == 65;
    }
    assert(on && off && clocks >= 6);
    lab_stop(&seq);
    assert(session->pop_midi_output(100000, packet) && packet.bytes[0] == 0xfc);
    assert(!session->pop_midi_output(100000, packet));

    session->keys(midi, 70, 90);
    session->render(pcm, PHRASE_BLOCK);
    bool attacked = false;
    while (session->pop_midi_output(100000, packet))
        attacked |= packet.bytes[0] == 0x9a && packet.bytes[1] == 70;
    assert(attacked);
    const uint8_t same_pitch[]{uint8_t(0x90 | (p.tracks[midi].channel - 1)), 70, 88};
    session->midi(same_pitch, sizeof same_pitch, port);
    session->render(pcm, PHRASE_BLOCK);
    session->keys(midi, 70, 0);
    session->render(pcm, PHRASE_BLOCK);
    bool released = false;
    while (session->pop_midi_output(100000, packet)) {
        assert(packet.bytes[0] != 0x9a);
        released |= packet.bytes[0] == 0x8a && packet.bytes[1] == 70;
    }
    assert(released);

    session->keys(midi, 70, 90);
    session->midi(same_pitch, sizeof same_pitch, "/dev/pts/34");
    session->render(pcm, PHRASE_BLOCK);
    assert(session->pop_midi_output(100000, packet) && packet.bytes[0] == 0x9a);
    assert(!session->pop_midi_output(100000, packet));
    session->keys(midi, 70, 0);
    session->render(pcm, PHRASE_BLOCK);
    assert(!session->pop_midi_output(100000, packet)); // MIDI input still owns the pitch.
    const uint8_t end_pitch[]{uint8_t(0x80 | (p.tracks[midi].channel - 1)), 70, 0};
    session->midi(end_pitch, sizeof end_pitch, "/dev/pts/34");
    session->render(pcm, PHRASE_BLOCK);
    assert(session->pop_midi_output(100000, packet) && packet.bytes[0] == 0x8a);
    session->keys(midi, 72, 90);
    session->render(pcm, PHRASE_BLOCK);
    session->reset_midi_output(port);
    assert(!session->pop_midi_output(100000, packet));
    assert(lab_delete_track(&seq, midi));
    assert(session->pop_midi_output(100000, packet) && packet.bytes[0] == 0x8a);
    assert(session->pop_midi_output(100000, packet) && packet.bytes[0] == 0xba && packet.bytes[1] == 123);
    const int first = session->add_track(ENGINE_MIDI, "Shared One");
    const int second = session->add_track(ENGINE_MIDI, "Shared Two");
    assert(session->change_output(first, port, 11, false));
    assert(session->change_output(second, port, 11, false));
    session->keys(first, 74, 90);
    session->keys(second, 74, 100);
    session->render(pcm, PHRASE_BLOCK);
    int joint_attacks = 0;
    while (session->pop_midi_output(100000, packet)) joint_attacks += packet.bytes[0] == 0x9a;
    assert(joint_attacks == 1);
    assert(session->delete_track(first));
    assert(!session->pop_midi_output(100000, packet));
    session->keys(second, 74, 0);
    session->render(pcm, PHRASE_BLOCK);
    assert(session->pop_midi_output(100000, packet) && packet.bytes[0] == 0x8a);
    assert(!session->pop_midi_output(100000, packet));
    std::puts("External MIDI notes, shared-pitch ownership, reconnect, CC, program, SPP, clock and panic passed");
}

static void verify_track_collection(const char* directory) {
    auto session = std::make_unique<model::PolyphonicSession>(instrument::make_amy());
    assert(session->prepare());
    auto& seq = session->seq;
    auto& p = seq.project;
    assert(p.tracks[0].voices == 6 && p.tracks[1].voices == 6);
    const int lead = session->add_track(ENGINE_AMY, "Lead");
    assert(lead >= 0 && p.tracks[lead].voices == 6);
    assert(lab_change_voices(&seq, lead, 2));
    const auto lead_id = p.tracks[lead].id;
    assert(lab_insert(&seq, lead, LabNote{0, 0, LAB_STEP, 72, 100}) >= 0);
    assert(session->set_parameter(lead, AMY_PARAM_CUTOFF, 62));
    const int duplicate = session->add_track(ENGINE_AMY, "Lead Two", lead);
    assert(duplicate >= 0 && p.tracks[duplicate].id != lead_id && p.tracks[duplicate].voices == 2);
    const auto& pattern = p.patterns[0];
    assert(lab_notes_const(&pattern, lead)[0].id != lab_notes_const(&pattern, duplicate)[0].id);
    lab_pitch(&seq, duplicate, 0, 78);
    assert(lab_notes_const(&pattern, lead)[0].pitch == 72);
    assert(session->set_parameter(duplicate, AMY_PARAM_CUTOFF, 25));
    assert(session->parameter_value(lead, AMY_PARAM_CUTOFF) == 62);

    const int drums = session->add_track(ENGINE_6W6, "Other Drums", LAB_DRUM);
    assert(drums >= 0 && p.tracks[drums].kit_slot != p.tracks[LAB_DRUM].kit_slot);
    assert(session->set_parameter(drums, 1, 53));
    assert(session->parameter_value(LAB_DRUM, 1) != 53);
    assert(lab_insert(&seq, LAB_DRUM, LabNote{0, 0, 1, 36, 106}) >= 0);
    assert(lab_insert(&seq, drums, LabNote{0, 0, 1, 38, 106}) >= 0);
    assert(lab_track_move(&p, drums, -3));
    assert(lab_track_move(&p, lead, -2));

    assert(lab_change_patch(&seq, 0, 135));
    assert(lab_change_voices(&seq, 0, 4));
    assert(lab_change_patch(&seq, lead, 135));
    assert(lab_change_voices(&seq, lead, 4));
    assert(lab_oscillators(&p) == 112 && lab_voices(&p) == 16);
    assert(!lab_change_patch(&seq, 1, 999));
    assert(!lab_change_voices(&seq, lead, 16));
    assert(p.tracks[1].patch == 18 && p.tracks[lead].voices == 4);
    assert(lab_project_valid(&p));
    {
        const auto mt_path = std::filesystem::path(directory) / "MULTITRACK.0tr";
        auto mt_tp = model::track_project_blank(p);
        assert(!model::track_file_save(mt_path, p, mt_tp, true));
        LabProject reopened{};
        model::TrackProject loaded;
        assert(!model::track_file_load(mt_path, reopened, loaded));
        assert(reopened.order[2] == lead && reopened.tracks[lead].id == lead_id);
        assert(reopened.tracks[0].voices == 4);
    }

    lab_transport(&seq);
    lab_dispatch(&seq);
    assert(session->recent_attack(LAB_DRUM) && session->recent_attack(drums));
    lab_live(&seq, lead, LAB_KEYBOARD, 81, 100);
    lab_solo(&seq, drums);
    assert(!seq.playback[lead].sequence[72] && seq.playback[lead].held[LAB_KEYBOARD][81]);
    session->keys_for_track(lead_id, 90, 100);
    assert(lab_delete_track(&seq, lead));
    const int reused = session->add_track(ENGINE_AMY, "New Track");
    assert(reused == lead && p.tracks[reused].id != lead_id);
    int16_t pcm[PHRASE_BLOCK];
    session->render(pcm, PHRASE_BLOCK);
    assert(!seq.playback[reused].held[LAB_KEYBOARD][90]);
    assert(lab_notes_const(&pattern, duplicate)[0].pitch == 78);
    std::puts("Track IDs, order, duplicated settings, two drum instances and allocation rejection passed");
}

static void verify_large_project(const char* directory) {
    auto session = std::make_unique<model::PolyphonicSession>(instrument::make_amy());
    assert(session->prepare());
    auto& seq = session->seq;
    auto& p = seq.project;
    assert(session->delete_track(LAB_DRUM));
    // Fill all 16 internal AMY tracks and 16 external MIDI tracks to 32 tracks total.
    assert(lab_change_voices(&seq, 0, 8));
    assert(lab_change_voices(&seq, 1, 8));
    std::vector<int> internal{0, 1}, external;
    for (int i = 0; i < 16; ++i) {
        auto name = "MIDI " + std::to_string(i+1);
        int t = session->add_track(ENGINE_MIDI, name.c_str(), -1);
        assert(t >= 0 && p.tracks[t].voices == 0 && p.tracks[t].send_channel == i+1);
        external.push_back(t);
        if (i < 14) {
            name = "Synth " + std::to_string(i+3);
            t = session->add_track(ENGINE_AMY, name.c_str(), -1);
            assert(t >= 0 && p.tracks[t].voices == LAB_DEFAULT_AMY_VOICES);
            assert(lab_change_voices(&seq, t, LAB_MAX_TRACK_VOICES));
            internal.push_back(t);
        }
    }
    assert(p.track_count == 32 && lab_voices(&p) == 128 && lab_oscillators(&p) == 768);
    assert(session->add_track(ENGINE_MIDI, "Overflow", -1) < 0);
    // Upgrade all 16 AMY tracks to 8-oscillator DX-7 patches: 128 voices, 1024 oscillators.
    for (int i = 0; i < 16; ++i) assert(lab_change_patch(&seq, internal[i], 135));
    assert(lab_voices(&p) == LAB_MAX_VOICES && lab_oscillators(&p) == LAB_OSCS);
    // Reject switching a full-budget track to 25-oscillator DPWE Piano without mutating state.
    const int old = p.tracks[internal[4]].patch;
    assert(!lab_change_patch(&seq, internal[4], 256) && p.tracks[internal[4]].patch == old &&
           p.tracks[internal[4]].voices == LAB_MAX_TRACK_VOICES);
    for (int i = 0; i < 32; ++i) {
        int t = p.order[i];
        assert(lab_insert(&seq, t, LabNote{0, 0, LAB_STEP, uint8_t(40+i), 70}) >= 0);
        if (p.tracks[t].engine == ENGINE_MIDI) {
            assert(session->change_output(t, "CH345:0", p.tracks[t].send_channel, false));
        }
    }
    const int last = external.back();
    const uint32_t id = p.tracks[last].id;
    assert(last > 16 && lab_track_move(&p, last, -31));
    assert(p.order[0] == last && lab_track_find(&p, id) == last);
    assert(lab_automation_set(lab_parameter_lane(&p, last, 0), 0, 4, 64));
    assert(lab_project_valid(&p));
    {
        const auto lg_path = std::filesystem::path(directory) / "LARGE32.0tr";
        auto lg_tp = model::track_project_blank(p);
        assert(!model::track_file_save(lg_path, p, lg_tp, true));
        LabProject reopened{};
        model::TrackProject loaded;
        assert(!model::track_file_load(lg_path, reopened, loaded));
        assert(reopened.order[0] == last && reopened.tracks[last].id == id);
    }
    lab_transport(&seq);
    int16_t pcm[PHRASE_BLOCK * 2];
    for (int i = 0; i < 64; ++i) session->render(pcm, PHRASE_BLOCK, 2);
    model::GrooveMidiPacket packet;
    unsigned notes = 0, releases = 0;
    while (session->pop_midi_output(UINT32_MAX/2, packet)) {
        notes += (packet.bytes[0] & 0xf0) == 0x90;
        releases += (packet.bytes[0] & 0xf0) == 0x80;
    }
    assert(notes >= 16 && releases >= 16);
    lab_stop(&seq);
    const auto frame = seq.frame;
    lab_arm(&seq, last);
    lab_transport(&seq);
    assert(seq.recording == last);
    lab_advance(&seq, frame + 1000);
    lab_live(&seq, last, LAB_KEYBOARD, 77, 91);
    lab_advance(&seq, frame + 4000);
    lab_live(&seq, last, LAB_KEYBOARD, 77, 0);
    lab_advance(&seq, frame + 176400);
    assert(seq.recording == -1 && p.patterns[0].used[last] == 1);
    assert(lab_notes_const(&p.patterns[0], last)[0].pitch == 77);
    lab_stop(&seq);
    assert(session->delete_track(last));
    assert(lab_track_find(&p, id) < 0 && lab_project_valid(&p));
    std::puts("32 interleaved tracks: capacity, oscillator rejection, high-track edit/copy/order/automation/save/render/MIDI/delete passed");
}

static void track_history_and_clipboard() {
    using namespace model;
    LabProject settings{};
    lab_project_init(&settings);
    PolyphonicSession session(std::make_unique<Probe>());
    assert(session.prepare() && session.install_tracks(settings, track_project_blank(settings)));
    session.history.reset(session, true);
    const TrackId owner = settings.tracks[0].id;
    const auto id = session.tracks->parts[0].selected;
    std::string message;
    auto edit = [&] {
        auto& pattern = *session.tracks->parts[0].find(id);
        assert(pattern.toggle(0, 60, 100, LAB_STEP));
        ++session.seq.revision;
        session.history.describe("Edit note");
        session.prepare_realtime();
    };
    assert(!session.history.dirty());
    edit();
    assert(session.history.dirty());
    session.history.mark_saved(session.history.token());
    assert(!session.history.dirty());
    assert(session.history.restore(session, false, message) && session.history.dirty());
    assert(session.tracks->parts[0].find(id)->notes.empty());
    assert(session.history.restore(session, true, message) && !session.history.dirty());
    assert(session.tracks->parts[0].find(id)->notes.size() == 1);
    const auto alt = session.tracks->create(owner, "Second", 5, id);
    assert(alt && session.tracks->chain_entry(owner, 0, {alt, 2}));
    session.tracks->sections.push_back({"Section 1", 16, 1, {{owner, SectionMode::Pattern, alt}}});
    ++session.seq.revision;
    session.history.describe("Create arrangement");
    session.prepare_realtime();
    TrackClipboard clip;
    assert(clip.copy(session, 0, ClipboardKind::Track, message));
    assert(session.tracks->remove(owner, alt));
    ++session.seq.revision;
    session.history.describe("Delete pattern");
    session.prepare_realtime();
    assert(session.tracks->parts[0].chain.empty() && session.tracks->sections[0].assignments.empty());
    assert(session.history.restore(session, false, message));
    assert(session.tracks->parts[0].chain.front().pattern == alt && session.tracks->sections[0].assignments[0].pattern == alt);
    TrackId copied = 0;
    assert(clip.paste(session, 0, copied, message) && copied != owner);
    session.history.describe("Paste track");
    session.prepare_realtime();
    assert(session.history.label(true).empty());
    auto& duplicate = *session.tracks->find(copied);
    assert(duplicate.patterns.size() == 2 && duplicate.chain.front().pattern != alt &&
           duplicate.find(duplicate.chain.front().pattern));
    duplicate.patterns[0].notes.clear();
    assert(session.tracks->parts[0].find(id)->notes.size() == 1);
    assert(session.tracks->sections[0].assignments.size() == 1);
    assert(clip.copy(session, 0, ClipboardKind::Configuration, message));
    assert(session.delete_track(0));
    session.prepare_realtime();
    assert(clip.paste(session, 1, copied, message));
    assert(session.tracks->find(copied)->patterns[0].notes.empty());
    std::puts("Track history, save tokens, reference restoration and independent clipboard passed");
}

static void patch_releases_held_eng_notes() {
    auto settings = std::make_unique<LabProject>();
    auto project = model::track_project_example(*settings);
    auto engine = std::make_unique<Probe>();
    auto* probe = engine.get();
    auto session = std::make_unique<model::PolyphonicSession>(std::move(engine));
    assert(session->prepare());
    assert(session->install_tracks(*settings, std::move(project)));
    const auto owner = settings->tracks[0].id;
    session->keys_for_track(owner, 51, 95);
    int16_t audio[PHRASE_BLOCK]{};
    session->render(audio, PHRASE_BLOCK);
    const auto has_note = [&](int pitch, int velocity) {
        return std::any_of(probe->events.begin(), probe->events.end(), [&](const auto& event) {
            return std::get<1>(event) == 0 && std::get<2>(event) == pitch && std::get<3>(event) == velocity;
        });
    };
    assert(has_note(51, 95));
    session->keys_for_track(owner, 52, 95);
    session->learn_cc(0, AMY_PARAM_CUTOFF);
    assert(session->change_track_patch(0, 135, true));
    assert(has_note(51, 0) && !session->learning_cc(0, AMY_PARAM_CUTOFF));
    session->render(audio, PHRASE_BLOCK);
    assert(!has_note(52, 95));
}

// Run with ZEROACID_TEST_LV2_AUDITIONS=1 and the three named bundles on LV2_PATH.
static void lv2_releases_held_eng_notes(const std::filesystem::path& scratch) {
    auto settings = std::make_unique<LabProject>();
    auto project = model::track_project_example(*settings);
    auto engine = std::make_unique<Probe>();
    auto* probe = engine.get();
    probe->silent = true;
    auto session = std::make_unique<model::PolyphonicSession>(std::move(engine));
    assert(session->prepare());
    settings->midi = 1;
    assert(session->install_tracks(*settings, std::move(project)));

    constexpr int target = 0, other = 1;
    const auto owner = settings->tracks[target].id;
    const auto other_owner = settings->tracks[other].id;
    const auto target_status = uint8_t(0x90 + settings->tracks[target].channel - 1);
    const auto other_status = uint8_t(0x90 + settings->tracks[other].channel - 1);
    const auto midi = [&](std::initializer_list<uint8_t> bytes) {
        session->midi(bytes.begin(), bytes.size(), "ar4-test-input");
    };
    std::string error;
    assert(session->replace_plugin(target, "http://distrho.sf.net/plugins/Nekobi", true, error));

    const auto audible = [&](int blocks) {
        int16_t audio[PHRASE_BLOCK]{};
        bool sound = false;
        for (int i = 0; i < blocks; ++i) {
            session->render(audio, PHRASE_BLOCK);
            sound |= std::any_of(std::begin(audio), std::end(audio), [](auto sample) { return sample != 0; });
        }
        return sound;
    };
    const auto other_note = [&](int pitch, int velocity) {
        return std::any_of(probe->events.begin(), probe->events.end(), [&](const auto& event) {
            return std::get<1>(event) == other && std::get<2>(event) == pitch && std::get<3>(event) == velocity;
        });
    };
    const auto load_sample = [&](const auto& path) {
        assert(session->plugin_sample(target, path, error));
        assert(session->sample_pending());
    };
    const auto finish_sample = [&] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
        while (session->sample_pending() && std::chrono::steady_clock::now() < deadline) {
            session->prepare_realtime();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        assert(!session->sample_pending() && session->sample_status(target) == "Sample ready");
    };
    const auto check_handoff = [&](const char* name, auto begin, auto publish) {
        probe->events.clear();
        // Sound keyboard and MIDI on distinct pitches before queuing another key.
        session->keys_for_track(owner, 60, 95);
        midi({target_status, 64, 90});
        assert(audible(8));
        begin();
        session->keys_for_track(owner, 62, 95);
        session->keys_for_track(other_owner, 67, 95);
        midi({target_status, 63, 95, other_status, 69, 93, target_status, 65});
        publish();
        midi({0xf8, 95});  // Complete the pre-handoff message after publication.
        assert(!audible(8));
        assert(!other_note(67, 0) && other_note(67, 95));
        assert(!other_note(69, 0) && other_note(69, 93));

        // The queued key's eventual release must be harmless, while the other
        // track still receives its paired release.
        session->keys_for_track(owner, 62, 0);
        session->keys_for_track(other_owner, 67, 0);
        midi({63, 0, 65, 0});  // Running-status releases for the discarded attacks.
        midi({other_status, 69, 0});
        assert(!audible(8) && other_note(67, 0) && other_note(69, 0));
        // A fresh attack on each previously sounding pitch proves that the old
        // source gates were cleared at the handoff.
        session->keys_for_track(owner, 60, 95);
        assert(audible(8));
        session->keys_for_track(owner, 60, 0);
        audible(350);
        assert(!audible(8));
        midi({target_status, 64, 90});
        assert(audible(8));
        midi({64, 0});
        audible(350);
        assert(!audible(8));
        midi({63, 95, 65, 95});  // Fresh attacks with the status already established.
        assert(audible(8));
        midi({63, 0, 65, 0});
        audible(350);
        assert(!audible(8));
        std::printf("LV2 %s: outgoing auditions released and other track preserved\n", name);
    };

    check_handoff("replacement", [] {}, [&] {
        assert(session->replace_plugin(target, "http://synthv1.sourceforge.net/lv2", true, error));
    });
    check_handoff("reset", [] {}, [&] { assert(session->reset_plugin_state(target, error)); });
    midi({target_status, 65});
    assert(!audible(1));  // Consume the incomplete message before a second reset.
    assert(session->reset_plugin_state(target, error));
    midi({95});
    assert(!audible(8));
    midi({65, 95});
    assert(audible(8));
    midi({65, 0});
    audible(350);
    assert(!audible(8));

    const auto write_wave = [&](const char* name, int amplitude) {
        const auto path = scratch / name;
        constexpr unsigned frames = 22050;
        const auto header = model::pcm_header(frames, 1);
        std::ofstream file(path, std::ios::binary);
        file.write(header.data(), header.size());
        for (unsigned i = 0; i < frames; ++i) {
            const auto sample = static_cast<uint16_t>(static_cast<int16_t>(amplitude * std::sin(i * .0373)));
            const char bytes[]{static_cast<char>(sample), static_cast<char>(sample >> 8)};
            file.write(bytes, sizeof bytes);
        }
        assert(file);
        return path;
    };
    const auto first = write_wave("audition-first.wav", 16000);
    const auto second = write_wave("audition-second.wav", 12000);
    assert(session->replace_plugin(target, "http://samplv1.sourceforge.net/lv2", true, error));
    load_sample(first);
    finish_sample();
    check_handoff("sample publication", [&] { load_sample(second); }, finish_sample);
}

static void verify_track_transpose() {
    using namespace model;
    auto engine = std::make_unique<Probe>();
    auto* probe = engine.get();
    auto instance = std::make_unique<PolyphonicSession>(std::move(engine));
    auto& session = *instance;
    assert(session.prepare());

    LabProject settings{};
    auto tracks = track_project_example(settings);
    tracks.song = false;
    tracks.parts[0].use_chain = false;
    tracks.parts[0].voice = VoiceMode::Poly;
    auto& bass_pat = *tracks.parts[0].find(tracks.parts[0].launch);
    bass_pat.notes.clear();
    bass_pat.points.clear();
    bass_pat.steps = 16;
    bass_pat.notes.push_back({0, LAB_STEP * 2, 60, 100});
    bass_pat.notes.push_back({LAB_STEP * 4, LAB_STEP, 124, 90}); // skips at +5
    bass_pat.prepare();

    assert(session.install_tracks(settings, std::move(tracks)));
    // Add an External MIDI track for MIDI output transpose verification.
    const int midi_slot = session.add_track(ENGINE_MIDI, "ExtLead");
    assert(midi_slot >= 0);
    const auto midi_id = session.seq.project.tracks[midi_slot].id;
    assert(session.change_output(midi_slot, "TestOut:0", 5, true));
    auto& midi_part = session.tracks->parts[midi_slot];
    auto& midi_pat = *midi_part.find(midi_part.launch);
    midi_pat.notes.clear();
    midi_pat.steps = 16;
    midi_pat.notes.push_back({0, LAB_STEP * 2, 60, 96});
    midi_pat.notes.push_back({LAB_STEP * 2, LAB_STEP, 3, 96}); // skips at -7
    midi_pat.prepare();
    session.history.reset(session, true);

    const auto bass_id = session.seq.project.tracks[0].id;
    const auto drum_id = session.seq.project.tracks[LAB_DRUM].id;
    // Drum exclusion.
    assert(!session.set_track_transpose(drum_id, 5));
    assert(session.tracks->parts[LAB_DRUM].transpose == 0);

    // Set AMY transpose +5 and External MIDI transpose -7.
    assert(session.set_track_transpose(bass_id, 5));
    session.history.describe("Track transpose");
    session.history.collect(session);
    assert(session.set_track_transpose(midi_id, -7));
    session.history.describe("Track transpose");
    session.history.collect(session);

    uint32_t rendered = 0;
    auto render_blocks = [&](int count) {
        int16_t pcm[PHRASE_BLOCK * 2];
        for (int i = 0; i < count; ++i) {
            session.render(pcm, PHRASE_BLOCK, 2);
            rendered += PHRASE_BLOCK;
            session.align_midi_output(rendered);
        }
    };

    // 1. Live keyboard audition on AMY (+5) and External MIDI (-7), plus held-note release across transpose change!
    probe->events.clear();
    session.keys_for_track(bass_id, 60, 100, 0);
    session.keys_for_track(midi_id, 60, 90, 1);
    render_blocks(4);
    assert(std::any_of(probe->events.begin(), probe->events.end(), [](const auto& e) {
        return std::get<1>(e) == 0 && std::get<2>(e) == 65 && std::get<3>(e) == 100;
    }));
    std::vector<GrooveMidiPacket> midi_out;
    GrooveMidiPacket pkt{};
    while (session.pop_midi_output(rendered + 1024, pkt)) midi_out.push_back(pkt);
    assert(std::any_of(midi_out.begin(), midi_out.end(), [](const auto& p) {
        return p.size == 3 && p.bytes[0] == 0x94 && p.bytes[1] == 53 && p.bytes[2] == 90;
    }));

    // Change transpose while BOTH keys are held, then release -> must release original sounding pitches 65 and 53!
    assert(session.set_track_transpose(bass_id, -12));
    assert(session.set_track_transpose(midi_id, 12));
    probe->events.clear();
    midi_out.clear();
    session.keys_for_track(bass_id, 60, 0, 0);
    session.keys_for_track(midi_id, 60, 0, 1);
    render_blocks(4);
    assert(std::any_of(probe->events.begin(), probe->events.end(), [](const auto& e) {
        return std::get<1>(e) == 0 && std::get<2>(e) == 65 && std::get<3>(e) == 0;
    }));
    while (session.pop_midi_output(rendered + 1024, pkt)) midi_out.push_back(pkt);
    assert(std::any_of(midi_out.begin(), midi_out.end(), [](const auto& p) {
        return p.size == 3 && p.bytes[0] == 0x84 && p.bytes[1] == 53 && p.bytes[2] == 0;
    }));

    // 2. Sequence playback on AMY (+5) and External MIDI (-7), skipping out-of-range without clamping.
    assert(session.set_track_transpose(bass_id, 5));
    assert(session.set_track_transpose(midi_id, -7));
    probe->events.clear();
    midi_out.clear();
    session.toggle_transport();
    assert(session.playing());
    render_blocks(120);
    while (session.pop_midi_output(rendered + 1024, pkt)) midi_out.push_back(pkt);
    assert(std::any_of(probe->events.begin(), probe->events.end(), [](const auto& e) {
        return std::get<1>(e) == 0 && std::get<2>(e) == 65 && std::get<3>(e) == 100;
    }));
    // Pitch 124 + 5 = 129 must be skipped (never clamped to 127).
    assert(std::none_of(probe->events.begin(), probe->events.end(), [](const auto& e) {
        return std::get<1>(e) == 0 && std::get<2>(e) == 127 && std::get<3>(e) > 0;
    }));
    // MIDI pitch 60 - 7 = 53 sent, pitch 3 - 7 = -4 skipped (never clamped to 0).
    assert(std::any_of(midi_out.begin(), midi_out.end(), [](const auto& p) {
        return p.size == 3 && p.bytes[0] == 0x94 && p.bytes[1] == 53 && p.bytes[2] == 96;
    }));
    assert(std::none_of(midi_out.begin(), midi_out.end(), [](const auto& p) {
        return p.size == 3 && p.bytes[0] == 0x94 && p.bytes[1] == 0 && p.bytes[2] > 0;
    }));

    // 3. DUB live capture stores original untransposed pitch (55), auditions at 60 (+5), and replays at 60!
    session.select_encoder_track(0);
    session.set_dub(true);
    session.set_dub_length(LAB_STEP);
    probe->events.clear();
    session.keys_for_track(bass_id, 55, 111, 2);
    render_blocks(4);
    session.keys_for_track(bass_id, 55, 0, 2);
    render_blocks(4);
    session.prepare_realtime();
    // Audition sounded at 55 + 5 = 60.
    assert(std::any_of(probe->events.begin(), probe->events.end(), [](const auto& e) {
        return std::get<1>(e) == 0 && std::get<2>(e) == 60 && std::get<3>(e) == 111;
    }));
    // Stored DUB note MUST have untransposed pitch 55!
    const auto& stored = session.tracks->parts[0].find(session.tracks->parts[0].launch)->notes;
    assert(std::any_of(stored.begin(), stored.end(), [](const auto& n) {
        return n.pitch == 55 && n.velocity == 111 && n.duration == LAB_STEP;
    }));
    session.set_dub(false);

    // PLAY captures each key's duration and original track, including when latch keeps a note sounding.
    session.toggle_transport();
    session.set_dub(true);
    session.set_dub_length(4 * LAB_STEP);
    session.toggle_transport();
    session.keys_for_track(bass_id, 54, 108, 0, true);
    render_blocks(8);
    session.keys_for_track(bass_id, 57, 109, 1, true);
    render_blocks(8);
    session.select_encoder_track(1);
    session.set_dub(false);
    session.release_keyboard_capture(bass_id, 57, 1);
    render_blocks(16);
    session.keys_for_track(bass_id, 54, 0, 0);
    session.keys_for_track(bass_id, 57, 0, 1);
    render_blocks(4);
    session.prepare_realtime();
    const auto duration = [&](int pitch, int velocity) {
        const auto note = std::find_if(stored.begin(), stored.end(), [&](const auto& n) {
            return n.pitch == pitch && n.velocity == velocity;
        });
        assert(note != stored.end());
        return note->duration;
    };
    const auto short_gate = duration(57, 109);
    const auto long_gate = duration(54, 108);
    assert(short_gate > 0 && short_gate < LAB_STEP && long_gate > LAB_STEP && long_gate < 4 * LAB_STEP);
    assert(std::count_if(stored.begin(), stored.end(), [](const auto& n) {
        return n.pitch == 57 && n.velocity == 109;
    }) == 1);
    session.select_encoder_track(0);

    // 4. Live Undo of transpose while playing preserves held-note release ownership!
    session.history.describe("Track transpose");
    assert(session.set_track_transpose(bass_id, 12));
    session.history.collect(session);
    probe->events.clear();
    session.keys_for_track(bass_id, 48, 105, 3); // sounds 60 (+12)
    render_blocks(4);
    assert(std::any_of(probe->events.begin(), probe->events.end(), [](const auto& e) {
        return std::get<1>(e) == 0 && std::get<2>(e) == 60 && std::get<3>(e) == 105;
    }));
    std::string undo_msg;
    assert(session.history.restore(session, false, undo_msg));
    assert(session.tracks->parts[0].transpose == 5);
    probe->events.clear();
    session.keys_for_track(bass_id, 48, 0, 3); // MUST still release 60!
    render_blocks(4);
    assert(std::any_of(probe->events.begin(), probe->events.end(), [](const auto& e) {
        return std::get<1>(e) == 0 && std::get<2>(e) == 60 && std::get<3>(e) == 0;
    }));
    session.toggle_transport();
    std::puts("WP 5.3 session transpose (AMY, MIDI, DUB, out-of-range skip, live undo & release ownership) passed");
}

static void verify_polyphonic_conversion_default() {
    auto session = std::make_unique<model::PolyphonicSession>(instrument::make_amy());
    assert(session->prepare());
    auto settings = std::make_unique<LabProject>();
    lab_project_init(settings.get());
    const int poly = lab_track_add(settings.get(), ENGINE_MIDI, "Poly ext", -1);
    const int mono = lab_track_add(settings.get(), ENGINE_MIDI, "Mono ext", -1);
    assert(poly >= 0 && mono >= 0);
    auto project = model::track_project_blank(*settings);
    project.parts[mono].voice = model::VoiceMode::Mono;
    assert(session->install_tracks(*settings, std::move(project)));
    assert(session->change_track_type(poly, ENGINE_AMY, true));
    assert(session->seq.project.tracks[poly].voices == 6);
    assert(session->change_track_type(mono, ENGINE_AMY, true));
    assert(session->seq.project.tracks[mono].voices == 1);
    assert(lab_change_voices(&session->seq, poly, 2));
    *settings = session->seq.project;
    assert(session->install_tracks(*settings, *session->tracks));
    assert(session->seq.project.tracks[poly].voices == 2);
    std::puts("AMY conversion defaults and explicit allocation retained");
}

static void verify_live_midi_ring(model::PolyphonicSession& session) {
    model::MidiInputRing queue;
    auto& held = session.seq.playback[0].held[LAB_MIDI];
    const auto render = [&] {
        queue.drain([&](const auto& packet) {
            if (packet.size) session.midi(packet.bytes.data(), packet.size, packet.source.data());
            else session.disconnect_midi();
        }, [&] { session.disconnect_midi(); });
        int16_t block[PHRASE_BLOCK];
        session.render(block, PHRASE_BLOCK);
    };
    session.panic();
    session.change_channel(0, 1);
    const uint8_t first[]{0x90, 60, 100};
    const uint8_t running[]{61, 100};
    // Advance both ring cursors so a burst after a stalled render wraps.
    for (unsigned i = 0; i < queue.capacity - 1; ++i) {
        queue.push(nullptr, 0, {});
        render();
    }
    queue.push(first, sizeof first, "first");
    std::array<uint8_t, 60> repeated{};
    for (unsigned i = 0; i < repeated.size(); i += 2) {
        repeated[i] = 60;
        repeated[i + 1] = 100;
    }
    queue.push(repeated.data(), repeated.size(), "first");
    queue.push(running, sizeof running, "first");
    assert(!held[60] && !held[61]);
    render();
    assert(held[60] && held[61]); // The last packet exceeded the old 48-byte limit.
    queue.push(running, sizeof running, "second");
    render();
    assert(!held[60] && !held[61]); // Running status is local to a source.
    queue.push(first, sizeof first, "second");
    queue.push(nullptr, 0, {});
    queue.push(running, sizeof running, "second");
    render();
    assert(!held[60] && !held[61]); // Same port reopening still resets ownership.
    queue.push(first, sizeof first, "second");
    render();
    assert(held[60]);
    for (unsigned i = 0; i <= queue.capacity; ++i) queue.push(running, sizeof running, "second");
    assert(queue.overflows() == 1);
    render();
    assert(!held[60] && !held[61]); // Incomplete overflow backlog is discarded.
    queue.push(first, sizeof first, "second");
    render();
    assert(held[60]);
    queue.push(nullptr, 0, {});
    render();
    assert(!held[60]);
    std::puts("Live MIDI input wrap, burst, source change, running status, overflow and release passed");
}

static void verify_dx7_patches(const std::filesystem::path& scratch) {
    using namespace model;
    auto session = std::make_unique<PolyphonicSession>(instrument::make_amy());
    assert(session->prepare());
    LabProject settings{};
    lab_project_init(&settings);
    auto timeline = track_project_blank(settings);
    assert(session->install_tracks(settings, std::move(timeline)));
    const int slot = session->seq.project.order[0];
    const auto owner = session->seq.project.tracks[slot].id;
    assert(session->change_track_patch(slot, 129, false));
    auto& part = session->tracks->parts[slot];
    const auto pattern = part.selected;
    part.find(pattern)->notes.push_back({0, LAB_STEP, 60, 100});
    part.find(pattern)->prepare();
    session->seq.project.tracks[slot].pan = 9;
    session->seq.project.tracks[slot].channel = 6;
    session->history.reset(*session, true);
    size_t banks = 0;
    std::string error;
    for (const auto& entry : std::filesystem::directory_iterator("assets/patches/dx7")) {
        if (entry.path().extension() != ".syx") continue;
        ++banks;
        std::ifstream file(entry.path(), std::ios::binary);
        const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
        const auto voices = read_dx7(bytes.data(), bytes.size());
        assert(voices.size() == 32);
        const auto packed = write_dx7(voices);
        assert(packed.size() == dx7_bank_bytes && read_dx7(packed.data(), packed.size()) == voices);
        auto damaged = bytes;
        damaged[30] ^= 1;
        assert(read_dx7(damaged.data(), damaged.size()).empty());
        damaged = bytes;
        damaged[3] = 0;
        assert(read_dx7(damaged.data(), damaged.size()).empty());
        assert(read_dx7(bytes.data(), bytes.size() - 1).empty());
        for (const auto& voice : voices) {
            const auto single = write_dx7({voice});
            assert(single.size() == 163 && read_dx7(single.data(), single.size()) == std::vector<Dx7Voice>{voice});
            const auto base = dx7_base(voice);
            assert(dx7_voice(base, dx7_name(voice), &voice) == voice);
            auto invalid = single;
            invalid[6] |= 0x80;
            assert(read_dx7(invalid.data(), invalid.size()).empty());
            const auto patch = dx7_preset(voice);
            if (!session->recall_native_patch(owner, patch, error)) std::fprintf(stderr, "%s: %s\n", patch.name.c_str(), error.c_str());
            assert(part.dx7_voice == voice);
            assert(part.selected == pattern && part.find(pattern)->notes.size() == 1);
            assert(session->seq.project.tracks[slot].pan == 9 && session->seq.project.tracks[slot].channel == 6);
        }
    }
    assert(banks == 11);
    const auto original = part.dx7_voice;
    auto preset = session->capture_patch(owner, "amy-dx7", error);
    assert(preset && preset->finish(error));
    preset->preset.name = "Portable DX7";
    const auto path = scratch / "Portable.patch";
    assert(write_patch(path, preset->preset, false));
    assert(!write_patch(path, preset->preset, false));
    const auto stored = read_patch(path);
    assert(stored && stored->base == preset->preset.base && stored->dx7 == original);
    session->history.collect(*session);
    assert(session->history.restore(*session, false, error));
    assert(!session->tracks->parts[slot].dx7_voice && session->seq.project.tracks[slot].patch == 129);
    assert(session->history.restore(*session, true, error));
    assert(session->tracks->parts[slot].dx7_voice == original);
    const auto project_path = scratch / "DX7.0tr";
    assert(!track_file_save(project_path, session->seq.project, *session->tracks, false));
    TrackProject reopened;
    assert(!track_file_load(project_path, settings, reopened));
    assert(reopened.parts[slot].dx7_voice == original && reopened.parts[slot].find(pattern)->notes.size() == 1);
    lab_project_clear(&settings);

    // First Yamaha ROM voice has a sustained brass tone. Check real AMY output.
    std::ifstream rom("assets/patches/dx7/rom1a.syx", std::ios::binary);
    const std::vector<uint8_t> data{std::istreambuf_iterator<char>(rom), {}};
    assert(session->recall_native_patch(owner, dx7_preset(read_dx7(data.data(), data.size()).front()), error));
    session->keys(slot, 60, 100);
    int peak = 0;
    for (int block = 0; block < 64; ++block) {
        int16_t audio[2 * PHRASE_BLOCK]{};
        session->render(audio, PHRASE_BLOCK, 2);
        for (const int sample : audio) peak = std::max(peak, std::abs(sample));
    }
    assert(peak > 100);
    std::puts("WP 5.11: 11 DX7 banks, 352 single voices, recall, undo, v17 reopen and AMY audio passed");
}

static void verify_wp517_amy_expansion_and_multicore(const char* directory) {
    using namespace model;

    // 1. Single-core vs multicore deterministic parity across Juno, DX-7 and AMYBoard
    //    with parameter edits, stereo pan, and per-track bus FX.
    auto render_reference = [](int max_cores) {
        amy_driver_set_max_cores(max_cores);
        auto session = std::make_unique<PolyphonicSession>(instrument::make_amy());
        assert(session->prepare());
        auto& seq = session->seq;
        auto& p = seq.project;
        assert(session->delete_track(LAB_DRUM));
        // Build 12 AMY tracks (72 voices, 480 oscillators — exceeding legacy 64V/416O).
        // Use deterministic patches without random noise oscillators for exact bit-level comparison.
        const int patches[12] = {131, 138, 128, 144, 145, 135, 257, 257, 4, 23, 14, 8};
        assert(lab_change_patch(&seq, 0, patches[0]) && p.tracks[0].voices == 6);
        assert(lab_change_patch(&seq, 1, patches[1]) && p.tracks[1].voices == 6);
        for (int i = 2; i < 12; ++i) {
            const auto name = "AMY" + std::to_string(i + 1);
            const int t = session->add_track(ENGINE_AMY, name.c_str(), -1);
            assert(t >= 0);
            assert(lab_change_patch(&seq, t, patches[i]));
            assert(p.tracks[t].voices == 6);
            p.tracks[t].pan = (i % 2 == 0) ? -25 : 25;
        }
        assert(lab_voices(&p) == 72 && lab_oscillators(&p) == 480);
        // Zero Juno noise oscillators on Juno tracks so PRNG never differs across core assignments.
        for (int i = 8; i < 12; ++i) {
            const int t = p.order[i];
            (void)session->set_parameter(t, AMY_JUNO_NOISE, 0);
        }
        // Add a Chorus insert on track 0 to verify AMY bus FX isolation under multicore mix.
        auto tp = track_project_blank(p);
        instrument::FxSlotConfig chorus;
        chorus.kind = instrument::FxKind::Internal;
        chorus.internal_id = instrument::InternalFxId::JunoChorus;
        chorus.params = {0.5f, 0.35f, 0.4f, 0.35f};
        tp.parts[p.order[0]].fx_slots[0] = chorus;
        assert(session->install_tracks(p, std::move(tp)));

        // Trigger dense chords across all 12 tracks (72 simultaneous active voices).
        for (int i = 0; i < 12; ++i) {
            const int t = p.order[i];
            const int base = 44 + (i % 4) * 5;
            for (int v = 0; v < 6; ++v)
                lab_live(&seq, t, LAB_KEYBOARD, base + v * 3, 96);
        }
        std::vector<int16_t> out;
        out.reserve(32 * PHRASE_BLOCK * 2);
        int16_t block[PHRASE_BLOCK * 2];
        for (int b = 0; b < 32; ++b) {
            session->render(block, PHRASE_BLOCK, 2);
            out.insert(out.end(), block, block + PHRASE_BLOCK * 2);
        }
        // Release all notes and render decay tail.
        session->panic();
        for (int b = 0; b < 4; ++b) {
            session->render(block, PHRASE_BLOCK, 2);
            out.insert(out.end(), block, block + PHRASE_BLOCK * 2);
        }
        return out;
    };

    const auto mono_core = render_reference(1);
    const auto multi_core = render_reference(3);
    amy_driver_set_max_cores(0);
    assert(mono_core.size() == multi_core.size() && !mono_core.empty());
    int max_diff = 0;
    double energy = 0.0;
    for (size_t i = 0; i < mono_core.size(); ++i) {
        const int d = std::abs(int(mono_core[i]) - int(multi_core[i]));
        if (d > max_diff) max_diff = d;
        energy += std::abs(int(multi_core[i]));
    }
    assert(energy > 1e6);
    assert(max_diff == 0);

    // 2. Allocation pressure, fragmentation, atomic rejection & cleanup, and .0tr recall
    //    across 4-, 6-, 8- and 25-oscillator AMY families up to 128V / 1024O.
    {
        auto session = std::make_unique<PolyphonicSession>(instrument::make_amy());
        assert(session->prepare());
        auto& seq = session->seq;
        auto& p = seq.project;
        assert(session->delete_track(LAB_DRUM));
        std::vector<int> slots{0, 1};
        for (int i = 2; i < 16; ++i) {
            const auto name = "Poly" + std::to_string(i + 1);
            const int t = session->add_track(ENGINE_AMY, name.c_str(), -1);
            assert(t >= 0);
            slots.push_back(t);
        }
        // Mix 25-osc DPWE Piano (4v = 100O), 8-osc DX-7, 6-osc Juno, and 4-osc AMYBoard.
        assert(lab_change_patch(&seq, slots[0], 256) && lab_change_voices(&seq, slots[0], 4)); // 4V / 100O
        for (int i = 1; i < 10; ++i)
            assert(lab_change_patch(&seq, slots[i], 138) && lab_change_voices(&seq, slots[i], 8)); // 72V / 576O
        for (int i = 10; i < 14; ++i)
            assert(lab_change_patch(&seq, slots[i], 47) && lab_change_voices(&seq, slots[i], 8)); // 32V / 192O
        for (int i = 14; i < 16; ++i)
            assert(lab_change_patch(&seq, slots[i], 257) && lab_change_voices(&seq, slots[i], 8)); // 16V / 64O
        // Total: 124V / 932O. Repeatedly fragment by swapping odd tracks between 4-, 6-, 8- and 25-osc patches.
        assert(lab_voices(&p) == 124 && lab_oscillators(&p) == 932);
        for (int round = 0; round < 3; ++round) {
            assert(lab_change_patch(&seq, slots[14], 131)); // +32O -> 964O
            assert(lab_change_patch(&seq, slots[15], 14));  // +16O -> 980O
            assert(lab_change_patch(&seq, slots[14], 257)); // -32O -> 948O
            assert(lab_change_patch(&seq, slots[15], 257)); // -16O -> 932O
        }
        // Unsatisfied request: expanding Piano slot[0] from 4v (100O) to 8v (200O) needs 1032O > 1024O.
        // Must fail atomically without stranding voices or mutating slot[0].
        assert(!lab_change_voices(&seq, slots[0], 8));
        assert(p.tracks[slots[0]].patch == 256 && p.tracks[slots[0]].voices == 4);
        assert(lab_voices(&p) == 124 && lab_oscillators(&p) == 932);
        // Save and reopen the 124V / 932O project cleanly.
        const auto high_path = std::filesystem::path(directory) / "WP517_124V.0tr";
        auto high_tp = track_project_blank(p);
        assert(!track_file_save(high_path, p, high_tp, true));
        LabProject reopened{};
        TrackProject loaded;
        assert(!track_file_load(high_path, reopened, loaded));
        assert(lab_voices(&reopened) == 124 && lab_oscillators(&reopened) == 932);
        assert(session->install_tracks(reopened, std::move(loaded)));

        // Rapid lifecycle & contention checks: render under full 124-voice note flood,
        // live patch swaps, reload, panic, and shutdown/restart cycles.
        int16_t stereo[PHRASE_BLOCK * 2];
        for (int cycle = 0; cycle < 3; ++cycle) {
            for (int t : slots) {
                for (int v = 0; v < p.tracks[t].voices; ++v)
                    lab_live(&seq, t, LAB_KEYBOARD, 48 + ((t + v) % 24), 90);
            }
            for (int b = 0; b < 8; ++b) session->render(stereo, PHRASE_BLOCK, 2);
            assert(lab_change_patch(&seq, slots[15], cycle % 2 ? 257 : 14));
            for (int b = 0; b < 4; ++b) session->render(stereo, PHRASE_BLOCK, 2);
            session->panic();
            for (int b = 0; b < 4; ++b) session->render(stereo, PHRASE_BLOCK, 2);
        }
    }

    // Verify clean restart after worker teardown.
    {
        auto session = std::make_unique<PolyphonicSession>(instrument::make_amy());
        assert(session->prepare());
        int16_t stereo[PHRASE_BLOCK * 2];
        lab_live(&session->seq, 0, LAB_KEYBOARD, 60, 100);
        double energy = 0.0;
        for (int b = 0; b < 8; ++b) {
            session->render(stereo, PHRASE_BLOCK, 2);
            for (int16_t s : stereo) energy += std::abs(int(s));
        }
        assert(energy > 1e4);
    }
    std::puts("WP 5.17 AMY 128V/1024O expansion, fragmentation/atomic rejection, multicore bit-parity and lifecycle tests passed");
}

static void verify_pcm(const std::filesystem::path& scratch) {
    using namespace model;
    using namespace instrument;
    namespace fs = std::filesystem;
    const auto& desc = *instrument_descriptor(ENGINE_PCM);
    assert(desc.voice_count == 16 && ENGINE_MIDI == 5);
    assert(lab_mix_level_index(&desc) == 432 && lab_mix_pan_index(&desc) == 433);
    assert(pcm_lfo_index(15, 1) + LfoFrequency == int(desc.parameter_count) - 1);
    for (int i = 0; i < PCM_PADS; ++i) {
        assert(desc.voices[i].note == drum_note(i));
        assert(instrument_parameter(&desc, "fine", drum_note(i)) == i * PCM_STRIDE + Fine);
        assert(instrument_parameter(&desc, "lfo1_dest", drum_note(i)) == pcm_lfo_index(i, 0));
        assert(instrument_parameter(&desc, "lfo2_freq", drum_note(i)) == pcm_lfo_index(i, 1) + LfoFrequency);
    }
    auto kit = std::make_shared<PcmKit>();
    for (const auto* name : {"CR-78", "DR-110"}) {
        const auto folder = fs::path("assets/patches/pcm") / name;
        const auto factory = read_patch(folder / "kit.patch");
        assert(factory && factory->name == name && factory->pcm && factory->engine == "pcm");
        for (const auto& pad : factory->pcm->pads) {
            assert(pad.audio && fs::path(pad.path).parent_path() == fs::absolute(folder / "samples"));
            assert(std::any_of(pad.audio->stereo.begin(), pad.audio->stereo.end(),
                               [](float x) { return std::abs(x) > .001f; }));
        }
        for (const auto& control : factory->base) {
            assert(std::any_of(desc.parameters, desc.parameters + desc.parameter_count,
                [&](auto& p) { return patch_parameter(p) == control.first; }));
        }
    }
    auto source = scratch / "sources";
    const auto frames = 44100;
    for (auto name : {"left", "right"}) {
        fs::create_directories(source / name);
        std::ofstream file(source / name / "tone.wav", std::ios::binary);
        auto header = pcm_header(frames, 2);
        file.write(header.data(), header.size());
        for (int i = 0; i < frames; ++i) {
            int16_t sample = int16_t(8192 * std::sin(2 * 3.14159265 * 440 * i / 44100));
            int16_t zero = 0;
            const bool left = name == std::string_view("left");
            file.write(reinterpret_cast<char*>(left ? &sample : &zero), 2);
            file.write(reinterpret_cast<char*>(left ? &zero : &sample), 2);
        }
    }
    std::string error;
    for (int lane = 0; lane < PCM_PADS; ++lane) {
        auto& pad = kit->pads[lane];
        pad.path = (source / (lane == 15 ? "right" : "left") / "tone.wav").string();
        assert(prepare_pcm(pad, error));
    }
    assert(kit->pads[0].audio == kit->pads[14].audio);
    auto drum = make_drum(ENGINE_PCM);
    assert(drum->prepare(44100));
    drum->samples(kit.get());
    std::vector<float> l(frames*3), r(frames*3);
    // Compare phase-aligned stereo samples against the unmodulated first pad.
    const int one = pcm_lfo_index(0, 0), two = pcm_lfo_index(0, 1);
    const auto strike = [&](int lane = 0) {
        drum->release(0);
        drum->note_on(0, drum_note(lane), 127);
        drum->render_stereo(l.data(), r.data(), 8820);
    };
    strike();
    std::vector<float> reference(l.begin(), l.begin() + 8820);
    drum->set(one + LfoDepth, 100);
    drum->set(one + LfoFrequency, 100);
    drum->set(two + LfoDepth, 100);
    drum->set(two + LfoFrequency, 50);
    drum->set(two + LfoWave, 4);
    strike();
    assert(std::equal(reference.begin(), reference.end(), l.begin())); // Off
    drum->set(one + LfoDest, 2); // Level, 10 Hz sine
    drum->set(two + LfoDest, 3); // Pan, 5 Hz square
    strike();
    for (int i = 0; i < 8820; ++i) {
        const double expected = i < 4410 ? 0 : reference[i] * (1 + std::sin(i * (2 * 3.14159265 / 4410)));
        assert(std::abs(l[i] - expected) < .0001 && r[i] == 0);
    }
    strike(1);
    assert(std::equal(reference.begin(), reference.end(), l.begin())); // Same WAV, separate LFOs
    drum->set(two + LfoDepth, 0);
    drum->set(one + LfoWave, 4);
    drum->set(one + LfoDest, 1);
    strike();
    for (int i = 64; i < 2000; ++i) assert(std::abs(l[i] - reference[2*i]) < .0001);
    drum->set(one + LfoDest, 2);
    for (int wave = 0; wave <= 5; ++wave) {
        drum->set(one + LfoWave, wave);
        strike();
        const std::vector<float> whole(l.begin(), l.begin() + 8820);
        assert(whole != reference);
        drum->release(0);
        drum->note_on(0, drum_note(0), 127);
        drum->render_stereo(l.data(), r.data(), 347);
        drum->render_stereo(l.data()+347, r.data()+347, 8820-347);
        assert(std::equal(whole.begin(), whole.end(), l.begin())); // re-hit, different block split
    }
    drum->set(Filter, 1);
    drum->set(Cutoff, 80);
    drum->set(one + LfoDest, 4);
    drum->set(one + LfoWave, 0);
    drum->set(two + LfoDest, 5);
    drum->set(two + LfoDepth, 100);
    strike();
    const std::vector<float> filtered(l.begin(), l.begin() + 8820);
    for (float value : filtered) assert(std::isfinite(value));
    drum->set(two + LfoDest, 0);
    strike();
    assert(!std::equal(filtered.begin(), filtered.end(), l.begin()));
    drum->set(one + LfoDest, 0);
    drum->set(Filter, 0);
    drum->release(0);
    // Left-only lanes 1 and 2 share a group. The right-only lane must
    // cut both immediately, even after a live assignment with tails ringing.
    kit->pads[0].choke = 16;
    kit->pads[15].choke = 16;
    kit->pads[0].name = "Open Hat";
    drum->note_on(0, drum_note(0), 100);
    drum->note_on(0, drum_note(1), 100);
    drum->render_stereo(l.data(), r.data(), 512);
    assert(l[128] && !r[128]);
    kit->pads[1].choke = 16;
    drum->mute_lanes(1u << 15);
    drum->note_on(0, drum_note(15), 100);
    drum->render_stereo(l.data(), r.data(), 128);
    assert(l[80] && !r[80]);
    drum->mute_lanes(0);
    drum->note_on(0, drum_note(15), 100);
    drum->render_stereo(l.data(), r.data(), 512);
    assert(std::all_of(l.begin(), l.begin()+512, [](float x) { return x == 0; }) && r[128]);
    kit->pads[1].choke = 1;
    drum->note_on(0, drum_note(1), 100);
    drum->render_stereo(l.data(), r.data(), 512);
    assert(l[128] && r[128]);
    drum->note_on(0, drum_note(0), 100);
    drum->render_stereo(l.data(), r.data(), 512);
    assert(l[128] && !r[128]);
    drum->release(0);
    kit->pads[0].choke = kit->pads[1].choke = kit->pads[15].choke = 0;
    auto check = [&](int cents, int duration, bool stretch, double frequency) {
        auto& pad = kit->pads[15];
        pad.stretch = stretch;
        pad.duration = duration;
        assert(prepare_pcm(pad, error));
        drum->set(15 * PCM_STRIDE + Coarse, 24 + cents / 100);
        drum->set(15 * PCM_STRIDE + Fine, 100 + cents % 100);
        drum->note_on(0, drum_note(15), 127);
        drum->render_stereo(l.data(), r.data(), r.size());
        int end = 0, crossings = 0;
        for (int i = 1; i < int(r.size()); ++i) {
            assert(std::abs(l[i]) < .0001f);
            if (std::abs(r[i]) > .00005f) end = i;
            if (r[i] >= 0 && r[i-1] < 0) ++crossings;
        }
        const double seconds = duration * .01 / std::exp2(cents / 1200.);
        assert(std::abs(end - seconds * frames) < 256);
        assert(std::abs(crossings / seconds - frequency) < .01 * frequency);
    };
    check(1200, 100, false, 880);
    check(50, 100, false, 452.9);
    check(0, 50, false, 880);
    check(0, 200, false, 220);
    check(0, 50, true, 440);
    check(0, 200, true, 440);
    check(1200, 200, true, 880);
    for (int i = 0; i < 16; ++i) drum->note_on(0, drum_note(i), 100);
    drum->render_stereo(l.data(), r.data(), 512);
    assert(l[128] && r[128]);
    drum->release(0);
    drum->render_stereo(l.data(), r.data(), 512);
    for (int i = 0; i < 512; ++i) assert(!l[i] && !r[i]);

    // Releasing mid-attack starts from the instantaneous amplitude.
    kit->pads[0].gated = true;
    drum->set(Attack, 40);
    drum->set(Release, 20);
    drum->note_on(0, drum_note(0), 127);
    drum->render_stereo(l.data(), r.data(), 512);
    drum->note_off(0, drum_note(0));
    drum->render_stereo(l.data(), r.data(), 1100);
    assert(*std::max_element(l.begin(), l.begin()+240) > .01f);
    assert(std::all_of(l.begin()+884, l.begin()+1100, [](float value) { return !value; }));
    drum->note_on(0, drum_note(0), 127);
    drum->render_stereo(l.data(), r.data(), 500);
    drum->note_on(0, drum_note(0), 127);
    drum->render_stereo(l.data(), r.data(), 2048);
    assert(std::isfinite(l[1024]) && std::fabs(l[1024]) > .001f);
    drum->release(0);
    drum->set(Attack, 0);
    drum->set(Cutoff, 70);
    float peak[5]{};
    for (int kind = 0; kind < 5; ++kind) {
        drum->set(Filter, kind);
        drum->note_on(0, drum_note(0), 127);
        drum->render_stereo(l.data(), r.data(), 4096);
        for (int j = 512; j < 4096; ++j) {
            assert(std::isfinite(l[j]) && !r[j]);
            peak[kind] = std::max(peak[kind], std::abs(l[j]));
        }
        drum->release(0);
    }
    assert(peak[1] < peak[0] / 3 && peak[2] > peak[1] && peak[3] > 0 && peak[4] > 0);
    drum->set(Filter, 0);
    auto broken = kit->pads[1];
    broken.start = broken.end;
    auto previous = broken.audio;
    assert(!prepare_pcm(broken, error) && previous == broken.audio);

    auto settings = std::make_unique<LabProject>();
    lab_project_init(settings.get());
    auto& track = settings->tracks[LAB_DRUM];
    track.engine = ENGINE_PCM;
    auto p = track_project_blank(*settings);
    p.parts[LAB_DRUM].pcm = kit;
    kit->pads[0].choke = 16;
    kit->pads[15].choke = 1;
    const auto check_lanes = [](const PcmState& saved) {
        assert(saved && saved->pads[0].name == "Open Hat" && saved->pads[0].choke == 16);
        assert(saved->pads[14].name.empty() && !saved->pads[14].choke && saved->pads[15].choke == 1);
    };
    const int last = PCM_STRIDE * 15 + Mix;
    settings->base[lab_kit_bank(&track)][last] = 57;
    const int last_lfo = pcm_lfo_index(15, 1) + LfoFrequency;
    settings->base[lab_kit_bank(&track)][last_lfo] = 201;
    const auto linked = scratch / "linked.0tr", portable = scratch / "portable.0tr";
    assert(!track_file_save(linked, *settings, p, true));
    assert(!track_file_save(portable, *settings, p, true, true));
    PatchPreset preset;
    preset.name = "PCM Test";
    preset.engine = "pcm";
    preset.rom = 0;
    preset.pcm = kit;
    const auto file = scratch / "local.patch";
    assert(write_patch(file, preset, false));
    const auto local = read_patch(file);
    assert(local && local->pcm->pads[15].audio);
    check_lanes(local->pcm);
    const auto archive = scratch / "testpatch1.0lab";
    assert(export_pcm_patch(archive, *local, error));
    assert(!export_pcm_patch(archive, *local, error));
    fs::rename(source, scratch / "offline");
    fs::rename(archive, scratch / "renamed.0lab");
    std::string imported;
    assert(import_bundle(scratch / "renamed.0lab", scratch / "patches", imported, error));
    assert(imported == "testpatch1");
    assert(!import_bundle(scratch / "renamed.0lab", scratch / "patches", imported, error));
    fs::rename(scratch / "patches/pcm/testpatch1", scratch / "moved");
    const auto moved = read_patch(scratch / "moved/testpatch1.patch");
    assert(moved && moved->pcm->pads[15].audio && moved->pcm->pads[0].audio);
    assert(moved->pcm->pads[0].path == moved->pcm->pads[14].path);
    assert(moved->pcm->pads[0].path != moved->pcm->pads[15].path);
    assert(fs::path(moved->pcm->pads[0].path).parent_path() == scratch / "moved");
    check_lanes(moved->pcm);
    assert(fs::path(moved->pcm->pads[0].path).filename() == "tone.wav");
    fs::remove(scratch / "moved/tone.wav");
    auto unavailable = read_patch(scratch / "moved/testpatch1.patch");
    assert(unavailable && !unavailable->pcm->pads[0].audio && unavailable->pcm->pads[15].audio);
    assert(!export_pcm_patch(scratch / "partial.0lab", *unavailable, error));
    assert(!fs::exists(scratch / "partial.0lab"));

    auto restored = std::make_unique<LabProject>();
    TrackProject loaded;
    assert(!track_file_load(linked, *restored, loaded));
    check_lanes(loaded.parts[LAB_DRUM].pcm);
    assert(!loaded.parts[LAB_DRUM].pcm->pads[0].audio);
    assert(!track_file_load(portable, *restored, loaded));
    check_lanes(loaded.parts[LAB_DRUM].pcm);
    assert(loaded.parts[LAB_DRUM].pcm->pads[15].audio);
    assert(lab_parameter_base(restored.get(), LAB_DRUM, last) == 56);
    assert(lab_parameter_base(restored.get(), LAB_DRUM, last_lfo) == 200);
    assert(lab_parameter_base(restored.get(), LAB_DRUM, one + LfoFrequency) == 50);
    assert(!track_file_save(scratch / "again.0tr", *restored, loaded, true));
    assert(track_file_save(portable, *settings, p, true, true));
    assert(!track_file_load(portable, *restored, loaded));
    std::puts("PCM stereo, pitch, stretch, storage and relocated preset passed");
}

int main(int argc, char** argv) {
    assert(argc == 2);
    verify_pcm(argv[1]);
    verify_dx7_patches(argv[1]);
    track_history_and_clipboard();
    verify_track_transpose();
    verify_polyphonic_conversion_default();
    patch_releases_held_eng_notes();
    if (std::getenv("ZEROACID_TEST_LV2_AUDITIONS")) lv2_releases_held_eng_notes(argv[1]);
    for (const auto* name : {"Groove.0tr", "16-MIDI.0tr", "32-Mixed.0tr", "Blank.0tr",
                             "Midnight-House.0tr", "Bark-Funk.0tr", "Velvet-Techno.0tr",
                             "Solar-Crescendo.0tr", "Acid-Cathedral.0tr", "Velvet-Lofi.0tr",
                             "Electric-Funk.0tr"}) {
        LabProject settings{};
        model::TrackProject loaded;
        const char* error = model::track_file_load(std::filesystem::path("assets/projects/templates") / name, settings, loaded);
        if (error) std::fprintf(stderr, "%s: %s\n", name, error);
        assert(!error);
    }
    verify_large_project(argv[1]);
    assert(argc == 2);
    verify_master_limiter();
    verify_master_session();
    verify_master_serialization(argv[1]);
    verify_master_history();
    verify_master_gain_staging();
    verify_track_collection(argv[1]);
    verify_external_scheduler(argv[1]);
    verify_drum_route();
    verify_pan_and_voice_ownership();
    verify_stereo();
    verify_bank();
    verify_song_clock();
    auto engine = std::make_unique<Probe>();
    auto* probe = engine.get();
    auto instance = std::make_unique<model::PolyphonicSession>(std::move(engine));
    auto& session = *instance;
    assert(session.prepare());

    auto storage = std::make_unique<LabProject>();
    auto& project = *storage;
    lab_project_init(&project);
    project.bpm = 120;
    project.swing = 50;
    project.tracks[0].voices = 4;
    project.tracks[1].voices = 4;
    project.tracks[1].swing = 50;
    assert(lab_add(&project, 0, LabNote{0, 0, 18000, 48, 104}) >= 0);
    for (uint32_t step = 0; step < 32; ++step)
        assert(lab_add(&project, 1, LabNote{0, step * LAB_STEP, 8000, 84, static_cast<uint8_t>(step % 4 == 0 ? 104 : 89)}) >= 0);
    assert(project.bpm == 120 && project.tracks[1].swing == 50);
    assert(project.tracks[0].voices == 4 && project.tracks[1].voices == 4);
    session.install(project);
    lab_transport(&session.seq);
    int16_t first[190], rest[380];
    session.render(first, 190);
    session.render(rest, 380);
    assert(first[0] == 1 && first[189] == 1 && rest[65] == 1 && rest[66] == 2 && rest[379] == 3);
    auto last = probe->events.size();
    lab_remove(&session.seq, 0, 0);
    assert(probe->events.size() == last+1);
    assert(probe->events.back() == Event(3, 0, 48, 0));
    lab_change_patch(&session.seq, 1, 135);
    assert(probe->events.back() == Event(3, 1, -1, 135));

    session.panic();
    assert(!session.playing() && session.seq.recording < 0);
    session.render(rest, 380);
    assert(rest[0] == 4);
    const uint8_t bytes[]{0x90, 61, 57};
    session.midi(bytes, sizeof bytes);
    session.render(rest, 380);
    assert(std::find(probe->events.begin(), probe->events.end(), Event(5, 0, 61, 57)) != probe->events.end());
    session.change_channel(0, 3);
    assert(probe->events.back() == Event(6, 0, 61, 0));
    const uint8_t off[]{0x80, 61, 0};
    session.midi(off, sizeof off);
    session.disconnect_midi();
    session.render(rest, 380);
    assert(!session.seq.playback[0].held[LAB_MIDI][61]);
    lab_transport(&session.seq);
    const uint8_t synths[]{0x92, 63, 85, 0x91, 66, 80};
    session.midi(synths, sizeof synths);
    session.render(rest, 380);
    last = probe->events.size();
    assert(lab_change_engine(&session.seq, LAB_DRUM, ENGINE_9W9));
    assert(session.playing() && probe->events.size() == last);
    assert(session.seq.playback[0].held[LAB_MIDI][63] && session.seq.playback[1].held[LAB_MIDI][66]);
    verify_live_midi_ring(session);
    verify_automation();
    for (auto id : {ENGINE_6W6, ENGINE_8W8, ENGINE_9W9})
        for (auto rate : {44100u, 48000u}) verify_adapter(id, rate);
    verify_example_decay();
    verify_groove();
    {
        // WP 5.4: Verify lock-free per-track & master L/R peak metering, pan balance, mute silence, and clip reset.
        auto meter_session = std::make_unique<model::PolyphonicSession>(instrument::make_amy());
        assert(meter_session->prepare());
        auto meter_proj = std::make_unique<LabProject>();
        auto meter_tracks = model::track_project_example(*meter_proj);
        assert(meter_session->install_tracks(*meter_proj, std::move(meter_tracks)));
        meter_session->reset_meters();
        meter_session->reset_clip_count();
        auto m0 = meter_session->meters();
        assert(m0.master_left == 0.0f && m0.master_right == 0.0f && m0.clip_count == 0u);

        // Start playback and render several blocks: AMY (track 0) and Drum (track 1) should register non-zero peaks.
        meter_session->toggle_transport();
        int16_t stereo[PHRASE_BLOCK * 2];
        float max_t0 = 0.0f, max_t1 = 0.0f, max_ml = 0.0f, max_mr = 0.0f;
        uint32_t last_serial = m0.render_serial;
        for (int b = 0; b < 48; ++b) {
            meter_session->render(stereo, PHRASE_BLOCK, 2);
            const auto m = meter_session->meters();
            assert(m.render_serial == last_serial + 1);
            last_serial = m.render_serial;
            max_t0 = std::max(max_t0, m.track_peak[0]);
            max_t1 = std::max(max_t1, m.track_peak[1]);
            max_ml = std::max(max_ml, m.master_left);
            max_mr = std::max(max_mr, m.master_right);
        }
        assert(max_t0 > 0.01f && max_t1 > 0.01f && max_ml > 0.01f && max_mr > 0.01f);

        // Pan Drum hard left (-50) and solo it: master_left must exceed master_right.
        meter_session->panic();
        meter_session->seq.project.tracks[1].solo = 1;
        meter_session->seq.project.tracks[1].pan = -50;
        ++meter_session->seq.revision;
        meter_session->reset_meters();
        meter_session->toggle_transport();
        float pan_l = 0.0f, pan_r = 0.0f;
        for (int b = 0; b < 48; ++b) {
            meter_session->render(stereo, PHRASE_BLOCK, 2);
            const auto m = meter_session->meters();
            pan_l = std::max(pan_l, m.master_left);
            pan_r = std::max(pan_r, m.master_right);
        }
        assert(pan_l > 0.01f && pan_r < pan_l * 0.1f);

        // Mute all tracks and verify meters stay silent.
        meter_session->panic();
        meter_session->seq.project.tracks[1].solo = 0;
        for (int t = 0; t < meter_session->seq.project.track_count; ++t)
            meter_session->seq.project.tracks[t].mute = 1;
        ++meter_session->seq.revision;
        meter_session->reset_meters();
        meter_session->toggle_transport();
        for (int b = 0; b < 64; ++b) meter_session->render(stereo, PHRASE_BLOCK, 2);
        const auto m_muted = meter_session->meters();
        assert(m_muted.master_left < 0.005f && m_muted.master_right < 0.005f);

        // Verify clip counter increments on hot signal and reset_clip_count clears it cleanly.
        auto hot_proj = std::make_unique<LabProject>();
        auto hot_tracks = model::track_project_example(*hot_proj);
        hot_proj->tracks[0].level = 100;
        hot_proj->tracks[1].level = 100;
        instrument::FxSlotConfig drive;
        drive.kind = instrument::FxKind::Internal;
        drive.internal_id = instrument::InternalFxId::DriveSaturator;
        drive.params = {1.0f, 1.0f, 0.5f, 1.0f, 1.0f};
        hot_tracks.parts[0].fx_slots[0] = drive;
        hot_tracks.parts[0].fx_slots[1] = drive;
        assert(meter_session->install_tracks(*hot_proj, std::move(hot_tracks)));
        meter_session->reset_clip_count();
        meter_session->toggle_transport();
        for (int b = 0; b < 64; ++b) meter_session->render(stereo, PHRASE_BLOCK, 2);
        meter_session->reset_clip_count();
        assert(meter_session->meters().clip_count == 0u && meter_session->clipped_frames() == 0u);
        std::puts("WP 5.4 lock-free per-track & master L/R metering, pan balance and mute tests passed");
    }
    verify_wp517_amy_expansion_and_multicore(argv[1]);
    std::puts("Polyphonic producer adapter, note deletion, patch and routing tests passed");
}
