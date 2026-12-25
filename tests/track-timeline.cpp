// SPDX-License-Identifier: MIT
#include "polyphonic/track_file.h"
#include "polyphonic/midi_import.h"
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
static void midi_import_timeline(const std::filesystem::path& scratch) {
    const auto files = scratch / "fixtures/data/0lab/midi";
    std::string error;
    assert(!read_midi_import(files / "04-BROKEN.mid", error) && !error.empty());
    const auto odd = read_midi_import(files / "02-ODD.midi", error);
    assert(odd && odd->division == 480 && odd->tempos.size() == 2 && odd->meters.size() == 2);
    assert(odd->tempos[0].micros_per_beat == 600000 && odd->tempos[1].tick == 3 * PHRASE_BEAT);
    assert(odd->meters[0].numerator == 3 && odd->meters[1].denominator == 8 && odd->ignored_messages == 2);
    {
        LabProject setup{};
        auto project = track_project_example(setup);
        const auto launch = project.parts[0].launch;
        const auto section = project.sections.front().assignments.front().pattern;
        const auto original_tempo = setup.bpm;
        assert(build_midi_import(*odd, {project.parts[0].owner}, false, setup, project, error) == 1);
        const auto& pattern = project.parts[0].patterns.back();
        assert(pattern.steps == 26 && pattern.straight_time && pattern.notes.size() == 2);
        assert(pattern.notes[0].start == 72000 && pattern.notes[1].start == 312000);
        assert(setup.bpm == original_tempo && project.parts[0].launch == launch);
        assert(project.sections.front().assignments.front().pattern == section);
        assert(build_midi_import(*odd, {project.parts[2].owner}, false, setup, project, error) == 0);
        assert(error.find("No drum lane") != std::string::npos);
    }
    {
        LabProject setup{};
        auto project = track_project_example(setup);
        const auto nine = read_midi_import(files / "05-NINE.mid", error);
        assert(nine && nine->sources.size() == 9);
        assert(build_midi_import(*nine, {}, true, setup, project, error) == 9);
        assert(setup.track_count == 9 && project.parts[0].patterns.back().notes.empty());
        assert(project.parts[1].patterns.back().notes.front().pitch == 61);
        assert(project.parts[2].patterns.back().notes.front().pitch == 36);
        for (int i = 3; i < 9; ++i) {
            const auto slot = setup.order[i];
            assert(setup.tracks[slot].engine == ENGINE_MIDI && !setup.tracks[slot].output[0]);
            assert(project.parts[slot].patterns.front().notes.front().pitch == 60 + i);
        }
        auto too_many = *nine;
        too_many.sources.resize(LAB_TRACKS + 1);
        assert(build_midi_import(too_many, {}, true, setup, project, error) == 0);
        assert(error.find("capacity") != std::string::npos);
    }
    {
        const auto overlap = read_midi_import(scratch / "fixtures/home/BROWSE/02-OVERLAP.mid", error);
        assert(overlap);
        for (bool new_track : {false, true}) {
            LabProject setup{};
            auto project = track_project_example(setup);
            const auto& original = project.parts[0];
            const auto existing = original.patterns;
            const auto launch = original.launch;
            const auto selected = original.selected;
            const int track_count = setup.track_count;
            bool shared_gates = false;
            const auto destination = new_track ? midi_import_new_track : original.owner;
            assert(build_midi_import(*overlap, {destination}, false, setup, project, error, &shared_gates) == 1);
            assert(shared_gates);
            assert(setup.track_count == track_count + int(new_track));
            assert(original.patterns.size() == existing.size() + int(!new_track));
            for (size_t i = 0; i < existing.size(); ++i)
                assert(original.patterns[i].id == existing[i].id && original.patterns[i].notes == existing[i].notes);
            assert(original.launch == launch && original.selected == selected);
            const int slot = new_track ? setup.order[track_count] : 0;
            const auto& added = project.parts[slot].patterns.back();
            assert((added.notes == std::vector<TrackNote>{{24000, 120000, 62, 96}, {120000, 72000, 62, 96}}));
            project.song = false;
            project.parts[slot].use_chain = false;
            project.parts[slot].launch = added.id;
            std::vector<Hit> events;
            TrackTransport transport(&events, output);
            assert(transport.start(project, setup, 0));
            transport.advance(project, setup, 191999);
            assert(std::count(events.begin(), events.end(), Hit{LAB_ATTACK, slot, 62, 96}) == 1);
            assert(std::count(events.begin(), events.end(), Hit{LAB_RELEASE, slot, 62, 0}) == 0);
            transport.advance(project, setup, 192000);
            assert(std::count(events.begin(), events.end(), Hit{LAB_RELEASE, slot, 62, 0}) == 1);
            transport.stop(project);
        }
    }
    LabProject setup{};
    auto project = track_project_example(setup);
    auto long_file = read_midi_import(files / "03-LONG.mid", error);
    assert(long_file && long_file->sources.size() == 2);
    const uint64_t boundary = uint64_t(track_steps_max) * LAB_STEP;
    // A nested note ends before the shared gate crosses into the next window.
    long_file->sources.front().notes.push_back({boundary - 8000, boundary - 2000, 60, 88});
    auto& first = project.parts[0];
    auto& second = project.parts[1];
    const auto start = first.patterns.size();
    const auto other = second.patterns.size();
    assert(build_midi_import(*long_file, {first.owner, second.owner}, false, setup, project, error) == 6);
    assert(first.patterns[start].steps == track_steps_max && first.patterns[start + 1].steps == track_steps_max);
    assert(first.patterns[start + 2].steps == 3 && first.patterns[start + 1].notes.front().duration == 6000);
    assert(second.patterns[other + 1].notes.empty() && second.patterns[other + 2].notes.empty());
    assert(first.patterns[start].notes.front().ties == TieOut && first.patterns[start + 1].notes.front().ties == TieIn);
    assert(first.patterns[start].continues_to == first.patterns[start + 1].id);
    assert(first.patterns[start].notes.size() == 2);
    const auto path = scratch / "midi.0tr";
    assert(!track_file_save(path, setup, project, false));
    assert(!track_file_load(path, setup, project));
    auto& part = project.parts[0];
    const auto a = part.patterns[start].id;
    const auto b = part.patterns[start + 1].id;
    for (bool song : {false, true}) {
        project.song = song;
        if (song) project.sections = {
            {"First", track_steps_max, 1, {{part.owner, SectionMode::Pattern, a}}},
            {"Second", track_steps_max, 1, {{part.owner, SectionMode::Pattern, b}}}
        };
        else {
            part.chain = {{a, 1}, {b, 1}};
            part.use_chain = true;
        }
        std::vector<Hit> events;
        TrackTransport transport(&events, output);
        assert(transport.start(project, setup, 0));
        transport.advance(project, setup, boundary - 12000);
        assert(std::count(events.begin(), events.end(), Hit{LAB_ATTACK, 0, 60, 96}) == 1);
        events.clear();
        transport.advance(project, setup, boundary + 5999);
        assert(transport.cursor(0).active == b);
        assert(std::none_of(events.begin(), events.end(), [](auto hit) {
            return std::get<1>(hit) == 0 && (std::get<0>(hit) == LAB_ATTACK || std::get<0>(hit) == LAB_RELEASE);
        }));
        transport.advance(project, setup, boundary + 6000);
        assert(std::count(events.begin(), events.end(), Hit{LAB_RELEASE, 0, 60, 0}) == 1);
        transport.stop(project);
    }
    std::vector<Hit> events;
    TrackTransport standalone(&events, output);
    assert(standalone.start(project, setup, 1));
    standalone.advance(project, setup, boundary);
    assert(std::count(events.begin(), events.end(), Hit{LAB_ATTACK, 0, 60, 96}) == 1);
    std::cout << "MIDI metadata, capacity, aligned windows, sustained PAT and SONG boundaries, and v18 round trip passed\n";
}

static void pcm_gates() {
    LabProject timing{};
    lab_project_init(&timing);
    timing.tracks[LAB_DRUM].engine = ENGINE_PCM;
    timing.swing = 50;
    auto project = track_project_blank(timing);
    auto& part = project.parts[LAB_DRUM];
    auto kit = std::make_shared<instrument::PcmKit>();
    kit->pads[0].audio = std::make_shared<instrument::PcmBuffer>();
    kit->pads[0].gated = true;
    part.pcm = kit;
    auto& pattern = part.patterns.front();
    const auto length = pattern.duration();
    pattern.notes = {{0, LAB_STEP, 36, 100}, {LAB_STEP / 2, LAB_STEP, 36, 81},
                     {LAB_STEP, LAB_STEP, 36, 110, 0, 0},
                     {length - LAB_STEP, 2 * LAB_STEP, 36, 85}};
    pattern.prepare();
    std::vector<Hit> played;
    TrackTransport transport(&played, [](void* data, LabSound kind, int t, int key, int velocity) {
        if (kind == LAB_ATTACK || kind == LAB_RELEASE) output(data, kind, t, key, velocity);
    });
    assert(transport.start(project, timing, 0));
    transport.advance(project, timing, LAB_STEP);
    assert((played == std::vector<Hit>{{LAB_ATTACK, LAB_DRUM, 36, 100}, {LAB_ATTACK, LAB_DRUM, 36, 81}}));
    transport.advance(project, timing, 3 * LAB_STEP / 2);
    assert((played.back() == Hit{LAB_RELEASE, LAB_DRUM, 36, 0}));
    // Wrap to a skipped attack. It cannot steal the previous hit's release.
    pattern.notes[0].probability = pattern.notes[1].probability = 0;
    pattern.prepare();
    transport.advance(project, timing, length);
    assert((played.back() == Hit{LAB_ATTACK, LAB_DRUM, 36, 85}));
    transport.advance(project, timing, length + LAB_STEP);
    assert((played.back() == Hit{LAB_RELEASE, LAB_DRUM, 36, 0}));
    transport.stop(project);
    played.clear();
    transport.live(project, LAB_DRUM, TrackTransport::Keyboard, 36, 100, true, true, 0);
    transport.live(project, LAB_DRUM, TrackTransport::Midi, 36, 95);
    transport.live(project, LAB_DRUM, TrackTransport::Keyboard, 36, 0, true, true, 0);
    assert(played.size() == 2);
    transport.live(project, LAB_DRUM, TrackTransport::Midi, 36, 0);
    assert((played.size() == 3 && played.back() == Hit{LAB_RELEASE, LAB_DRUM, 36, 0}));
    // A split MIDI gate continues into its adjacent window without retriggering.
    const auto first = pattern.id;
    const auto second = project.create(part.owner, "Window", 16);
    assert(second);
    part.chain = {{first, 1}, {second, 1}};
    part.use_chain = true;
    auto& a = *part.find(first);
    auto& b = *part.find(second);
    a.continues_to = second;
    b.continued_from = first;
    a.notes = {{length - LAB_STEP, LAB_STEP, 36, 89, TieOut}};
    b.notes = {{0, LAB_STEP, 36, 89, TieIn}};
    a.prepare();
    b.prepare();
    played.clear();
    assert(transport.start(project, timing, 0));
    transport.advance(project, timing, length + LAB_STEP);
    assert((played == std::vector<Hit>{{LAB_ATTACK, LAB_DRUM, 36, 89}, {LAB_RELEASE, LAB_DRUM, 36, 0}}));
    transport.stop(project);
    lab_project_clear(&timing);
}

