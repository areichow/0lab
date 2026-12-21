// SPDX-License-Identifier: MIT
#include "../src/instrument/lv2_host.h"
#include "../src/model/polyphonic/session.h"
#include "../src/model/polyphonic/track_file.h"
#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

using namespace instrument;
using namespace model;

static void write_wav(const std::filesystem::path& path, unsigned frames, int amplitude = 14000) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    auto put = [&](unsigned v, int bytes) {
        for (int i = 0; i < bytes; ++i) file.put(static_cast<char>((v >> (8 * i)) & 0xff));
    };
    file.write("RIFF", 4);
    put(36 + frames * 2, 4);
    file.write("WAVEfmt ", 8);
    put(16, 4); put(1, 2); put(1, 2);
    put(44100, 4); put(88200, 4); put(2, 2); put(16, 2);
    file.write("data", 4);
    put(frames * 2, 4);
    for (unsigned i = 0; i < frames; ++i) {
        const auto s = static_cast<uint16_t>(static_cast<int16_t>(amplitude * std::sin(i * 0.041)));
        put(s, 2);
    }
    assert(file.good());
}

static void check_cache_entry(const char* expected_uri, const char* expected_name, bool expect_present, bool expect_ready_at_start) {
    if (expect_ready_at_start) {
        // Trigger cache check via lv2_plugin or lv2_catalog; warm cache with 0 dirty bundles is immediately ready.
        (void)lv2_plugin("urn:zeroacid:test:stereo-effect");
        assert(lv2_catalog_ready());
    }
    const auto* stereo = lv2_plugin("urn:zeroacid:test:stereo-effect");
    assert(stereo && stereo->is_effect && stereo->audio_inputs == 2 && stereo->audio_outputs == 2);
    const auto* extra = lv2_plugin(expected_uri);
    if (expect_present) {
        assert(extra && extra->is_effect);
        assert(extra->name == expected_name);
    } else {
        assert(!extra);
    }
    const auto& cat = lv2_catalog();
    assert(!cat.empty());
    assert(lv2_catalog_ready());
    const auto cache = lv2_cache_path();
    assert(!cache.empty() && std::filesystem::exists(cache));
    std::cout << "Cache check passed (" << expected_uri << " present=" << (expect_present ? 1 : 0)
              << ", catalog=" << cat.size() << ")\n";
}

static void check_background_warmup() {
    start_lv2_background_warmup();
    // Immediately query and instantiate a fixture plugin on the main thread while warmup runs concurrently.
    const auto* stereo = lv2_plugin("urn:zeroacid:test:stereo-effect");
    assert(stereo && stereo->is_effect);
    std::string error;
    auto inst = make_lv2("urn:zeroacid:test:stereo-effect", error);
    assert(inst && error.empty());
    // Request full catalog (waits cleanly for warmup completion).
    const auto& cat = lv2_catalog();
    assert(!cat.empty() && lv2_catalog_ready());
    // Pointer stability: stereo pointer returned before full catalog must remain valid and unchanged.
    assert(lv2_plugin("urn:zeroacid:test:stereo-effect") == stereo);
    stop_lv2_background_warmup();
    std::cout << "Background warmup concurrency and pointer stability passed (catalog=" << cat.size() << ")\n";
}

