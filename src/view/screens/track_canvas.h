// SPDX-License-Identifier: MIT
#pragma once

class IGfx;
namespace viewmodel { struct TrackView; }

namespace screen {
void draw_tracks(IGfx&, const viewmodel::TrackView&, bool dark);
}
