// SPDX-License-Identifier: MIT
#pragma once

#include "track_project.h"
#include <filesystem>

namespace model {

struct MidiImport {
    struct Note {
        uint64_t start, end; // Project ticks, relative to the start of the whole file.
        uint8_t pitch, velocity;
    };
    struct Source {
        std::string name;
        std::vector<Note> notes;
    };
    struct Tempo { uint64_t tick; unsigned micros_per_beat; };
    struct Meter { uint64_t tick; unsigned numerator, denominator; };

    uint16_t division = 0;
    uint64_t end = 0;
    size_t ignored_messages = 0, ignored_metadata = 0, rounded_times = 0;
    std::vector<Source> sources;
    std::vector<Tempo> tempos;
    std::vector<Meter> meters;
};

std::optional<MidiImport> read_midi_import(const std::filesystem::path&, std::string& error);

// Zero skips a source. This reserved ID groups sources on one newly appended MIDI track.
constexpr TrackId midi_import_new_track = UINT32_MAX;

// Work on a detached candidate. A return value of zero leaves it unsuitable for publishing.
// Full import uses the captured project order and appends MIDI destinations as needed.
int build_midi_import(const MidiImport&, const std::vector<TrackId>& destinations, bool full,
                      LabProject&, TrackProject&, std::string& error, bool* shared_gates = nullptr);

} // namespace model
