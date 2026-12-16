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

constexpr SplashPalette dark_palette{
    0x0f131a, 0x171d27, 0x1b2230, 0x2e384b, 0xeef2f7, 0x8894a8,
    0x35c99a, 0xf4a27e, 0x22d3ee, 0xfacc15, 0xc084fc, 0x0f131a
};

constexpr SplashPalette light_palette{
    0xffffff, 0xf1f5f9, 0xf8fafc, 0xcbd5e1, 0x1f2225, 0x64748b,
    0x18a058, 0xc2410c, 0x0284c7, 0xb45309, 0x9333ea, 0x0f131a
};

constexpr std::array<std::array<const char*, 7>, 4> kWordmarkGlyphs{{
    {{"01110", "10011", "10101", "10101", "11001", "10001", "01110"}}, // '0'
    {{"01100", "00100", "00100", "00100", "00100", "00100", "01110"}}, // 'l'
    {{"00000", "00000", "01110", "00001", "01111", "10001", "01111"}}, // 'a'
    {{"10000", "10000", "11110", "10001", "10001", "10001", "11110"}}, // 'b'
}};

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

void draw_flask(IGfx& gfx, int x0, int y0, int w, int h, const SplashPalette& p, bool dark) {
    constexpr float kBorder = 0.045f;
    const IGfxColor yellow_ink = dark ? p.waveInk : p.bg;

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

            const float d = 0.84f * u + 0.44f * v;
            IGfxColor color = p.purple;
            if (d < 0.52f) color = p.mint;
            else if (d < 0.71f) color = p.peach;
            else if (d < 0.89f) color = p.cyan;
            else if (d < 1.07f) color = p.yellow;

            if (sd < -0.015f) {
                const float s = 0.44f * u - 0.84f * v;
                if (d < 0.52f) {
                    const float phase = s * 7.5f - std::floor(s * 7.5f);
                    const float target = 0.465f + (phase - 0.5f) * 0.068f;
                    const bool on_edge = std::abs(phase) < 0.08f && std::abs(d - 0.465f) <= 0.035f;
                    if (std::abs(d - target) < 0.014f || on_edge) color = p.waveInk;
                } else if (d < 0.71f) {
                    const float target = 0.615f + std::sin(s * 24.0f) * 0.042f;
                    if (std::abs(d - target) < 0.014f) color = p.waveInk;
                } else if (d < 0.89f) {
                    const float frac = s * 6.5f - std::floor(s * 6.5f);
                    const float sq = frac < 0.5f ? 1.0f : -1.0f;
                    const float target = 0.800f + sq * 0.038f;
                    const bool on_edge = (std::abs(frac) < 0.08f || std::abs(frac - 0.5f) < 0.08f) &&
                                         std::abs(d - 0.800f) <= 0.042f;
                    if (std::abs(d - target) < 0.014f || on_edge) color = p.waveInk;
                }
            }
            gfx.drawPixel(x0 + px, y0 + py, color);
        }
    }

    // Crisp micro "0lab" dots inside the yellow stripe.
    const float cos_a = std::cos(-1.08f);
    const float sin_a = std::sin(-1.08f);
    const int cx0 = x0 + int(w * 0.63f);
    const int cy0 = y0 + int(h * 0.88f);
    for (size_t g = 0; g < kWordmarkGlyphs.size(); ++g) {
        for (int gy = 0; gy < 7; ++gy) {
            for (int gx = 0; gx < 5; ++gx) {
                if (kWordmarkGlyphs[g][gy][gx] != '1') continue;
                const float lx = float(g * 6 + gx) * 0.85f;
                const float ly = float(gy - 3) * 0.85f;
                const int px = cx0 + int(std::lround(lx * cos_a - ly * sin_a));
                const int py = cy0 + int(std::lround(lx * sin_a + ly * cos_a));
                const float u = (float(px - x0) + 0.5f) / float(w);
                const float v = (float(py - y0) + 0.5f) / float(h);
                const float d = 0.84f * u + 0.44f * v;
                if (flask_signed_distance(u, v) < -0.02f && d >= 0.90f && d < 1.06f) {
                    gfx.drawPixel(px, py, yellow_ink);
                }
            }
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

} // namespace

void draw_splash(IGfx& gfx, const SplashState& state, bool dark) {
    const auto& p = dark ? dark_palette : light_palette;
    const int width = gfx.width();
    const int height = gfx.height();

    gfx.clear(p.bg);
    draw_flask(gfx, 20, 18, 88, 102, p, dark);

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

} // namespace screen
