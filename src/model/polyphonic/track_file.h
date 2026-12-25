// SPDX-License-Identifier: MIT
#pragma once
#include "track_project.h"
#include <filesystem>
namespace model {
inline constexpr const char* kProjectExtension = ".0tr";
inline constexpr const char* kLegacyProjectExtension = ".ztrack";

const char* track_file_load(const std::filesystem::path&, LabProject&, TrackProject&);
const char* track_file_save(const std::filesystem::path&, const LabProject&, const TrackProject&, bool replace, bool portable = false);
}
