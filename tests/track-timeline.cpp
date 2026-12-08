// SPDX-License-Identifier: MIT
#include "polyphonic/track_file.h"
#include "polyphonic/track_transport.h"
#include <algorithm>
#include <cassert>
#include <fstream>
#include <iostream>
#include <tuple>
using namespace model;
using Hit = std::tuple<LabSound, int, int, int>;

static void output(void* raw, LabSound event, int track, int pitch, int velocity) {
    static_cast<std::vector<Hit>*>(raw)->emplace_back(event, track, pitch, velocity);
}
int main(int argc, char** argv) {
    assert(argc == 2);
    LabProject settings{};
    auto p = track_project_example(settings, true);
    assert(p.valid(settings));
    const std::filesystem::path dest(argv[1]);
    const auto path = dest / "long.ztrack";
    assert(!track_file_save(path, settings, p, false));
    LabProject loaded{};
    TrackProject copy;
    assert(!track_file_load(path, loaded, copy));
    assert(copy.parts[1].patterns.front().points.back().step == 900);
    assert(!track_file_save(dest / "again.ztrack", loaded, copy, false));
    std::ifstream first(path), second(dest / "again.ztrack");
    assert(std::string(std::istreambuf_iterator<char>(first), {}) ==
           std::string(std::istreambuf_iterator<char>(second), {}));

    {
        auto lv2 = track_project_example(settings, false, true);
        const int slot = lab_track_add(&settings, ENGINE_MIDI, "Fixture", -1);
        assert(slot >= 0);
        lv2.add(slot, settings.tracks[slot]);
        auto& part = lv2.parts[slot];
        assert(lv2.assign(part.owner, {TrackType::Plugin, "urn:unavailable:fixture"}, false));
        for (int i = 0; i < 290; ++i)
            part.plugin_controls.push_back({"port_" + std::to_string(i), {}, 0});
        part.plugin_controls[289].base = .375f;
        part.plugin_controls[289].cc = 75;
        auto& pattern = part.patterns[0];
        assert(pattern.point(9, 289, -3.125f));
        part.plugin_state.properties.push_back({"urn:fixture:path", "http://lv2plug.in/ns/ext/atom#Path",
            3, {'s','a','m','p','l','e','-','0','.','w','a','v',0}});
        part.plugin_state.assets.push_back({"sample-0.wav", {0, 10, 255}});
        assert(!track_file_save(dest / "plugin.ztrack", settings, lv2, false));
        LabProject lv2_loaded{};
        TrackProject restored;
        assert(!track_file_load(dest / "plugin.ztrack", lv2_loaded, restored));
        const auto& plugin = restored.parts[slot];
        assert(plugin.engine.plugin_uri == part.engine.plugin_uri);
        assert(plugin.plugin_controls[289].symbol == "port_289" && plugin.plugin_controls[289].base == .375f);
        assert(plugin.patterns[0].points[0].parameter == 289 && plugin.patterns[0].points[0].value == -3.125f);
        assert(plugin.plugin_state.assets[0].bytes == part.plugin_state.assets[0].bytes);
        assert(!restored.assign(part.owner, {TrackType::Plugin, "urn:different"}, false));
        p = track_project_example(settings, true);
    }

    auto& bass = p.parts[0];
    const auto origin = bass.launch;
    const auto alt = bass.chain.back().pattern;
    assert(p.rename(1, alt, "Turn renamed") && p.move(1, alt, -1));
    assert(bass.chain.back().pattern == alt && !p.remove(1, alt));
    auto& drums = p.parts[2].patterns.front();
    drums.steps = 15;
    drums.notes = {{0, 1, 36, 100}, {14 * LAB_STEP, 1, 38, 90}};
    drums.prepare();
    p.song = false;
    std::vector<Hit> events;
    TrackTransport transport(&events, output);
    assert(transport.start(p, settings, 0));
    transport.advance(p, settings, 0);
    const auto attacks = [&](int t, int pitch) {
        return std::count_if(events.begin(), events.end(), [&](auto e) {
            return std::get<0>(e) == LAB_ATTACK && std::get<1>(e) == t && std::get<2>(e) == pitch;
        });
    };
    assert(attacks(2, 36) == 1);
    const auto boundary = phrase_warp(15 * LAB_STEP, settings.swing);
    transport.advance(p, settings, boundary - 1);
    assert(attacks(2, 36) == 1 && attacks(2, 38) == 1);
    transport.advance(p, settings, boundary);
    assert(attacks(2, 36) == 2);
    transport.advance(p, settings, boundary + 1);
    assert(attacks(2, 36) == 2);
    transport.advance(p, settings, 64 * LAB_STEP);
    assert(transport.cursor(0).active == alt);
    assert(transport.queue(p, 0, origin) && transport.queue(p, 0, 0));
    transport.advance(p, settings, phrase_warp(73 * LAB_STEP, settings.swing));
    assert(transport.cursor(0).active == alt);
    assert(transport.queue(p, 0, alt) && transport.queue(p, 0, origin));
    transport.advance(p, settings, 82 * LAB_STEP);
    assert(transport.cursor(0).active == origin && transport.cursor(0).chain == -1);
    transport.stop(p);

    events.clear();
    transport.live(p, 0, TrackTransport::Keyboard, 55, 90);
    transport.live(p, 0, TrackTransport::Midi, 62, 74);
    assert((events.back() == Hit{LAB_ATTACK, 0, 62, 74}));
    const auto before = events.size();
    transport.live(p, 0, TrackTransport::Keyboard, 55, 0);
    assert(events.size() == before);
    transport.live(p, 0, TrackTransport::Keyboard, 51, 80);
    transport.live(p, 0, TrackTransport::Keyboard, 51, 0);
    assert((events.back() == Hit{LAB_ATTACK, 0, 62, 74}));
    transport.pedal(p, 0, true);
    const auto pedal = events.size();
    transport.live(p, 0, TrackTransport::Midi, 62, 0);
    assert(events.size() == pedal);
    transport.pedal(p, 0, false);
    assert((events.back() == Hit{LAB_RELEASE, 0, 62, 0}));

    assert(transport.arm(p, 0, alt) && transport.start(p, settings, 0));
    transport.advance(p, settings, phrase_warp(LAB_STEP, settings.swing));
    transport.live(p, 0, TrackTransport::Midi, 42, 93, false);
    transport.pedal(p, 0, true);
    transport.advance(p, settings, 2 * LAB_STEP);
    transport.live(p, 0, TrackTransport::Midi, 42, 0, false);
    transport.advance(p, settings, phrase_warp(3 * LAB_STEP, settings.swing));
    transport.pedal(p, 0, false);
    transport.advance(p, settings, 10 * LAB_STEP);
    transport.stop(p);
    assert(transport.commit_take(p) && transport.take_published());
    assert(bass.find(alt)->notes.size() == 1 && bass.find(alt)->notes.front().pitch == 42);
    const auto sustained_duration = bass.find(alt)->notes.front().duration;
    assert(sustained_duration >= 2 * LAB_STEP - 1 && sustained_duration <= 2 * LAB_STEP + 1);
    assert(transport.arm(p, 0, alt) && transport.start(p, settings, 0));
    transport.advance(p, settings, LAB_STEP);
    transport.live(p, 0, TrackTransport::Midi, 70, 90);
    transport.stop(p);
    assert(!transport.commit_take(p) && bass.find(alt)->notes.front().pitch == 42);

    // Record into an odd drum loop while the bass advances through its chain.
    assert(transport.arm(p, 2, drums.id) && transport.start(p, settings, 0));
    transport.advance(p, settings, LAB_STEP);
    transport.live(p, 2, TrackTransport::Midi, 42, 97, false);
    transport.advance(p, settings, phrase_warp(15 * LAB_STEP, settings.swing));
    assert(transport.pending_take() && !transport.commit_take(p));
    assert(drums.notes.front().pitch == 36 && transport.cursor(0).chain == 0);
    transport.advance(p, settings, 30 * LAB_STEP);
    assert(transport.playing() && transport.take_published() && !transport.pending_take());
    assert(drums.notes.size() == 1 && drums.notes.front().pitch == 42);
    assert(transport.cursor(0).origin == 0 && transport.cursor(0).chain == 0);
    transport.advance(p, settings, 64 * LAB_STEP);
    assert(transport.cursor(0).chain == 1);
    transport.stop(p);

    assert(transport.start_at(p, settings, 1, p.parts[1].launch, 900));
    assert(transport.cursor(1).step == 900 && transport.cursor(0).step == 0);
    transport.advance(p, settings, transport.position());
    assert(transport.cursor(1).has_automation[AMY_PARAM_PAN]);
    assert(transport.cursor(1).automation[AMY_PARAM_PAN] == 20);
    transport.stop(p);

    p.song = true;
    assert(transport.start(p, settings, 0));
    transport.advance(p, settings, 64 * LAB_STEP);
    assert(transport.section() == 1 && transport.cursor(1).origin == 0);
    assert(transport.advance(p, settings, 129 * LAB_STEP) && !transport.playing());
    assert(transport.start(p, settings, 1) && transport.position() == 64 * LAB_STEP);
    assert(!transport.cursor(0).active);
    transport.stop(p);
    assert(transport.start(copy, loaded, 0));
    transport.stop(copy);
    copy.song = false;
    assert(transport.start(copy, loaded, 0));
    transport.advance(copy, loaded, phrase_warp(900 * LAB_STEP, loaded.swing));
    assert(transport.cursor(1).step == 900);
    assert(transport.cursor(1).automation[AMY_PARAM_PAN] == 20);
    transport.stop(copy);

    // Track removal repairs song references without disturbing other IDs.
    const auto drums_id = copy.parts[2].owner;
    assert(!copy.assign(drums_id, {TrackType::Synth, {}}, false));
    assert(copy.parts[2].patterns[0].notes.size() > 1024);
    assert(copy.assign(drums_id, {TrackType::Synth, {}}, true));
    assert(copy.parts[2].patterns[0].notes.empty());
    assert(!copy.valid(loaded)); // The engine settings must change with the type.
    copy.erase(2);
    assert(lab_track_delete(&loaded, 2));
    assert(copy.valid(loaded));
    for (auto& section : copy.sections)
        for (auto a : section.assignments) assert(a.track != drums_id);

    // A rejected replacement cannot overwrite the last valid file.
    copy.parts[1].patterns[0].steps = 1025;
    assert(track_file_save(path, loaded, copy, true));
    assert(!track_file_load(path, loaded, copy));
    assert(copy.parts[1].patterns[0].steps == 1024);
    std::cout << "Track file, 1024 steps, step 900 automation, shared swing, chain queue, sections, mono and recording passed\n";
}
