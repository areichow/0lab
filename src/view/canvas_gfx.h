// SPDX-License-Identifier: MIT
#pragma once

#include "display.h"
#include "lvgl.h"

namespace view {

// IGfx coordinates are canvas pixels, including the upstream bitmap font metrics.
class CanvasGfx final : public IGfx {
public:
    CanvasGfx(lv_obj_t* parent, int width, int height);
    ~CanvasGfx() override;
    CanvasGfx(const CanvasGfx&) = delete;
    CanvasGfx& operator=(const CanvasGfx&) = delete;

    void begin() override {}
    void clear(IGfxColor color) override;
    void drawPixel(int x, int y, IGfxColor color) override;
    void drawText(int x, int y, const char* text) override;
    void drawImage(int x, int y, const uint16_t* pixels, int w, int h) override;
    void drawRect(int x, int y, int w, int h, IGfxColor color) override;
    void drawCircle(int x, int y, int r, IGfxColor color) override;
    void drawKnobFace(int cx, int cy, int radius, IGfxColor ring, IGfxColor background) override;
    void fillRect(int x, int y, int w, int h, IGfxColor color) override;
    void drawLine(int32_t x0, int32_t y0, int32_t x1, int32_t y1) override;
    void setRotation(int) override {} // The template display owns rotation.
    void setTextColor(IGfxColor color) override { text_color_ = color; }
    void setFont(GfxFont font) override { font_ = font; }
    void startWrite() override {}
    void endWrite() override;
    void flush() override {}
    int textWidth(const char* text) const override;
    int fontHeight() const override;
    int width() const override { return width_; }
    int height() const override { return height_; }

private:
    uint32_t* row(int y);
    int width_;
    int height_;
    lv_obj_t* canvas_;
    lv_draw_buf_t* buffer_;
    GfxFont font_ = GfxFont::kDinaCompact;
    IGfxColor text_color_ = IGfxColor::White();
};

} // namespace view
