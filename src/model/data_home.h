// SPDX-License-Identifier: MIT
#pragma once

#include <cstdlib>
#include <filesystem>

namespace model {

inline std::filesystem::path data_home_for(const char* app_dir) {
    if (const char* data = std::getenv("XDG_DATA_HOME"); data && std::filesystem::path(data).is_absolute()) {
        return std::filesystem::path(data) / app_dir;
    }
#if defined(_WIN32)
    if (const char* data = std::getenv("LOCALAPPDATA"); data && *data) {
        return std::filesystem::path(data) / app_dir;
    }
#endif
    if (const char* home = std::getenv("HOME"); home && std::filesystem::path(home).is_absolute()) {
        return std::filesystem::path(home) / ".local" / "share" / app_dir;
    }
    return {};
}

inline std::filesystem::path data_home() {
    return data_home_for("0lab");
}

inline std::filesystem::path legacy_data_home() {
    return data_home_for("zeroacid");
}

} // namespace model
