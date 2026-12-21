// SPDX-License-Identifier: MIT
#include "splash_canvas.h"
#include "display.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace screen {
namespace {

struct SplashPalette {
    IGfxColor bg, panel, card, border, text, muted;
    IGfxColor mint, peach, cyan, yellow, purple, waveInk;
};

constexpr SplashPalette make_splash_palette(const model::ThemeColors& t) {
    return {
        IGfxColor(t.bg), IGfxColor(t.panel), IGfxColor(t.card), IGfxColor(t.border),
        IGfxColor(t.text), IGfxColor(t.muted), IGfxColor(t.mint), IGfxColor(t.peach),
        IGfxColor(t.cyan), IGfxColor(t.yellow), IGfxColor(t.purple), IGfxColor(t.splash_wave_ink)
    };
}

constexpr std::array<std::array<const char*, 7>, 4> kWordmarkGlyphs{{
    {{"01110", "10011", "10101", "10101", "11001", "10001", "01110"}}, // '0'
    {{"01100", "00100", "00100", "00100", "00100", "00100", "01110"}}, // 'l'
    {{"00000", "00000", "01110", "00001", "01111", "10001", "01111"}}, // 'a'
    {{"10000", "10000", "11110", "10001", "10001", "10001", "11110"}}, // 'b'
}};

constexpr float kStripeA = 0.84f;
constexpr float kStripeB = 0.44f;
constexpr float kStripeNorm2 = kStripeA * kStripeA + kStripeB * kStripeB;

constexpr float kBandGreenMax = 0.50f;
constexpr float kBandOrangeMax = 0.69f;
constexpr float kBandBlueMax = 0.87f;
constexpr float kBandYellowMax = 1.06f;

constexpr float kTwoPi = 6.28318530717958647692f;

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

std::pair<int, int> sd_to_pixel(float s, float d, int w, int h) {
    const float u = (kStripeA * d + kStripeB * s) / kStripeNorm2;
    const float v = (kStripeB * d - kStripeA * s) / kStripeNorm2;
    return {int(std::lround(u * float(w) - 0.5f)), int(std::lround(v * float(h) - 0.5f))};
}

void draw_clipped_line(IGfx& gfx, int x0, int y0, int w, int h,
                       int ax, int ay, int bx, int by,
                       float d_min, float d_max, IGfxColor color) {
    const int dx = std::abs(bx - ax);
    const int dy = -std::abs(by - ay);
    const int sx = ax < bx ? 1 : -1;
    const int sy = ay < by ? 1 : -1;
    int err = dx + dy;
    int x = ax;
    int y = ay;
    while (true) {
        if (x >= 0 && x < w && y >= 0 && y < h) {
            const float u = (float(x) + 0.5f) / float(w);
            const float v = (float(y) + 0.5f) / float(h);
            const float sd = flask_signed_distance(u, v);
            const float d = kStripeA * u + kStripeB * v;
            if (sd < -0.014f && d >= d_min + 0.012f && d <= d_max - 0.012f) {
                gfx.drawPixel(x0 + x, y0 + y, color);
            }
        }
        if (x == bx && y == by) break;
        const int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y += sy;
        }
    }
}

