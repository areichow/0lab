// SPDX-License-Identifier: MIT
#pragma once

#include "../model/midi_bytes.h"
#include "../model/polyphonic/project.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <string_view>
#include <type_traits>

namespace platform {

enum class MidiMonitorDirection : uint8_t { In, Out };
enum class MidiMonitorSource : uint8_t { External, Internal, I2c };
enum class MidiMonitorType : uint8_t { Notes, Cc, Automation, Other };

struct MidiMonitorEvent {
    uint64_t us;
    std::array<char, LAB_MIDI_PORT> port; // Empty denotes the internal sequencer endpoint.
    uint32_t track;
    uint32_t sysex_bytes;
    float value;                        // Automation values can be fractional.
    uint16_t parameter;
    uint8_t status, first, second, channel;
    MidiMonitorDirection direction;
    MidiMonitorSource source;
    MidiMonitorType type;
};
static_assert(std::is_trivial_v<MidiMonitorEvent>);
static_assert(std::atomic<uint32_t>::is_always_lock_free);

// One bounded SPSC ring per producer. The external I/O worker owns wire events.
// Pattern serializes session producers. Only the UI consumes either lane.
class MidiMonitorLog {
public:
    static constexpr uint32_t capacity = 256;
    static constexpr uint32_t history_capacity = 2 * capacity;

    uint64_t timestamp() const {
        return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start_).count();
    }

    void wire(MidiMonitorDirection dir, std::string_view port, uint64_t us,
              uint8_t status, uint8_t first = 0, uint8_t second = 0, uint32_t sysex_bytes = 0) {
        auto event = message(dir, dir == MidiMonitorDirection::In ? MidiMonitorSource::External
                                                                 : MidiMonitorSource::Internal,
                             us, status, first, second);
        const auto length = std::min(port.size(), event.port.size() - 1);
        if (length) std::memcpy(event.port.data(), port.data(), length);
        event.sysex_bytes = sysex_bytes;
        wire_.push(event);
    }

    void sequence(uint32_t track, uint8_t status, uint8_t first, uint8_t second) {
        auto event = message(MidiMonitorDirection::Out, MidiMonitorSource::Internal, timestamp(),
                             status, first, second);
        event.track = track;
        sequence_.push(event);
    }

    void automation(uint32_t track, uint8_t channel, uint16_t parameter, float value) {
        MidiMonitorEvent event{};
        event.us = timestamp();
        event.track = track;
        event.channel = channel;
        event.parameter = parameter;
        event.value = value;
        event.direction = MidiMonitorDirection::Out;
        event.source = MidiMonitorSource::Internal;
        event.type = MidiMonitorType::Automation;
        sequence_.push(event);
    }

    // Grove peripheral I2C input events (Unit 8Encoder dial/button via Pattern-serialized session,
    // CardKB key via ExternalIo worker). Onboard Zero I2C devices are never polled or logged.
    void i2c_encoder(std::string_view unit, uint8_t dial, uint8_t value, bool is_button, bool fine_active) {
        MidiMonitorEvent event{};
        event.us = timestamp();
        const auto length = std::min(unit.size(), event.port.size() - 1);
        if (length) std::memcpy(event.port.data(), unit.data(), length);
        event.direction = MidiMonitorDirection::In;
        event.source = MidiMonitorSource::I2c;
        event.type = is_button ? MidiMonitorType::Other : MidiMonitorType::Cc;
        event.status = is_button ? 0x02 : 0x01;
        event.first = dial;
        event.second = is_button ? uint8_t(fine_active ? 1 : 0) : value;
        sequence_.push(event);
    }

    void i2c_cardkb(std::string_view unit, uint8_t key) {
        MidiMonitorEvent event{};
        event.us = timestamp();
        const auto length = std::min(unit.size(), event.port.size() - 1);
        if (length) std::memcpy(event.port.data(), unit.data(), length);
        event.direction = MidiMonitorDirection::In;
        event.source = MidiMonitorSource::I2c;
        event.type = MidiMonitorType::Other;
        event.status = 0x03;
        event.first = key;
        wire_.push(event);
    }

