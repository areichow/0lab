#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Unit test for OD-5.7 battery override parsing, hysteresis/charging state machine,
# unavailable-readout handling, and non-blocking DeviceStatusMonitor polling.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/0lab-battery-XXXXXX")
trap 'rm -rf "$tmp"' EXIT

cat > "$tmp/test_battery.cpp" <<'EOF'
#include "device_status.h"

#include <cassert>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

using namespace platform;

int main(int argc, char** argv) {
    assert(argc == 2);
    const std::string override_file = argv[1];

    // 1. Override parsing tests.
    {
        DeviceStatus ds{};
        assert(parse_battery_override("15", ds));
        assert(ds.battery_present && !ds.battery_charging && ds.battery_percent == 15);

        assert(parse_battery_override("15,charging", ds));
        assert(ds.battery_present && ds.battery_charging && ds.battery_percent == 15);

        assert(parse_battery_override("85+", ds));
        assert(ds.battery_present && ds.battery_charging && ds.battery_percent == 85);

        assert(parse_battery_override("0 discharging", ds));
        assert(ds.battery_present && !ds.battery_charging && ds.battery_percent == 0);

        assert(parse_battery_override("none", ds));
        assert(!ds.battery_present && !ds.battery_charging && ds.battery_percent == -1);

        assert(parse_battery_override("--", ds));
        assert(!ds.battery_present && !ds.battery_charging && ds.battery_percent == -1);

        assert(!parse_battery_override("invalid_value", ds));
    }

    // 2. Hysteresis, charging suppression, unplug re-arm, and unavailable handling.
    {
        BatteryAlertState alert{};

        // Unavailable battery must never trigger false 0% warning.
        DeviceStatus unavailable{};
        unavailable.battery_present = false;
        unavailable.battery_percent = -1;
        assert(!alert.update(unavailable));
        assert(!alert.low_active);

        // Normal discharging above threshold.
        DeviceStatus ds{};
        ds.battery_present = true;
        ds.battery_charging = false;
        ds.battery_percent = 50;
        assert(!alert.update(ds));
        assert(!alert.low_active);

        // Dropping to <= 15% triggers once and sets low_active.
        ds.battery_percent = 15;
        assert(alert.update(ds));
        assert(alert.low_active);

        // Remaining <= 15% keeps indicator prominent without re-firing toast.
        ds.battery_percent = 12;
        assert(!alert.update(ds));
        assert(alert.low_active);

        // Rising to 19% (below 20% hysteresis) clears low_active but does NOT re-arm.
        ds.battery_percent = 19;
        assert(!alert.update(ds));
        assert(!alert.low_active);

        ds.battery_percent = 15;
        assert(!alert.update(ds));
        assert(alert.low_active);

        // Rising to >= 20% re-arms the warning.
        ds.battery_percent = 20;
        assert(!alert.update(ds));
        assert(!alert.low_active);

        ds.battery_percent = 15;
        assert(alert.update(ds));
        assert(alert.low_active);

        // Charging suppresses warning immediately.
        ds.battery_charging = true;
        ds.battery_percent = 12;
        assert(!alert.update(ds));
        assert(!alert.low_active);

        // Unplug/discharge cycle re-arms and fires if still <= 15%.
        ds.battery_charging = false;
        ds.battery_percent = 12;
        assert(alert.update(ds));
        assert(alert.low_active);

        // Unavailable again clears low_active without false alert.
        assert(!alert.update(unavailable));
        assert(!alert.low_active);
    }

    // 3. Non-blocking DeviceStatusMonitor background polling with dynamic override file.
    {
        {
            std::ofstream out(override_file);
            out << "64 discharging\n";
        }
        setenv("LAB_BATTERY_OVERRIDE_FILE", override_file.c_str(), 1);
        setenv("LAB_BATTERY_POLL_MS", "100", 1);

        DeviceStatusMonitor monitor(100);
        auto wait_for = [&](auto pred) {
            for (int i = 0; i < 40; ++i) {
                const auto s = monitor.snapshot();
                if (pred(s)) return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            return false;
        };

        assert(wait_for([](const DeviceStatus& s) {
            return s.battery_present && !s.battery_charging && s.battery_percent == 64;
        }));

        {
            std::ofstream out(override_file);
            out << "14 discharging\n";
        }
        monitor.refresh_now();
        assert(wait_for([](const DeviceStatus& s) {
            return s.battery_present && !s.battery_charging && s.battery_percent == 14;
        }));

        {
            std::ofstream out(override_file);
            out << "none\n";
        }
        monitor.refresh_now();
        assert(wait_for([](const DeviceStatus& s) {
            return !s.battery_present && s.battery_percent == -1;
        }));
    }

    std::cout << "Battery monitor unit tests passed\n";
    return 0;
}
EOF

g++ -std=c++17 -O2 -Wall -Wextra -DUSE_DESKTOP=1 \
    -I"$root/src/platform" \
    "$root/src/platform/device_status.cpp" \
    "$tmp/test_battery.cpp" \
    -pthread -o "$tmp/test_battery"

"$tmp/test_battery" "$tmp/battery.override"
