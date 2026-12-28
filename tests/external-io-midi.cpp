// SPDX-License-Identifier: MIT
// Deterministic regression for ExternalIo dedicated controller descriptor ownership:
// insertion, vector reallocation, removal, missed try_midi_output() snapshots under
// lock contention, and actual PTY disconnect/reconnect.
#include "external_io.h"
#include "pattern.h"
#include "polyphonic/session.h"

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

    std::cout << "ExternalIo descriptor ownership, missed-snapshot preservation, reallocation, removal, primary/dedicated PTY reconnect and Grove I2C1 power/mux passed\n";
    return 0;
}
