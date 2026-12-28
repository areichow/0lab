// SPDX-License-Identifier: MIT
#pragma once

#include "external_io.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace platform {

// Hardware contract for M5Stack PaHUB2.1 (PCA9548A) + Unit 8Encoder (STM32F030, fw=01).
// CRITICAL: Unit 8Encoder fw=01 wedges SCL1 low on BCM2835 i2c-1 if a single I2C read
// exceeds 4 bytes, or if combined I2C_RDWR repeated-START or zero-delay WS2812B writes
// are issued. Every read here is <= 4 bytes using separate I2C_SLAVE write()+read() calls.
constexpr uint8_t kPaHubAddress = 0x70;
constexpr int kPaHubChannels = 6;
constexpr uint8_t kEncoderAddress = 0x41;
constexpr uint8_t kCardKbAddress = 0x5F;
constexpr int kEncoderDials = 8;
constexpr uint8_t kEncoderRegCounter = 0x00;
constexpr uint8_t kEncoderRegButton = 0x50;
constexpr uint8_t kEncoderRegLed = 0x70;
constexpr uint8_t kEncoderRegFirmware = 0xFE;
constexpr uint8_t kEncoderRegAddress = 0xFF;

struct I2cTransport {
    virtual ~I2cTransport() = default;
    virtual bool select_slave(uint8_t address) = 0;
    virtual bool write_bytes(const uint8_t* data, size_t len) = 0;
    virtual bool read_bytes(uint8_t* data, size_t len) = 0;
    virtual void sleep_ms(int ms) = 0;
};

struct I2cDiscoveryResult {
    bool hub_detected = false;
    uint8_t hub_address = 0;
    std::vector<I2cEncoderUnit> units;
    std::vector<I2cCardKbUnit> cardkbs;
};

inline bool i2c_pahub_probe(I2cTransport& bus, uint8_t addr = kPaHubAddress) {
    uint8_t mask = 0;
    return bus.select_slave(addr) && bus.read_bytes(&mask, 1);
}

inline bool i2c_pahub_select(I2cTransport& bus, int channel, uint8_t addr = kPaHubAddress) {
    const uint8_t mask = (channel >= 0 && channel < 8) ? static_cast<uint8_t>(1u << channel) : 0u;
    return bus.select_slave(addr) && bus.write_bytes(&mask, 1);
}

inline bool i2c_encoder_probe_byte(I2cTransport& bus, uint8_t reg, uint8_t& out) {
    if (!bus.write_bytes(&reg, 1)) return false;
    bus.sleep_ms(2);
    if (!bus.read_bytes(&out, 1)) return false;
    bus.sleep_ms(2);
    return true;
}

inline bool i2c_encoder_probe(I2cTransport& bus, uint8_t addr, uint8_t& firmware) {
    uint8_t fw = 0, reported = 0;
    if (!bus.select_slave(addr) ||
        !i2c_encoder_probe_byte(bus, kEncoderRegFirmware, fw) ||
        !i2c_encoder_probe_byte(bus, kEncoderRegAddress, reported))
        return false;
    if (!fw || fw == 255 || reported != addr) return false;
    firmware = fw;
    return true;
}

inline I2cEncoderUnit make_encoder_unit(int hub_channel, uint8_t addr, uint8_t fw) {
    I2cEncoderUnit u;
    char hex[8]{};
    std::snprintf(hex, sizeof(hex), "%02x", addr);
    if (hub_channel < 0) {
        u.id = std::string("dir@") + hex;
        u.label = "DIR";
    } else {
        u.id = "p" + std::to_string(hub_channel) + "@" + hex;
        u.label = "P" + std::to_string(hub_channel);
    }
    u.hub_channel = hub_channel;
    u.address = addr;
    u.firmware = fw;
    u.connected = true;
    return u;
}

inline bool i2c_cardkb_probe(I2cTransport& bus, uint8_t addr = kCardKbAddress) {
    uint8_t key = 0;
    return bus.select_slave(addr) && bus.read_bytes(&key, 1);
}

