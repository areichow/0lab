// SPDX-License-Identifier: MIT
#include "pcm_samples.h"
#include "wav_stream.h"
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <unistd.h>

namespace model {
using namespace instrument;
namespace {
namespace fs = std::filesystem;
// Include retained versions (voices, undo, pending edits) in admission. Only
// staging removes the final strong reference, never a render or retrigger.
std::mutex preparation;
std::vector<std::shared_ptr<const PcmBuffer>> cache;
constexpr size_t budget = 256u << 20;
constexpr size_t source_limit = 64u << 20;
struct Scratch {
    std::string dir;
    Scratch() {
        auto name = (fs::temp_directory_path() / "0lab-pcm-XXXXXX").string();
        if (mkdtemp(name.data())) dir = name;
    }
    ~Scratch() { std::error_code ec; if (!dir.empty()) fs::remove_all(dir, ec); }
};
}

bool prepare_pcm(PcmPad& pad, std::string& error, const std::atomic<bool>* cancel) try {
    std::lock_guard<std::mutex> lock(preparation);
    if (cancel && cancel->load()) return false;
    if (pad.path.empty()) { pad.audio.reset(); return true; }
    error.clear();
    if (pad.duration < 50 || pad.duration > 200) { error = "Invalid time ratio"; return false; }
    cache.erase(std::remove_if(cache.begin(), cache.end(), [](auto& b) { return b.unique(); }), cache.end());
    size_t used = 0;
    for (auto& b : cache) used += b->stereo.size() * sizeof(float);
    if (cache.size() >= 4096 || used >= budget) { error = "Sample Drums memory full"; return false; }
    Scratch temp;
    if (temp.dir.empty()) { error = "No staging directory"; return false; }
    fs::path path = pad.path;
    if (pad.original) {
        path = fs::path(temp.dir) / "source.wav";
        std::ofstream file(path, std::ios::binary);
        file.write(pad.original->data(), pad.original->size());
        file.close();
        if (!file) { error = "Cannot stage WAV"; return false; }
    } else pad.path = fs::absolute(path).lexically_normal().string();
    auto info = inspect_wav(path, &error);
    if (!info) return false;
    if (!pad.end) pad.end = info->total_frames;
    if (!info->sample_rate || pad.start >= pad.end || pad.end > info->total_frames ||
        fs::file_size(path) > source_limit) { error = "Invalid or oversized WAV"; return false; }
    pad.rate = info->sample_rate;
    pad.frames = info->total_frames;
    // The portable source is already immutable. Its identity is shared by
    // repeated pads even though the private stretch workspace has a new name.
    const auto stamp = pad.original ? 0 : fs::last_write_time(path).time_since_epoch().count();
    const auto key = pad.path + "\n" + std::to_string(pad.start) + "/" + std::to_string(pad.end) +
        "/" + std::to_string(pad.stretch ? pad.duration : 100) + "/" + std::to_string(stamp);
    for (auto& b : cache) if (b->key == key && b->original == pad.original) {
        pad.audio = b;
        return true;
    }
    const double frames = (pad.end - pad.start) * 44100.0 / pad.rate;
    const bool stretch = pad.stretch && pad.duration != 100;
    if (used + 8 * (stretch ? frames * pad.duration / 100 : double(pad.end - pad.start)) + 16 > budget) {
        error = "Sample Drums memory full"; return false;
    }
    uint64_t start = pad.start, count = pad.end - pad.start;
    if (stretch) {
        OfflineStretchRequest req{path, fs::path(temp.dir) / "stretch.wav", start, pad.end, 100.0 / pad.duration};
        if (!render_stretched_wav(req, count, error, {}, cancel)) return false;
        path = req.output_path;
        info = inspect_wav(path, &error);
        if (!info || count != info->total_frames) return false;
        start = 0;
    }
    if (!count || count > (budget - used) / 8) { error = "Sample Drums memory full"; return false; }
    auto buffer = std::make_shared<PcmBuffer>();
    buffer->key = key;
    buffer->original = pad.original;
    buffer->rate = info->sample_rate;
    buffer->stereo.resize(count * 2);
    std::ifstream file(path, std::ios::binary);
    file.seekg(info->data_offset + start * info->block_align);
    std::array<uint8_t, 4096 * 8> bytes{};
    for (size_t i = 0; i < count; i += 4096) {
        if (cancel && cancel->load()) return false;
        const size_t n = std::min<size_t>(4096, count - i);
        if (!file.read(reinterpret_cast<char*>(bytes.data()), n * info->block_align)) {
            error = "Short sample read"; return false;
        }
        for (size_t j = 0; j < n; ++j) {
            auto* pair = buffer->stereo.data() + 2 * (i+j);
            decode_frame(bytes.data() + j * info->block_align, *info, pair[0], pair[1]);
            for (int c = 0; c < 2; ++c) pair[c] = std::clamp(pair[c], -1.f, 1.f);
        }
    }
    cache.push_back(buffer);
    pad.audio = buffer;
    return true;
} catch (const std::exception&) {
    error = "Cannot prepare sample";
    return false;
}

bool write_pcm(FILE* file, const PcmState& state, bool portable) {
    const PcmKit empty;
    const auto& kit = state ? *state : empty;
    portable |= kit.portable;
    // Both project and patch records use this self-contained kit payload.
    const bool metadata = std::any_of(kit.pads.begin(), kit.pads.end(),
        [](const auto& pad) { return pad.choke || !pad.name.empty(); });
    if (fprintf(file, "%s %d\n", metadata ? "pcm2" : "pcm", portable) < 0) return false;
    for (int i = 0; i < PCM_PADS; ++i) {
        auto& pad = kit.pads[i];
        int ref = i;
        size_t bytes = 0;
        std::ifstream input;
        if (portable && !pad.path.empty()) {
            if (!pad.audio) return false;
            for (int j = 0; j < i; ++j)
                if (kit.pads[j].path == pad.path && kit.pads[j].original == pad.original) { ref = j; break; }
            if (ref == i) {
                if (pad.original) bytes = pad.original->size();
                else {
                    input.open(pad.path, std::ios::binary | std::ios::ate);
                    if (!input || input.tellg() <= 0) return false;
                    bytes = size_t(input.tellg());
                    input.seekg(0);
                }
                if (!bytes || bytes > source_limit) return false;
            }
        }
        std::ostringstream row;
        row << "pad " << std::quoted(pad.path) << ' ' << pad.start << ' ' << pad.end << ' '
            << pad.rate << ' ' << pad.gated << ' ' << pad.stretch << ' ' << pad.duration << ' ' << ref << ' ' << bytes;
        if (metadata) {
            if (pad.choke < 0 || pad.choke > 16 || pad.name.size() > 12 ||
                pad.name.find_first_of("\r\n\0", 0, 3) != std::string::npos) return false;
            row << ' ' << pad.choke << ' ' << std::quoted(pad.name);
        }
        row << '\n';
        const auto line = row.str();
        if (pad.path.size() > 4096 || line.size() > 8192 || line.find('\n') != line.size()-1 ||
            fwrite(line.data(), 1, line.size(), file) != line.size()) return false;
        if (bytes) {
            if (pad.original) {
                if (fwrite(pad.original->data(), 1, bytes, file) != bytes) return false;
            } else {
                std::array<char, 32768> buf;
                while (bytes) {
                    const auto n = std::min(bytes, buf.size());
                    if (!input.read(buf.data(), n) || fwrite(buf.data(), 1, n, file) != n) return false;
                    bytes -= n;
                }
            }
            if (fputc('\n', file) == EOF) return false;
        }
    }
    return true;
}

bool read_pcm(std::istream& input, PcmState& state, const fs::path& folder, bool bundle) {
    auto kit = std::make_shared<PcmKit>();
    std::string tag;
    if (!(input >> tag >> kit->portable) || (tag != "pcm" && tag != "pcm2") || input.get() != '\n') return false;
    const bool metadata = tag == "pcm2";
    size_t remaining = budget;
    for (int i = 0; i < PCM_PADS; ++i) {
        auto& pad = kit->pads[i];
        size_t bytes;
        int ref;
        if (!(input >> tag >> std::quoted(pad.path) >> pad.start >> pad.end >> pad.rate >> pad.gated >>
              pad.stretch >> pad.duration >> ref >> bytes) || tag != "pad" ||
              (metadata && (!(input >> pad.choke >> std::quoted(pad.name)) || pad.choke < 0 || pad.choke > 16 ||
                            pad.name.size() > 12 || pad.name.find_first_of("\r\n\0", 0, 3) != std::string::npos)) ||
              input.get() != '\n' ||
              pad.path.size() > 4096 || pad.path.find_first_of("\r\n\0", 0, 3) != std::string::npos ||
              pad.duration < 50 || pad.duration > 200 || ref < 0 || ref > i ||
              bytes > source_limit || bytes > remaining) return false;
        if (pad.path.empty()) {
            if (bytes || ref != i || pad.start || pad.end) return false;
            continue;
        }
        if (pad.end <= pad.start || pad.rate < 8000 || pad.rate > 192000) return false;
        const fs::path sample(pad.path);
        // A shared ZIP can only refer to the files beside its definition.
        if (bundle && (kit->portable || sample.has_parent_path() || pad.path.find_first_of(":\\") != std::string::npos)) return false;
        if (sample.is_relative()) {
            if (kit->portable || folder.empty() || (!sample.parent_path().empty() && sample.parent_path() != "samples") ||
                sample.extension() != ".wav") return false;
            pad.path = fs::absolute(folder / sample).lexically_normal().string();
        }
        if (kit->portable) {
            if (ref < i) {
                if (bytes || kit->pads[ref].path != pad.path) return false;
                pad.original = kit->pads[ref].original;
            } else {
                if (!bytes) return false;
                remaining -= bytes;
                auto data = std::make_shared<std::string>(bytes, '\0');
                if (!input.read(data->data(), bytes) || input.get() != '\n') return false;
                pad.original = data;
            }
        } else {
            if (bytes || ref != i) return false;
            std::error_code ec;
            if (!fs::is_regular_file(pad.path, ec) || access(pad.path.c_str(), R_OK)) continue;
        }
        std::string error;
        const unsigned saved_rate = pad.rate;
        if (!prepare_pcm(pad, error) || pad.rate != saved_rate) return false;
    }
    state = kit;
    return true;
}
}