static void check_progress_and_atomicity(const std::filesystem::path& scratch) {
    // 1. Multi-phase progress callbacks on prepare_tracks with LV2 FX + optional samplv1 instrument.
    LabProject settings{};
    lab_project_init(&settings);
    auto project = track_project_blank(settings);
    project.parts[0].fx_slots[0].kind = FxKind::Lv2Effect;
    project.parts[0].fx_slots[0].lv2_uri = "urn:zeroacid:test:stereo-effect";

    std::vector<std::string> messages;
    float last_progress = -1.0f;
    auto cb = [&](const std::string& msg, float frac) {
        messages.push_back(msg);
        assert(frac >= 0.0f && frac <= 1.0f);
        assert(frac >= last_progress - 0.001f);
        last_progress = frac;
    };
    std::atomic<bool> cancel{false};
    auto prepared = PolyphonicSession::prepare_tracks(settings, project, cb, &cancel);
    assert(prepared != nullptr);
    assert(!messages.empty());
    assert(std::any_of(messages.begin(), messages.end(), [](const std::string& m) {
        return m.find("Loading ") != std::string::npos;
    }));
    assert(messages.back() == "Ready");

    // 2. Cancellation atomicity: cancelled prepare_tracks returns nullptr without mutating anything.
    cancel.store(true);
    auto cancelled = PolyphonicSession::prepare_tracks(settings, project, cb, &cancel);
    assert(!cancelled);

    // 3. Missing / broken LV2 plugin failure atomicity.
    project.parts[0].fx_slots[1].kind = FxKind::Lv2Effect;
    project.parts[0].fx_slots[1].lv2_uri = "urn:zeroacid:absent";
    cancel.store(false);
    last_progress = -1.0f;
    auto with_missing = PolyphonicSession::prepare_tracks(settings, project, cb, &cancel);
    assert(with_missing != nullptr); // Unavailable FX stays preserved so project can reopen on another host.

    std::string broken_err;
    assert(!make_lv2("urn:zeroacid:test:broken-effect", broken_err) && !broken_err.empty());
    assert(!make_lv2("urn:zeroacid:absent", broken_err) && !broken_err.empty());

    // 4. Off-lock WAV validation (missing, invalid header, >8 MiB cap).
    std::vector<uint8_t> bytes;
    std::string wav_err;
    assert(!PolyphonicSession::read_sample_wav(scratch / "nonexistent.wav", bytes, wav_err) && !wav_err.empty());
    {
        const auto bad = scratch / "not-a-wav.wav";
        std::ofstream f(bad, std::ios::binary);
        f << "NOT_RIFF_DATA_0123456789012345678901234567890123456789";
        f.close();
        assert(!PolyphonicSession::read_sample_wav(bad, bytes, wav_err));
        assert(wav_err == "Invalid WAV file");
    }
    {
        const auto big = scratch / "oversize.wav";
        std::ofstream f(big, std::ios::binary);
        const std::vector<char> chunk(1024 * 1024, 0);
        for (int i = 0; i < 9; ++i) f.write(chunk.data(), chunk.size());
        f.close();
        assert(!PolyphonicSession::read_sample_wav(big, bytes, wav_err));
        assert(wav_err.find("8 MiB") != std::string::npos);
    }

    // 5. Off-lock SampleStage end-to-end with samplv1 if installed on this host.
    if (const auto* samplv1 = lv2_plugin("http://samplv1.sourceforge.net/lv2"); samplv1 && samplv1->unavailable.empty()) {
        auto session = std::make_unique<PolyphonicSession>(instrument::make_amy());
        assert(session->prepare());
        LabProject s_settings{};
        lab_project_init(&s_settings);
        auto s_project = track_project_blank(s_settings);
        assert(session->install_tracks(s_settings, std::move(s_project)));
        std::string err;
        const int slot = session->add_plugin("http://samplv1.sourceforge.net/lv2", err);
        assert(slot >= 0);
        session->history.reset(*session, true);

        const auto wav1 = scratch / "stage1.wav";
        write_wav(wav1, 11025, 16000);
        assert(PolyphonicSession::read_sample_wav(wav1, bytes, err));
        assert(session->can_load_sample(slot, err));

        PolyphonicSession::SampleStage stage;
        assert(session->begin_sample_stage(slot, wav1, bytes, stage, err));
        assert(session->sample_pending());
        // Prepare and poll off-lock (simulating main thread outside Pattern::mutex_).
        assert(stage.prepare(err));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
        auto poll_result = PolyphonicSession::SampleStage::Poll::Pending;
        while (poll_result == PolyphonicSession::SampleStage::Poll::Pending &&
               std::chrono::steady_clock::now() < deadline) {
            poll_result = stage.poll();
            if (poll_result == PolyphonicSession::SampleStage::Poll::Pending)
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        assert(poll_result == PolyphonicSession::SampleStage::Poll::Ready);
        PolyphonicSession::RetiredResources retired;
        assert(session->commit_sample_stage(stage, retired));
        assert(!session->sample_pending());
        assert(session->sample_status(slot) == "Sample ready");
        assert(session->tracks->parts[slot].plugin_state.assets.size() == 1);
        assert(session->tracks->parts[slot].plugin_state.assets[0].bytes == bytes);

        // Verify Restoring state... progress message on project reopen with embedded sample!
        messages.clear();
        last_progress = -1.0f;
        auto reopened = PolyphonicSession::prepare_tracks(session->seq.project, *session->tracks, cb, &cancel);
        assert(reopened != nullptr);
        assert(std::any_of(messages.begin(), messages.end(), [](const std::string& m) {
            return m == "Restoring state...";
        }));
        // Save a portable patch, replace the sampler sound, then recall after
        // the original WAV has been removed. State and Base are one history edit.
        const auto owner = session->seq.project.tracks[slot].id;
        const auto engine = session->patch_engine_id(slot);
        assert(session->set_control(slot, 0, session->control_adjust(slot, 0, session->control_base(slot, 0), 1)));
        session->history.collect(*session);
        auto capture = session->capture_patch(owner, engine, err);
        assert(capture && capture->finish(err));
        capture->preset.name = "Portable sample";
        const auto preset_path = scratch / "Sample.patch";
        assert(write_patch(preset_path, capture->preset, false));
        const auto stored = read_patch(preset_path);
        assert(stored && stored->state.assets[0].bytes == bytes);
        const auto recall = [&](PatchPreset patch) {
            PolyphonicSession::PatchStage pending;
            assert(session->begin_patch_stage(owner, std::move(patch), {}, pending, err));
            if (!pending.prepare(err)) { std::cerr << "Patch preparation: " << err << "\n"; assert(false); }
            assert(session->commit_patch_stage(pending, err));
            session->history.collect(*session);
        };
        PatchPreset initial;
        initial.engine = engine;
        recall(initial);
        assert(std::filesystem::remove(wav1));
        assert(session->tracks->parts[slot].plugin_state.assets.empty());
        const auto revision = session->seq.revision;
        PolyphonicSession::PatchStage invalid;
        assert(session->begin_patch_stage(owner, initial, "urn:0lab:test:missing-preset", invalid, err));
        assert(!invalid.prepare(err) && session->seq.revision == revision);
        recall(*stored);
        assert(session->tracks->parts[slot].plugin_state.assets[0].bytes == bytes);
        assert(session->control_base(slot, 0) == stored->base.at(session->tracks->parts[slot].plugin_controls[0].symbol));
        if (!session->history.restore(*session, false, err)) {
            std::cerr << "Patch undo: " << err << "\n";
            assert(false);
        }
        assert(session->tracks->parts[slot].plugin_state.assets.empty());
        assert(session->history.restore(*session, true, err) && session->tracks->parts[slot].plugin_state.assets[0].bytes == bytes);
        std::cout << "samplv1 sample staging and portable patch recall/undo/redo passed\n";
    }
    std::cout << "Progress callbacks, cancel atomicity, broken/missing LV2 and WAV caps passed\n";
}

int main(int argc, char** argv) {
    if (const int r = run_lv2_helper(argc, argv); r >= 0) return r;
    enable_lv2_probe();
    assert(argc >= 2);
    const std::string mode = argv[1];
    if (mode == "--check-cache") {
        assert(argc == 6);
        check_cache_entry(argv[2], argv[3], std::strcmp(argv[4], "1") == 0, std::strcmp(argv[5], "1") == 0);
        return 0;
    }
    if (mode == "--warmup") {
        check_background_warmup();
        return 0;
    }
    if (mode == "--atomicity") {
        assert(argc == 3);
        check_progress_and_atomicity(argv[2]);
        return 0;
    }
    return 2;
}
