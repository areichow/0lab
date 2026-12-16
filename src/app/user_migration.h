// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace app {

struct MigrationPaths {
    std::filesystem::path home;
    std::filesystem::path xdg_config_home;
    std::filesystem::path xdg_data_home;
};

struct MigrationReport {
    bool migrated_config = false;
    size_t migrated_files = 0;
    size_t renamed_projects = 0;
    size_t collisions = 0;
    size_t preserved_existing = 0;
    std::vector<std::filesystem::path> removed_legacy_paths;
    std::vector<std::string> errors;

    bool ok() const { return errors.empty(); }
    bool any_legacy_found() const {
        return migrated_config || migrated_files > 0 || collisions > 0 ||
               preserved_existing > 0 || !removed_legacy_paths.empty() || !errors.empty();
    }
};

MigrationPaths resolve_migration_paths();
bool has_legacy_zeroacid_data(const MigrationPaths& paths);
MigrationReport migrate_legacy_zeroacid_data(
    const MigrationPaths& paths,
    const std::function<void(const std::string&)>& progress = {});

} // namespace app
