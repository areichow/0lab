/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "theme.h"

namespace view {

ThemePalette palette(const model::ThemeColors& colors) {
    return {
        lv_color_hex(colors.lvgl_bg),
        lv_color_hex(colors.lvgl_surface),
        lv_color_hex(colors.lvgl_bar),
        lv_color_hex(colors.lvgl_button),
        lv_color_hex(colors.lvgl_border),
        lv_color_hex(colors.lvgl_text),
        lv_color_hex(colors.lvgl_text_disabled),
        lv_color_hex(colors.lvgl_primary),
        lv_color_hex(colors.lvgl_info),
        lv_color_hex(colors.lvgl_success),
        lv_color_hex(colors.lvgl_warning),
        lv_color_hex(colors.lvgl_error),
        lv_color_hex(colors.help_scrim),
        lv_color_hex(colors.help_shadow),
        lv_color_hex(colors.toast_panel),
        lv_color_hex(colors.toast_text),
        lv_color_hex(colors.toast_success),
        lv_color_hex(colors.toast_warning),
        lv_color_hex(colors.toast_error),
        lv_color_hex(colors.toast_neutral),
    };
}

ThemePalette palette(bool dark_mode) {
    return palette(dark_mode ? model::default_theme_colors() : model::legacy_light_theme_colors());
}

void apply_lvgl_theme(lv_display_t* display,
                      const model::ThemeColors& theme_colors,
                      const lv_font_t* font) {
    if (!display) {
        return;
    }

    const auto colors = palette(theme_colors);
    lv_theme_t* theme = lv_theme_default_init(display,
                                              colors.primary,
                                              colors.info,
                                              model::is_dark_theme_colors(theme_colors),
                                              font);
    lv_display_set_theme(display, theme);
}

} // namespace view
