// SPDX-License-Identifier: MIT
#include "polyphonic/project_file.h"
#include "polyphonic/session.h"
#include "polyphonic/track_file.h"
#include "wav_pcm.h"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <numeric>
#include <vector>

extern "C" void my_srand48(uint32_t);

using PCM = std::vector<int16_t>;

static PCM comparison(int patch, int parameter, int value, bool isolate = false, bool repatch = false) {
    auto engine = instrument::make_amy();
    my_srand48(12345);
    assert(engine->prepare(44100));
    assert(engine->patch(0, patch));
    assert(engine->patch(1, 135));
    engine->level(isolate ? 0 : 1, 0);
    PCM pcm(150 * PHRASE_BLOCK);
    for (int block = 0; block < 150; ++block) {
        if (block == 20 && parameter >= 0) engine->parameter(0, parameter, value);
        if (block == 25 && repatch) {
            assert(engine->patch(0, 4));
            engine->level(0, 0);
        }
        if (block == 0 || block == 90)
            for (int note : {48, 55, 60})
                engine->note_on(isolate ? 1 : 0, note, 95);
        if (block == 65)
            for (int note : {48, 55, 60}) engine->note_off(isolate ? 1 : 0, note);
        float samples[PHRASE_BLOCK];
        engine->render(samples, PHRASE_BLOCK);
        for (unsigned i = 0; i < PHRASE_BLOCK; ++i)
            pcm[block * PHRASE_BLOCK + i] = samples[i] * 32767;
    }
    return pcm;
}

static double distance(const PCM& a, const PCM& b) {
    return std::inner_product(a.begin(), a.end(), b.begin(), 0.0, std::plus<>(),
        [](int left, int right) { return static_cast<double>(std::abs(left - right)); }) / a.size();
}

static void write_pcm(const char* path, const PCM& pcm) {
    const auto header = model::mono_pcm_header(pcm.size());
    std::ofstream file(path, std::ios::binary);
    file.write(header.data(), header.size());
    for (uint16_t sample : pcm) {
        const char bytes[] = {static_cast<char>(sample), static_cast<char>(sample >> 8)};
        file.write(bytes, sizeof bytes);
    }
    assert(file.good());
}

static void compare_sounds(const char* reel_path) {
    const auto& d = *amy_descriptor();
    PCM reel;
    for (int patch : {31, 18, 4, 14, 129, 135}) {
        const auto baseline = comparison(patch, -1, -1);
        for (int p = 1; p < AMY_LEGACY_PARAMS; ++p) {
            if (!amy_parameter_available(patch, p)) continue;
            const int value = d.parameters[p].maximum;
            const auto edit = comparison(patch, p, value);
            const auto difference = distance(baseline, edit);
            std::printf("ROM %d %s: mean absolute PCM change %.2f\n", patch, d.parameters[p].id, difference);
            assert(difference > 0.25);
            if (reel_path && (patch == 31 || patch == 135)) {
                reel.insert(reel.end(), baseline.begin(), baseline.end());
                reel.insert(reel.end(), edit.begin(), edit.end());
                reel.resize(reel.size() + 4410);
            }
        }
    }
    const auto chords = comparison(31, -1, -1, true);
    assert(chords == comparison(31, AMY_PARAM_CUTOFF, 96, true));
    assert(chords == comparison(31, AMY_PARAM_RESONANCE, 125, true, true));
    if (reel_path) write_pcm(reel_path, reel);
}

