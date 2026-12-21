// SPDX-License-Identifier: MIT
#include "lv2_host.h"
#include "../model/polyphonic/musical_time.h"
#ifdef ZEROACID_DEVICE_AUDIO_RESIDENCY
#include "../platform/audio_residency.h"
#endif
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace instrument {
namespace {
thread_local Lv2ProgressCallback g_lv2_progress;

void report_lv2_progress(const std::string& status, float progress) {
    if (g_lv2_progress) g_lv2_progress(status, progress);
}
}

ScopedLv2Progress::ScopedLv2Progress(Lv2ProgressCallback callback) : previous_(std::move(g_lv2_progress)) {
    g_lv2_progress = std::move(callback);
}
ScopedLv2Progress::~ScopedLv2Progress() {
    g_lv2_progress = std::move(previous_);
}

std::filesystem::path lv2_cache_path() {
    if (const char* cache = std::getenv("XDG_CACHE_HOME"); cache && std::filesystem::path(cache).is_absolute())
        return std::filesystem::path(cache) / "0lab" / "lv2-catalog-v1.dat";
    if (const char* home = std::getenv("HOME"); home && std::filesystem::path(home).is_absolute())
        return std::filesystem::path(home) / ".cache" / "0lab" / "lv2-catalog-v1.dat";
    return {};
}

float Lv2Parameter::clamp(float value) const {
    if (!std::isfinite(value)) return initial;
    value = std::clamp(value, minimum, maximum);
    if (toggle) return value >= (minimum + maximum) * .5f ? maximum : minimum;
    if (enumeration && !choices.empty())
        return std::min_element(choices.begin(), choices.end(), [value](const auto& a, const auto& b) {
            return std::abs(a.first - value) < std::abs(b.first - value);
        })->first;
    return integer ? std::clamp(std::round(value), minimum, maximum) : value;
}
float Lv2Parameter::from_normal(float amount) const {
    amount = std::clamp(amount, 0.f, 1.f);
    if (enumeration && !choices.empty()) return choices[std::lround(amount * (choices.size() - 1))].first;
    if (logarithmic && minimum > 0) return clamp(minimum * std::pow(maximum / minimum, amount));
    return clamp(minimum + amount * (maximum - minimum));
}
float Lv2Parameter::adjust(float value, int steps) const {
    if (enumeration && !choices.empty()) {
        const auto at = std::lower_bound(choices.begin(), choices.end(), clamp(value),
            [](const auto& choice, float v) { return choice.first < v; });
        return choices[std::clamp(int(at - choices.begin()) + steps, 0, int(choices.size()) - 1)].first;
    }
    if (toggle) return steps > 0 ? maximum : minimum;
    if (integer) return clamp(value + steps);
    if (logarithmic && minimum > 0) return clamp(value * std::pow(maximum / minimum, steps / 100.f));
    return clamp(value + (maximum - minimum) * steps / 100.f);
}
}

#if ZEROACID_LV2
#include <lilv/lilv.h>
#include <lv2/atom/forge.h>
#include <lv2/buf-size/buf-size.h>
#include <lv2/midi/midi.h>
#include <lv2/options/options.h>
#include <lv2/parameters/parameters.h>
#include <lv2/patch/patch.h>
#include <lv2/port-groups/port-groups.h>
#include <lv2/port-props/port-props.h>
#include <lv2/resize-port/resize-port.h>
#include <lv2/state/state.h>
#include <lv2/time/time.h>
#include <lv2/units/units.h>
#include <lv2/worker/worker.h>
#include <array>
#include <atomic>
#include <bitset>
#include <chrono>
#include <dirent.h>
#include <fstream>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <unistd.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <poll.h>
#include <signal.h>

