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
#include <limits>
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

#ifndef APP_PROC_STAT_PATH
#define APP_PROC_STAT_PATH "/proc/stat"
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

uint64_t saturating_add(uint64_t a, uint64_t b) {
    return (std::numeric_limits<uint64_t>::max() - a < b)
        ? std::numeric_limits<uint64_t>::max()
        : (a + b);
}

CpuStatSnapshot read_proc_stat_snapshot() {
    const char* path = APP_PROC_STAT_PATH;
    if (const char* override_path = std::getenv("LAB_CPU_STAT_FILE"); override_path && *override_path) {
        path = override_path;
    }
    std::ifstream file(path);
    if (!file) {
        return {};
    }
    std::string content;
    std::string line;
    while (std::getline(file, line)) {
        if (line.size() >= 5 && line.compare(0, 3, "cpu") == 0 &&
            line[3] >= '0' && line[3] <= '3' &&
            (line[4] == ' ' || line[4] == '\t')) {
            content += line;
            content.push_back('\n');
        }
    }
    CpuStatSnapshot snap{};
    parse_proc_stat_text(content, snap);
    return snap;
}

} // namespace

bool parse_proc_stat_text(std::string_view text, CpuStatSnapshot& out) {
    out = CpuStatSnapshot{};
    bool any = false;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string_view::npos) {
            eol = text.size();
        }
        std::string_view line = text.substr(pos, eol - pos);
        pos = eol < text.size() ? eol + 1 : text.size();

        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) {
            line.remove_prefix(1);
        }
        if (line.size() < 5 || line.substr(0, 3) != "cpu") {
            continue;
        }
        const char digit = line[3];
        if (digit < '0' || digit > '3') {
            continue;
        }
        if (line[4] != ' ' && line[4] != '\t') {
            continue;
        }
        const int core_idx = digit - '0';
        std::string_view rest = line.substr(4);

        uint64_t fields[8]{};
        int count = 0;
        bool bad = false;
        while (!rest.empty() && count < 8) {
            while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t' || rest.front() == '\r')) {
                rest.remove_prefix(1);
            }
            if (rest.empty()) {
                break;
            }
            uint64_t val = 0;
            const auto parsed = std::from_chars(rest.data(), rest.data() + rest.size(), val);
            if (parsed.ec != std::errc{}) {
                bad = true;
                break;
            }
            if (parsed.ptr < rest.data() + rest.size() &&
                *parsed.ptr != ' ' && *parsed.ptr != '\t' && *parsed.ptr != '\r') {
                bad = true;
                break;
            }
            fields[count++] = val;
            rest.remove_prefix(static_cast<size_t>(parsed.ptr - rest.data()));
        }
        if (bad || count < 4) {
            continue;
        }
        uint64_t total = 0;
        for (int i = 0; i < count; ++i) {
            total = saturating_add(total, fields[i]);
        }
        const uint64_t idle = saturating_add(fields[3], count >= 5 ? fields[4] : 0);
        out.cores[core_idx] = {true, total, idle};
        any = true;
    }
    return any;
}

std::array<int32_t, 4> CpuLoadTracker::update(const CpuStatSnapshot& current) {
    for (int i = 0; i < 4; ++i) {
        const auto& cur = current.cores[i];
        auto& prev = prev_.cores[i];
        if (!cur.valid) {
            prev.valid = false;
            percent_[i] = -1;
            continue;
        }
        if (!prev.valid) {
            prev = cur;
            percent_[i] = -1;
            continue;
        }
        if (cur.total <= prev.total) {
            prev = cur;
            continue;
        }
        const uint64_t total_delta = cur.total - prev.total;
        const uint64_t idle_delta = cur.idle > prev.idle ? (cur.idle - prev.idle) : 0;
        const uint64_t busy_delta = total_delta > idle_delta ? (total_delta - idle_delta) : 0;
        int32_t pct = 0;
        if (busy_delta >= total_delta) {
            pct = 100;
        } else if (busy_delta <= (std::numeric_limits<uint64_t>::max() - total_delta / 2) / 100) {
            pct = static_cast<int32_t>((busy_delta * 100 + total_delta / 2) / total_delta);
        } else {
            pct = static_cast<int32_t>((busy_delta / (total_delta / 100)));
        }
        percent_[i] = std::clamp(pct, int32_t{0}, int32_t{100});
        prev = cur;
    }
    return percent_;
}

void CpuLoadTracker::reset() {
    prev_ = CpuStatSnapshot{};
    percent_ = {-1, -1, -1, -1};
}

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

DeviceStatusMonitor::DeviceStatusMonitor(int poll_interval_ms, int cpu_poll_interval_ms)
    : poll_interval_ms_(std::max(100, poll_interval_ms)),
      cpu_poll_interval_ms_(std::max(50, cpu_poll_interval_ms)) {
    if (const char* env_ms = std::getenv("LAB_BATTERY_POLL_MS"); env_ms && *env_ms) {
        int override_ms = 0;
        const std::string_view sv(env_ms);
        const auto parsed = std::from_chars(sv.data(), sv.data() + sv.size(), override_ms);
        if (parsed.ec == std::errc{} && parsed.ptr == sv.data() + sv.size()) {
            poll_interval_ms_ = std::max(100, override_ms);
        }
    }
    if (const char* env_cpu_ms = std::getenv("LAB_CPU_POLL_MS"); env_cpu_ms && *env_cpu_ms) {
        int override_ms = 0;
        const std::string_view sv(env_cpu_ms);
        const auto parsed = std::from_chars(sv.data(), sv.data() + sv.size(), override_ms);
        if (parsed.ec == std::errc{} && parsed.ptr == sv.data() + sv.size()) {
            cpu_poll_interval_ms_ = std::max(50, override_ms);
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
    using Clock = std::chrono::steady_clock;
    auto next_device_poll = Clock::now();
    auto next_cpu_poll = Clock::now();
    DeviceStatus device_state{};
    CpuLoadTracker cpu_tracker{};
    std::array<int32_t, 4> cpu_percents{-1, -1, -1, -1};
    bool force_poll = true;

    while (true) {
        const auto now = Clock::now();
        if (force_poll || now >= next_device_poll) {
            device_state = read_device_status();
            next_device_poll = now + std::chrono::milliseconds(poll_interval_ms_);
        }
        if (force_poll || now >= next_cpu_poll) {
            cpu_percents = cpu_tracker.update(read_proc_stat_snapshot());
            next_cpu_poll = now + std::chrono::milliseconds(cpu_poll_interval_ms_);
        }
        force_poll = false;
        device_state.cpu_core_percent = cpu_percents;

        std::unique_lock lock(mutex_);
        latest_ = device_state;
        if (wake_) {
            wake_ = false;
            force_poll = true;
            continue;
        }
        const auto next_wake = std::min(next_device_poll, next_cpu_poll);
        cv_.wait_until(lock, next_wake, [this] {
            return quitting_ || wake_;
        });
        if (quitting_) {
            break;
        }
        if (wake_) {
            wake_ = false;
            force_poll = true;
        }
    }
}

} // namespace platform