inline I2cCardKbUnit make_cardkb_unit(int hub_channel, uint8_t addr = kCardKbAddress) {
    I2cCardKbUnit kb;
    char hex[8]{};
    std::snprintf(hex, sizeof(hex), "%02x", addr);
    if (hub_channel < 0) {
        kb.id = std::string("dir@") + hex;
        kb.label = "DIR";
    } else {
        kb.id = "p" + std::to_string(hub_channel) + "@" + hex;
        kb.label = "P" + std::to_string(hub_channel);
    }
    kb.hub_channel = hub_channel;
    kb.address = addr;
    kb.connected = true;
    return kb;
}

inline I2cDiscoveryResult discover_i2c_encoders(I2cTransport& bus) {
    I2cDiscoveryResult result;
    for (uint8_t addr = kPaHubAddress; addr <= 0x77; ++addr) {
        if (i2c_pahub_probe(bus, addr)) {
            result.hub_detected = true;
            result.hub_address = addr;
            i2c_pahub_select(bus, -1, addr);
            bus.sleep_ms(2);
            break;
        }
    }
    uint8_t fw = 0;
    if (i2c_encoder_probe(bus, kEncoderAddress, fw))
        result.units.push_back(make_encoder_unit(-1, kEncoderAddress, fw));
    if (i2c_cardkb_probe(bus, kCardKbAddress))
        result.cardkbs.push_back(make_cardkb_unit(-1, kCardKbAddress));
    if (result.hub_detected) {
        for (int ch = 0; ch < kPaHubChannels; ++ch) {
            if (!i2c_pahub_select(bus, ch, result.hub_address)) break;
            bus.sleep_ms(3);
            fw = 0;
            if (i2c_encoder_probe(bus, kEncoderAddress, fw))
                result.units.push_back(make_encoder_unit(ch, kEncoderAddress, fw));
            if (i2c_cardkb_probe(bus, kCardKbAddress))
                result.cardkbs.push_back(make_cardkb_unit(ch, kCardKbAddress));
        }
        // Isolate downstream channels from shared i2c-1 whenever idle.
        i2c_pahub_select(bus, -1, result.hub_address);
    }
    return result;
}

class I2cEncoderBankPoller {
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;
    using Colors = std::array<std::array<uint8_t, 3>, kEncoderDials>;
    using FrameCallback = std::function<void(
        I2cEncoderUnit& unit,
        const uint8_t (&raw)[kEncoderDials * 4],
        std::array<int32_t, kEncoderDials>& previous,
        bool seeded,
        const std::array<int32_t, kEncoderDials>& deltas,
        const std::array<bool, kEncoderDials>& button_clicks,
        Colors& next_colors)>;

    using CardKbCallback = std::function<void(I2cCardKbUnit& kb, uint8_t key)>;

    void clear() {
        hub_detected_ = false;
        hub_address_ = 0;
        units_.clear();
        cardkbs_.clear();
        unit_index_ = 0;
        kb_index_ = 0;
        phase_ = Phase::SelectHub;
        channel_ = 0;
        btn_step_ = 0;
    }

    void configure(const I2cDiscoveryResult& discovery) {
        clear();
        hub_detected_ = discovery.hub_detected;
        hub_address_ = discovery.hub_address;
        units_.reserve(discovery.units.size());
        for (const auto& info : discovery.units) {
            UnitState st;
            st.info = info;
            st.prev_button.fill(1); // Unit 8Encoder buttons are active-low (1 = released).
            units_.push_back(std::move(st));
        }
        cardkbs_ = discovery.cardkbs;
        if (units_.empty() && !cardkbs_.empty()) phase_ = Phase::SelectKbHub;
    }

    bool empty() const { return units_.empty() && cardkbs_.empty(); }
    bool has_encoders() const { return !units_.empty(); }
    bool hub_detected() const { return hub_detected_; }
    uint8_t hub_address() const { return hub_address_; }

    std::vector<I2cEncoderUnit> snapshot() const {
        std::vector<I2cEncoderUnit> out;
        out.reserve(units_.size());
        for (const auto& u : units_) out.push_back(u.info);
        return out;
    }

