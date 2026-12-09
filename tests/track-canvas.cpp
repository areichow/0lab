// SPDX-License-Identifier: MIT
#include "track_canvas.h"
#include "track_view.h"
#include "display.h"
#include "dina_bitmap.h"
#include <array>
#include <cassert>
#include <cstdlib>
#include <iostream>
#include <string_view>

class Framebuffer final : public IGfx {
public:
    std::array<uint32_t, 320 * 170> pixels{};
    uint32_t at(int x, int y) const { return pixels.at(y * 320 + x); }
    void begin() override {}
    void clear(IGfxColor color) override { pixels.fill(color.color24()); }
    void drawPixel(int x, int y, IGfxColor color) override {
        assert(x >= 0 && x < width() && y >= 0 && y < height());
        pixels.at(y * 320 + x) = color.color24();
    }
    void fillRect(int x, int y, int w, int h, IGfxColor color) override {
        for (int dy = 0; dy < h; ++dy) for (int dx = 0; dx < w; ++dx) drawPixel(x + dx, y + dy, color);
    }
    void drawRect(int x, int y, int w, int h, IGfxColor color) override {
        if (w <= 0 || h <= 0) return;
        fillRect(x, y, w, 1, color);
        fillRect(x, y + h - 1, w, 1, color);
        fillRect(x, y, 1, h, color);
        fillRect(x + w - 1, y, 1, h, color);
    }
    void drawText(int x, int y, const char* text) override {
        for (unsigned char letter : std::string_view(text)) {
            assert(letter >= 32 && letter <= 126);
            for (int dy = 0; dy < fontHeight(); ++dy) {
                const auto bits = face_->rows[(letter - 32) * fontHeight() + dy];
                for (int dx = 0; dx < face_->advance; ++dx)
                    if (bits & (0x80 >> dx)) drawPixel(x + dx, y + dy, ink_);
            }
            x += face_->advance;
        }
    }
    void drawLine(int32_t x, int32_t y, int32_t x1, int32_t y1) override {
        const int dx = std::abs(x1 - x), dy = -std::abs(y1 - y);
        const int sx = x < x1 ? 1 : -1, sy = y < y1 ? 1 : -1;
        int error = dx + dy;
        while (true) {
            drawPixel(x, y, ink_);
            if (x == x1 && y == y1) break;
            const int twice = 2 * error;
            if (twice >= dy) { error += dy; x += sx; }
            if (twice <= dx) { error += dx; y += sy; }
        }
    }
    void drawImage(int, int, const uint16_t*, int, int) override { assert(false); }
    void drawCircle(int, int, int, IGfxColor) override { assert(false); }
    void drawKnobFace(int, int, int, IGfxColor, IGfxColor) override { assert(false); }
    void setRotation(int) override {}
    void setTextColor(IGfxColor color) override { ink_ = color; }
    void setFont(GfxFont font) override {
        face_ = font == GfxFont::kDinaBold ? &view::dina::bold :
            font == GfxFont::kDinaRegular ? &view::dina::regular : &view::dina::compact;
    }
    void startWrite() override {}
    void endWrite() override {}
    void flush() override {}
    int textWidth(const char* text) const override { return std::string_view(text).size() * face_->advance; }
    int fontHeight() const override { return face_->ascent + face_->descent; }
    int width() const override { return 320; }
    int height() const override { return 170; }
private:
    const view::dina::Face* face_ = &view::dina::compact;
    IGfxColor ink_{};
};

static void chrome(bool dark) {
    viewmodel::TrackView view;
    view.track_label = "T-01 BASS";
    view.playing = true;
    view.playing_pattern = "A1";
    view.editing_pattern = "A2";
    view.queued_pattern = "A3";
    view.context = "15st ODD Q16";
    view.property = "G:1.0";
    view.pager = "B1/1";
    Framebuffer base;
    screen::draw_tracks(base, view, dark);
    const uint32_t border = dark ? 0x2e384b : 0xcbd5e1, panel = dark ? 0x171d27 : 0xf1f5f9;
    for (int x = 0; x < 320; ++x) for (int y : {17, 33, 154}) assert(base.at(x, y) == border);
    for (int x : {21, 78, 135, 192, 249}) {
        assert(base.at(x, 156) == border && base.at(x + 54, 167) == border);
        assert(base.at(x - 1, 156) == panel && base.at(x + 55, 167) == panel);
    }
    assert(base.at(1, 156) == border && base.at(318, 167) == border);
    assert(base.at(92, 3) == (dark ? 0xf4a27e : 0xc2410c));
    Framebuffer shifted, expanded;
    view.shift = true;
    screen::draw_tracks(shifted, view, dark);
    view.shift = false;
    view.go = true;
    view.go_buffer = "p4";
    screen::draw_tracks(expanded, view, dark);
    assert(shifted.at(21, 156) == (dark ? 0xc084fc : 0x9333ea));
    assert(expanded.at(56, 20) == (dark ? 0xfacc15 : 0xb45309));
    assert(base.pixels != shifted.pixels && shifted.pixels != expanded.pixels);
}

int main() {
    chrome(true);
    chrome(false);
    std::cout << "Both palettes, header, ribbon and 57-pixel softkey alignment passed\n";
}
