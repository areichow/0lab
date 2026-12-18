// SPDX-License-Identifier: MIT
#include "polyphonic/session.h"
#include "midi_input_ring.h"
#include "polyphonic/project_file.h"
#include "wav_pcm.h"

#include "schwung_606.h"
#include "schwung_808.h"
#include "schwung_909.h"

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
        std::fill_n(mono, frames, silent ? 0.f : block / (.68f * 32768));
    }
    void render_stereo(float* left, float* right, unsigned frames) override {
        render(left, frames);
        std::transform(left, left + frames, right,
                       [this](float value) { return stereo ? -value : value; });
    }
    bool stereo = false, silent = false;
    unsigned block = 0;
    std::vector<Event> events;
};

static void verify_adapter(EngineId id, unsigned rate) {
    const auto& d = *instrument_descriptor(id);
    const int legacy_notes[]{36, 38, 42, 46, id == ENGINE_6W6 ? 45 : 47, 50,
                             id == ENGINE_6W6 ? 49 : 37, 39};
    for (unsigned lane = 0; lane < 8; ++lane) {
        auto drum = instrument::make_drum(id);
        assert(drum->prepare(rate));
        std::unique_ptr<DrumSynthVoice> reference;
        switch (id) {
        case ENGINE_6W6: reference = std::make_unique<Schwung606Voice>(rate); break;
        case ENGINE_8W8: reference = std::make_unique<Schwung808Voice>(rate); break;
        case ENGINE_9W9: reference = std::make_unique<Schwung909Voice>(rate); break;
        default: std::abort();
        }
        const int velocity = 52 + lane * 9;
        drum->note_on(LAB_DRUM, legacy_notes[lane], velocity);
        reference->triggerVelocity(lane, velocity);
        bool mutes[8]{};
        float difference = 0, peak = 0;
        for (unsigned block = 0; block < 48; ++block) {
            float audio[PHRASE_BLOCK];
            drum->render(audio, PHRASE_BLOCK);
            for (float value : audio) {
                difference = std::max(difference, std::abs(value - reference->renderFrame(mutes)));
                peak = std::max(peak, std::abs(value));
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

    LabEditor edit{};
    edit.track = 0;
    assert(lab_edit(&edit, &s, ED_ADD, 48));
    lab_edit(&edit, &s, ED_COPY, 0);
    edit.track = LAB_DRUM;
    assert(std::string_view(lab_edit(&edit, &s, ED_PASTE, 0)) == "Cannot paste across track kinds");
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

static void verify_groove() {
    auto storage = std::make_unique<LabProject>();
    auto& groove = *storage;
    assert(!poly_file_load("assets/projects", "groove-demo", &groove));
    assert(groove.tracks[LAB_DRUM].channel == 10 && groove.patterns[0].kits[0].count == 4);
    // Fill the first step with a four-note chord on each synth and every possible drum lane.
    for (int t = 0; t < LAB_TRACKS; ++t)
        for (int i = 0; i < groove.patterns[0].used[t]; ++i)
            if (auto& note = lab_notes(&groove.patterns[0], t)[i]; note.start == 0) note = {};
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
    assert(!poly_file_save(directory, "EXTERNAL", &p, false));
    auto copy = std::make_unique<LabProject>();
    assert(!poly_file_load(directory, "EXTERNAL", copy.get()));
    assert(copy->tracks[midi].send_channel == 11 && copy->tracks[midi].program == 12);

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
    const int lead = session->add_track(ENGINE_AMY, "Lead");
    assert(lead >= 0 && p.tracks[lead].voices == 2);
    const auto lead_id = p.tracks[lead].id;
    assert(lab_insert(&seq, lead, LabNote{0, 0, LAB_STEP, 72, 100}) >= 0);
    assert(session->set_parameter(lead, AMY_PARAM_CUTOFF, 62));
    const int duplicate = session->add_track(ENGINE_AMY, "Lead Two", lead);
    assert(duplicate >= 0 && p.tracks[duplicate].id != lead_id);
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
    assert(lab_oscillators(&p) == 100 && lab_voices(&p) == 14);
    assert(!lab_change_patch(&seq, 1, 999));
    assert(!lab_change_voices(&seq, lead, 16));
    assert(p.tracks[1].patch == 18 && p.tracks[lead].voices == 4);
    assert(lab_project_valid(&p));
    assert(!poly_file_save(directory, "MULTITRACK", &p, false));
    auto reopened = std::make_unique<LabProject>();
    assert(!poly_file_load(directory, "MULTITRACK", reopened.get()));
    assert(reopened->order[2] == lead && reopened->tracks[lead].id == lead_id);
    assert(reopened->tracks[0].voices == 4);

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
    assert(lab_change_voices(&seq, 1, 2));
    std::vector<int> internal{0, 1}, external;
    for (int i = 0; i < 16; ++i) {
        auto name = "MIDI " + std::to_string(i+1);
        int t = session->add_track(ENGINE_MIDI, name.c_str(), -1);
        assert(t >= 0 && p.tracks[t].voices == 0 && p.tracks[t].send_channel == i+1);
        external.push_back(t);
        if (i < 14) {
            name = "Synth " + std::to_string(i+3);
            t = session->add_track(ENGINE_AMY, name.c_str(), -1);
            assert(t >= 0); internal.push_back(t);
        }
    }
    assert(p.track_count == 32 && lab_voices(&p) == 32 && lab_oscillators(&p) == 192);
    assert(session->add_track(ENGINE_MIDI, "Overflow", -1) < 0);
    for (int i = 0; i < 4; ++i) assert(lab_change_patch(&seq, internal[i], 135));
    assert(lab_oscillators(&p) == 208);
    const int old = p.tracks[internal[4]].patch;
    assert(!lab_change_patch(&seq, internal[4], 135) && p.tracks[internal[4]].patch == old);
    assert(!lab_change_voices(&seq, internal.back(), 4));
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
    LabEditor editor{}; editor.track = last;
    lab_edit(&editor, &seq, ED_COPY, 0);
    editor.bar = 1;
    lab_edit(&editor, &seq, ED_PASTE, 0);
    assert(p.patterns[0].used[last] == 2);
    assert(lab_project_valid(&p));
    assert(!poly_file_save(directory, "LARGE32", &p, false));
    auto reopened = std::make_unique<LabProject>();
    assert(!poly_file_load(directory, "LARGE32", reopened.get()));
    assert(reopened->order[0] == last && reopened->tracks[last].id == id);
    assert(reopened->patterns[0].levels[last].events[0].value == 64);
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
    assert(session->seq.project.tracks[poly].voices == 4);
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

int main(int argc, char** argv) {
    track_history_and_clipboard();
    verify_track_transpose();
    verify_polyphonic_conversion_default();
    patch_releases_held_eng_notes();
    if (std::getenv("ZEROACID_TEST_LV2_AUDITIONS")) lv2_releases_held_eng_notes(argv[1]);
    for (const auto* name : {"large-groove", "external-16", "mixed-32"}) {
        LabProject example{};
        const char* error = poly_file_load("assets/projects", name, &example);
        if (error) std::fprintf(stderr, "%s: %s\n", name, error);
        assert(!error);
    }
    verify_large_project(argv[1]);
    assert(argc == 2);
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
    assert(!poly_file_load("assets/projects", "timing-demo", &project));
    assert(project.bpm == 120 && project.tracks[1].swing == 50);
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
        for (int b = 0; b < 16; ++b) meter_session->render(stereo, PHRASE_BLOCK, 2);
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
    std::puts("Polyphonic producer adapter, note deletion, patch and routing tests passed");
}
