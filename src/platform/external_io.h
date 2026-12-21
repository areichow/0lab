// SPDX-License-Identifier: MIT
#pragma once
#include "external_settings.h"
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace model { class Pattern; }
namespace platform {
struct ExternalStatus {
    bool input = false;
    bool output = false;
    bool encoder = false;
    std::string input_name;
    std::vector<std::string> midi_ports;
    std::vector<std::string> groove_outputs;
    unsigned groove_output_overflows = 0;
    unsigned groove_output_congestion = 0, groove_output_coalesced = 0, groove_output_queue_peak = 0;
    std::vector<std::string> audio_sinks;
};

class ExternalIo {
public:
    explicit ExternalIo(model::Pattern& pattern);
    ~ExternalIo();
    void configure(const model::ExternalSettings& settings);
    void rescan();
    ExternalStatus status() const;
    std::vector<uint8_t> take_dx7_dump();
    static bool midi_port_available(const std::string& id, const std::vector<std::string>& discovered, bool for_write);
    static bool valid_i2c_bus(const std::string& bus);

private:
    void run();
    model::Pattern& pattern_;
    mutable std::mutex mutex_;
    model::ExternalSettings settings_;
    ExternalStatus status_;
    std::vector<uint8_t> dx7_dump_;
    unsigned revision_ = 0;
    unsigned rescan_revision_ = 0;
    std::atomic<bool> quitting_{false};
    std::thread worker_;
};
}
