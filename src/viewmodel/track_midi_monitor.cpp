// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"

#include <algorithm>
#include <cstdio>
#include <set>

namespace viewmodel {
namespace {
using namespace platform;
using app::InputAction;

constexpr const char* directions[] = {"ALL", "IN", "OUT"};
constexpr const char* sources[] = {"ALL", "EXT", "INT"};
constexpr const char* types[] = {"ALL", "Notes", "CC+Auto", "CC", "Auto", "Other"};

template<typename T>
int cycle(int value, T count, int delta) {
    return (value + int(count) + delta) % int(count);
}

std::string compact_port(std::string_view port, size_t columns) {
    if (port.empty()) return "Sequencer";
    if (port.size() <= columns) return std::string(port);
    return "~" + std::string(port.substr(port.size() - columns + 1));
}

bool type_matches(int selected, MidiMonitorType type) {
    switch (selected) {
        case 1: return type == MidiMonitorType::Notes;
        case 2: return type == MidiMonitorType::Cc || type == MidiMonitorType::Automation;
        case 3: return type == MidiMonitorType::Cc;
        case 4: return type == MidiMonitorType::Automation;
        case 5: return type == MidiMonitorType::Other;
        default: return true;
    }
}

const char* label(const MidiMonitorEvent& e) {
    switch (e.status < 0xf0 ? e.status & 0xf0 : e.status) {
        case 0x80: return "Note-";
        case 0x90: return e.second ? "Note+" : "Note-";
        case 0xa0: return "PolyAT";
        case 0xb0: return "CC";
        case 0xc0: return "Prog";
        case 0xd0: return "ChAT";
        case 0xe0: return "Bend";
        case 0xf0: return "SysEx";
        case 0xf1: return "MTC";
        case 0xf2: return "SPP";
        case 0xf3: return "Song";
        case 0xf6: return "Tune";
        case 0xf7: return "EOX";
        case 0xf8: return "Clock";
        case 0xfa: return "Start";
        case 0xfb: return "Cont";
        case 0xfc: return "Stop";
        case 0xfe: return "Sense";
        case 0xff: return "Reset";
        default: return "Other";
    }
}

std::string detail(const MidiMonitorEvent& e) {
    char text[40];
    if (e.type == MidiMonitorType::Automation) {
        std::snprintf(text, sizeof text, "P%u %.4g T%u", unsigned(e.parameter), double(e.value), e.track);
    } else if (e.track) {
        std::snprintf(text, sizeof text, "%u %u T%u", unsigned(e.first), unsigned(e.second), e.track);
    } else if (e.status == 0xf0) {
        std::snprintf(text, sizeof text, "%u bytes", e.sysex_bytes);
    } else if (e.status == 0xf2 || (e.status & 0xf0) == 0xe0) {
        std::snprintf(text, sizeof text, "%u", e.first | (unsigned(e.second) << 7));
    } else if (e.status >= 0x80 && e.status < 0xc0) {
        std::snprintf(text, sizeof text, "%u %u", unsigned(e.first), unsigned(e.second));
    } else if ((e.status >= 0xc0 && e.status < 0xe0) || e.status == 0xf1 || e.status == 0xf3) {
        std::snprintf(text, sizeof text, "%u", unsigned(e.first));
    } else {
        std::snprintf(text, sizeof text, "%02X", unsigned(e.status));
    }
    return text;
}
}

void TrackViewModel::update_midi_monitor() {
    auto& monitor = midi_monitor_;
    const auto before = monitor.history.size();
    monitor.dropped += app_.midi_monitor().drain([&](const auto& event) { monitor.history.push_back(event); });
    if (before == monitor.history.size()) return;
    const auto chronological = [](const auto& a, const auto& b) { return a.us < b.us; };
    if (!std::is_sorted(monitor.history.begin(), monitor.history.end(), chronological))
        std::stable_sort(monitor.history.begin(), monitor.history.end(), chronological);
    if (monitor.history.size() > MidiMonitorLog::history_capacity)
        monitor.history.erase(monitor.history.begin(), monitor.history.end() - MidiMonitorLog::history_capacity);
}

bool TrackViewModel::midi_monitor_input(app::InputCommand command) {
    if (browser_ != Browser::MidiMonitor) return false;
    auto& monitor = midi_monitor_;
    switch (command.action) {
        case InputAction::Softkey:
            if (command.value == 4) {
                update_midi_monitor();
                monitor.paused = !monitor.paused;
                if (monitor.paused) monitor.frozen = monitor.history;
                else monitor.frozen.clear();
            } else if (command.value == 5) {
                app_.midi_monitor().drain([](const auto&) {});
                monitor.history.clear();
                monitor.frozen.clear();
                monitor.dropped = 0;
            }
            return true;
        case InputAction::Steer:
            if (command.value == 'f' || command.value == 'x') {
                monitor.focus = cycle(monitor.focus, 5, command.value == 'x' ? 1 : -1);
                return true;
            }
            if (command.value == 'z' || command.value == 'c') {
                const int delta = command.value == 'c' ? 1 : -1;
                switch (monitor.focus) {
                    case 0: monitor.direction = cycle(monitor.direction, std::size(directions), delta); break;
                    case 1: {
                        // Full endpoint IDs are compared, including when the displayed label is shortened.
                        const auto status = app_.external_status();
                        std::set<std::string> endpoints{""};
                        for (const auto& id : status.midi_ports) if (!id.empty()) endpoints.insert(id);
                        for (const auto& id : status.groove_outputs) endpoints.insert(id);
                        if (!status.input_name.empty()) endpoints.insert(status.input_name);
                        const auto add = [&](const auto& events) {
                            for (const auto& e : events) endpoints.insert(e.port.data());
                        };
                        add(monitor.history);
                        add(monitor.frozen);
                        if (monitor.port) endpoints.insert(*monitor.port);
                        std::vector<std::optional<std::string>> ports{std::nullopt};
                        for (const auto& id : endpoints) ports.emplace_back(id);
                        const int item = int(std::find(ports.begin(), ports.end(), monitor.port) - ports.begin());
                        monitor.port = ports[cycle(item, ports.size(), delta)];
                        break;
                    }
                    case 2: monitor.source = cycle(monitor.source, std::size(sources), delta); break;
                    case 3: monitor.channel = cycle(monitor.channel, 17, delta); break;
                    case 4: monitor.type = cycle(monitor.type, std::size(types), delta); break;
                }
            }
            return true;
        case InputAction::Unwind:
        case InputAction::Panic:
        case InputAction::QuitRequested:
            browser_ = Browser::None;
            monitor.paused = false;
            monitor.frozen.clear();
            return command.action == InputAction::Unwind;
        case InputAction::Reset:
        case InputAction::System:
        case InputAction::NoteUp:
            return false;
        case InputAction::TrackMute:
        case InputAction::PadMute:
            return command.mute_phase != app::MutePhase::Finish && command.mute_phase != app::MutePhase::Restore;
        default: return true;
    }
}

void TrackViewModel::midi_monitor_view(TrackView& v) const {
    const auto& monitor = midi_monitor_;
    auto& view = v.midi_monitor;
    view.visible = true;
    view.paused = monitor.paused;
    view.focus = monitor.focus;
    view.dropped = monitor.dropped;
    if (monitor.port) view.endpoint = monitor.port->empty() ? "Sequencer" : *monitor.port;
    view.filters = {directions[monitor.direction], monitor.port ? compact_port(*monitor.port, 16) : "ALL",
                    sources[monitor.source], monitor.channel ? std::to_string(monitor.channel) : "ALL",
                    types[monitor.type]};

    const auto& events = monitor.paused ? monitor.frozen : monitor.history;
    for (auto event = events.rbegin(); event != events.rend() && view.row_count < int(view.rows.size()); ++event) {
        const auto& e = *event;
        const int direction = int(e.direction) + 1;
        const int source = int(e.source) + 1;
        if ((monitor.direction && monitor.direction != direction) ||
            (monitor.port && *monitor.port != e.port.data()) ||
            (monitor.source && monitor.source != source) ||
            (monitor.channel && monitor.channel != e.channel) ||
            !type_matches(monitor.type, e.type)) continue;
        char timestamp[24];
        std::snprintf(timestamp, sizeof timestamp, "%llu.%03u",
                      static_cast<unsigned long long>(e.us / 1000000), unsigned(e.us / 1000 % 1000));
        view.rows[view.row_count++] = {timestamp, directions[direction], compact_port(e.port.data(), 13), sources[source],
                                      e.channel ? std::to_string(e.channel) : "--",
                                      e.type == MidiMonitorType::Automation ? "Auto" : label(e), detail(e)};
    }
    std::reverse(view.rows.begin(), view.rows.begin() + view.row_count);
}
}
