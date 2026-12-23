/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "bindings.h"

#include "theme.h"

#include <cstdint>

namespace reactive {
namespace {

void set_common_box_style(lv_obj_t* obj) {
    lv_obj_set_style_radius(obj, 0, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
}

void theme_observer(lv_observer_t* observer, lv_subject_t* subject) {
    auto* obj = lv_observer_get_target_obj(observer);
    if (!obj) {
        return;
    }

    const auto role = static_cast<ThemeRole>(reinterpret_cast<uintptr_t>(lv_observer_get_user_data(observer)));
    view::ThemePalette colors;
    if (subject && subject->type == LV_SUBJECT_TYPE_POINTER) {
        const auto* resolved = static_cast<const model::ThemeColors*>(lv_subject_get_pointer(subject));
        colors = view::palette(resolved ? *resolved : model::default_theme_colors());
    } else {
        colors = view::palette(subject ? (lv_subject_get_int(subject) != 0) : true);
    }

    switch (role) {
        case ThemeRole::Screen:
            set_common_box_style(obj);
            lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(obj, colors.background, 0);
            lv_obj_set_style_text_color(obj, colors.text, 0);
            break;
        case ThemeRole::Surface:
            set_common_box_style(obj);
            lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(obj, colors.surface, 0);
            lv_obj_set_style_text_color(obj, colors.text, 0);
            break;
        case ThemeRole::Bar:
            set_common_box_style(obj);
            lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(obj, colors.bar, 0);
            lv_obj_set_style_border_width(obj, 1, 0);
            lv_obj_set_style_border_color(obj, colors.border, 0);
            lv_obj_set_style_text_color(obj, colors.text, 0);
            break;
        case ThemeRole::Button:
            lv_obj_set_style_radius(obj, 4, 0);
            lv_obj_set_style_border_width(obj, 1, 0);
            lv_obj_set_style_border_color(obj, colors.border, 0);
            lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(obj, colors.button, 0);
            lv_obj_set_style_text_color(obj, colors.text, 0);
            lv_obj_set_style_pad_hor(obj, 8, 0);
            lv_obj_set_style_pad_ver(obj, 3, 0);
            break;
        case ThemeRole::Text:
            lv_obj_set_style_text_color(obj, colors.text, 0);
            break;
    }
}

} // namespace

void bind_theme(lv_obj_t* obj, lv_subject_t* dark_mode_subject, ThemeRole role) {
    if (!obj || !dark_mode_subject) {
        return;
    }

    lv_subject_add_observer_obj(dark_mode_subject,
                                theme_observer,
                                obj,
                                reinterpret_cast<void*>(static_cast<uintptr_t>(role)));
}

void bind_theme(lv_obj_t* obj, Subject& dark_mode_subject, ThemeRole role) {
    bind_theme(obj, dark_mode_subject.native(), role);
}

} // namespace reactive