void draw_simple_zero(IGfx& gfx, int x0, int y0, int w, int h, IGfxColor color) {
    const int zw = std::max(5, int(std::lround(float(w) * 0.058f)));
    const int zh = std::max(7, int(std::lround(float(h) * 0.072f)));
    const int lx0 = int(std::lround(float(w) * 0.408f)) - zw / 2;
    const int lx1 = lx0 + zw - 1;
    const int ly1 = int(std::lround(float(h) * 0.120f)) - 1;
    const int ly0 = ly1 - zh + 1;
    const int r = zw <= 7 ? 1 : 2;

    auto put = [&](int x, int y) {
        if (x >= 0 && x < w && y >= 0 && y < h) {
            const float u = (float(x) + 0.5f) / float(w);
            const float v = (float(y) + 0.5f) / float(h);
            const float d = kStripeA * u + kStripeB * v;
            if (flask_signed_distance(u, v) < -0.012f && d < kBandGreenMax - 0.010f) {
                gfx.drawPixel(x0 + x, y0 + y, color);
            }
        }
    };

    for (int x = lx0 + r; x <= lx1 - r; ++x) {
        put(x, ly0);
        put(x, ly1);
    }
    for (int y = ly0 + r; y <= ly1 - r; ++y) {
        put(lx0, y);
        put(lx1, y);
    }
    if (r == 2) {
        put(lx0 + 1, ly0 + 1);
        put(lx1 - 1, ly0 + 1);
        put(lx0 + 1, ly1 - 1);
        put(lx1 - 1, ly1 - 1);
    }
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

    // Green stripe: simple black '0' aligned to lower edge of rim/mouth, no waveform.
    draw_simple_zero(gfx, x0, y0, w, h, p.waveInk);

    // Orange stripe: 1px saw wave.
    constexpr float kSawCenter = 0.585f;
    constexpr float kSawAmp = 0.036f;
    constexpr float kSawPeriod = 0.140f;
    for (float s = -0.87f; s < 0.28f; s += kSawPeriod) {
        const auto [ax, ay] = sd_to_pixel(s, kSawCenter - kSawAmp, w, h);
        const auto [bx, by] = sd_to_pixel(s + kSawPeriod, kSawCenter + kSawAmp, w, h);
        const auto [cx, cy] = sd_to_pixel(s + kSawPeriod, kSawCenter - kSawAmp, w, h);
        draw_clipped_line(gfx, x0, y0, w, h, ax, ay, bx, by, kBandGreenMax, kBandOrangeMax, p.waveInk);
        draw_clipped_line(gfx, x0, y0, w, h, bx, by, cx, cy, kBandGreenMax, kBandOrangeMax, p.waveInk);
    }

    // Blue stripe: 1px sine wave.
    constexpr float kSinCenter = 0.780f;
    constexpr float kSinAmp = 0.042f;
    constexpr float kSinPeriod = 0.190f;
    constexpr float kSinStep = 0.005f;
    float s_sin = -0.85f;
    auto [prev_x, prev_y] = sd_to_pixel(s_sin, kSinCenter + kSinAmp * std::sin(kTwoPi * s_sin / kSinPeriod), w, h);
    while (s_sin < 0.25f) {
        const float s_next = s_sin + kSinStep;
        const auto [nx, ny] = sd_to_pixel(s_next, kSinCenter + kSinAmp * std::sin(kTwoPi * s_next / kSinPeriod), w, h);
        draw_clipped_line(gfx, x0, y0, w, h, prev_x, prev_y, nx, ny, kBandOrangeMax, kBandBlueMax, p.waveInk);
        prev_x = nx;
        prev_y = ny;
        s_sin = s_next;
    }

    // Yellow stripe: 1px pulse/square wave.
    constexpr float kSqCenter = 0.965f;
    constexpr float kSqAmp = 0.040f;
    constexpr float kSqPeriod = 0.135f;
    for (float s = -0.81f; s < 0.10f; s += kSqPeriod) {
        const float s_mid = s + 0.5f * kSqPeriod;
        const float s_end = s + kSqPeriod;
        const auto [p0x, p0y] = sd_to_pixel(s, kSqCenter - kSqAmp, w, h);
        const auto [p1x, p1y] = sd_to_pixel(s_mid, kSqCenter - kSqAmp, w, h);
        const auto [p2x, p2y] = sd_to_pixel(s_mid, kSqCenter + kSqAmp, w, h);
        const auto [p3x, p3y] = sd_to_pixel(s_end, kSqCenter + kSqAmp, w, h);
        const auto [p4x, p4y] = sd_to_pixel(s_end, kSqCenter - kSqAmp, w, h);
        draw_clipped_line(gfx, x0, y0, w, h, p0x, p0y, p1x, p1y, kBandBlueMax, kBandYellowMax, p.waveInk);
        draw_clipped_line(gfx, x0, y0, w, h, p1x, p1y, p2x, p2y, kBandBlueMax, kBandYellowMax, p.waveInk);
        draw_clipped_line(gfx, x0, y0, w, h, p2x, p2y, p3x, p3y, kBandBlueMax, kBandYellowMax, p.waveInk);
        draw_clipped_line(gfx, x0, y0, w, h, p3x, p3y, p4x, p4y, kBandBlueMax, kBandYellowMax, p.waveInk);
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

} // namespace

void draw_splash(IGfx& gfx, const SplashState& state, const model::ThemeColors& colors) {
    const SplashPalette p = make_splash_palette(colors);
    const int width = gfx.width();
    const int height = gfx.height();

    gfx.clear(p.bg);
    draw_flask(gfx, 20, 18, 88, 102, p);

    // Pixel-art "0lab" wordmark on the right.
    constexpr int kCell = 6;
    int cx = 126;
    const int wy = 26;
    for (const auto& glyph : kWordmarkGlyphs) {
        for (int gy = 0; gy < 7; ++gy) {
            for (int gx = 0; gx < 5; ++gx) {
                if (glyph[gy][gx] == '1') {
                    gfx.fillRect(cx + gx * kCell, wy + gy * kCell, kCell, kCell, p.text);
                }
            }
        }
        cx += 6 * kCell;
    }

    draw_clipped_text(gfx, 126, 76, width - 134, "POCKET MUSIC LABORATORY", p.text);
    draw_clipped_text(gfx, 126, 94, width - 134, state.version, p.muted);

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
