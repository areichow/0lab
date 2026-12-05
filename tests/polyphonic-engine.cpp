// SPDX-License-Identifier: MIT
#include "polyphonic/session.h"
#include "polyphonic/project_file.h"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <tuple>
#include <vector>

using Event = std::tuple<unsigned,int,int,int>;
class Probe : public instrument::Instrument {
public:
    const instrument::Descriptor& descriptor() const override {
        static const instrument::Descriptor d{"test", "Probe", nullptr, 0, nullptr, 0};
        return d;
    }
    bool prepare(unsigned rate) override { return rate == 44100; }
    bool patch(int track, int id) override { events.emplace_back(block, track, -1, id); return true; }
    void note_on(int track, int pitch, int velocity) override { events.emplace_back(block, track, pitch, velocity); }
    void note_off(int track, int pitch) override { events.emplace_back(block, track, pitch, 0); }
    void release(int track) override { events.emplace_back(block, track, -2, 0); }
    bool set(int, instrument::ParameterId, int) override { return true; }
    int get(int, instrument::ParameterId) const override { return 100; }
    void render(int16_t (&mono)[PHRASE_BLOCK]) override { std::fill_n(mono, PHRASE_BLOCK, ++block); }
    unsigned block = 0;
    std::vector<Event> events;
};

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
    std::puts("Polyphonic producer adapter, note deletion, patch and routing tests passed");
}
