// SPDX-License-Identifier: MIT
#pragma once

#include "theme_palette.h"
#include <string>

class IGfx;

namespace screen {

struct SplashState {
    std::string status = "Starting...";
    float progress = 0.0f;
    std::string version = "v0.3.0";
};

void draw_splash(IGfx& gfx, const SplashState& state, const model::ThemeColors& colors);
void draw_splash(IGfx& gfx, const SplashState& state, bool dark);

} // namespace screen
