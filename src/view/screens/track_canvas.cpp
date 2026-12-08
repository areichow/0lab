// SPDX-License-Identifier: MIT
#include "track_canvas.h"
#include "display.h"
#include "track_viewmodel.h"
#include "theme.h"
#include "ui_colors.h"

namespace screen {
namespace {
struct TrackColors {
    IGfxColor background = COLOR_BACKGROUND, panel = COLOR_PANEL, foreground = COLOR_TEXT, secondary = COLOR_LABEL;
};

static TrackColors track_colors(bool dark) {
    if (dark) return {};
    const auto theme = view::palette(false);
    const auto color = [](lv_color_t value) { return IGfxColor(lv_color_to_u32(value) & 0xffffff); };
    return {color(theme.background), color(theme.border), color(theme.text), color(lv_color_mix(theme.text, theme.background, 175))};
}

} // namespace

void draw_tracks(IGfx& gfx, const viewmodel::TrackView& v, bool dark) {
    const auto colors = track_colors(dark);
    gfx.clear(colors.background);
    gfx.fillRect(0, 0, gfx.width(), 21, colors.panel);
    auto text = [&](int y, std::string line, IGfxColor color) {
        gfx.setTextColor(color);
        while (!line.empty() && gfx.textWidth(line.c_str()) > gfx.width() - 14) line.pop_back();
        gfx.drawText(7, y, line.c_str());
    };
    gfx.setFont(GfxFont::kDinaCompact);
    text(5, v.title, colors.foreground);
    for (size_t row = 0; row < v.rows.size(); ++row) {
        text(26 + row * 16, v.rows[row], row == 0 || row == 2 ? colors.foreground : colors.secondary);
    }
    if (v.grid) {
        const int w = (gfx.width() - 14) / 16;
        for (int i = 0; i < 16; ++i) {
            const int x = 7 + w * i;
            gfx.fillRect(x, 76, w - 2, 11, v.hits[i] ? colors.secondary : colors.panel);
            if (v.cursor == i) gfx.drawRect(x, 75, w - 2, 13, colors.foreground);
            if (v.sounding == i) gfx.fillRect(x, 88, w - 2, 2, colors.foreground);
        }
    }
    text(gfx.height() - 17, v.confirmation ? "Esc CANCEL                   Enter DO IT" : v.status, colors.foreground);
}

} // namespace screen
