// SPDX-License-Identifier: MIT
#pragma once
#include "polyphonic_viewmodel.h"
#include "display.h"
#include "zero_keys.h"

namespace screen {
std::string_view polyphonic_context(viewmodel::PolyCard);
void draw_polyphonic(IGfx&, const viewmodel::PolyView&, const platform::ExternalStatus&,
                     const std::vector<zero_keys::HelpBinding>& help, unsigned help_page,
                     const std::string& shortcuts, bool dark);
}

namespace viewmodel { struct TrackView; }
namespace screen { void draw_tracks(IGfx&, const viewmodel::TrackView&, bool dark); }
