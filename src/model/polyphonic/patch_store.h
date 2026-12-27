// SPDX-License-Identifier: MIT
#pragma once
#include "dx7_patch.h"
#include "../../instrument/pcm.h"
#include "../../instrument/lv2_host.h"
#include <filesystem>
#include <map>
#include <optional>

namespace model {
struct PatchPreset {
    std::string engine, name, author, tags;
    int rom = -1;
    instrument::PcmState pcm;
    bool portable = false;
    std::map<std::string, float> base;
    instrument::Lv2State state;
    std::optional<Dx7Voice> dx7;
};

std::string patch_engine(EngineId, int rom, const std::string& uri);
std::string patch_parameter(const InstrumentParameter&);
std::filesystem::path patch_directory(const std::filesystem::path& root, const std::string& engine);
bool patch_name_valid(const std::string&);
std::optional<PatchPreset> read_patch(const std::filesystem::path&, bool metadata_only = false, bool bundle = false);
bool write_patch(const std::filesystem::path&, const PatchPreset&, bool replace);
bool export_pcm_patch(const std::filesystem::path& archive, const PatchPreset&, std::string& error);
bool import_bundle(const std::filesystem::path& archive, const std::filesystem::path& library,
                   std::string& installed, std::string& error);
bool write_patch_bytes(const std::filesystem::path&, const std::vector<uint8_t>&, bool replace);
PatchPreset dx7_preset(const Dx7Voice&);
}
