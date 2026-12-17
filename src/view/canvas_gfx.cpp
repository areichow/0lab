// SPDX-License-Identifier: MIT
#include "canvas_gfx.h"

#include "fonts/Adafruit5x7.h"
#include "font_roles.h"

#include <algorithm>
#include <cstdlib>
#include <new>

namespace view {
namespace {

const fonts::Face* role_face(GfxFont font) {
    switch (font) {
        case GfxFont::kDinaCompact: return &fonts::compact;
        case GfxFont::kDinaRegular: return &fonts::regular;
        case GfxFont::kDinaBold: return &fonts::bold;
        default: return nullptr;
    }
}

IGfxColor expand565(uint16_t color) {
    const uint32_t r = ((color >> 11) & 31) * 255 / 31;
    const uint32_t g = ((color >> 5) & 63) * 255 / 63;
    const uint32_t b = (color & 31) * 255 / 31;
    return IGfxColor((r << 16) | (g << 8) | b);
}

} // namespace

CanvasGfx::CanvasGfx(lv_obj_t* parent, int width, int height)
    : width_(width), height_(height), canvas_(lv_canvas_create(parent)),
      buffer_(lv_draw_buf_create(width, height, LV_COLOR_FORMAT_XRGB8888, LV_STRIDE_AUTO)) {
    if (!buffer_) {
        lv_obj_delete(canvas_);
        throw std::bad_alloc();
    }
    lv_canvas_set_draw_buf(canvas_, buffer_);
    lv_obj_center(canvas_);
}

CanvasGfx::~CanvasGfx() {
    lv_obj_delete(canvas_);
    lv_draw_buf_destroy(buffer_);
}

uint32_t* CanvasGfx::row(int y) {
    return reinterpret_cast<uint32_t*>(buffer_->data + y * buffer_->header.stride);
}

void CanvasGfx::clear(IGfxColor color) {
    fillRect(0, 0, width_, height_, color);
}

void CanvasGfx::drawPixel(int x, int y, IGfxColor color) {
    if (x >= 0 && x < width_ && y >= 0 && y < height_) {
        row(y)[x] = 0xff000000u | color.color24();
    }
}

void CanvasGfx::fillRect(int x, int y, int w, int h, IGfxColor color) {
    const int left = std::max(0, x);
    const int right = std::min(width_, x + w);
    if (left >= right) return;
    const int bottom = std::min(height_, y + h);
    for (int yy = std::max(0, y); yy < bottom; ++yy) {
        std::fill(row(yy) + left, row(yy) + right, 0xff000000u | color.color24());
    }
}

void CanvasGfx::drawRect(int x, int y, int w, int h, IGfxColor color) {
    if (w <= 0 || h <= 0) return;
    fillRect(x, y, w, 1, color);
    fillRect(x, y + h - 1, w, 1, color);
    fillRect(x, y, 1, h, color);
    fillRect(x + w - 1, y, 1, h, color);
}

void CanvasGfx::drawCircle(int cx, int cy, int radius, IGfxColor color) {
    int x = 0;
    int y = radius;
    int error = 1 - radius;
    while (x <= y) {
        drawPixel(cx + x, cy + y, color);
        drawPixel(cx + x, cy - y, color);
        drawPixel(cx - x, cy + y, color);
        drawPixel(cx - x, cy - y, color);
        drawPixel(cx + y, cy + x, color);
        drawPixel(cx + y, cy - x, color);
        drawPixel(cx - y, cy + x, color);
        drawPixel(cx - y, cy - x, color);
        if (error >= 0) {
            --y;
            error -= 2 * y;
        }
        ++x;
        error += 2 * x + 1;
    }
}

void CanvasGfx::drawKnobFace(int cx, int cy, int radius, IGfxColor ring, IGfxColor background) {
    if (radius <= 0) return;
    const int size = radius * 2 + 1;
    fillRect(cx - radius, cy - radius, size, size, expand565(background.color16()));
    drawCircle(cx, cy, radius, expand565(ring.color16()));
}

void CanvasGfx::drawLine(int32_t x, int32_t y, int32_t x1, int32_t y1) {
    const int dx = std::abs(x1 - x);
    const int dy = -std::abs(y1 - y);
    const int step_x = x < x1 ? 1 : -1;
    const int step_y = y < y1 ? 1 : -1;
    int error = dx + dy;
    while (true) {
        drawPixel(x, y, text_color_);
        if (x == x1 && y == y1) break;
        const int twice = 2 * error;
        if (twice >= dy) {
            error += dy;
            x += step_x;
        }
        if (twice <= dx) {
            error += dx;
            y += step_y;
        }
    }
}

void CanvasGfx::drawImage(int x, int y, const uint16_t* pixels, int w, int h) {
    if (!pixels) return;
    for (int yy = 0; yy < h; ++yy) {
        for (int xx = 0; xx < w; ++xx) {
            drawPixel(x + xx, y + yy, expand565(pixels[yy * w + xx]));
        }
    }
}

void CanvasGfx::drawText(int x, int y, const char* text) {
    if (const auto* face = role_face(font_)) {
        const int height = face->ascent + face->descent;
        const uint32_t ink = 0xff000000u | text_color_.color24();
        int cursor = x;
        for (; text && *text; ++text) {
            unsigned char c = *text;
            if (c == '\n') {
                cursor = x;
                y += height;
                continue;
            }
            if (c < 32 || c > 126) c = '?';
            const auto* bitmap = face->rows + (c - 32) * height;
            const int left = std::max(0, -cursor);
            const int right = std::min(face->advance, width_ - cursor);
            if (left < right) {
                const int bottom = std::min(height, height_ - y);
                for (int dy = std::max(0, -y); dy < bottom; ++dy) {
                    const uint8_t bits = bitmap[dy];
                    if (!bits) continue;
                    auto* pixels = row(y + dy);
                    for (int dx = left; dx < right; ++dx) {
                        if (bits & (0x80u >> dx)) pixels[cursor + dx] = ink;
                    }
                }
            }
            cursor += face->advance;
        }
        return;
    }
    using namespace adafruit_5x7;
    int cursor = x;
    for (; text && *text; ++text) {
        unsigned char c = *text;
        if (c == '\n') {
            cursor = x;
            y += kFont5x7GlyphHeight;
            continue;
        }
        if (c < 0x20 || c > 0x7f) c = '?';
        const auto& bitmap = kFont5x7[c - 0x20];
        for (int col = 0; col < 5; ++col) {
            for (int yy = 0; yy < 7; ++yy) {
                if (bitmap[col] & (1 << yy)) drawPixel(cursor + col, y + yy, text_color_);
            }
        }
        cursor += kFont5x7GlyphWidth;
    }
}

int CanvasGfx::textWidth(const char* text) const {
    const auto* face = role_face(font_);
    const int advance = face ? face->advance : adafruit_5x7::kFont5x7GlyphWidth;
    int widest = 0;
    int line = 0;
    for (; text && *text; ++text) {
        if (*text == '\n') {
            widest = std::max(widest, line);
            line = 0;
        } else {
            line += advance;
        }
    }
    return std::max(widest, line);
}

int CanvasGfx::fontHeight() const {
    if (const auto* face = role_face(font_)) return face->ascent + face->descent;
    return adafruit_5x7::kFont5x7GlyphHeight;
}

void CanvasGfx::endWrite() {
    lv_obj_invalidate(canvas_);
}

} // namespace view
