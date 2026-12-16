// SPDX-License-Identifier: MIT
#include "user_migration.h"

#include "polyphonic/project_file.h"
#include "polyphonic/track_file.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

namespace app {
namespace {

namespace fs = std::filesystem;

constexpr size_t kChunkSize = 65536;

bool is_valid_dir(const char* env) {
    return env && *env && fs::path(env).is_absolute();
}

bool files_equal(const fs::path& a, const fs::path& b, std::string& error) {
    std::error_code ec;
    const auto sa = fs::file_size(a, ec);
    if (ec) { error = "Cannot stat " + a.string(); return false; }
    const auto sb = fs::file_size(b, ec);
    if (ec) { error = "Cannot stat " + b.string(); return false; }
    if (sa != sb) return false;

    FILE* fa = std::fopen(a.c_str(), "rb");
    FILE* fb = std::fopen(b.c_str(), "rb");
    if (!fa || !fb) {
        if (fa) std::fclose(fa);
        if (fb) std::fclose(fb);
        error = "Cannot open file for verification";
        return false;
    }

    std::array<char, kChunkSize> ba{};
    std::array<char, kChunkSize> bb{};
    bool match = true;
    while (true) {
        const size_t ra = std::fread(ba.data(), 1, ba.size(), fa);
        const size_t rb = std::fread(bb.data(), 1, bb.size(), fb);
        if (ra != rb || std::memcmp(ba.data(), bb.data(), ra) != 0) {
            match = false;
            break;
        }
        if (ra == 0) {
            if (std::ferror(fa) || std::ferror(fb)) match = false;
            break;
        }
    }
    std::fclose(fa);
    std::fclose(fb);
    return match;
}

bool copy_file_verified(const fs::path& src, const fs::path& dst, std::string& error) {
    std::error_code ec;
    if (!dst.parent_path().empty()) {
        fs::create_directories(dst.parent_path(), ec);
        if (ec) {
            error = "Cannot create directory " + dst.parent_path().string();
            return false;
        }
    }

    if (fs::exists(dst, ec)) {
        error = "Destination already exists: " + dst.string();
        return false;
    }

    FILE* in = std::fopen(src.c_str(), "rb");
    if (!in) {
        error = "Cannot read " + src.string();
        return false;
    }

    auto temp_pattern = (dst.parent_path() / (".0lab-mig-XXXXXX")).string();
    const int fd = ::mkstemp(temp_pattern.data());
    if (fd < 0) {
        std::fclose(in);
        error = "Cannot create temp file in " + dst.parent_path().string();
        return false;
    }
    FILE* out = ::fdopen(fd, "wb");
    if (!out) {
        ::close(fd);
        ::unlink(temp_pattern.c_str());
        std::fclose(in);
        error = "Cannot open temp file " + temp_pattern;
        return false;
    }

    std::array<char, kChunkSize> buffer{};
    bool ok = true;
    while (true) {
        const size_t n = std::fread(buffer.data(), 1, buffer.size(), in);
        if (n > 0 && std::fwrite(buffer.data(), 1, n, out) != n) {
            ok = false;
            break;
        }
        if (n < buffer.size()) {
            if (std::ferror(in)) ok = false;
            break;
        }
    }

    if (ok && (std::fflush(out) != 0 || ::fsync(fd) != 0)) ok = false;
    if (std::fclose(out) != 0) ok = false;
    std::fclose(in);

    const fs::path temp_path(temp_pattern);
    std::string verify_err;
    if (!ok || !files_equal(src, temp_path, verify_err)) {
        fs::remove(temp_path, ec);
        error = verify_err.empty() ? ("Copy failed for " + src.string()) : verify_err;
        return false;
    }

    // Install without overwriting an existing destination.
    if (::link(temp_path.c_str(), dst.c_str()) == 0) {
        ::unlink(temp_path.c_str());
        return true;
    }
    const int link_err = errno;
    if (link_err == EEXIST) {
        fs::remove(temp_path, ec);
        error = "Destination appeared during migration: " + dst.string();
        return false;
    }
    if (link_err == EPERM || link_err == EOPNOTSUPP || link_err == ENOSYS) {
        if (!fs::exists(dst, ec) && !ec) {
            fs::rename(temp_path, dst, ec);
            if (!ec) return true;
        }
    }
    fs::remove(temp_path, ec);
    error = "Cannot install migrated file " + dst.string();
    return false;
}

std::string make_project_collision_name(const std::string& stem, int index) {
    const std::string suffix = "_MIG" + std::to_string(index);
    constexpr size_t kMaxLabStem = 20;
    const size_t max_prefix = kMaxLabStem > suffix.size() ? kMaxLabStem - suffix.size() : 0;
    std::string prefix = stem.substr(0, max_prefix);
    std::string candidate = prefix + suffix;
    if (!lab_file_name(candidate.c_str())) {
        // Fallback if original stem held unusual chars.
        std::string clean;
        for (char c : prefix) {
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                (c >= '0' && c <= '9') || c == '_' || c == '-') {
                clean.push_back(c);
            } else {
                clean.push_back('_');
            }
        }
        if (clean.empty()) clean = "PROJECT";
        candidate = clean.substr(0, max_prefix) + suffix;
    }
    return candidate;
}

fs::path resolve_non_colliding_target(const fs::path& src, const fs::path& desired, bool is_project,
                                      bool& already_present, bool& collided, std::string& error) {
    already_present = false;
    collided = false;
    std::error_code ec;
    if (!fs::exists(desired, ec)) {
        if (ec) { error = "Cannot inspect " + desired.string(); return {}; }
        return desired;
    }
    if (fs::is_regular_file(desired, ec)) {
        std::string cmp_err;
        if (files_equal(src, desired, cmp_err)) {
            already_present = true;
            return desired;
        }
        if (!cmp_err.empty()) { error = cmp_err; return {}; }
    }

    collided = true;
    const fs::path parent = desired.parent_path();
    const std::string stem = desired.stem().string();
    const std::string ext = desired.extension().string();
    for (int index = 1; index < 10000; ++index) {
        const std::string new_name = is_project
            ? (make_project_collision_name(stem, index) + ext)
            : (stem + (index == 1 ? "_migrated" : "_migrated_" + std::to_string(index)) + ext);
        const fs::path candidate = parent / new_name;
        if (!fs::exists(candidate, ec)) {
            if (ec) { error = "Cannot inspect " + candidate.string(); return {}; }
            return candidate;
        }
        if (fs::is_regular_file(candidate, ec)) {
            std::string cmp_err;
            if (files_equal(src, candidate, cmp_err)) {
                already_present = true;
                return candidate;
            }
        }
    }
    error = "Exhausted collision suffixes for " + desired.string();
    return {};
}

void remove_verified_file(const fs::path& path, MigrationReport& report) {
    std::error_code ec;
    if (fs::remove(path, ec) && !ec) {
        report.removed_legacy_paths.push_back(path);
    } else if (ec) {
        report.errors.push_back("Failed to remove migrated legacy file " + path.string());
    }
}

void remove_if_empty_dir(const fs::path& dir, MigrationReport& report) {
    std::error_code ec;
    if (fs::exists(dir, ec) && fs::is_directory(dir, ec) && fs::is_empty(dir, ec)) {
        if (fs::remove(dir, ec) && !ec) {
            report.removed_legacy_paths.push_back(dir);
        }
    }
}

void migrate_config(const MigrationPaths& paths, MigrationReport& report) {
    const fs::path home_conf = paths.home / ".0lab.conf";
    const fs::path xdg_conf = paths.xdg_config_home / "0lab" / "0lab.conf";
    const fs::path legacy_home_conf = paths.home / ".zeroacid.conf";
    const fs::path legacy_xdg_conf = paths.xdg_config_home / "zeroacid" / "zeroacid.conf";

    std::error_code ec;
    const bool has_legacy_home = fs::is_regular_file(legacy_home_conf, ec);
    const bool has_legacy_xdg = fs::is_regular_file(legacy_xdg_conf, ec);
    if (!has_legacy_home && !has_legacy_xdg) {
        remove_if_empty_dir(paths.xdg_config_home / "zeroacid", report);
        return;
    }

    const fs::path primary = has_legacy_home ? legacy_home_conf : legacy_xdg_conf;
    if (!fs::exists(home_conf, ec)) {
        std::string err;
        if (!copy_file_verified(primary, home_conf, err)) {
            report.errors.push_back(err);
            return;
        }
        report.migrated_config = true;
        remove_verified_file(primary, report);
    } else {
        std::string cmp_err;
        if (fs::is_regular_file(home_conf, ec) && files_equal(primary, home_conf, cmp_err)) {
            remove_verified_file(primary, report);
        } else {
            ++report.preserved_existing;
        }
    }

    // Handle secondary XDG config if both legacy configs existed.
    if (has_legacy_home && has_legacy_xdg) {
        std::string cmp_err;
        if (fs::is_regular_file(home_conf, ec) && files_equal(legacy_xdg_conf, home_conf, cmp_err)) {
            remove_verified_file(legacy_xdg_conf, report);
        } else if (!fs::exists(xdg_conf, ec)) {
            std::string err;
            if (copy_file_verified(legacy_xdg_conf, xdg_conf, err)) {
                remove_verified_file(legacy_xdg_conf, report);
            } else {
                report.errors.push_back(err);
            }
        } else if (fs::is_regular_file(xdg_conf, ec) && files_equal(legacy_xdg_conf, xdg_conf, cmp_err)) {
            remove_verified_file(legacy_xdg_conf, report);
        } else {
            ++report.preserved_existing;
        }
    }

    remove_if_empty_dir(paths.xdg_config_home / "zeroacid", report);
}

void migrate_data_tree(const MigrationPaths& paths,
                       const std::function<void(const std::string&)>& progress,
                       MigrationReport& report) {
    const fs::path legacy_data = paths.xdg_data_home / "zeroacid";
    const fs::path target_data = paths.xdg_data_home / "0lab";
    std::error_code ec;
    if (!fs::exists(legacy_data, ec) || !fs::is_directory(legacy_data, ec)) return;

    std::vector<fs::path> files;
    std::vector<fs::path> dirs;
    for (fs::recursive_directory_iterator it(legacy_data, fs::directory_options::skip_permission_denied, ec), end;
         it != end && !ec; it.increment(ec)) {
        const auto& entry = *it;
        if (entry.is_symlink(ec)) continue;
        if (entry.is_regular_file(ec)) {
            files.push_back(entry.path());
        } else if (entry.is_directory(ec)) {
            dirs.push_back(entry.path());
        }
    }
    if (ec) {
        report.errors.push_back("Failed to enumerate " + legacy_data.string());
        return;
    }

    std::sort(files.begin(), files.end());
    for (size_t i = 0; i < files.size(); ++i) {
        const fs::path& src = files[i];
        const fs::path rel = fs::relative(src, legacy_data, ec);
        if (ec || rel.empty()) {
            report.errors.push_back("Cannot compute relative path for " + src.string());
            continue;
        }
        const bool is_project = (rel.extension() == model::kLegacyProjectExtension);
        fs::path dst_rel = rel;
        if (is_project) {
            dst_rel.replace_extension(model::kProjectExtension);
        }
        const fs::path desired = target_data / dst_rel;

        if (progress) {
            progress("Migrating data (" + std::to_string(i + 1) + "/" + std::to_string(files.size()) + ")...");
        }

        bool already_present = false;
        bool collided = false;
        std::string err;
        const fs::path dst = resolve_non_colliding_target(src, desired, is_project, already_present, collided, err);
        if (!err.empty()) {
            report.errors.push_back(err);
            continue;
        }
        if (collided) ++report.collisions;
        if (already_present) {
            remove_verified_file(src, report);
            continue;
        }

        if (!copy_file_verified(src, dst, err)) {
            report.errors.push_back(err);
            continue;
        }
        ++report.migrated_files;
        if (is_project) ++report.renamed_projects;
        remove_verified_file(src, report);
    }

    std::sort(dirs.begin(), dirs.end(), [](const fs::path& a, const fs::path& b) {
        return a.native().size() > b.native().size();
    });
    for (const auto& dir : dirs) {
        remove_if_empty_dir(dir, report);
    }
    remove_if_empty_dir(legacy_data, report);
}

} // namespace

