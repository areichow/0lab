// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

class IGfxColor {
public:
    constexpr IGfxColor() : color_(0x000000) {}
    constexpr IGfxColor(uint32_t rgb888) : color_(rgb888) {}

    constexpr uint16_t color16() const {
        return rgb888_to_565(color_);
    }

    constexpr uint32_t color24() const {
        return color_;
    }

    static constexpr IGfxColor Black() { return IGfxColor(0x000000); }
    static constexpr IGfxColor White() { return IGfxColor(0xFFFFFF); }

private:
    uint32_t color_;

    static constexpr uint16_t rgb888_to_565(uint32_t c) {
        const uint8_t r = static_cast<uint8_t>((c >> 16) & 0xFF);
        const uint8_t g = static_cast<uint8_t>((c >> 8) & 0xFF);
        const uint8_t b = static_cast<uint8_t>(c & 0xFF);
        return static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    }
};

enum class GfxFont {
    kDinaCompact = 0,
    kDinaRegular,
    kDinaBold,
};

class IGfx {
public:
    virtual void begin() = 0;
    virtual void clear(IGfxColor color) = 0;
    virtual void drawPixel(int x, int y, IGfxColor color) = 0;
    virtual void drawText(int x, int y, const char* text) = 0;
    virtual void drawImage(int x, int y, const uint16_t* pixels, int w, int h) = 0;
    virtual void drawRect(int x, int y, int w, int h, IGfxColor color) = 0;
    virtual void drawCircle(int x, int y, int r, IGfxColor color) = 0;
    virtual void drawKnobFace(int cx, int cy, int radius, IGfxColor ringColor, IGfxColor bgColor) = 0;
    virtual void fillRect(int x, int y, int w, int h, IGfxColor color) = 0;
    virtual void drawLine(int32_t x0, int32_t y0, int32_t x1, int32_t y1) = 0;
    virtual void setRotation(int rot) = 0;
    virtual void setTextColor(IGfxColor color) = 0;
    virtual void setFont(GfxFont font) = 0;
    virtual void startWrite() = 0;
    virtual void endWrite() = 0;
    virtual void flush() = 0;
    virtual int textWidth(const char* text) const = 0;
    virtual int fontHeight() const = 0;
    virtual int width() const = 0;
    virtual int height() const = 0;
    virtual ~IGfx() = default;
};
