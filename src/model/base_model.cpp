/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#include "base_model.h"

#include <utility>

namespace model {

const char* BaseModel::app_title() const {
    return "0lab";
}

bool BaseModel::dark_mode() const {
    return is_dark_theme_colors(theme_colors_);
}

ThemeSelection BaseModel::theme_selection() const {
    return theme_selection_;
}

const ThemeColors& BaseModel::theme_colors() const {
    return theme_colors_;
}

ThemeColors* BaseModel::mutable_theme_colors() {
    return &theme_colors_;
}

bool BaseModel::theme_fallback() const {
    return theme_fallback_;
}

const std::string& BaseModel::theme_fallback_reason() const {
    return theme_fallback_reason_;
}

void BaseModel::set_theme(ThemeSelection selection,
                          const ThemeColors& colors,
                          bool fallback,
                          std::string fallback_reason) {
    theme_selection_ = selection;
    theme_colors_ = colors;
    theme_fallback_ = fallback;
    theme_fallback_reason_ = std::move(fallback_reason);
}

} // namespace model
