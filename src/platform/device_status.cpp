/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "device_status.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#ifndef APP_POWER_SUPPLY_ROOT
#define APP_POWER_SUPPLY_ROOT "/sys/class/power_supply"
#endif

#ifndef APP_NETWORK_CLASS_ROOT
#define APP_NETWORK_CLASS_ROOT "/sys/class/net"
#endif

#ifndef APP_WIRELESS_STATUS_PATH
#define APP_WIRELESS_STATUS_PATH "/proc/net/wireless"
#endif

namespace platform {
namespace {

std::string trim(std::string value) {
    const auto not_space = [](unsigned char ch) { return std::isspace(ch) == 0; };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

bool read_text_file(const std::filesystem::path& path, std::string& value) {
    std::ifstream file(path);
    if (!file) {
        return false;
    }
    std::getline(file, value);
    value = trim(value);
    return true;
}

int32_t read_int_file(const std::filesystem::path& path, int32_t fallback = -1) {
    std::ifstream file(path);
    int32_t value = fallback;
    return file >> value ? value : fallback;
}

#if !USE_DESKTOP
void read_battery(DeviceStatus& status) {
    const std::filesystem::path root(APP_POWER_SUPPLY_ROOT);
    std::error_code ec;
    if (!std::filesystem::exists(root, ec)) {
        return;
    }

    for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
        if (ec) {
            return;
        }
        std::string type;
        if (!read_text_file(entry.path() / "type", type) || type != "Battery") {
            continue;
        }

        status.battery_percent = read_int_file(entry.path() / "capacity");
        status.battery_present = status.battery_percent >= 0;
        std::string battery_state;
        status.battery_charging = read_text_file(entry.path() / "status", battery_state) &&
                                  battery_state == "Charging";
        return;
    }
}

void read_wifi_strength(DeviceStatus& status, const std::string& interface_name) {
    std::ifstream file(APP_WIRELESS_STATUS_PATH);
    std::string line;
    while (std::getline(file, line)) {
        const auto colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        if (trim(line.substr(0, colon)) != interface_name) {
            continue;
        }
        std::istringstream values(line.substr(colon + 1));
        std::string state;
        double quality = -1.0;
        if (values >> state >> quality) {
            status.wifi_strength_percent = std::clamp(static_cast<int32_t>(quality * 100.0 / 70.0), 0, 100);
            return;
        }
    }
}

void read_network(DeviceStatus& status) {
    const std::filesystem::path root(APP_NETWORK_CLASS_ROOT);
    std::error_code ec;
    if (!std::filesystem::exists(root, ec)) {
        return;
    }

    std::string connected_wifi_interface;
    for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
        if (ec || entry.path().filename() == "lo") {
            continue;
        }

        const bool wireless = std::filesystem::exists(entry.path() / "wireless", ec);
        const bool connected = read_int_file(entry.path() / "carrier", 0) == 1;
        if (wireless) {
            status.wifi_present = true;
            status.wifi_connected |= connected;
            if (connected && connected_wifi_interface.empty()) {
                connected_wifi_interface = entry.path().filename().string();
            }
        }
        else if (read_int_file(entry.path() / "type") == 1) {
            status.ethernet_present = true;
            status.ethernet_connected |= connected;
        }
    }
    if (!connected_wifi_interface.empty()) {
        read_wifi_strength(status, connected_wifi_interface);
    }
}
#endif

void read_diagnostics(DeviceStatus& status) {
    const int32_t raw_temp = read_int_file("/sys/class/thermal/thermal_zone0/temp", -1);
    if (raw_temp > 0) {
        status.cpu_temp_c = raw_temp > 1000 ? raw_temp / 1000 : raw_temp;
    }
    std::ifstream load("/proc/loadavg");
    float one_min = -1.0f;
    if (load >> one_min && one_min >= 0.0f) {
        status.load_avg_1m = one_min;
    }
}

bool apply_battery_env_override(DeviceStatus& status) {
    if (const char* file_env = std::getenv("LAB_BATTERY_OVERRIDE_FILE"); file_env && *file_env) {
        std::string line;
        if (read_text_file(file_env, line)) {
            return parse_battery_override(line, status);
        }
    }
    if (const char* raw = std::getenv("LAB_BATTERY_OVERRIDE"); raw && *raw) {
        return parse_battery_override(raw, status);
    }
    return false;
}

} // namespace

