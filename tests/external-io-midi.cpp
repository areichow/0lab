// SPDX-License-Identifier: MIT
// Deterministic regression for ExternalIo dedicated controller descriptor ownership:
// insertion, vector reallocation, removal, missed try_midi_output() snapshots under
// lock contention, and actual PTY disconnect/reconnect.
#include "external_io.h"
#include "i2c_encoder.h"
#include "pattern.h"
#include "polyphonic/session.h"
#include "polyphonic/track_file.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <pty.h>
#include <string>
#include <termios.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

struct RawPty {
    int master = -1, slave = -1;
    std::string path;

    void open(bool nonblock_master = false) {
        close();
        char name[128]{};
        assert(::openpty(&master, &slave, name, nullptr, nullptr) == 0);
        termios tio{};
        assert(::tcgetattr(slave, &tio) == 0);
        ::cfmakeraw(&tio);
        assert(::tcsetattr(slave, TCSANOW, &tio) == 0);
        if (nonblock_master) {
            const int flags = ::fcntl(master, F_GETFL, 0);
            assert(flags >= 0 && ::fcntl(master, F_SETFL, flags | O_NONBLOCK) == 0);
        }
        path = name;
    }

    void close() {
        if (master >= 0) ::close(master);
        if (slave >= 0) ::close(slave);
        master = slave = -1;
    }

    RawPty() = default;
    RawPty(const RawPty&) = delete;
    RawPty& operator=(const RawPty&) = delete;
    RawPty(RawPty&& other) noexcept
        : master(std::exchange(other.master, -1)),
          slave(std::exchange(other.slave, -1)),
          path(std::move(other.path)) {}
    ~RawPty() { close(); }
};

static bool wait_for(std::function<bool()> predicate, std::chrono::milliseconds timeout = 4000ms) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate()) return true;
        std::this_thread::sleep_for(5ms);
    }
    return predicate();
}

static void render_once(model::Pattern& pattern) {
    std::array<int16_t, PHRASE_BLOCK * 2> audio{};
    for (int tries = 0; tries < 200; ++tries) {
        if (pattern.try_render(audio.data(), PHRASE_BLOCK, nullptr, 2)) {
            pattern.midi.presented.store(pattern.midi.rendered.load(std::memory_order_relaxed),
                                         std::memory_order_release);
            return;
        }
        std::this_thread::sleep_for(1ms);
    }
    assert(false && "render_once timed out waiting for pattern lock");
}

static void write_bytes(int fd, std::initializer_list<uint8_t> bytes) {
    const std::vector<uint8_t> data(bytes);
    const auto wrote = ::write(fd, data.data(), data.size());
    assert(wrote == ssize_t(data.size()));
}

static void drain_wire(int fd, std::vector<uint8_t>& out) {
    uint8_t buf[256];
    for (;;) {
        const auto n = ::read(fd, buf, sizeof buf);
        if (n <= 0) break;
        out.insert(out.end(), buf, buf + n);
    }
}

static bool has_msg(const std::vector<uint8_t>& wire, uint8_t a, uint8_t b, uint8_t c) {
    const uint8_t needle[]{a, b, c};
    return std::search(wire.begin(), wire.end(), needle, needle + 3) != wire.end();
}

static void midi_monitor_burst() {
    using namespace platform;
    MidiMonitorLog log;
    MidiMonitorInput primary, dedicated;
    const uint8_t first[] = {0x92, 60, 0xf8};
    const uint8_t second[] = {0xb9, 74, 93};
    const uint8_t rest[] = {96, 60, 0, 0xf2, 3, 1, 0xf0, 0x43, 0xf8, 0x01, 0xf7};
    primary.record(log, "primary", first, sizeof first, 10);
    dedicated.record(log, "dedicated", second, sizeof second, 11);
    primary.record(log, "primary", rest, sizeof rest, 12);
    std::vector<MidiMonitorEvent> messages;
    assert(log.drain([&](const auto& event) { messages.push_back(event); }) == 0);
    assert(messages.size() == 7);
    assert(messages[0].status == 0xf8 && messages[0].channel == 0 && messages[0].us == 10);
    assert(messages[1].type == MidiMonitorType::Cc && messages[1].channel == 10 &&
           std::strcmp(messages[1].port.data(), "dedicated") == 0);
    assert(messages[2].status == 0x92 && messages[2].first == 60 && messages[2].second == 96);
    assert(messages[3].type == MidiMonitorType::Notes && messages[3].second == 0);
    assert(messages[4].status == 0xf2 && messages[4].first == 3 && messages[4].second == 1);
    assert(messages[5].status == 0xf8);
    assert(messages[6].status == 0xf0 && messages[6].sysex_bytes == 4);

    constexpr uint32_t sent = 10000;
    std::thread wire([&] {
        for (uint32_t i = 0; i < sent; ++i)
            log.wire(MidiMonitorDirection::In, "burst", i, 0xb0, 74, i % 128);
    });
    std::thread sequence([&] {
        for (uint32_t i = 0; i < sent; ++i) log.automation(1, 1, 2, float(i));
    });
    wire.join();
    sequence.join();
    uint32_t cc = 0, automation = 0;
    const auto dropped = log.drain([&](const MidiMonitorEvent& e) {
        if (e.source == MidiMonitorSource::External) {
            assert(e.type == MidiMonitorType::Cc && e.us == cc && e.second == cc % 128);
            ++cc;
        } else {
            assert(e.type == MidiMonitorType::Automation && e.value == float(automation));
            ++automation;
        }
    });
    assert(cc == MidiMonitorLog::capacity && automation == MidiMonitorLog::capacity);
    assert(dropped == 2 * sent - cc - automation);
    assert(log.drain([](const auto&) { assert(false); }) == 0);
    log.sequence(1, 0xb0, 74, 63);
    assert(log.drain([&](const auto& event) {
        assert(event.type == MidiMonitorType::Cc && event.source == MidiMonitorSource::Internal);
        ++cc;
    }) == 0);
    assert(cc == MidiMonitorLog::capacity + 1);
}

