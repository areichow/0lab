/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "lvgl.h"
#include "theme_palette.h"

namespace view {

constexpr int kScreenWidth    = 320;
constexpr int kScreenHeight   = 170;
constexpr int kTitleBarHeight = 30;
constexpr int kNavBarHeight   = 30;

struct ThemePalette {
    lv_color_t background;
    lv_color_t surface;
    lv_color_t bar;
    lv_color_t button;
    lv_color_t border;
    lv_color_t text;
    lv_color_t text_disabled;
    lv_color_t primary;
    lv_color_t info;
    lv_color_t success;
    lv_color_t warning;
    lv_color_t error;
    lv_color_t help_scrim;
    lv_color_t help_shadow;
    lv_color_t toast_panel;
    lv_color_t toast_text;
    lv_color_t toast_success;
    lv_color_t toast_warning;
    lv_color_t toast_error;
    lv_color_t toast_neutral;
};

ThemePalette palette(const model::ThemeColors& colors);
ThemePalette palette(bool dark_mode);
void apply_lvgl_theme(lv_display_t* display,
                      const model::ThemeColors& colors,
                      const lv_font_t* font = LV_FONT_DEFAULT);

} // namespace view
