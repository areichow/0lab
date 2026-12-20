// SPDX-License-Identifier: MIT
#include "audio_residency.h"

#if defined(__linux__) && !USE_DESKTOP
#include <link.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <map>
#include <mutex>

namespace {

constexpr rlim_t budget = 16 * 1024 * 1024;
bool enabled = false;

struct Range {
    uintptr_t first = 0, end = 0;
    size_t size() const { return end - first; }
    void* address() const { return reinterpret_cast<void*>(first); }
};

struct Module {
    const void* address;
    size_t page;
    std::array<Range, 8> ranges{};
    size_t count = 0;
    bool overflow = false;
};

int find_ranges(dl_phdr_info* info, size_t, void* context) {
    auto& module = *static_cast<Module*>(context);
    const auto address = reinterpret_cast<uintptr_t>(module.address);
    if (!address && *info->dlpi_name) return 0;
    bool found = !address;
    for (size_t i = 0; !found && i < info->dlpi_phnum; ++i) {
        const auto& ph = info->dlpi_phdr[i];
        const auto first = info->dlpi_addr + ph.p_vaddr;
        found = ph.p_type == PT_LOAD && address >= first && address - first < ph.p_memsz;
    }
    if (!found) return 0;

    for (size_t i = 0; i < info->dlpi_phnum; ++i) {
        const auto& ph = info->dlpi_phdr[i];
        if (ph.p_type != PT_LOAD || (ph.p_flags & (PF_R | PF_W)) != PF_R || !ph.p_filesz) continue;
        const auto start = info->dlpi_addr + ph.p_vaddr;
        const auto first = start - start % module.page;
        const auto end = (start + ph.p_filesz + module.page - 1) / module.page * module.page;
        if (module.count == module.ranges.size()) {
            module.overflow = true;
            break;
        }
        module.ranges[module.count++] = {first, end};
    }
    return 1;
}

struct LockedModule {
    std::array<Range, 8> ranges{};
    size_t count = 0;
    unsigned users = 1;
    ~LockedModule() {
        for (size_t i = 0; i < count; ++i)
            munlock(ranges[i].address(), ranges[i].size());
    }
};

std::mutex mutex;
std::map<const void*, LockedModule> modules;

bool resident(Range range, size_t page) {
    std::array<unsigned char, 256> status{};
    for (; range.first < range.end; range.first += page * status.size()) {
        const auto bytes = std::min(range.size(), page * status.size());
        if (mincore(range.address(), bytes, status.data()) != 0) return false;
        if (std::any_of(status.begin(), status.begin() + bytes / page,
                        [](unsigned char flags) { return !(flags & 1); })) return false;
    }
    return true;
}
} // namespace
#endif

namespace platform {

AudioResidency::~AudioResidency() { reset(); }

void AudioResidency::prepare_launch() {
#if defined(__linux__) && !USE_DESKTOP
    const char* request = std::getenv("ZEROACID_AUDIO_RESIDENCY");
    if (!request || std::strcmp(request, "1") != 0) return;
    rlimit limit{};
    if (getrlimit(RLIMIT_MEMLOCK, &limit) == 0) {
        limit.rlim_cur = limit.rlim_max = std::min(limit.rlim_max, budget);
        if (setrlimit(RLIMIT_MEMLOCK, &limit) == 0) {
            enabled = true;
            std::fprintf(stderr, "Audio residency limit: %llu KiB\n",
                         static_cast<unsigned long long>(limit.rlim_cur / 1024));
            acquire("0lab executable", nullptr);
            return;
        }
    }
    std::fprintf(stderr, "Audio residency unavailable: set launch limit: %s\n", std::strerror(errno));
#endif
}

void AudioResidency::acquire(const char* label, const void* module_address) {
#if defined(__linux__) && !USE_DESKTOP
    if (!enabled || module_) return;
    const auto page = sysconf(_SC_PAGESIZE);
    if (page <= 0) {
        std::fprintf(stderr, "Audio residency %s: page size unavailable\n", label);
        return;
    }
    Module module{module_address, static_cast<size_t>(page)};
    dl_iterate_phdr(find_ranges, &module);
    if (module.overflow || !module.count) {
        std::fprintf(stderr, "Audio residency %s: read-only ELF segments unavailable\n", label);
        return;
    }
    std::sort(module.ranges.begin(), module.ranges.begin() + module.count,
              [](Range a, Range b) { return a.first < b.first; });
    // Adjacent ELF segments can share a page. Lock and count that page once.
    size_t merged = 0;
    for (size_t i = 0; i < module.count; ++i) {
        const auto range = module.ranges[i];
        if (merged && range.first <= module.ranges[merged - 1].end)
            module.ranges[merged - 1].end = std::max(module.ranges[merged - 1].end, range.end);
        else module.ranges[merged++] = range;
    }
    size_t bytes = 0;
    for (size_t i = 0; i < merged; ++i) bytes += module.ranges[i].size();
    if (bytes > budget) {
        std::fprintf(stderr, "Audio residency %s: %zu KiB exceeds launch budget\n", label, bytes / 1024);
        return;
    }
    const auto identity = module.ranges.front().address();
    try {
        std::lock_guard lock(mutex);
        auto [it, inserted] = modules.try_emplace(identity);
        auto& entry = it->second;
        if (inserted) {
            for (size_t i = 0; i < merged; ++i) {
                const auto range = module.ranges[i];
                // Linux mlock populates pages synchronously. mincore verifies coverage.
                if (mlock(range.address(), range.size()) != 0) {
                    std::fprintf(stderr, "Audio residency %s: mlock failed: %s\n", label, std::strerror(errno));
                    modules.erase(it);
                    return;
                }
                entry.ranges[entry.count++] = range;
                if (!resident(range, module.page)) {
                    std::fprintf(stderr, "Audio residency %s: mincore coverage check failed\n", label);
                    modules.erase(it);
                    return;
                }
            }
            std::fprintf(stderr, "Audio residency %s: %zu/%zu pages locked and resident (%zu KiB)\n",
                         label, bytes / module.page, bytes / module.page, bytes / 1024);
        } else ++entry.users;
        module_ = identity;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Audio residency %s: %s\n", label, error.what());
    }
#else
    (void)label;
    (void)module_address;
#endif
}

void AudioResidency::reset() {
#if defined(__linux__) && !USE_DESKTOP
    if (!module_) return;
    std::lock_guard lock(mutex);
    const auto it = modules.find(module_);
    if (--it->second.users == 0) modules.erase(it);
    module_ = nullptr;
#endif
}

} // namespace platform
