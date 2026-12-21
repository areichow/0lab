#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Unit test for WP 5.13a per-core /proc/stat parsing, CpuLoadTracker delta math,
# unavailable handling, and DeviceStatusMonitor independent CPU polling cadence.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/0lab-wp513a-cpu-XXXXXX")
trap 'rm -rf "$tmp"' EXIT

cat > "$tmp/test_cpu.cpp" <<'EOF'
#include "device_status.h"

#include <cassert>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

using namespace platform;

int main(int argc, char** argv) {
    assert(argc == 2);
    const std::string stat_file = argv[1];

    // 1. /proc/stat parsing: multi-core, extra cores ignored, guest fields ignored, malformed rejected.
    {
        CpuStatSnapshot snap{};
        const char* sample =
            "cpu  1000 100 200 3000 50 10 20 0 99 11\n"
            "cpu0 100 0 50 850 0 0 0 0 500 500\n"
            "cpu1 200 50 50 700\n"
            "cpu2 10 20 30 40 50 60 70 80\n"
            "cpu3 0 0 0 1000 0 0 0 0\n"
            "cpu4 999 999 999 999\n"
            "cpu10 999 999 999 999\n"
            "intr 12345\n";
        assert(parse_proc_stat_text(sample, snap));
        for (int i = 0; i < 4; ++i) assert(snap.cores[i].valid);
        assert(snap.cores[0].total == 1000 && snap.cores[0].idle == 850);
        assert(snap.cores[1].total == 1000 && snap.cores[1].idle == 700);
        assert(snap.cores[2].total == 360 && snap.cores[2].idle == 90);
        assert(snap.cores[3].total == 1000 && snap.cores[3].idle == 1000);

        // Missing cores (only cpu0 and cpu2 present).
        CpuStatSnapshot partial{};
        assert(parse_proc_stat_text("cpu0 10 0 10 80\ncpu2 20 0 0 80\n", partial));
        assert(partial.cores[0].valid && !partial.cores[1].valid &&
               partial.cores[2].valid && !partial.cores[3].valid);

        // Malformed / empty input returns false and marks all invalid.
        CpuStatSnapshot bad{};
        assert(!parse_proc_stat_text("cpu0 abc def\ncpu1 1 2\n", bad));
        for (int i = 0; i < 4; ++i) assert(!bad.cores[i].valid);
    }

    // 2. CpuLoadTracker: first sample unavailable, delta percentages, zero-delta retention,
    //    iowait counted as idle, missing core -> unavailable, large 64-bit counters.
    {
        CpuLoadTracker tracker;
        CpuStatSnapshot s1{};
        assert(parse_proc_stat_text(
            "cpu0 100 0 0 900 0 0 0 0\n"
            "cpu1 100 0 0 900 0 0 0 0\n"
            "cpu2 100 0 0 900 0 0 0 0\n"
            "cpu3 100 0 0 900 0 0 0 0\n", s1));
        auto p1 = tracker.update(s1);
        // First sample must be unavailable (-1), never 0%.
        for (int i = 0; i < 4; ++i) assert(p1[i] == -1);

        // Second sample:
        // cpu0: +0 busy, +100 idle => 0%
        // cpu1: +100 busy, +0 idle => 100%
        // cpu2: +50 busy, +30 idle + 20 iowait => 50%
        // cpu3: +75 busy, +25 idle => 75%
        CpuStatSnapshot s2{};
        assert(parse_proc_stat_text(
            "cpu0 100 0 0 1000 0 0 0 0\n"
            "cpu1 200 0 0 900 0 0 0 0\n"
            "cpu2 150 0 0 930 20 0 0 0\n"
            "cpu3 175 0 0 925 0 0 0 0\n", s2));
        auto p2 = tracker.update(s2);
        assert(p2[0] == 0);
        assert(p2[1] == 100);
        assert(p2[2] == 50);
        assert(p2[3] == 75);

        // Third sample identical (zero total delta): retain previous values.
        auto p3 = tracker.update(s2);
        assert(p3 == p2);

        // Fourth sample missing cpu2: cpu2 becomes -1, others update.
        CpuStatSnapshot s4{};
        assert(parse_proc_stat_text(
            "cpu0 145 0 0 1055 0 0 0 0\n"
            "cpu1 230 0 0 970 0 0 0 0\n"
            "cpu3 185 0 0 1015 0 0 0 0\n", s4));
        auto p4 = tracker.update(s4);
        assert(p4[0] == 45);
        assert(p4[1] == 30);
        assert(p4[2] == -1);
        assert(p4[3] == 10);

        // Large 64-bit counters (no overflow).
        CpuLoadTracker big;
        CpuStatSnapshot b1{}, b2{};
        b1.cores[0] = {true, 100000000000000000ULL, 50000000000000000ULL};
        b2.cores[0] = {true, 100000000000001000ULL, 50000000000000200ULL};
        assert(big.update(b1)[0] == -1);
        assert(big.update(b2)[0] == 80);
    }

    // 3. DeviceStatusMonitor independent background CPU polling cadence + override file.
    {
        {
            std::ofstream out(stat_file);
            out << "cpu0 100 0 0 900 0 0 0 0\n"
                << "cpu1 100 0 0 900 0 0 0 0\n"
                << "cpu2 100 0 0 900 0 0 0 0\n"
                << "cpu3 100 0 0 900 0 0 0 0\n";
        }
        setenv("LAB_CPU_STAT_FILE", stat_file.c_str(), 1);
        setenv("LAB_CPU_POLL_MS", "60", 1);
        setenv("LAB_BATTERY_POLL_MS", "6000", 1);

        // Battery cadence is 6000ms, CPU cadence is 60ms.
        DeviceStatusMonitor monitor(6000, 60);
        std::this_thread::sleep_for(std::chrono::milliseconds(90));
        // Before any counter advance (only identical samples), cpu_core_percent remains -1.
        const auto initial = monitor.snapshot();
        for (int i = 0; i < 4; ++i) assert(initial.cpu_core_percent[i] == -1);

        // Advance counters in the fixture; background thread must pick it up at ~60ms cadence.
        {
            std::ofstream out(stat_file);
            out << "cpu0 145 0 0 955 0 0 0 0\n"
                << "cpu1 130 0 0 970 0 0 0 0\n"
                << "cpu2 180 0 0 920 0 0 0 0\n"
                << "cpu3 110 0 0 990 0 0 0 0\n";
        }
        bool updated = false;
        for (int i = 0; i < 30; ++i) {
            const auto s = monitor.snapshot();
            if (s.cpu_core_percent == std::array<int32_t, 4>{45, 30, 80, 10}) {
                updated = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
        }
        assert(updated);

        // Removing the fixture file transitions cleanly back to unavailable (-1).
        std::filesystem::remove(stat_file);
        bool cleared = false;
        for (int i = 0; i < 30; ++i) {
            const auto s = monitor.snapshot();
            if (s.cpu_core_percent == std::array<int32_t, 4>{-1, -1, -1, -1}) {
                cleared = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
        }
        assert(cleared);
    }

    std::cout << "WP 5.13a per-core CPU sampler unit tests passed\n";
    return 0;
}
EOF

g++ -std=c++17 -O2 -Wall -Wextra -DUSE_DESKTOP=1 \
    -I"$root/src/platform" \
    "$root/src/platform/device_status.cpp" \
    "$tmp/test_cpu.cpp" \
    -pthread -o "$tmp/test_cpu"

"$tmp/test_cpu" "$tmp/proc_stat.fixture"
