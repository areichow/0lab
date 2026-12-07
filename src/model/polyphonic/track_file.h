// SPDX-License-Identifier: MIT
#pragma once
#include "track_project.h"
#include <filesystem>
namespace model {
const char* track_file_load(const std::filesystem::path&, LabProject&, TrackProject&);
const char* track_file_save(const std::filesystem::path&, const LabProject&, const TrackProject&, bool replace);
}