MigrationPaths resolve_migration_paths() {
    MigrationPaths paths;
    const char* home = std::getenv("HOME");
    if (!is_valid_dir(home)) return paths;
    paths.home = fs::path(home);

    const char* xdg_cfg = std::getenv("XDG_CONFIG_HOME");
    paths.xdg_config_home = is_valid_dir(xdg_cfg) ? fs::path(xdg_cfg) : (paths.home / ".config");

    const char* xdg_data = std::getenv("XDG_DATA_HOME");
    paths.xdg_data_home = is_valid_dir(xdg_data) ? fs::path(xdg_data) : (paths.home / ".local" / "share");
    return paths;
}

bool has_legacy_zeroacid_data(const MigrationPaths& paths) {
    if (paths.home.empty()) return false;
    std::error_code ec;
    if (fs::exists(paths.home / ".zeroacid.conf", ec)) return true;
    if (!paths.xdg_config_home.empty() && fs::exists(paths.xdg_config_home / "zeroacid", ec)) return true;
    if (!paths.xdg_data_home.empty() && fs::exists(paths.xdg_data_home / "zeroacid", ec)) return true;
    return false;
}

MigrationReport migrate_legacy_zeroacid_data(
    const MigrationPaths& paths,
    const std::function<void(const std::string&)>& progress) {
    MigrationReport report;
    if (paths.home.empty() || !paths.home.is_absolute()) return report;
    if (!has_legacy_zeroacid_data(paths)) return report;

    if (progress) progress("Migrating ZeroAcid settings...");
    migrate_config(paths, report);

    if (progress) progress("Migrating ZeroAcid projects & audio...");
    migrate_data_tree(paths, progress, report);
    return report;
}

} // namespace app
