#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
root="$(cd -- "$(dirname -- "$0")/.." && pwd)"
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT

cat > "$scratch/module.cpp" <<'CPP'
extern "C" const unsigned marker[4096] = {1};
CPP
${CXX:-c++} -std=c++17 -shared -fPIC "$scratch/module.cpp" -o "$scratch/module.so"

cat > "$scratch/runner.cpp" <<'CPP'
#include "src/platform/audio_residency.h"
#include <cassert>
#include <dlfcn.h>
#include <fstream>
#include <string>
#include <sys/resource.h>

unsigned locked_kib() {
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line))
        if (line.rfind("VmLck:", 0) == 0) return std::stoul(line.substr(6));
    assert(false);
    return 0;
}

int main(int argc, char** argv) {
    assert(argc == 3);
    const auto initial = locked_kib();
    const bool expect_lock = std::string(argv[2]) == "lock";
    platform::AudioResidency app;
    app.prepare_launch();
    const auto app_locked = locked_kib();
    assert(expect_lock ? app_locked > initial : app_locked == initial);
    rlimit limit{};
    assert(getrlimit(RLIMIT_MEMLOCK, &limit) == 0);
    assert(limit.rlim_cur == limit.rlim_max && limit.rlim_max <= 16 * 1024 * 1024);

    void* module = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    assert(module);
    const void* symbol = dlsym(module, "marker");
    assert(symbol);
    platform::AudioResidency first, second;
    first.acquire("fixture", symbol);
    const auto total = locked_kib();
    assert(expect_lock ? total > app_locked : total == initial);
    second.acquire("fixture", symbol);
    assert(locked_kib() == total);
    first.reset();
    assert(locked_kib() == total);
    second.reset();
    assert(locked_kib() == app_locked);
    dlclose(module);
    app.reset();
    assert(locked_kib() == initial);
}
CPP
${CXX:-c++} -std=c++17 -pthread -DUSE_DESKTOP=0 -I"$root" "$scratch/runner.cpp" \
    "$root/src/platform/audio_residency.cpp" -ldl -o "$scratch/runner"
ZEROACID_AUDIO_RESIDENCY=1 "$scratch/runner" "$scratch/module.so" lock
ZEROACID_AUDIO_RESIDENCY=1 prlimit --memlock=0:0 "$scratch/runner" "$scratch/module.so" deny 2>"$scratch/denied.log"
rg -q 'Audio residency 0lab executable: mlock failed:' "$scratch/denied.log"
rg -q 'Audio residency fixture: mlock failed:' "$scratch/denied.log"
echo "Audio residency limit, shared ownership, release, and lock denial passed"
