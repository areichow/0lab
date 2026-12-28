// SPDX-License-Identifier: MIT
#pragma once
#include "external_settings.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace model { class Pattern; }
namespace platform {
struct I2cEncoderUnit {
    std::string id;        // Stable topology key: "dir@41" or "p0@41".."p5@41"
    std::string label;     // Compact UI label: "DIR" or "P0".."P5"
    int hub_channel = -1;  // -1 = direct on bus, 0..5 = PaHUB2.1 channel
    uint8_t address = 0x41;
    uint8_t firmware = 0;
    bool connected = false;
    int last_dial = -1;    // Most recently active dial (0..7), or -1
    int last_value = 0;
    bool last_fine = false;
    std::array<bool, 8> fine{};
};

struct I2cCardKbUnit {
    std::string id;        // Stable topology key: "dir@5f" or "p0@5f".."p5@5f"
    std::string label;     // Compact UI label: "DIR" or "P0".."P5"
    int hub_channel = -1;  // -1 = direct on bus, 0..5 = PaHUB2.1 channel
    uint8_t address = 0x5F;
    bool connected = false;
    uint8_t last_key = 0;  // Last non-zero key byte received (for I2C panel activity readout)
};

struct ExternalStatus {
    bool input = false;
    bool output = false;
    bool encoder = false;
    bool grove_powered = false;
    bool i2c_hub_detected = false;
    uint8_t i2c_hub_address = 0;
    std::string input_name;
    std::vector<std::string> midi_ports;
    std::vector<std::string> groove_outputs;
    unsigned groove_output_overflows = 0;
    unsigned groove_output_congestion = 0, groove_output_coalesced = 0, groove_output_queue_peak = 0;
    std::vector<std::string> audio_sinks;
    std::vector<I2cEncoderUnit> i2c_encoders;
    std::vector<I2cCardKbUnit> i2c_cardkbs;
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
