// SPDX-License-Identifier: MIT
#include "miniacid_engine.h"
#include "master_recording.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <sys/resource.h>
#include <thread>

int main() {
    using clock = std::chrono::steady_clock;
    MiniAcid engine(44100, nullptr);
    engine.init();
    engine.setBpm(160);
    const bool* hits[] = {engine.patternKickSteps(), engine.patternSnareSteps(), engine.patternHatSteps(),
        engine.patternOpenHatSteps(), engine.patternMidTomSteps(), engine.patternHighTomSteps(),
        engine.patternRimSteps(), engine.patternClapSteps()};
    for (int step = 0; step < 16; ++step) {
        for (int lane = 0; lane < 8; ++lane) if (!hits[lane][step]) engine.toggleDrumStep(lane, step);
        engine.setDrumAccentStep(step, true);
        for (int synth = 0; synth < 2; ++synth) engine.adjust303StepNote(synth, step, 1 + synth);
    }
    auto* lane = engine.editAutomationLaneDrum(DrumAutomationParamId::DrumEngine);
    const char* labels[] = {"808", "909", "606", "808 Early", "CR-78", "6W6", "8W8", "9W9"};
    lane->setOptions(labels, 8);
    assert(lane->ensureCapacity(16));
    lane->enabled = true;
    lane->nodeCount = 16;
    for (int i = 0; i < 16; ++i) lane->nodes()[i] = {static_cast<uint8_t>(i), static_cast<uint8_t>(i % 8)};
    platform::MasterRecording recording;
    assert(recording.start(1));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    engine.start();
    std::array<int16_t, 256> pcm{};
    std::array<bool, 8> heard{};
    constexpr int blocks = 1400;
    constexpr auto period = std::chrono::nanoseconds(256000000000LL / 44100);
    auto deadline = clock::now();
    double maxMs = 0.0, totalMs = 0.0;
    int longBlocks = 0, changes = 0, previous = -1;
    for (int block = 0; block < blocks; ++block) {
        const auto begin = clock::now();
        engine.generateAudioBuffer(pcm.data(), pcm.size());
        recording.capture(pcm.data(), pcm.size(), 1);
        const auto elapsed = clock::now() - begin;
        const double ms = std::chrono::duration<double, std::milli>(elapsed).count();
        totalMs += ms;
        maxMs = std::max(maxMs, ms);
        if (elapsed > period) ++longBlocks;
        const int kit = engine.drumParameter(DrumAutomationParamId::DrumEngine).optionIndex();
        heard[kit] = true;
        if (previous >= 0 && previous != kit) ++changes;
        previous = kit;
        deadline += period;
        std::this_thread::sleep_until(deadline);
    }
    recording.finish();
    const auto result = recording.take_result();
    assert(result && result->success);
    for (const auto kit : heard) assert(kit);
    assert(changes > 32);
    struct rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    std::printf("desktop: %d frames, %d kit changes, mean callback %.3f ms, max %.3f ms, %d over %.3f ms, peak RSS %ld KiB, recording saved\n",
        blocks * 256, changes, totalMs / blocks, maxMs, longBlocks,
        std::chrono::duration<double, std::milli>(period).count(), usage.ru_maxrss);

    assert(recording.start(2));
    while (!recording.ready()) {
        assert(recording.active());
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const int16_t stereo[]{12, -34, 2048, -4096};
    recording.capture(stereo, 2, 2);
    recording.finish();
    assert(recording.take_result()->success);
}
