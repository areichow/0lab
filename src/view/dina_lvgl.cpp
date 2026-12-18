// SPDX-License-Identifier: MIT
#include "dina_lvgl.h"

#include "font_roles.h"

namespace view {
namespace {

bool describe(const lv_font_t*, lv_font_glyph_dsc_t* glyph, uint32_t code, uint32_t) {
    if (code < 32 || code > 126) return false;
    const auto& face = fonts::regular;
    glyph->adv_w = face.advance;
    glyph->box_w = code == ' ' ? 0 : face.advance;
    glyph->box_h = code == ' ' ? 0 : face.ascent + face.descent;
    glyph->ofs_x = 0;
    glyph->ofs_y = -face.descent;
    glyph->stride = 1;
    glyph->format = LV_FONT_GLYPH_FORMAT_A1;
    glyph->gid.index = code - 32;
    return true;
}

const void* bitmap(lv_font_glyph_dsc_t* glyph, lv_draw_buf_t* output) {
    const auto& face = fonts::regular;
    const auto* rows = face.rows + glyph->gid.index * (face.ascent + face.descent);
    if (glyph->req_raw_bitmap) return rows;
    if (!output || !glyph->box_w) return nullptr;
    const auto stride = lv_draw_buf_width_to_stride(glyph->box_w, LV_COLOR_FORMAT_A8);
    for (int y = 0; y < glyph->box_h; ++y) {
        for (int x = 0; x < glyph->box_w; ++x) {
            output->data[y * stride + x] = rows[y] & (0x80u >> x) ? 255 : 0;
        }
    }
    return output;
}

} // namespace

const lv_font_t* dina_notice_font() {
    static const lv_font_t font = [] {
        lv_font_t value{};
        value.get_glyph_dsc = describe;
        value.get_glyph_bitmap = bitmap;
        value.line_height = fonts::regular.ascent + fonts::regular.descent;
        value.base_line = fonts::regular.descent;
        return value;
    }();
    return &font;
}

} // namespace view