static void native_panels(const std::filesystem::path& folder) {
    using namespace model;
    const auto& descriptor = *amy_descriptor();
    assert(std::string_view(descriptor.parameters[1].id) == "cutoff");
    assert(std::string_view(descriptor.parameters[10].id) == "pan");
    assert(int(AMY_PARAMS) < track_engine_parameters_max);

    for (const int patch : {31, 18, 4, 14, 129, 135}) {
        LabProject settings{};
        lab_project_init(&settings);
        settings.tracks[0].patch = patch;
        auto project = track_project_blank(settings);
        auto session = std::make_unique<PolyphonicSession>(instrument::make_amy());
        assert(session->prepare() && session->install_tracks(settings, std::move(project)));
        auto& s = *session;
        auto& part = s.tracks->parts[0];
        std::bitset<AMY_PARAMS> addresses;
        unsigned count;
        const auto* panels = amy_panels(patch, &count);
        assert(count == (patch < 128 ? 5 : 10));
        for (unsigned group = 0; group < count; ++group) {
            for (unsigned page = 0; page < panels[group].pages; ++page) {
                for (int cell : panels[group].cards[page]) {
                    if (!cell) continue;
                    const int index = cell - 1;
                    assert(!addresses.test(index) && s.control_available(0, index));
                    assert(s.control_address(0, index) == index && s.control_index(0, index) == index);
                    addresses.set(index);
                    const auto& parameter = descriptor.parameters[index];
                    assert(!s.control_text(0, index, s.control_base(0, index)).empty());
                    if (!parameter.automatable) assert(!s.control_available(0, index, true));
                    if (!amy_parameter_wide(index)) continue;
                    assert(lab_amy_edit(&s.seq.project, 0, index) == AMY_UNSET_EDIT);
                    assert(s.control_base(0, index) >= parameter.minimum && s.control_base(0, index) <= parameter.maximum);
                    assert(s.set_parameter(0, index, parameter.maximum));
                    assert(s.control_base(0, index) == parameter.maximum);
                    assert(s.set_parameter(0, index, parameter.minimum - 1));
                    assert(s.control_base(0, index) == parameter.minimum);
                    if (s.control_available(0, index, true))
                        assert(s.pattern_control(0, part.selected, 0, index, float(parameter.maximum)));
                }
            }
        }
        for (int i = 0; i < AMY_PARAMS; ++i) assert(addresses.test(i) == amy_parameter_available(patch, i));
        const auto path = folder / "native-panels.ztrack";
        assert(!track_file_save(path, s.seq.project, *s.tracks, true));
        LabProject reopened{};
        TrackProject loaded;
        assert(!track_file_load(path, reopened, loaded));
        assert(loaded.parts[0].find(part.selected)->points == part.find(part.selected)->points);
        for (int i = 0; i < AMY_PARAMS; ++i)
            if (amy_parameter_wide(i))
                assert(lab_amy_edit(&reopened, 0, i) == lab_amy_edit(&s.seq.project, 0, i));
        assert(lab_voices(&reopened) == lab_voices(&settings) && lab_oscillators(&reopened) == lab_oscillators(&settings));

        if (patch == 135) {
            const int mode = AMY_DX_OP1 + AMY_OP_MODE, ratio = AMY_DX_OP1 + AMY_OP_RATIO;
            const int fixed = AMY_DX_OP1 + AMY_OP_FIXED;
            assert(!s.set_control(0, fixed, 4400, true));
            assert(s.set_control(0, ratio, 1001, true));
            assert(s.set_control(0, mode, 1, true));
            assert(s.set_control(0, fixed, 4401, true));
            assert(!s.set_control(0, ratio, 2000, true) && s.control_base(0, ratio) == 1001);
            assert(s.set_control(0, mode, 0, true));
            assert(s.control_base(0, ratio) == 1001 && s.control_base(0, fixed) == 4401);
            s.history.reset(s, true);
            std::string error;
            auto snapshot = s.capture_performance(error);
            s.history.describe_native_base(part.owner, {mode, ratio, fixed}, "Reset DX7 tuning");
            assert(s.reset_parameters(0, std::vector<int>{mode, ratio, fixed}));
            s.history.collect(s);
            assert(s.history.restore(s, false, error));
            assert(s.control_base(0, ratio) == 1001 && s.control_base(0, fixed) == 4401);
            assert(s.history.restore(s, true, error));
            assert(lab_amy_edit(&s.seq.project, 0, ratio) == AMY_UNSET_EDIT);
            assert(snapshot && s.restore_performance(*snapshot, error));
            assert(s.control_base(0, ratio) == 1001 && s.control_base(0, fixed) == 4401);
        }
    }
    for (const auto& [patch, control, value] : std::vector<std::tuple<int, int, int>>{
            {31, AMY_JUNO_PULSE, 30}, {31, AMY_JUNO_WIDTH, 20}, {31, AMY_JUNO_FILTER_ENV, -100},
            {31, AMY_JUNO_HPF, 3}, {31, AMY_JUNO_AMP_MODE, 1}, {135, AMY_DX_ALGORITHM, 32},
            {135, AMY_DX_OP1 + AMY_OP_MODE, 1}, {135, AMY_DX_OP1 + AMY_OP_LEVEL, 0},
            {135, AMY_DX_PITCH_EG + 5, -240}}) {
        const auto change = distance(comparison(patch, control, value), comparison(patch, -1, -1));
        if (change <= .25) std::fprintf(stderr, "Patch %d %s: PCM delta %.4f\n",
            patch, descriptor.parameters[control].id, change);
        assert(change > .25);
    }
    unsigned carriers, feedback;
    amy_algorithm_operators(32, &carriers, &feedback);
    assert(carriers == 63 && feedback == 32);
    std::puts("AMY panel inventory, factory values, audible edits, identity and project round trips passed");
}

