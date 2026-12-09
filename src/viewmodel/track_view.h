// SPDX-License-Identifier: MIT
#pragma once
#include "../app/input_router.h"
#include "polyphonic/track_project.h"

namespace viewmodel {

struct TrackView {
    model::Screen screen = model::Screen::Seq;
    model::SeqViewMode mode = model::SeqViewMode::Poly;
    model::TrackType type = model::TrackType::Synth;
    std::string title, track_label, status, playing_pattern, editing_pattern, queued_pattern;
    std::string context, property, pager, go_buffer;
    std::array<std::string, 7> rows;
    std::array<bool, 16> hits{};
    int cursor = -1, sounding = -1, bpm = 120;
    bool grid = false, confirmation = false;
    bool playing = false, song = false, dirty = false, follow = false;
    bool overdub = false, taking = false, second_pane = false;
    bool shift = false, go = false, global_places = false, ribbon_focus = false;
    app::AltMode alt = app::AltMode::Off;
    app::Scope scope = app::Scope::None;
};
}
