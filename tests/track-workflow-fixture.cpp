// SPDX-License-Identifier: MIT
#include "polyphonic/track_file.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string_view>

int main(int argc, char** argv) {
    if (argc != 5) return 2;
    const std::string_view size = argv[2];
    LabProject settings{};
    auto project = model::track_project_example(settings, size == "dense", size == "sparse");
    if (std::string_view(argv[3]) == "physical") {
        const uint8_t pitches[] = {63, 73, 68, 75, 72, 70, 82, 84};
        for (size_t lane = 0; lane < std::size(pitches); ++lane)
            project.parts[LAB_DRUM].drum_input[lane] = pitches[lane] + 1;
    }
    if (std::string_view(argv[4]) == "midi") {
        const int slot = lab_track_add(&settings, ENGINE_MIDI, "Out", -1);
        if (slot < 0) return 1;
        auto& track = settings.tracks[slot];
        track.send_channel = 1;
        constexpr char port[] = "WORKFLOW:0";
        std::copy_n(port, sizeof port, track.output);
        std::copy_n(port, sizeof port, settings.sync_output);
        settings.sync_mode = 2;
        project.add(slot, track);
        auto& part = project.parts[slot];
        part.patterns.front().toggle(0, 48, 95, LAB_STEP);
        project.section_assignment(0, {part.owner, model::SectionMode::Pattern, part.launch});
        project.section_assignment(1, {part.owner, model::SectionMode::Continue});
    }
    if (const char* error = model::track_file_save(argv[1], settings, project, false)) {
        std::fprintf(stderr, "%s\n", error);
        return 1;
    }
}
