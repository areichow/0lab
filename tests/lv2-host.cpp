// SPDX-License-Identifier: MIT
#include "../src/instrument/lv2_host.h"
#include "../src/model/polyphonic/musical_time.h"
#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <thread>

using namespace instrument;
static constexpr const char* bass = "urn:50m30n3:plugins:SO-404";
static constexpr const char* piano = "urn:50m30n3:plugins:SO-kl5";
static constexpr const char* pad = "http://padthv1.sourceforge.net/lv2";
static constexpr const char* sampler = "http://samplv1.sourceforge.net/lv2";

static void wave(const std::filesystem::path& path) {
    std::ofstream file(path, std::ios::binary);
    auto write = [&](unsigned value, int bytes) {
        for (int i = 0; i < bytes; ++i) file.put(char(value >> (8 * i)));
    };
    constexpr unsigned frames = 22050;
    file.write("RIFF", 4);
    write(36 + frames * 2, 4);
    file.write("WAVEfmt ", 8);
    write(16, 4); write(1, 2); write(1, 2);
    write(44100, 4); write(88200, 4); write(2, 2); write(16, 2);
    file.write("data", 4);
    write(frames * 2, 4);
    for (unsigned i = 0; i < frames; ++i) write(int(16000 * std::sin(i * .0373)), 2);
    assert(file.good());
}

static std::unique_ptr<Lv2Instance> open(const char* uri) {
    std::string error;
    auto instance = make_lv2(uri, error);
    if (!instance) std::cerr << error << '\n';
    assert(instance);
    return instance;
}

static float run(Lv2Instance& plugin, int blocks, bool background = false) {
    std::array<float, PHRASE_BLOCK> left{}, right{};
    float peak = 0;
    for (int b = 0; b < blocks; ++b) {
        plugin.run(left.data(), right.data(), {unsigned(b * PHRASE_BLOCK), b * .01, 132, true});
        for (auto sample : left) peak = std::max(peak, std::abs(sample));
        if (background) std::this_thread::sleep_for(std::chrono::milliseconds(3));
    }
    assert(!plugin.overflows());
    return peak;
}

static void effects() {
    constexpr auto mono = "urn:zeroacid:test:mono-effect";
    constexpr auto stereo = "urn:zeroacid:test:stereo-effect";
    constexpr auto unsupported = "urn:zeroacid:test:unsupported-effect";
    const auto* description = lv2_plugin(unsupported);
    assert(description && description->is_effect && !description->unavailable.empty());
    std::string limit_error;
    assert(!make_lv2("urn:zeroacid:test:oversized-port", limit_error));
    assert(limit_error == "LV2 sequence port exceeds 64 MiB");
    assert(!make_lv2("urn:zeroacid:test:oversized-total", limit_error));
    assert(limit_error == "LV2 sequence buffers exceed 64 MiB per plug-in");
    for (bool isolate : {false, true}) {
        for (const auto* uri : {mono, stereo}) {
            std::string error;
            auto effect = make_lv2(uri, error, isolate);
            if (!effect) std::cerr << error << '\n';
            assert(effect && effect->plugin().is_effect && !effect->plugin().is_instrument);
            const bool two = uri == stereo;
            assert(effect->plugin().sequence_storage == (two ? 262144u + 2100232u + 32768u : 0u));
            assert(effect->plugin().audio_inputs == (two ? 2u : 1u));
            assert(effect->plugin().audio_outputs == (two ? 2u : 1u));
            std::array<float, PHRASE_BLOCK> left, right;
            for (int block = 0; block < 2; ++block) {
                left.fill(.75f);
                right.fill(.25f);
                effect->run_effect(left.data(), right.data(), {0, 0, 128, true});
                for (unsigned i = 0; i < left.size(); ++i) {
                    assert(left[i] == (two ? 1.5f : .25f));
                    assert(right[i] == (two ? (i ? -.5f : 0.f) : .25f));
                }
            }
            assert(!effect->overflows());
        }
    }
    unsigned installed = 0, unavailable = 0;
    for (const auto& info : lv2_effects()) {
        if (info.uri.rfind("urn:zeroacid:test:", 0) == 0) continue;
        assert(info.is_effect && !info.is_instrument);
        std::string error;
        auto effect = make_lv2(info.uri, error);
        if (!effect) {
            assert(!error.empty());
            ++unavailable;
            std::cout << info.name << " unavailable (" << error << ")\n";
            continue;
        }
        std::array<float, PHRASE_BLOCK> left{}, right{};
        left[0] = right[0] = .2f;
        effect->run_effect(left.data(), right.data(), {0, 0, 128, true});
        for (auto sample : left) assert(std::isfinite(sample));
        for (auto sample : right) assert(std::isfinite(sample));
        ++installed;
    }
    for (const auto& info : lv2_instruments()) assert(info.is_instrument && !info.is_effect);
    std::cout << "LV2 mono, stereo, time, non-finite output and isolated fixtures passed. "
              << installed << " installed effects rendered, " << unavailable << " unavailable.\n";
}

int main(int argc, char** argv) {
    if (const int result = run_lv2_helper(argc, argv); result >= 0) return result;
    enable_lv2_probe();
    if (argc == 2 && std::strcmp(argv[1], "--effects") == 0) {
        effects();
        return 0;
    }
    assert(argc == 2);
    for (const auto* uri : {bass, piano, pad}) {
        auto first = open(uri);
        auto other = open(uri);
        assert(!first->plugin().parameters.empty());
        if (first->plugin().worker) run(*first, 80, true);
        first->note(60, 100);
        const float playing = run(*first, 90, first->plugin().worker);
        assert(playing > .0001f);
        assert(run(*other, 20) < .0001f);
        first->note(60, 0);
        run(*first, 800);
        assert(run(*first, 10) < .01f);
        if (first->plugin().state) {
            std::string error;
            Lv2State state;
            assert(first->save(state, error) && !state.properties.empty());
            first.reset();
            first = open(uri);
            assert(first->restore(state, error));
            run(*first, 80, true);
            first->note(60, 100);
            assert(run(*first, 90, true) > .0001f);
        }
        std::cout << first->plugin().name << " peak " << playing << '\n';
    }
    std::string error;
    assert(!make_lv2("urn:zeroacid:absent", error) && !error.empty());

    const auto path = std::filesystem::path(argv[1]) / "sine.wav";
    wave(path);
    auto sample = open(sampler);
    Lv2State blank;
    assert(sample->save(blank, error) && blank.assets.empty());
    assert(sample->restore(blank, error));
    assert(sample->sample(path, error));
    run(*sample, 120, true);
    sample->note(60, 100);
    assert(run(*sample, 30) > .001f);
    Lv2State state;
    if (!sample->save(state, error)) std::cerr << error << '\n';
    assert(error.empty() && !state.properties.empty() && state.assets.size() == 1);
    sample.reset();
    std::filesystem::remove(path);
    sample = open(sampler);
    if (!sample->restore(state, error)) std::cerr << error << '\n';
    assert(error.empty());
    sample->note(60, 100);
    assert(run(*sample, 30) > .001f);
    std::cout << "samplv1 sample round-trip after instance destruction passed\n";
}