static void tick(model::PolyphonicSession& session, int blocks = 1) {
    int16_t pcm[PHRASE_BLOCK];
    for (int i = 0; i < blocks; ++i) session.render(pcm, PHRASE_BLOCK);
}

static void cc(model::PolyphonicSession& session, int number, int value) {
    const uint8_t data[] = {0xb0, static_cast<uint8_t>(number), static_cast<uint8_t>(value)};
    session.midi(data, sizeof data);
    tick(session);
}

static PCM playback(const LabProject& project) {
    auto session = std::make_unique<model::PolyphonicSession>(instrument::make_amy());
    my_srand48(12345);
    assert(session->prepare());
    session->install(project);
    lab_transport(&session->seq);
    PCM pcm(44100);
    session->render(pcm.data(), pcm.size());
    return pcm;
}

static void commands(const char* directory) {
    auto session = std::make_unique<model::PolyphonicSession>(instrument::make_amy());
    auto& s = *session;
    assert(s.prepare());
    auto& seq = s.seq;
    auto& p = seq.project;
    lab_project_init(&p);
    p.tracks[0].voices = 4;
    p.tracks[1].voices = 4;
    p.tracks[1].patch = 135;
    for (uint32_t step = 0; step < 32; step += 4)
        assert(lab_add(&p, 0, LabNote{0, step * LAB_STEP, LAB_STEP * 2, 48, 100}) >= 0);
    for (uint8_t pitch : {60, 64, 67})
        assert(lab_add(&p, 1, LabNote{0, 0, LAB_STEP * 8, pitch, 80}) >= 0);
    assert(lab_add(&p, LAB_DRUM, LabNote{0, 0, 1, 36, 114}) >= 0);
    auto project = std::make_unique<LabProject>(p);
    s.install(*project);
    const int cutoff = AMY_PARAM_CUTOFF;
    assert(!s.set_parameter(1, cutoff, 0));
    assert(s.set_parameter(0, cutoff, -2));
    assert(lab_parameter_base(&p, 0, cutoff) == 0);
    s.reset_parameters(0, cutoff);
    assert(lab_parameter_base(&p, 0, cutoff) == 48);

    s.learn_cc(0, cutoff);
    cc(s, 64, 127);
    assert(seq.playback[0].pedal);
    assert(s.control_bank(0).cc[cutoff] == 0);
    cc(s, 74, 100);
    assert(s.control_bank(0).cc[cutoff] == 75);
    s.learn_cc(0, AMY_PARAM_RESONANCE);
    cc(s, 74, 15);
    assert(s.control_bank(0).cc[AMY_PARAM_RESONANCE] == 0);
    s.learn_cc(0, AMY_PARAM_RESONANCE);

    auto& lane = p.patterns[0].levels[0];
    assert(lab_automation_set(&lane, cutoff, 0, 24));
    lab_transport(&seq);
    tick(s);
    assert(s.automated(0, cutoff) && s.parameter_value(0, cutoff) == 24);
    cc(s, 74, 127);
    assert(s.overridden(0, cutoff) && s.parameter_value(0, cutoff) == 96);
    s.resume_automation();
    assert(s.parameter_value(0, cutoff) == 24);

    s.set_write(true);
    cc(s, 74, 0);
    assert(lane.count == 1 && s.parameter_value(0, cutoff) == 0);
    const auto revision = seq.revision;
    for (int i = 0; i < 10; ++i) cc(s, 74, 0);
    assert(seq.revision == revision);
    uint8_t counters[LAB_ENCODERS * 4]{};
    std::array<int32_t, LAB_ENCODERS> previous{};
    s.encoder_frame(counters, previous, false);
    counters[4] = 12;
    s.encoder_frame(counters, previous, true);
    assert(s.parameter_value(0, cutoff) == 12 && lane.count == 1);
    s.set_write(false);
    assert(lab_parameter_base(&p, 0, cutoff) == 96);
    assert(lab_automation_set(&lane, cutoff, 0, -1));
    ++seq.revision;
    tick(s);
    assert(s.parameter_value(0, cutoff) == 96);

    const int duplicate = lab_pattern_create(&p, 0, "Next", 1);
    assert(duplicate > 0);
    assert(lab_automation_set(&p.patterns[duplicate].levels[0], cutoff, 0, 33));
    assert(lab_select_playback(&seq, duplicate));
    cc(s, 74, 20);
    assert(s.overridden(0, cutoff));
    for (int i = 0; i < 1000 && seq.sound != duplicate; ++i) tick(s);
    assert(seq.sound == duplicate && s.parameter_value(0, cutoff) == 33);

    lab_change_patch(&seq, 0, 129);
    assert(p.synth_base[0][cutoff] == 0);
    assert(!lab_parameter_available(&p, 0, cutoff));
    assert(p.patterns[duplicate].levels[0].count == 1);
    lab_change_patch(&seq, 0, 31);
    assert(s.parameter_value(0, cutoff) == 33);
    s.change_bank(LAB_DRUM, 1);
    s.select_encoder_track(LAB_DRUM);
    int control = lab_encoder_parameter(&p, LAB_DRUM, 0);
    assert(control == LAB_ENCODERS);
    counters[0] = 13;
    s.encoder_frame(counters, previous, true);
    assert(p.base[0][control] > 0);

    auto original = std::make_unique<LabProject>(p);
    {
        auto migrated = std::make_unique<LabProject>(p);
        auto tp = model::track_project_blank(*migrated);
        model::track_cc_migrate(*migrated, tp);
        const auto p1 = std::filesystem::path(directory) / "PARAMS.0tr";
        const auto p2 = std::filesystem::path(directory) / "PARAMS_REOPEN.0tr";
        assert(!model::track_file_save(p1, *migrated, tp, false));
        LabProject reopened{};
        model::TrackProject loaded;
        assert(!model::track_file_load(p1, reopened, loaded));
        assert(loaded.parts[0].cc_routes.find(cutoff) && loaded.parts[0].cc_routes.find(cutoff)->cc == 74);
        assert(reopened.drum_controls[0].bank == 1 && reopened.base[0][control] == p.base[0][control]);
        assert(!model::track_file_save(p2, reopened, loaded, false));
    }
    s.install(*original);
    assert(!s.writing() && !s.overridden(0, cutoff));
    assert(s.control_bank(0).cc[cutoff] == 75);
    session.reset();
    assert(playback(*original) == playback(*original));
}

