// SPDX-License-Identifier: MIT
#include "splash_canvas.h"
#include "display.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace screen {
namespace {

struct SplashPalette {
    IGfxColor bg, panel, card, border, text, muted;
    IGfxColor mint, peach, cyan, yellow, purple;
};

constexpr SplashPalette make_splash_palette(const model::ThemeColors& t) {
    return {
        IGfxColor(t.bg), IGfxColor(t.panel), IGfxColor(t.card), IGfxColor(t.border),
        IGfxColor(t.text), IGfxColor(t.muted), IGfxColor(t.mint), IGfxColor(t.peach),
        IGfxColor(t.cyan), IGfxColor(t.yellow), IGfxColor(t.purple)
    };
}

// Greybeard-22px.ttf, "0lab" at 22 px, monochrome and cropped to the ink.
// tools/generate-0lab-assets.py reads these same rows for the splash previews.
constexpr std::string_view kWordmark[] = {
    "............####.................##......",
    "..####........##.................##......",
    ".##..##.......##.................##......",
    "##....##......##.................##......",
    "##....##......##.......######....##.###..",
    "##...###......##.......##...##...###..##.",
    "##..#.##......##............##...##....##",
    "##.#..##......##............##...##....##",
    "###...##......##........######...##....##",
    "##....##......##.......##...##...##....##",
    "##....##......##......##....##...##....##",
    "##....##......##......##....##...##....##",
    ".##..##.......##......##...###...###..##.",
    "..####......######.....####.##...##.###..",
};

void draw_wordmark(IGfx& gfx, int x, int y, IGfxColor color) {
    constexpr int scale = 3;
    for (const auto row : kWordmark) {
        for (size_t col = 0; col < row.size(); ++col) {
            if (row[col] == '#')
                gfx.fillRect(x + int(col) * scale, y, scale, scale, color);
        }
        y += scale;
    }
}

constexpr float kStripeA = 0.84f;
constexpr float kStripeB = 0.44f;

constexpr float kBandGreenMax = 0.50f;
constexpr float kBandOrangeMax = 0.69f;
constexpr float kBandBlueMax = 0.87f;
constexpr float kBandYellowMax = 1.06f;


float flask_signed_distance(float u, float v) {
    const float rim_y = 0.065f;
    const float rim_r = 0.055f;
    const float rim_x = std::clamp(u, 0.32f, 0.68f);
    const float d_rim = std::hypot(u - rim_x, v - rim_y) - rim_r;

    float half_w = 0.145f;
    if (v >= 0.28f) {
        const float t = std::min(1.0f, (v - 0.28f) / 0.62f);
        half_w = 0.145f + t * 0.305f;
    }
    if (v > 0.88f) {
        const float tb = (v - 0.88f) / 0.12f;
        half_w = std::max(0.0f, half_w - 0.08f * tb * tb);
    }

    const float dx = std::abs(u - 0.5f) - half_w;
    const float dy = std::max(0.07f - v, v - 0.96f);
    const float d_body = (dx > 0.0f && dy > 0.0f) ? std::hypot(dx, dy) : std::max(dx, dy);
    return std::min(d_rim, d_body);
}

void draw_flask(IGfx& gfx, int x0, int y0, int w, int h, const SplashPalette& p) {
    constexpr float kBorder = 0.045f;

    for (int py = 0; py < h; ++py) {
        const float v = (float(py) + 0.5f) / float(h);
        for (int px = 0; px < w; ++px) {
            const float u = (float(px) + 0.5f) / float(w);
            const float sd = flask_signed_distance(u, v);
            if (sd > kBorder) continue;
            if (sd > 0.0f) {
                gfx.drawPixel(x0 + px, y0 + py, p.text);
                continue;
            }

            const float d = kStripeA * u + kStripeB * v;
            IGfxColor color = p.purple;
            if (d < kBandGreenMax) color = p.mint;
            else if (d < kBandOrangeMax) color = p.peach;
            else if (d < kBandBlueMax) color = p.cyan;
            else if (d < kBandYellowMax) color = p.yellow;
            gfx.drawPixel(x0 + px, y0 + py, color);
        }
    }


}

void draw_clipped_text(IGfx& gfx, int x, int y, int max_width, std::string_view value, IGfxColor color) {
    char text[64];
    gfx.setFont(GfxFont::kDinaCompact);
    const int advance = std::max(1, gfx.textWidth("M"));
    const size_t count = std::min({value.size(), size_t(std::max(0, max_width) / advance), sizeof(text) - 1});
    for (size_t i = 0; i < count; ++i) {
        const unsigned char c = static_cast<unsigned char>(value[i]);
        text[i] = (c >= 32 && c <= 126) ? static_cast<char>(c) : '?';
    }
    text[count] = '\0';
    gfx.setTextColor(color);
    gfx.drawText(x, y, text);
}

void draw_identity(IGfx& gfx, int x, int y, int width, std::string_view version, const SplashPalette& p) {
    draw_flask(gfx, x, y, 88, 102, p);
    draw_wordmark(gfx, x + 113, y + 8, p.text);
    draw_clipped_text(gfx, x + 106, y + 58, width - 106, "POCKET MUSIC LABORATORY", p.text);
    draw_clipped_text(gfx, x + 106, y + 76, width - 106, version, p.muted);
}

} // namespace

void draw_about(IGfx& gfx, const model::ThemeColors& colors) {
    const auto p = make_splash_palette(colors);
    constexpr char url[] = "https://github.com/areichow/0lab";
    const int width = gfx.width();
    gfx.fillRect(10, 21, width - 20, 130, p.bg);
    gfx.drawRect(10, 21, width - 20, 130, p.cyan);
    draw_identity(gfx, 34, 28, width - 50, "v" APP_VERSION, p);
    gfx.setFont(GfxFont::kDinaCompact);
    gfx.setTextColor(p.cyan);
    gfx.drawText((width - gfx.textWidth(url)) / 2, 134, url);
}

void draw_splash(IGfx& gfx, const SplashState& state, const model::ThemeColors& colors) {
    const SplashPalette p = make_splash_palette(colors);
    const int width = gfx.width();
    const int height = gfx.height();

    gfx.clear(p.bg);
    draw_identity(gfx, 20, 18, width - 28, state.version, p);

    // Bottom status bar with truthful progress.
    const int panel_y = height - 32;
    gfx.fillRect(0, panel_y, width, 32, p.panel);
    gfx.fillRect(0, panel_y, width, 1, p.border);
    draw_clipped_text(gfx, 12, panel_y + 5, width - 24,
                      state.status.empty() ? std::string_view("Starting...") : std::string_view(state.status),
                      p.text);

    const int bar_x = 12;
    const int bar_y = panel_y + 20;
    const int bar_w = std::max(0, width - 24);
    gfx.fillRect(bar_x, bar_y, bar_w, 5, p.card);
    gfx.drawRect(bar_x, bar_y, bar_w, 5, p.border);
    const float clamped = std::clamp(state.progress, 0.0f, 1.0f);
    const int fill_w = int(std::lround(float(std::max(0, bar_w - 2)) * clamped));
    if (fill_w > 0) {
        gfx.fillRect(bar_x + 1, bar_y + 1, fill_w, 3, p.mint);
    }
}

void draw_splash(IGfx& gfx, const SplashState& state, bool dark) {
    draw_splash(gfx, state, dark ? model::default_theme_colors() : model::legacy_light_theme_colors());
}

} // namespace screen
