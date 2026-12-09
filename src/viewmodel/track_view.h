// SPDX-License-Identifier: MIT
#pragma once
#include "../app/input_router.h"
#include "polyphonic/track_project.h"

namespace viewmodel {

struct DrumLaneView {
    std::string name;
    int pitch = 0;
    bool muted = false;
};

struct QuickControlView {
    std::string name;
    float value = 0;
};

struct SequencerView {
    std::vector<model::TrackNote> notes;
    std::array<DrumLaneView, 8> drums;
    std::array<QuickControlView, 4> controls;
    model::PatternRange scope;
    uint32_t first_tick = 0;
    int step = 0, steps = 16, pitch = 60, play_step = -1;
    int lane_first = 0, lane_count = 0, lane = 0;
    bool quantized = false;
    std::string inspector, timing;
};

struct TrackView {
    SequencerView seq;
    model::Screen screen = model::Screen::Seq;
    model::SeqViewMode mode = model::SeqViewMode::Poly;
    model::TrackType type = model::TrackType::Synth;
    std::string title, track_label, status, playing_pattern, editing_pattern, queued_pattern;
    std::string context, property, pager, go_buffer;
    std::array<std::string, 7> rows;
    int bpm = 120;
    bool confirmation = false, body_ready = false;
    bool playing = false, song = false, dirty = false, follow = false;
    bool overdub = false, taking = false, second_pane = false;
    bool shift = false, go = false, global_places = false, ribbon_focus = false;
    app::AltMode alt = app::AltMode::Off;
    app::Scope scope = app::Scope::None;
};
}
