// SPDX-License-Identifier: MIT
#include "external_io.h"
#include "audio_thread_priority.h"
#include "midi_input.h"
#include "pattern.h"
#include <chrono>
#include <condition_variable>
#include <cstdlib>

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

void ExternalIo::publish_controls(const model::SynthControls& before, const model::SynthControls& after) {
    if (before == after) return;
    std::lock_guard lock(mutex_);
    if (!settings_.midi_out) return;
    for (int voice = 0; voice < 2; ++voice)
        for (size_t i = 0; i < before[voice].size(); ++i)
            if (before[voice][i] != after[voice][i]) pending_cc_[voice][i] = after[voice][i];
}

ExternalStatus ExternalIo::status() const {
    std::lock_guard lock(mutex_);
    return status_;
}

#if defined(__linux__)
namespace {
namespace fs = std::filesystem;
using namespace std::chrono_literals;

struct Fd {
    int value = -1;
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

    void tick(const std::vector<Port>& ports, ExternalStatus& status) {
        std::array<std::array<char, LAB_MIDI_PORT>, LAB_TRACKS + 1> active{};
        std::array<model::GrooveMidiPacket, 128> packets;
        unsigned count = 0, overflows = overflows_;
        const auto frame = pattern_.midi.audible_frame();
        if (!pattern_.try_midi_output([&](auto& session) {
            const auto& p = session.seq.project;
            for (int t = 0; t < LAB_TRACKS; ++t)
                std::strncpy(active[t].data(), session.midi_destination(t), LAB_MIDI_PORT - 1);
            if (p.sync_mode) std::copy_n(p.sync_output, LAB_MIDI_PORT, active.back().begin());
            overflows = session.midi_output_overflows();
            while (count < packets.size() && session.pop_midi_output(frame, packets[count])) ++count;
        })) return;
        const auto now = Clock::now();
        for (auto& [name, route] : routes_) route.wanted = false;
        for (const auto& name : active) {
            if (!name[0]) continue;
            used_ = true;
            auto& route = routes_[name.data()];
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
            if (route.fd.value >= 0 && !flush(route)) {
                route.fd.close();
                route.queue.clear();
                reset_session(name);
            }
            if (route.fd.value >= 0 && route.wanted) status.groove_outputs.push_back(name);
            if (!route.wanted && now >= route.expires) {
                reset_queue(route);
                flush(route);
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
                if (route.fd.value >= 0 && flush(route) && !route.queue.empty()) pending = true;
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

    static bool flush(Route& route) {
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

bool encoder_register(int fd, uint8_t reg, uint8_t* data, uint16_t count) {
    i2c_msg messages[] = {{0x41, 0, 1, &reg}, {0x41, I2C_M_RD, count, data}};
    i2c_rdwr_ioctl_data transfer{messages, 2};
    return ioctl(fd, I2C_RDWR, &transfer) == 2;
}

bool encoder_led(int fd, int index, const std::array<uint8_t,3>& rgb) {
    uint8_t data[] = {static_cast<uint8_t>(0x70 + index * 3), rgb[0], rgb[1], rgb[2]};
    i2c_msg message{0x41, 0, sizeof(data), data};
    i2c_rdwr_ioctl_data transfer{&message, 1};
    return ioctl(fd, I2C_RDWR, &transfer) == 1;
}

int32_t signed_counter(const uint8_t* bytes) {
    const uint32_t raw = uint32_t(bytes[0]) | uint32_t(bytes[1]) << 8 |
                         uint32_t(bytes[2]) << 16 | uint32_t(bytes[3]) << 24;
    return static_cast<int32_t>(raw);
}

bool poll_encoder(int fd, model::Pattern& pattern, bool& seeded,
                  std::array<int32_t,8>& previous, std::array<std::array<uint8_t,3>,8>& colors,
                  model::SynthControls& before, model::SynthControls& after) {
    uint8_t counters[32];
    for (int i = 0; i < 8; ++i)
        if (!encoder_register(fd, static_cast<uint8_t>(i * 4), counters + i * 4, 4)) return false;
    auto next = colors;
    constexpr unsigned tint[4][3] = {{242,188,159},{169,202,239},{197,181,244},{156,222,196}};
    pattern.with_active([&](MiniAcid& engine) {
        before = model::synth_controls(engine);
        for (int i = 0; i < 8; ++i) {
            const auto counter = signed_counter(counters + i * 4);
            const auto delta = int64_t(counter) - previous[i];
            previous[i] = counter;
            auto parameter = static_cast<TB303ParamId>(i % 4);
            if (seeded && delta) engine.adjust303Parameter(parameter, std::clamp<int64_t>(delta,-32,32), i / 4);
            const auto brightness = std::log1p(9.f * engine.parameter303(parameter, i / 4).normalized()) /
                                    std::log(10.f);
            for (int ch = 0; ch < 3; ++ch) next[i][ch] = std::lround(tint[i % 4][ch] * brightness);
        }
        after = model::synth_controls(engine);
    }, [&](model::PolyphonicSession& session) {
        session.encoder_frame(counters, previous, seeded);
        next.fill({80, 130, 170});
    });
    for (int i = 0; i < 8; ++i)
        if ((!seeded || colors[i] != next[i]) && !encoder_led(fd, i, next[i])) return false;
    colors = next;
    seeded = true;
    return true;
}
}

void ExternalIo::run() {
    Fd input, output, encoder;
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
    model::MidiInput router;
    model::MidiParser parser;
    model::ExternalSettings settings;
    ExternalStatus state;
    unsigned revision = ~0u;
    unsigned rescan_revision = 0;
    auto scan = std::chrono::steady_clock::time_point{};
    auto encoder_wake = scan;
    bool seeded = false;
    bool polyphonic = false;
    std::array<int32_t,8> counters{};
    std::array<std::array<uint8_t,3>,8> colors{};
    std::array<int,2> sounding{-1,-1};
    uint8_t drum_sounding = 0;
    bool write_failed = false;
    const auto send = [&](int kind, int channel, int note, int velocity) {
        if (output.value < 0) return;
        const uint8_t bytes[] = {static_cast<uint8_t>(kind | (channel - 1)),
                                 static_cast<uint8_t>(note), static_cast<uint8_t>(velocity)};
        if (::write(output.value, bytes, sizeof(bytes)) != sizeof(bytes)) write_failed = true;
    };
    const auto bass_off = [&](int voice) {
        if (sounding[voice] >= 0) send(0x80, settings.send[voice], sounding[voice], 0);
        sounding[voice] = -1;
    };
    const auto drum_off = [&](int lane) {
        if (!(drum_sounding & (1u << lane))) return;
        const auto& route = settings.drums[lane];
        send(0x80, route.send ? route.send : settings.send[2], route.send_note, 0);
        drum_sounding &= ~(1u << lane);
    };
    const auto release = [&] {
        for (int voice = 0; voice < 2; ++voice) bass_off(voice);
        for (int lane = 0; lane < 8; ++lane) drum_off(lane);
    };
    struct ExtraInput {
        std::string id;
        Fd fd;
    };
    std::vector<ExtraInput> extra_inputs;
    const auto close_extra_inputs = [&] {
        extra_inputs.clear();
    };
    const auto sync_extra_inputs = [&] {
        if (!polyphonic) { close_extra_inputs(); return; }
        std::vector<std::string> wanted;
        pattern_.try_midi_output([&](auto& session) {
            session.set_primary_midi_source(state.input_name.c_str());
            if (!session.tracks) return;
            for (int t = 0; t < LAB_TRACKS; ++t) {
                if (!session.seq.project.tracks[t].id) continue;
                for (const auto& route : session.tracks->parts[t].cc_routes) {
                    if (!route.source[0]) continue;
                    const std::string id(route.source.data());
                    if (id == state.input_name) continue;
                    if (std::find(wanted.begin(), wanted.end(), id) == wanted.end() && wanted.size() < 8)
                        wanted.push_back(id);
                }
            }
        });
        extra_inputs.erase(std::remove_if(extra_inputs.begin(), extra_inputs.end(), [&](const ExtraInput& item) {
            return std::find(wanted.begin(), wanted.end(), item.id) == wanted.end();
        }), extra_inputs.end());
        for (const auto& id : wanted) {
            const auto found = std::find_if(extra_inputs.begin(), extra_inputs.end(),
                [&](const ExtraInput& item) { return item.id == id; });
            if (found != extra_inputs.end()) {
                if (found->fd.value < 0) found->fd.value = open_port(ports, id, O_RDONLY);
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
    const auto disconnect = [&] {
        input.close();
        close_extra_inputs();
        state.input_name.clear();
        parser = {};
        if (polyphonic) {
            pattern_.external_midi.push(nullptr, 0, {});
            pattern_.audio_wake.signal();
        } else pattern_.with_active([&](MiniAcid& engine) {
            router.panic(engine);
            engine.setExternalMonitor(false);
        }, [](model::PolyphonicSession&) {});
    };
    while (!quitting_) {
        decltype(pending_cc_) controls;
        bool changed = false;
        model::ExternalSettings next;
        {
            std::lock_guard lock(mutex_);
            controls.swap(pending_cc_);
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
            release();
            disconnect();
            polyphonic = active_polyphonic;
            output.close();
            groove.shutdown();
            encoder.close();
            seeded = false;
            scan = {};
        }
        if (changed) {
            controls = {};
            release();
            settings = std::move(next);
            disconnect();
            output.close();
            encoder.close();
            seeded = false;
            scan = {};
        }
        const auto now = std::chrono::steady_clock::now();
        const bool devices_changed = discovery.read(devices, ports, state.audio_sinks);
        if (devices_changed || now >= scan) {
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
                    else pattern_.with_active([](MiniAcid& e) { e.setExternalMonitor(true); },
                                         [](model::PolyphonicSession&) {});
                }
            }
            if (!polyphonic && settings.midi_out && output.value < 0)
                output.value = open_port(ports, settings.destination, O_WRONLY);
            if (settings.encoder && encoder.value < 0 && settings.encoder_bus.rfind("/dev/i2c-",0) == 0 &&
                settings.encoder_bus.size() > 9 && settings.encoder_bus.find_first_not_of("0123456789",9) == std::string::npos) {
                encoder.value = ::open(settings.encoder_bus.c_str(), O_RDWR | O_CLOEXEC);
                if (encoder.value >= 0) {
                    uint8_t id[2]{};
                    if (!encoder_register(encoder.value, 0xfe, id, 1) ||
                        !encoder_register(encoder.value, 0xff, id + 1, 1) || !id[0] || id[0] == 255 || id[1] != 0x41)
                        encoder.close();
                    else std::fprintf(stderr, "8Encoder connected: %s\n", settings.encoder_bus.c_str());
                }
            }
            scan = now + 1s;
        }
        if (!pattern_.midi.playing.load() || pattern_.midi.overflow.exchange(false)) release();
        model::MidiStep step;
        std::array<bool,10> muted{};
        if (output.value >= 0) {
            pattern_.with_active([&](MiniAcid& e) {
                muted = {e.is303Muted(0), e.is303Muted(1), e.isKickMuted(), e.isSnareMuted(),
                         e.isHatMuted(), e.isOpenHatMuted(), e.isMidTomMuted(), e.isHighTomMuted(),
                         e.isRimMuted(), e.isClapMuted()};
            }, [](model::PolyphonicSession&) {});
            for (int i = 0; i < 2; ++i) if (muted[i]) bass_off(i);
            for (int i = 0; i < 8; ++i) if (muted[i+2]) drum_off(i);
            pollfd probe{output.value, POLLOUT, 0};
            if (poll(&probe, 1, 0) > 0 && (probe.revents & (POLLERR | POLLHUP | POLLNVAL))) write_failed = true;
        }
        while (pattern_.midi.pop(step)) {
            if (output.value < 0) continue;
            for (int voice = 0; voice < 2; ++voice) {
                const int note = muted[voice] ? -1 : step.note[voice];
                const bool legato = step.slide[voice] && note >= 0 && sounding[voice] >= 0;
                if (legato && sounding[voice] == note) continue;
                if (!legato) bass_off(voice);
                if (note >= 0) send(0x90, settings.send[voice], note, step.accent[voice] ? 115 : 85);
                if (legato) bass_off(voice);
                sounding[voice] = note;
            }
            for (int lane = 0; lane < 8; ++lane) {
                drum_off(lane);
                if (!(step.drums & (1u << lane)) || muted[lane + 2]) continue;
                const auto& route = settings.drums[lane];
                send(0x90, route.send ? route.send : settings.send[2], route.send_note,
                     step.drum_accent ? 115 : 85);
                drum_sounding |= 1u << lane;
            }
        }
        for (int voice = 0; voice < 2; ++voice)
            for (size_t i = 0; i < std::size(model::synth_cc); ++i)
                if (controls[voice][i])
                    send(0xb0, settings.send[voice], model::synth_cc[i], *controls[voice][i]);
        if (write_failed) {
            release();
            if (output.value >= 0) {
                for (int channel = 1; channel <= 16; ++channel) send(0xb0, channel, 123, 0);
            }
            output.close();
            write_failed = false;
        }
        if (encoder.value >= 0 && now >= encoder_wake) {
            model::SynthControls before{}, after{};
            if (!poll_encoder(encoder.value, pattern_, seeded, counters, colors, before, after)) {
                seeded = false;
                encoder.close();
            }
            publish_controls(before, after);
            encoder_wake = now + 35ms;
        }
        if (polyphonic) {
            groove.tick(ports, state);
            sync_extra_inputs();
        } else state.groove_outputs.clear();
        state.input = input.value >= 0 || std::any_of(extra_inputs.begin(), extra_inputs.end(),
            [](const ExtraInput& item) { return item.fd.value >= 0; });
        state.output = output.value >= 0 || !state.groove_outputs.empty();
        state.encoder = encoder.value >= 0;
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
        if (poll(poll_fds.data(), poll_count, state.groove_outputs.empty() ? 5 : 2) <= 0) continue;

        if (poll_fds[0].revents) {
            uint8_t bytes[128];
            const auto received = ::read(input.value, bytes, polyphonic ? model::MidiInputRing::packet_size : sizeof(bytes));
            if (received > 0) {
                if (polyphonic) {
                    const auto read_us = trace_midi ? performance_trace::now_us() : 0;
                    pattern_.external_midi.push(bytes, received, state.input_name, read_us);
                    pattern_.audio_wake.signal();
                } else pattern_.with_active([&](MiniAcid& engine) {
                    for (ssize_t i = 0; i < received; ++i)
                        parser.byte(bytes[i], [&](auto message) { router.receive(engine, settings, message); });
                }, [](model::PolyphonicSession&) {});
            } else if (received == 0 || (errno != EAGAIN && errno != EINTR) ||
                       (poll_fds[0].revents & (POLLERR | POLLHUP | POLLNVAL))) disconnect();
        }
        for (nfds_t p = 1; p < poll_count; ++p) {
            if (!poll_fds[p].revents) continue;
            auto& extra = extra_inputs[extra_slot[p - 1]];
            uint8_t bytes[model::MidiInputRing::packet_size];
            const auto received = ::read(extra.fd.value, bytes, sizeof(bytes));
            if (received > 0) {
                const auto read_us = trace_midi ? performance_trace::now_us() : 0;
                pattern_.external_midi.push(bytes, received, extra.id, read_us);
                pattern_.audio_wake.signal();
            } else if (received == 0 || (errno != EAGAIN && errno != EINTR) ||
                       (poll_fds[p].revents & (POLLERR | POLLHUP | POLLNVAL))) {
                extra.fd.close();
            }
        }
    }
    priority.restore();
#ifdef ZEROACID_PERF_TRACE
    scheduling.report("external_io");
#endif
    release();
    groove.shutdown();
    disconnect();
}
#else
void ExternalIo::run() {}
#endif
}