static void example(const char*, const char* audio_path) {
    auto project = std::make_unique<LabProject>();
    auto& p = *project;
    lab_project_init(&p);
    p.tracks[0].voices = 4;
    p.tracks[1].voices = 4;
    p.tracks[1].patch = 135;
    for (uint32_t step = 0; step < 32; step += 4)
        assert(lab_add(&p, 0, LabNote{0, step * LAB_STEP, LAB_STEP * 2, 48, 100}) >= 0);
    for (uint8_t pitch : {60, 64, 67})
        assert(lab_add(&p, 1, LabNote{0, 0, LAB_STEP * 16, pitch, 80}) >= 0);
    p.entries[0] = {p.patterns[0].id, 1};
    p.entry_count = 1;
    p.song_mode = 1;
    p.synth_base[0][AMY_PARAM_RESONANCE] = 82;
    p.synth_base[1][AMY_PARAM_FM_ENVELOPE] = 41;
    p.synth_controls[0].cc[AMY_PARAM_CUTOFF] = 75;
    for (auto& pattern : p.patterns) {
        if (!pattern.id) continue;
        for (int step = 0; step < pattern.bars * LAB_STEPS; ++step) {
            const int offset = step % LAB_STEPS;
            const int sweep = offset <= 8 ? offset : LAB_STEPS - offset;
            assert(lab_automation_set(&pattern.levels[0], AMY_PARAM_CUTOFF, step, 15 + 8 * sweep));
        }
        assert(lab_automation_set(&pattern.levels[1], AMY_PARAM_FM_FEEDBACK, 0, 8));
        assert(lab_automation_set(&pattern.levels[1], AMY_PARAM_FM_FEEDBACK, 8, 29));
    }
    auto s = std::make_unique<model::PolyphonicSession>(instrument::make_amy());
    assert(s->prepare());
    s->install(p);
    assert(lab_start_entry(&s->seq, 0));
    my_srand48(12345);
    PCM excerpt(44100 * 8);
    s->render(excerpt.data(), excerpt.size());
    write_pcm(audio_path, excerpt);
}

