// SPDX-License-Identifier: MIT
#include "patch_store.h"
#include <archive.h>
#include <archive_entry.h>
#include <algorithm>
#include <array>
#include <fstream>
#include <memory>
#include <set>
#include <unistd.h>

namespace model {
namespace fs = std::filesystem;
namespace {
constexpr size_t sample_limit = 64u << 20;
constexpr size_t kit_limit = 256u << 20;
constexpr size_t definition_limit = 1u << 20;

struct Staging {
    fs::path path;
    bool create(const fs::path& parent) {
        std::error_code ec;
        fs::create_directories(parent, ec);
        if (ec) return false;
        auto pattern = (parent / ".kit-XXXXXX").string();
        if (!mkdtemp(pattern.data())) return false;
        path = pattern;
        return true;
    }
    ~Staging() { std::error_code ec; if (!path.empty()) fs::remove_all(path, ec); }
};

bool component(const std::string& name) {
    return !name.empty() && name != "." && name != ".." && name.size() <= 255 &&
           name.find_first_of("/\\:") == name.npos &&
           std::none_of(name.begin(), name.end(), [](unsigned char c) { return c < 32 || c == 127; });
}

bool add_member(archive* zip, const fs::path& source, const fs::path& member) {
    std::error_code ec;
    const auto size = fs::file_size(source, ec);
    std::ifstream input(source, std::ios::binary);
    if (ec || !input || !size || size > sample_limit) return false;
    std::unique_ptr<archive_entry, decltype(&archive_entry_free)> e(archive_entry_new(), archive_entry_free);
    if (!e) return false;
    archive_entry_set_pathname(e.get(), member.c_str());
    archive_entry_set_filetype(e.get(), AE_IFREG);
    archive_entry_set_perm(e.get(), 0644);
    archive_entry_set_size(e.get(), size);
    if (archive_write_header(zip, e.get()) != ARCHIVE_OK) return false;
    std::array<char, 32768> block;
    for (size_t remaining = size; remaining; ) {
        const auto bytes = std::min(remaining, block.size());
        if (!input.read(block.data(), bytes) || archive_write_data(zip, block.data(), bytes) != la_ssize_t(bytes))
            return false;
        remaining -= bytes;
    }
    return archive_write_finish_entry(zip) == ARCHIVE_OK;
}

bool unpack_bundle(const fs::path& source, const fs::path& stage, std::string& folder,
                   std::set<std::string>& members) {
    std::error_code ec;
    if (fs::file_size(source, ec) > kit_limit + 2 * definition_limit || ec) return false;
    std::unique_ptr<archive, decltype(&archive_read_free)> zip(archive_read_new(), archive_read_free);
    if (!zip || archive_read_support_format_zip_seekable(zip.get()) != ARCHIVE_OK ||
        archive_read_open_filename(zip.get(), source.c_str(), 32768) != ARCHIVE_OK) return false;

    // Never extract archive paths, links or permissions directly. Only materialize
    // immediate regular children of one folder in our private staging area.
    size_t remaining = kit_limit + definition_limit;
    int entries = 0;
    archive_entry* entry = nullptr;
    int status;
    while ((status = archive_read_next_header(zip.get(), &entry)) == ARCHIVE_OK) {
        const auto* raw = archive_entry_pathname(entry);
        if (++entries > PCM_PADS + 2 || !raw || archive_entry_symlink(entry) ||
            archive_entry_hardlink(entry) || archive_entry_is_encrypted(entry)) return false;
        const std::string path(raw);
        const auto slash = path.find('/');
        if (slash == path.npos) return false;
        const auto top = path.substr(0, slash);
        if (top.empty() || top.front() == '.' || !component(top) || !patch_name_valid(top) || (!folder.empty() && top != folder)) return false;
        folder = top;
        const auto leaf = path.substr(slash + 1);
        if (leaf.empty() && archive_entry_filetype(entry) == AE_IFDIR && !archive_entry_size(entry)) continue;
        if (archive_entry_filetype(entry) != AE_IFREG || !component(leaf) || !members.insert(leaf).second) return false;
        const bool definition = leaf == folder + ".patch";
        if (!definition && fs::path(leaf).extension() != ".wav") return false;
        const auto size = archive_entry_size(entry);
        if (size <= 0 || size_t(size) > (definition ? definition_limit : sample_limit) ||
            size_t(size) > remaining) return false;
        remaining -= size;
        const auto file = stage / leaf;
        if (fs::exists(file, ec) || ec) return false;
        std::ofstream output(file, std::ios::binary);
        std::array<char, 32768> buffer;
        size_t received = 0;
        for (;;) {
            const auto count = archive_read_data(zip.get(), buffer.data(), buffer.size());
            if (count < 0 || size_t(count) > size_t(size) - received) return false;
            if (!count) break;
            if (!output.write(buffer.data(), count)) return false;
            received += count;
        }
        output.close();
        if (!output || received != size_t(size)) return false;
    }
    return status == ARCHIVE_EOF && archive_read_close(zip.get()) == ARCHIVE_OK &&
           members.count(folder + ".patch");
}
}

bool export_pcm_patch(const fs::path& archive_path, const PatchPreset& preset, std::string& error) {
    const auto name = archive_path.stem().string();
    error = "Invalid kit filename";
    if (!preset.pcm || preset.engine != "pcm" || archive_path.extension() != ".0lab" ||
        !patch_name_valid(name) || name.front() == '.' || !component(name)) return false;
    std::error_code ec;
    if (fs::exists(archive_path, ec) || ec) { error = "Choose a new filename"; return false; }
    Staging stage;
    error = "Cannot stage kit";
    if (!stage.create(archive_path.parent_path())) return false;
    const auto folder = stage.path / name;
    if (!fs::create_directory(folder, ec)) return false;
    auto kit = std::make_shared<instrument::PcmKit>(*preset.pcm);
    kit->portable = false;
    size_t remaining = kit_limit;
    for (int i = 0; i < PCM_PADS; ++i) {
        auto& pad = kit->pads[i];
        if (pad.path.empty()) continue;
        int ref = 0;
        while (ref < i && (preset.pcm->pads[ref].path != pad.path ||
               preset.pcm->pads[ref].original != pad.original)) ++ref;
        if (ref < i) { pad.path = kit->pads[ref].path; pad.original.reset(); continue; }
        error = "Cannot copy pad " + std::to_string(i + 1);
        if (!pad.audio) return false;
        const auto stem = fs::path(pad.path).stem().string();
        auto file = stem + ".wav";
        if (!component(file)) return false;
        for (int suffix = 2; fs::exists(folder / file, ec); ++suffix)
            file = stem + "-" + std::to_string(suffix) + ".wav";
        if (ec) return false;
        const auto dest = folder / file;
        const auto size = pad.original ? pad.original->size() : fs::file_size(pad.path, ec);
        if (ec || !size || size > sample_limit || size > remaining) return false;
        remaining -= size;
        if (pad.original) {
            std::ofstream out(dest, std::ios::binary);
            out.write(pad.original->data(), size);
            out.close();
            if (!out) return false;
        } else if (!fs::copy_file(pad.path, dest, ec)) return false;
        pad.path = file;
        pad.original.reset();
    }
    PatchPreset linked = preset;
    linked.pcm = kit;
    linked.name = name;
    linked.portable = false;
    const auto definition = folder / (name + ".patch");
    error = "Cannot verify kit";
    if (!write_patch(definition, linked, false)) return false;
    const auto check = read_patch(definition, false, true);
    if (!check || !check->pcm) return false;
    for (const auto& pad : check->pcm->pads)
        if (!pad.path.empty() && !pad.audio) return false;

    error = "Cannot write ZIP";
    std::unique_ptr<archive, decltype(&archive_write_free)> zip(archive_write_new(), archive_write_free);
    const auto temp = stage.path / "out.zip";
    if (!zip || archive_write_set_format_zip(zip.get()) != ARCHIVE_OK ||
        archive_write_set_bytes_per_block(zip.get(), 0) != ARCHIVE_OK ||
        archive_write_open_filename(zip.get(), temp.c_str()) != ARCHIVE_OK) return false;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        if (!add_member(zip.get(), it->path(), fs::path(name) / it->path().filename())) return false;
    if (ec || archive_write_close(zip.get()) != ARCHIVE_OK) return false;
    // Publish the finished ZIP only. link() fails if another export won the name.
    if (link(temp.c_str(), archive_path.c_str())) { error = "Cannot publish export"; return false; }
    error.clear();
    return true;
}

bool import_bundle(const fs::path& source, const fs::path& library, std::string& installed, std::string& error) {
    installed.clear();
    Staging stage;
    error = "Cannot stage import";
    if (!stage.create(library)) return false;
    std::string name;
    std::set<std::string> files;
    error = "Invalid or unsupported .0lab ZIP";
    if (!unpack_bundle(source, stage.path, name, files)) return false;
    const auto definition = stage.path / (name + ".patch");
    const auto info = read_patch(definition, true);
    if (!info || info->engine != "pcm") return false;
    // Route by the definition, never by an arbitrary destination in the ZIP.
    const auto target = patch_directory(library, info->engine) / name;
    std::error_code ec;
    if (fs::exists(target, ec) || ec) { error = "Kit folder already exists"; return false; }
    error = "Invalid kit or missing WAV";
    auto kit = read_patch(definition, false, true);
    if (!kit || !kit->pcm || kit->name != name) return false;
    files.erase(definition.filename().string());
    for (const auto& pad : kit->pcm->pads) {
        if (pad.path.empty()) continue;
        if (!pad.audio) return false;
        files.erase(fs::path(pad.path).filename().string());
    }
    if (!files.empty()) return false;
    error = "Cannot install kit";
    fs::create_directories(target.parent_path(), ec);
    if (ec) return false;
    fs::rename(stage.path, target, ec);
    if (ec) return false;
    stage.path.clear();
    installed = name;
    error.clear();
    return true;
}
}