namespace instrument {
namespace {
constexpr unsigned default_sequence_bytes = 32 * 1024;
constexpr unsigned max_sequence_storage = 64 * 1024 * 1024;
constexpr unsigned max_live_sequence_storage = 96 * 1024 * 1024;
constexpr unsigned max_ports = 1024;
constexpr unsigned sample_rate = 44100;

constexpr const char* supported[] = {
    LV2_URID__map, LV2_URID__unmap, LV2_OPTIONS__options, LV2_WORKER__schedule,
    LV2_BUF_SIZE__boundedBlockLength, LV2_BUF_SIZE__fixedBlockLength, LV2_BUF_SIZE__powerOf2BlockLength
};
constexpr const char* option_keys[] = {
    LV2_BUF_SIZE__minBlockLength, LV2_BUF_SIZE__maxBlockLength, LV2_BUF_SIZE__nominalBlockLength,
    LV2_BUF_SIZE__sequenceSize, LV2_PARAMETERS__sampleRate
};

using Node = std::unique_ptr<LilvNode, decltype(&lilv_node_free)>;
using Nodes = std::unique_ptr<LilvNodes, decltype(&lilv_nodes_free)>;
std::string name(const LilvNode* n) { return n ? lilv_node_as_string(n) : ""; }
float number(const LilvNode* n, float fallback) {
    if (n && lilv_node_is_float(n)) return lilv_node_as_float(n);
    if (n && lilv_node_is_int(n)) return lilv_node_as_int(n);
    return fallback;
}
struct DiskBundle {
    std::string path;
    uint64_t hash_lo = 0;
    uint64_t hash_hi = 0;
};

struct CachedPreset {
    std::string uri, applies_to, label, bank, bundle_uri;
};

struct CachedBundle {
    std::string path;
    std::string bundle_uri;
    uint64_t hash_lo = 0;
    uint64_t hash_hi = 0;
    bool complete = false;
    std::vector<std::string> plugin_uris;
    std::vector<std::string> excluded_uris;
    std::vector<Lv2Plugin> plugins;
    std::vector<CachedPreset> presets;
};

struct Hasher {
    uint64_t lo = 14695981039346656037ULL;
    uint64_t hi = 0x9e3779b97f4a7c15ULL;
    void mix_bytes(const void* data, size_t n) {
        const auto* p = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < n; ++i) {
            lo ^= p[i];
            lo *= 1099511628211ULL;
            hi ^= uint64_t(p[i]) + 0x9e3779b97f4a7c15ULL + (hi << 6) + (hi >> 2);
        }
    }
    void mix_u64(uint64_t v) { mix_bytes(&v, sizeof v); }
    void mix_str(const std::string& s) {
        mix_u64(s.size());
        if (!s.empty()) mix_bytes(s.data(), s.size());
    }
};

std::vector<std::string> effective_lv2_dirs() {
    std::vector<std::string> dirs;
    if (const char* path = std::getenv("LV2_PATH")) {
        std::string expanded = std::string(path) + ":/usr/lib/lv2";
        size_t start = 0;
        while (start <= expanded.size()) {
            const size_t colon = expanded.find(':', start);
            const size_t end = colon == std::string::npos ? expanded.size() : colon;
            if (end > start) dirs.push_back(expanded.substr(start, end - start));
            if (colon == std::string::npos) break;
            start = colon + 1;
        }
    } else {
        if (const char* home = std::getenv("HOME"); home && *home)
            dirs.push_back(std::string(home) + "/.lv2");
        dirs.push_back("/usr/local/lib/lv2");
        dirs.push_back("/usr/lib/lv2");
    }
    return dirs;
}

std::vector<DiskBundle> scan_disk_bundles() {
    std::vector<DiskBundle> result;
    std::unordered_set<std::string> seen_paths;
    const auto dirs = effective_lv2_dirs();
    std::vector<std::string> entries, sub_entries;
    for (const auto& dir : dirs) {
        struct stat st{};
        if (::stat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        DIR* dp = ::opendir(dir.c_str());
        if (!dp) continue;
        entries.clear();
        while (const auto* de = ::readdir(dp)) {
            if (de->d_name[0] == '.' && (de->d_name[1] == '\0' || (de->d_name[1] == '.' && de->d_name[2] == '\0')))
                continue;
            entries.emplace_back(de->d_name);
        }
        ::closedir(dp);
        std::sort(entries.begin(), entries.end());
        for (const auto& entry : entries) {
            const std::string bundle_path = dir + "/" + entry;
            if (!seen_paths.insert(bundle_path).second) continue;
            struct stat bst{};
            if (::stat(bundle_path.c_str(), &bst) != 0 || !S_ISDIR(bst.st_mode)) continue;
            const std::string manifest = bundle_path + "/manifest.ttl";
            struct stat mst{};
            if (::stat(manifest.c_str(), &mst) != 0 || !S_ISREG(mst.st_mode)) continue;
            Hasher h;
            h.mix_str(bundle_path);
            h.mix_u64(uint64_t(bst.st_mtim.tv_sec));
            h.mix_u64(uint64_t(bst.st_mtim.tv_nsec));
            h.mix_u64(uint64_t(bst.st_ino));
            DIR* bdp = ::opendir(bundle_path.c_str());
            if (bdp) {
                sub_entries.clear();
                while (const auto* bde = ::readdir(bdp)) {
                    if (bde->d_name[0] == '.' && (bde->d_name[1] == '\0' || (bde->d_name[1] == '.' && bde->d_name[2] == '\0')))
                        continue;
                    sub_entries.emplace_back(bde->d_name);
                }
                ::closedir(bdp);
                std::sort(sub_entries.begin(), sub_entries.end());
                h.mix_u64(sub_entries.size());
                for (const auto& sub : sub_entries) {
                    const std::string fp = bundle_path + "/" + sub;
                    struct stat fst{};
                    if (::stat(fp.c_str(), &fst) != 0) continue;
                    h.mix_str(sub);
                    h.mix_u64(uint64_t(fst.st_mode & S_IFMT));
                    h.mix_u64(uint64_t(fst.st_size));
                    h.mix_u64(uint64_t(fst.st_mtim.tv_sec));
                    h.mix_u64(uint64_t(fst.st_mtim.tv_nsec));
                    h.mix_u64(uint64_t(fst.st_ino));
                }
            }
            result.push_back({bundle_path, h.lo, h.hi});
        }
    }
    return result;
}

bool timing_enabled() {
    static const bool enabled = std::getenv("ZEROACID_LV2_TIMING") != nullptr;
    return enabled;
}

double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

constexpr char kCacheMagic[8] = {'0', 'L', 'A', 'B', 'L', 'V', '2', 'C'};
constexpr char kCacheTrailer[8] = {'0', 'L', 'A', 'B', 'E', 'N', 'D', '2'};
constexpr uint32_t kCacheVersion = 3;

template<typename T>
bool write_pod(std::ostream& out, const T& value) {
    out.write(reinterpret_cast<const char*>(&value), sizeof value);
    return bool(out);
}
template<typename T>
bool read_pod(std::istream& in, T& value) {
    in.read(reinterpret_cast<char*>(&value), sizeof value);
    return bool(in);
}
bool write_str(std::ostream& out, const std::string& s) {
    if (s.size() > 65536) return false;
    const uint32_t n = uint32_t(s.size());
    if (!write_pod(out, n)) return false;
    if (n) out.write(s.data(), n);
    return bool(out);
}
bool read_str(std::istream& in, std::string& s, uint32_t limit = 4096) {
    uint32_t n = 0;
    if (!read_pod(in, n) || n > limit) return false;
    s.resize(n);
    if (n) in.read(s.data(), n);
    return bool(in);
}

bool write_plugin(std::ostream& out, const Lv2Plugin& p) {
    if (!write_str(out, p.uri) || !write_str(out, p.name) ||
        !write_str(out, p.classification) || !write_str(out, p.unavailable) ||
        !write_str(out, p.author) || !write_str(out, p.description)) return false;
    const uint32_t req_n = uint32_t(p.required.size());
    if (!write_pod(out, req_n)) return false;
    for (const auto& r : p.required) if (!write_str(out, r)) return false;
    const uint32_t port_n = uint32_t(p.ports.size());
    if (!write_pod(out, port_n)) return false;
    for (const auto& q : p.ports) {
        const uint8_t type = uint8_t(q.type);
        const uint8_t flags = (q.midi ? 1u : 0u) | (q.time ? 2u : 0u) | (q.patch ? 4u : 0u);
        const uint32_t sb = q.sequence_bytes;
        if (!write_pod(out, type) || !write_str(out, q.symbol) || !write_pod(out, flags) || !write_pod(out, sb))
            return false;
    }
    const uint32_t param_n = uint32_t(p.parameters.size());
    if (!write_pod(out, param_n)) return false;
    for (const auto& param : p.parameters) {
        if (!write_str(out, param.symbol) || !write_str(out, param.name) || !write_str(out, param.unit) ||
            !write_str(out, param.group) || !write_str(out, param.group_id) ||
            !write_pod(out, param.minimum) || !write_pod(out, param.maximum) || !write_pod(out, param.initial))
            return false;
        const uint8_t flags = (param.integer ? 1u : 0u) | (param.toggle ? 2u : 0u) |
            (param.logarithmic ? 4u : 0u) | (param.enumeration ? 8u : 0u) | (param.semitones ? 16u : 0u);
        const uint32_t choice_n = uint32_t(param.choices.size());
        if (!write_pod(out, flags) || !write_pod(out, choice_n)) return false;
        for (const auto& c : param.choices)
            if (!write_pod(out, c.first) || !write_str(out, c.second)) return false;
    }
    const uint8_t flags = (p.is_instrument ? 1u : 0u) | (p.is_effect ? 2u : 0u) |
        (p.state ? 4u : 0u) | (p.worker ? 8u : 0u);
    const uint32_t ai = p.audio_inputs, ao = p.audio_outputs, ss = p.sequence_storage;
    return write_pod(out, flags) && write_pod(out, ai) && write_pod(out, ao) &&
           write_pod(out, ss) && write_str(out, p.file_property);
}

bool read_plugin(std::istream& in, Lv2Plugin& p) {
    if (!read_str(in, p.uri) || !read_str(in, p.name) ||
        !read_str(in, p.classification) || !read_str(in, p.unavailable) ||
        !read_str(in, p.author) || !read_str(in, p.description)) return false;
    uint32_t req_n = 0;
    if (!read_pod(in, req_n) || req_n > 256) return false;
    p.required.resize(req_n);
    for (auto& r : p.required) if (!read_str(in, r)) return false;
    uint32_t port_n = 0;
    if (!read_pod(in, port_n) || port_n > 4096) return false;
    p.ports.resize(port_n);
    for (auto& q : p.ports) {
        uint8_t type = 0, flags = 0;
        uint32_t sb = 0;
        if (!read_pod(in, type) || type > uint8_t(Lv2PortType::SequenceOut) ||
            !read_str(in, q.symbol) || !read_pod(in, flags) || !read_pod(in, sb)) return false;
        q.type = static_cast<Lv2PortType>(type);
        q.midi = (flags & 1u) != 0;
        q.time = (flags & 2u) != 0;
        q.patch = (flags & 4u) != 0;
        q.sequence_bytes = sb;
    }
    uint32_t param_n = 0;
    if (!read_pod(in, param_n) || param_n > 4096) return false;
    p.parameters.resize(param_n);
    for (auto& param : p.parameters) {
        if (!read_str(in, param.symbol) || !read_str(in, param.name) || !read_str(in, param.unit) ||
            !read_str(in, param.group) || !read_str(in, param.group_id) ||
            !read_pod(in, param.minimum) || !read_pod(in, param.maximum) || !read_pod(in, param.initial))
            return false;
        uint8_t flags = 0;
        uint32_t choice_n = 0;
        if (!read_pod(in, flags) || !read_pod(in, choice_n) || choice_n > 1024) return false;
        param.integer = (flags & 1u) != 0;
        param.toggle = (flags & 2u) != 0;
        param.logarithmic = (flags & 4u) != 0;
        param.enumeration = (flags & 8u) != 0;
        param.semitones = (flags & 16u) != 0;
        param.choices.resize(choice_n);
        for (auto& c : param.choices)
            if (!read_pod(in, c.first) || !read_str(in, c.second)) return false;
    }
    uint8_t flags = 0;
    uint32_t ai = 0, ao = 0, ss = 0;
    if (!read_pod(in, flags) || !read_pod(in, ai) || !read_pod(in, ao) ||
        !read_pod(in, ss) || !read_str(in, p.file_property)) return false;
    p.is_instrument = (flags & 1u) != 0;
    p.is_effect = (flags & 2u) != 0;
    p.state = (flags & 4u) != 0;
    p.worker = (flags & 8u) != 0;
    p.audio_inputs = ai;
    p.audio_outputs = ao;
    p.sequence_storage = ss;
    return !p.uri.empty();
}

struct CachedNodes {
    Node rdf_type{nullptr, lilv_node_free};
    Node rdfs_range{nullptr, lilv_node_free};
    Node rdfs_label{nullptr, lilv_node_free};
    Node rdfs_comment{nullptr, lilv_node_free};
    Node doap_shortdesc{nullptr, lilv_node_free};
    Node lv2_instrument{nullptr, lilv_node_free};
    Node lv2_applies_to{nullptr, lilv_node_free};
    Node pset_preset{nullptr, lilv_node_free};
    Node pset_bank{nullptr, lilv_node_free};
    Node lv2_symbol{nullptr, lilv_node_free};
    Node lv2_name{nullptr, lilv_node_free};
    Node lv2_input_port{nullptr, lilv_node_free};
    Node lv2_output_port{nullptr, lilv_node_free};
    Node lv2_audio_port{nullptr, lilv_node_free};
    Node lv2_control_port{nullptr, lilv_node_free};
    Node lv2_integer{nullptr, lilv_node_free};
    Node lv2_toggled{nullptr, lilv_node_free};
    Node lv2_enumeration{nullptr, lilv_node_free};
    Node lv2_connection_optional{nullptr, lilv_node_free};
    Node atom_port{nullptr, lilv_node_free};
    Node atom_buffer_type{nullptr, lilv_node_free};
    Node midi_event{nullptr, lilv_node_free};
    Node time_position{nullptr, lilv_node_free};
    Node patch_message{nullptr, lilv_node_free};
    Node patch_writable{nullptr, lilv_node_free};
    Node resize_min_size{nullptr, lilv_node_free};
    Node options_required{nullptr, lilv_node_free};
    Node worker_interface{nullptr, lilv_node_free};
    Node state_interface{nullptr, lilv_node_free};
    Node port_props_log{nullptr, lilv_node_free};
    Node units_unit{nullptr, lilv_node_free};
    Node units_symbol{nullptr, lilv_node_free};
    Node pg_group{nullptr, lilv_node_free};

    void init(LilvWorld* w) {
        auto u = [w](const char* v) { return Node(lilv_new_uri(w, v), lilv_node_free); };
        rdf_type = u(LILV_NS_RDF "type");
        rdfs_range = u(LILV_NS_RDFS "range");
        rdfs_label = u(LILV_NS_RDFS "label");
        rdfs_comment = u(LILV_NS_RDFS "comment");
        doap_shortdesc = u("http://usefulinc.com/ns/doap#shortdesc");
        lv2_instrument = u(LV2_CORE__InstrumentPlugin);
        lv2_applies_to = u(LV2_CORE__appliesTo);
        pset_preset = u("http://lv2plug.in/ns/ext/presets#Preset");
        pset_bank = u("http://lv2plug.in/ns/ext/presets#bank");
        lv2_symbol = u(LV2_CORE__symbol);
        lv2_name = u(LV2_CORE__name);
        lv2_input_port = u(LV2_CORE__InputPort);
        lv2_output_port = u(LV2_CORE__OutputPort);
        lv2_audio_port = u(LV2_CORE__AudioPort);
        lv2_control_port = u(LV2_CORE__ControlPort);
        lv2_integer = u(LV2_CORE__integer);
        lv2_toggled = u(LV2_CORE__toggled);
        lv2_enumeration = u(LV2_CORE__enumeration);
        lv2_connection_optional = u(LV2_CORE__connectionOptional);
        atom_port = u(LV2_ATOM__AtomPort);
        atom_buffer_type = u(LV2_ATOM__bufferType);
        midi_event = u(LV2_MIDI__MidiEvent);
        time_position = u(LV2_TIME__Position);
        patch_message = u(LV2_PATCH__Message);
        patch_writable = u(LV2_PATCH__writable);
        resize_min_size = u(LV2_RESIZE_PORT__minimumSize);
        options_required = u(LV2_OPTIONS__requiredOption);
        worker_interface = u(LV2_WORKER__interface);
        state_interface = u(LV2_STATE__interface);
        port_props_log = u(LV2_PORT_PROPS__logarithmic);
        units_unit = u(LV2_UNITS__unit);
        units_symbol = u(LV2_UNITS__symbol);
        pg_group = u(LV2_PORT_GROUPS__group);
    }
};

Lv2Parameter describe_parameter(LilvWorld* w, const CachedNodes& n, const LilvPlugin* p,
                                const LilvPort* port, const std::string& symbol) {
    Lv2Parameter d;
    d.symbol = symbol;
    d.name = name(Node(lilv_port_get_name(p, port), lilv_node_free).get());
    if (d.name.empty()) d.name = symbol;
    d.integer = lilv_port_has_property(p, port, n.lv2_integer.get());
    d.toggle = lilv_port_has_property(p, port, n.lv2_toggled.get());
    d.logarithmic = lilv_port_has_property(p, port, n.port_props_log.get());
    d.enumeration = lilv_port_has_property(p, port, n.lv2_enumeration.get());
    LilvNode *initial = nullptr, *minimum = nullptr, *maximum = nullptr;
    lilv_port_get_range(p, port, &initial, &minimum, &maximum);
    d.minimum = number(Node(minimum, lilv_node_free).get(), 0);
    d.maximum = number(Node(maximum, lilv_node_free).get(), 1);
    if (!std::isfinite(d.minimum) || !std::isfinite(d.maximum) || d.minimum > d.maximum) {
        d.minimum = 0;
        d.maximum = 1;
    }
    d.initial = d.minimum;
    const float start = number(Node(initial, lilv_node_free).get(), d.minimum);
    auto unit = Node(lilv_port_get(p, port, n.units_unit.get()), lilv_node_free);
    if (unit) {
        d.semitones = name(unit.get()) == LV2_UNITS__semitone12TET;
        d.unit = name(Node(lilv_world_get(w, unit.get(), n.units_symbol.get(), nullptr), lilv_node_free).get());
    }
    auto group = Node(lilv_port_get(p, port, n.pg_group.get()), lilv_node_free);
    if (group) {
        d.group_id = name(group.get());
        for (const LilvNode* key : {n.lv2_symbol.get(), n.lv2_name.get(), n.rdfs_label.get()}) {
            auto label = Node(lilv_world_get(w, group.get(), key, nullptr), lilv_node_free);
            d.group = name(label.get());
            if (!d.group.empty()) break;
        }
        if (d.group.empty()) d.group = d.group_id.substr(d.group_id.find_last_of("#/") + 1);
    }
    auto points = std::unique_ptr<LilvScalePoints, decltype(&lilv_scale_points_free)>(
        lilv_port_get_scale_points(p, port), lilv_scale_points_free);
    if (points) LILV_FOREACH(scale_points, i, points.get()) {
        const auto* point = lilv_scale_points_get(points.get(), i);
        const float v = number(lilv_scale_point_get_value(point), d.minimum);
        if (std::isfinite(v) && v >= d.minimum && v <= d.maximum)
            d.choices.emplace_back(v, name(lilv_scale_point_get_label(point)));
    }
    std::sort(d.choices.begin(), d.choices.end());
    d.initial = d.clamp(start);
    return d;
}

Lv2Plugin describe_plugin(LilvWorld* w, const CachedNodes& n, const LilvPlugin* p) {
    Lv2Plugin d;
    auto types = Nodes(lilv_plugin_get_value(p, n.rdf_type.get()), lilv_nodes_free);
    const auto* cls = lilv_plugin_get_class(p);
    const bool classified = types && lilv_nodes_contains(types.get(), n.lv2_instrument.get());
    d.uri = name(lilv_plugin_get_uri(p));
    d.name = name(Node(lilv_plugin_get_name(p), lilv_node_free).get());
    d.classification = cls ? name(lilv_plugin_class_get_label(cls)) : "";
    d.author = name(Node(lilv_plugin_get_author_name(p), lilv_node_free).get());
    auto shortdesc = Nodes(lilv_plugin_get_value(p, n.doap_shortdesc.get()), lilv_nodes_free);
    if (shortdesc && lilv_nodes_size(shortdesc.get()) > 0)
        d.description = name(lilv_nodes_get_first(shortdesc.get()));
    if (d.description.empty()) {
        auto comment = Nodes(lilv_plugin_get_value(p, n.rdfs_comment.get()), lilv_nodes_free);
        if (comment && lilv_nodes_size(comment.get()) > 0)
            d.description = name(lilv_nodes_get_first(comment.get()));
    }
    if (d.description.size() > 240) d.description.resize(240);
    if (d.name.empty()) d.name = d.uri;

    const auto count = lilv_plugin_get_num_ports(p);
    d.ports.reserve(count);
    std::vector<unsigned> control_in_indices;
    unsigned midi = 0, required_midi = 0;
    uint64_t sequence_storage = 0;
    for (unsigned i = 0; i < count; ++i) {
        const auto* port = lilv_plugin_get_port_by_index(p, i);
        if (!port) { d.unavailable = "Missing port index"; break; }
        const bool input = lilv_port_is_a(p, port, n.lv2_input_port.get());
        const bool output = lilv_port_is_a(p, port, n.lv2_output_port.get());
        Lv2Port q;
        q.symbol = name(lilv_port_get_symbol(p, port));
        if (input != output && lilv_port_is_a(p, port, n.lv2_audio_port.get())) {
            q.type = input ? Lv2PortType::AudioIn : Lv2PortType::AudioOut;
            d.audio_inputs += input;
            d.audio_outputs += output;
        } else if (input != output && lilv_port_is_a(p, port, n.lv2_control_port.get())) {
            q.type = input ? Lv2PortType::ControlIn : Lv2PortType::ControlOut;
            if (input) control_in_indices.push_back(i);
        } else if (input != output && lilv_port_is_a(p, port, n.atom_port.get()) &&
                   name(Node(lilv_port_get(p, port, n.atom_buffer_type.get()), lilv_node_free).get()) == LV2_ATOM__Sequence) {
            q.type = input ? Lv2PortType::SequenceIn : Lv2PortType::SequenceOut;
            q.midi = input && lilv_port_supports_event(p, port, n.midi_event.get());
            q.time = input && lilv_port_supports_event(p, port, n.time_position.get());
            q.patch = input && lilv_port_supports_event(p, port, n.patch_message.get());
            const auto minimum = Node(lilv_port_get(p, port, n.resize_min_size.get()), lilv_node_free);
            const double minimum_size = minimum && (lilv_node_is_int(minimum.get()) || lilv_node_is_float(minimum.get())) ?
                std::strtod(lilv_node_as_string(minimum.get()), nullptr) : 0;
            if (!std::isfinite(minimum_size) || minimum_size > max_sequence_storage)
                d.unavailable = "LV2 sequence port exceeds 64 MiB";
            else if (minimum_size < 0)
                d.unavailable = "Invalid LV2 sequence port size";
            else {
                q.sequence_bytes = std::max(default_sequence_bytes, (unsigned(std::ceil(minimum_size)) + 7u) & ~7u);
                sequence_storage += q.sequence_bytes;
            }
            midi += q.midi;
            required_midi += q.midi && !lilv_port_has_property(p, port, n.lv2_connection_optional.get());
        } else if (!lilv_port_has_property(p, port, n.lv2_connection_optional.get())) {
            d.unavailable = "Unsupported required port " + q.symbol;
        }
        d.ports.push_back(std::move(q));
    }
    const bool supported_outputs = d.audio_outputs >= 1 && d.audio_outputs <= 2;
    const bool effect_io = supported_outputs && d.audio_inputs >= 1 && d.audio_inputs <= 2;
    bool declared_effect = false;
    if (d.audio_inputs && types) LILV_FOREACH(nodes, i, types.get()) {
        const auto type_uri = name(lilv_nodes_get(types.get(), i));
        if (type_uri.compare(0, sizeof(LV2_CORE_PREFIX) - 1, LV2_CORE_PREFIX) == 0 &&
            type_uri != LV2_CORE__Plugin && type_uri != LV2_CORE__InstrumentPlugin)
            declared_effect = true;
    }
    d.is_instrument = classified || (!declared_effect && midi && supported_outputs && (!effect_io || required_midi));
    d.is_effect = !d.is_instrument && effect_io;
    if (!d.is_instrument && !d.is_effect) return {};
    if (d.is_instrument && (d.classification.empty() || d.classification == "Plugin"))
        d.classification = "Instrument";

    auto required = Nodes(lilv_plugin_get_required_features(p), lilv_nodes_free);
    auto options = Nodes(lilv_plugin_get_value(p, n.options_required.get()), lilv_nodes_free);
    if (required) LILV_FOREACH(nodes, i, required.get()) {
        const auto feature = name(lilv_nodes_get(required.get(), i));
        d.required.push_back(feature);
        if (std::find(std::begin(supported), std::end(supported), feature) == std::end(supported))
            d.unavailable = "Required feature " + feature;
    }
    if (options) LILV_FOREACH(nodes, i, options.get()) {
        const auto key = name(lilv_nodes_get(options.get(), i));
        if (std::find(std::begin(option_keys), std::end(option_keys), key) == std::end(option_keys))
            d.unavailable = "Required option " + key;
    }
    d.worker = lilv_plugin_has_extension_data(p, n.worker_interface.get());
    d.state = lilv_plugin_has_extension_data(p, n.state_interface.get());
    if (!d.worker && std::find(d.required.begin(), d.required.end(), LV2_WORKER__schedule) != d.required.end())
        d.unavailable = "Missing worker interface";
    auto writable = Nodes(lilv_plugin_get_value(p, n.patch_writable.get()), lilv_nodes_free);
    if (writable) LILV_FOREACH(nodes, i, writable.get()) {
        const auto* property = lilv_nodes_get(writable.get(), i);
        auto range = Node(lilv_world_get(w, property, n.rdfs_range.get(), nullptr), lilv_node_free);
        if (name(range.get()) == LV2_ATOM__Path &&
            name(property) == "http://samplv1.sourceforge.net/lv2#P101_SAMPLE_FILE") {
            d.file_property = name(property);
            break;
        }
    }
    if (count > max_ports) d.unavailable = "Too many ports";
    if (sequence_storage > max_sequence_storage)
        d.unavailable = "LV2 sequence buffers exceed 64 MiB per plug-in";
    else d.sequence_storage = unsigned(sequence_storage);
    if (d.is_instrument && (!midi || !supported_outputs) && d.unavailable.empty())
        d.unavailable = "Requires MIDI input and one or two audio outputs";
    if (count <= max_ports) {
        d.parameters.reserve(control_in_indices.size());
        for (unsigned idx : control_in_indices) {
            const auto* port = lilv_plugin_get_port_by_index(p, idx);
            d.parameters.push_back(describe_parameter(w, n, p, port, d.ports[idx].symbol));
        }
    }
    return d;
}

std::unique_ptr<LilvWorld, decltype(&lilv_world_free)> make_lilv_world() {
    std::unique_ptr<LilvWorld, decltype(&lilv_world_free)> w(lilv_world_new(), lilv_world_free);
    if (!w) return w;
    auto no = Node(lilv_new_bool(w.get(), false), lilv_node_free);
    lilv_world_set_option(w.get(), LILV_OPTION_DYN_MANIFEST, no.get());
    if (const auto* path = std::getenv("LV2_PATH")) {
        auto expanded = Node(lilv_new_string(w.get(), (std::string(path) + ":/usr/lib/lv2").c_str()), lilv_node_free);
        lilv_world_set_option(w.get(), LILV_OPTION_LV2_PATH, expanded.get());
    }
    return w;
}

bool write_bundle(std::ostream& out, const CachedBundle& b) {
    const uint8_t complete = b.complete ? 1 : 0;
    const uint32_t uri_n = uint32_t(b.plugin_uris.size());
    const uint32_t excl_n = uint32_t(b.excluded_uris.size());
    const uint32_t plug_n = uint32_t(b.plugins.size());
    const uint32_t pset_n = uint32_t(b.presets.size());
    if (!write_str(out, b.path) || !write_str(out, b.bundle_uri) ||
        !write_pod(out, b.hash_lo) || !write_pod(out, b.hash_hi) || !write_pod(out, complete) ||
        !write_pod(out, uri_n)) return false;
    for (const auto& u : b.plugin_uris) if (!write_str(out, u)) return false;
    if (!write_pod(out, excl_n)) return false;
    for (const auto& u : b.excluded_uris) if (!write_str(out, u)) return false;
    if (!write_pod(out, plug_n)) return false;
    for (const auto& p : b.plugins) if (!write_plugin(out, p)) return false;
    if (!write_pod(out, pset_n)) return false;
    for (const auto& ps : b.presets)
        if (!write_str(out, ps.uri) || !write_str(out, ps.applies_to) ||
            !write_str(out, ps.label) || !write_str(out, ps.bank) || !write_str(out, ps.bundle_uri))
            return false;
    return true;
}

bool read_bundle(std::istream& in, CachedBundle& b) {
    uint8_t complete = 0;
    uint32_t uri_n = 0, excl_n = 0, plug_n = 0, pset_n = 0;
    if (!read_str(in, b.path) || !read_str(in, b.bundle_uri) ||
        !read_pod(in, b.hash_lo) || !read_pod(in, b.hash_hi) || !read_pod(in, complete) || complete > 1 ||
        !read_pod(in, uri_n) || uri_n > 4096) return false;
    b.complete = complete != 0;
    b.plugin_uris.resize(uri_n);
    for (auto& u : b.plugin_uris) if (!read_str(in, u)) return false;
    if (!read_pod(in, excl_n) || excl_n > 4096) return false;
    b.excluded_uris.resize(excl_n);
    for (auto& u : b.excluded_uris) if (!read_str(in, u)) return false;
    if (!read_pod(in, plug_n) || plug_n > 4096) return false;
    b.plugins.resize(plug_n);
    for (auto& p : b.plugins) if (!read_plugin(in, p)) return false;
    if (!read_pod(in, pset_n) || pset_n > 16384) return false;
    b.presets.resize(pset_n);
    for (auto& ps : b.presets)
        if (!read_str(in, ps.uri) || !read_str(in, ps.applies_to) ||
            !read_str(in, ps.label) || !read_str(in, ps.bank) || !read_str(in, ps.bundle_uri))
            return false;
    return !b.path.empty();
}

class World {
public:
    World(const char* bundle, const char* selected)
        : world(make_lilv_world()), helper_mode_(bundle != nullptr || selected != nullptr) {
        if (!world) return;
        const auto t0 = std::chrono::steady_clock::now();
        n_.init(world.get());
        if (helper_mode_) {
            if (bundle && *bundle) {
                lilv_world_load_specifications(world.get());
                lilv_world_load_plugin_classes(world.get());
                specs_loaded_ = true;
                lilv_world_load_bundle(world.get(), uri(bundle).get());
                loaded_bundles_.insert(bundle);
            } else {
                lilv_world_load_all(world.get());
                all_manifests_loaded_ = true;
                specs_loaded_ = true;
            }
            if (selected) {
                if (const auto* plugin = find_locked(selected)) {
                    auto d = describe_plugin(world.get(), n_, plugin);
                    if (!d.uri.empty()) {
                        bundle_index_[d.uri] = name(lilv_plugin_get_bundle_uri(plugin));
                        const auto key = d.uri;
                        auto ptr = std::make_unique<Lv2Plugin>(std::move(d));
                        catalog_.push_back(*ptr);
                        described_[key] = std::move(ptr);
                    }
                }
                index_loaded_ = true;
                full_catalog_loaded_ = true;
                rebuild_filtered_locked();
                return;
            }
            scan_remaining_on_caller_locked();
            return;
        }
        cache_file_ = lv2_cache_path();
    }

    ~World() { stop_warmup(); }

    void start_warmup() {
        if (helper_mode_) return;
        std::lock_guard lock(warmup_lifecycle_mutex_);
        if (warmup_started_) return;
        warmup_started_ = true;
        warmup_stop_.store(false, std::memory_order_release);
        warmup_running_.store(true, std::memory_order_release);
        warmup_thread_ = std::thread([this] { run_warmup(); });
    }

    void stop_warmup() {
        std::lock_guard lock(warmup_lifecycle_mutex_);
        warmup_stop_.store(true, std::memory_order_release);
        if (warmup_thread_.joinable()) warmup_thread_.join();
        warmup_running_.store(false, std::memory_order_release);
    }

    bool full_catalog_ready() const {
        std::lock_guard lock(mutex_);
        return full_catalog_loaded_;
    }

    const Lv2Plugin* lookup_plugin(const std::string& id) {
        std::lock_guard lock(mutex_);
        if (!world) return nullptr;
        ensure_cache_checked_locked();
        if (auto it = described_.find(id); it != described_.end()) return it->second.get();
        if (excluded_.count(id) || full_catalog_loaded_) return nullptr;
        if (bundle_index_.find(id) == bundle_index_.end()) ensure_index_locked();
        auto bit = bundle_index_.find(id);
        if (bit == bundle_index_.end()) return nullptr;
        const auto t0 = std::chrono::steady_clock::now();
        ensure_bundle_loaded_locked(bit->second);
        const auto* plugin = find_locked(id);
        if (!plugin) return nullptr;
        auto d = describe_plugin(world.get(), n_, plugin);
        if (d.uri.empty()) {
            excluded_.insert(id);
            return nullptr;
        }
        auto ptr = std::make_unique<Lv2Plugin>(std::move(d));
        const Lv2Plugin* result = ptr.get();
        described_[id] = std::move(ptr);
        if (timing_enabled()) {
            std::fprintf(stderr, "LV2 targeted describe %s: %.2f ms\n", id.c_str(), ms_since(t0));
        }
        return result;
    }

    std::string bundle_uri(const std::string& id) {
        std::lock_guard lock(mutex_);
        if (!world) return "";
        if (!helper_mode_) ensure_cache_checked_locked();
        if (auto it = bundle_index_.find(id); it != bundle_index_.end()) return it->second;
        if (!helper_mode_) ensure_index_locked();
        if (auto it = bundle_index_.find(id); it != bundle_index_.end()) return it->second;
        const auto* plugin = find_locked(id);
        return plugin ? name(lilv_plugin_get_bundle_uri(plugin)) : "";
    }

    LilvInstance* instantiate(const std::string& id, float rate, const LV2_Feature* const* features) {
        std::lock_guard lock(mutex_);
        if (!world) return nullptr;
        const auto* plugin = find_locked(id);
        if (!plugin) {
            if (!helper_mode_) {
                ensure_cache_checked_locked();
                if (bundle_index_.find(id) == bundle_index_.end()) ensure_index_locked();
                if (auto it = bundle_index_.find(id); it != bundle_index_.end())
                    ensure_bundle_loaded_locked(it->second);
            }
            plugin = find_locked(id);
        }
        return plugin ? lilv_plugin_instantiate(plugin, rate, features) : nullptr;
    }

    const std::vector<Lv2Plugin>& full_catalog() {
        wait_or_scan_full_catalog();
        std::lock_guard lock(mutex_);
        return catalog_;
    }

    const std::vector<Lv2Plugin>& instruments() {
        wait_or_scan_full_catalog();
        std::lock_guard lock(mutex_);
        return instruments_;
    }

    const std::vector<Lv2Plugin>& effects() {
        wait_or_scan_full_catalog();
        std::lock_guard lock(mutex_);
        return effects_;
    }

    std::string preset_bundle_uri(const std::string& preset_uri) {
        std::lock_guard lock(mutex_);
        if (auto it = preset_bundle_index_.find(preset_uri); it != preset_bundle_index_.end()) return it->second;
        return {};
    }

    std::unique_ptr<LilvState, decltype(&lilv_state_free)> load_preset_state(
        const std::string& preset_uri, LV2_URID_Map* map, const std::string& bundle_hint = {}) {
        std::lock_guard lock(mutex_);
        if (!world || preset_uri.empty() || !map) return {nullptr, lilv_state_free};
        std::string b_uri = bundle_hint;
        if (b_uri.empty()) {
            if (auto it = preset_bundle_index_.find(preset_uri); it != preset_bundle_index_.end())
                b_uri = it->second;
        }
        if (!b_uri.empty()) ensure_bundle_loaded_locked(b_uri);
        else if (!all_manifests_loaded_) ensure_index_locked();
        auto p_node = uri(preset_uri.c_str());
        if (!p_node) return {nullptr, lilv_state_free};
        lilv_world_load_resource(world.get(), p_node.get());
        return {lilv_state_new_from_world(world.get(), map, p_node.get()), lilv_state_free};
    }

private:
    Node uri(const char* value) const { return Node(lilv_new_uri(world.get(), value), lilv_node_free); }

    const LilvPlugin* find_locked(const std::string& id) const {
        if (!world) return nullptr;
        auto key = uri(id.c_str());
        return lilv_plugins_get_by_uri(lilv_world_get_all_plugins(world.get()), key.get());
    }

    void ensure_specs_loaded_locked() {
        if (specs_loaded_ || !world) return;
        lilv_world_load_specifications(world.get());
        lilv_world_load_plugin_classes(world.get());
        specs_loaded_ = true;
    }

    void ensure_bundle_loaded_locked(const std::string& b_uri) {
        if (all_manifests_loaded_ || b_uri.empty()) return;
        if (!loaded_bundles_.insert(b_uri).second) return;
        const auto t0 = std::chrono::steady_clock::now();
        ensure_specs_loaded_locked();
        lilv_world_load_bundle(world.get(), uri(b_uri.c_str()).get());
        if (timing_enabled()) {
            std::fprintf(stderr, "LV2 load_bundle %s: %.2f ms\n", b_uri.c_str(), ms_since(t0));
        }
    }

    void ensure_index_locked() {
        if (index_loaded_ || !world) return;
        const auto t0 = std::chrono::steady_clock::now();
        report_lv2_progress("Scanning LV2...", 0.08f);
        if (!all_manifests_loaded_) {
            lilv_world_load_all(world.get());
            all_manifests_loaded_ = true;
            specs_loaded_ = true;
        }
        const auto* plugins = lilv_world_get_all_plugins(world.get());
        LILV_FOREACH(plugins, i, plugins) {
            const auto* p = lilv_plugins_get(plugins, i);
            const auto u = name(lilv_plugin_get_uri(p));
            const auto b = name(lilv_plugin_get_bundle_uri(p));
            if (!u.empty() && !b.empty() && !bundle_index_.count(u)) bundle_index_[u] = b;
        }
        index_loaded_ = true;
        if (timing_enabled()) {
            std::fprintf(stderr, "LV2 manifest scan: %.2f ms (%zu plugins)\n", ms_since(t0), bundle_index_.size());
        }
    }

    void wait_or_scan_full_catalog() {
        while (warmup_running_.load(std::memory_order_acquire)) {
            const size_t total = warmup_total_.load(std::memory_order_acquire);
            const size_t done = warmup_done_.load(std::memory_order_acquire);
            if (total > 0) {
                report_lv2_progress("Scanning LV2... " + std::to_string(done) + "/" + std::to_string(total),
                                    0.10f + 0.85f * float(done) / float(total));
            } else {
                report_lv2_progress("Scanning LV2...", 0.50f);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        std::lock_guard lock(mutex_);
        ensure_cache_checked_locked();
        if (!full_catalog_loaded_) scan_remaining_on_caller_locked();
    }

    static std::string uri_fragment(const std::string& u) {
        const auto pos = u.find_last_of("#/");
        return pos == std::string::npos || pos + 1 >= u.size() ? u : u.substr(pos + 1);
    }

    static std::vector<CachedPreset> scan_presets_in_world(LilvWorld* w, const CachedNodes& nodes,
                                                           const std::string& bundle_uri,
                                                           std::unordered_set<std::string>& seen_presets) {
        std::vector<CachedPreset> found;
        auto presets = Nodes(lilv_world_find_nodes(w, nullptr, nodes.rdf_type.get(), nodes.pset_preset.get()),
                             lilv_nodes_free);
        if (!presets) return found;
        LILV_FOREACH(nodes, i, presets.get()) {
            const auto* p_node = lilv_nodes_get(presets.get(), i);
            const auto p_uri = name(p_node);
            if (p_uri.empty() || !seen_presets.insert(p_uri).second) continue;
            auto applies = Node(lilv_world_get(w, p_node, nodes.lv2_applies_to.get(), nullptr), lilv_node_free);
            const auto target = name(applies.get());
            if (target.empty()) continue;
            auto label_node = Node(lilv_world_get(w, p_node, nodes.rdfs_label.get(), nullptr), lilv_node_free);
            std::string label = name(label_node.get());
            if (label.empty()) {
                lilv_world_load_resource(w, p_node);
                label_node = Node(lilv_world_get(w, p_node, nodes.rdfs_label.get(), nullptr), lilv_node_free);
                label = name(label_node.get());
            }
            if (label.empty()) label = uri_fragment(p_uri);
            std::string bank;
            auto bank_node = Node(lilv_world_get(w, p_node, nodes.pset_bank.get(), nullptr), lilv_node_free);
            if (bank_node) {
                auto b_label = Node(lilv_world_get(w, bank_node.get(), nodes.rdfs_label.get(), nullptr), lilv_node_free);
                bank = name(b_label.get());
                if (bank.empty()) bank = uri_fragment(name(bank_node.get()));
            }
            found.push_back({p_uri, target, std::move(label), std::move(bank), bundle_uri});
        }
        return found;
    }

    static CachedBundle scan_single_bundle(LilvWorld* scratch, const CachedNodes& nodes,
                                           std::unordered_set<std::string>& seen_uris,
                                           std::unordered_set<std::string>& seen_presets,
                                           const DiskBundle& disk) {
        CachedBundle cb;
        cb.path = disk.path;
        cb.hash_lo = disk.hash_lo;
        cb.hash_hi = disk.hash_hi;
        auto b_node = Node(lilv_new_file_uri(scratch, nullptr, (disk.path + "/").c_str()), lilv_node_free);
        cb.bundle_uri = name(b_node.get());
        if (b_node) lilv_world_load_bundle(scratch, b_node.get());
        const auto* plugins = lilv_world_get_all_plugins(scratch);
        LILV_FOREACH(plugins, i, plugins) {
            const auto* p = lilv_plugins_get(plugins, i);
            const auto u = name(lilv_plugin_get_uri(p));
            if (u.empty() || !seen_uris.insert(u).second) continue;
            const auto b = name(lilv_plugin_get_bundle_uri(p));
            if (!b.empty()) cb.bundle_uri = b;
            cb.plugin_uris.push_back(u);
            auto d = describe_plugin(scratch, nodes, p);
            if (!d.uri.empty()) cb.plugins.push_back(std::move(d));
            else cb.excluded_uris.push_back(u);
        }
        cb.presets = scan_presets_in_world(scratch, nodes, cb.bundle_uri, seen_presets);
        cb.complete = true;
        return cb;
    }

    void merge_bundle_locked(CachedBundle cb) {
        const auto key = cb.path;
        for (const auto& u : cb.plugin_uris) {
            if (!cb.bundle_uri.empty()) bundle_index_.emplace(u, cb.bundle_uri);
        }
        for (const auto& u : cb.excluded_uris) {
            if (!described_.count(u)) excluded_.insert(u);
        }
        for (const auto& p : cb.plugins) {
            if (!described_.count(p.uri)) {
                described_[p.uri] = std::make_unique<Lv2Plugin>(p);
            }
        }
        cached_bundles_[key] = std::move(cb);
    }

    void ensure_cache_checked_locked() {
        if (cache_checked_ || helper_mode_) return;
        const auto t0 = std::chrono::steady_clock::now();
        disk_bundles_ = scan_disk_bundles();
        size_t reused = 0;
        const bool had_cache = load_incremental_cache_locked(reused);
        cache_checked_ = true;
        if (timing_enabled()) {
            std::fprintf(stderr, "LV2 cache check: %.2f ms (cache=%s, bundles=%zu, reused=%zu, dirty=%zu, full=%d, index=%zu, described=%zu)\n",
                ms_since(t0), had_cache ? "present" : "miss", disk_bundles_.size(), reused,
                dirty_bundles_.size(), full_catalog_loaded_ ? 1 : 0, bundle_index_.size(), described_.size());
        }
    }

    void run_warmup() {
        const auto t0 = std::chrono::steady_clock::now();
        std::vector<DiskBundle> todo;
        {
            std::lock_guard lock(mutex_);
            ensure_cache_checked_locked();
            todo = dirty_bundles_;
            warmup_total_.store(todo.size(), std::memory_order_release);
            warmup_done_.store(0, std::memory_order_release);
            if (todo.empty()) {
                warmup_running_.store(false, std::memory_order_release);
                return;
            }
        }
        auto scratch = make_lilv_world();
        if (!scratch) {
            warmup_running_.store(false, std::memory_order_release);
            return;
        }
        CachedNodes nodes;
        nodes.init(scratch.get());
        lilv_world_load_specifications(scratch.get());
        lilv_world_load_plugin_classes(scratch.get());
        std::unordered_set<std::string> seen_uris, seen_presets;
        size_t scanned = 0;
        for (const auto& disk : todo) {
            if (warmup_stop_.load(std::memory_order_acquire)) break;
            auto cb = scan_single_bundle(scratch.get(), nodes, seen_uris, seen_presets, disk);
            {
                std::lock_guard lock(mutex_);
                merge_bundle_locked(std::move(cb));
            }
            ++scanned;
            warmup_done_.store(scanned, std::memory_order_release);
        }
        {
            std::lock_guard lock(mutex_);
            if (scanned == todo.size()) {
                dirty_bundles_.clear();
                finish_full_catalog_locked();
            }
            save_cache_locked();
        }
        if (timing_enabled()) {
            std::fprintf(stderr, "LV2 background warmup: %.2f ms (scanned=%zu/%zu bundles, catalog=%zu)\n",
                ms_since(t0), scanned, todo.size(), catalog_.size());
        }
        warmup_running_.store(false, std::memory_order_release);
    }

    void scan_remaining_on_caller_locked() {
        const auto t0 = std::chrono::steady_clock::now();
        report_lv2_progress("Scanning LV2...", 0.05f);
        if (helper_mode_) {
            if (!all_manifests_loaded_) {
                lilv_world_load_all(world.get());
                all_manifests_loaded_ = true;
                specs_loaded_ = true;
            }
            const auto* plugins = lilv_world_get_all_plugins(world.get());
            LILV_FOREACH(plugins, i, plugins) {
                const auto* p = lilv_plugins_get(plugins, i);
                const auto u = name(lilv_plugin_get_uri(p));
                const auto b = name(lilv_plugin_get_bundle_uri(p));
                if (!u.empty() && !b.empty()) bundle_index_.emplace(u, b);
                if (u.empty() || described_.count(u) || excluded_.count(u)) continue;
                auto d = describe_plugin(world.get(), n_, p);
                if (!d.uri.empty()) {
                    const auto key = d.uri;
                    described_[key] = std::make_unique<Lv2Plugin>(std::move(d));
                } else excluded_.insert(u);
            }
            finish_full_catalog_locked();
            report_lv2_progress("Scanning LV2...", 1.0f);
            return;
        }
        std::vector<DiskBundle> remaining;
        for (const auto& disk : dirty_bundles_) {
            auto it = cached_bundles_.find(disk.path);
            if (it == cached_bundles_.end() || !it->second.complete) remaining.push_back(disk);
        }
        if (!remaining.empty()) {
            auto scratch = make_lilv_world();
            if (scratch) {
                CachedNodes nodes;
                nodes.init(scratch.get());
                lilv_world_load_specifications(scratch.get());
                lilv_world_load_plugin_classes(scratch.get());
                std::unordered_set<std::string> seen_uris, seen_presets;
                const size_t total = remaining.size();
                for (size_t i = 0; i < total; ++i) {
                    if ((i & 7u) == 0 && total > 0) {
                        report_lv2_progress("Scanning LV2... " + std::to_string(i) + "/" + std::to_string(total),
                                            0.10f + 0.85f * float(i) / float(total));
                    }
                    auto cb = scan_single_bundle(scratch.get(), nodes, seen_uris, seen_presets, remaining[i]);
                    merge_bundle_locked(std::move(cb));
                }
            }
        }
        dirty_bundles_.clear();
        finish_full_catalog_locked();
        report_lv2_progress("Scanning LV2...", 1.0f);
        save_cache_locked();
        if (timing_enabled()) {
            std::fprintf(stderr, "LV2 incremental full scan: %.2f ms (scanned=%zu bundles, catalog=%zu)\n",
                ms_since(t0), remaining.size(), catalog_.size());
        }
    }

    void finish_full_catalog_locked() {
        // Reconcile LV2_PATH precedence across all active bundles in disk_bundles_ order.
        preset_bundle_index_.clear();
        std::unordered_map<std::string, std::vector<Lv2Preset>> by_plugin;
        if (!helper_mode_) {
            bundle_index_.clear();
            excluded_.clear();
            std::unordered_set<std::string> active_uris, active_presets;
            for (const auto& disk : disk_bundles_) {
                auto it = cached_bundles_.find(disk.path);
                if (it == cached_bundles_.end()) continue;
                const auto& cb = it->second;
                for (const auto& u : cb.plugin_uris) {
                    if (!cb.bundle_uri.empty()) bundle_index_.emplace(u, cb.bundle_uri);
                }
                for (const auto& p : cb.plugins) {
                    if (active_uris.insert(p.uri).second) {
                        if (!described_.count(p.uri)) described_[p.uri] = std::make_unique<Lv2Plugin>(p);
                    }
                }
                for (const auto& u : cb.excluded_uris) {
                    if (!active_uris.count(u)) excluded_.insert(u);
                }
                for (const auto& ps : cb.presets) {
                    if (active_presets.insert(ps.uri).second) {
                        if (!ps.bundle_uri.empty()) preset_bundle_index_[ps.uri] = ps.bundle_uri;
                        by_plugin[ps.applies_to].push_back({ps.uri, ps.label, ps.bank});
                    }
                }
            }
            for (auto& kv : by_plugin) {
                std::sort(kv.second.begin(), kv.second.end(), [](const auto& a, const auto& b) {
                    if (a.bank != b.bank) return a.bank < b.bank;
                    return a.label != b.label ? a.label < b.label : a.uri < b.uri;
                });
            }
            catalog_.clear();
            catalog_.reserve(active_uris.size());
            for (const auto& u : active_uris) {
                if (auto it = described_.find(u); it != described_.end()) {
                    if (auto pit = by_plugin.find(u); pit != by_plugin.end()) it->second->presets = pit->second;
                    else it->second->presets.clear();
                    catalog_.push_back(*it->second);
                }
            }
        } else {
            std::unordered_set<std::string> seen_presets;
            for (const auto& ps : scan_presets_in_world(world.get(), n_, {}, seen_presets))
                by_plugin[ps.applies_to].push_back({ps.uri, ps.label, ps.bank});
            for (auto& kv : by_plugin) {
                std::sort(kv.second.begin(), kv.second.end(), [](const auto& a, const auto& b) {
                    if (a.bank != b.bank) return a.bank < b.bank;
                    return a.label != b.label ? a.label < b.label : a.uri < b.uri;
                });
            }
            catalog_.clear();
            catalog_.reserve(described_.size());
            for (const auto& kv : described_) {
                if (auto pit = by_plugin.find(kv.first); pit != by_plugin.end()) kv.second->presets = pit->second;
                else kv.second->presets.clear();
                catalog_.push_back(*kv.second);
            }
        }
        std::sort(catalog_.begin(), catalog_.end(), [](const auto& a, const auto& b) {
            return a.name != b.name ? a.name < b.name : a.uri < b.uri;
        });
        rebuild_filtered_locked();
        index_loaded_ = true;
        full_catalog_loaded_ = true;
    }

    void rebuild_filtered_locked() {
        instruments_.clear();
        effects_.clear();
        for (const auto& plugin : catalog_) {
            if (plugin.is_instrument) instruments_.push_back(plugin);
            if (plugin.is_effect) effects_.push_back(plugin);
        }
    }

    bool load_incremental_cache_locked(size_t& reused_out) {
        reused_out = 0;
        std::unordered_map<std::string, CachedBundle> on_disk_cache;
        bool had_cache = false;
        if (!cache_file_.empty()) {
            std::ifstream in(cache_file_, std::ios::binary);
            if (in) {
                char magic[8]{};
                uint32_t version = 0, count = 0;
                if (in.read(magic, sizeof magic) && std::memcmp(magic, kCacheMagic, sizeof magic) == 0 &&
                    read_pod(in, version) && version == kCacheVersion &&
                    read_pod(in, count) && count <= 16384) {
                    std::unordered_map<std::string, CachedBundle> parsed;
                    parsed.reserve(count);
                    bool ok = true;
                    for (uint32_t i = 0; i < count; ++i) {
                        CachedBundle cb;
                        if (!read_bundle(in, cb)) { ok = false; break; }
                        const auto key = cb.path;
                        parsed[key] = std::move(cb);
                    }
                    char trailer[8]{};
                    if (ok && in.read(trailer, sizeof trailer) &&
                        std::memcmp(trailer, kCacheTrailer, sizeof trailer) == 0) {
                        on_disk_cache = std::move(parsed);
                        had_cache = true;
                    }
                }
            }
        }
        // Match current disk bundles incrementally: keep unchanged bundles, drop removed ones, queue only dirty/new ones.
        dirty_bundles_.clear();
        for (const auto& disk : disk_bundles_) {
            auto it = on_disk_cache.find(disk.path);
            if (it != on_disk_cache.end() && it->second.complete &&
                it->second.hash_lo == disk.hash_lo && it->second.hash_hi == disk.hash_hi) {
                ++reused_out;
                merge_bundle_locked(std::move(it->second));
            } else {
                dirty_bundles_.push_back(disk);
            }
        }
        if (dirty_bundles_.empty()) {
            finish_full_catalog_locked();
            // If bundles were removed since the cache was saved, prune the cache file now.
            if (had_cache && on_disk_cache.size() != cached_bundles_.size()) save_cache_locked();
        }
        return had_cache;
    }

    void save_cache_locked() const {
        if (helper_mode_ || cache_file_.empty() || cached_bundles_.empty()) return;
        std::error_code ec;
        std::filesystem::create_directories(cache_file_.parent_path(), ec);
        if (ec) return;
        const auto tmp = std::filesystem::path(cache_file_.string() + ".tmp." + std::to_string(::getpid()));
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return;
        const uint32_t count = uint32_t(cached_bundles_.size());
        bool ok = bool(out.write(kCacheMagic, sizeof kCacheMagic)) &&
            write_pod(out, kCacheVersion) &&
            write_pod(out, count);
        for (const auto& kv : cached_bundles_) ok = ok && write_bundle(out, kv.second);
        ok = ok && bool(out.write(kCacheTrailer, sizeof kCacheTrailer));
        out.close();
        if (!ok || !out) {
            std::filesystem::remove(tmp, ec);
            return;
        }
        std::filesystem::rename(tmp, cache_file_, ec);
        if (ec) std::filesystem::remove(tmp, ec);
    }

    mutable std::mutex mutex_;
    std::mutex warmup_lifecycle_mutex_;
    std::thread warmup_thread_;
    bool warmup_started_ = false;
    std::atomic<bool> warmup_stop_{false};
    std::atomic<bool> warmup_running_{false};
    std::atomic<size_t> warmup_done_{0};
    std::atomic<size_t> warmup_total_{0};

    std::unique_ptr<LilvWorld, decltype(&lilv_world_free)> world;
    CachedNodes n_;
    bool helper_mode_ = false;
    bool cache_checked_ = false;
    bool specs_loaded_ = false;
    bool all_manifests_loaded_ = false;
    bool index_loaded_ = false;
    bool full_catalog_loaded_ = false;
    std::filesystem::path cache_file_;
    std::vector<DiskBundle> disk_bundles_;
    std::vector<DiskBundle> dirty_bundles_;
    std::unordered_map<std::string, CachedBundle> cached_bundles_;
    std::unordered_set<std::string> loaded_bundles_;
    std::unordered_map<std::string, std::string> bundle_index_;
    std::unordered_map<std::string, std::string> preset_bundle_index_;
    std::unordered_set<std::string> excluded_;
    std::unordered_map<std::string, std::unique_ptr<Lv2Plugin>> described_;
    std::vector<Lv2Plugin> catalog_;
    std::vector<Lv2Plugin> instruments_;
    std::vector<Lv2Plugin> effects_;
};
World& world(const char* bundle = nullptr, const char* selected = nullptr) {
    static World catalog(bundle, selected);
    return catalog;
}

bool probe_enabled = false;
std::mutex probe_health_mutex;
std::unordered_set<std::string> probe_verified_set;
std::unordered_set<std::string> probe_failed_set;

bool probe(const std::string& uri, std::string& error) {
    if (!probe_enabled) return true;
    {
        std::lock_guard lock(probe_health_mutex);
        if (probe_verified_set.count(uri)) return true;
    }
    const auto t0 = std::chrono::steady_clock::now();
    constexpr auto exe = "/proc/self/exe";
    const auto bundle = world().bundle_uri(uri);
    char* args[] = {const_cast<char*>(exe), const_cast<char*>("--lv2-probe"),
                    const_cast<char*>(uri.c_str()), const_cast<char*>(bundle.c_str()), nullptr};
    pid_t child = 0;
    if (posix_spawn(&child, exe, nullptr, nullptr, args, environ)) {
        error = "Could not start LV2 load probe";
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    for (;;) {
        int status = 0;
        const auto result = waitpid(child, &status, WNOHANG);
        if (result == child) {
            if (!WIFEXITED(status) || WEXITSTATUS(status)) {
                {
                    std::lock_guard lock(probe_health_mutex);
                    probe_failed_set.insert(uri);
                }
                error = "LV2 load probe failed";
                return false;
            }
            {
                std::lock_guard lock(probe_health_mutex);
                probe_failed_set.erase(uri);
                probe_verified_set.insert(uri);
            }
            if (timing_enabled()) {
                std::fprintf(stderr, "LV2 probe %s: %.2f ms\n", uri.c_str(), ms_since(t0));
            }
            return true;
        }
        if (result < 0 && errno != EINTR) { error = "Could not wait for LV2 probe"; return false; }
        if (std::chrono::steady_clock::now() >= deadline) {
            kill(child, SIGKILL);
            while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
            {
                std::lock_guard lock(probe_health_mutex);
                probe_failed_set.insert(uri);
            }
            error = "LV2 load probe timed out";
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

class Urids {
public:
    LV2_URID_Map map{this, [](void* ctx, const char* uri) {
        return static_cast<Urids*>(ctx)->id(uri);
    }};
    LV2_URID_Unmap unmap{this, [](void* ctx, LV2_URID id) {
        return static_cast<Urids*>(ctx)->uri(id);
    }};
    LV2_URID id(const char* uri) {
        if (auto i = find(uri)) return i;
        // Plugins normally create mappings during setup. Published entries are
        // immutable, so lookups of known URIs work in run and worker contexts.
        std::lock_guard lock(mutex_);
        if (auto i = find(uri)) return i;
        const unsigned at = count_.load(std::memory_order_relaxed);
        if (at == entries_.size() || std::strlen(uri) >= entries_[at].size()) return 0;
        std::strcpy(entries_[at].data(), uri);
        count_.store(at + 1, std::memory_order_release);
        return at + 1;
    }
    const char* uri(unsigned id) const {
        return id && id <= count_.load(std::memory_order_acquire) ? entries_[id - 1].data() : nullptr;
    }
private:
    unsigned find(const char* uri) const {
        const unsigned count = count_.load(std::memory_order_acquire);
        for (unsigned i = 0; i < count; ++i) if (!std::strcmp(uri, entries_[i].data())) return i + 1;
        return 0;
    }
    std::array<std::array<char, 512>, 512> entries_{};
    std::atomic<unsigned> count_{0};
    std::mutex mutex_;
};
Urids& urids() { static Urids table; return table; }

class WorkQueue {
public:
    bool push(uint32_t size, const void* data) {
        const auto write = write_.load(std::memory_order_relaxed);
        if (size > messages_[0].data.size() || write - read_.load(std::memory_order_acquire) == messages_.size())
            return false;
        auto& slot = messages_[write % messages_.size()];
        slot.size = size;
        if (size) std::memcpy(slot.data.data(), data, size);
        write_.store(write + 1, std::memory_order_release);
        return true;
    }
    template<typename Callback>
    bool pop(Callback callback) {
        const auto read = read_.load(std::memory_order_relaxed);
        if (read == write_.load(std::memory_order_acquire)) return false;
        const auto& msg = messages_[read % messages_.size()];
        callback(msg.size, msg.data.data());
        read_.store(read + 1, std::memory_order_release);
        return true;
    }
    bool empty() const { return read_.load(std::memory_order_acquire) == write_.load(std::memory_order_acquire); }
private:
    struct Slot { uint32_t size; alignas(8) std::array<uint8_t, 8192> data; };
    std::array<Slot, 16> messages_{};
    std::atomic<unsigned> read_{0}, write_{0};
};

struct Worker {
    const LV2_Worker_Interface* interface = nullptr;
    LV2_Handle instance = nullptr;
    LV2_Worker_Schedule schedule{this, [](void* context, uint32_t size, const void* data) {
        auto& w = *static_cast<Worker*>(context);
        if (w.closing.load(std::memory_order_acquire)) return LV2_WORKER_ERR_UNKNOWN;
        if (w.requests.push(size, data)) return LV2_WORKER_SUCCESS;
        ++w.overflow;
        return LV2_WORKER_ERR_NO_SPACE;
    }};
    WorkQueue requests, responses;
    std::atomic<bool> closing{false};
    std::atomic<unsigned> overflow{0};
    std::thread thread;

    void start() {
        thread = std::thread([this] {
            do {
                const bool worked = requests.pop([this](uint32_t size, const void* data) {
                    interface->work(instance, [](void* context, uint32_t n, const void* bytes) {
                        auto& w = *static_cast<Worker*>(context);
                        if (w.responses.push(n, bytes)) return LV2_WORKER_SUCCESS;
                        ++w.overflow;
                        return LV2_WORKER_ERR_NO_SPACE;
                    }, this, size, data);
                });
                if (!worked) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            } while (!closing.load(std::memory_order_acquire) || !requests.empty());
        });
    }
    void end_run() {
        if (interface->work_response) {
            // Bound delivery even when processing a response schedules additional work.
            for (int i = 0; i < 16 && responses.pop([this](uint32_t size, const void* data) {
                interface->work_response(instance, size, data);
            }); ++i) {}
        }
        if (interface->end_run) interface->end_run(instance);
    }
    void stop() {
        closing.store(true, std::memory_order_release);
        if (thread.joinable()) thread.join();
    }
    ~Worker() { stop(); }
};
enum class Request { Block, Effect, Save, Restore, File, Preset };
struct PluginRequest {
    Request kind = Request::Block;
    Lv2Position time;
    std::array<float, max_ports> controls{};
    std::array<std::array<uint8_t, 3>, 1024> midi{};
    std::array<float, PHRASE_BLOCK> left{}, right{};
    uint32_t notes = 0;
    char path[4096]{};
};
struct PluginReply {
    bool ok = false;
    unsigned overflows = 0;
    std::array<float, PHRASE_BLOCK> left{}, right{};
};
template<typename T>
bool packet_send(int fd, const T& packet) {
    return send(fd, &packet, sizeof(T), MSG_DONTWAIT | MSG_NOSIGNAL) == sizeof(T);
}
template<typename T>
bool packet_read(int fd, T& packet, int timeout = -1) {
    pollfd ready{fd, POLLIN, 0};
    if (poll(&ready, 1, timeout) != 1 || !(ready.revents & POLLIN)) return false;
    return recv(fd, &packet, sizeof(T), MSG_DONTWAIT) == sizeof(T);
}

// Private exchange file between a spawned DSP process and its host. It lives
// in a mode-0700 directory and is used only for stopped state operations.
bool exchange_state(const std::filesystem::path& path, Lv2State& state, bool write) {
    auto fd = std::fstream(path, std::ios::binary | (write ? std::ios::out | std::ios::trunc : std::ios::in));
    if (!fd) return false;
    auto number = [&](uint32_t& value) {
        if (write) fd.write(reinterpret_cast<const char*>(&value), sizeof value);
        else fd.read(reinterpret_cast<char*>(&value), sizeof value);
        return bool(fd);
    };
    auto bytes = [&](auto& buffer, size_t maximum) {
        uint32_t size = buffer.size();
        if (!number(size) || size > maximum) return false;
        if (write) fd.write(reinterpret_cast<const char*>(buffer.data()), size);
        else {
            buffer.resize(size);
            fd.read(reinterpret_cast<char*>(buffer.data()), size);
        }
        return bool(fd);
    };
    uint32_t properties = state.properties.size(), assets = state.assets.size();
    if (!number(properties) || !number(assets) || properties > 1024 || assets > 32) return false;
    state.properties.resize(properties);
    state.assets.resize(assets);
    size_t property_bytes = 0, asset_bytes = 0;
    for (auto& item : state.properties) {
        if (!bytes(item.key, 255) || !bytes(item.type, 255) || !number(item.flags) ||
            !bytes(item.bytes, lv2_state_max - property_bytes)) return false;
        property_bytes += item.bytes.size();
    }
    for (auto& item : state.assets) {
        if (!bytes(item.name, 100) || !bytes(item.bytes, lv2_asset_max - asset_bytes)) return false;
        asset_bytes += item.bytes.size();
    }
    fd.close();
    return bool(fd);
}

class SequenceReservation {
public:
    bool acquire(unsigned bytes) {
        auto used = live_.load(std::memory_order_relaxed);
        while (bytes <= max_live_sequence_storage - used) {
            if (live_.compare_exchange_weak(used, used + bytes, std::memory_order_relaxed)) {
                bytes_ = bytes;
                return true;
            }
        }
        return false;
    }
    ~SequenceReservation() { live_.fetch_sub(bytes_, std::memory_order_relaxed); }

private:
    inline static std::atomic<unsigned> live_{0};
    unsigned bytes_ = 0;
};

class Isolated {
public:
    PluginRequest command;
    PluginReply reply;
    bool offline = false;
    unsigned misses = 0;
    std::filesystem::path directory;

    bool open(const std::string& uri) {
        auto temp = (std::filesystem::temp_directory_path() / "0lab-dsp-XXXXXX").string();
        if (!::mkdtemp(temp.data())) return false;
        directory = temp;
        int ends[2];
        if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, ends)) return false;
        fd_ = ends[0];
        int child_fd = 3;
        while (child_fd == ends[0] || child_fd == ends[1]) ++child_fd;
        posix_spawn_file_actions_t actions;
        int result = posix_spawn_file_actions_init(&actions);
        if (!result) {
            result = posix_spawn_file_actions_adddup2(&actions, ends[1], child_fd);
            if (!result) {
                constexpr auto exe = "/proc/self/exe";
                const auto fd_arg = std::to_string(child_fd);
                const auto bundle = world().bundle_uri(uri);
                char* args[] = {const_cast<char*>(exe), const_cast<char*>("--lv2-isolated"),
                    const_cast<char*>(uri.c_str()), const_cast<char*>(fd_arg.c_str()),
                    const_cast<char*>(directory.c_str()), const_cast<char*>(bundle.c_str()), nullptr};
                result = posix_spawn(&child_, exe, &actions, nullptr, args, environ);
            }
            posix_spawn_file_actions_destroy(&actions);
        }
        close(ends[1]);
        return !result && packet_read(fd_, reply, 3000) && reply.ok;
    }
    bool call(Request kind, int deadline) {
        if (offline) return false;
        command.kind = kind;
        if (!packet_send(fd_, command) || !packet_read(fd_, reply, deadline)) {
            offline = true;
            ++misses;
            return false;
        }
        return reply.ok;
    }
    ~Isolated() {
        if (fd_ >= 0) close(fd_);
        if (child_ > 0) {
            int status = 0;
            bool exited = false;
            for (int i = 0; i < 100; ++i) {
                const auto result = waitpid(child_, &status, WNOHANG);
                if (result == child_ || (result < 0 && errno == ECHILD)) { exited = true; break; }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            if (!exited) {
                kill(child_, SIGKILL);
                while (waitpid(child_, &status, 0) < 0 && errno == EINTR) {}
            }
        }
        std::error_code error;
        if (!directory.empty()) std::filesystem::remove_all(directory, error);
    }
private:
    int fd_ = -1;
    pid_t child_ = 0;
};

}

struct Lv2Instance::Impl {
    explicit Impl(const Lv2Plugin& info) : info(info) {}
    ~Impl() {
        if (worker) worker->stop();
        if (active) lilv_instance_deactivate(instance.get());
#ifdef ZEROACID_DEVICE_AUDIO_RESIDENCY
        residency.reset();
#endif
        instance.reset();
        std::error_code ec;
        if (!asset_dir.empty()) std::filesystem::remove_all(asset_dir, ec);
    }

    struct PortStorage {
        float control = 0;
        std::vector<float> audio;
        std::vector<uint64_t> sequence;
    };
    const Lv2Plugin& info;
    // The parent also reserves the storage owned by each isolated DSP process.
    SequenceReservation sequence_reservation;
    std::unique_ptr<Isolated> isolated;
    std::unique_ptr<LilvInstance, decltype(&lilv_instance_free)> instance{nullptr, lilv_instance_free};
#ifdef ZEROACID_DEVICE_AUDIO_RESIDENCY
    platform::AudioResidency residency;
#endif
    std::unique_ptr<Worker> worker;
    std::vector<PortStorage> storage;
    std::vector<unsigned> controls, inputs, outputs;
    std::array<std::array<uint8_t, 3>, 1024> midi{};
    std::bitset<128> held;
    unsigned midi_count = 0, overflow = 0;
    bool midi_lost = false, active = false;
    int32_t block = PHRASE_BLOCK, sequence = default_sequence_bytes;
    float rate = sample_rate;
    LV2_Atom_Forge forge{};
    std::array<LV2_Options_Option, 6> options{};
    std::array<LV2_Feature, 7> features{};
    std::array<const LV2_Feature*, 8> feature_ptrs{};
    const LV2_State_Interface* state = nullptr;
    std::filesystem::path asset_dir;
    std::string sample_request;
    bool file_selected = false;
    LV2_URID midi_id = 0, sample_id = 0, position_id = 0, frame_id = 0, speed_id = 0,
             bpm_id = 0, beat_id = 0, bar_id = 0, bar_beat_id = 0, beat_unit_id = 0, beats_per_bar_id = 0,
             patch_set_id = 0, patch_property_id = 0, patch_value_id = 0;

    bool prepare(std::string& error) {
        auto& ids = urids();
        lv2_atom_forge_init(&forge, &ids.map);
        midi_id = ids.id(LV2_MIDI__MidiEvent);
        position_id = ids.id(LV2_TIME__Position);
        frame_id = ids.id(LV2_TIME__frame);
        speed_id = ids.id(LV2_TIME__speed);
        bpm_id = ids.id(LV2_TIME__beatsPerMinute);
        beat_id = ids.id(LV2_TIME__beat);
        bar_id = ids.id(LV2_TIME__bar);
        bar_beat_id = ids.id(LV2_TIME__barBeat);
        beat_unit_id = ids.id(LV2_TIME__beatUnit);
        beats_per_bar_id = ids.id(LV2_TIME__beatsPerBar);
        patch_set_id = ids.id(LV2_PATCH__Set);
        patch_property_id = ids.id(LV2_PATCH__property);
        patch_value_id = ids.id(LV2_PATCH__value);
        if (!info.file_property.empty()) sample_id = ids.id(info.file_property.c_str());

        // sequenceSize lets the plug-in size buffers for copying incoming events.
        for (const auto& port : info.ports)
            if (port.type == Lv2PortType::SequenceIn) sequence = std::max(sequence, int32_t(port.sequence_bytes));
        for (unsigned i = 0; i < 5; ++i) {
            options[i] = {LV2_OPTIONS_INSTANCE, 0, ids.id(option_keys[i]), sizeof(int32_t),
                i == 4 ? forge.Float : forge.Int, i == 4 ? static_cast<const void*>(&rate) :
                i == 3 ? static_cast<const void*>(&sequence) : static_cast<const void*>(&block)};
        }
        if (info.worker) worker = std::make_unique<Worker>();
        features = {{{LV2_URID__map, &ids.map}, {LV2_URID__unmap, &ids.unmap},
            {LV2_OPTIONS__options, options.data()}, {LV2_BUF_SIZE__boundedBlockLength, nullptr},
            {LV2_BUF_SIZE__fixedBlockLength, nullptr}, {LV2_BUF_SIZE__powerOf2BlockLength, nullptr},
            {LV2_WORKER__schedule, worker ? &worker->schedule : nullptr}}};
        for (unsigned i = 0; i < features.size() - !worker; ++i) feature_ptrs[i] = &features[i];

        const auto t_inst = std::chrono::steady_clock::now();
        instance.reset(world().instantiate(info.uri, rate, feature_ptrs.data()));
        if (!instance) { error = "Could not instantiate " + info.name; return false; }
#ifdef ZEROACID_DEVICE_AUDIO_RESIDENCY
        if (info.uri == "https://github.com/areichow/bark-ep#lv2")
            residency.acquire("Bark EP", lilv_instance_get_descriptor(instance.get()));
#endif
        if (timing_enabled()) {
            std::fprintf(stderr, "LV2 instantiate %s: %.2f ms\n", info.uri.c_str(), ms_since(t_inst));
        }
        if (worker) {
            worker->interface = static_cast<const LV2_Worker_Interface*>(lilv_instance_get_extension_data(instance.get(), LV2_WORKER__interface));
            worker->instance = lilv_instance_get_handle(instance.get());
            if (!worker->interface || !worker->interface->work) { error = "Missing LV2 worker implementation"; return false; }
        }
        state = static_cast<const LV2_State_Interface*>(lilv_instance_get_extension_data(instance.get(), LV2_STATE__interface));

        storage.resize(info.ports.size());
        for (unsigned i = 0; i < storage.size(); ++i) {
            auto& data = storage[i];
            void* buffer = nullptr;
            switch (info.ports[i].type) {
                case Lv2PortType::AudioIn:
                case Lv2PortType::AudioOut:
                    (info.ports[i].type == Lv2PortType::AudioIn ? inputs : outputs).push_back(i);
                    data.audio.resize(PHRASE_BLOCK);
                    buffer = data.audio.data();
                    break;
                case Lv2PortType::ControlIn:
                    data.control = info.parameters[controls.size()].initial;
                    controls.push_back(i);
                    [[fallthrough]];
                case Lv2PortType::ControlOut: buffer = &data.control; break;
                case Lv2PortType::SequenceIn:
                case Lv2PortType::SequenceOut:
                    data.sequence.resize(info.ports[i].sequence_bytes / sizeof(uint64_t));
                    buffer = data.sequence.data();
                    break;
                case Lv2PortType::Optional: break;
            }
            lilv_instance_connect_port(instance.get(), i, buffer);
        }
        if (worker) worker->start();
        lilv_instance_activate(instance.get());
        active = true;
        return true;
    }

    void send(uint8_t status, int pitch, int value) {
        if (midi_lost || midi_count == midi.size()) { midi_lost = true; ++overflow; return; }
        midi[midi_count++] = {status, uint8_t(pitch), uint8_t(value)};
    }

    void fill_sequence(unsigned index, const Lv2Position& time) {
        auto& buf = storage[index].sequence;
        const auto& port = info.ports[index];
        lv2_atom_forge_set_buffer(&forge, reinterpret_cast<uint8_t*>(buf.data()), port.sequence_bytes);
        LV2_Atom_Forge_Frame seq;
        lv2_atom_forge_sequence_head(&forge, &seq, 0);
        if (port.time) {
            LV2_Atom_Forge_Frame object;
            lv2_atom_forge_frame_time(&forge, 0);
            lv2_atom_forge_object(&forge, &object, 0, position_id);
            lv2_atom_forge_key(&forge, frame_id);
            lv2_atom_forge_long(&forge, time.frame);
            lv2_atom_forge_key(&forge, speed_id);
            lv2_atom_forge_float(&forge, time.playing ? 1 : 0);
            lv2_atom_forge_key(&forge, bpm_id);
            lv2_atom_forge_float(&forge, time.bpm);
            lv2_atom_forge_key(&forge, beat_id);
            lv2_atom_forge_double(&forge, time.beat);
            lv2_atom_forge_key(&forge, bar_id);
            lv2_atom_forge_long(&forge, int64_t(time.beat / 4));
            lv2_atom_forge_key(&forge, bar_beat_id);
            lv2_atom_forge_float(&forge, std::fmod(time.beat, 4.0));
            lv2_atom_forge_key(&forge, beat_unit_id);
            lv2_atom_forge_int(&forge, 4);
            lv2_atom_forge_key(&forge, beats_per_bar_id);
            lv2_atom_forge_float(&forge, 4);
            lv2_atom_forge_pop(&forge, &object);
        }
        if (port.patch && !sample_request.empty()) {
            LV2_Atom_Forge_Frame object;
            lv2_atom_forge_frame_time(&forge, 0);
            lv2_atom_forge_object(&forge, &object, 0, patch_set_id);
            lv2_atom_forge_key(&forge, patch_property_id);
            lv2_atom_forge_urid(&forge, sample_id);
            lv2_atom_forge_key(&forge, patch_value_id);
            lv2_atom_forge_path(&forge, sample_request.c_str(), sample_request.size());
            lv2_atom_forge_pop(&forge, &object);
        }
        if (port.midi) for (unsigned i = 0; i < midi_count; ++i) {
            lv2_atom_forge_frame_time(&forge, 0);
            lv2_atom_forge_atom(&forge, 3, midi_id);
            lv2_atom_forge_write(&forge, midi[i].data(), 3);
        }
        lv2_atom_forge_pop(&forge, &seq);
    }

    void run(float* left, float* right, const Lv2Position& time) {
        if (midi_lost) {
            midi_count = 0;
            midi_lost = false;
            for (int p = 0; p < 128; ++p) send(0x80, p, 0);
        }
        for (unsigned i = 0; i < storage.size(); ++i) {
            if (info.ports[i].type == Lv2PortType::SequenceIn) fill_sequence(i, time);
            if (info.ports[i].type == Lv2PortType::SequenceOut) {
                auto& atom = *reinterpret_cast<LV2_Atom*>(storage[i].sequence.data());
                atom.type = forge.Chunk;
                atom.size = info.ports[i].sequence_bytes - sizeof(LV2_Atom);
            }
        }
        midi_count = 0;
        sample_request.clear();
        lilv_instance_run(instance.get(), PHRASE_BLOCK);
        if (worker) worker->end_run();
        const auto& l = storage[outputs.front()].audio;
        const auto& r = storage[outputs.back()].audio;
        for (unsigned i = 0; i < PHRASE_BLOCK; ++i) {
            left[i] = std::isfinite(l[i]) ? l[i] : 0;
            right[i] = std::isfinite(r[i]) ? r[i] : 0;
        }
    }

    void run_effect(float* left, float* right, const Lv2Position& time) {
        auto& first = storage[inputs.front()].audio;
        if (inputs.size() == 1) {
            for (unsigned i = 0; i < PHRASE_BLOCK; ++i) first[i] = 0.5f * left[i] + 0.5f * right[i];
        } else {
            std::copy_n(left, PHRASE_BLOCK, first.begin());
            std::copy_n(right, PHRASE_BLOCK, storage[inputs.back()].audio.begin());
        }
        run(left, right, time);
    }

    struct StateContext {
        Impl& host;
        Lv2State& data;
        bool failed = false;
        size_t property_bytes = 0, asset_bytes = 0;
        LV2_State_Map_Path paths{this, abstract_path, absolute_path};
        LV2_State_Free_Path free_path{nullptr, [](void*, char* s) { std::free(s); }};
        LV2_Feature map_feature{LV2_STATE__mapPath, &paths};
        LV2_Feature free_feature{LV2_STATE__freePath, &free_path};
        std::array<const LV2_Feature*, 3> features{&map_feature, &free_feature, nullptr};

        static char* abstract_path(void* handle, const char* path) {
            auto& ctx = *static_cast<StateContext*>(handle);
            try {
                if (!path || !*path) return ::strdup("");
                std::error_code ec;
                const auto size = std::filesystem::file_size(path, ec);
                if (ec || !size || size > lv2_asset_max - ctx.asset_bytes) {
                    ctx.failed = true;
                    return nullptr;
                }
                Lv2Asset asset;
                asset.name = "sample-" + std::to_string(ctx.data.assets.size()) + ".wav";
                asset.bytes.resize(size);
                std::ifstream input(path, std::ios::binary);
                if (!input.read(reinterpret_cast<char*>(asset.bytes.data()), size)) {
                    ctx.failed = true;
                    return nullptr;
                }
                ctx.asset_bytes += size;
                ctx.data.assets.push_back(std::move(asset));
                return ::strdup(ctx.data.assets.back().name.c_str());
            } catch (...) {
                ctx.failed = true;
                return nullptr;
            }
        }

        static char* absolute_path(void* handle, const char* path) {
            auto& ctx = *static_cast<StateContext*>(handle);
            try {
                if (!path || !*path) return ::strdup("");
                for (const auto& asset : ctx.data.assets) if (asset.name == path)
                    return ::strdup((ctx.host.asset_dir / asset.name).c_str());
            } catch (...) {}
            ctx.failed = true;
            return nullptr;
        }

        static LV2_State_Status store(void* handle, uint32_t key, const void* data, size_t size, uint32_t type, uint32_t flags) {
            auto& ctx = *static_cast<StateContext*>(handle);
            try {
                const auto* key_uri = urids().uri(key);
                const auto* type_uri = urids().uri(type);
                if (!key_uri || !type_uri || !size || size > lv2_state_max - ctx.property_bytes) {
                    ctx.failed = true;
                    return LV2_STATE_ERR_NO_SPACE;
                }
                const auto* bytes = static_cast<const uint8_t*>(data);
                if (type == ctx.host.forge.Path) {
                    if (std::memchr(bytes, 0, size) != bytes + size - 1) {
                        ctx.failed = true;
                        return LV2_STATE_ERR_BAD_TYPE;
                    }
                    auto asset = std::find_if(ctx.data.assets.begin(), ctx.data.assets.end(), [&](const auto& item) {
                        return item.name == reinterpret_cast<const char*>(bytes);
                    });
                    if (bytes[0] && asset == ctx.data.assets.end()) {
                        ctx.failed = true;
                        return LV2_STATE_ERR_NO_FEATURE;
                    }
                } else if ((flags & (LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE)) !=
                           (LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE)) {
                    ctx.failed = true;
                    return LV2_STATE_ERR_BAD_FLAGS;
                }
                ctx.data.properties.push_back({key_uri, type_uri, flags, {bytes, bytes + size}});
                ctx.property_bytes += size;
                return LV2_STATE_SUCCESS;
            } catch (...) {
                ctx.failed = true;
                return LV2_STATE_ERR_NO_SPACE;
            }
        }

        static const void* retrieve(void* handle, uint32_t key, size_t* size, uint32_t* type, uint32_t* flags) {
            auto& ctx = *static_cast<StateContext*>(handle);
            const char* uri = urids().uri(key);
            if (!uri) return nullptr;
            for (const auto& p : ctx.data.properties) if (p.key == uri) {
                if (size) *size = p.bytes.size();
                if (type) *type = urids().id(p.type.c_str());
                if (flags) *flags = p.flags;
                return p.bytes.data();
            }
            return nullptr;
        }
    };

    bool restore(Lv2State& saved, std::string& error) {
        if (saved.properties.empty() && saved.assets.empty()) return true;
        if (!state || !state->restore) { error = "Plugin no longer supports saved state"; return false; }
        StateContext ctx{*this, saved};
        if (!saved.assets.empty()) {
            auto pattern = (std::filesystem::temp_directory_path() / "0lab-lv2-XXXXXX").string();
            if (asset_dir.empty()) {
                if (!::mkdtemp(pattern.data())) { error = "Cannot prepare LV2 asset directory"; return false; }
                asset_dir = pattern;
            }
            for (size_t i = 0; i < saved.assets.size(); ++i) {
                const auto& asset = saved.assets[i];
                if (asset.name != "sample-" + std::to_string(i) + ".wav" || asset.bytes.empty() ||
                    asset.bytes.size() > lv2_asset_max - ctx.asset_bytes) {
                    error = "Invalid or missing project asset";
                    return false;
                }
                ctx.asset_bytes += asset.bytes.size();
                std::ofstream file(asset_dir / asset.name, std::ios::binary | std::ios::trunc);
                file.write(reinterpret_cast<const char*>(asset.bytes.data()), asset.bytes.size());
                file.close();
                if (!file) { error = "Could not restore project asset"; return false; }
            }
        }
        for (const auto& p : saved.properties) if (p.type == LV2_ATOM__Path) {
            if (p.bytes.empty() || std::memchr(p.bytes.data(), 0, p.bytes.size()) != p.bytes.data() + p.bytes.size() - 1 ||
                (p.bytes.front() && std::none_of(saved.assets.begin(), saved.assets.end(), [&](const auto& a) {
                    return a.name == reinterpret_cast<const char*>(p.bytes.data());
                }))) { error = "Missing project asset"; return false; }
        }
        if (state->restore(lilv_instance_get_handle(instance.get()), StateContext::retrieve, &ctx, 0, ctx.features.data()) ||
            ctx.failed) { error = "LV2 state restoration failed"; return false; }
        return true;
    }
};

Lv2Instance::Lv2Instance(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Lv2Instance::~Lv2Instance() = default;
const Lv2Plugin& Lv2Instance::plugin() const { return impl_->info; }
void Lv2Instance::control(unsigned index, float value) {
    if (impl_->isolated) {
        if (index < impl_->info.parameters.size())
            impl_->isolated->command.controls[index] = impl_->info.parameters[index].clamp(value);
        return;
    }
    if (index < impl_->controls.size()) impl_->storage[impl_->controls[index]].control = impl_->info.parameters[index].clamp(value);
}
void Lv2Instance::note(int pitch, int velocity) {
    if (pitch < 0 || pitch >= 128 || velocity < 0 || velocity >= 128) return;
    impl_->held[pitch] = velocity != 0;
    impl_->send(velocity ? 0x90 : 0x80, pitch, velocity);
}
void Lv2Instance::cc(int controller, int value) {
    if (controller >= 0 && controller < 120 && value >= 0 && value < 128)
        impl_->send(0xb0, controller, value);
}
void Lv2Instance::all_notes_off() {
    for (int i = 0; i < 128; ++i) if (impl_->held[i]) note(i, 0);
}
void Lv2Instance::run(float* left, float* right, const Lv2Position& time) {
    auto* remote = impl_->isolated.get();
    if (!remote) { impl_->run(left, right, time); return; }
    if (impl_->midi_lost) {
        impl_->midi_count = 0;
        impl_->midi_lost = false;
        for (int p = 0; p < 128; ++p) impl_->send(0x80, p, 0);
    }
    remote->command.time = time;
    remote->command.notes = impl_->midi_count;
    std::copy_n(impl_->midi.begin(), impl_->midi_count, remote->command.midi.begin());
    impl_->midi_count = 0;
    if (remote->call(Request::Block, 20)) {
        std::copy(remote->reply.left.begin(), remote->reply.left.end(), left);
        std::copy(remote->reply.right.begin(), remote->reply.right.end(), right);
    } else {
        std::fill_n(left, PHRASE_BLOCK, 0);
        std::fill_n(right, PHRASE_BLOCK, 0);
    }
}
void Lv2Instance::run_effect(float* left, float* right, const Lv2Position& time) {
    if (!plugin().is_effect) return;
    auto* remote = impl_->isolated.get();
    if (!remote) { impl_->run_effect(left, right, time); return; }
    remote->command.time = time;
    std::copy_n(left, PHRASE_BLOCK, remote->command.left.begin());
    std::copy_n(right, PHRASE_BLOCK, remote->command.right.begin());
    if (remote->call(Request::Effect, 20)) {
        std::copy(remote->reply.left.begin(), remote->reply.left.end(), left);
        std::copy(remote->reply.right.begin(), remote->reply.right.end(), right);
    }
}
unsigned Lv2Instance::overflows() const {
    return impl_->overflow + (impl_->worker ? impl_->worker->overflow.load() : 0) +
        (impl_->isolated ? impl_->isolated->misses + impl_->isolated->reply.overflows : 0);
}
bool Lv2Instance::failed() const { return impl_->isolated && impl_->isolated->offline; }
bool Lv2Instance::sample(const std::filesystem::path& path, std::string& error) {
    error.clear();
    if (impl_->isolated) {
        const auto name = path.string();
        if (name.size() >= sizeof impl_->isolated->command.path) { error = "Sample path too long"; return false; }
        std::strcpy(impl_->isolated->command.path, name.c_str());
        if (impl_->isolated->call(Request::File, 3000)) return true;
        error = "Isolated LV2 sample load failed";
        return false;
    }
    if (!impl_->sample_id) { error = "Plugin has no writable file property"; return false; }
    std::error_code ec;
    const auto file = std::filesystem::canonical(path, ec);
    const auto size = ec ? 0 : std::filesystem::file_size(file, ec);
    if (ec || !size || size > lv2_asset_max || file.native().size() >= 4096 ||
        !std::filesystem::is_regular_file(file, ec)) {
        error = "Sample must be a readable file of at most 8 MiB";
        return false;
    }
    impl_->sample_request = file.string();
    impl_->file_selected = true;
    return true;
}
bool Lv2Instance::save(Lv2State& output, std::string& error) {
    return save_state(output, error, false);
}

bool Lv2Instance::save_instrument_state(Lv2State& output, std::string& error) {
    return save_state(output, error, true);
}

bool Lv2Instance::save_effect_state(Lv2State& output, std::string& error) {
    if (!impl_->info.is_effect || impl_->isolated) {
        error = "FX state capture unavailable";
        return false;
    }
    // LV2 State permits save during run. Effect saves avoid reading the
    // render-owned sample request used by the instrument path.
    return save_state(output, error, true);
}

bool Lv2Instance::save_state(Lv2State& output, std::string& error, bool concurrent) {
    error.clear();
    auto& host = *impl_;
    if (host.isolated) {
        Lv2State prepared;
        if (host.isolated->call(Request::Save, 3000) &&
            exchange_state(host.isolated->directory / "state", prepared, false)) {
            output = std::move(prepared);
            return true;
        }
        error = "Isolated LV2 state save failed";
        return false;
    }
    if (!host.state || !host.state->save) return true;
    if ((!concurrent && !host.sample_request.empty()) || (host.worker && (!host.worker->requests.empty() || !host.worker->responses.empty()))) {
        error = "LV2 work pending. Retry when ready.";
        return false;
    }
    Lv2State prepared;
    Impl::StateContext ctx{host, prepared};
    const auto status = host.state->save(lilv_instance_get_handle(host.instance.get()), Impl::StateContext::store,
        &ctx, LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE, ctx.features.data());
    // samplv1 1.3.1 returns an error before storing any state if no sample
    // has been selected. Its control ports still define a valid blank track.
    const bool empty_sampler = host.info.uri == "http://samplv1.sourceforge.net/lv2" &&
        status == LV2_STATE_ERR_UNKNOWN && !host.file_selected && prepared.properties.empty();
    if ((status && !empty_sampler) || ctx.failed) {
        error = "LV2 state or sample could not be saved";
        return false;
    }
    output = std::move(prepared);
    return true;
}
bool Lv2Instance::restore(const Lv2State& input, std::string& error) {
    error.clear();
    try {
        auto copy = input;
        if (!copy.properties.empty() || !copy.assets.empty()) {
            report_lv2_progress("Restoring state...", 0.85f);
        }
        const auto t0 = std::chrono::steady_clock::now();
        if (impl_->isolated) {
            if (copy.properties.empty() && copy.assets.empty()) return true;
            if (exchange_state(impl_->isolated->directory / "state", copy, true) &&
                impl_->isolated->call(Request::Restore, 3000)) {
                if (timing_enabled()) {
                    std::fprintf(stderr, "LV2 restore %s (isolated): %.2f ms\n", impl_->info.uri.c_str(), ms_since(t0));
                }
                return true;
            }
            error = "Isolated LV2 state restoration failed";
            return false;
        }
        if (!impl_->restore(copy, error)) return false;
        impl_->file_selected = !copy.assets.empty();
        if (timing_enabled() && (!copy.properties.empty() || !copy.assets.empty())) {
            std::fprintf(stderr, "LV2 restore %s: %.2f ms (props=%zu, assets=%zu)\n",
                impl_->info.uri.c_str(), ms_since(t0), copy.properties.size(), copy.assets.size());
        }
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

bool Lv2Instance::apply_preset(const std::string& preset_uri,
                               std::vector<std::pair<std::string, float>>& controls,
                               Lv2State& state, std::string& error,
                               const std::string& bundle_hint) {
    error.clear();
    controls.clear();
    state = {};
    if (preset_uri.empty()) return true;
    auto& host = *impl_;
    if (host.isolated) {
        const std::string bundle = bundle_hint.empty() ? world().preset_bundle_uri(preset_uri) : bundle_hint;
        const std::string spec = preset_uri + "\n" + bundle;
        if (spec.size() >= sizeof host.isolated->command.path) {
            error = "LV2 preset URI too long";
            return false;
        }
        std::strcpy(host.isolated->command.path, spec.c_str());
        if (!host.isolated->call(Request::Preset, 3000) ||
            !exchange_state(host.isolated->directory / "state", state, false)) {
            error = "Isolated LV2 preset load failed";
            return false;
        }
        std::ifstream cf(host.isolated->directory / "preset_controls", std::ios::binary);
        uint32_t n = 0;
        if (cf && read_pod(cf, n) && n <= max_ports) {
            for (uint32_t i = 0; i < n; ++i) {
                std::string sym;
                float val = 0;
                if (!read_str(cf, sym, 255) || !read_pod(cf, val)) break;
                controls.emplace_back(sym, val);
                for (unsigned p = 0; p < host.info.parameters.size(); ++p) {
                    if (host.info.parameters[p].symbol == sym) {
                        host.isolated->command.controls[p] = host.info.parameters[p].clamp(val);
                        break;
                    }
                }
            }
        }
        return true;
    }
    auto st = world().load_preset_state(preset_uri, &urids().map, bundle_hint);
    if (!st) {
        error = "LV2 preset could not be loaded";
        return false;
    }
    struct PortCtx {
        Impl* host;
        std::vector<std::pair<std::string, float>>* controls;
    } pctx{&host, &controls};
    auto set_port = [](const char* symbol, void* user, const void* value, uint32_t size, uint32_t type) {
        if (!symbol || !value) return;
        auto* ctx = static_cast<PortCtx*>(user);
        auto* h = ctx->host;
        float decoded = 0;
        if (type == h->forge.Float && size == sizeof(float)) std::memcpy(&decoded, value, sizeof decoded);
        else if (type == h->forge.Double && size == sizeof(double)) {
            double d = 0;
            std::memcpy(&d, value, sizeof d);
            decoded = float(d);
        } else if ((type == h->forge.Int || type == h->forge.Bool) && size == sizeof(int32_t)) {
            int32_t i = 0;
            std::memcpy(&i, value, sizeof i);
            decoded = float(i);
        } else if (type == h->forge.Long && size == sizeof(int64_t)) {
            int64_t l = 0;
            std::memcpy(&l, value, sizeof l);
            decoded = float(l);
        } else return;
        for (unsigned idx = 0; idx < h->info.parameters.size(); ++idx) {
            if (h->info.parameters[idx].symbol == symbol) {
                const float clamped = h->info.parameters[idx].clamp(decoded);
                if (idx < h->controls.size()) h->storage[h->controls[idx]].control = clamped;
                ctx->controls->emplace_back(symbol, clamped);
                break;
            }
        }
    };
    lilv_state_restore(st.get(), host.instance.get(), set_port, &pctx, LV2_STATE_IS_POD, host.feature_ptrs.data());
    if (host.worker) {
        for (int i = 0; i < 16 && (!host.worker->requests.empty() || !host.worker->responses.empty()); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            host.worker->end_run();
        }
    }
    std::string save_err;
    if (!save(state, save_err)) {
        // Port-only presets remain valid even if state capture returns empty/unsupported.
        state = {};
    }
    return true;
}

static int run_lv2_isolated(const char* uri, int socket, const char* directory) {
    std::string error;
    auto plugin = make_lv2(uri, error);
    PluginRequest request;
    PluginReply reply;
    if (!plugin) {
        std::fprintf(stderr, "Isolated LV2 plug-in: %s\n", error.c_str());
        return 1;
    }
    const auto count = plugin->plugin().parameters.size();
    // Generate the initial table before accepting notes from the song.
    for (int i = 0; i < 32; ++i) {
        plugin->run(reply.left.data(), reply.right.data(), {});
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    reply.ok = true;
    if (!packet_send(socket, reply)) return 1;
    const auto path = std::filesystem::path(directory) / "state";
    while (packet_read(socket, request)) {
        reply.ok = true;
        switch (request.kind) {
            case Request::Effect:
                for (unsigned i = 0; i < count; ++i) plugin->control(i, request.controls[i]);
                reply.left = request.left;
                reply.right = request.right;
                plugin->run_effect(reply.left.data(), reply.right.data(), request.time);
                break;
            case Request::Block:
                for (unsigned i = 0; i < count; ++i) plugin->control(i, request.controls[i]);
                for (unsigned i = 0; i < std::min<unsigned>(request.notes, request.midi.size()); ++i) {
                    const auto& note = request.midi[i];
                    if (note[0] == 0xb0) plugin->cc(note[1], note[2]);
                    else plugin->note(note[1], note[2]);
                }
                plugin->run(reply.left.data(), reply.right.data(), request.time);
                break;
            case Request::Save: {
                Lv2State state;
                reply.ok = plugin->save(state, error) && exchange_state(path, state, true);
                break;
            }
            case Request::Restore: {
                Lv2State state;
                reply.ok = exchange_state(path, state, false) && plugin->restore(state, error);
                break;
            }
            case Request::File:
                request.path[sizeof request.path - 1] = 0;
                reply.ok = plugin->sample(request.path, error);
                break;
            case Request::Preset: {
                request.path[sizeof request.path - 1] = 0;
                std::string spec(request.path);
                const auto nl = spec.find('\n');
                const std::string p_uri = nl == std::string::npos ? spec : spec.substr(0, nl);
                const std::string b_uri = nl == std::string::npos ? "" : spec.substr(nl + 1);
                std::vector<std::pair<std::string, float>> controls;
                Lv2State state;
                reply.ok = plugin->apply_preset(p_uri, controls, state, error, b_uri) &&
                           exchange_state(path, state, true);
                if (reply.ok) {
                    std::ofstream cf(std::filesystem::path(directory) / "preset_controls",
                                     std::ios::binary | std::ios::trunc);
                    const uint32_t n = uint32_t(controls.size());
                    reply.ok = bool(cf) && write_pod(cf, n);
                    for (const auto& kv : controls)
                        reply.ok = reply.ok && write_str(cf, kv.first) && write_pod(cf, kv.second);
                }
                break;
            }
        }
        reply.overflows = plugin->overflows();
        if (!packet_send(socket, reply)) break;
    }
    return 0;
}
Lv2ProbeHealth lv2_probe_health(const std::string& uri) {
    std::lock_guard lock(probe_health_mutex);
    if (probe_verified_set.count(uri)) return Lv2ProbeHealth::Verified;
    if (probe_failed_set.count(uri)) return Lv2ProbeHealth::Failed;
    return Lv2ProbeHealth::Unchecked;
}
void enable_lv2_probe() { probe_enabled = true; }
void start_lv2_background_warmup() { world().start_warmup(); }
void stop_lv2_background_warmup() { world().stop_warmup(); }
bool lv2_catalog_ready() { return world().full_catalog_ready(); }
const std::vector<Lv2Plugin>& lv2_catalog() { return world().full_catalog(); }
const std::vector<Lv2Plugin>& lv2_instruments() { return world().instruments(); }
const std::vector<Lv2Plugin>& lv2_effects() { return world().effects(); }
const Lv2Plugin* lv2_plugin(const std::string& uri) { return world().lookup_plugin(uri); }
std::unique_ptr<Lv2Instance> make_lv2(const std::string& uri, std::string& error, bool isolate) {
    error.clear();
    try {
        const auto* info = lv2_plugin(uri);
        if (!info) { error = "Missing LV2 plugin " + uri; return nullptr; }
        if (!info->unavailable.empty()) { error = info->unavailable; return nullptr; }
        report_lv2_progress("Loading " + info->name + "...", 0.50f);
        // Some DSP libraries lazily construct a Qt application even without
        // a native plugin window. Keep that application off the display.
        if (!std::getenv("QT_QPA_PLATFORM")) setenv("QT_QPA_PLATFORM", "offscreen", 0);
        auto impl = std::make_unique<Lv2Instance::Impl>(*info);
        if (!impl->sequence_reservation.acquire(info->sequence_storage)) {
            error = "LV2 sequence memory budget full";
            return nullptr;
        }
        // padthv1 1.3.1 uses a process-global wavetable scheduler and
        // releasing one instance can invalidate another instance's work.
        if (isolate || (probe_enabled && uri == "http://padthv1.sourceforge.net/lv2")) {
            impl->isolated = std::make_unique<Isolated>();
            if (!impl->isolated->open(uri)) { error = "Isolated LV2 plugin could not start"; return nullptr; }
            for (unsigned i = 0; i < info->parameters.size(); ++i)
                impl->isolated->command.controls[i] = info->parameters[i].initial;
        } else if (!probe(uri, error) || !impl->prepare(error)) return nullptr;
        return std::unique_ptr<Lv2Instance>(new Lv2Instance(std::move(impl)));
    } catch (const std::exception& e) {
        error = e.what();
        return nullptr;
    }
}
}
#else
namespace instrument {
struct Lv2Instance::Impl {};
Lv2Instance::~Lv2Instance() = default;
const Lv2Plugin& Lv2Instance::plugin() const { static const Lv2Plugin unavailable; return unavailable; }
void Lv2Instance::control(unsigned, float) {}
void Lv2Instance::note(int, int) {}
void Lv2Instance::cc(int, int) {}
void Lv2Instance::all_notes_off() {}
void Lv2Instance::run(float*, float*, const Lv2Position&) {}
void Lv2Instance::run_effect(float*, float*, const Lv2Position&) {}
bool Lv2Instance::save(Lv2State&, std::string&) { return false; }
bool Lv2Instance::save_instrument_state(Lv2State&, std::string&) { return false; }
bool Lv2Instance::save_effect_state(Lv2State&, std::string&) { return false; }
bool Lv2Instance::restore(const Lv2State&, std::string&) { return false; }
bool Lv2Instance::apply_preset(const std::string&, std::vector<std::pair<std::string, float>>&, Lv2State&, std::string&, const std::string&) { return false; }
bool Lv2Instance::sample(const std::filesystem::path&, std::string&) { return false; }
unsigned Lv2Instance::overflows() const { return 0; }
bool Lv2Instance::failed() const { return true; }
static int run_lv2_isolated(const char*, int, const char*) { return 1; }
Lv2ProbeHealth lv2_probe_health(const std::string&) { return Lv2ProbeHealth::Unchecked; }
void enable_lv2_probe() {}
void start_lv2_background_warmup() {}
void stop_lv2_background_warmup() {}
bool lv2_catalog_ready() { return true; }
const std::vector<Lv2Plugin>& lv2_catalog() { static const std::vector<Lv2Plugin> empty; return empty; }
const std::vector<Lv2Plugin>& lv2_instruments() { static const std::vector<Lv2Plugin> empty; return empty; }
const std::vector<Lv2Plugin>& lv2_effects() { static const std::vector<Lv2Plugin> empty; return empty; }
const Lv2Plugin* lv2_plugin(const std::string&) { return nullptr; }
std::unique_ptr<Lv2Instance> make_lv2(const std::string&, std::string& error, bool) {
    error = "LV2 hosting is unavailable in this build";
    return nullptr;
}
}
#endif

namespace instrument {
int run_lv2_helper(int argc, char** argv) {
    const bool probe = (argc == 3 || argc == 4) && std::strcmp(argv[1], "--lv2-probe") == 0;
    const bool isolated = (argc == 5 || argc == 6) && std::strcmp(argv[1], "--lv2-isolated") == 0;
    if (!probe && !isolated) return -1;
#if ZEROACID_LV2
    const auto* bundle = argc == (probe ? 4 : 6) ? argv[argc - 1] : nullptr;
    // Helpers initialize their own Lilv world before calling make_lv2.
    world(bundle, argv[2]);
#endif
    if (isolated) return run_lv2_isolated(argv[2], std::atoi(argv[3]), argv[4]);
    std::string error;
    if (make_lv2(argv[2], error)) return 0;
    std::fprintf(stderr, "LV2 load probe: %s\n", error.c_str());
    return 1;
}
}