    std::vector<I2cCardKbUnit> cardkb_snapshot() const { return cardkbs_; }

    bool step(I2cTransport& bus, TimePoint now, TimePoint& wake,
              const FrameCallback& on_frame, const CardKbCallback& on_cardkb = {}) {
        using namespace std::chrono_literals;
        if (empty()) return false;
        if (phase_ == Phase::IdleHub) {
            if (hub_detected_ && !i2c_pahub_select(bus, -1, hub_address_)) return false;
            unit_index_ = 0;
            kb_index_ = 0;
            phase_ = units_.empty() ? Phase::SelectKbHub : Phase::SelectHub;
            wake = now + 20ms;
            return true;
        }
        if (phase_ == Phase::SelectKbHub) {
            if (kb_index_ >= cardkbs_.size()) {
                finish_round(now, wake);
                return true;
            }
            if (hub_detected_) {
                if (!i2c_pahub_select(bus, cardkbs_[kb_index_].hub_channel, hub_address_)) return false;
                phase_ = Phase::ReadKb;
                wake = now + 3ms;
                return true;
            }
            phase_ = Phase::ReadKb;
        }
        if (phase_ == Phase::ReadKb) {
            auto& kb = cardkbs_[kb_index_];
            uint8_t key = 0;
            if (!bus.select_slave(kb.address) || !bus.read_bytes(&key, 1)) return fail(bus);
            if (key != 0) {
                kb.last_key = key;
                if (on_cardkb) on_cardkb(kb, key);
            }
            if (kb_index_ + 1 < cardkbs_.size()) {
                ++kb_index_;
                phase_ = Phase::SelectKbHub;
                wake = now + 2ms;
            } else {
                finish_round(now, wake);
            }
            return true;
        }
        auto& st = units_[unit_index_];
        if (phase_ == Phase::SelectHub) {
            channel_ = 0;
            btn_step_ = 0;
            st.button_clicks.fill(false);
            if (hub_detected_) {
                if (!i2c_pahub_select(bus, st.info.hub_channel, hub_address_)) return false;
                phase_ = Phase::SelectCounter;
                wake = now + 3ms;
                return true;
            }
            phase_ = Phase::SelectCounter;
        }
        if (phase_ == Phase::SelectCounter) {
            const uint8_t reg = static_cast<uint8_t>(kEncoderRegCounter + channel_ * 4);
            if (!bus.select_slave(st.info.address) || !bus.write_bytes(&reg, 1))
                return fail(bus);
            phase_ = Phase::ReadCounter;
            wake = now + 2ms;
            return true;
        }
        if (phase_ == Phase::ReadCounter) {
            if (!bus.read_bytes(st.raw + channel_ * 4, 4)) return fail(bus);
            if (channel_ + 1 < kEncoderDials) {
                ++channel_;
                phase_ = Phase::SelectCounter;
                wake = now + 2ms;
                return true;
            }
            btn_step_ = 0;
            phase_ = Phase::SelectButton;
            wake = now + 2ms;
            return true;
        }
        if (phase_ == Phase::SelectButton) {
            const int b = (st.button_cursor + btn_step_) % kEncoderDials;
            const uint8_t reg = static_cast<uint8_t>(kEncoderRegButton + b);
            if (!bus.select_slave(st.info.address) || !bus.write_bytes(&reg, 1))
                return fail(bus);
            phase_ = Phase::ReadButton;
            wake = now + 2ms;
            return true;
        }
        if (phase_ == Phase::ReadButton) {
            const int b = (st.button_cursor + btn_step_) % kEncoderDials;
            uint8_t pressed_state = 1;
            if (!bus.read_bytes(&pressed_state, 1)) return fail(bus);
            if (st.seeded && st.prev_button[b] != 0 && pressed_state == 0) {
                st.info.fine[b] = !st.info.fine[b];
                st.info.last_dial = b;
                st.info.last_fine = st.info.fine[b];
                st.button_clicks[b] = true;
            }
            st.prev_button[b] = pressed_state;
            if (++btn_step_ < 2) {
                phase_ = Phase::SelectButton;
                wake = now + 2ms;
                return true;
            }
            st.button_cursor = (st.button_cursor + 2) % kEncoderDials;

            std::array<int32_t, kEncoderDials> deltas{};
            for (int i = 0; i < kEncoderDials; ++i) {
                const uint8_t* p = st.raw + i * 4;
                const uint32_t cur = uint32_t(p[0]) | (uint32_t(p[1]) << 8) |
                                     (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
                const int32_t d = static_cast<int32_t>(cur - uint32_t(st.previous[i]));
                if (st.seeded && d != 0) {
                    deltas[i] = d;
                    st.info.last_dial = i;
                    st.info.last_fine = st.info.fine[i];
                }
            }
            st.next_colors = st.colors;
            if (on_frame) on_frame(st.info, st.raw, st.previous, st.seeded, deltas, st.button_clicks, st.next_colors);
            else {
                for (int i = 0; i < kEncoderDials; ++i) {
                    const uint8_t* p = st.raw + i * 4;
                    st.previous[i] = static_cast<int32_t>(uint32_t(p[0]) | (uint32_t(p[1]) << 8) |
                                                          (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24));
                }
            }
            channel_ = 0;
            if (!st.seeded || st.next_colors != st.colors) {
                phase_ = Phase::WriteLed;
                wake = now + 5ms;
                return true;
            }
            advance_unit(now, wake);
            return true;
        }
        // Phase::WriteLed
        while (channel_ < kEncoderDials && st.seeded && st.colors[channel_] == st.next_colors[channel_])
            ++channel_;
        if (channel_ < kEncoderDials) {
            const auto& rgb = st.next_colors[channel_];
            const uint8_t data[] = {static_cast<uint8_t>(kEncoderRegLed + channel_ * 3), rgb[0], rgb[1], rgb[2]};
            if (!bus.select_slave(st.info.address) || !bus.write_bytes(data, sizeof(data)))
                return fail(bus);
            st.colors[channel_] = rgb;
            ++channel_;
            wake = now + 6ms;
            return true;
        }
        st.seeded = true;
        advance_unit(now, wake);
        return true;
    }

private:
    enum class Phase { SelectHub, SelectCounter, ReadCounter, SelectButton, ReadButton, WriteLed, SelectKbHub, ReadKb, IdleHub };
    struct UnitState {
        I2cEncoderUnit info;
        bool seeded = false;
        uint8_t raw[kEncoderDials * 4]{};
        std::array<int32_t, kEncoderDials> previous{};
        std::array<uint8_t, kEncoderDials> prev_button{};
        std::array<bool, kEncoderDials> button_clicks{};
        int button_cursor = 0;
        Colors colors{};
        Colors next_colors{};
    };

    bool fail(I2cTransport& bus) {
        if (hub_detected_) i2c_pahub_select(bus, -1, hub_address_);
        return false;
    }

    void finish_round(TimePoint now, TimePoint& wake) {
        using namespace std::chrono_literals;
        if (hub_detected_) {
            phase_ = Phase::IdleHub;
            wake = now + 2ms;
        } else {
            unit_index_ = 0;
            kb_index_ = 0;
            phase_ = units_.empty() ? Phase::SelectKbHub : Phase::SelectHub;
            wake = now + 20ms;
        }
    }

    void advance_unit(TimePoint now, TimePoint& wake) {
        using namespace std::chrono_literals;
        if (unit_index_ + 1 < units_.size()) {
            ++unit_index_;
            phase_ = Phase::SelectHub;
            wake = now + 2ms;
        } else if (!cardkbs_.empty()) {
            kb_index_ = 0;
            phase_ = Phase::SelectKbHub;
            wake = now + 2ms;
        } else {
            finish_round(now, wake);
        }
    }

    bool hub_detected_ = false;
    uint8_t hub_address_ = 0;
    std::vector<UnitState> units_;
    std::vector<I2cCardKbUnit> cardkbs_;
    size_t unit_index_ = 0;
    size_t kb_index_ = 0;
    Phase phase_ = Phase::SelectHub;
    int channel_ = 0;
    int btn_step_ = 0;
};

} // namespace platform
