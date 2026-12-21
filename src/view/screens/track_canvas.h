// SPDX-License-Identifier: MIT
#pragma once

#include "theme_palette.h"

class IGfx;
namespace viewmodel { struct TrackView; }

namespace screen {
void draw_tracks(IGfx&, const viewmodel::TrackView&, const model::ThemeColors&);
void draw_tracks(IGfx&, const viewmodel::TrackView&, bool dark);
}
