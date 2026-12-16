// SPDX-License-Identifier: MIT
#pragma once
#include "external_settings.h"
#include "midi_input.h"
#include <optional>
#include <atomic>
#include <mutex>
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
    static bool midi_port_available(const std::string& id, const std::vector<std::string>& discovered, bool for_write);
    static bool valid_i2c_bus(const std::string& bus);
    void publish_controls(const model::SynthControls& before, const model::SynthControls& after);

private:
    void run();
    model::Pattern& pattern_;
    mutable std::mutex mutex_;
    model::ExternalSettings settings_;
    ExternalStatus status_;
    std::array<std::array<std::optional<uint8_t>, 9>, 2> pending_cc_{};
    unsigned revision_ = 0;
    unsigned rescan_revision_ = 0;
    std::atomic<bool> quitting_{false};
    std::thread worker_;
};
}