int main(int argc, char** argv) {
    pcm_gates();
    assert(argc == 2);
    LabProject settings{};
    auto p = track_project_example(settings, true);
    assert(p.valid(settings));
    {
        LabProject live_settings{};
        auto live = track_project_example(live_settings);
        live.song = false;
        auto& part = live.parts[0];
        const auto a1 = part.launch;
        const auto original = *part.find(a1);
        std::vector<Hit> played, reference;
        auto baseline = live;
        TrackTransport transport(&played, output), control(&reference, output);
        assert(transport.start(live, live_settings, 0));
        assert(control.start(baseline, live_settings, 0));
        const auto a2 = live.create(part.owner, "A2", 16, a1);
        assert(a2 && part.selected == a2 && transport.cursor(0).pattern == part.find(a1));
        auto& edit = *part.find(a2);
        assert(edit.toggle(1, 91, 90, LAB_STEP));
        auto note = std::find_if(edit.notes.begin(), edit.notes.end(), [](auto n) { return n.pitch == 91; });
        assert(note != edit.notes.end());
        note->velocity = 113;
        edit.prepare();
        assert(edit.point_at(LAB_STEP, 0, 73));
        transport.advance(live, live_settings, original.duration() - 1);
        control.advance(baseline, live_settings, original.duration() - 1);
        assert(played == reference);
        assert(part.find(a1)->notes == original.notes && part.find(a1)->points == original.points);
        assert(transport.queue(live, 0, a2));
        transport.advance(live, live_settings, original.duration() + 2 * LAB_STEP);
        assert(transport.cursor(0).active == a2);
        assert(std::find(played.begin(), played.end(), Hit{LAB_ATTACK, 0, 91, 113}) != played.end());
        assert(transport.cursor(0).has_automation[0] && transport.cursor(0).automation[0] == 73);
    }
    const std::filesystem::path dest(argv[1]);
    midi_import_timeline(dest);
    {
        LabProject config{};
        auto project = track_project_example(config);
        project.song = false;
        auto& part = project.parts[0];
        part.use_chain = false;
        auto& pattern = *part.find(part.launch);
        pattern.notes = {{0, LAB_STEP * 3, 60, 90, 0, 0}, {1, LAB_STEP, 60, 91},
                         {0, LAB_STEP, 64, 92, 0, 50}};
        project.prepare();
        const auto file = dest / "chance.ztrack";
        assert(!track_file_save(file, config, project, false));
        TrackProject restored;
        LabProject loaded{};
        assert(!track_file_load(file, loaded, restored));
        assert(restored.parts[0].find(part.launch)->notes == pattern.notes);
        std::vector<Hit> hits;
        TrackTransport transport(&hits, output);
        assert(transport.start(project, config, 0));
        transport.advance(project, config, 2 * LAB_STEP);
        assert(std::count(hits.begin(), hits.end(), Hit{LAB_ATTACK, 0, 60, 90}) == 0);
        assert(std::count(hits.begin(), hits.end(), Hit{LAB_ATTACK, 0, 60, 91}) == 1);
        assert(std::count(hits.begin(), hits.end(), Hit{LAB_RELEASE, 0, 60, 0}) == 1);
        transport.advance(project, config, 32 * pattern.duration() - 1);
        const int hits64 = std::count(hits.begin(), hits.end(), Hit{LAB_ATTACK, 0, 64, 92});
        assert(hits64 > 0 && hits64 < 32);
        assert(std::count(hits.begin(), hits.end(), Hit{LAB_RELEASE, 0, 64, 0}) == hits64);
        transport.stop(project);
    }
    const auto path = dest / "long.ztrack";
    assert(!track_file_save(path, settings, p, false));
    LabProject loaded{};
    TrackProject copy;
    assert(!track_file_load(path, loaded, copy));
    assert(copy.parts[1].patterns.front().points.back().tick == 900 * LAB_STEP);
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
        CcRoute lv2_route{};
        lv2_route.address = 289;
        lv2_route.cc = 74;
        assert(part.cc_routes.set(lv2_route));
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
        assert(plugin.cc_routes.find(289) && plugin.cc_routes.find(289)->cc == 74);
        assert(plugin.patterns[0].points[0].parameter == 289 && plugin.patterns[0].points[0].value == -3.125f);
        assert(plugin.plugin_state.assets[0].bytes == part.plugin_state.assets[0].bytes);
        assert(!restored.assign(part.owner, {TrackType::Plugin, "urn:different"}, false));
        p = track_project_example(settings, true);
    }

    // V2 launch quantization leaves the edit pattern selected and switches
    // the transport at the next beat/bar, even inside a long pattern.
    for (const auto quantize : {LaunchQuantize::Imm, LaunchQuantize::Beat, LaunchQuantize::Bar}) {
        LabProject timing{};
        lab_project_init(&timing);
        timing.swing = 50;
        auto project = track_project_blank(timing);
        auto& part = project.parts[0];
        const auto original = part.launch;
        assert(part.find(original)->resize(64, false));
        const auto destination = project.create(part.owner, "Next", 16);
        part.selected = original;
        std::vector<Hit> played;
        TrackTransport transport(&played, output);
        assert(transport.start(project, timing, 0));
        transport.advance(project, timing, LAB_STEP);
        assert(transport.queue(project, 0, destination, quantize));
        if (quantize != LaunchQuantize::Imm) {
            const auto boundary = quantize == LaunchQuantize::Beat ? unsigned(PHRASE_BEAT) : unsigned(LAB_BAR);
            const auto saved = transport.launch_state(0);
            assert(transport.queue(project, 0, 0));
            transport.advance(project, timing, boundary - 1);
            assert(transport.cursor(0).active == original);
            transport.restore_launch(project, 0, saved);
            transport.advance(project, timing, boundary);
            assert(transport.cursor(0).origin == unsigned(boundary));
            transport.restore_launch(project, 0, saved);
            assert(transport.cursor(0).active == original);
            assert(transport.cursor(0).launch_at == 2 * boundary);
            transport.advance(project, timing, 2 * boundary);
        }
        assert(transport.cursor(0).active == destination);
        assert(part.selected == original && part.launch == original);
    }

    for (const int bars : {0, 1, 2}) {
        for (const bool running : {false, true}) {
            if (running && !bars) continue; // Uncounted live takes still wait for the next cycle.
            LabProject timing{};
            lab_project_init(&timing);
            auto project = track_project_blank(timing);
            auto& part = project.parts[0];
            auto& pattern = *part.find(part.selected);
            assert(pattern.resize(64, false));
            pattern.notes.push_back({0, LAB_STEP, 42, 90});
            pattern.prepare();
            std::vector<Hit> played;
            TrackTransport transport(&played, output);
            if (running) {
                assert(transport.start(project, timing, 0));
                transport.advance(project, timing, LAB_STEP);
            }
            assert(transport.arm(project, 0, pattern.id, bars * LAB_BAR));
            if (!running) assert(transport.start(project, timing, 0));
            const unsigned first_tick = bars * LAB_BAR + (running ? PHRASE_BEAT : 0);
            if (bars) {
                transport.advance(project, timing, first_tick - 1);
                assert(transport.counting_in());
                if (!running) {
                    assert(transport.cursor(0).step == -1);
                    assert(played.empty());
                }
                played.clear();
                transport.live(project, 0, TrackTransport::Keyboard, 60, 90, true, true, 0);
                transport.live(project, 0, TrackTransport::Midi, 67, 90);
                assert(std::count_if(played.begin(), played.end(), [](const Hit& hit) {
                    return std::get<0>(hit) == LAB_ATTACK;
                }) == 2);
                assert(!transport.captured_notes(0, pattern.id));
            }
            transport.advance(project, timing, first_tick);
            assert(!transport.counting_in() && transport.cursor(0).origin == first_tick);
            if (!running && !bars) assert(played.empty());
            if (bars) {
                played.clear();
                transport.live(project, 0, TrackTransport::Keyboard, 60, 0, true, true, 0);
                transport.live(project, 0, TrackTransport::Midi, 67, 0);
                assert(std::count_if(played.begin(), played.end(), [](const Hit& hit) {
                    return std::get<0>(hit) == LAB_RELEASE;
                }) == 2);
            }
            transport.live(project, 0, TrackTransport::Keyboard, 64, 100);
            const auto* preview = transport.captured_notes(0, pattern.id);
            assert(preview && preview->size() == 1 && preview->front().pitch == 64);
            assert(pattern.notes.size() == 1 && pattern.notes.front().pitch == 42);
            transport.advance(project, timing, first_tick + LAB_STEP);
            transport.live(project, 0, TrackTransport::Keyboard, 64, 0);
            transport.advance(project, timing, first_tick + pattern.duration());
            transport.stop(project);
            assert(transport.commit_take(project));
            assert(pattern.notes.size() == 1 && pattern.notes[0].pitch == 64 &&
                   pattern.notes[0].start == 0 && pattern.notes[0].duration == LAB_STEP);
        }
    }

    for (const int override_swing : {0, 50, 75}) {
        LabProject timing{};
        lab_project_init(&timing);
        timing.swing = 65;
        timing.tracks[0].swing = override_swing;
        auto project = track_project_blank(timing);
        auto& part = project.parts[0];
        auto& pattern = *part.find(part.selected);
        pattern.notes = {{LAB_STEP, LAB_STEP, 64, 95}};
        pattern.prepare();
        std::vector<Hit> played;
        TrackTransport transport(&played, output);
        assert(transport.start(project, timing, 0));
        const double onset = phrase_warp(LAB_STEP, override_swing ? override_swing : timing.swing);
        transport.advance(project, timing, onset - 1);
        assert(played.empty());
        transport.advance(project, timing, onset);
        assert((played == std::vector<Hit>{{LAB_ATTACK, 0, 64, 95}}));
    }

    {
        LabProject timing{};
        lab_project_init(&timing);
        auto project = track_project_blank(timing);
        auto& part = project.parts[0];
        std::vector<Hit> played;
        TrackTransport transport(&played, output);
        assert(transport.arm(project, 0, part.selected, LAB_BAR));
        assert(transport.start(project, timing, 0));
        transport.advance(project, timing, LAB_STEP);
        transport.live(project, 0, TrackTransport::Keyboard, 60, 90);
        transport.live(project, 0, TrackTransport::Keyboard, 60, 0);
        transport.advance(project, timing, LAB_BAR + LAB_STEP);
        transport.live(project, 0, TrackTransport::Keyboard, 64, 90);
        transport.live(project, 0, TrackTransport::Keyboard, 64, 0);
        transport.advance(project, timing, 2 * LAB_BAR);
        assert(transport.pending_take() && transport.commit_take(project));
        transport.advance(project, timing, 2 * LAB_BAR + LAB_STEP);
        assert(transport.take_published());
        assert(std::find(played.begin(), played.end(), Hit{LAB_ATTACK, 0, 64, 90}) != played.end());
        assert(part.find(part.selected)->notes.size() == 1);
        assert(part.find(part.selected)->notes.front().pitch == 64);
    }

    {
        LabProject timing{};
        lab_project_init(&timing);
        timing.swing = 50;
        auto project = track_project_blank(timing);
        auto& pattern = project.parts[0].patterns[0];
        std::vector<Hit> played;
        TrackTransport transport(&played, output);
        assert(transport.arm(project, 0, pattern.id) && transport.start(project, timing, 0));
        const auto key = [&](int index, int velocity) {
            transport.live(project, 0, TrackTransport::Keyboard, 64, velocity, true, true, index);
        };
        transport.advance(project, timing, 1000);
        key(0, 91);
        transport.advance(project, timing, 3000);
        key(1, 110);
        transport.advance(project, timing, 6000);
        key(1, 0);
        assert((played == std::vector<Hit>{{LAB_ATTACK, 0, 64, 91}}));
        transport.advance(project, timing, 11000);
        key(0, 0);
        assert((played.back() == Hit{LAB_RELEASE, 0, 64, 0}));
        transport.advance(project, timing, pattern.duration());
        transport.stop(project);
        assert(transport.commit_take(project));
        assert(pattern.notes.size() == 2);
        assert((pattern.notes[0] == TrackNote{1000, 10000, 64, 91}));
        assert((pattern.notes[1] == TrackNote{3000, 3000, 64, 110}));

        key(0, 80);
        transport.release_track_source(project, 0, TrackTransport::Keyboard);
        key(1, 90);
        const auto count = played.size();
        key(0, 0); // An outgoing engine's release cannot touch a new owner.
        assert(played.size() == count && transport.keyboard_sounding(0, 1));
        transport.release(project, TrackTransport::Keyboard);
        assert((played.back() == Hit{LAB_RELEASE, 0, 64, 0}));
        assert(!transport.keyboard_sounding(0, 1));

        project.parts[0].voice = VoiceMode::Mono;
        key(0, 82);
        transport.live(project, 0, TrackTransport::Keyboard, 67, 91, true, true, 2);
        key(1, 92);
        assert((played.back() == Hit{LAB_ATTACK, 0, 64, 92}));
        key(1, 0);
        assert((played.back() == Hit{LAB_ATTACK, 0, 67, 91}));
        transport.live(project, 0, TrackTransport::Keyboard, 67, 0, true, true, 2);
        assert((played.back() == Hit{LAB_ATTACK, 0, 64, 82}));
    }

    // Expressive capture preserves both edges of overlapping attacks and the
    // insertion order of controller events delivered on the same render block.
    for (const int swing : {50, 65}) {
        LabProject timing{};
        lab_project_init(&timing);
        timing.swing = swing;
        auto take = track_project_blank(timing);
        auto& pattern = take.parts[0].patterns[0];
        std::vector<Hit> played;
        TrackTransport recorder(&played, output);
        assert(recorder.arm(take, 0, pattern.id) && recorder.start(take, timing, 0));
        const auto advance = [&](unsigned tick) { recorder.advance(take, timing, phrase_warp(tick, timing.swing)); };
        advance(13000);
        recorder.live(take, 0, TrackTransport::Midi, 60, 93);
        recorder.live(take, 0, TrackTransport::Midi, 64, 76);
        advance(16000);
        recorder.live(take, 0, TrackTransport::Midi, 60, 82);
        recorder.record_cc(0, 74, 41);
        assert(recorder.record_point(0, AMY_PARAM_PAN, 54));
        timing.swing = swing == 50 ? 50 : 58;
        // A tempo change affects the render-frame-to-tick clock in the
        // session. Swing changes are applied from the next pair.
        advance(52000);
        recorder.live(take, 0, TrackTransport::Midi, 60, 0);
        advance(63000);
        recorder.live(take, 0, TrackTransport::Midi, 60, 0);
        recorder.live(take, 0, TrackTransport::Midi, 64, 0);
        advance(pattern.duration());
        recorder.stop(take);
        assert(recorder.commit_take(take));
        assert(pattern.notes.size() == 3 && pattern.points.size() == 2);
        assert(pattern.notes[0].start == 13000 && pattern.notes[0].duration == 39000);
        assert(pattern.notes[1].start == 13000 && pattern.notes[1].duration == 50000);
        assert(pattern.notes[2].start == 16000 && pattern.notes[2].duration == 47000);
        assert(pattern.points[0].tick == 16000 && pattern.points[0].parameter == track_cc_base + 74);
        timing.swing = swing;
        assert(recorder.start(take, timing, 0));
        played.clear();
        advance(12999);
        assert(played.empty());
        advance(13000);
        assert(played.size() == 2 && std::get<0>(played[0]) == LAB_ATTACK);
        advance(16000);
        assert(recorder.cursor(0).automation[AMY_PARAM_PAN] == 54);
        assert(std::find(played.begin(), played.end(), Hit{LAB_CC, 0, 74, 41}) != played.end());
        recorder.stop(take);

        pattern.quantized = true;
        assert(recorder.arm(take, 0, pattern.id) && recorder.start(take, timing, 0));
        advance(14123);
        recorder.live(take, 0, TrackTransport::Midi, 70, 91);
        recorder.record_cc(0, 74, 52);
        advance(14678);
        recorder.live(take, 0, TrackTransport::Midi, 70, 0);
        advance(pattern.duration());
        recorder.stop(take);
        assert(recorder.commit_take(take));
        assert(pattern.notes[0].start == LAB_STEP && pattern.notes[0].duration == LAB_STEP);
        assert(pattern.points.back().tick == LAB_STEP && take.valid(timing));
    }

    TrackPattern triplet;
    triplet.notes = {{22500, 1000, 60, 95}};
    QuantizeOptions triplet_options;
    triplet_options.grid = PHRASE_BEAT / 6;
    assert(!edit_pattern(triplet, PatternAction::Quantize, track_content_max, 75, {}, triplet_options));
    assert(triplet.notes[0].start == 32000 && !triplet.straight_time);

    // Straight targets are stored in the same straight clock used by replay.
    TrackPattern edits;
    edits.steps = 5;
    edits.notes = {{16000, 10000, 60, 81}, {16000, 10000, 64, 96}, {49000, 52000, 67, 70}};
    edits.points = {{17000, AMY_PARAM_PAN, 61}, {17500, track_cc_base + 74, 99}};
    auto partial = edits;
    QuantizeOptions options;
    options.mode = QuantizeSwing::Straight;
    options.strength = 50;
    assert(!edit_pattern(partial, PatternAction::Quantize, track_content_max, 60, {}, options));
    assert(partial.straight_time && partial.notes[0].start == 21600 && partial.notes[0].duration == 11200);
    options.strength = 100;
    assert(!edit_pattern(edits, PatternAction::Quantize, track_content_max, 60, {}, options));
    assert(edits.notes[0].start == LAB_STEP && edits.notes[0].pitch == 60 && edits.notes[1].pitch == 64);
    auto once = edits;
    assert(!edit_pattern(edits, PatternAction::Quantize, track_content_max, 60, {}, options));
    for (size_t i = 0; i < edits.notes.size(); ++i) {
        assert(edits.notes[i].start == once.notes[i].start && edits.notes[i].duration == once.notes[i].duration);
    }
    assert(edits.points[0].tick == LAB_STEP && edits.points[1].tick == LAB_STEP);
    options.mode = QuantizeSwing::Explicit;
    options.swing = 67;
    options.ends = true;
    assert(!edit_pattern(edits, PatternAction::Quantize, track_content_max, 58, {}, options));
    assert(edits.notes[0].start == uint32_t(phrase_warp(LAB_STEP, 67)) && edits.notes[0].duration > 0);
    const PatternRange range{LAB_STEP, PHRASE_BEAT / 2, true, true};
    const auto counts = pattern_counts(edits, range);
    assert(counts.notes == 2 && counts.automation == 2);
    assert(!edit_pattern(edits, PatternAction::Clear, track_content_max, 50, range));
    assert(edits.notes.size() == 1 && edits.points.empty());
    assert(!edit_pattern(edits, PatternAction::Halve, track_content_max, 50));
    assert(edits.steps == 3 && edits.notes[0].start + edits.notes[0].duration <= edits.duration());
    assert(!edit_pattern(edits, PatternAction::Double, track_content_max, 50));
    assert(edits.steps == 6 && edits.notes[1].start - edits.notes[0].start == 3 * LAB_STEP);
    assert(edits.resize(track_steps_max, false) && edit_pattern(edits, PatternAction::Double, track_content_max, 50));
    assert(edits.steps == track_steps_max && edits.notes.size() == 2);

    // WP 5.7: Destructive pattern transpose (bounds, clamp/drop, zero no-op, summary).
    {
        TrackPattern tr;
        tr.steps = 16;
        tr.notes = {{0, LAB_STEP, 6, 90}, {LAB_STEP, LAB_STEP * 2, 60, 100}, {4 * LAB_STEP, LAB_STEP, 120, 80}};
        tr.points = {{LAB_STEP, AMY_PARAM_PAN, 64}};
        tr.prepare();
        const auto s_up = pattern_transpose_summary(tr, 12);
        assert(s_up.total == 3 && s_up.out_of_range == 1);
        const auto s_dn = pattern_transpose_summary(tr, -12);
        assert(s_dn.total == 3 && s_dn.out_of_range == 1);
        const auto s_zero = pattern_transpose_summary(tr, 0);
        assert(s_zero.total == 3 && s_zero.out_of_range == 0);
        assert(edit_pattern(tr, PatternAction::Transpose, track_content_max, 50, {}, {}, 0, {37, false}) != nullptr);
        assert(edit_pattern(tr, PatternAction::Transpose, track_content_max, 50, {}, {}, 0, {-37, false}) != nullptr);

        const auto orig_notes = tr.notes;
        const auto orig_points = tr.points;
        assert(!edit_pattern(tr, PatternAction::Transpose, track_content_max, 50, {}, {}, 0, {0, false}));
        assert(tr.notes == orig_notes && tr.points == orig_points);

        auto clamped = tr;
        assert(!edit_pattern(clamped, PatternAction::Transpose, track_content_max, 50, {}, {}, 0, {12, false}));
        assert(clamped.notes.size() == 3);
        assert(clamped.notes[0].pitch == 18 && clamped.notes[1].pitch == 72 && clamped.notes[2].pitch == 127);
        assert(clamped.notes[0].start == 0 && clamped.notes[1].duration == LAB_STEP * 2 && clamped.points == orig_points);

        auto clamped_low = tr;
        assert(!edit_pattern(clamped_low, PatternAction::Transpose, track_content_max, 50, {}, {}, 0, {-12, false}));
        assert(clamped_low.notes.size() == 3);
        assert(clamped_low.notes[0].pitch == 0 && clamped_low.notes[1].pitch == 48 && clamped_low.notes[2].pitch == 108);

        auto dropped = tr;
        assert(!edit_pattern(dropped, PatternAction::Transpose, track_content_max, 50, {}, {}, 0, {-12, true}));
        assert(dropped.notes.size() == 2);
        assert(dropped.notes[0].pitch == 48 && dropped.notes[1].pitch == 108 && dropped.points == orig_points);

        auto dropped_high = tr;
        assert(!edit_pattern(dropped_high, PatternAction::Transpose, track_content_max, 50, {}, {}, 0, {12, true}));
        assert(dropped_high.notes.size() == 2);
        assert(dropped_high.notes[0].pitch == 18 && dropped_high.notes[1].pitch == 72);
    }

    auto& bass = p.parts[0];
    const auto origin = bass.launch;
    const auto alt = bass.chain.back().pattern;
    assert(p.rename(1, alt, "Turn renamed") && p.move(1, alt, -1));
    assert(bass.chain.back().pattern == alt);
    auto deletion = p;
    assert(deletion.remove(1, alt) && deletion.valid(settings));
    assert(deletion.parts[0].chain.back().pattern != alt && !deletion.parts[0].find(alt));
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
    transport.record_cc(0, 64, 127);
    transport.advance(p, settings, 2 * LAB_STEP);
    transport.live(p, 0, TrackTransport::Midi, 42, 0, false);
    transport.advance(p, settings, phrase_warp(3 * LAB_STEP, settings.swing));
    transport.pedal(p, 0, false);
    transport.record_cc(0, 64, 0);
    transport.advance(p, settings, 10 * LAB_STEP);
    transport.stop(p);
    assert(transport.commit_take(p) && transport.take_published());
    assert(bass.find(alt)->notes.size() == 1 && bass.find(alt)->notes.front().pitch == 42);
    const auto sustained_duration = bass.find(alt)->notes.front().duration;
    assert(sustained_duration == LAB_STEP && bass.find(alt)->points.size() == 2);
    assert(transport.arm(p, 0, alt) && transport.start(p, settings, 0));
    transport.advance(p, settings, LAB_STEP);
    transport.live(p, 0, TrackTransport::Midi, 70, 90);
    transport.stop(p);
    assert(!transport.commit_take(p) && bass.find(alt)->notes.front().pitch == 42);

    // Record into an odd drum loop while the bass advances through its chain.
    assert(transport.arm(p, 2, drums.id) && transport.start(p, settings, 0));
    transport.advance(p, settings, LAB_STEP);
    transport.live(p, 2, TrackTransport::Midi, 42, 97, false);
    assert(!transport.commit_take(p)); // Prepare the staged replacement while capture runs.
    transport.advance(p, settings, phrase_warp(15 * LAB_STEP, settings.swing));
    assert(transport.playing() && transport.take_published() && !transport.pending_take());
    assert(drums.notes.size() == 1 && drums.notes.front().pitch == 42);
    transport.advance(p, settings, 30 * LAB_STEP);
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
    copy.parts[1].patterns[0].steps = track_steps_max;
    assert(!track_file_save(path, loaded, copy, true));
    copy.parts[1].patterns[0].steps = track_steps_max + 1;
    assert(track_file_save(path, loaded, copy, true));
    assert(!track_file_load(path, loaded, copy));
    assert(copy.parts[1].patterns[0].steps == track_steps_max);

    // WP 5.3: Nondestructive track-wide transpose (OD-5.6), held-note ownership,
    // DUB/TAKE untransposed capture, out-of-range skipping, drum exclusion,
    // start-pattern resolution, and TRACKS 12 / v11 compatibility.
    {
        LabProject ts{};
        auto tp = track_project_example(ts);
        tp.song = false;
        tp.parts[0].use_chain = false;
        tp.parts[0].voice = VoiceMode::Poly;
        tp.parts[1].voice = VoiceMode::Mono;
        auto& p0 = *tp.parts[0].find(tp.parts[0].launch);
        auto& p1 = *tp.parts[1].find(tp.parts[1].launch);
        p0.notes.clear();
        p0.points.clear();
        p0.steps = 16;
        // Normal note (60) + high note (120) + low note (5) for out-of-range skip tests.
        p0.notes.push_back({0, LAB_STEP * 4, 60, 100});
        p0.notes.push_back({LAB_STEP * 2, LAB_STEP, 120, 90});
        p0.notes.push_back({LAB_STEP * 4, LAB_STEP, 5, 80});
        p0.prepare();
        p1.notes.clear();
        p1.points.clear();
        p1.steps = 16;
        p1.notes.push_back({0, LAB_STEP * 2, 48, 95});
        p1.prepare();

        // 1. Drum exclusion & validation bounds.
        tp.parts[LAB_DRUM].transpose = 5;
        assert(!tp.valid(ts));
        tp.parts[LAB_DRUM].transpose = 0;
        tp.parts[0].transpose = 49;
        assert(!tp.valid(ts));
        tp.parts[0].transpose = -49;
        assert(!tp.valid(ts));
        tp.parts[0].transpose = 12;
        assert(tp.valid(ts));
        // Stored notes must never be mutated; out-of-range count reflects pitch 120 + 12 = 132.
        assert(p0.notes[0].pitch == 60 && p0.notes[1].pitch == 120 && p0.notes[2].pitch == 5);
        assert(pattern_skipped_transpose_count(tp.parts[0], p0) == 1);
        assert(track_skipped_transpose_count(tp.parts[0]) == 1);

        // 2. Sequence playback applies transpose once, skips out-of-range without clamping,
        //    and releases active sequence notes at their original sounding pitch when transpose changes mid-note!
        std::vector<Hit> tr_events;
        TrackTransport tr(&tr_events, [](void* ctx, LabSound kind, int track, int item, int vel) {
            if (kind == LAB_ATTACK || kind == LAB_RELEASE)
                static_cast<std::vector<Hit>*>(ctx)->emplace_back(kind, track, item, vel);
        });
        assert(tr.start(tp, ts, 0));
        // Tick 0: pitch 60 + 12 -> 72 attacks on track 0; track 1 plays 48; drum track 2 plays untransposed 36.
        tr.advance(tp, ts, LAB_STEP);
        assert(std::find(tr_events.begin(), tr_events.end(), Hit{LAB_ATTACK, 0, 72, 100}) != tr_events.end());
        assert(std::find(tr_events.begin(), tr_events.end(), Hit{LAB_ATTACK, 1, 48, 95}) != tr_events.end());
        assert(std::find(tr_events.begin(), tr_events.end(), Hit{LAB_ATTACK, LAB_DRUM, 36, 110}) != tr_events.end());
        // Change transpose mid-note from +12 to -7 while pitch 60 (sounding 72) is still held!
        tp.parts[0].transpose = -7;
        tr_events.clear();
        // Tick 2*LAB_STEP: pitch 120 - 7 = 113 attacks (in range now!).
        tr.advance(tp, ts, LAB_STEP * 2 + 1);
        assert(std::find(tr_events.begin(), tr_events.end(), Hit{LAB_ATTACK, 0, 113, 90}) != tr_events.end());
        tr_events.clear();
        // Tick 4*LAB_STEP: pitch 60 releases -> MUST release sounding pitch 72 (not 53!),
        // and pitch 5 - 7 = -2 -> MUST be skipped (not clamped to 0!).
        tr.advance(tp, ts, LAB_STEP * 4 + 1);
        assert(std::find(tr_events.begin(), tr_events.end(), Hit{LAB_RELEASE, 0, 72, 0}) != tr_events.end());
        assert(std::none_of(tr_events.begin(), tr_events.end(), [](const Hit& h) {
            return std::get<0>(h) == LAB_ATTACK && std::get<1>(h) == 0 && std::get<2>(h) == 0;
        }));
        tr.stop(tp);

        // 3. Held-note ownership across transpose changes: Keyboard (owned slot), MIDI + sustain pedal, Mono mode.
        tr_events.clear();
        tp.parts[0].transpose = 5;
        // Keyboard owned key_slot 0: raw 60 sounds at 65.
        tr.live(tp, 0, TrackTransport::Keyboard, 60, 100, true, true, 0);
        assert((tr_events.back() == Hit{LAB_ATTACK, 0, 65, 100}));
        // Change transpose while key is held!
        tp.parts[0].transpose = -12;
        tr_events.clear();
        // Release key_slot 0 with raw 60 -> MUST release 65!
        tr.live(tp, 0, TrackTransport::Keyboard, 60, 0, true, true, 0);
        assert((tr_events == std::vector<Hit>{{LAB_RELEASE, 0, 65, 0}}));

        // Keyboard out-of-range press (120 + 12 = 132) skips attack and skips release even if transpose returns to 0.
        tp.parts[0].transpose = 12;
        tr_events.clear();
        tr.live(tp, 0, TrackTransport::Keyboard, 120, 100, true, true, 1);
        assert(tr_events.empty());
        tp.parts[0].transpose = 0;
        tr.live(tp, 0, TrackTransport::Keyboard, 120, 0, true, true, 1);
        assert(tr_events.empty());

        // MIDI + Sustain pedal + overlapping raw pitches resolving to same sounding pitch across transpose change.
        tp.parts[0].transpose = 5;
        tr_events.clear();
        tr.live(tp, 0, TrackTransport::Midi, 60, 100); // sounds 65
        assert((tr_events == std::vector<Hit>{{LAB_ATTACK, 0, 65, 100}}));
        tr.pedal(tp, 0, true);
        tr_events.clear();
        tr.live(tp, 0, TrackTransport::Midi, 60, 0); // sustained at 65
        assert(tr_events.empty());
        tp.parts[0].transpose = 0;
        tr.live(tp, 0, TrackTransport::Midi, 65, 90); // raw 65 also sounds 65
        tr.pedal(tp, 0, false); // raw 65 is STILL down -> 65 must stay sounding!
        assert(tr_events.empty());
        tr.live(tp, 0, TrackTransport::Midi, 65, 0); // now 65 releases cleanly!
        assert((tr_events == std::vector<Hit>{{LAB_RELEASE, 0, 65, 0}}));

        // Mono mode held-note ownership across transpose change.
        tp.parts[1].transpose = 0;
        tr_events.clear();
        tr.live(tp, 1, TrackTransport::Keyboard, 60, 100, true, true, 2); // sounds 60
        assert((tr_events.back() == Hit{LAB_ATTACK, 1, 60, 100}));
        tp.parts[1].transpose = 7;
        tr_events.clear();
        tr.live(tp, 1, TrackTransport::Keyboard, 62, 100, true, true, 3); // sounds 69 (releases 60, attacks 69)
        assert((tr_events == std::vector<Hit>{{LAB_RELEASE, 1, 60, 0}, {LAB_ATTACK, 1, 69, 100}}));
        tr_events.clear();
        tr.live(tp, 1, TrackTransport::Keyboard, 62, 0, true, true, 3); // releases 69, returns to held 60!
        assert((tr_events == std::vector<Hit>{{LAB_RELEASE, 1, 69, 0}, {LAB_ATTACK, 1, 60, 100}}));
        tr_events.clear();
        tr.live(tp, 1, TrackTransport::Keyboard, 60, 0, true, true, 2); // releases 60 cleanly!
        assert((tr_events == std::vector<Hit>{{LAB_RELEASE, 1, 60, 0}}));

        // 4. TAKE capture with transpose != 0 stores untransposed pitch and replays identically to audition!
        tp.parts[0].transpose = 7;
        p0.notes.clear();
        p0.prepare();
        tr_events.clear();
        assert(tr.arm(tp, 0, p0.id) && tr.start(tp, ts, 0));
        tr.advance(tp, ts, LAB_STEP);
        tr.live(tp, 0, TrackTransport::Keyboard, 60, 100, true, true, 0); // heard as 67
        assert((tr_events.back() == Hit{LAB_ATTACK, 0, 67, 100}));
        tr.advance(tp, ts, LAB_STEP * 3);
        tr.live(tp, 0, TrackTransport::Keyboard, 60, 0, true, true, 0);
        tr.advance(tp, ts, phrase_warp(16 * LAB_STEP, ts.swing));
        tr.stop(tp);
        assert(tr.commit_take(tp) && tr.take_published());
        // Stored note MUST be untransposed raw pitch 60!
        assert(p0.notes.size() == 1 && p0.notes.front().pitch == 60);
        // Replay with transpose = +7 MUST sound pitch 67 (matching capture audition)!
        tr_events.clear();
        assert(tr.start(tp, ts, 0));
        tr.advance(tp, ts, LAB_STEP * 2);
        assert(std::find(tr_events.begin(), tr_events.end(), Hit{LAB_ATTACK, 0, 67, 100}) != tr_events.end());
        tr.stop(tp);
        // Changing transpose to +2 replays the same stored note at 62!
        tp.parts[0].transpose = 2;
        tr_events.clear();
        assert(tr.start(tp, ts, 0));
        tr.advance(tp, ts, LAB_STEP * 2);
        assert(std::find(tr_events.begin(), tr_events.end(), Hit{LAB_ATTACK, 0, 62, 100}) != tr_events.end());
        tr.stop(tp);

        // 5. Start-pattern resolution across Pattern, Chain, Song (Pattern/Chain/Stop/Continue), Take, and Queued!
        const auto pat1 = tp.parts[0].patterns[0].id;
        const auto pat2 = tp.parts[0].patterns[1].id;
        tp.song = false;
        tp.parts[0].use_chain = false;
        tp.parts[0].launch = pat2;
        auto info = tr.resolve_start_pattern(tp, 0);
        assert(info.start_pattern == pat2 && info.source == StartPatternInfo::Source::Pattern && !info.chained);

        tp.parts[0].use_chain = true;
        tp.parts[0].chain = {{pat1, 1}, {pat2, 2}};
        info = tr.resolve_start_pattern(tp, 0);
        assert(info.start_pattern == pat1 && info.source == StartPatternInfo::Source::Chain && info.chained);

        tp.song = true;
        tp.sections = {
            {"Sec1", 16, 1, {{tp.parts[0].owner, SectionMode::Pattern, pat2},
                             {tp.parts[1].owner, SectionMode::Continue, 0}}},
            {"Sec2", 16, 1, {{tp.parts[0].owner, SectionMode::Chain, 0}}}
        };
        info = tr.resolve_start_pattern(tp, 0, 0);
        assert(info.start_pattern == pat2 && info.source == StartPatternInfo::Source::SongPattern && !info.song_stopped);
        info = tr.resolve_start_pattern(tp, 1, 0);
        assert(info.start_pattern == 0 && info.song_stopped);
        info = tr.resolve_start_pattern(tp, 0, 1);
        assert(info.start_pattern == pat1 && info.source == StartPatternInfo::Source::SongChain && info.chained);

        // Live active & queued resolution.
        tp.song = false;
        tp.parts[0].use_chain = false;
        tp.parts[0].launch = pat1;
        assert(tr.start(tp, ts, 0));
        assert(tr.queue(tp, 0, pat2, LaunchQuantize::Bar));
        info = tr.resolve_start_pattern(tp, 0);
        assert(info.active_pattern == pat1 && info.queued_pattern == pat2);
        tr.stop(tp);

        // 6. ZEROACID TRACKS 14 save/reload round-trip + v11 backwards-compat defaulting transpose/master to 0!
        tp.parts[0].transpose = -17;
        tp.parts[1].transpose = 24;
        const auto v14_path = std::filesystem::path(argv[1]) / "transpose-v14.0tr";
        assert(!track_file_save(v14_path, ts, tp, false));
        LabProject reloaded_s{};
        TrackProject reloaded_p;
        assert(!track_file_load(v14_path, reloaded_s, reloaded_p));
        assert(reloaded_p.parts[0].transpose == -17 && reloaded_p.parts[1].transpose == 24 &&
               reloaded_p.parts[LAB_DRUM].transpose == 0);
        // Downgrade v14 -> v11 by stripping master/keyboard/transpose rows and changing header to 11.
        const auto v11_path = std::filesystem::path(argv[1]) / "compat-v11.ztrack";
        {
            std::ifstream in(v14_path);
            std::ofstream out(v11_path);
            std::string line;
            assert(std::getline(in, line) && line == "ZEROACID TRACKS 16");
            out << "ZEROACID TRACKS 11\n";
            int fx_seen = 0;
            while (std::getline(in, line)) {
                if (line.rfind("cc_routes ", 0) == 0 || line.rfind("cc_route ", 0) == 0 ||
                    line.rfind("input_quantize ", 0) == 0 || line.rfind("part_quantize ", 0) == 0 ||
                    line.rfind("master ", 0) == 0 || line.rfind("keyboard ", 0) == 0 ||
                    line.rfind("transpose ", 0) == 0) continue;
                out << line << '\n';
                if (line.rfind("fx ", 0) == 0 && ++fx_seen == 4) {
                    for (int r = 0; r < 4; ++r) out << "fx_cc 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n";
                    fx_seen = 0;
                }
            }
        }
        assert(!track_file_load(v11_path, reloaded_s, reloaded_p));
        assert(reloaded_p.parts[0].transpose == 0 && reloaded_p.parts[1].transpose == 0);
        assert(reloaded_p.keyboard == KeyboardSettings{} && reloaded_p.master_level == 0);

        tp.keyboard = {8, PlayScale::Dorian, 5};
        const auto keyboard_path = std::filesystem::path(argv[1]) / "keyboard-v14.0tr";
        assert(!track_file_save(keyboard_path, ts, tp, false));
        assert(!track_file_load(keyboard_path, reloaded_s, reloaded_p));
        assert(reloaded_p.keyboard == tp.keyboard && reloaded_p.parts[0].transpose == -17);

        const auto invalid_path = std::filesystem::path(argv[1]) / "invalid-keyboard.0tr";
        {
            std::ifstream in(keyboard_path);
            std::ofstream out(invalid_path);
            for (std::string line; std::getline(in, line);)
                out << (line.rfind("keyboard ", 0) == 0 ? "keyboard 8 4 9" : line) << '\n';
        }
        assert(track_file_load(invalid_path, reloaded_s, reloaded_p));
        assert(reloaded_p.keyboard == tp.keyboard && reloaded_p.parts[0].transpose == -17);
        assert(!track_file_load(v14_path, reloaded_s, reloaded_p));
        assert(reloaded_p.keyboard == KeyboardSettings{});
    }

    // WP 5.5: silent-Continue warning detection, polyrhythmic multi-section phase continuity & .0tr round-trip.
    {
        LabProject ss{};
        lab_project_init(&ss);
        ss.swing = 50;
        auto sp = track_project_blank(ss);
        const TrackId t1 = sp.parts[0].owner;
        const TrackId t2 = sp.parts[1].owner;
        const TrackId t3 = sp.parts[LAB_DRUM].owner;
        const PatternId p1a = sp.parts[0].patterns[0].id;
        const PatternId p1b = sp.create(t1, "B2", 8);
        const PatternId p2a = sp.parts[1].patterns[0].id;
        const PatternId p3a = sp.parts[LAB_DRUM].patterns[0].id;
        // Polyrhythmic pattern lengths: T1 = 7 steps, T2 = 16 steps, T3 = 15 steps.
        sp.parts[0].patterns[0].steps = 7;
        sp.parts[0].patterns[0].notes.push_back({0, LAB_STEP, 48, 100});
        sp.parts[0].patterns[1].notes.push_back({0, LAB_STEP, 55, 100});
        sp.parts[0].chain = {{p1a, 1}, {p1b, 1}};
        sp.parts[1].patterns[0].steps = 16;
        sp.parts[1].patterns[0].notes.push_back({0, LAB_STEP, 60, 90});
        sp.parts[LAB_DRUM].patterns[0].steps = 15;
        sp.parts[LAB_DRUM].patterns[0].notes.push_back({0, 1, 36, 110});
        sp.parts[LAB_DRUM].patterns[0].notes.push_back({4 * LAB_STEP, 1, 38, 100});
        sp.prepare();

        sp.song = true;
        sp.loop = false;
        sp.sections = {
            {"Intro", 16, 1, {{t1, SectionMode::Pattern, p1a},
                              {t2, SectionMode::Continue, 0},
                              {t3, SectionMode::Pattern, p3a}}},
            {"Main",  16, 2, {{t1, SectionMode::Continue, 0},
                              {t2, SectionMode::Stop, 0},
                              {t3, SectionMode::Continue, 0}}},
            {"Break", 16, 1, {{t1, SectionMode::Chain, 0},
                              {t2, SectionMode::Continue, 0},
                              {t3, SectionMode::Continue, 0}}},
            {"Outro", 16, 1, {{t1, SectionMode::Continue, 0},
                              {t2, SectionMode::Pattern, p2a},
                              {t3, SectionMode::Stop, 0}}},
            {"Tail",   8, 1, {{t1, SectionMode::Stop, 0},
                              {t2, SectionMode::Continue, 0},
                              {t3, SectionMode::Continue, 0}}},
        };
        assert(sp.valid(ss));

        // Silent-Continue detection checks:
        assert(!section_continue_silent(sp, 0, t1)); // Pattern, not Continue
        assert(section_continue_silent(sp, 0, t2));  // Sec 0 Continue -> silent!
        assert(!section_continue_silent(sp, 1, t1)); // Sec 0 Pat -> Sec 1 Continue -> active
        assert(!section_continue_silent(sp, 1, t3)); // Sec 0 Pat -> Sec 1 Continue -> active
        assert(section_continue_silent(sp, 2, t2));  // Sec 1 Stop -> Sec 2 Continue -> silent!
        assert(!section_continue_silent(sp, 2, t3)); // Sec 0 Pat -> Sec 1 Cont -> Sec 2 Cont -> active!
        assert(!section_continue_silent(sp, 3, t1)); // Sec 2 Chain -> Sec 3 Continue -> active!
        assert(!section_continue_silent(sp, 4, t2)); // Sec 3 Pat -> Sec 4 Continue -> active!
        assert(section_continue_silent(sp, 4, t3));  // Sec 3 Stop -> Sec 4 Continue -> silent!

        // Polyrhythmic playback phase continuity across sections:
        std::vector<std::tuple<LabSound, int, int, int>> song_log;
        TrackTransport st(&song_log, [](void* ctx, LabSound kind, int track, int item, int vel) {
            if (kind == LAB_ATTACK || kind == LAB_RELEASE)
                static_cast<std::vector<std::tuple<LabSound, int, int, int>>*>(ctx)->emplace_back(kind, track, item, vel);
        });
        assert(st.start(sp, ss, 0));
        // Advance through Sec 0 (16 steps) into Sec 1 (step 16..31):
        // T3 has 15-step pattern: fires kick (36) at step 0, 15, 30, 45...
        // Because Sec 1 is Continue, T3 must NOT reset at step 16! Its snare (step 4) fires at step 15+4=19!
        bool ended = false;
        for (int step = 0; step < 88 && !ended; ++step) {
            ended = st.advance(sp, ss, double((step + 1) * LAB_STEP));
            if (step == 16) {
                assert(st.section() == 1);
                assert(st.cursor(LAB_DRUM).origin == 15 * LAB_STEP); // phase preserved across Sec 0->1!
                assert(st.cursor(0).origin == 14 * LAB_STEP);        // 7-step bass phase preserved (0,7,14)!
                assert(st.cursor(1).active == 0);                    // T2 silent in Sec 0 & Sec 1!
            }
            if (step == 48) {
                assert(st.section() == 2);
                assert(st.cursor(0).chain == 0);                     // T1 restarted Chain at Sec 2!
                assert(st.cursor(0).origin == 48 * LAB_STEP);
                assert(st.cursor(1).active == 0);                    // T2 silent-Continue in Sec 2!
                assert(st.cursor(LAB_DRUM).origin == 45 * LAB_STEP); // T3 still continuous (0,15,30,45)!
            }
            if (step == 64) {
                assert(st.section() == 3);
                assert(st.cursor(1).active == p2a);                  // T2 launched Pattern in Sec 3!
                assert(st.cursor(LAB_DRUM).active == 0);             // T3 Stopped in Sec 3!
            }
            if (step == 80) {
                assert(st.section() == 4);
                assert(st.cursor(0).active == 0);                    // T1 Stopped in Sec 4
                assert(st.cursor(1).active == p2a);                  // T2 Continued into Sec 4!
                assert(st.cursor(LAB_DRUM).active == 0);             // T3 silent-Continue after Stop!
            }
        }
        assert(ended); // Play Once ends cleanly at step 88 (16 + 16*2 + 16 + 16 + 8)

        // Loop mode wraps cleanly back to Sec 0 instead of ending:
        sp.loop = true;
        assert(st.start(sp, ss, 0));
        ended = st.advance(sp, ss, double(88 * LAB_STEP + 1));
        assert(!ended && st.playing() && st.section() == 0);
        st.stop(sp);

        // .0tr save/reload round-trip for multi-section song arrangement:
        const auto song_path = std::filesystem::path(argv[1]) / "wp55-song.0tr";
        assert(!track_file_save(song_path, ss, sp, false));
        LabProject rs{};
        TrackProject rp;
        assert(!track_file_load(song_path, rs, rp));
        assert(rp.song && rp.loop && rp.sections.size() == 5);
        assert(rp.sections[1].name == "Main" && rp.sections[1].steps == 16 && rp.sections[1].repeats == 2);
        assert(section_continue_silent(rp, 2, t2) && !section_continue_silent(rp, 2, t3));
    }

    // WP 5.8: Optional live input quantization (OFF, 1/8, 1/16, 1/16T, 1/32), swing > 50%,
    // DUB vs TAKE, loop-boundary early/late wrap without double-trigger or dropped release,
    // count-in boundary attacks, track transpose interaction, OFF parity, and v15 persistence.
    {
        LabProject qs{};
        lab_project_init(&qs);
        qs.swing = 50;
        TrackProject qp = track_project_blank(qs);
        const PatternId pat_id = qp.parts[0].selected;

        using Hit = std::tuple<LabSound, int, int, int>;
        std::vector<Hit> hits;
        TrackTransport tr(&hits, [](void* ctx, LabSound kind, int slot, int item, int value) {
            static_cast<std::vector<Hit>*>(ctx)->push_back({kind, slot, item, value});
        });

        // 1. Every grid (1/8, 1/16, 1/16T, 1/32) in TAKE with held duration preservation and min gate >= LAB_STEP/8.
        struct GridCase { InputQuantize iq; double attack; double release; uint32_t expected_start; uint32_t expected_dur; };
        const GridCase cases[] = {
            {InputQuantize::Eighth,           25000.0, 26000.0, 48000u, input_quantize_min_gate}, // short tap clamped to LAB_STEP/8
            {InputQuantize::Sixteenth,        14000.0, 40000.0, 24000u, 26000u},                  // held duration preserved
            {InputQuantize::SixteenthTriplet, 15500.0, 31500.0, 16000u, 16000u},                  // 1/16T = 16000 ticks
            {InputQuantize::ThirtySecond,     11000.0, 20000.0, 12000u, 9000u},                   // 1/32 = 12000 ticks
        };
        for (const auto& c : cases) {
            qp.input_quantize = c.iq;
            qp.parts[0].input_quantize = TrackInputQuantize::Inherit;
            auto& pat = *qp.parts[0].find(pat_id);
            pat.notes.clear();
            pat.prepare();
            assert(tr.arm(qp, 0, pat_id) && tr.start(qp, qs, 0));
            tr.advance(qp, qs, c.attack);
            tr.live(qp, 0, TrackTransport::Midi, 60, 100);
            tr.advance(qp, qs, c.release);
            tr.live(qp, 0, TrackTransport::Midi, 60, 0);
            tr.advance(qp, qs, double(pat.duration()));
            tr.stop(qp);
            assert(tr.commit_take(qp));
            assert(pat.notes.size() == 1);
            assert(pat.notes[0].start == c.expected_start && pat.notes[0].duration == c.expected_dur);
            assert(pat.notes[0].pitch == 60 && pat.notes[0].velocity == 100);
        }

        // 2. Track override (OFF overrides project 1/16 -> byte-identical rev40 FREE parity, min gate 1).
        qp.input_quantize = InputQuantize::Sixteenth;
        qp.parts[0].input_quantize = TrackInputQuantize::Off;
        assert(effective_input_quantize(qp, 0) == InputQuantize::Off);
        {
            auto& pat = *qp.parts[0].find(pat_id);
            pat.notes.clear();
            pat.prepare();
            assert(tr.arm(qp, 0, pat_id) && tr.start(qp, qs, 0));
            tr.advance(qp, qs, 14123.0);
            tr.live(qp, 0, TrackTransport::Midi, 62, 95);
            tr.advance(qp, qs, 14125.0);
            tr.live(qp, 0, TrackTransport::Midi, 62, 0);
            tr.advance(qp, qs, double(pat.duration()));
            tr.stop(qp);
            assert(tr.commit_take(qp));
            assert(pat.notes.size() == 1 && pat.notes[0].start == 14123u && pat.notes[0].duration == 2u);
        }

        // 3. Swing > 50% (60% song swing): audible 14000 is closer to 0 than swung 16th (28800);
        // audible 15000 is closer to swung 16th (28800) -> snaps to straight tick 24000 (which replays at 28800).
        qs.swing = 60;
        qp.input_quantize = InputQuantize::Sixteenth;
        qp.parts[0].input_quantize = TrackInputQuantize::Inherit;
        {
            auto& pat = *qp.parts[0].find(pat_id);
            pat.notes.clear();
            pat.prepare();
            assert(tr.arm(qp, 0, pat_id) && tr.start(qp, qs, 0));
            tr.advance(qp, qs, 14000.0);
            tr.live(qp, 0, TrackTransport::Midi, 60, 90);
            tr.advance(qp, qs, 14500.0);
            tr.live(qp, 0, TrackTransport::Midi, 60, 0);
            tr.advance(qp, qs, 15000.0);
            tr.live(qp, 0, TrackTransport::Midi, 64, 92);
            tr.advance(qp, qs, 30000.0);
            tr.live(qp, 0, TrackTransport::Midi, 64, 0);
            tr.advance(qp, qs, double(pat.duration()));
            tr.stop(qp);
            assert(tr.commit_take(qp));
            assert(pat.notes.size() == 2);
            assert(pat.notes[0].start == 0u && pat.notes[0].pitch == 60 && pat.notes[0].duration == input_quantize_min_gate);
            assert(pat.notes[1].start == LAB_STEP && pat.notes[1].pitch == 64);
        }

        // 4. Loop-boundary wrap in TAKE:
        //    - Late attack within half a grid of pattern end wraps cleanly to tick 0.
        //    - Holding across the loop boundary preserves the true held duration (never collapses or drops release)
        //      AND suppresses double-trigger at tick 0 of the immediately following cycle, while playing on cycle 2!
        qs.swing = 50;
        qp.input_quantize = InputQuantize::Sixteenth;
        qp.parts[0].input_quantize = TrackInputQuantize::Inherit;
        {
            auto& pat = *qp.parts[0].find(pat_id);
            pat.notes.clear();
            pat.prepare();
            const uint32_t len = pat.duration(); // 384000
            hits.clear();
            assert(tr.arm(qp, 0, pat_id) && tr.start(qp, qs, 0));
            tr.advance(qp, qs, double(len - 6000)); // 378000, within half a 1/16 (12000) of 384000
            tr.live(qp, 0, TrackTransport::Keyboard, 67, 101, true, true, 0);
            // Pre-stage take before boundary as poll() does on the main thread.
            tr.commit_take(qp);
            hits.clear();
            // Advance across loop boundary to 396000 (12000 ticks past wrap -> 18000 total held):
            tr.advance(qp, qs, double(len + 12000));
            // Must NOT double-trigger pitch 67 at tick 0 of cycle 1!
            for (const auto& h : hits)
                assert(!(std::get<0>(h) == LAB_ATTACK && std::get<2>(h) == 67));
            // Release keyboard note at 396000: live voice releases AND captured duration updates to 18000!
            tr.live(qp, 0, TrackTransport::Keyboard, 67, 0, true, true, 0);
            assert(std::any_of(hits.begin(), hits.end(), [](const Hit& h) {
                return std::get<0>(h) == LAB_RELEASE && std::get<2>(h) == 67;
            }));
            assert(tr.commit_take(qp));
            assert(pat.notes.size() == 1 && pat.notes[0].start == 0u && pat.notes[0].duration == 18000u);
            // On cycle 2 (2 * len = 768000), the wrapped tick-0 note MUST play normally!
            hits.clear();
            tr.advance(qp, qs, double(2 * len + 100));
            assert(std::any_of(hits.begin(), hits.end(), [](const Hit& h) {
                return std::get<0>(h) == LAB_ATTACK && std::get<2>(h) == 67;
            }));
            tr.stop(qp);
        }

        // 5. Loop-boundary wrap in DUB (capture_snap + suppress_zero_attack):
        {
            auto& pat = *qp.parts[0].find(pat_id);
            pat.notes.clear();
            pat.prepare();
            const uint32_t len = pat.duration();
            assert(tr.start(qp, qs, 0));
            tr.advance(qp, qs, double(len - 5000));
            const auto snap = tr.capture_snap(qp, 0);
            assert(snap.tick == 0u && snap.wrapped);
            tr.suppress_zero_attack(0, pat_id, 69, tr.cursor(0).origin + len);
            pat.notes.push_back({snap.tick, LAB_STEP, 69, 100});
            pat.prepare();
            tr.refresh(qp, qs, 0, false);
            hits.clear();
            tr.advance(qp, qs, double(len + 100)); // cycle 1 tick 0 suppressed!
            for (const auto& h : hits)
                assert(!(std::get<0>(h) == LAB_ATTACK && std::get<2>(h) == 69));
            hits.clear();
            tr.advance(qp, qs, double(2 * len + 100)); // cycle 2 tick 0 plays!
            assert(std::any_of(hits.begin(), hits.end(), [](const Hit& h) {
                return std::get<0>(h) == LAB_ATTACK && std::get<2>(h) == 69;
            }));
            tr.stop(qp);
        }

        // 6. Count-in boundary: pre-roll attack before count-in end remains uncaptured; post-boundary attack is captured & snapped!
        {
            auto& pat = *qp.parts[0].find(pat_id);
            pat.notes.clear();
            pat.prepare();
            assert(tr.arm(qp, 0, pat_id, LAB_BAR) && tr.start(qp, qs, 0, 0, LAB_BAR));
            tr.advance(qp, qs, double(LAB_BAR - 2000)); // still in pre-roll count-in!
            tr.live(qp, 0, TrackTransport::Midi, 60, 100);
            tr.advance(qp, qs, double(LAB_BAR - 500));
            tr.live(qp, 0, TrackTransport::Midi, 60, 0);
            tr.advance(qp, qs, double(LAB_BAR + 13000)); // inside take, snaps to LAB_STEP (24000)
            tr.live(qp, 0, TrackTransport::Midi, 65, 110);
            tr.advance(qp, qs, double(LAB_BAR + 25000));
            tr.live(qp, 0, TrackTransport::Midi, 65, 0);
            tr.advance(qp, qs, double(LAB_BAR + pat.duration()));
            tr.stop(qp);
            assert(tr.commit_take(qp));
            assert(pat.notes.size() == 1 && pat.notes[0].pitch == 65 && pat.notes[0].start == LAB_STEP && pat.notes[0].duration == 12000u);
        }

        // 7. Track transpose interaction (WP 5.3 / OD-5.6): stores untransposed pitch 60 while live audition & playback sound 65 (+5)!
        {
            qp.parts[0].transpose = 5;
            auto& pat = *qp.parts[0].find(pat_id);
            pat.notes.clear();
            pat.prepare();
            hits.clear();
            assert(tr.arm(qp, 0, pat_id) && tr.start(qp, qs, 0));
            tr.advance(qp, qs, 13000.0);
            tr.live(qp, 0, TrackTransport::Midi, 60, 105);
            assert(std::any_of(hits.begin(), hits.end(), [](const Hit& h) {
                return std::get<0>(h) == LAB_ATTACK && std::get<2>(h) == 65; // live audition transposed once!
            }));
            tr.advance(qp, qs, 30000.0);
            tr.live(qp, 0, TrackTransport::Midi, 60, 0);
            tr.advance(qp, qs, double(pat.duration()));
            tr.stop(qp);
            assert(tr.commit_take(qp));
            assert(pat.notes.size() == 1 && pat.notes[0].pitch == 60 && pat.notes[0].start == LAB_STEP); // stored untransposed!
            hits.clear();
            assert(tr.start(qp, qs, 0));
            tr.advance(qp, qs, double(LAB_STEP + 10));
            assert(std::any_of(hits.begin(), hits.end(), [](const Hit& h) {
                return std::get<0>(h) == LAB_ATTACK && std::get<2>(h) == 65; // playback transposed once!
            }));
            tr.stop(qp);
            qp.parts[0].transpose = 0;
        }

        // 8. .0tr v15 persistence round-trip + legacy v14 defaulting to OFF/Inherit + invalid rejection.
        qp.input_quantize = InputQuantize::SixteenthTriplet;
        qp.parts[0].input_quantize = TrackInputQuantize::ThirtySecond;
        qp.parts[1].input_quantize = TrackInputQuantize::Off;
        const auto v15_path = std::filesystem::path(argv[1]) / "wp58-v15.0tr";
        assert(!track_file_save(v15_path, qs, qp, false));
        LabProject ls{};
        TrackProject lp;
        assert(!track_file_load(v15_path, ls, lp));
        assert(lp.input_quantize == InputQuantize::SixteenthTriplet);
        assert(lp.parts[0].input_quantize == TrackInputQuantize::ThirtySecond);
        assert(lp.parts[1].input_quantize == TrackInputQuantize::Off);
        assert(effective_input_quantize(lp, 0) == InputQuantize::ThirtySecond);
        assert(effective_input_quantize(lp, 1) == InputQuantize::Off);
        assert(effective_input_quantize(lp, LAB_DRUM) == InputQuantize::SixteenthTriplet);

        // Downgrade v15 -> v14: must load with InputQuantize::Off / TrackInputQuantize::Inherit!
        const auto v14_compat = std::filesystem::path(argv[1]) / "wp58-v14-compat.0tr";
        {
            std::ifstream in(v15_path);
            std::ofstream out(v14_compat);
            std::string line;
            assert(std::getline(in, line) && line == "ZEROACID TRACKS 16");
            out << "ZEROACID TRACKS 14\n";
            int fx_seen = 0;
            while (std::getline(in, line)) {
                if (line.rfind("cc_routes ", 0) == 0 || line.rfind("cc_route ", 0) == 0 ||
                    line.rfind("input_quantize ", 0) == 0 || line.rfind("part_quantize ", 0) == 0) continue;
                out << line << '\n';
                if (line.rfind("fx ", 0) == 0 && ++fx_seen == 4) {
                    for (int r = 0; r < 4; ++r) out << "fx_cc 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n";
                    fx_seen = 0;
                }
            }
        }
        assert(!track_file_load(v14_compat, ls, lp));
        assert(lp.input_quantize == InputQuantize::Off);
        assert(lp.parts[0].input_quantize == TrackInputQuantize::Inherit);
        assert(effective_input_quantize(lp, 0) == InputQuantize::Off);

        // Reject out-of-range input_quantize:
        const auto bad_iq = std::filesystem::path(argv[1]) / "wp58-bad-iq.0tr";
        {
            std::ifstream in(v15_path);
            std::ofstream out(bad_iq);
            for (std::string line; std::getline(in, line);)
                out << (line.rfind("input_quantize ", 0) == 0 ? "input_quantize 9" : line) << '\n';
        }
        assert(track_file_load(bad_iq, ls, lp) != nullptr);
    }

    // WP 5.18: Audio track persistence (.0tr v19), validation, duplication, and transport launch/grid-wrap/section semantics.
    {
        LabProject as{};
        lab_project_init(&as);
        as.swing = 50;
        TrackProject ap = track_project_blank(as);
        const int aud_slot = lab_track_add(&as, ENGINE_MIDI, "Backing", -1);
        assert(aud_slot >= 0);
        ap.add(aud_slot, as.tracks[aud_slot]);
        const TrackId aud_id = ap.parts[aud_slot].owner;
        assert(ap.assign(aud_id, {TrackType::Audio, {}}, true));

        const PatternId p1 = ap.parts[aud_slot].patterns[0].id;
        ap.parts[aud_slot].patterns[0].audio = {"/tmp/backing-a.wav", 4410, 88200, 8820, 44100, true};
        const PatternId p2 = ap.create(aud_id, "Chorus", 16, p1);
        assert(p2 != 0);
        // Duplication copies PatternAudio cleanly!
        assert(ap.parts[aud_slot].find(p2)->audio == ap.parts[aud_slot].find(p1)->audio);
        ap.parts[aud_slot].find(p2)->audio = {"/tmp/backing-b.wav", 0, 132300, 0, 132300, false};
        assert(ap.valid(as));

        // Invalid PatternAudio bounds rejected by TrackProject::valid():
        auto bad = ap;
        bad.parts[aud_slot].find(p1)->audio.start_frame = 90000; // start > end
        assert(!bad.valid(as));
        bad = ap;
        bad.parts[aud_slot].find(p1)->audio.loop_start = 1000; // loop_start < start
        assert(!bad.valid(as));
        bad = ap;
        bad.parts[aud_slot].find(p1)->audio.loop_end = 99000; // loop_end > end
        assert(!bad.valid(as));
        bad = ap;
        bad.parts[aud_slot].find(p1)->audio.loop_start = 44100; // loop=true with loop_start == loop_end
        assert(!bad.valid(as));
        bad = ap;
        bad.parts[aud_slot].find(p1)->notes.push_back({0, LAB_STEP, 60, 100}); // notes forbidden on Audio
        assert(!bad.valid(as));

        // v19 save & reload round-trip:
        ap.song = true;
        ap.sections = {
            {"Verse", 16, 1, {{aud_id, SectionMode::Pattern, p1}}},
            {"Hold",  16, 1, {{aud_id, SectionMode::Continue, 0}}},
            {"Chor",  16, 1, {{aud_id, SectionMode::Pattern, p2}}},
            {"End",   16, 1, {{aud_id, SectionMode::Stop, 0}}},
        };
        const auto v19_path = std::filesystem::path(argv[1]) / "wp518-audio.0tr";
        assert(!track_file_save(v19_path, as, ap, false));
        {
            std::ifstream in(v19_path);
            std::string first_line;
            assert(std::getline(in, first_line) && first_line == "ZEROACID TRACKS 19");
        }
        LabProject reloaded_as{};
        TrackProject reloaded_ap;
        assert(!track_file_load(v19_path, reloaded_as, reloaded_ap));
        assert(reloaded_ap.parts[aud_slot].engine.type == TrackType::Audio);
        assert(reloaded_ap.parts[aud_slot].find(p1)->audio == ap.parts[aud_slot].find(p1)->audio);
        assert(reloaded_ap.parts[aud_slot].find(p2)->audio == ap.parts[aud_slot].find(p2)->audio);

        // Transport launch semantics: grid wrap does NOT relaunch, section entry / queue / stop / panic DO!
        struct LaunchRec { int slot; PatternId id; bool relaunch; };
        std::vector<LaunchRec> launches;
        TrackTransport tr(&launches,
            [](void*, LabSound, int, int, int) {},
            nullptr,
            [](void* ctx, int slot, PatternId id, bool relaunch) {
                static_cast<std::vector<LaunchRec>*>(ctx)->push_back({slot, id, relaunch});
            });

        // Pattern mode: same-pattern grid wrap passes relaunch=false!
        ap.song = false;
        ap.parts[aud_slot].launch = p1;
        assert(tr.start(ap, as, 0));
        assert(launches.size() == 1 && launches[0].id == p1 && launches[0].relaunch);
        launches.clear();
        // Wrap across 2 bars of a 16-step pattern:
        tr.advance(ap, as, double(LAB_BAR * 2 + LAB_STEP));
        assert(!launches.empty());
        for (const auto& l : launches) assert(l.id == p1 && !l.relaunch);
        // Queued pattern launch passes relaunch=true:
        launches.clear();
        assert(tr.queue(ap, aud_slot, p2, LaunchQuantize::Imm));
        assert(launches.size() == 1 && launches[0].id == p2 && launches[0].relaunch);
        // Stop clears stream (id == 0):
        launches.clear();
        tr.stop(ap);
        assert(launches.size() == 1 && launches[0].id == 0 && launches[0].relaunch);

        // Song mode: Pattern -> Continue (no launch!) -> Pattern p2 (relaunch=true) -> Stop (id=0):
        ap.song = true;
        launches.clear();
        assert(tr.start(ap, as, 0));
        assert(launches.size() == 1 && launches[0].id == p1 && launches[0].relaunch);
        launches.clear();
        tr.advance(ap, as, double(LAB_BAR + LAB_STEP)); // Entered Sec 1 (Continue)
        assert(tr.section() == 1);
        for (const auto& l : launches) assert(!l.relaunch); // Grid wrap only, no section relaunch
        launches.clear();
        tr.advance(ap, as, double(LAB_BAR * 2 + LAB_STEP)); // Entered Sec 2 (Pattern p2)
        assert(tr.section() == 2);
        assert(std::any_of(launches.begin(), launches.end(), [&](const LaunchRec& l) { return l.id == p2 && l.relaunch; }));
        launches.clear();
        tr.advance(ap, as, double(LAB_BAR * 3 + LAB_STEP)); // Entered Sec 3 (Stop)
        assert(tr.section() == 3);
        assert(std::any_of(launches.begin(), launches.end(), [](const LaunchRec& l) { return l.id == 0 && l.relaunch; }));
        tr.panic(ap);
        assert(launches.back().id == 0);
    }

    std::cout << "Track file, length limits, step 900 automation, shared swing, chain queue, sections, mono, recording, WP 5.3 transpose, WP 5.5 song, WP 5.8 input quantize and WP 5.18 audio passed\n";
}
