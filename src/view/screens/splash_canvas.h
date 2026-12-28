// SPDX-License-Identifier: MIT
#pragma once

#include "theme_palette.h"
#include <string>

class IGfx;

#ifndef APP_VERSION
#define APP_VERSION "0.3.10"
#endif

namespace screen {

struct SplashState {
    std::string status = "Starting...";
    float progress = 0.0f;
    std::string version = "v" APP_VERSION;
};

void draw_about(IGfx& gfx, const model::ThemeColors& colors);
void draw_splash(IGfx& gfx, const SplashState& state, const model::ThemeColors& colors);
void draw_splash(IGfx& gfx, const SplashState& state, bool dark);

} // namespace screen