int main() {
    midi_monitor_burst();
    RawPty primary, other_primary, ctl1, ctl2, ctl3, out_pty;
    primary.open();
    other_primary.open();
    ctl1.open();
    ctl2.open();
    ctl3.open();
    out_pty.open(true);

    model::Pattern pattern;
    assert(pattern.activate_polyphonic(true));
    int t0 = -1, t1 = -1, ext_track = -1;
    InstrumentParameter d_cut{}, d_res{}, d_t1_cut{};
    pattern.with_polyphonic([&](model::PolyphonicSession& session) {
        LabProject settings{};
        auto project = model::track_project_example(settings);
        settings.midi = 1;
        assert(session.install_tracks(settings, std::move(project)));
        t0 = session.seq.project.order[0];
        t1 = session.seq.project.order[1];
        ext_track = session.add_track(ENGINE_MIDI, "ExtThru");
        assert(ext_track >= 0);
        assert(session.change_output(ext_track, out_pty.path.c_str(), 4, true));
        session.change_channel(ext_track, 3);
        d_cut = session.descriptor(t0).parameters[AMY_PARAM_CUTOFF];
        d_res = session.descriptor(t0).parameters[AMY_PARAM_RESONANCE];
        d_t1_cut = session.descriptor(t1).parameters[AMY_PARAM_CUTOFF];

        const auto add_route = [&](int track, int addr, uint8_t cc, uint8_t ch, const std::string& port) {
            model::CcRoute route{};
            route.address = uint16_t(addr);
            route.cc = cc;
            route.channel = ch;
            route.scope = model::CcRouteScope::Track;
            route.depth = 1.0f;
            route.offset = 0.0f;
            std::strncpy(route.source.data(), port.c_str(), route.source.size() - 1);
            assert(session.tracks->parts[track].cc_routes.set(route));
        };
        add_route(t0, AMY_PARAM_CUTOFF, 20, 10, ctl1.path);
        add_route(t0, AMY_PARAM_RESONANCE, 21, 11, ctl2.path);
        add_route(t1, AMY_PARAM_CUTOFF, 22, 12, ctl3.path);
    });

    platform::ExternalIo io(pattern);
    model::ExternalSettings ext{};
    ext.midi_in = true;
    ext.source = primary.path;
    ext.destination = out_pty.path;
    io.configure(ext);

    const auto control_is = [&](int track, int param, int expected) {
        render_once(pattern);
        int value = -1;
        pattern.inspect_polyphonic([&](const model::PolyphonicSession& s) {
            value = int(s.control_base(track, param));
        });
        return value == expected;
    };

    // 1. Insertion & vector reallocation across 3 dedicated controller ports.
    assert(wait_for([&] { return io.status().input && io.status().input_name == primary.path; }));
    std::this_thread::sleep_for(80ms);
    write_bytes(ctl1.master, {0xb9, 20, 127});
    write_bytes(ctl2.master, {0xba, 21, 127});
    write_bytes(ctl3.master, {0xbb, 22, 127});
    assert(wait_for([&] {
        return control_is(t0, AMY_PARAM_CUTOFF, d_cut.maximum) &&
               control_is(t0, AMY_PARAM_RESONANCE, d_res.maximum) &&
               control_is(t1, AMY_PARAM_CUTOFF, d_t1_cut.maximum);
    }));

    // 2. Missed try_midi_output() snapshots under sustained lock contention preserve all open ports.
    pattern.with_polyphonic([&](model::PolyphonicSession&) {
        // Hold pattern mutex across ~30 ExternalIo poll/sync iterations.
        std::this_thread::sleep_for(160ms);
        write_bytes(ctl1.master, {0xb9, 20, 0});
        write_bytes(ctl2.master, {0xba, 21, 0});
        write_bytes(ctl3.master, {0xbb, 22, 0});
        std::this_thread::sleep_for(60ms);
    });
    assert(wait_for([&] {
        return control_is(t0, AMY_PARAM_CUTOFF, d_cut.minimum) &&
               control_is(t0, AMY_PARAM_RESONANCE, d_res.minimum) &&
               control_is(t1, AMY_PARAM_CUTOFF, d_t1_cut.minimum);
    }));

    // 3. Removal of middle port (ctl2) leaves ctl1 and ctl3 descriptors open and valid.
    pattern.with_polyphonic([&](model::PolyphonicSession& s) {
        assert(s.tracks->parts[t0].cc_routes.remove(AMY_PARAM_RESONANCE));
    });
    std::this_thread::sleep_for(80ms);
    write_bytes(ctl1.master, {0xb9, 20, 127});
    write_bytes(ctl3.master, {0xbb, 22, 127});
    assert(wait_for([&] {
        return control_is(t0, AMY_PARAM_CUTOFF, d_cut.maximum) &&
               control_is(t1, AMY_PARAM_CUTOFF, d_t1_cut.maximum);
    }));

    // 4. Actual PTY disconnect & reconnect of ctl1 while primary holds a note.
    std::vector<uint8_t> wire;
    write_bytes(primary.master, {0x92, 0x3c, 0x64});
    assert(wait_for([&] {
        render_once(pattern);
        drain_wire(out_pty.master, wire);
        return has_msg(wire, 0x93, 0x3c, 0x64);
    }));
    bool primary_in = false, dedicated_in = false, wire_out = false;
    assert(pattern.midi_monitor.drain([&](const auto& event) {
        const std::string_view port(event.port.data());
        primary_in |= port == primary.path && event.direction == platform::MidiMonitorDirection::In &&
                      event.status == 0x92 && event.first == 0x3c && event.second == 0x64;
        dedicated_in |= port == ctl1.path && event.source == platform::MidiMonitorSource::External &&
                        event.status == 0xb9 && event.first == 20;
        wire_out |= port == out_pty.path && event.direction == platform::MidiMonitorDirection::Out &&
                    event.status == 0x93 && event.first == 0x3c && event.second == 0x64;
    }) == 0);
    assert(primary_in && dedicated_in && wire_out);

    const std::string saved_path = ctl1.path;
    write_bytes(ctl1.master, {0xb9, 20}); // partial message before disconnect
    std::this_thread::sleep_for(50ms);
    ctl1.close();
    std::this_thread::sleep_for(120ms);
    render_once(pattern);
    std::this_thread::sleep_for(60ms);
    drain_wire(out_pty.master, wire);
    assert(!has_msg(wire, 0x83, 0x3c, 0x00));

    // Recreate the same PTY node and verify ctl1 reopens on rescan and ignores stale byte.
    std::vector<RawPty> spare;
    bool reopened_node = false;
    for (int i = 0; i < 64; ++i) {
        RawPty probe;
        probe.open();
        if (probe.path == saved_path) {
            ctl1.master = std::exchange(probe.master, -1);
            ctl1.slave = std::exchange(probe.slave, -1);
            ctl1.path = std::move(probe.path);
            reopened_node = true;
            break;
        }
        spare.push_back(std::move(probe));
    }
    assert(reopened_node);
    spare.clear();
    io.rescan();
    std::this_thread::sleep_for(150ms);
    write_bytes(ctl1.master, {0}); // stale byte must not complete old partial CC
    std::this_thread::sleep_for(80ms);
    assert(control_is(t0, AMY_PARAM_CUTOFF, d_cut.maximum));
    write_bytes(ctl1.master, {0xb9, 20, 0}); // fresh CC works after reconnect
    assert(wait_for([&] { return control_is(t0, AMY_PARAM_CUTOFF, d_cut.minimum); }));

    // Primary note release still releases at the originating source.
    write_bytes(primary.master, {0x82, 0x3c, 0x00});
    assert(wait_for([&] {
        render_once(pattern);
        drain_wire(out_pty.master, wire);
        return has_msg(wire, 0x83, 0x3c, 0x00);
    }));

    // 5. Primary PTY disconnect & reconnect (Ordering A: render consumes disconnect before reopen).
    wire.clear();
    write_bytes(primary.master, {0x92, 0x46, 0x64, 0x92, 0x47}); // held note + partial Note On
    std::this_thread::sleep_for(40ms);
    write_bytes(ctl1.master, {0xb9, 20});                        // parks primary; keeps partial CC
    assert(wait_for([&] {
        render_once(pattern);
        drain_wire(out_pty.master, wire);
        return has_msg(wire, 0x93, 0x46, 0x64);
    }));
    const std::string primary_path = primary.path;
    primary.close();
    assert(wait_for([&] { return io.status().input_name.empty(); }));
    assert(wait_for([&] {
        render_once(pattern);
        drain_wire(out_pty.master, wire);
        return has_msg(wire, 0x83, 0x46, 0x00);
    }));
    // Dedicated controller retained its own partial CC parser across primary disconnect.
    write_bytes(ctl1.master, {127});
    assert(wait_for([&] { return control_is(t0, AMY_PARAM_CUTOFF, d_cut.maximum); }));
    // Reattach primary on the same PTY node and verify partial Note On & running status are cleared.
    bool reopened_primary = false;
    for (int i = 0; i < 64; ++i) {
        RawPty probe;
        probe.open();
        if (probe.path == primary_path) {
            primary.master = std::exchange(probe.master, -1);
            primary.slave = std::exchange(probe.slave, -1);
            primary.path = std::move(probe.path);
            reopened_primary = true;
            break;
        }
        spare.push_back(std::move(probe));
    }
    assert(reopened_primary);
    spare.clear();
    io.rescan();
    assert(wait_for([&] { return io.status().input_name == primary.path; }));
    wire.clear();
    write_bytes(primary.master, {0x64});       // lone byte must not complete old 92 47
    write_bytes(primary.master, {0x48, 0x64}); // must not complete via old running status
    std::this_thread::sleep_for(80ms);
    render_once(pattern);
    std::this_thread::sleep_for(40ms);
    drain_wire(out_pty.master, wire);
    assert(!has_msg(wire, 0x93, 0x47, 0x64) && !has_msg(wire, 0x93, 0x48, 0x64));
    write_bytes(primary.master, {0x92, 0x49, 0x64, 0x82, 0x49, 0x00});
    assert(wait_for([&] {
        render_once(pattern);
        drain_wire(out_pty.master, wire);
        return has_msg(wire, 0x93, 0x49, 0x64) && has_msg(wire, 0x83, 0x49, 0x00);
    }));

    // 6. Primary switch (Ordering B: worker publishes new primary BEFORE render consumes disconnect).
    wire.clear();
    write_bytes(primary.master, {0x92, 0x4a, 0x64, 0x92, 0x4b}); // held note + partial Note On
    std::this_thread::sleep_for(40ms);
    write_bytes(ctl1.master, {0xb9, 20, 0});                     // parks primary
    assert(wait_for([&] {
        render_once(pattern);
        drain_wire(out_pty.master, wire);
        return has_msg(wire, 0x93, 0x4a, 0x64) && control_is(t0, AMY_PARAM_CUTOFF, d_cut.minimum);
    }));
    const unsigned overflows_before = pattern.external_midi.overflows();
    model::ExternalSettings ext_other = ext;
    ext_other.source = other_primary.path;
    io.configure(ext_other);
    // Wait until the worker has disconnected primary AND published other_primary before rendering!
    assert(wait_for([&] { return io.status().input_name == other_primary.path; }));
    std::this_thread::sleep_for(40ms);
    write_bytes(other_primary.master, {0x92, 0x4c, 0x64});
    std::this_thread::sleep_for(40ms);
    assert(pattern.external_midi.overflows() == overflows_before);
    wire.clear();
    assert(wait_for([&] {
        render_once(pattern);
        drain_wire(out_pty.master, wire);
        return has_msg(wire, 0x83, 0x4a, 0x00) && has_msg(wire, 0x93, 0x4c, 0x64);
    }));
    assert(!has_msg(wire, 0x83, 0x4c, 0x00));
    // Switch back to primary without rendering other_primary's disconnect first, then send stale bytes.
    io.configure(ext);
    assert(wait_for([&] { return io.status().input_name == primary.path; }));
    std::this_thread::sleep_for(40ms);
    assert(pattern.external_midi.overflows() == overflows_before);
    wire.clear();
    write_bytes(primary.master, {0x64});       // lone byte must not complete parked 92 4b
    write_bytes(primary.master, {0x4d, 0x64}); // must not reuse old running status
    assert(wait_for([&] {
        render_once(pattern);
        drain_wire(out_pty.master, wire);
        return has_msg(wire, 0x83, 0x4c, 0x00);
    }));
    std::this_thread::sleep_for(40ms);
    render_once(pattern);
    drain_wire(out_pty.master, wire);
    assert(!has_msg(wire, 0x93, 0x4b, 0x64) && !has_msg(wire, 0x93, 0x4d, 0x64));
    write_bytes(primary.master, {0x92, 0x4e, 0x64, 0x82, 0x4e, 0x00});
    assert(wait_for([&] {
        render_once(pattern);
        drain_wire(out_pty.master, wire);
        return has_msg(wire, 0x93, 0x4e, 0x64) && has_msg(wire, 0x83, 0x4e, 0x00);
    }));

    // Verify Grove 5V power and I2C1 mux are enabled for /dev/i2c-1 and cleanly restored on disable/exit.
    {
        namespace fs = std::filesystem;
        const auto fake_leds = fs::temp_directory_path() / ("0lab-grove-" + std::to_string(::getpid()));
        fs::create_directories(fake_leds / "grove_5v_out");
        fs::create_directories(fake_leds / "grove_fun");
        const auto power = fake_leds / "grove_5v_out" / "brightness";
        const auto mux = fake_leds / "grove_fun" / "brightness";
        const auto write_text = [](const fs::path& p, const char* text) {
            std::ofstream out(p, std::ios::trunc);
            out << text;
        };
        const auto read_int = [](const fs::path& p) {
            std::ifstream in(p);
            int value = -1;
            in >> value;
            return value;
        };
        write_text(power, "0\n");
        write_text(mux, "0\n");
        ::setenv("ZEROACID_GROVE_LEDS_DIR", fake_leds.c_str(), 1);
        {
            model::Pattern grove_pattern;
            platform::ExternalIo grove_io(grove_pattern);
            model::ExternalSettings enc_settings{};
            enc_settings.encoder = true;
            enc_settings.encoder_bus = "/dev/i2c-1";
            grove_io.configure(enc_settings);
            assert(wait_for([&] { return read_int(power) == 1 && read_int(mux) == 1; }));

            // Switching to another bus restores lines we enabled.
            enc_settings.encoder_bus = "/dev/i2c-2";
            grove_io.configure(enc_settings);
            assert(wait_for([&] { return read_int(power) == 0 && read_int(mux) == 0; }));

            // Pre-enabled power stays on after disable/exit; mux we enabled restores to 0.
            write_text(power, "1\n");
            enc_settings.encoder_bus = "/dev/i2c-1";
            grove_io.configure(enc_settings);
            assert(wait_for([&] { return read_int(power) == 1 && read_int(mux) == 1; }));

            enc_settings.encoder = false;
            grove_io.configure(enc_settings);
            assert(wait_for([&] { return read_int(power) == 1 && read_int(mux) == 0; }));
        }
        ::unsetenv("ZEROACID_GROVE_LEDS_DIR");
        fs::remove_all(fake_leds);
    }

    // Verify PaHUB2.1 (0x70) auto-discovery, multi-unit polling, <=4-byte read invariant,
    // dial button Fine toggle, and 0x00 hub channel isolation.
    {
        struct FakeEncoder {
            uint8_t fw = 1;
            std::array<int32_t, 8> counters{};
            std::array<uint8_t, 8> buttons{1, 1, 1, 1, 1, 1, 1, 1};
            std::array<std::array<uint8_t, 3>, 8> leds{};
            uint8_t reg = 0;
        };
        struct FakeI2c final : platform::I2cTransport {
            bool has_hub = true;
            uint8_t hub_addr = 0x70;
            uint8_t hub_mask = 0;
            uint8_t slave = 0;
            std::array<bool, 6> present{true, false, true, false, false, false}; // P0 and P2
            std::array<FakeEncoder, 6> units{};
            int cardkb_ch = 4; // CardKB on P4 at 0x5F
            uint8_t cardkb_pending_key = 0;
            size_t max_read = 0;
            int idle_isolations = 0;

            FakeEncoder* active_unit() {
                if (slave != 0x41) return nullptr;
                for (int ch = 0; ch < 6; ++ch)
                    if ((hub_mask & (1u << ch)) && present[ch]) return &units[ch];
                return nullptr;
            }
            bool select_slave(uint8_t addr) override { slave = addr; return true; }
            bool write_bytes(const uint8_t* data, size_t len) override {
                if (has_hub && slave == hub_addr && len == 1) {
                    hub_mask = data[0];
                    if (hub_mask == 0) ++idle_isolations;
                    return true;
                }
                auto* u = active_unit();
                if (!u || len == 0) return false;
                if (len == 1) { u->reg = data[0]; return true; }
                if (len == 4 && data[0] >= 0x70 && data[0] < 0x88 && ((data[0] - 0x70) % 3) == 0) {
                    const int idx = (data[0] - 0x70) / 3;
                    u->leds[idx] = {data[1], data[2], data[3]};
                    return true;
                }
                return false;
            }
            bool read_bytes(uint8_t* data, size_t len) override {
                max_read = std::max(max_read, len);
                assert(len <= 4); // Hardware invariant: Unit 8Encoder fw=01 wedges >4-byte reads!
                if (has_hub && slave == hub_addr && len == 1) {
                    data[0] = hub_mask;
                    return true;
                }
                if (slave == 0x5F && len == 1 && (hub_mask & (1u << cardkb_ch))) {
                    data[0] = cardkb_pending_key;
                    cardkb_pending_key = 0;
                    return true;
                }
                auto* u = active_unit();
                if (!u) return false;
                if (len == 1) {
                    if (u->reg == 0xFE) { data[0] = u->fw; return true; }
                    if (u->reg == 0xFF) { data[0] = 0x41; return true; }
                    if (u->reg >= 0x50 && u->reg < 0x58) { data[0] = u->buttons[u->reg - 0x50]; return true; }
                    return false;
                }
                if (len == 4 && u->reg < 0x20 && (u->reg % 4) == 0) {
                    const uint32_t v = static_cast<uint32_t>(u->counters[u->reg / 4]);
                    data[0] = v & 0xFF;
                    data[1] = (v >> 8) & 0xFF;
                    data[2] = (v >> 16) & 0xFF;
                    data[3] = (v >> 24) & 0xFF;
                    return true;
                }
                return false;
            }
            void sleep_ms(int) override {}
        } bus;

        const auto discovered = platform::discover_i2c_encoders(bus);
        assert(discovered.hub_detected && discovered.hub_address == 0x70);
        assert(discovered.units.size() == 2);
        assert(discovered.units[0].id == "p0@41" && discovered.units[0].label == "P0" && discovered.units[0].hub_channel == 0);
        assert(discovered.units[1].id == "p2@41" && discovered.units[1].label == "P2" && discovered.units[1].hub_channel == 2);
        assert(discovered.cardkbs.size() == 1);
        assert(discovered.cardkbs[0].id == "p4@5f" && discovered.cardkbs[0].label == "P4" && discovered.cardkbs[0].hub_channel == 4);
        assert(bus.hub_mask == 0); // Isolated after discovery!

        platform::I2cEncoderBankPoller poller;
        poller.configure(discovered);
        auto now = platform::I2cEncoderBankPoller::Clock::now();
        auto wake = now;
        int frames_p0 = 0, frames_p2 = 0;
        int32_t observed_delta_p0_d3 = 0;
        bool observed_fine_click_p2_d1 = false;
        bool observed_fine_click_p2_d7_single_round = false;
        const auto cb = [&](platform::I2cEncoderUnit& unit,
                            const uint8_t (&raw)[32],
                            std::array<int32_t, 8>& prev,
                            bool seeded,
                            const std::array<int32_t, 8>& deltas,
                            const std::array<bool, 8>& clicks,
                            platform::I2cEncoderBankPoller::Colors& next_colors) {
            for (int i = 0; i < 8; ++i) {
                const uint8_t* p = raw + i * 4;
                prev[i] = static_cast<int32_t>(uint32_t(p[0]) | (uint32_t(p[1]) << 8) |
                                               (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24));
                next_colors[i] = unit.fine[i] ? std::array<uint8_t, 3>{48, 48, 72}
                                              : std::array<uint8_t, 3>{24, 48, 72};
            }
            if (unit.id == "p0@41") {
                ++frames_p0;
                if (seeded) observed_delta_p0_d3 += deltas[3];
            } else if (unit.id == "p2@41") {
                ++frames_p2;
                if (seeded && clicks[1]) observed_fine_click_p2_d1 = true;
                if (seeded && frames_p2 == 2 && clicks[7]) observed_fine_click_p2_d7_single_round = true;
            }
        };

        // Run first full cycle (seed both units + write initial LEDs + isolate hub)
        for (int step = 0; step < 160 && (frames_p0 < 1 || frames_p2 < 1 || bus.hub_mask != 0); ++step) {
            assert(poller.step(bus, now, wake, cb));
            now = wake;
        }
        assert(frames_p0 == 1 && frames_p2 == 1 && bus.hub_mask == 0);
        assert((bus.units[0].leds[0] == std::array<uint8_t, 3>{24, 48, 72}));
        assert((bus.units[2].leds[7] == std::array<uint8_t, 3>{24, 48, 72}));

        // Twist P0 dial 3 by +4, press P2 dial 1 & dial 7 buttons (active-low -> 0), and press 'a' on P4 CardKB
        bus.units[0].counters[3] = 4;
        bus.units[2].buttons[1] = 0;
        bus.units[2].buttons[7] = 0;
        bus.cardkb_pending_key = 'a';
        uint8_t observed_kb_key = 0;
        const auto kb_cb = [&](platform::I2cCardKbUnit& kb, uint8_t key) {
            if (kb.id == "p4@5f") observed_kb_key = key;
        };
        for (int step = 0; step < 200; ++step) {
            assert(poller.step(bus, now, wake, cb, kb_cb));
            now = wake;
        }
        assert(observed_delta_p0_d3 == 4);
        assert(observed_fine_click_p2_d1);
        assert(observed_fine_click_p2_d7_single_round);
        assert(observed_kb_key == 'a');
        const auto snap = poller.snapshot();
        assert(snap[0].last_dial == 3 && !snap[0].fine[3]);
        assert(snap[1].fine[1] && snap[1].fine[7] && snap[1].last_dial == 7 && snap[1].last_fine);
        const auto kb_snap = poller.cardkb_snapshot();
        assert(kb_snap.size() == 1 && kb_snap[0].last_key == 'a');
        assert((bus.units[2].leds[1] == std::array<uint8_t, 3>{48, 48, 72}));
        assert(bus.max_read == 4);
    }

    // WP 5.20 Stage 2: 8ENC Learn (1..N internal fan-out, Add/Replace, depth/offset, Fine step),
    // 8ENC -> 1..N outgoing MIDI CC with deduplication, explicit-only unmapped dials, and .0tr v22 round-trip.
    {
        using namespace model;
        LabProject settings{};
        lab_project_init(&settings);
        auto project = track_project_blank(settings);
        auto session = std::make_unique<PolyphonicSession>(instrument::make_amy());
        assert(session->prepare() && session->install_tracks(settings, std::move(project)));
        auto& s = *session;
        s.set_default_midi_output("/dev/pts/99");

        const int cutoff = AMY_PARAM_CUTOFF;
        const int reso = AMY_PARAM_RESONANCE;
        const float initial_cutoff = s.control_base(0, cutoff);
        std::array<std::array<uint8_t, 3>, 8> leds{};
        std::array<bool, 8> fine{}, clicks{};
        int last_d = -1, last_v = 0;

        // 1. Turning an unmapped dial must NOT mutate track parameters (explicit routes only) and leaves LED OFF.
        s.i2c_encoder_frame("p0@41", {5, 0, 0, 0, 0, 0, 0, 0}, fine, clicks, leds, last_d, last_v);
        assert(s.control_value(0, cutoff) == initial_cutoff);
        assert(s.last_i2c_unit() == "p0@41" && s.last_i2c_dial() == 0);
        assert((leds[0] == std::array<uint8_t, 3>{0, 0, 0})); // Unmapped LED completely off
        fine[0] = true;
        s.i2c_encoder_frame("p0@41", {0, 0, 0, 0, 0, 0, 0, 0}, fine, clicks, leds, last_d, last_v);
        assert((leds[0] == std::array<uint8_t, 3>{0, 0, 0})); // Still off even if Fine toggled
        fine[0] = false;

        // 2. Learn dial 0 onto Track 0 Cutoff, then twist dial 0 -> updates Cutoff and lights cobalt LED.
        s.learn_cc(0, cutoff);
        assert(s.learning_cc(0, cutoff));
        s.i2c_encoder_frame("p0@41", {1, 0, 0, 0, 0, 0, 0, 0}, fine, clicks, leds, last_d, last_v);
        assert(!s.learning_cc(0, cutoff));
        CcRoute learned{};
        assert(s.control_route(0, cutoff, learned));
        assert(learned.source_kind == CcRouteSource::I2cEncoder && learned.cc == 0);
        assert(std::string(learned.source.data()) == "p0@41");
        assert(leds[0][2] > leds[0][0] && leds[0][2] > 0); // Auto cobalt (blue-dominant)
        assert((leds[1] == std::array<uint8_t, 3>{0, 0, 0})); // Unmapped dial 1 stays off

        // Twist dial 0 up by +5 clicks (default step=2 -> +10 dial units) and verify Cutoff rises.
        const float before_twist = s.control_value(0, cutoff);
        s.i2c_encoder_frame("p0@41", {5, 0, 0, 0, 0, 0, 0, 0}, fine, clicks, leds, last_d, last_v);
        assert(s.control_value(0, cutoff) > before_twist);

        // 3. Learn same dial 0 onto Track 0 Resonance -> triggers collision -> Add fan-out + inverted depth.
        s.learn_cc(0, reso);
        s.i2c_encoder_frame("p0@41", {1, 0, 0, 0, 0, 0, 0, 0}, fine, clicks, leds, last_d, last_v);
        PolyphonicSession::LearnConflict conflict{};
        assert(s.learn_conflict(conflict));
        assert(conflict.source_kind == CcRouteSource::I2cEncoder && conflict.cc == 0 && conflict.others == 1);
        assert(s.resolve_learn_conflict(false)); // Add (keep fan-out)
        assert(s.set_route_shape(0, reso, -1.0f, 1.0f)); // Inverted: high dial -> low reso
        assert(s.route_collision_count(0, cutoff, 0, 0, "p0@41", nullptr, CcRouteSource::I2cEncoder) == 1);

        // 4. Add 2 outgoing MIDI CC routes on dial 0 (normal CC 74 Ch 3 + inverted CC 71 Ch 4) -> mixed LED.
        const uint32_t m1 = s.add_i2c_midi_route("p0@41", 0, "", 3, 74);
        const uint32_t m2 = s.add_i2c_midi_route("p0@41", 0, "/dev/pts/98", 4, 71);
        assert(m1 > 0 && m2 > m1);
        assert(s.set_i2c_midi_route_shape(m2, -1.0f, 1.0f));
        assert(s.set_i2c_unit_step("p0@41", 4)); // Fast step = 4

        // Turn dial 0 with Fine=true -> uses step 1 instead of 4, emits 2 MIDI CC packets, mixed amber LED!
        fine[0] = true;
        const int prev_v = s.i2c_dial_value("p0@41", 0);
        s.i2c_encoder_frame("p0@41", {2, 0, 0, 0, 0, 0, 0, 0}, fine, clicks, leds, last_d, last_v);
        assert(s.i2c_dial_value("p0@41", 0) == std::min(127, prev_v + 2));
        assert(leds[0][0] > leds[0][1] && leds[0][1] > leds[0][2]); // Auto amber (mixed internal + MIDI out)
        GrooveMidiPacket pkt{};
        int sent_74 = -1, sent_71 = -1;
        while (s.pop_midi_output(100000, pkt)) {
            if (pkt.bytes[0] == 0xB2 && pkt.bytes[1] == 74) sent_74 = pkt.bytes[2];
            if (pkt.bytes[0] == 0xB3 && pkt.bytes[1] == 71) sent_71 = pkt.bytes[2];
        }
        assert(sent_74 == s.i2c_dial_value("p0@41", 0));
        assert(sent_71 == 127 - sent_74);

        // 4b. Custom per-dial RGB LED color, MIDI-value brightness scaling (0 < 64 < 127), and transient preview.
        fine[0] = false;
        const uint32_t custom_rgb = pack_i2c_led_rgb(255, 64, 16);
        assert(s.set_i2c_dial_color("p0@41", 0, custom_rgb));
        assert(s.i2c_dial_color("p0@41", 0) == custom_rgb);
        // Drive dial 0 to 0, ~64, and 127 and check monotonic brightness scaling with visible mapped floor at 0.
        s.i2c_encoder_frame("p0@41", {-32, 0, 0, 0, 0, 0, 0, 0}, fine, clicks, leds, last_d, last_v);
        assert(s.i2c_dial_value("p0@41", 0) == 0);
        const auto led_min = leds[0];
        assert(led_min[0] > 0 && led_min[0] < 20); // Mapped floor visible at MIDI 0
        s.i2c_encoder_frame("p0@41", {16, 0, 0, 0, 0, 0, 0, 0}, fine, clicks, leds, last_d, last_v);
        assert(s.i2c_dial_value("p0@41", 0) == 64);
        const auto led_mid = leds[0];
        assert(led_mid[0] > led_min[0] * 3);
        s.i2c_encoder_frame("p0@41", {32, 0, 0, 0, 0, 0, 0, 0}, fine, clicks, leds, last_d, last_v);
        assert(s.i2c_dial_value("p0@41", 0) == 127);
        const auto led_max = leds[0];
        assert(led_max[0] > led_mid[0] && led_max[0] == 128 && led_max[1] > led_max[2]);
        // Transient LED preview must NOT mutate project revision, and clearing restores dial brightness.
        const auto rev_before = s.seq.revision;
        s.set_i2c_led_preview("p0@41", 0, pack_i2c_led_rgb(24, 224, 240));
        assert(s.seq.revision == rev_before);
        s.i2c_encoder_frame("p0@41", {0, 0, 0, 0, 0, 0, 0, 0}, fine, clicks, leds, last_d, last_v);
        assert(leds[0][2] > leds[0][0] && leds[0][1] > leds[0][0]); // Cyan preview
        s.clear_i2c_led_preview();
        s.i2c_encoder_frame("p0@41", {0, 0, 0, 0, 0, 0, 0, 0}, fine, clicks, leds, last_d, last_v);
        assert(leds[0] == led_max);

        // 5. .0tr v22 save/load round-trip preserves I2cEncoder CcRoutes, I2cMidiRoutes, I2cUnitPrefs & dial colors.
        const auto save_path = std::filesystem::temp_directory_path() / ("0lab-wp520-" + std::to_string(::getpid()) + ".0tr");
        assert(!track_file_save(save_path, s.seq.project, *s.tracks, true));
        LabProject reopened_settings{};
        TrackProject reopened_tracks;
        assert(!track_file_load(save_path, reopened_settings, reopened_tracks));
        std::filesystem::remove(save_path);
        const auto* r_cut = reopened_tracks.parts[0].cc_routes.find(cutoff);
        assert(r_cut && r_cut->source_kind == CcRouteSource::I2cEncoder && r_cut->cc == 0 &&
               std::string(r_cut->source.data()) == "p0@41");
        assert(reopened_tracks.i2c_midi_routes.count == 2);
        assert(reopened_tracks.i2c_midi_routes.find(m2) && reopened_tracks.i2c_midi_routes.find(m2)->depth == -1.0f);
        assert(reopened_tracks.i2c_unit_prefs.find("p0@41") && reopened_tracks.i2c_unit_prefs.find("p0@41")->step == 4);
        assert(reopened_tracks.i2c_unit_prefs.find("p0@41")->dial_colors[0] == custom_rgb);
        assert(reopened_tracks.i2c_unit_prefs.find("p0@41")->dial_colors[1] == kI2cLedAuto);

        // 6. MIDI LOG captures Grove I2C 8Encoder dial/button and CardKB inputs with MidiMonitorSource::I2c.
        platform::MidiMonitorLog i2c_log;
        auto logged_session = std::make_unique<PolyphonicSession>(instrument::make_amy(), &i2c_log);
        assert(logged_session->prepare() && logged_session->install_tracks(reopened_settings, std::move(reopened_tracks)));
        clicks[0] = true;
        fine[0] = true;
        logged_session->i2c_encoder_frame("p0@41", {2, 0, 0, 0, 0, 0, 0, 0}, fine, clicks, leds, last_d, last_v);
        i2c_log.i2c_cardkb("p1@5f", 'a');
        int saw_dial = 0, saw_btn = 0, saw_kb = 0;
        i2c_log.drain([&](const platform::MidiMonitorEvent& e) {
            if (e.source != platform::MidiMonitorSource::I2c) return;
            assert(e.direction == platform::MidiMonitorDirection::In);
            if (e.status == 0x01 && std::string(e.port.data()) == "p0@41" && e.first == 0) ++saw_dial;
            if (e.status == 0x02 && std::string(e.port.data()) == "p0@41" && e.first == 0 && e.second == 1) ++saw_btn;
            if (e.status == 0x03 && std::string(e.port.data()) == "p1@5f" && e.first == 'a') ++saw_kb;
        });
        assert(saw_dial == 1 && saw_btn == 1 && saw_kb == 1);

        // 7. LED color carries forward on re-learn & re-source, and routing Undo/Redo works both stopped & playing.
        {
            auto& ls = *logged_session;
            const uint32_t red = pack_i2c_led_rgb(255, 32, 32);
            ls.history.reset(ls, true);
            // Set custom Red on p0@41 dial 0 -> collect history.
            assert(ls.set_i2c_dial_color("p0@41", 0, red));
            ls.history.describe_routing("Set 8ENC LED color");
            ls.prepare_realtime(true);
            assert(ls.i2c_dial_color("p0@41", 0) == red);

            // Re-learn Cutoff from p0@41 dial 0 to p5@41 dial 3 -> Red must carry forward to (p5@41, 3)!
            ls.learn_cc(0, cutoff);
            ls.i2c_encoder_frame("p5@41", {0, 0, 0, 1, 0, 0, 0, 0}, fine, clicks, leds, last_d, last_v);
            ls.prepare_realtime(true);
            CcRoute moved{};
            assert(ls.control_route(0, cutoff, moved));
            assert(moved.source_kind == CcRouteSource::I2cEncoder && moved.cc == 3 &&
                   std::string(moved.source.data()) == "p5@41");
            assert(ls.i2c_dial_color("p5@41", 3) == red);

            // Start transport and verify Undo/Redo of routing & color edits works live while playing!
            ls.toggle_transport();
            assert(ls.playing());
            std::string msg;
            assert(ls.history.is_routing_only(false));
            assert(ls.history.restore(ls, false, msg)); // Undo re-learn live!
            CcRoute undone{};
            assert(ls.control_route(0, cutoff, undone));
            assert(undone.cc == 0 && std::string(undone.source.data()) == "p0@41");
            assert(ls.i2c_dial_color("p0@41", 0) == red);
            assert(ls.i2c_dial_color("p5@41", 3) == kI2cLedAuto);

            assert(ls.history.is_routing_only(false));
            assert(ls.history.restore(ls, false, msg)); // Undo LED color live!
            assert(ls.i2c_dial_color("p0@41", 0) == custom_rgb);

            assert(ls.history.is_routing_only(true));
            assert(ls.history.restore(ls, true, msg)); // Redo LED color live!
            assert(ls.i2c_dial_color("p0@41", 0) == red);
            ls.toggle_transport();
            assert(!ls.playing());
        }

        // 8. WP 5.21b: Unified ControlRegistry, strict Learn type gating, 8ENC buttons, CardKB, v23 persistence & live Undo.
        {
            // 8a. ControlRegistry path parsing & strict kind gating.
            assert(parse_control_path("master.level").kind == ControlKind::Range);
            assert(parse_control_path("transport.bpm").kind == ControlKind::Range);
            assert(parse_control_path("track.1.level").kind == ControlKind::Range);
            assert(parse_control_path("track.1.fx.1.bypass").kind == ControlKind::Toggle);
            assert(parse_control_path("track.1.mute").kind == ControlKind::Toggle);
            assert(parse_control_path("transport.play").kind == ControlKind::Toggle);
            assert(parse_control_path("track.1.pattern.2.queue").kind == ControlKind::Trigger);
            assert(parse_control_path("nav.screen.mixer").kind == ControlKind::Trigger);
            assert(parse_control_path("script.live_fill").kind == ControlKind::Trigger);
            assert(!parse_control_path("track.0.level"));
            assert(!parse_control_path("track.1.fx.5.bypass"));
            assert(!parse_control_path("song.section.0.launch"));
            assert(!parse_control_path("script.bad name!"));

            assert(!control_source_matches_kind(ControlSourceKind::I2cButton, ControlKind::Range));
            assert(!control_source_matches_kind(ControlSourceKind::I2cCardKb, ControlKind::Range));
            assert(!control_source_matches_kind(ControlSourceKind::MidiNote, ControlKind::Range));
            assert(control_source_matches_kind(ControlSourceKind::I2cButton, ControlKind::Toggle));
            assert(control_source_matches_kind(ControlSourceKind::I2cCardKb, ControlKind::Trigger));
            assert(control_source_matches_kind(ControlSourceKind::I2cDial, ControlKind::Range));
            assert(!control_source_matches_kind(ControlSourceKind::I2cDial, ControlKind::Toggle));
            assert(!control_source_matches_kind(ControlSourceKind::MidiCc, ControlKind::Trigger));

            auto cs = std::make_unique<PolyphonicSession>(instrument::make_amy());
            assert(cs->prepare());
            LabProject cs_settings{};
            lab_project_init(&cs_settings);
            TrackProject cs_tracks = track_project_example(cs_settings);
            assert(cs->install_tracks(cs_settings, std::move(cs_tracks)));
            const TrackId tid1 = cs->seq.project.tracks[0].id;
            std::string fx_err;
            instrument::FxSlotConfig drive{};
            drive.kind = instrument::FxKind::Internal;
            drive.internal_id = instrument::InternalFxId::DriveSaturator;
            assert(cs->set_fx_slot(0, 0, drive, fx_err));

            const std::string fx1_byp = "track." + std::to_string(tid1) + ".fx.1.bypass";
            const std::string t1_lvl = "track." + std::to_string(tid1) + ".level";
            const std::string t1_mute = "track." + std::to_string(tid1) + ".mute";

            // 8b. Strict Learn gating: Range rejects 8ENC button & CardKB, accepts 8ENC dial!
            const uint32_t b_master = cs->add_control_binding("master.level");
            assert(b_master != 0);
            cs->learn_control_binding(b_master);
            assert(cs->learning_control_binding(b_master));

            std::array<bool, LAB_ENCODERS> c_fine{};
            std::array<bool, LAB_ENCODERS> c_clicks{};
            std::array<std::array<uint8_t, 3>, LAB_ENCODERS> c_leds{};
            int cd = -1, cv = -1;
            // Simulate poller toggling fine[1] before click -> Learn must reject AND revert fine[1]!
            c_fine[1] = true;
            c_clicks[1] = true;
            cs->i2c_encoder_frame("p0@41", {}, c_fine, c_clicks, c_leds, cd, cv);
            assert(cs->learning_control_binding(b_master)); // Still armed!
            assert(!c_fine[1]);                             // Fine NOT toggled!
            assert(std::string(cs->parameter_status()).find("Buttons only") != std::string::npos);

            // CardKB key during Range Learn must also be rejected!
            cs->i2c_cardkb_key("p1@5f", 'a');
            assert(cs->learning_control_binding(b_master));
            assert(std::string(cs->parameter_status()).find("CardKB") != std::string::npos);

            // Turning 8ENC dial 1 binds master.level cleanly!
            c_clicks.fill(false);
            cs->i2c_encoder_frame("p0@41", {0, 1, 0, 0, 0, 0, 0, 0}, c_fine, c_clicks, c_leds, cd, cv);
            assert(!cs->learning_control_binding(b_master));
            const auto* bm = cs->tracks->control_bindings.find(b_master);
            assert(bm && bm->source_kind == ControlSourceKind::I2cDial && bm->code == 1 &&
                   std::string(bm->source.data()) == "p0@41");

            // 8c. Strict Learn gating: Toggle/Trigger rejects 8ENC dial & MIDI CC, accepts 8ENC button & CardKB!
            const uint32_t b_fx = cs->add_control_binding(fx1_byp.c_str());
            cs->learn_control_binding(b_fx);
            cs->i2c_encoder_frame("p0@41", {0, 0, 2, 0, 0, 0, 0, 0}, c_fine, c_clicks, c_leds, cd, cv);
            assert(cs->learning_control_binding(b_fx)); // Dial rejected!
            assert(std::string(cs->parameter_status()).find("Dials only") != std::string::npos);

            // MIDI CC rejected for Toggle!
            const uint8_t cc_msg[3] = {0xB0, 74, 100};
            cs->midi(cc_msg, 3, "ctrl:0");
            int16_t dummy_buf[2 * PHRASE_BLOCK]{};
            cs->render(dummy_buf, PHRASE_BLOCK, 2);
            assert(cs->learning_control_binding(b_fx));
            assert(std::string(cs->parameter_status()).find("MIDI CC only") != std::string::npos);

            // Clicking 8ENC button 2 binds fx.1.bypass cleanly and does NOT toggle fine[2]!
            c_fine[2] = true;
            c_clicks[2] = true;
            cs->i2c_encoder_frame("p0@41", {}, c_fine, c_clicks, c_leds, cd, cv);
            assert(!cs->learning_control_binding(b_fx));
            assert(!c_fine[2]);
            const auto* bf = cs->tracks->control_bindings.find(b_fx);
            assert(bf && bf->source_kind == ControlSourceKind::I2cButton && bf->code == 2);

            // Bind CardKB 'm' -> nav.screen.mixer and CardKB 'q' -> track.1.mute via Learn!
            const uint32_t b_nav = cs->add_control_binding("nav.screen.mixer");
            cs->learn_control_binding(b_nav);
            cs->i2c_cardkb_key("p1@5f", 'm');
            assert(!cs->learning_control_binding(b_nav));
            const auto* bn = cs->tracks->control_bindings.find(b_nav);
            assert(bn && bn->source_kind == ControlSourceKind::I2cCardKb && bn->code == 'm' &&
                   std::string(bn->source.data()) == "p1@5f");

            const uint32_t b_mute = cs->add_control_binding(t1_mute.c_str(), ControlSourceKind::I2cCardKb, "p1@5f", 0, 'q');
            const uint32_t b_tlvl = cs->add_control_binding(t1_lvl.c_str(), ControlSourceKind::MidiCc, "", 1, 7);
            const uint32_t b_unset = cs->add_control_binding("script.fill_a");
            assert(b_mute && b_tlvl && b_unset);

            // 8d. Owner Decision #1: bound 8ENC button toggles FX1 bypass & does NOT toggle Fine; unmapped button toggles Fine!
            assert(!cs->tracks->parts[0].fx_slots[0].bypassed);
            c_clicks.fill(false);
            c_fine[2] = true; // Simulate poller pre-toggle
            c_clicks[2] = true;
            c_fine[4] = true; // Unmapped button 4
            c_clicks[4] = true;
            cs->i2c_encoder_frame("p0@41", {}, c_fine, c_clicks, c_leds, cd, cv);
            assert(cs->tracks->parts[0].fx_slots[0].bypassed); // FX1 toggled ON!
            assert(!c_fine[2]);                                // Bound button reverted Fine!
            assert(c_fine[4]);                                 // Unmapped button kept Fine ON!
            // Mapped dial 1 and button 2 LEDs are lit; unmapped dial 4 LED is strictly OFF!
            assert((c_leds[1][0] | c_leds[1][1] | c_leds[1][2]) > 0);
            assert((c_leds[2][0] | c_leds[2][1] | c_leds[2][2]) > 0);
            assert(c_leds[4][0] == 0 && c_leds[4][1] == 0 && c_leds[4][2] == 0);

            // 8e. Owner Decision #2: unmapped CardKB key does nothing; mapped keys trigger mute + UI nav event!
            const auto rev_idle = cs->seq.revision;
            cs->i2c_cardkb_key("p1@5f", 'z');
            assert(cs->seq.revision == rev_idle);
            assert(cs->drain_ui_control_events().empty());

            assert(cs->seq.project.tracks[0].mute == 0);
            cs->i2c_cardkb_key("p1@5f", 'q');
            assert(cs->seq.project.tracks[0].mute == 1);

            cs->i2c_cardkb_key("p1@5f", 'm');
            const auto ui_evs = cs->drain_ui_control_events();
            assert(ui_evs.size() == 1 && std::string(ui_evs[0].path.data()) == "nav.screen.mixer");

            // 8f. Continuous control dispatch: 8ENC dial -> master.level, MIDI CC 7 -> track.1.level, script BPM.
            c_clicks.fill(false);
            cs->i2c_encoder_frame("p0@41", {0, 32, 0, 0, 0, 0, 0, 0}, c_fine, c_clicks, c_leds, cd, cv);
            assert(cs->tracks->master_level == track_master_level_max);
            const uint8_t vol_cc[3] = {0xB0, 7, 127};
            cs->midi(vol_cc, 3, "ctrl:0");
            cs->render(dummy_buf, PHRASE_BLOCK, 2);
            assert(cs->seq.project.tracks[0].level == 100);
            assert(cs->dispatch_control_range("transport.bpm", 0.5f));
            assert(cs->seq.project.bpm == 140);

            // 8g. .0tr v23 persistence round-trip & live-transport Undo/Redo of ControlBindings!
            const auto v23_path = std::filesystem::temp_directory_path() / ("0lab-wp521b-" + std::to_string(::getpid()) + ".0tr");
            assert(!track_file_save(v23_path, cs->seq.project, *cs->tracks, true));
            LabProject v23_settings{};
            TrackProject v23_tracks;
            assert(!track_file_load(v23_path, v23_settings, v23_tracks));
            std::filesystem::remove(v23_path);
            assert(v23_tracks.control_bindings.count == 6);
            assert(v23_tracks.control_bindings.find(b_fx) &&
                   v23_tracks.control_bindings.find(b_fx)->source_kind == ControlSourceKind::I2cButton);
            assert(v23_tracks.control_bindings.find(b_nav) &&
                   v23_tracks.control_bindings.find(b_nav)->source_kind == ControlSourceKind::I2cCardKb &&
                   v23_tracks.control_bindings.find(b_nav)->code == 'm');
            assert(v23_tracks.control_bindings.find(b_unset) &&
                   v23_tracks.control_bindings.find(b_unset)->source_kind == ControlSourceKind::Unassigned);

            // Live-transport Undo/Redo of ControlBinding edits!
            cs->history.reset(*cs, true);
            cs->toggle_transport();
            assert(cs->playing());
            const uint32_t b_live = cs->add_control_binding("transport.play", ControlSourceKind::I2cCardKb, "p1@5f", 0, ' ');
            assert(b_live != 0);
            cs->history.describe_routing("Add control mapping");
            cs->prepare_realtime(true);
            assert(cs->tracks->control_bindings.find(b_live) != nullptr);
            std::string umsg;
            assert(cs->history.restore(*cs, false, umsg));
            assert(cs->tracks->control_bindings.find(b_live) == nullptr);
            assert(cs->history.restore(*cs, true, umsg));
            assert(cs->tracks->control_bindings.find(b_live) != nullptr);
            cs->toggle_transport();
            assert(!cs->playing());

            // 8h. WP 5.21b follow-up: SEQ/NAV/Transpose endpoints, relative 8ENC deltas vs absolute MIDI CC.
            {
                assert(parse_control_path("seq.pitch").kind == ControlKind::Range);
                assert(parse_control_path("seq.velocity").kind == ControlKind::Range);
                assert(parse_control_path("seq.gate").kind == ControlKind::Range);
                assert(parse_control_path("seq.micro").kind == ControlKind::Range);
                assert(parse_control_path("seq.prob").kind == ControlKind::Range);
                assert(parse_control_path("seq.scope").kind == ControlKind::Trigger);
                assert(parse_control_path("nav.cursor.x").kind == ControlKind::Range);
                assert(parse_control_path("nav.cursor.y").kind == ControlKind::Range);
                assert(parse_control_path("nav.up").kind == ControlKind::Trigger);
                assert(parse_control_path("nav.down").kind == ControlKind::Trigger);
                assert(parse_control_path("nav.left").kind == ControlKind::Trigger);
                assert(parse_control_path("nav.right").kind == ControlKind::Trigger);
                assert(parse_control_path("nav.ok").kind == ControlKind::Trigger);
                assert(parse_control_path("nav.back").kind == ControlKind::Trigger);
                assert(parse_control_path("nav.screen.patches").kind == ControlKind::Trigger);
                const std::string tr_base = "track." + std::to_string(tid1) + ".transpose";
                assert(parse_control_path(tr_base).kind == ControlKind::Range);
                assert(parse_control_path(tr_base + ".up").kind == ControlKind::Trigger);
                assert(parse_control_path(tr_base + ".down").kind == ControlKind::Trigger);
                assert(parse_control_path(tr_base + ".oct_up").kind == ControlKind::Trigger);
                assert(parse_control_path(tr_base + ".oct_down").kind == ControlKind::Trigger);
                assert(parse_control_path(tr_base + ".reset").kind == ControlKind::Trigger);

                // Strict Learn gating: transpose triggers reject dials; seq.pitch rejects buttons!
                const uint32_t b_tr_up = cs->add_control_binding((tr_base + ".up").c_str());
                const uint32_t b_tr_dn = cs->add_control_binding((tr_base + ".down").c_str(), ControlSourceKind::I2cCardKb, "p1@5f", 0, '-');
                const uint32_t b_tr_ou = cs->add_control_binding((tr_base + ".oct_up").c_str(), ControlSourceKind::I2cCardKb, "p1@5f", 0, ']');
                const uint32_t b_tr_od = cs->add_control_binding((tr_base + ".oct_down").c_str(), ControlSourceKind::I2cCardKb, "p1@5f", 0, '[');
                const uint32_t b_tr_rs = cs->add_control_binding((tr_base + ".reset").c_str(), ControlSourceKind::I2cCardKb, "p1@5f", 0, '0');
                const uint32_t b_tr_rng = cs->add_control_binding(tr_base.c_str(), ControlSourceKind::I2cDial, "p0@41", 0, 5);
                const uint32_t b_seq_v = cs->add_control_binding("seq.velocity", ControlSourceKind::I2cDial, "p0@41", 0, 6);
                const uint32_t b_cur_x = cs->add_control_binding("nav.cursor.x", ControlSourceKind::I2cDial, "p0@41", 0, 7);
                const uint32_t b_seq_p = cs->add_control_binding("seq.prob", ControlSourceKind::MidiCc, "", 1, 21);
                const uint32_t b_nav_ok = cs->add_control_binding("nav.ok", ControlSourceKind::I2cCardKb, "p1@5f", 0, 0x0D);
                assert(b_tr_up && b_tr_dn && b_tr_ou && b_tr_od && b_tr_rs && b_tr_rng && b_seq_v && b_cur_x && b_seq_p && b_nav_ok);

                // Dial rejected on transpose.up trigger, CardKB '+' accepted!
                cs->learn_control_binding(b_tr_up);
                c_clicks.fill(false);
                cs->i2c_encoder_frame("p0@41", {0, 0, 0, 0, 0, 1, 0, 0}, c_fine, c_clicks, c_leds, cd, cv);
                assert(cs->learning_control_binding(b_tr_up));
                cs->i2c_cardkb_key("p1@5f", '+');
                assert(!cs->learning_control_binding(b_tr_up));

                // Relative 8ENC dial on track.<id>.transpose: starts at +3, +2 detents -> +5 (no jump!).
                assert(cs->set_track_transpose(tid1, 3));
                cs->i2c_encoder_frame("p0@41", {0, 0, 0, 0, 0, 2, 0, 0}, c_fine, c_clicks, c_leds, cd, cv);
                assert(cs->tracks->parts[0].transpose == 5);
                // Inverted depth flips relative dial direction (+1 -> +4).
                assert(cs->set_control_binding_shape(b_tr_rng, -1.0f, 0.0f));
                cs->i2c_encoder_frame("p0@41", {0, 0, 0, 0, 0, 1, 0, 0}, c_fine, c_clicks, c_leds, cd, cv);
                assert(cs->tracks->parts[0].transpose == 4);

                // Transpose button triggers: +1 -> 5, +12 -> 17, -12 -> 5, -1 -> 4, reset -> 0!
                cs->i2c_cardkb_key("p1@5f", '+');
                assert(cs->tracks->parts[0].transpose == 5);
                cs->i2c_cardkb_key("p1@5f", ']');
                assert(cs->tracks->parts[0].transpose == 17);
                cs->i2c_cardkb_key("p1@5f", '[');
                assert(cs->tracks->parts[0].transpose == 5);
                cs->i2c_cardkb_key("p1@5f", '-');
                assert(cs->tracks->parts[0].transpose == 4);
                cs->i2c_cardkb_key("p1@5f", '0');
                assert(cs->tracks->parts[0].transpose == 0);

                // Relative 8ENC dials on seq.velocity (fine=true) & nav.cursor.x coalesce cleanly!
                (void)cs->drain_ui_control_events();
                c_fine[6] = true;
                cs->i2c_encoder_frame("p0@41", {0, 0, 0, 0, 0, 0, 2, 0}, c_fine, c_clicks, c_leds, cd, cv);
                cs->i2c_encoder_frame("p0@41", {0, 0, 0, 0, 0, 0, 3, 0}, c_fine, c_clicks, c_leds, cd, cv);
                cs->i2c_encoder_frame("p0@41", {0, 0, 0, 0, 0, 0, 0, -1}, c_fine, c_clicks, c_leds, cd, cv);
                cs->i2c_cardkb_key("p1@5f", 0x0D);
                const uint8_t prob_cc[3] = {0xB0, 21, 64};
                cs->midi(prob_cc, 3, "ctrl:0");
                cs->render(dummy_buf, PHRASE_BLOCK, 2);
                const auto rel_evs = cs->drain_ui_control_events();
                assert(rel_evs.size() == 4);
                assert(std::string(rel_evs[0].path.data()) == "seq.velocity" && rel_evs[0].is_relative && rel_evs[0].delta == 5 && rel_evs[0].fine);
                assert(std::string(rel_evs[1].path.data()) == "nav.cursor.x" && rel_evs[1].is_relative && rel_evs[1].delta == -1);
                assert(std::string(rel_evs[2].path.data()) == "nav.ok" && !rel_evs[2].is_relative && !rel_evs[2].has_value);
                assert(std::string(rel_evs[3].path.data()) == "seq.prob" && !rel_evs[3].is_relative && rel_evs[3].has_value &&
                       std::abs(rel_evs[3].value - 64.0f / 127.0f) < 0.02f);

                // .0tr v23 persistence round-trip with all new seq.*, nav.*, and transpose.* paths!
                const auto v23b_path = std::filesystem::temp_directory_path() / ("0lab-wp521b2-" + std::to_string(::getpid()) + ".0tr");
                assert(!track_file_save(v23b_path, cs->seq.project, *cs->tracks, true));
                LabProject v23b_s{};
                TrackProject v23b_t;
                assert(!track_file_load(v23b_path, v23b_s, v23b_t));
                std::filesystem::remove(v23b_path);
                assert(v23b_t.control_bindings.find(b_tr_up) != nullptr);
                assert(v23b_t.control_bindings.find(b_seq_v) != nullptr);
                assert(v23b_t.control_bindings.find(b_cur_x) != nullptr);

                // SHIFT mode external MIDI step-entry queue captures Note On pitch + velocity without live dubbing.
                (void)cs->drain_shift_midi_notes();
                cs->set_shift_step_entry(cs->seq.project.tracks[0].id);
                const uint8_t shift_on[3] = {0x90, 64, 111};
                const uint8_t shift_off[3] = {0x80, 64, 0};
                cs->midi(shift_on, 3, "kbd:0");
                cs->midi(shift_off, 3, "kbd:0");
                cs->render(dummy_buf, PHRASE_BLOCK, 2);
                const auto shift_notes = cs->drain_shift_midi_notes();
                assert(shift_notes.size() == 1 && shift_notes[0].pitch == 64 && shift_notes[0].velocity == 111);
                cs->set_shift_step_entry(0);
            }
        }
    }

    std::cout << "ExternalIo descriptor ownership, missed-snapshot preservation, reallocation, removal, primary/dedicated PTY reconnect, Grove I2C1 power/mux, PaHUB2.1 multi-8Encoder and WP 5.21b ControlRegistry/CardKB/8ENC buttons passed\n";
    return 0;
}
