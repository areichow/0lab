/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string_view>
#include <thread>

namespace platform {

struct CpuCoreSample {
    bool valid{false};
    uint64_t total{0};
    uint64_t idle{0}; // idle + iowait
};

struct CpuStatSnapshot {
    std::array<CpuCoreSample, 4> cores{};
};

// Parse Linux /proc/stat text for cpu0..cpu3 counters.
bool parse_proc_stat_text(std::string_view text, CpuStatSnapshot& out);

// Stateful delta computer for per-core busy percentages (0..100, or -1 if unavailable).
class CpuLoadTracker {
public:
    std::array<int32_t, 4> update(const CpuStatSnapshot& current);
    void reset();

private:
    CpuStatSnapshot prev_{};
    std::array<int32_t, 4> percent_{-1, -1, -1, -1};
};

struct DeviceStatus {
    bool wifi_present{false};
    bool wifi_connected{false};
    int32_t wifi_strength_percent{-1};
    bool ethernet_present{false};
    bool ethernet_connected{false};
    bool battery_present{false};
    bool battery_charging{false};
    int32_t battery_percent{-1};
    int32_t cpu_temp_c{-1};
    float load_avg_1m{-1.0f};
    std::array<int32_t, 4> cpu_core_percent{-1, -1, -1, -1};
};

// Parse an override string such as "15", "15,charging", "15+", "15 discharging", or "none".
bool parse_battery_override(std::string_view text, DeviceStatus& status);

DeviceStatus read_device_status();

// Pure state machine for OD-5.7 non-modal <= 15% low-battery warning with >= 20%
// and unplug/discharge hysteresis, charging suppression, and unavailable handling.
struct BatteryAlertState {
    static constexpr int32_t kLowThresholdPercent = 15;
    static constexpr int32_t kRearmThresholdPercent = 20;

    bool low_active{false};
    bool armed{true};
    bool was_charging{false};

    // Returns true only on the transition that should trigger a non-modal warning toast.
    bool update(const DeviceStatus& status);
};

// Non-blocking background poller so sysfs / I2C fuel-gauge and /proc/stat reads
// never stall UI or audio.
class DeviceStatusMonitor {
public:
    explicit DeviceStatusMonitor(int poll_interval_ms = 6000, int cpu_poll_interval_ms = 1000);
    ~DeviceStatusMonitor();

    DeviceStatusMonitor(const DeviceStatusMonitor&) = delete;
    DeviceStatusMonitor& operator=(const DeviceStatusMonitor&) = delete;

    DeviceStatus snapshot() const;
    void refresh_now();

private:
    void run();

    int poll_interval_ms_;
    int cpu_poll_interval_ms_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    DeviceStatus latest_{};
    bool wake_{false};
    bool quitting_{false};
    std::thread worker_;
};

} // namespace platform