static void amy_all_258_presets(const std::filesystem::path& folder) {
    using namespace model;
    const auto& d = *amy_descriptor();
    assert(d.patch_count == AMY_PATCH_COUNT);
    auto engine = instrument::make_amy();
    assert(engine->prepare(44100));
    for (int id = 0; id < AMY_PATCH_COUNT; ++id) {
        const auto* info = lab_patch(id);
        assert(info && info->id == id && info->name && info->name[0]);
        const int cost = amy_patch_oscs(id);
        const int expected_cost = id < 128 ? 6 : id < 256 ? 8 : id == 256 ? 25 : 4;
        assert(cost == expected_cost);
        assert(engine->allocate(0, id, 1));
        engine->note_on(0, 60, 100);
        float samples[PHRASE_BLOCK];
        double energy = 0;
        for (int b = 0; b < 4; ++b) {
            engine->render(samples, PHRASE_BLOCK);
            for (float s : samples) {
                assert(std::isfinite(s));
                energy += std::abs(s);
            }
        }
        engine->note_off(0, 60);
        engine->unallocate(0);
        if (id == 0 || id == 31 || id == 64 || id == 127 || id == 128 || id == 135 || id == 255 || id == 256 || id == 257) {
            assert(energy > 0.01);
        }
    }
    // Verify panel coverage and .0tr round-trip across all 4 AMY families including patch 0, 256, 257.
    for (int patch : {0, 64, 128, 255, 256, 257}) {
        LabProject settings{};
        lab_project_init(&settings);
        settings.tracks[0].patch = patch;
        settings.tracks[0].voices = patch == 256 ? 1 : 2;
        auto project = track_project_blank(settings);
        auto session = std::make_unique<PolyphonicSession>(instrument::make_amy());
        assert(session->prepare() && session->install_tracks(settings, std::move(project)));
        std::bitset<AMY_PARAMS> addresses;
        unsigned count = 0;
        const auto* panels = amy_panels(patch, &count);
        assert(count == (patch == 256 ? 1u : patch >= 128 && patch < 256 ? 10u : 5u));
        for (unsigned g = 0; g < count; ++g)
            for (unsigned p = 0; p < panels[g].pages; ++p)
                for (int cell : panels[g].cards[p])
                    if (cell) {
                        assert(!addresses.test(cell - 1) && session->control_available(0, cell - 1));
                        addresses.set(cell - 1);
                    }
        for (int i = 0; i < AMY_PARAMS; ++i) assert(addresses.test(i) == amy_parameter_available(patch, i));
        const auto path = folder / ("amy-" + std::to_string(patch) + ".0tr");
        assert(!track_file_save(path, session->seq.project, *session->tracks, true));
        LabProject reopened{};
        TrackProject loaded;
        assert(!track_file_load(path, reopened, loaded));
        assert(reopened.tracks[0].patch == patch);
    }
    std::printf("All 258 AMY presets (0..257) allocated, rendered finite audio, and round-tripped cleanly\n");
}