bool parse_battery_override(std::string_view text, DeviceStatus& status) {
    std::string clean = trim(std::string(text));
    if (clean.empty()) {
        return false;
    }
    std::string lower = clean;
    for (auto& ch : lower) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    if (lower == "none" || lower == "off" || lower == "unavailable" || lower == "--") {
        status.battery_present = false;
        status.battery_charging = false;
        status.battery_percent = -1;
        return true;
    }
    int32_t percent = -1;
    const auto* begin = lower.data();
    const auto* end = lower.data() + lower.size();
    const auto parsed = std::from_chars(begin, end, percent);
    if (parsed.ec != std::errc{}) {
        return false;
    }
    std::string suffix = trim(std::string(parsed.ptr, end));
    if (!suffix.empty() && (suffix.front() == ',' || suffix.front() == ':' || suffix.front() == '%')) {
        suffix = trim(suffix.substr(1));
    }
    bool charging = false;
    if (suffix == "+" || suffix == "c" || suffix == "chg" || suffix == "charging") {
        charging = true;
    } else if (!suffix.empty() && suffix != "-" && suffix != "d" && suffix != "disch" && suffix != "discharging") {
        return false;
    }
    status.battery_present = true;
    status.battery_percent = std::clamp(percent, int32_t{0}, int32_t{100});
    status.battery_charging = charging;
    return true;
}

DeviceStatus read_device_status() {
    DeviceStatus status;
#if USE_DESKTOP
    status.wifi_present = true;
    status.wifi_connected = true;
    status.wifi_strength_percent = 100;
    status.ethernet_present = true;
    status.ethernet_connected = true;
    status.battery_present = true;
    status.battery_charging = true;
    status.battery_percent = 100;
    read_diagnostics(status);
#else
    read_network(status);
    read_battery(status);
    read_diagnostics(status);
#endif
    apply_battery_env_override(status);
    return status;
}

bool BatteryAlertState::update(const DeviceStatus& status) {
    if (!status.battery_present || status.battery_percent < 0) {
        low_active = false;
        was_charging = false;
        return false;
    }
    if (status.battery_charging) {
        low_active = false;
        was_charging = true;
        return false;
    }
    if (was_charging) {
        was_charging = false;
        armed = true;
    }
    if (status.battery_percent >= kRearmThresholdPercent) {
        armed = true;
    }
    low_active = status.battery_percent <= kLowThresholdPercent;
    if (low_active && armed) {
        armed = false;
        return true;
    }
    return false;
}

DeviceStatusMonitor::DeviceStatusMonitor(int poll_interval_ms)
    : poll_interval_ms_(std::max(100, poll_interval_ms)) {
    if (const char* env_ms = std::getenv("LAB_BATTERY_POLL_MS"); env_ms && *env_ms) {
        int override_ms = 0;
        const std::string_view sv(env_ms);
        const auto parsed = std::from_chars(sv.data(), sv.data() + sv.size(), override_ms);
        if (parsed.ec == std::errc{} && parsed.ptr == sv.data() + sv.size()) {
            poll_interval_ms_ = std::max(100, override_ms);
        }
    }
    worker_ = std::thread(&DeviceStatusMonitor::run, this);
}

DeviceStatusMonitor::~DeviceStatusMonitor() {
    {
        std::lock_guard lock(mutex_);
        quitting_ = true;
    }
    cv_.notify_one();
    if (worker_.joinable()) {
        worker_.join();
    }
}

DeviceStatus DeviceStatusMonitor::snapshot() const {
    std::lock_guard lock(mutex_);
    return latest_;
}

void DeviceStatusMonitor::refresh_now() {
    {
        std::lock_guard lock(mutex_);
        wake_ = true;
    }
    cv_.notify_one();
}

void DeviceStatusMonitor::run() {
    while (true) {
        const auto sample = read_device_status();
        std::unique_lock lock(mutex_);
        latest_ = sample;
        wake_ = false;
        cv_.wait_for(lock, std::chrono::milliseconds(poll_interval_ms_), [this] {
            return quitting_ || wake_;
        });
        if (quitting_) {
            break;
        }
    }
}

} // namespace platform
