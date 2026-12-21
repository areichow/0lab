/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "theme_palette.h"
#include <string>

namespace model {

class BaseModel {
public:
    const char* app_title() const;
    bool dark_mode() const;
    ThemeSelection theme_selection() const;
    const ThemeColors& theme_colors() const;
    ThemeColors* mutable_theme_colors();
    bool theme_fallback() const;
    const std::string& theme_fallback_reason() const;
    void set_theme(ThemeSelection selection,
                   const ThemeColors& colors,
                   bool fallback,
                   std::string fallback_reason);

private:
    ThemeSelection theme_selection_ = ThemeSelection::Default;
    ThemeColors theme_colors_ = default_theme_colors();
    bool theme_fallback_ = false;
    std::string theme_fallback_reason_;
};

} // namespace model
