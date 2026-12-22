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
#include <cstring>
#include <fcntl.h>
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

int main() {
    RawPty primary, ctl1, ctl2, ctl3, out_pty;
    primary.open();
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

    std::cout << "ExternalIo descriptor ownership, missed-snapshot preservation, reallocation, removal and PTY reconnect passed\n";
    return 0;
}
