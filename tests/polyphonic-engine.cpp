// SPDX-License-Identifier: MIT
#include "polyphonic/session.h"
#include "polyphonic/project_file.h"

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
        std::fill_n(mono, frames, ++block / (.68f * 32768));
    }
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
            lab_automation_values(&tap.seq->project.kits[engine - ENGINE_6W6],
                                  instrument_descriptor(engine)->parameter_count, note, values);
            tap.applied = engine == ENGINE_6W6 ? values[tap.parameter] : -1;
        } else if (type == LAB_ATTACK) tap.hits.emplace_back(note, tap.applied);
    }
};

static void verify_automation() {
    LabSequencer s;
    DrumTrace trace{};
    trace.seq = &s;
    trace.parameter = instrument_parameter(instrument_descriptor(ENGINE_6W6), "bd_decay", 36);
    assert(trace.parameter >= 0);
    lab_init(&s, DrumTrace::output, &trace);
    s.drum_control = DrumTrace::output;
    auto& saved = s.project.kits[0];
    saved.base[trace.parameter] = 25;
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
    auto invalid = s.project;
    invalid.kits[0].events[0].parameter = 255;
    assert(!lab_project_valid(&invalid));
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
    LabProject groove{};
    assert(!poly_file_load("assets/projects", "groove-demo", &groove));
    assert(groove.tracks[LAB_DRUM].channel == 10 && groove.kits[0].count == 4);
    // Fill the first step with a four-note chord on each synth and every possible drum lane.
    for (auto& track : groove.tracks)
        for (auto& note : track.notes)
            if (note.start == 0) note = {};
    for (int track = 0; track < LAB_SYNTHS; ++track)
        for (uint8_t pitch : {48, 55, 60, 67})
            assert(lab_add(&groove, track, LabNote{0, 0, LAB_STEP * 3, pitch, 127}) >= 0);
    for (int lane = 0; lane < DRUM_LANES; ++lane)
        assert(lab_add(&groove, LAB_DRUM, LabNote{0, 0, 1, static_cast<uint8_t>(drum_note(lane)), 127}) >= 0);

    model::PolyphonicSession session(instrument::make_amy());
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

int main() {
    auto engine = std::make_unique<Probe>();
    auto* probe = engine.get();
    model::PolyphonicSession session(std::move(engine));
    assert(session.prepare());

    LabProject project{};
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
    verify_automation();
    for (auto id : {ENGINE_6W6, ENGINE_8W8, ENGINE_9W9})
        for (auto rate : {44100u, 48000u}) verify_adapter(id, rate);
    verify_example_decay();
    verify_groove();
    std::puts("Polyphonic producer adapter, note deletion, patch and routing tests passed");
}
