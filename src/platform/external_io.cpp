// SPDX-License-Identifier: MIT
#include "external_io.h"
#include "i2c_encoder.h"
#include "audio_thread_priority.h"
#include "pattern.h"
#include "polyphonic/dx7_patch.h"
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <utility>

#if defined(__linux__)
#include <cerrno>
#include <cmath>
#include <deque>
#include <map>
#include <filesystem>
#include <fstream>
#include <fcntl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <poll.h>
#include <unistd.h>
#endif

namespace platform {
ExternalIo::ExternalIo(model::Pattern& pattern) : pattern_(pattern), worker_(&ExternalIo::run, this) {}
ExternalIo::~ExternalIo() { quitting_ = true; worker_.join(); }

void ExternalIo::configure(const model::ExternalSettings& settings) {
    std::lock_guard lock(mutex_);
    settings_ = settings;
    ++revision_;
}

void ExternalIo::rescan() {
    std::lock_guard lock(mutex_);
    ++rescan_revision_;
}

bool ExternalIo::valid_i2c_bus(const std::string& bus) {
    return bus.rfind("/dev/i2c-", 0) == 0 && bus.size() > 9 &&
           bus.find_first_not_of("0123456789", 9) == std::string::npos;
}

bool ExternalIo::midi_port_available(const std::string& id, const std::vector<std::string>& discovered, bool for_write) {
    if (id.empty()) return true;
#if defined(__linux__)
    if (id.rfind("/dev/pts/", 0) == 0 && id.size() > 9 &&
        id.find_first_not_of("0123456789", 9) == std::string::npos) {
        const int fd = ::open(id.c_str(), (for_write ? O_WRONLY : O_RDONLY) | O_NONBLOCK | O_CLOEXEC | O_NOCTTY);
        if (fd < 0) return false;
        ::close(fd);
        return true;
    }
#else
    (void)for_write;
#endif
    return std::find(discovered.begin(), discovered.end(), id) != discovered.end();
}

ExternalStatus ExternalIo::status() const {
    std::lock_guard lock(mutex_);
    return status_;
}

std::vector<uint8_t> ExternalIo::take_dx7_dump() {
    std::lock_guard lock(mutex_);
    std::vector<uint8_t> bytes;
    bytes.swap(dx7_dump_);
    return bytes;
}

#if defined(__linux__)
namespace {
class Dx7Input {
public:
    template<class Receive>
    size_t split(uint8_t* bytes, size_t count, Receive received) {
        size_t musical = 0;
        for (size_t i = 0; i < count; ++i) {
            const uint8_t b = bytes[i];
            if (b >= 0xf8) {
                bytes[musical++] = b; // Realtime can appear inside a SysEx frame.
                continue;
            }
            if (b == 0xf0) {
                length_ = 1;
                frame_[0] = b;
                collecting_ = true;
            } else if (collecting_ && b < 0x80) {
                if (length_ < frame_.size()) frame_[length_++] = b;
                continue;
            } else if (collecting_) {
                if (b == 0xf7 && length_ >= 2 && length_ < frame_.size() && frame_[1] == 0x43) {
                    frame_[length_++] = b;
                    received(frame_.data(), length_);
                }
                collecting_ = false;
            }
            // Keep status bytes, including F0/F7, to reset audio-side running status.
            bytes[musical++] = b;
        }
        return musical;
    }
private:
    std::array<uint8_t, model::dx7_bank_bytes> frame_{};
    size_t length_ = 0;
    bool collecting_ = false;
};

namespace fs = std::filesystem;
using namespace std::chrono_literals;

// Sole owner of a file descriptor; move-only so vector insertion, erase, and
// reallocation transfer ownership instead of closing a live port.
struct Fd {
    int value = -1;
    Fd() = default;
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    Fd(Fd&& other) noexcept : value(std::exchange(other.value, -1)) {}
    Fd& operator=(Fd&& other) noexcept {
        if (this != &other) { close(); value = std::exchange(other.value, -1); }
        return *this;
    }
    ~Fd() { close(); }
    void close() { if (value >= 0) ::close(value); value = -1; }
};

struct Port { std::string id; fs::path path; };
std::vector<Port> midi_ports() {
    std::vector<Port> ports;
    std::error_code error;
    for (fs::directory_iterator it("/dev/snd", error), end; !error && it != end; it.increment(error)) {
        int card, device, used = 0;
        const auto name = it->path().filename().string();
        if (std::sscanf(name.c_str(), "midiC%dD%d%n", &card, &device, &used) != 2 ||
            used != static_cast<int>(name.size())) continue;
        std::string id;
        std::ifstream("/proc/asound/card" + std::to_string(card) + "/id") >> id;
        if (!id.empty()) ports.push_back({id + ":" + std::to_string(device), it->path()});
    }
    std::sort(ports.begin(), ports.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    return ports;
}

std::vector<std::string> alsa_sinks() {
    std::vector<std::string> result;
    std::ifstream pcm("/proc/asound/pcm");
    std::string row;
    while (std::getline(pcm, row)) {
        int card, device;
        if (row.find("playback ") == std::string::npos ||
            std::sscanf(row.c_str(), "%d-%d:", &card, &device) != 2) continue;
        std::string id;
        std::ifstream("/proc/asound/card" + std::to_string(card) + "/id") >> id;
        if (!id.empty()) result.push_back("alsa:hw:CARD=" + id + ",DEV=" + std::to_string(device));
    }
    std::sort(result.begin(), result.end());
    return result;
}

int open_port(const std::vector<Port>& ports, const std::string& id, int mode) {
    if (id.rfind("/dev/pts/", 0) == 0 && id.find_first_not_of("0123456789", 9) == std::string::npos)
        return ::open(id.c_str(), mode | O_NONBLOCK | O_CLOEXEC | O_NOCTTY);
    const auto port = std::find_if(ports.begin(), ports.end(), [&](const auto& p) {
        return id.empty() || id == p.id;
    });
    return port == ports.end() ? -1 : ::open(port->path.c_str(), mode | O_NONBLOCK | O_CLOEXEC);
}

// Filesystem enumeration can block. Publish a cached snapshot independently
// of descriptor polling, including on explicit rescans.
class DeviceDiscovery {
public:
    DeviceDiscovery() : worker_(&DeviceDiscovery::run, this) {}
    ~DeviceDiscovery() {
        {
            std::lock_guard lock(mutex_);
            quitting_ = true;
        }
        changed_.notify_one();
        worker_.join();
    }

    void refresh() {
        {
            std::lock_guard lock(mutex_);
            refresh_ = true;
        }
        changed_.notify_one();
    }

    bool read(unsigned& revision, std::vector<Port>& ports, std::vector<std::string>& sinks) {
        std::unique_lock lock(mutex_, std::try_to_lock);
        if (!lock.owns_lock() || revision == revision_) return false;
        revision = revision_;
        ports = ports_;
        sinks = sinks_;
        return true;
    }

private:
    void run() {
        std::unique_lock lock(mutex_);
        while (!quitting_) {
            refresh_ = false;
            lock.unlock();
            auto ports = midi_ports();
            auto sinks = alsa_sinks();
            lock.lock();
            ports_ = std::move(ports);
            sinks_ = std::move(sinks);
            ++revision_;
            changed_.wait_for(lock, 1s, [this] { return quitting_ || refresh_; });
        }
    }

    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<Port> ports_;
    std::vector<std::string> sinks_;
    unsigned revision_ = 0;
    bool quitting_ = false, refresh_ = false;
    std::thread worker_;
};

class GrooveOutputs {
public:
    explicit GrooveOutputs(model::Pattern& pattern) : pattern_(pattern) {}

    void tick(const std::vector<Port>& ports, ExternalStatus& status, const std::string& default_dest) {
        std::vector<std::string> active;
        active.reserve(LAB_TRACKS + 8);
        std::array<model::GrooveMidiPacket, 128> packets;
        unsigned count = 0, overflows = overflows_;
        const auto frame = pattern_.midi.audible_frame();
        const std::string resolved_default = !default_dest.empty() ? default_dest
            : (!ports.empty() ? ports.front().id : std::string{});
        if (!pattern_.try_midi_output([&](auto& session) {
            session.set_default_midi_output(resolved_default.c_str());
            const auto& p = session.seq.project;
            for (int t = 0; t < LAB_TRACKS; ++t) {
                const char* d = session.midi_destination(t);
                if (d && d[0]) active.emplace_back(d);
            }
            if (p.sync_mode && p.sync_output[0]) active.emplace_back(p.sync_output);
            if (session.tracks) {
                for (const auto& r : session.tracks->i2c_midi_routes) {
                    const std::string dst = r.port[0] ? std::string(r.port.data()) : resolved_default;
                    if (!dst.empty()) active.push_back(dst);
                }
            }
            overflows = session.midi_output_overflows();
            while (count < packets.size() && session.pop_midi_output(frame, packets[count])) ++count;
        })) return;
        const auto now = Clock::now();
        for (auto& [name, route] : routes_) route.wanted = false;
        for (const auto& name : active) {
            if (name.empty()) continue;
            used_ = true;
            auto& route = routes_[name];
            route.wanted = true;
            route.expires = now + 150ms;
        }
        if (overflows != overflows_) {
            overflows_ = overflows;
            count = 0;
            for (auto& [name, route] : routes_) {
                reset_queue(route);
                reset_session(name);
            }
        }
        for (unsigned i = 0; i < count; ++i) {
            const auto& packet = packets[i];
            const auto it = routes_.find(packet.port.data());
            if (it == routes_.end() || it->second.fd.value < 0) continue;
            auto& route = it->second;
            if (route.queue.size() == 512) {
                ++worker_overflows_;
                reset_queue(route);
                reset_session(it->first);
                continue;
            }
            enqueue(route, {packet.bytes, packet.size});
            queue_peak_ = std::max(queue_peak_, unsigned(route.queue.size()));
            if (route.queue.size() >= 96 && !route.congested) { ++congestion_; route.congested = true; }
            if (route.queue.size() < 32) route.congested = false;
        }
        status.groove_outputs.clear();
        for (auto it = routes_.begin(); it != routes_.end();) {
            const auto& name = it->first;
            auto& route = it->second;
            if (route.fd.value < 0 && route.wanted && now >= route.retry) {
                route.retry = now + 500ms;
                route.fd.value = open_port(ports, name, O_WRONLY);
                if (route.fd.value >= 0) {
                    reset_session(name);
                    reset_queue(route);
                    std::fprintf(stderr, "Groovebox MIDI output opened: %s\n", name.c_str());
                }
            }
            if (route.fd.value >= 0 && !flush(name, route)) {
                route.fd.close();
                route.queue.clear();
                reset_session(name);
            }
            if (route.fd.value >= 0 && route.wanted) status.groove_outputs.push_back(name);
            if (!route.wanted && now >= route.expires) {
                reset_queue(route);
                flush(name, route);
                it = routes_.erase(it);
            } else ++it;
        }
        status.groove_output_overflows = worker_overflows_ + overflows_;
        status.groove_output_congestion = congestion_;
        status.groove_output_coalesced = coalesced_;
        status.groove_output_queue_peak = queue_peak_;
    }

    void shutdown() {
        if (used_) {
            std::fprintf(stderr, "Groovebox MIDI worker overflows: %u\n", worker_overflows_);
            std::fprintf(stderr, "Groovebox MIDI queue: peak=%u congestion=%u coalesced=%u DIN_bytes_per_second=3125\n",
                         queue_peak_, congestion_, coalesced_);
            used_ = false;
        }
        if (routes_.empty()) return;
        for (auto& [name, route] : routes_) reset_queue(route);
        const auto deadline = Clock::now() + 100ms;
        bool pending;
        do {
            pending = false;
            for (auto& [name, route] : routes_)
                if (route.fd.value >= 0 && flush(name, route) && !route.queue.empty()) pending = true;
            if (pending) std::this_thread::sleep_for(2ms);
        } while (pending && Clock::now() < deadline);
        routes_.clear();
    }

private:
    using Clock = std::chrono::steady_clock;
    struct Pending {
        std::array<uint8_t, 3> bytes;
        uint8_t size, offset = 0;
    };
    struct Route {
        Fd fd;
        std::deque<Pending> queue;
        uint16_t channels = 0;
        bool transport = false, wanted = false, congested = false;
        double tokens = 30;
        Clock::time_point replenished = Clock::now();
        Clock::time_point expires{}, retry{};
    };

    void enqueue(Route& route, Pending packet) {
        const auto status = packet.bytes[0];
        if ((status & 0xf0) == 0xb0 && packet.bytes[1] < 120) {
            // Preserve controller/note ordering; coalesce within the latest CC run.
            for (auto it = route.queue.rbegin(); it != route.queue.rend(); ++it) {
                if (it->offset || (it->bytes[0] & 0xf0) != 0xb0) break;
                if (it->bytes[0] == status && it->bytes[1] == packet.bytes[1]) {
                    it->bytes[2] = packet.bytes[2]; ++coalesced_; return;
                }
            }
        }
        const bool release = (status & 0xf0) == 0x80 || ((status & 0xf0) == 0x90 && !packet.bytes[2]);
        if (release || status == 0xfc || status == 0xfa || status == 0xfb) {
            size_t after = !route.queue.empty() && route.queue.front().offset ? 1 : 0;
            if (release) {
                // A release must never overtake its own queued attack.
                for (size_t i = after; i < route.queue.size(); ++i) {
                    const auto& old = route.queue[i];
                    if ((old.bytes[0] & 15) == (status & 15) && old.bytes[1] == packet.bytes[1] &&
                        ((old.bytes[0] & 0xf0) == 0x90 || (old.bytes[0] & 0xf0) == 0x80)) after = i + 1;
                }
            } else {
                // Keep Song Position Pointer, clock, and transport in wire order.
                for (size_t i = after; i < route.queue.size(); ++i)
                    if (route.queue[i].bytes[0] >= 0xf0) after = i + 1;
            }
            route.queue.insert(route.queue.begin() + after, packet);
        } else route.queue.push_back(packet);
    }

    void reset_session(const std::string& port) {
        pattern_.with_polyphonic([&](auto& session) { session.reset_midi_output(port.c_str()); });
    }

    static void reset_queue(Route& route) {
        // Finish an already-started short message before emitting cleanup.
        if (!route.queue.empty() && route.queue.front().offset)
            route.queue.erase(route.queue.begin() + 1, route.queue.end());
        else route.queue.clear();
        if (route.transport) route.queue.push_back({{0xfc}, 1});
        for (int ch = 0; ch < 16; ++ch) {
            if (!(route.channels & (1u << ch))) continue;
            const auto status = static_cast<uint8_t>(0xb0 | ch);
            route.queue.push_back({{status, 123, 0}, 3});
            route.queue.push_back({{status, 120, 0}, 3});
        }
    }

    bool flush(const std::string& port, Route& route) {
        if (route.fd.value < 0) return false;
        pollfd probe{route.fd.value, POLLOUT, 0};
        if (poll(&probe, 1, 0) > 0 && (probe.revents & (POLLERR | POLLHUP | POLLNVAL))) return false;
        const auto now = Clock::now();
        route.tokens = std::min(30.0, route.tokens + std::chrono::duration<double>(now - route.replenished).count() * 3125);
        route.replenished = now;
        while (!route.queue.empty()) {
            auto& packet = route.queue.front();
            const unsigned remaining = packet.size - packet.offset;
            if (route.tokens < remaining) return true;
            const auto status = packet.bytes[0];
            if (status < 0xf0) route.channels |= 1u << (status & 15);
            else if (status == 0xfa || status == 0xfb) route.transport = true;
            const auto sent = ::write(route.fd.value, packet.bytes.data() + packet.offset, packet.size - packet.offset);
            if (sent < 0) return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK;
            if (!sent) return true;
            route.tokens -= sent;
            packet.offset += sent;
            if (packet.offset == packet.size) {
                auto& monitor = pattern_.midi_monitor;
                monitor.wire(MidiMonitorDirection::Out, port, monitor.timestamp(), status,
                             packet.bytes[1], packet.bytes[2]);
                if (status == 0xfc) route.transport = false;
                route.queue.pop_front();
            }
        }
        return true;
    }

    model::Pattern& pattern_;
    std::map<std::string, Route> routes_;
    unsigned overflows_ = 0, worker_overflows_ = 0;
    unsigned congestion_ = 0, coalesced_ = 0, queue_peak_ = 0;
    bool used_ = false;
};

class LinuxI2cTransport final : public I2cTransport {
public:
    explicit LinuxI2cTransport(int fd) : fd_(fd) {}

    bool select_slave(uint8_t address) override {
        if (fd_ < 0) return false;
        if (slave_ == address) return true;
        if (ioctl(fd_, I2C_SLAVE, address) != 0) return false;
        slave_ = address;
        return true;
    }

    bool write_bytes(const uint8_t* data, size_t len) override {
        return fd_ >= 0 && ::write(fd_, data, len) == ssize_t(len);
    }

    bool read_bytes(uint8_t* data, size_t len) override {
        return fd_ >= 0 && ::read(fd_, data, len) == ssize_t(len);
    }

    void sleep_ms(int ms) override {
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    }

    void reset(int fd) {
        fd_ = fd;
        slave_ = -1;
    }

private:
    int fd_ = -1;
    int slave_ = -1;
};

class GroveI2cControl {
public:
    ~GroveI2cControl() { release(); }

    bool sync(bool enable) {
        if (!enable) {
            release();
            return false;
        }
        bool changed = false;
        changed |= ensure(power_path(), owned_power_);
        changed |= ensure(mux_path(), owned_mux_);
        int p = 0, m = 0;
        powered_ = read_state(power_path(), p) && p > 0 && read_state(mux_path(), m) && m > 0;
        return changed;
    }

    void release() {
        restore(mux_path(), owned_mux_);
        restore(power_path(), owned_power_);
        powered_ = false;
    }

    bool powered() const { return powered_; }

private:
    static std::string base_dir() {
        const char* override_dir = std::getenv("ZEROACID_GROVE_LEDS_DIR");
        return override_dir && override_dir[0] ? std::string(override_dir) : std::string("/sys/class/leds");
    }
    static std::string power_path() { return base_dir() + "/grove_5v_out/brightness"; }
    static std::string mux_path() { return base_dir() + "/grove_fun/brightness"; }

    static bool read_state(const std::string& path, int& value) {
        const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) return false;
        char buf[16]{};
        const ssize_t n = ::read(fd, buf, sizeof(buf) - 1);
        ::close(fd);
        if (n <= 0) return false;
        value = std::atoi(buf);
        return true;
    }

    static bool write_state(const std::string& path, const char* value) {
        const int fd = ::open(path.c_str(), O_WRONLY | O_CLOEXEC);
        if (fd < 0) return false;
        const size_t len = std::strlen(value);
        const bool ok = ::write(fd, value, len) == ssize_t(len);
        ::close(fd);
        return ok;
    }

    static bool ensure(const std::string& path, bool& owned) {
        int current = 0;
        if (!read_state(path, current)) return false;
        if (current > 0) return false;
        if (!write_state(path, "1\n")) return false;
        owned = true;
        return true;
    }

    static void restore(const std::string& path, bool& owned) {
        if (!owned) return;
        write_state(path, "0\n");
        owned = false;
    }

    bool owned_power_ = false;
    bool owned_mux_ = false;
    bool powered_ = false;
};
}

void ExternalIo::run() {
    Fd input, encoder;
    GroveI2cControl grove;
    DeviceDiscovery discovery;
    AudioThreadPriority priority;
    if (pattern_.polyphonic()) priority.raise("External I/O", 4);
#ifdef ZEROACID_PERF_TRACE
    constexpr bool trace_midi = true;
    const auto scheduling = performance_trace::current_scheduling();
#else
    const bool trace_midi = std::getenv("ZEROACID_TRACE_AUDIO") != nullptr;
#endif
    unsigned devices = 0;
    GrooveOutputs groove(pattern_);
    std::vector<Port> ports;
    model::ExternalSettings settings;
    ExternalStatus state;
    unsigned revision = ~0u;
    unsigned rescan_revision = 0;
    auto scan = std::chrono::steady_clock::time_point{};
    auto encoder_wake = scan;
    I2cEncoderBankPoller encoder_poller;
    LinuxI2cTransport encoder_bus(-1);
    bool polyphonic = false;
    Dx7Input primary_dx7;
    MidiMonitorInput primary_monitor;
    struct ExtraInput {
        std::string id;
        Fd fd;
        Dx7Input dx7;
        MidiMonitorInput monitor;
    };
    std::vector<ExtraInput> extra_inputs;
    auto& midi_monitor = pattern_.midi_monitor;
    // A dedicated controller leaving drops only its own parser state in the session.
    const auto lose_extra = [&](ExtraInput& item) {
        if (item.fd.value >= 0) pattern_.external_midi.push(nullptr, 0, item.id, 0, true);
        item.fd.close();
        item.dx7 = {};
        item.monitor = {};
    };
    const auto close_extra_inputs = [&] {
        bool lost = false;
        for (auto& item : extra_inputs) {
            lost |= item.fd.value >= 0;
            lose_extra(item);
        }
        extra_inputs.clear();
        if (lost && polyphonic) pattern_.audio_wake.signal();
    };
    const auto sync_extra_inputs = [&](bool reopen) {
        if (!polyphonic) { close_extra_inputs(); return; }
        std::vector<std::string> wanted;
        // Preserve every open port when the render thread currently holds the
        // pattern lock and a route snapshot is temporarily unavailable.
        if (!pattern_.try_midi_output([&](auto& session) {
            session.set_primary_midi_source(state.input_name.c_str());
            if (!session.tracks) return;
            for (int t = 0; t < LAB_TRACKS; ++t) {
                if (!session.seq.project.tracks[t].id) continue;
                for (const auto& route : session.tracks->parts[t].cc_routes) {
                    if (route.source_kind != model::CcRouteSource::MidiCc || !route.source[0]) continue;
                    const std::string id(route.source.data());
                    if (id == state.input_name || (!settings.source.empty() && id == settings.source)) continue;
                    if (std::find(wanted.begin(), wanted.end(), id) == wanted.end() && wanted.size() < 8)
                        wanted.push_back(id);
                }
            }
            for (const auto& b : session.tracks->control_bindings) {
                if ((b.source_kind != model::ControlSourceKind::MidiCc &&
                     b.source_kind != model::ControlSourceKind::MidiNote) || !b.source[0]) continue;
                const std::string id(b.source.data());
                if (id == state.input_name || (!settings.source.empty() && id == settings.source)) continue;
                if (std::find(wanted.begin(), wanted.end(), id) == wanted.end() && wanted.size() < 8)
                    wanted.push_back(id);
            }
        })) return;
        bool dropped = false;
        for (auto it = extra_inputs.begin(); it != extra_inputs.end();) {
            if (std::find(wanted.begin(), wanted.end(), it->id) != wanted.end()) { ++it; continue; }
            dropped |= it->fd.value >= 0;
            lose_extra(*it);
            it = extra_inputs.erase(it);
        }
        if (dropped) pattern_.audio_wake.signal();
        for (const auto& id : wanted) {
            const auto found = std::find_if(extra_inputs.begin(), extra_inputs.end(),
                [&](const ExtraInput& item) { return item.id == id; });
            if (found != extra_inputs.end()) {
                if (found->fd.value < 0 && reopen) {
                    found->fd.value = open_port(ports, id, O_RDONLY);
                    if (found->fd.value >= 0)
                        std::fprintf(stderr, "Polyphonic CC controller input opened: %s\n", id.c_str());
                }
            } else {
                ExtraInput next;
                next.id = id;
                next.fd.value = open_port(ports, id, O_RDONLY);
                if (next.fd.value >= 0)
                    std::fprintf(stderr, "Polyphonic CC controller input opened: %s\n", id.c_str());
                extra_inputs.push_back(std::move(next));
            }
        }
    };
    const auto disconnect_primary = [&] {
        const bool had_primary = input.value >= 0 || !state.input_name.empty();
        const std::string disconnected = std::move(state.input_name);
        state.input_name.clear();
        input.close();
        primary_dx7 = {};
        primary_monitor = {};
        if (polyphonic && had_primary) {
            pattern_.external_midi.push(nullptr, 0, disconnected, 0, false);
            pattern_.audio_wake.signal();
        }
    };
    const auto disconnect = [&] {
        disconnect_primary();
        close_extra_inputs();
    };
    const auto received_dx7 = [this](const uint8_t* bytes, size_t length) {
        std::lock_guard lock(mutex_);
        dx7_dump_.assign(bytes, bytes + length);
    };
    while (!quitting_) {
        bool changed = false;
        model::ExternalSettings next;
        {
            std::lock_guard lock(mutex_);
            if (revision != revision_) {
                changed = true;
                revision = revision_;
                next = settings_;
            }
            if (rescan_revision != rescan_revision_) {
                rescan_revision = rescan_revision_;
                discovery.refresh();
                scan = {};
            }
        }
        const bool active_polyphonic = pattern_.polyphonic();
        if (active_polyphonic != polyphonic) {
            disconnect();
            polyphonic = active_polyphonic;
            groove.shutdown();
            encoder.close();
            encoder_bus.reset(-1);
            encoder_poller.clear();
            scan = {};
        }
        if (changed) {
            settings = std::move(next);
            disconnect();
            encoder.close();
            encoder_bus.reset(-1);
            encoder_poller.clear();
            const bool want_grove = settings.encoder && settings.encoder_bus == "/dev/i2c-1";
            scan = grove.sync(want_grove) ? std::chrono::steady_clock::now() + 250ms
                                          : std::chrono::steady_clock::time_point{};
        }
        const auto now = std::chrono::steady_clock::now();
        const bool devices_changed = discovery.read(devices, ports, state.audio_sinks);
        const bool rescan = devices_changed || now >= scan;
        if (rescan) {
            state.midi_ports.clear();
            for (const auto& port : ports) state.midi_ports.push_back(port.id);
            if (settings.destination.rfind("/dev/pts/", 0) == 0)
                state.midi_ports.insert(state.midi_ports.begin(), settings.destination);
            if ((polyphonic || settings.midi_in) && input.value < 0) {
                input.value = open_port(ports, settings.source, O_RDONLY);
                if (input.value >= 0) {
                    state.input_name = settings.source.empty() ?
                        (ports.empty() ? "MIDI" : ports.front().id) : settings.source;
                    if (polyphonic) std::fprintf(stderr, "Polyphonic MIDI input opened: %s\n", state.input_name.c_str());
                }
            }
            if (settings.encoder && encoder.value < 0 && settings.encoder_bus.rfind("/dev/i2c-",0) == 0 &&
                settings.encoder_bus.size() > 9 && settings.encoder_bus.find_first_not_of("0123456789",9) == std::string::npos) {
                if (settings.encoder_bus == "/dev/i2c-1" && grove.sync(true)) {
                    scan = now + 250ms;
                } else {
                    encoder.value = ::open(settings.encoder_bus.c_str(), O_RDWR | O_CLOEXEC);
                    encoder_bus.reset(encoder.value);
                    if (encoder.value >= 0) {
                        const auto found = discover_i2c_encoders(encoder_bus);
                        state.i2c_hub_detected = found.hub_detected;
                        state.i2c_hub_address = found.hub_address;
                        if (found.units.empty() && found.cardkbs.empty()) {
                            encoder.close();
                            encoder_bus.reset(-1);
                            encoder_poller.clear();
                        } else {
                            encoder_poller.configure(found);
                            encoder_wake = now + 5ms;
                            for (const auto& u : found.units)
                                std::fprintf(stderr, "8Encoder connected: %s %s (fw=%u)\n",
                                             settings.encoder_bus.c_str(), u.id.c_str(), u.firmware);
                            for (const auto& kb : found.cardkbs)
                                std::fprintf(stderr, "CardKB connected: %s %s\n",
                                             settings.encoder_bus.c_str(), kb.id.c_str());
                        }
                    }
                    scan = now + 1s;
                }
            } else {
                if (!settings.encoder) {
                    state.i2c_hub_detected = false;
                    state.i2c_hub_address = 0;
                }
                scan = now + 1s;
            }
        }
        if (encoder.value >= 0 && !encoder_poller.empty() && now >= encoder_wake) {
            const auto on_frame = [this](I2cEncoderUnit& unit,
                                         const uint8_t (&raw)[kEncoderDials * 4],
                                         std::array<int32_t, kEncoderDials>& previous,
                                         bool seeded,
                                         const std::array<int32_t, kEncoderDials>& deltas,
                                         const std::array<bool, kEncoderDials>& clicks,
                                         I2cEncoderBankPoller::Colors& next_colors) {
                for (int i = 0; i < kEncoderDials; ++i) {
                    const uint8_t* p = raw + i * 4;
                    previous[i] = static_cast<int32_t>(uint32_t(p[0]) | (uint32_t(p[1]) << 8) |
                                                       (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24));
                }
                pattern_.with_polyphonic([&](model::PolyphonicSession& session) {
                    const std::array<int32_t, kEncoderDials> effective_deltas = seeded ? deltas : std::array<int32_t, kEncoderDials>{};
                    session.i2c_encoder_frame(unit.id.c_str(), effective_deltas, unit.fine, clicks, next_colors,
                                              unit.last_dial, unit.last_value);
                    if (unit.last_dial >= 0 && unit.last_dial < kEncoderDials)
                        unit.last_fine = unit.fine[unit.last_dial];
                });
            };
            const auto on_cardkb = [this](const I2cCardKbUnit& kb, uint8_t key) {
                pattern_.midi_monitor.i2c_cardkb(kb.id, key);
                pattern_.with_polyphonic([&](model::PolyphonicSession& session) {
                    session.i2c_cardkb_key(kb.id.c_str(), key);
                });
            };
            if (!encoder_poller.step(encoder_bus, now, encoder_wake, on_frame, on_cardkb)) {
                encoder_poller.clear();
                encoder.close();
                encoder_bus.reset(-1);
            }
        }
        if (polyphonic) {
            groove.tick(ports, state, settings.destination);
            sync_extra_inputs(rescan);
        } else state.groove_outputs.clear();
        state.input = input.value >= 0 || std::any_of(extra_inputs.begin(), extra_inputs.end(),
            [](const ExtraInput& item) { return item.fd.value >= 0; });
        state.output = !state.groove_outputs.empty();
        state.grove_powered = grove.powered();
        state.encoder = encoder.value >= 0 && !encoder_poller.empty();
        state.i2c_encoders = encoder_poller.snapshot();
        state.i2c_cardkbs = encoder_poller.cardkb_snapshot();
        if (encoder_poller.hub_detected()) {
            state.i2c_hub_detected = true;
            state.i2c_hub_address = encoder_poller.hub_address();
        }
        {
            std::lock_guard lock(mutex_);
            status_ = state;
        }
        std::array<pollfd, 9> poll_fds{};
        nfds_t poll_count = 0;
        poll_fds[poll_count++] = {input.value, POLLIN, 0};
        std::array<int, 8> extra_slot{};
        for (size_t i = 0; i < extra_inputs.size() && poll_count < poll_fds.size(); ++i) {
            if (extra_inputs[i].fd.value < 0) continue;
            extra_slot[poll_count - 1] = int(i);
            poll_fds[poll_count++] = {extra_inputs[i].fd.value, POLLIN, 0};
        }
        if (poll(poll_fds.data(), poll_count, state.groove_outputs.empty() && encoder.value < 0 ? 5 : 2) <= 0) continue;

        if (poll_fds[0].revents) {
            uint8_t bytes[128];
            const auto received = ::read(input.value, bytes, polyphonic ? model::MidiInputRing::packet_size : sizeof(bytes));
            if (received > 0) {
                if (polyphonic) {
                    const auto read_us = trace_midi ? performance_trace::now_us() : 0;
                    primary_monitor.record(midi_monitor, state.input_name, bytes, received, midi_monitor.timestamp());
                    const auto musical = primary_dx7.split(bytes, received, received_dx7);
                    if (musical) {
                        pattern_.external_midi.push(bytes, musical, state.input_name, read_us);
                        pattern_.audio_wake.signal();
                    }
                }
            } else if (received == 0 || (errno != EAGAIN && errno != EINTR) ||
                       (poll_fds[0].revents & (POLLERR | POLLHUP | POLLNVAL))) disconnect_primary();
        }
        for (nfds_t p = 1; p < poll_count; ++p) {
            if (!poll_fds[p].revents) continue;
            auto& extra = extra_inputs[extra_slot[p - 1]];
            uint8_t bytes[model::MidiInputRing::packet_size];
            const auto received = ::read(extra.fd.value, bytes, sizeof(bytes));
            if (received > 0) {
                const auto read_us = trace_midi ? performance_trace::now_us() : 0;
                extra.monitor.record(midi_monitor, extra.id, bytes, received, midi_monitor.timestamp());
                const auto musical = extra.dx7.split(bytes, received, received_dx7);
                if (musical) {
                    pattern_.external_midi.push(bytes, musical, extra.id, read_us, true);
                    pattern_.audio_wake.signal();
                }
            } else if (received == 0 || (errno != EAGAIN && errno != EINTR) ||
                       (poll_fds[p].revents & (POLLERR | POLLHUP | POLLNVAL))) {
                lose_extra(extra);
                pattern_.audio_wake.signal();
            }
        }
    }
    priority.restore();
#ifdef ZEROACID_PERF_TRACE
    scheduling.report("external_io");
#endif
    groove.shutdown();
    disconnect();
}
#else
void ExternalIo::run() {}
#endif
}
