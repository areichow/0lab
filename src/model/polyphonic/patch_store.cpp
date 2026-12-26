// SPDX-License-Identifier: MIT
#include "patch_store.h"
#include "../pcm_samples.h"
#include "track_project.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <unistd.h>

namespace model {
namespace {
namespace fs = std::filesystem;
constexpr char header[] = "0LAB PATCH 1";

bool single_line(const std::string& value, size_t max) {
    return value.size() <= max && std::none_of(value.begin(), value.end(),
        [](unsigned char c) { return c < 32 || c == 127; });
}

bool metadata_valid(const PatchPreset& p) {
    return !p.engine.empty() && single_line(p.engine, 512) && patch_name_valid(p.name) &&
        single_line(p.author, 80) && single_line(p.tags, 160) && p.rom >= -1 && p.rom < AMY_PATCH_COUNT;
}

template<class... Fields>
bool row(std::istream& stream, const char* label, Fields&&... fields) {
    std::string line, tag;
    if (!std::getline(stream, line) || line.size() > 2048) return false;
    std::istringstream values(line);
    values.imbue(std::locale::classic());
    if (!(values >> tag) || tag != label || !(values >> ... >> fields)) return false;
    values >> std::ws;
    return values.eof();
}

template<class Bytes>
bool blob(std::istream& stream, Bytes& bytes) {
    return bool(stream.read(reinterpret_cast<char*>(bytes.data()), bytes.size())) && stream.get() == '\n';
}

template<class Write>
bool write_atomic(const fs::path& target, bool replace, Write write) {
    std::error_code error;
    const auto folder = target.parent_path().empty() ? fs::path(".") : target.parent_path();
    if (!fs::is_directory(folder, error)) {
        error.clear();
        fs::create_directories(folder, error);
        if (error) return false;
    }
    auto temp = (folder / ".patch-XXXXXX").string();
    const int fd = mkstemp(temp.data());
    if (fd < 0) return false;
    FILE* file = fdopen(fd, "wb");
    const bool written = file && write(file) && !std::fflush(file) && !fsync(fd);
    const bool closed = !(file ? std::fclose(file) : close(fd));
    const auto path = target.string();
    const bool installed = written && closed &&
        !(replace ? std::rename(temp.c_str(), path.c_str()) : link(temp.c_str(), path.c_str()));
    unlink(temp.c_str());
    return installed;
}

bool write_blob(FILE* file, const uint8_t* data, size_t size) {
    return std::fwrite(data, 1, size, file) == size && std::fputc('\n', file) != EOF;
}
}

std::string patch_engine(EngineId engine, int rom, const std::string& uri) {
    if (!uri.empty()) return "lv2:" + uri;
    if (engine == ENGINE_MIDI) return {};
    if (engine != ENGINE_AMY) return instrument_descriptor(engine)->id;
    constexpr const char* names[]{"amy-juno", "amy-dx7", "amy-piano", "amy-board"};
    return names[amy_patch_family(rom)];
}

std::string patch_parameter(const InstrumentParameter& parameter) {
    return parameter.voice ? std::string(parameter.id) + "/" + std::to_string(parameter.voice) : parameter.id;
}

fs::path patch_directory(const fs::path& root, const std::string& engine) {
    if (engine.compare(0, 4, "lv2:")) return root / engine;
    // Use a reversible encoding of the URI. Components below NAME_MAX also
    // accommodate long URIs without collisions or filesystem path syntax.
    constexpr char hex[] = "0123456789abcdef";
    fs::path path = root / "lv2";
    std::string component;
    for (const unsigned char c : engine.substr(4)) {
        component += hex[c >> 4];
        component += hex[c & 15];
        if (component.size() == 200) {
            path /= component;
            component.clear();
        }
    }
    return path / ("uri-" + component);
}

bool patch_name_valid(const std::string& name) {
    return single_line(name, 48) && name.find_first_not_of(' ') != name.npos;
}

std::optional<PatchPreset> read_patch(const fs::path& path, bool metadata_only) {
    std::error_code error;
    const auto size = fs::file_size(path, error);
    if (error || size > (257u << 20)) return {};
    std::ifstream input(path, std::ios::binary);
    std::string version;
    PatchPreset p;
    if (!std::getline(input, version) || (version != header && version != "0LAB PATCH 2") ||
        !row(input, "engine", std::quoted(p.engine)) || !row(input, "name", std::quoted(p.name)) ||
        !row(input, "author", std::quoted(p.author)) || !row(input, "tags", std::quoted(p.tags)) ||
        !row(input, "rom", p.rom) || !metadata_valid(p)) return {};
    if ((version == "0LAB PATCH 2") != (p.engine == "pcm")) return {};
    if (version == header && size > instrument::lv2_asset_max + instrument::lv2_state_max + 512 * 1024) return {};
    if (metadata_only) return p;

    unsigned controls, properties, assets, dx7;
    if (!row(input, "data", controls, properties, assets, dx7) || controls > track_engine_parameters_max ||
        properties > 1024 || assets > 32 || dx7 > 1) return {};
    for (unsigned i = 0; i < controls; ++i) {
        std::string key;
        float value = 0;
        if (!row(input, "base", std::quoted(key), value) || key.empty() || !single_line(key, 255) ||
            !std::isfinite(value) || !p.base.emplace(std::move(key), value).second) return {};
    }
    size_t state_bytes = 0, asset_bytes = 0;
    for (unsigned i = 0; i < properties; ++i) {
        instrument::Lv2Property property;
        size_t bytes = 0;
        if (!row(input, "state", std::quoted(property.key), std::quoted(property.type), property.flags, bytes) ||
            !bytes || bytes > instrument::lv2_state_max - state_bytes) return {};
        state_bytes += bytes;
        property.bytes.resize(bytes);
        if (!blob(input, property.bytes)) return {};
        p.state.properties.push_back(std::move(property));
    }
    for (unsigned i = 0; i < assets; ++i) {
        instrument::Lv2Asset asset;
        size_t bytes = 0;
        if (!row(input, "asset", std::quoted(asset.name), bytes) || !bytes ||
            bytes > instrument::lv2_asset_max - asset_bytes) return {};
        asset_bytes += bytes;
        asset.bytes.resize(bytes);
        if (!blob(input, asset.bytes)) return {};
        p.state.assets.push_back(std::move(asset));
    }
    if (dx7) {
        p.dx7.emplace();
        if (p.engine != "amy-dx7" || !blob(input, *p.dx7) ||
            std::any_of(p.dx7->begin(), p.dx7->end(), [](uint8_t b) { return b > 127; })) return {};
    }
    asset_bytes = 0;
    if (version != header && !read_pcm(input, p.pcm, path.parent_path())) return {};
    if (!valid_lv2_state(p.state, asset_bytes) || input.peek() != EOF) return {};
    return p;
}

bool write_patch(const fs::path& path, const PatchPreset& p, bool replace) {
    size_t bytes = 0;
    if (!metadata_valid(p) || !valid_lv2_state(p.state, bytes) || p.base.size() > track_engine_parameters_max) return false;
    return write_atomic(path, replace, [&](FILE* file) {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::setprecision(std::numeric_limits<float>::max_digits10)
            << (p.engine == "pcm" ? "0LAB PATCH 2" : header) << "\nengine " << std::quoted(p.engine) << "\nname " << std::quoted(p.name)
            << "\nauthor " << std::quoted(p.author) << "\ntags " << std::quoted(p.tags)
            << "\nrom " << p.rom << "\ndata " << p.base.size() << ' ' << p.state.properties.size()
            << ' ' << p.state.assets.size() << ' ' << bool(p.dx7) << '\n';
        const auto flush = [&] {
            const auto data = out.str();
            out.str("");
            return std::fwrite(data.data(), 1, data.size(), file) == data.size();
        };
        for (const auto& [key, value] : p.base) {
            if (key.empty() || !single_line(key, 255) || !std::isfinite(value)) return false;
            out << "base " << std::quoted(key) << ' ' << value << '\n';
        }
        for (const auto& property : p.state.properties) {
            out << "state " << std::quoted(property.key) << ' ' << std::quoted(property.type)
                << ' ' << property.flags << ' ' << property.bytes.size() << '\n';
            if (!flush() || !write_blob(file, property.bytes.data(), property.bytes.size())) return false;
        }
        for (const auto& asset : p.state.assets) {
            out << "asset " << std::quoted(asset.name) << ' ' << asset.bytes.size() << '\n';
            if (!flush() || !write_blob(file, asset.bytes.data(), asset.bytes.size())) return false;
        }
        return flush() && (p.engine != "pcm" || write_pcm(file, p.pcm, p.portable)) && (!p.dx7 || write_blob(file, p.dx7->data(), p.dx7->size()));
    });
}

// Publish only after the staged definition and every sample can be reopened.
bool export_pcm_patch(const fs::path& folder, const PatchPreset& preset, std::string& error) {
    if (!preset.pcm || preset.engine != "pcm" || folder.filename().empty() ||
        folder.filename() == "." || folder.filename() == "..") return false;
    std::error_code ec;
    if (fs::exists(folder, ec) || ec) { error = "Choose a new folder"; return false; }
    fs::create_directories(folder.parent_path(), ec);
    if (ec) { error = "Cannot create export folder"; return false; }
    auto temp = (folder.parent_path() / ".kit-XXXXXX").string();
    if (!mkdtemp(temp.data())) { error = "Cannot stage export"; return false; }
    struct Cleanup {
        fs::path path;
        ~Cleanup() { std::error_code ec; if (!path.empty()) fs::remove_all(path, ec); }
    } staged{temp};
    auto kit = std::make_shared<instrument::PcmKit>(*preset.pcm);
    kit->portable = false;
    if (!fs::create_directory(staged.path / "samples", ec)) return false;
    for (int i = 0; i < PCM_PADS; ++i) {
        auto& pad = kit->pads[i];
        if (pad.path.empty()) continue;
        int ref = 0;
        while (ref < i && (preset.pcm->pads[ref].path != pad.path ||
                preset.pcm->pads[ref].original != pad.original)) ++ref;
        if (ref < i) { pad.path = kit->pads[ref].path; pad.original.reset(); continue; }
        error = "Cannot copy pad " + std::to_string(i + 1) + " " + pad.path;
        if (!pad.audio) return false;
        // Keep automatic lane labels stable when the whole kit moves. A
        // second source with the same basename must still get a distinct file.
        const auto stem = fs::path(pad.path).stem().string();
        auto relative = "samples/" + stem + ".wav";
        for (int suffix = 2; fs::exists(staged.path / relative, ec); ++suffix)
            relative = "samples/" + stem + "-" + std::to_string(suffix) + ".wav";
        if (ec) return false;
        const auto dest = staged.path / relative;
        if (pad.original) {
            std::ofstream out(dest, std::ios::binary);
            out.write(pad.original->data(), pad.original->size());
            out.close();
            if (!out) return false;
        } else if (!fs::copy_file(pad.path, dest, ec)) return false;
        pad.path = relative;
        pad.original.reset();
    }
    PatchPreset linked = preset;
    linked.pcm = kit;
    linked.portable = false;
    const auto definition = staged.path / "kit.patch";
    error = "Cannot verify exported kit";
    if (!write_patch(definition, linked, false)) return false;
    auto check = read_patch(definition);
    if (!check || !check->pcm) return false;
    for (const auto& pad : check->pcm->pads)
        if (!pad.path.empty() && !pad.audio) return false;
    fs::rename(staged.path, folder, ec);
    if (ec) { error = "Cannot install export"; return false; }
    staged.path.clear();
    error.clear();
    return true;
}

bool write_patch_bytes(const fs::path& path, const std::vector<uint8_t>& bytes, bool replace) {
    return !bytes.empty() && write_atomic(path, replace, [&](FILE* file) {
        return std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
    });
}

PatchPreset dx7_preset(const Dx7Voice& voice) {
    PatchPreset patch;
    patch.engine = "amy-dx7";
    patch.rom = 128;
    patch.name = dx7_name(voice);
    if (patch.name.empty()) patch.name = "DX7 Voice";
    patch.tags = "DX7 SysEx";
    patch.dx7 = voice;
    const auto base = dx7_base(voice);
    const auto* descriptor = amy_descriptor();
    for (int i = AMY_DX_ALGORITHM; i < AMY_PARAMS; ++i)
        patch.base.emplace(descriptor->parameters[i].id, base[i]);
    patch.base.emplace(descriptor->parameters[AMY_PARAM_FM_FEEDBACK].id, base[AMY_PARAM_FM_FEEDBACK]);
    patch.base.emplace(descriptor->parameters[AMY_PARAM_FM_ENVELOPE].id, base[AMY_PARAM_FM_ENVELOPE]);
    return patch;
}
}
