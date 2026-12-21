// SPDX-License-Identifier: MIT
#pragma once

#include "external_settings.h"
#include "theme_palette.h"
#include <map>
#include <string>

namespace app {

struct ApplicationConfig {
    model::ThemeSelection theme = model::ThemeSelection::Default;
    model::ExternalSettings external;
    std::map<std::string, std::string> hotkeys;
};

struct ResolvedTheme {
    model::ThemeSelection requested = model::ThemeSelection::Default;
    model::ThemeColors colors = model::default_theme_colors();
    bool fallback = false;
    std::string fallback_reason;
};

std::string user_config_path(const std::string& factory, std::string& error);
bool load_application_config(const std::string& path, ApplicationConfig& config, std::string& error);
bool save_application_config(const std::string& path, const ApplicationConfig& config, std::string& error);
ResolvedTheme resolve_theme_config(model::ThemeSelection requested,
                                   const std::string& factory_path,
                                   const std::string& user_path);

} // namespace app