    template<class Receive>
    uint64_t drain(Receive&& receive) {
        const auto wire_dropped = wire_.drain(receive);
        return wire_dropped + sequence_.drain(receive);
    }

private:
    using Clock = std::chrono::steady_clock;

    static MidiMonitorEvent message(MidiMonitorDirection dir, MidiMonitorSource src, uint64_t us,
                                    uint8_t status, uint8_t first, uint8_t second) {
        MidiMonitorEvent event{};
        event.us = us;
        event.status = status;
        event.first = first;
        event.second = second;
        event.direction = dir;
        event.source = src;
        const auto kind = status & 0xf0;
        event.channel = status < 0xf0 ? (status & 15) + 1 : 0;
        event.type = kind == 0x80 || kind == 0x90 ? MidiMonitorType::Notes :
                     kind == 0xb0 ? MidiMonitorType::Cc : MidiMonitorType::Other;
        return event;
    }

    struct Ring {
        void push(const MidiMonitorEvent& event) {
            const auto head = write.load(std::memory_order_relaxed);
            if (head - read.load(std::memory_order_acquire) == capacity) {
                dropped.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            events[head % capacity] = event;
            write.store(head + 1, std::memory_order_release);
        }

        template<class Receive>
        uint64_t drain(Receive& receive) {
            const auto end = write.load(std::memory_order_acquire);
            auto tail = read.load(std::memory_order_relaxed);
            while (tail != end) {
                receive(events[tail % capacity]);
                ++tail;
            }
            read.store(tail, std::memory_order_release);
            return dropped.exchange(0, std::memory_order_relaxed);
        }

        std::array<MidiMonitorEvent, capacity> events{};
        std::atomic<uint32_t> write{0}, read{0}, dropped{0};
    };

    const Clock::time_point start_ = Clock::now();
    Ring wire_, sequence_;
};

// Monitor at the wire boundary, before the musical and DX-7 paths split.
// Each open input owns its own running status and in-progress system message.
class MidiMonitorInput {
public:
    void record(MidiMonitorLog& log, std::string_view port, const uint8_t* bytes,
                size_t count, uint64_t us) {
        const auto emit = [&](uint8_t status, uint8_t first = 0, uint8_t second = 0,
                              uint32_t sysex_bytes = 0) {
            log.wire(MidiMonitorDirection::In, port, us, status, first, second, sysex_bytes);
        };
        for (size_t i = 0; i < count; ++i) {
            const auto byte = bytes[i];
            if (byte >= 0xf8) {
                emit(byte);
                continue;
            }
            if (byte & 0x80) {
                if (byte == 0xf7 && sysex_bytes_) {
                    emit(0xf0, 0, 0, sysex_bytes_ + 1);
                    sysex_bytes_ = 0;
                    continue;
                }
                sysex_bytes_ = byte == 0xf0 ? 1 : 0;
                common_ = byte >= 0xf1 && byte <= 0xf3 ? byte : 0;
                common_count_ = 0;
                if (byte >= 0xf4) emit(byte);
            } else if (sysex_bytes_) {
                if (sysex_bytes_ < UINT32_MAX - 1) ++sysex_bytes_;
                continue;
            } else if (common_) {
                if (common_ == 0xf2 && common_count_++ == 0) {
                    common_first_ = byte;
                } else {
                    if (common_ == 0xf2) emit(common_, common_first_, byte);
                    else emit(common_, byte);
                    common_ = 0;
                }
                continue;
            }
            MidiBytesMessage message{};
            if (midi_bytes_feed(&channel_, byte, &message))
                emit(message.status, message.first, message.second);
        }
    }

private:
    MidiBytesParser channel_{};
    uint32_t sysex_bytes_ = 0;
    uint8_t common_ = 0, common_count_ = 0, common_first_ = 0;
};

} // namespace platform
