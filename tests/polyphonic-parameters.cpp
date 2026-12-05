// SPDX-License-Identifier: MIT
#include "polyphonic/project_file.h"
#include "polyphonic/session.h"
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
        for (int p = 1; p < AMY_PARAMS; ++p) {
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
    lab_project_groove(&p);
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
    assert(!poly_file_save(directory, "PARAMS", &p, false));
    assert(!poly_file_load(directory, "PARAMS", project.get()));
    assert(project->synth_controls[0].cc[cutoff] == 75);
    assert(project->drum_controls[0].bank == 1 && project->base[0][control] == p.base[0][control]);
    assert(project->patterns[duplicate].levels[0].events[0].value == 33);
    assert(!poly_file_save(directory, "PARAMS_REOPEN", project.get(), false));
    s.install(*project);
    assert(!s.writing() && !s.overridden(0, cutoff));
    assert(s.control_bank(0).cc[cutoff] == 75);
    session.reset();
    assert(playback(*original) == playback(*project));
}

static void example(const char* directory, const char* audio_path) {
    auto project = std::make_unique<LabProject>();
    assert(!poly_file_load("assets/projects", "arrangement-demo", project.get()));
    auto& p = *project;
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
    assert(!poly_file_save(directory, "filter-sweep", project.get(), true));
    auto s = std::make_unique<model::PolyphonicSession>(instrument::make_amy());
    assert(s->prepare());
    s->install(p);
    assert(lab_start_entry(&s->seq, 0));
    my_srand48(12345);
    PCM excerpt(44100 * 8);
    s->render(excerpt.data(), excerpt.size());
    write_pcm(audio_path, excerpt);
}

int main(int argc, char** argv) {
    assert(argc == 2 || argc == 4);
    compare_sounds(argc == 4 ? argv[2] : nullptr);
    commands(argv[1]);
    if (argc == 4) example(argv[1], argv[3]);
}
