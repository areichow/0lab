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
constexpr const char* sources[] = {"ALL", "EXT", "INT", "I2C"};
constexpr const char* types[] = {"ALL", "Notes", "CC+Auto", "CC", "Auto", "Other"};

std::string short_i2c_tag(std::string_view unit) {
    if (unit.empty()) return "I2C";
    const auto at = unit.find('@');
    std::string head(at == std::string_view::npos ? unit : unit.substr(0, at));
    for (char& ch : head)
        if (ch >= 'a' && ch <= 'z') ch = char(ch - 'a' + 'A');
    if (head.size() > 3) head.resize(3);
    return head;
}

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
    if (e.source == MidiMonitorSource::I2c) {
        if (e.status == 0x01) return "Dial";
        if (e.status == 0x02) return "Btn";
        if (e.status == 0x03) return "Key";
        return "I2C";
    }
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
    if (e.source == MidiMonitorSource::I2c) {
        if (e.status == 0x01) {
            std::snprintf(text, sizeof text, "D%u %u", unsigned(e.first) + 1, unsigned(e.second));
        } else if (e.status == 0x02) {
            std::snprintf(text, sizeof text, "D%u %s", unsigned(e.first) + 1, e.second ? "FINE" : "STD");
        } else if (e.status == 0x03) {
            if (e.first >= 32 && e.first <= 126)
                std::snprintf(text, sizeof text, "'%c' 0x%02X", char(e.first), unsigned(e.first));
            else
                std::snprintf(text, sizeof text, "0x%02X", unsigned(e.first));
        } else {
            std::snprintf(text, sizeof text, "%u %u", unsigned(e.first), unsigned(e.second));
        }
        return text;
    }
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

bool TrackViewModel::MidiMonitor::Filters::matches(const platform::MidiMonitorEvent& e) const {
    const bool any_ch_filter = channels.any() || !i2c_controllers.empty();
    const bool ch_ok = !any_ch_filter ||
        (e.source == MidiMonitorSource::I2c
            ? i2c_controllers.count(e.port.data()) != 0
            : channels[e.channel]);
    return (!direction || direction == int(e.direction) + 1) &&
           (ports.empty() || ports.count(e.port.data())) &&
           (!source || source == int(e.source) + 1) &&
           ch_ok &&
           type_matches(type, e.type);
}