static void amy_resolved_envelopes_and_wave(const std::filesystem::path& folder) {
    using namespace model;
    struct Case {
        int patch, attack, decay, sustain, release;
        const char* wave;
    };
    const Case cases[] = {
        {0, 30, 1355, 35, 232, "Saw"},
        {4, 110, 13385, 69, 277, "Pulse + Saw"},
        {14, 14, 11888, 34, 366, "Pulse"},
        {16, 6, 1272, 0, 651, "Off"},
        {257, 0, 1000, 20, 100, "Pulse + Saw"},
    };
    for (const auto& c : cases) {
        LabProject settings{};
        lab_project_init(&settings);
        settings.tracks[0].patch = c.patch;
        auto project = track_project_blank(settings);
        auto session = std::make_unique<PolyphonicSession>(instrument::make_amy());
        assert(session->prepare() && session->install_tracks(settings, std::move(project)));
        auto& s = *session;
        assert(int(s.control_base(0, AMY_PARAM_ATTACK)) == c.attack);
        assert(int(s.control_base(0, AMY_PARAM_DECAY)) == c.decay);
        assert(int(s.control_base(0, AMY_PARAM_SUSTAIN)) == c.sustain);
        assert(int(s.control_base(0, AMY_PARAM_RELEASE)) == c.release);
        assert(s.control_text(0, AMY_PARAM_ATTACK, s.control_base(0, AMY_PARAM_ATTACK)) ==
               std::to_string(c.attack) + "ms");
        assert(s.control_text(0, AMY_PARAM_DECAY, s.control_base(0, AMY_PARAM_DECAY)) ==
               std::to_string(c.decay) + "ms");
        assert(s.control_text(0, AMY_PARAM_SUSTAIN, s.control_base(0, AMY_PARAM_SUSTAIN)) ==
               std::to_string(c.sustain) + "%");
        assert(s.control_text(0, AMY_PARAM_RELEASE, s.control_base(0, AMY_PARAM_RELEASE)) ==
               std::to_string(c.release) + "ms");
        assert(s.control_text(0, AMY_PARAM_WAVE, s.control_base(0, AMY_PARAM_WAVE)) == c.wave);
        assert(s.control_normal(0, AMY_PARAM_DECAY, float(c.decay)) > 0.35f);
    }

    // Editing attack from a 0 ms ROM patch (AMYBoard Default) must audibly change output.
    assert(distance(comparison(257, -1, -1), comparison(257, AMY_PARAM_ATTACK, 250)) > 0.25);

    // DX7 Op EG Time defaults to 100% (1.0x), range 20%..250%, and 100% matches ROM bit-for-bit.
    assert(comparison(135, -1, -1) == comparison(135, AMY_PARAM_FM_ENVELOPE, 100));
    assert(distance(comparison(135, -1, -1), comparison(135, AMY_PARAM_FM_ENVELOPE, 250)) > 0.25);
    {
        LabProject settings{};
        lab_project_init(&settings);
        settings.tracks[0].patch = 135;
        auto project = track_project_blank(settings);
        auto session = std::make_unique<PolyphonicSession>(instrument::make_amy());
        assert(session->prepare() && session->install_tracks(settings, std::move(project)));
        auto& s = *session;
        assert(int(s.control_base(0, AMY_PARAM_FM_ENVELOPE)) == 100);
        assert(s.control_text(0, AMY_PARAM_FM_ENVELOPE, s.control_base(0, AMY_PARAM_FM_ENVELOPE)) == "100%");
        assert(s.set_parameter(0, AMY_PARAM_FM_ENVELOPE, 175));
        assert(s.control_text(0, AMY_PARAM_FM_ENVELOPE, s.control_base(0, AMY_PARAM_FM_ENVELOPE)) == "175%");
    }

    // Save/load round-trip and reset of wide ms ADSR + Wave + Sustain.
    {
        LabProject settings{};
        lab_project_init(&settings);
        settings.tracks[0].patch = 0;
        auto project = track_project_blank(settings);
        auto session = std::make_unique<PolyphonicSession>(instrument::make_amy());
        assert(session->prepare() && session->install_tracks(settings, std::move(project)));
        auto& s = *session;
        assert(s.set_parameter(0, AMY_PARAM_ATTACK, 420));
        assert(s.set_parameter(0, AMY_PARAM_DECAY, 25000));
        assert(s.set_parameter(0, AMY_PARAM_SUSTAIN, 80));
        assert(s.set_parameter(0, AMY_PARAM_RELEASE, 1500));
        assert(s.set_parameter(0, AMY_PARAM_WAVE, 0)); // Pulse + Saw
        const auto path = folder / "resolved-env.0tr";
        assert(!track_file_save(path, s.seq.project, *s.tracks, true));
        LabProject reopened{};
        TrackProject loaded;
        assert(!track_file_load(path, reopened, loaded));
        assert(lab_amy_edit(&reopened, 0, AMY_PARAM_ATTACK) == 420);
        assert(lab_amy_edit(&reopened, 0, AMY_PARAM_DECAY) == 25000);
        assert(lab_amy_edit(&reopened, 0, AMY_PARAM_RELEASE) == 1500);
        assert(reopened.synth_base[0][AMY_PARAM_SUSTAIN] == 81);
        assert(reopened.synth_base[0][AMY_PARAM_WAVE] == 1);
        assert(s.reset_parameters(0, std::vector<int>{AMY_PARAM_ATTACK, AMY_PARAM_DECAY, AMY_PARAM_SUSTAIN, AMY_PARAM_RELEASE, AMY_PARAM_WAVE}));
        assert(int(s.control_base(0, AMY_PARAM_ATTACK)) == 30);
        assert(int(s.control_base(0, AMY_PARAM_DECAY)) == 1355);
        assert(int(s.control_base(0, AMY_PARAM_SUSTAIN)) == 35);
        assert(int(s.control_base(0, AMY_PARAM_RELEASE)) == 232);
        assert(s.control_text(0, AMY_PARAM_WAVE, s.control_base(0, AMY_PARAM_WAVE)) == "Saw");
    }
    std::printf("AMY resolved ADSR ms, Op EG Time %%, and Juno Wave checks passed\n");
}

int main(int argc, char** argv) {
    assert(argc == 2 || argc == 4);
    compare_sounds(argc == 4 ? argv[2] : nullptr);
    commands(argv[1]);
    native_panels(argv[1]);
    amy_all_258_presets(argv[1]);
    amy_resolved_envelopes_and_wave(argv[1]);
    if (argc == 4) example(argv[1], argv[3]);
}
