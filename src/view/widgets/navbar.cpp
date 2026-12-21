/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "navbar.h"

#include "asset_manager.h"
#include "bindings.h"
#include "linux_input.h"
#include "theme.h"
#include "ui_const.h"

namespace view::widgets {

NavBar::NavBar(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseWidgets(parent), view_model_(view_model), assets_(assets) {}

NavBar::~NavBar() {
    if (theme_button_) platform::unregister_nav_button(2, theme_button_);
}

void NavBar::build() {
    if (core_obj_) return;

    core_obj_ = lv_obj_create(parent_);
    lv_obj_remove_style_all(core_obj_);
    lv_obj_set_size(core_obj_, LV_PCT(100), kNavBarHeight);
    lv_obj_align(core_obj_, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_clear_flag(core_obj_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(core_obj_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(core_obj_, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    reactive::bind_theme(core_obj_, view_model_.theme_subject(), reactive::ThemeRole::Bar);

    auto* font = assets_.load_standard_font(12);
    const auto add_action = [&](const char* text, lv_event_cb_t click) {
        auto* label = lv_label_create(core_obj_);
        lv_label_set_text(label, text);
        lv_obj_set_style_text_font(label, font ? font : &lv_font_montserrat_12, 0);
        lv_obj_set_style_pad_ver(label, 5, 0);
        lv_obj_add_flag(label, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(label, click, LV_EVENT_CLICKED, &view_model_);
        reactive::bind_theme(label, view_model_.theme_subject(), reactive::ThemeRole::Text);
        return label;
    };

    add_action("Space  Play / Stop", [](lv_event_t* event) {
        static_cast<viewmodel::BaseViewModel*>(lv_event_get_user_data(event))->toggle_playback();
    });
    theme_button_ = add_action("6  Theme", [](lv_event_t* event) {
        static_cast<viewmodel::BaseViewModel*>(lv_event_get_user_data(event))->toggle_theme_selection();
    });
    platform::register_nav_button(2, theme_button_);
    add_action("Hold Esc / 4  Exit", [](lv_event_t* event) {
        static_cast<viewmodel::BaseViewModel*>(lv_event_get_user_data(event))->request_quit();
    });
}

} // namespace view::widgets