bool TrackViewModel::midi_monitor_input(app::InputCommand command) {
    auto& monitor = midi_monitor_;
    auto& filters = monitor.filters;
    const auto close = [&] {
        monitor.visible = false;
        monitor.menu = -1;
        monitor.paused = false;
        monitor.frozen.clear();
        monitor.older = 0;
    };
    if (command.action == InputAction::MidiLog) {
        if (monitor.visible) close();
        else {
            help_.visible = false;
            if (led_picker_.visible) {
                led_picker_.visible = false;
                app_.with_polyphonic([](auto& s) { s.clear_i2c_led_preview(); });
            }
            source_picker_.visible = false;
            if (browser_ == Browser::LearnManager || browser_ == Browser::I2cDevices || browser_ == Browser::PatchManager)
                browser_ = Browser::None;
            monitor.visible = true;
        }
        return true;
    }
    if (!monitor.visible || confirming() || naming()) return false;
    const auto reset = [&] {
        if (filters.is_default()) return;
        if (monitor.undo.size() == 32) monitor.undo.erase(monitor.undo.begin());
        monitor.undo.push_back({filters, {}});
        monitor.redo.clear();
        filters = {};
        monitor.older = 0;
    };
    const auto edited = [&] { monitor.redo.clear(); monitor.older = 0; };
    const auto endpoints = [&] {
        const auto status = app_.external_status();
        auto ids = filters.ports;
        ids.insert("");
        for (const auto& id : status.midi_ports) if (!id.empty()) ids.insert(id);
        for (const auto& id : status.groove_outputs) ids.insert(id);
        if (!status.input_name.empty()) ids.insert(status.input_name);
        for (const auto& u : status.i2c_encoders) if (!u.id.empty()) ids.insert(u.id);
        for (const auto& kb : status.i2c_cardkbs) if (!kb.id.empty()) ids.insert(kb.id);
        for (const auto& e : monitor.history) ids.insert(e.port.data());
        for (const auto& e : monitor.frozen) ids.insert(e.port.data());
        monitor.endpoints.assign(ids.begin(), ids.end());
    };
    const auto refresh_i2c_units = [&] {
        const auto status = app_.external_status();
        auto ids = filters.i2c_controllers;
        for (const auto& u : status.i2c_encoders) if (!u.id.empty()) ids.insert(u.id);
        for (const auto& kb : status.i2c_cardkbs) if (!kb.id.empty()) ids.insert(kb.id);
        for (const auto& e : monitor.history)
            if (e.source == MidiMonitorSource::I2c && e.port[0]) ids.insert(e.port.data());
        for (const auto& e : monitor.frozen)
            if (e.source == MidiMonitorSource::I2c && e.port[0]) ids.insert(e.port.data());
        monitor.i2c_units.assign(ids.begin(), ids.end());
    };
    const auto scroll = [&](int delta) {
        const auto& events = monitor.paused ? monitor.frozen : monitor.history;
        const int count = std::count_if(events.begin(), events.end(), [&](const auto& e) { return filters.matches(e); });
        monitor.older = std::clamp(monitor.older + delta, 0, std::max(0, count - MidiMonitorView::page_size));
    };
    switch (command.action) {
        case InputAction::Softkey:
            if (monitor.menu >= 0) return true;
            switch (command.value) {
                case 4:
                    update_midi_monitor();
                    monitor.paused = !monitor.paused;
                    if (monitor.paused) monitor.frozen = monitor.history;
                    else { monitor.frozen.clear(); monitor.older = 0; }
                    break;
                case 5:
                    app_.midi_monitor().drain([](const auto&) {});
                    monitor.history.clear();
                    monitor.frozen.clear();
                    monitor.dropped = 0;
                    monitor.older = 0;
                    reset();
                    break;
                case 6: reset(); break;
                case 7: filters.type = cycle(filters.type, std::size(types), 1); edited(); break;
                case 8: filters.direction = cycle(filters.direction, std::size(directions), 1); edited(); break;
            }
            return true;
        case InputAction::Project:
            if (command.value == 'p' || command.value == 's') {
                if (command.value == 'p') close();
                return false;
            }
            if (monitor.menu < 0 && (command.value == 'z' || command.value == 'y')) {
                const bool redo = command.value == 'y';
                auto& from = redo ? monitor.redo : monitor.undo;
                auto& to = redo ? monitor.undo : monitor.redo;
                if (!from.empty()) {
                    const auto& change = from.back();
                    filters = redo ? change.after : change.before;
                    to.push_back(std::move(from.back()));
                    from.pop_back();
                    monitor.older = 0;
                }
            }
            return true;
        case InputAction::Pane:
            if (monitor.menu < 0) monitor.filter_focus = !monitor.filter_focus;
            return true;
        case InputAction::PageStep:
            if (monitor.menu >= 0) {
                const int count = monitor.menu == 0 ? int(monitor.endpoints.size()) + 1 :
                                  monitor.menu == 1 ? int(std::size(sources)) :
                                  17 + int(monitor.i2c_units.size());
                monitor.row = command.page_target(monitor.row, count - 1, 7);
            } else if (!monitor.filter_focus || command.list_key()) {
                monitor.filter_focus = false;
                const int rows = command.edge() ? int(MidiMonitorLog::history_capacity) : MidiMonitorView::page_size;
                scroll(-command.value * rows);
            }
            return true;
        case InputAction::Steer: {
            const int key = command.value;
            const int delta = key == 'f' ? -1 : 1;
            if (monitor.menu >= 0) {
                const int count = monitor.menu == 0 ? int(monitor.endpoints.size()) + 1 :
                                  monitor.menu == 1 ? int(std::size(sources)) :
                                  17 + int(monitor.i2c_units.size());
                if (key == 'f' || key == 'x') monitor.row = std::clamp(monitor.row + delta, 0, count - 1);
                if (key == '\n') {
                    const int row = monitor.row;
                    if (monitor.menu == 0) {
                        if (!row) filters.ports.clear();
                        else if (!filters.ports.erase(monitor.endpoints[row - 1])) filters.ports.insert(monitor.endpoints[row - 1]);
                    } else if (monitor.menu == 1) {
                        filters.source = row;
                        monitor.menu = -1;
                    } else if (!row) {
                        filters.channels.reset();
                        filters.i2c_controllers.clear();
                    } else if (row <= 16) {
                        filters.channels.flip(row);
                    } else {
                        const auto& unit = monitor.i2c_units[row - 17];
                        if (!filters.i2c_controllers.erase(unit)) filters.i2c_controllers.insert(unit);
                    }
                    edited();
                }
            } else if (!monitor.filter_focus) {
                if (key == 'f' || key == 'x') scroll(-delta);
            } else if (key == 'z' || key == 'c') {
                monitor.field = cycle(monitor.field, 3, key == 'c' ? 1 : -1);
            } else if (key == '\n') {
                monitor.menu = monitor.field;
                if (monitor.menu == 0) endpoints();
                else if (monitor.menu == 2) refresh_i2c_units();
                monitor.row = monitor.menu == 1 ? filters.source : 0;
            } else if (key == 'f' || key == 'x') {
                if (monitor.field == 0) {
                    endpoints();
                    int index = 0;
                    if (filters.ports.size() == 1)
                        index = int(std::find(monitor.endpoints.begin(), monitor.endpoints.end(), *filters.ports.begin()) -
                                    monitor.endpoints.begin()) + 1;
                    index = cycle(index, monitor.endpoints.size() + 1, delta);
                    filters.ports.clear();
                    if (index) filters.ports.insert(monitor.endpoints[index - 1]);
                } else if (monitor.field == 1) {
                    filters.source = cycle(filters.source, std::size(sources), delta);
                } else {
                    refresh_i2c_units();
                    const int total = 17 + int(monitor.i2c_units.size());
                    int idx = 0;
                    if (filters.channels.count() == 1 && filters.i2c_controllers.empty()) {
                        for (int ch = 1; ch <= 16; ++ch) if (filters.channels[ch]) { idx = ch; break; }
                    } else if (filters.channels.none() && filters.i2c_controllers.size() == 1) {
                        const auto it = std::find(monitor.i2c_units.begin(), monitor.i2c_units.end(),
                                                  *filters.i2c_controllers.begin());
                        if (it != monitor.i2c_units.end()) idx = 17 + int(it - monitor.i2c_units.begin());
                    }
                    idx = cycle(idx, total, delta);
                    filters.channels.reset();
                    filters.i2c_controllers.clear();
                    if (idx >= 1 && idx <= 16) filters.channels.set(idx);
                    else if (idx >= 17) filters.i2c_controllers.insert(monitor.i2c_units[idx - 17]);
                }
                edited();
            }
            return true;
        }
        case InputAction::Unwind:
            if (monitor.menu >= 0) monitor.menu = -1;
            else close();
            return true;
        case InputAction::Panic:
        case InputAction::QuitRequested:
        case InputAction::MapManager:
        case InputAction::Screen:
            close();
            return false;
        case InputAction::Transport:
        case InputAction::Dub:
        case InputAction::Take:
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
    const auto& filters = monitor.filters;
    auto& view = v.midi_monitor;
    view.visible = true;
    view.paused = monitor.paused;
    view.focus = monitor.filter_focus ? monitor.field : -1;
    view.dropped = monitor.dropped;
    view.cpu_cores = device_status_.cpu_core_percent;
    view.direction = directions[filters.direction];
    view.type = types[filters.type];
    std::string channels, first;
    for (int ch = 1; ch <= 16; ++ch) if (filters.channels[ch]) {
        if (first.empty()) first = std::to_string(ch);
        else channels += ' ';
        channels += std::to_string(ch);
    }
    for (const auto& unit : filters.i2c_controllers) {
        const auto tag = short_i2c_tag(unit);
        if (first.empty()) first = tag;
        else channels += ' ';
        channels += tag;
    }
    if (channels.size() > 9) channels = first + " ...";
    view.filters = {filters.ports.empty() ? "ALL" : filters.ports.size() == 1 ?
                    compact_port(*filters.ports.begin(), 18) : "...", sources[filters.source],
                    channels.empty() ? "ALL" : channels};
    if (monitor.menu >= 0) {
        constexpr const char* names[] = {"ENDPOINT", "SOURCE", "CHANNEL / I2C"};
        view.menu_title = names[monitor.menu];
        view.option = monitor.row;
        const auto append = [&](std::string name, bool checked) {
            view.options.push_back(std::string(checked ? "[x] " : "[ ] ") + name);
        };
        if (monitor.menu == 0) {
            append("ALL", filters.ports.empty());
            for (const auto& port : monitor.endpoints)
                append(port.empty() ? "Sequencer" : port, filters.ports.count(port));
        } else if (monitor.menu == 1) {
            for (int i = 0; i < int(std::size(sources)); ++i) append(sources[i], filters.source == i);
        } else {
            append("ALL", filters.channels.none() && filters.i2c_controllers.empty());
            for (int ch = 1; ch <= 16; ++ch) append(std::to_string(ch), filters.channels[ch]);
            for (const auto& unit : monitor.i2c_units)
                append("I2C " + unit + " (" + short_i2c_tag(unit) + ")", filters.i2c_controllers.count(unit) != 0);
        }
        view.first_option = std::clamp(view.option - 3, 0, std::max(0, int(view.options.size()) - 7));
    }

    const auto& events = monitor.paused ? monitor.frozen : monitor.history;
    std::array<const MidiMonitorEvent*, MidiMonitorLog::history_capacity> matches;
    int count = 0;
    for (const auto& event : events) if (filters.matches(event)) matches[count++] = &event;
    const int older = std::min(monitor.older, std::max(0, count - MidiMonitorView::page_size));
    const int end = count - older, start = std::max(0, end - MidiMonitorView::page_size);
    view.first = start;
    view.total = count;
    view.back = start > 0;
    view.forward = older > 0;
    for (int i = start; i < end; ++i) {
        const auto& e = *matches[i];
        char timestamp[24];
        std::snprintf(timestamp, sizeof timestamp, "%llu.%03u",
                      static_cast<unsigned long long>(e.us / 1000000), unsigned(e.us / 1000 % 1000));
        const std::string ch_col = e.source == MidiMonitorSource::I2c
            ? short_i2c_tag(e.port.data())
            : (e.channel ? std::to_string(e.channel) : "--");
        view.rows[view.row_count++] = {timestamp, directions[int(e.direction) + 1], compact_port(e.port.data(), 13),
                                      sources[int(e.source) + 1], ch_col,
                                      e.type == MidiMonitorType::Automation ? "Auto" : label(e), detail(e)};
    }
}
}
