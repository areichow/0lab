// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace viewmodel {
using app::InputAction;
using namespace model;

namespace {
enum Field { Port, Channel, Program, Sync, FirstCc };

int wrap(int value, int count) { return (value % count + count) % count; }

bool available_card(int card, bool external, bool drums) {
    return external || card == Channel || card == Sync || (drums && card == Port) || (!drums && card == Program);
}
}

void TrackViewModel::show_routing(bool pads) {
    show(Screen::RouteFx);
    fx_page_ = 2;
    second_pane_ = true;
    routing_pads_ = pads;
}

bool TrackViewModel::routing_input(app::InputCommand command) {
    const bool eng = page_ == Screen::Eng;
    const bool hub = page_ == Screen::RouteFx && fx_page_ == 2;
    if ((!eng && !hub) || confirming() || naming() || help_.visible || browsing()) return false;
    const auto action = command.action;
    const int key = command.value;
    if (action != InputAction::Steer && action != InputAction::Property && action != InputAction::Softkey &&
        action != InputAction::Pane && action != InputAction::PageStep && action != InputAction::Unwind &&
        action != InputAction::Edit) return false;

    bool handled = false;
    bool open_learn = false;
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot < 0 || !s.tracks) return;
        const auto& part = s.tracks->parts[slot];
        const bool external = part.engine.type == TrackType::Midi;
        const bool drums = part.engine.type == TrackType::Drums;
        if (eng && !external) return;
        handled = true;
        const auto& track = s.seq.project.tracks[slot];
        const auto& project = s.seq.project;

        if (action == InputAction::Unwind) {
            if (routing_cc_) routing_cc_ = false;
            else show(Screen::Seq);
            routing_notice_.clear();
            return;
        }
        if (action == InputAction::PageStep) {
            if (command.list_key()) {
                if (hub && drums && routing_pads_)
                    routing_pad_ = command.page_target(routing_pad_, s.descriptor(slot).voice_count - 1, 8);
                else {
                    const int column = routing_card_ % 2;
                    const int start = key < 0 ? (command.edge() ? 0 : column) : (command.edge() ? 7 : 6 + column);
                    const int stride = command.edge() ? 1 : 2;
                    for (int i = start; i >= 0 && i < 8; i -= key * stride) {
                        if (!available_card(i, external, drums)) continue;
                        routing_card_ = i;
                        routing_cc_ = false;
                        break;
                    }
                }
            }
            return;
        }
        routing_notice_.clear();
        if (action == InputAction::Pane) {
            if (hub && drums) routing_pads_ = !routing_pads_;
            else open_learn = true;
            routing_cc_ = false;
            return;
        }
        const bool pad_focus = hub && drums && routing_pads_;
        const int amount = key == 'k' ? 10 : key == 'n' ? -10 : key == 'm' ? 1 : -1;
        if (pad_focus && (action == InputAction::Steer || action == InputAction::Property)) {
            const int count = s.descriptor(slot).voice_count;
            if (!count) return;
            const int lane = std::clamp(routing_pad_, 0, count - 1);
            if (action == InputAction::Steer) {
                const int column = std::clamp(lane % 8 + (key == 'c') - (key == 'z'), 0, 7);
                const int row = std::clamp(lane / 8 + (key == 'f') - (key == 'x'), 0, 1);
                const int candidate = row * 8 + column;
                if (candidate < count) routing_pad_ = candidate;
            } else {
                const int pitch = routing_out_ ? s.drum_output_note(slot, lane) : s.drum_input_note(slot, lane);
                const int next = std::clamp(pitch + amount, 0, 127);
                if (next != pitch) {
                    const bool changed = routing_out_ ? s.change_drum_output_note(slot, lane, next) :
                        s.change_drum_input(slot, lane, next);
                    if (changed)
                        s.history.describe(routing_out_ ? "Change drum output note" : "Change drum input note",
                            std::string(routing_out_ ? "drum-out/" : "drum-in/") + std::to_string(selected_) + "/" + std::to_string(lane));
                    else routing_notice_ = "INPUT NOTE ALREADY USED";
                }
            }
            return;
        }
        if (pad_focus && action == InputAction::Softkey && key == 8) {
            routing_out_ = !routing_out_;
            return;
        }

        const int field = available_card(routing_card_, external, drums) ? routing_card_ : Channel;
        if (!external && !drums) routing_channel_ = ChannelField::Receive;
        if (drums && routing_channel_ == ChannelField::Thru) routing_channel_ = ChannelField::Receive;
        const auto* destination = s.midi_destination(slot);
        const int send_channel = drums ? part.drum_route.channel : track.send_channel;
        if (action == InputAction::Steer) {
            const int column = std::clamp(field % 2 + (key == 'c') - (key == 'z'), 0, 1);
            const int row = std::clamp(field / 2 + (key == 'x') - (key == 'f'), 0, 3);
            const int candidate = row * 2 + column;
            if (available_card(candidate, external, drums)) {
                if (candidate != field) routing_cc_ = false;
                routing_card_ = candidate;
            }
            return;
        }

        auto output = [&](const char* port, int channel, bool thru, const char* description) {
            const auto revision = s.seq.revision;
            const bool ok = drums ? s.change_drum_destination(slot, port, channel) :
                s.change_output(slot, port, channel, thru);
            if (!ok) routing_notice_ = "OUTPUT UNAVAILABLE";
            else if (s.seq.revision != revision) s.history.describe(description);
        };
        auto cycle_port = [&](int steps) {
            auto ports = app_.external_status().midi_ports;
            ports.insert(ports.begin(), "");
            const auto found = std::find(ports.begin(), ports.end(), destination);
            // The saved choice stays selected until the user explicitly changes it.
            const int current = found == ports.end() ? (steps > 0 ? -1 : 0) : int(found - ports.begin());
            const auto& port = ports[wrap(current + steps, int(ports.size()))];
            output(port.c_str(), send_channel, track.monitor, "Change MIDI port");
        };
        auto cycle_sync = [&](int steps) {
            const char* port = external || drums ? destination : project.sync_output;
            const int current = project.sync_mode;
            const int next = wrap(current + steps, 3);
            if (next && !port[0]) { routing_notice_ = "SELECT A SYNC OUTPUT"; return; }
            if (s.change_sync(port, next)) s.history.describe("Change MIDI sync");
        };

        if (action == InputAction::Softkey) {
            if (eng && key == 8) { show_routing(false); return; }
            if (key == 5) {
                if (external && field == Channel)
                    routing_channel_ = routing_channel_ == ChannelField::Send ? ChannelField::Receive :
                        routing_channel_ == ChannelField::Receive ? ChannelField::Thru : ChannelField::Send;
                if (drums && field == Channel && !pad_focus)
                    routing_channel_ = routing_channel_ == ChannelField::Send ? ChannelField::Receive : ChannelField::Send;
                routing_card_ = Channel;
                routing_cc_ = routing_pads_ = false;
            } else if (key == 4 && (external || drums)) {
                routing_card_ = Port;
                routing_cc_ = routing_pads_ = false;
                cycle_port(1);
            } else if (hub && key == 6 && external) {
                routing_card_ = Channel;
                routing_channel_ = ChannelField::Thru;
                routing_cc_ = false;
                output(track.output, track.send_channel, !track.monitor, "Toggle MIDI thru");
            } else if (hub && key == 6 && !external) {
                open_learn = true;
            } else if (key == 7) {
                routing_card_ = Sync;
                routing_cc_ = routing_pads_ = false;
                cycle_sync(1);
            } else if ((eng ? key == 6 : key == 8) && external) {
                if (field >= FirstCc) routing_cc_ = !routing_cc_;
                else routing_notice_ = "SELECT A CC SLIDER";
            }
            return;
        }
        if (action == InputAction::Edit) {
            if (key != '\n' || pad_focus) return;
            if (routing_cc_) routing_cc_ = false;
            else if (field == Port) cycle_port(1);
            else if (field == Sync) cycle_sync(1);
            else if (field == Channel && routing_channel_ == ChannelField::Thru)
                output(track.output, track.send_channel, !track.monitor, "Toggle MIDI thru");
            else if (field == Program) {
                const auto outputs = app_.external_status().groove_outputs;
                if (!destination[0] || !track.program) routing_notice_ = "SET PROGRAM AND PORT";
                else if (std::find(outputs.begin(), outputs.end(), destination) == outputs.end())
                    routing_notice_ = "OUTPUT UNAVAILABLE";
                else routing_notice_ = s.send_program(slot) ? "PROGRAM QUEUED" : "OUTPUT QUEUE FULL";
            }
            return;
        }

        if (field == Port) cycle_port(amount);
        else if (field == Sync) cycle_sync(amount);
        else if (field == Channel) {
            if (routing_channel_ == ChannelField::Send) {
                output(destination, 1 + wrap(send_channel - 1 + amount, 16),
                       track.monitor, "Change MIDI send channel");
            } else if (routing_channel_ == ChannelField::Thru) {
                const bool enable = amount > 0;
                output(track.output, track.send_channel, enable, "Toggle MIDI thru");
            } else {
                const auto revision = s.seq.revision;
                const int direction = amount < 0 ? -1 : 1;
                int next = 1 + wrap(track.channel - 1 + amount, 16);
                while (next != track.channel && std::any_of(std::begin(project.tracks), std::end(project.tracks),
                    [next](const auto& other) { return other.id && other.channel == next; }))
                    next = 1 + wrap(next - 1 + direction, 16);
                s.change_channel(slot, next);
                if (s.seq.revision != revision) s.history.describe("Change MIDI receive channel");
                else routing_notice_ = s.parameter_status();
            }
        } else if (field == Program) {
            if (external) {
                const auto revision = s.seq.revision;
                s.change_program(slot, track.program + amount);
                if (s.seq.revision != revision) s.history.describe("Change MIDI program", "program/" + std::to_string(selected_));
            } else if (!drums) {
                const int delta = key == 'k' ? 12 : key == 'n' ? -12 : key == 'm' ? 1 : -1;
                adjust_track_transpose(s, slot, delta);
                routing_notice_ = std::move(tracks_notice_);
                tracks_notice_.clear();
            }
        } else if (routing_cc_) {
            if (s.change_output_cc(slot, field - FirstCc, amount))
                s.history.describe("Assign outgoing CC", "out-cc/" + std::to_string(selected_) + "/" + std::to_string(field));
        } else {
            adjust_engine_control(s, slot, field - FirstCc, key);
            routing_notice_ = std::move(engine_notice_);
            engine_notice_.clear();
        }
    });
    if (open_learn) open_learn_manager();
    return handled;
}

void TrackViewModel::routing_view(TrackView& v, const PolyphonicSession& s, int slot) const {
    auto& route = v.routing;
    route.visible = true;
    route.notice = routing_notice_;
    const auto& track = s.seq.project.tracks[slot];
    const auto& project = s.seq.project;
    const bool external = v.type == TrackType::Midi;
    const bool eng = v.screen == Screen::Eng;
    const bool drums = v.type == TrackType::Drums;
    route.drum_map = !eng && routing_pads_ && drums;
    route.output_map = routing_out_;
    if (eng) v.pager = "PG 1/1";
    const auto* destination = s.midi_destination(slot);
    const auto port = destination[0] ? std::string(destination) : "OFF";
    const auto status = external || drums ? app_.external_status() : platform::ExternalStatus{};
    const bool available = !destination[0] ||
        std::find(status.midi_ports.begin(), status.midi_ports.end(), destination) != status.midi_ports.end();
    const int send_channel = drums ? s.tracks->parts[slot].drum_route.channel : track.send_channel;
    const auto rx = "CH" + std::to_string(track.channel);
    const auto tx = "CH" + std::to_string(send_channel);
    const std::string thru = !track.monitor ? "OFF" : !track.output[0] ? "WAIT" :
        status.input_name == track.output ? "BLOCK" : "ON";
    const auto port_short = port.size() > 13 ? port.substr(0, 12) + "~" : port;
    route.summary = external ? port_short + ">" + tx + " IN:" + rx + " THRU:" + thru :
        drums ? port_short + ">" + tx + " IN:" + rx +
            (route.drum_map ? (route.output_map ? " EDIT:OUT" : " EDIT:IN") : " TAB:PAD") : "IN:" + rx;

    if (route.drum_map) {
        const auto& d = s.descriptor(slot);
        for (unsigned i = 0; i < d.voice_count; ++i)
            route.pads[i] = {s.drum_label(slot, i), s.drum_input_note(slot, i), s.drum_output_note(slot, i)};
        route.focus = std::min(routing_pad_, int(d.voice_count) - 1);
        return;
    }

    route.focus = available_card(routing_card_, external, drums) ? routing_card_ : Channel;
    const auto card = [&](int field, std::string name, std::string value, float base, float live) {
        route.cards[field] = {field, std::move(name), std::move(value), base, live};
    };
    const auto channel = external || drums ? routing_channel_ : ChannelField::Receive;
    if (channel == ChannelField::Receive)
        card(Channel, "RECEIVE CH", rx, (track.channel - 1) / 15.f, (track.channel - 1) / 15.f);
    else if (channel == ChannelField::Thru)
        card(Channel, "INPUT THRU", thru, track.monitor, track.monitor);
    else card(Channel, "SEND CH", tx, (send_channel - 1) / 15.f, (send_channel - 1) / 15.f);

    constexpr const char* sync_names[]{"OFF", "CLOCK", "CLK+TRP"};
    std::string sync_label = "GLOBAL SYNC";
    if (project.sync_mode) sync_label = std::string("SYNC ") + project.sync_output;
    card(Sync, std::move(sync_label), sync_names[project.sync_mode], project.sync_mode / 2.f, project.sync_mode / 2.f);
    if (!external && !drums) {
        const auto& part = s.tracks->parts[slot];
        const int tr = part.transpose;
        const bool skipped = track_skipped_transpose_count(part) > 0;
        const std::string val = (tr > 0 ? "+" : "") + std::to_string(tr) + (skipped ? " st!" : " st");
        const float norm = float(tr - track_transpose_min) / float(track_transpose_max - track_transpose_min);
        card(Program, "TRANSPOSE", val, norm, norm);
        return;
    }
    card(Port, available ? "OUT PORT" : "PORT MISSING", port, destination[0] != 0, destination[0] != 0);
    if (!external) return;
    card(Program, "PROGRAM", track.program ? "PC " + std::to_string(track.program) : "OFF",
         track.program / 128.f, track.program / 128.f);
    for (int cc = 0; cc < LAB_MIDI_CCS; ++cc) {
        const int field = FirstCc + cc;
        const auto number = std::to_string(track.send_cc[cc]);
        if (routing_cc_ && route.focus == field)
            card(field, "ASSIGN CC#", number, track.send_cc[cc] / 119.f, track.send_cc[cc] / 119.f);
        else {
            const auto base = s.control_base(slot, cc);
            card(field, "CC" + number, std::to_string(int(base)), s.control_normal(slot, cc, base),
                 s.control_normal(slot, cc, s.control_value(slot, cc)));
        }
    }
}

namespace {
struct LearnEntry {
    int slot = 0;
    int track_num = 1;
    TrackId track_id = 0;
    uint16_t address = 0;
    uint32_t i2c_midi_id = 0;
    int channel = 1;
    int cc = 0;
    int shared = 1;
    bool explicit_channel = false;
    bool global_macro = false;
    bool is_i2c = false;
    bool is_midi_out = false;
    bool has_internal = false;
    bool has_midi_out = false;
    bool learning = false;
    int i2c_dial = -1;
    float depth = 1.0f;
    float offset = 0.0f;
    std::string i2c_unit;
    std::string scope_badge;
    std::string ch_text;
    std::string ctl_text;
    std::string source;
    std::string target;
};

struct LearnList {
    std::vector<LearnEntry> entries;
    int total_all = 0;
};

std::string format_signed_2(float value) {
    if (std::abs(value) < 0.005f) value = 0.0f;
    char buf[16];
    std::snprintf(buf, sizeof buf, "%+.2f", value);
    return buf;
}

int find_i2c_led_preset(uint32_t color) {
    for (int i = 0; i < int(kI2cLedPresets.size()); ++i)
        if (kI2cLedPresets[i].color == color) return i;
    return -1;
}

std::string format_i2c_led_name(uint32_t color) {
    if (const int idx = find_i2c_led_preset(color); idx >= 0) return kI2cLedPresets[idx].name;
    char buf[12];
    std::snprintf(buf, sizeof buf, "#%02X%02X%02X",
                  unsigned(i2c_led_r(color)), unsigned(i2c_led_g(color)), unsigned(i2c_led_b(color)));
    return buf;
}

std::string i2c_unit_short_label(const std::string& id) {
    if (id.empty()) return "ANY";
    const auto at = id.find('@');
    std::string head = at == std::string::npos ? id : id.substr(0, at);
    for (auto& c : head) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (head.size() > 4) head.resize(4);
    return head;
}

std::vector<std::string> collect_i2c_unit_choices(const PolyphonicSession& s, const platform::ExternalStatus& ext) {
    std::vector<std::string> units{""};
    const auto push = [&](const std::string& id) {
        if (!id.empty() && std::find(units.begin(), units.end(), id) == units.end())
            units.push_back(id);
    };
    for (const auto& u : ext.i2c_encoders) push(u.id);
    if (s.tracks) {
        for (int i = 0; i < s.seq.project.track_count; ++i) {
            const int slot = s.seq.project.order[i];
            for (const auto& r : s.tracks->parts[slot].cc_routes)
                if (r.source_kind == CcRouteSource::I2cEncoder) push(r.source.data());
        }
        for (const auto& r : s.tracks->i2c_midi_routes) push(r.unit.data());
        for (const auto& p : s.tracks->i2c_unit_prefs) push(p.unit.data());
    }
    if (units.size() == 1) push("dir@41");
    return units;
}

int count_i2c_dial_routes(const PolyphonicSession& s, const char* unit, int dial,
                          bool* has_internal_out = nullptr, bool* has_midi_out = nullptr) {
    if (has_internal_out) *has_internal_out = false;
    if (has_midi_out) *has_midi_out = false;
    if (!s.tracks) return 0;
    int total = 0;
    const auto matches = [](const char* a, const char* b) {
        if (!a || !a[0] || !b || !b[0]) return true;
        return std::strcmp(a, b) == 0;
    };
    for (int i = 0; i < s.seq.project.track_count; ++i) {
        const int slot = s.seq.project.order[i];
        for (const auto& r : s.tracks->parts[slot].cc_routes)
            if (r.source_kind == CcRouteSource::I2cEncoder && r.cc == dial && matches(r.source.data(), unit)) {
                ++total;
                if (has_internal_out) *has_internal_out = true;
            }
    }
    for (const auto& r : s.tracks->i2c_midi_routes)
        if (r.dial == dial && matches(r.unit.data(), unit)) {
            ++total;
            if (has_midi_out) *has_midi_out = true;
        }
    return total;
}

LearnList collect_learn_entries(const PolyphonicSession& s, int channel_filter) {
    LearnList result;
    if (!s.tracks) return result;
    const auto& settings = s.seq.project;
    for (int pos = 0; pos < settings.track_count; ++pos) {
        const int slot = settings.order[pos];
        result.total_all += int(s.tracks->parts[slot].cc_routes.count);
    }
    result.total_all += int(s.tracks->i2c_midi_routes.count);

    for (int pos = 0; pos < settings.track_count; ++pos) {
        const int slot = settings.order[pos];
        const auto& track = settings.tracks[slot];
        for (const auto& route : s.tracks->parts[slot].cc_routes) {
            const bool is_i2c = route.source_kind == CcRouteSource::I2cEncoder;
            const int eff = is_i2c ? 0 : s.route_channel(slot, route);
            if (channel_filter >= 1 && channel_filter <= 16 && (is_i2c || eff != channel_filter)) continue;
            if (channel_filter == 17 && !is_i2c) continue;
            if (channel_filter == 18) continue;
            LearnEntry entry;
            entry.slot = slot;
            entry.track_num = pos + 1;
            entry.track_id = track.id;
            entry.address = route.address;
            entry.channel = eff;
            entry.cc = route.cc;
            entry.is_i2c = is_i2c;
            if (is_i2c) {
                entry.i2c_unit = route.source.data();
                entry.i2c_dial = route.cc;
                entry.shared = std::max(1, count_i2c_dial_routes(s, route.source.data(), route.cc,
                                                                 &entry.has_internal, &entry.has_midi_out));
            } else {
                entry.shared = 1 + s.route_collision_count(slot, route.address, route.cc, route.channel, route.source.data());
            }
            entry.explicit_channel = !is_i2c && route.channel != 0;
            entry.global_macro = route.scope == CcRouteScope::Global;
            entry.learning = s.learning_address(slot, route.address);
            entry.depth = route.depth;
            entry.offset = route.offset;
            entry.source = route.source.data();
            entry.scope_badge = entry.global_macro ? "GLB" : "TRK";
            entry.ch_text = is_i2c
                ? i2c_unit_short_label(entry.source)
                : ((eff < 10 ? "0" : "") + std::to_string(eff) + (entry.explicit_channel ? "" : "t"));
            entry.ctl_text = entry.learning ? "LEARN"
                : ((is_i2c ? ("D" + std::to_string(route.cc + 1)) : ("CC" + std::to_string(route.cc))) +
                   (entry.shared > 1 ? "*" : ""));
            const int index = s.control_index(slot, route.address);
            const std::string tprefix = std::string(entry.track_num < 10 ? "T0" : "T") + std::to_string(entry.track_num) + " ";
            entry.target = tprefix + (index >= 0 ? s.control_name(slot, index) : ("#" + std::to_string(route.address)));
            result.entries.push_back(std::move(entry));
        }
    }
    if (channel_filter == 0 || channel_filter == 17 || channel_filter == 18) {
        for (const auto& route : s.tracks->i2c_midi_routes) {
            LearnEntry entry;
            entry.i2c_midi_id = route.id;
            entry.is_i2c = true;
            entry.is_midi_out = true;
            entry.i2c_unit = route.unit.data();
            entry.i2c_dial = route.dial;
            entry.channel = route.channel;
            entry.cc = route.cc;
            entry.shared = std::max(1, count_i2c_dial_routes(s, route.unit.data(), route.dial,
                                                             &entry.has_internal, &entry.has_midi_out));
            entry.learning = s.learning_i2c_midi_route(route.id);
            entry.depth = route.depth;
            entry.offset = route.offset;
            entry.source = route.port.data();
            entry.scope_badge = "OUT";
            entry.ch_text = i2c_unit_short_label(route.unit.data());
            entry.ctl_text = entry.learning ? "LEARN"
                : ("D" + std::to_string(route.dial + 1) + (entry.shared > 1 ? "*" : ""));
            entry.target = "CH" + std::string(route.channel < 10 ? "0" : "") + std::to_string(route.channel) +
                " CC" + std::to_string(route.cc);
            result.entries.push_back(std::move(entry));
        }
    }
    std::sort(result.entries.begin(), result.entries.end(), [](const LearnEntry& a, const LearnEntry& b) {
        const int ga = a.is_midi_out ? 2 : a.is_i2c ? 1 : 0;
        const int gb = b.is_midi_out ? 2 : b.is_i2c ? 1 : 0;
        if (ga != gb) return ga < gb;
        if (a.is_midi_out) {
            if (a.ch_text != b.ch_text) return a.ch_text < b.ch_text;
            if (a.ctl_text != b.ctl_text) return a.ctl_text < b.ctl_text;
            return a.i2c_midi_id < b.i2c_midi_id;
        }
        if (a.is_i2c) {
            if (a.source != b.source) return a.source < b.source;
            if (a.cc != b.cc) return a.cc < b.cc;
            if (a.track_num != b.track_num) return a.track_num < b.track_num;
            return a.address < b.address;
        }
        if (a.channel != b.channel) return a.channel < b.channel;
        if (a.cc != b.cc) return a.cc < b.cc;
        if (a.source != b.source) return a.source < b.source;
        if (a.track_num != b.track_num) return a.track_num < b.track_num;
        return a.address < b.address;
    });
    return result;
}

int resolve_learn_row(const std::vector<LearnEntry>& entries, TrackId focus_track, int focus_address,
                      uint32_t focus_i2c_midi_id, int fallback_row) {
    if (entries.empty()) return 0;
    if (focus_i2c_midi_id != 0) {
        for (int i = 0; i < int(entries.size()); ++i)
            if (entries[i].is_midi_out && entries[i].i2c_midi_id == focus_i2c_midi_id) return i;
    }
    if (focus_track && focus_address >= 0) {
        for (int i = 0; i < int(entries.size()); ++i)
            if (!entries[i].is_midi_out && entries[i].track_id == focus_track && int(entries[i].address) == focus_address)
                return i;
    }
    return std::clamp(fallback_row, 0, int(entries.size()) - 1);
}

int step_allowed_cc(int cc, int delta, bool allow_64 = false) {
    if (!delta) return cc;
    const int dir = delta > 0 ? 1 : -1;
    int next = std::clamp(cc + delta, 0, 119);
    if (!allow_64 && next == 64) next += dir;
    return std::clamp(next, 0, 119);
}

uint8_t next_unit_step(uint8_t cur, int dir) {
    constexpr uint8_t steps[3] = {1, 2, 4};
    int idx = cur == 1 ? 0 : cur == 4 ? 2 : 1;
    idx = wrap(idx + dir, 3);
    return steps[idx];
}

struct I2cDeviceEntry {
    std::string id;
    std::string port;
    std::string kind;
    std::string status;
    std::string detail;
    bool connected = false;
    bool is_encoder = true;
    uint8_t step = 2;
};

std::vector<I2cDeviceEntry> collect_i2c_devices(const PolyphonicSession& s, const platform::ExternalStatus& ext) {
    std::vector<I2cDeviceEntry> rows;
    std::vector<std::string> seen;
    const auto route_count_for = [&](const std::string& id) {
        int n = 0;
        if (s.tracks) {
            for (int i = 0; i < s.seq.project.track_count; ++i) {
                const int slot = s.seq.project.order[i];
                for (const auto& r : s.tracks->parts[slot].cc_routes)
                    if (r.source_kind == CcRouteSource::I2cEncoder && std::string(r.source.data()) == id) ++n;
            }
            for (const auto& r : s.tracks->i2c_midi_routes)
                if (std::string(r.unit.data()) == id) ++n;
        }
        return n;
    };
    for (const auto& u : ext.i2c_encoders) {
        seen.push_back(u.id);
        const uint8_t step = s.i2c_unit_step(u.id.c_str());
        const int maps = route_count_for(u.id);
        std::string detail = "x" + std::to_string(step) + " " + std::to_string(maps) + "m";
        if (u.last_dial >= 0) {
            detail += " D" + std::to_string(u.last_dial + 1) + ":" + std::to_string(u.last_value);
            if (u.last_fine) detail += "F";
        }
        rows.push_back({u.id, u.label, "8ENC", "LINK", detail, true, true, step});
    }
    for (const auto& kb : ext.i2c_cardkbs) {
        seen.push_back(kb.id);
        std::string detail = "0x5F";
        if (kb.last_key >= 32 && kb.last_key <= 126)
            detail += std::string(" '") + char(kb.last_key) + "'";
        else if (kb.last_key != 0) {
            char hex[12]{};
            std::snprintf(hex, sizeof(hex), " 0x%02X", kb.last_key);
            detail += hex;
        }
        rows.push_back({kb.id, kb.label, "CKB", "LINK", detail, true, false, 1});
    }
    // Include any project-referenced 8ENC units currently unplugged so bindings stay visible.
    if (s.tracks) {
        const auto add_missing = [&](const std::string& id) {
            if (id.empty() || std::find(seen.begin(), seen.end(), id) != seen.end()) return;
            seen.push_back(id);
            const uint8_t step = s.i2c_unit_step(id.c_str());
            const int maps = route_count_for(id);
            rows.push_back({id, i2c_unit_short_label(id), "8ENC", "MISS",
                            "x" + std::to_string(step) + " " + std::to_string(maps) + "m", false, true, step});
        };
        for (int i = 0; i < s.seq.project.track_count; ++i) {
            const int slot = s.seq.project.order[i];
            for (const auto& r : s.tracks->parts[slot].cc_routes)
                if (r.source_kind == CcRouteSource::I2cEncoder) add_missing(r.source.data());
        }
        for (const auto& r : s.tracks->i2c_midi_routes) add_missing(r.unit.data());
        for (const auto& p : s.tracks->i2c_unit_prefs) add_missing(p.unit.data());
    }
    return rows;
}
}

void TrackViewModel::open_learn_manager(int initial_filter) {
    learn_manager_.channel_filter = std::clamp(initial_filter, 0, 18);
    learn_manager_.row = 0;
    learn_manager_.edit_field = 0;
    learn_manager_.filter_focus = false;
    learn_manager_.focus_track = 0;
    learn_manager_.focus_address = -1;
    learn_manager_.focus_i2c_midi_id = 0;
    learn_manager_.notice.clear();
    led_picker_.visible = false;
    source_picker_.visible = false;
    browser_ = Browser::LearnManager;
}

bool TrackViewModel::learn_manager_input(app::InputCommand command) {
    if (browser_ != Browser::LearnManager || confirming() || naming() || help_.visible) return false;
    const auto action = command.action;
    const int key = command.value;
    if (action == InputAction::Reset || action == InputAction::Panic ||
        action == InputAction::QuitRequested || action == InputAction::System ||
        action == InputAction::Screen) {
        if (led_picker_.visible) {
            led_picker_.visible = false;
            app_.with_polyphonic([](auto& s) { s.clear_i2c_led_preview(); });
        }
        source_picker_.visible = false;
        browser_ = Browser::None;
        learn_manager_.notice.clear();
        return false;
    }
    if (action == InputAction::Project && key == 's') return false;
    if (action == InputAction::NoteUp ||
        ((action == InputAction::TrackMute || action == InputAction::PadMute) &&
         (command.mute_phase == app::MutePhase::Finish || command.mute_phase == app::MutePhase::Restore)))
        return false;

    auto& lm = learn_manager_;
    if (led_picker_.visible) {
        auto& lp = led_picker_;
        const auto current_packed = [&]() -> uint32_t {
            return lp.is_auto ? kI2cLedAuto : pack_i2c_led_rgb(lp.r, lp.g, lp.b);
        };
        const auto sync_preview = [&] {
            const uint32_t packed = current_packed();
            app_.with_polyphonic([&](auto& s) { s.set_i2c_led_preview(lp.unit.c_str(), lp.dial, packed); });
        };
        const auto apply_preset = [&](int idx) {
            lp.preset_index = std::clamp(idx, 0, int(kI2cLedPresets.size()) - 1);
            const uint32_t c = kI2cLedPresets[lp.preset_index].color;
            lp.is_auto = (c == kI2cLedAuto);
            const uint32_t disp = lp.is_auto ? lp.auto_rgb : c;
            lp.r = i2c_led_r(disp);
            lp.g = i2c_led_g(disp);
            lp.b = i2c_led_b(disp);
            sync_preview();
        };
        const auto adjust_rgb = [&](int delta) {
            uint8_t* ch = lp.rgb_channel == 0 ? &lp.r : lp.rgb_channel == 1 ? &lp.g : &lp.b;
            *ch = uint8_t(std::clamp(int(*ch) + delta, 0, 255));
            lp.is_auto = false;
            const int match = find_i2c_led_preset(pack_i2c_led_rgb(lp.r, lp.g, lp.b));
            if (match >= 0) lp.preset_index = match;
            sync_preview();
        };
        const auto close_cancel = [&] {
            lp.visible = false;
            app_.with_polyphonic([](auto& s) { s.clear_i2c_led_preview(); });
            lm.notice = "Color cancelled";
        };
        const auto close_apply = [&] {
            const uint32_t chosen = current_packed();
            lp.visible = false;
            app_.with_polyphonic([&](auto& s) {
                s.clear_i2c_led_preview();
                const auto rev = s.seq.revision;
                if (s.set_i2c_dial_color(lp.unit.c_str(), lp.dial, chosen) && s.seq.revision != rev)
                    s.history.describe_routing("Set 8ENC LED color");
            });
            lm.notice = "LED D" + std::to_string(lp.dial + 1) + ": " + format_i2c_led_name(chosen);
            status_ = lm.notice;
        };

        if (action == InputAction::Unwind) { close_cancel(); return true; }
        if (action == InputAction::Pane) { lp.rgb_pane = !lp.rgb_pane; return true; }
        if (action == InputAction::Softkey) {
            if (key == 4) apply_preset(0);
            else if (key == 5) lp.rgb_pane = !lp.rgb_pane;
            else if (key == 7) close_cancel();
            else if (key == 8) close_apply();
            return true;
        }
        if (action == InputAction::PageStep) {
            if (!lp.rgb_pane) {
                apply_preset(command.page_target(lp.preset_index, int(kI2cLedPresets.size()) - 1,
                                                 LedColorPickerView::kVisiblePresets));
            } else {
                lp.rgb_channel = command.page_target(lp.rgb_channel, 2, 3);
            }
            return true;
        }
        if (action == InputAction::Steer) {
            if (key == '\n') { close_apply(); return true; }
            if (!lp.rgb_pane) {
                if (key == 'f') apply_preset(lp.preset_index - 1);
                else if (key == 'x') apply_preset(lp.preset_index + 1);
                else if (key == 'c') lp.rgb_pane = true;
            } else {
                if (key == 'f') lp.rgb_channel = std::max(0, lp.rgb_channel - 1);
                else if (key == 'x') lp.rgb_channel = std::min(2, lp.rgb_channel + 1);
                else if (key == 'z') adjust_rgb(-8);
                else if (key == 'c') adjust_rgb(8);
            }
            return true;
        }
        if (action == InputAction::Property) {
            if (!lp.rgb_pane) {
                const int dir = (key == 'm' || key == 'k') ? 1 : -1;
                apply_preset(wrap(lp.preset_index + dir, int(kI2cLedPresets.size())));
            } else {
                const int delta = key == 'k' ? 16 : key == 'n' ? -16 : key == 'm' ? 1 : -1;
                adjust_rgb(delta);
            }
            return true;
        }
        return true;
    }
    if (source_picker_.visible) {
        auto& sp = source_picker_;
        const auto cur_items = [&]() -> const std::vector<SourcePickerState::Item>& {
            static const std::vector<SourcePickerState::Item> empty;
            if (sp.categories.empty()) return empty;
            sp.category = std::clamp(sp.category, 0, int(sp.categories.size()) - 1);
            return sp.categories[sp.category].items;
        };
        const auto select_cat = [&](int next) {
            if (sp.categories.empty()) return;
            const int prev = sp.category;
            sp.category = std::clamp(next, 0, int(sp.categories.size()) - 1);
            if (sp.category != prev) sp.item = 0;
        };
        const auto select_item = [&](int next) {
            const auto& items = cur_items();
            if (items.empty()) { sp.item = 0; return; }
            sp.item = std::clamp(next, 0, int(items.size()) - 1);
        };
        const auto apply_choice = [&] {
            const auto& items = cur_items();
            if (items.empty()) { sp.visible = false; return; }
            const auto chosen = items[std::clamp(sp.item, 0, int(items.size()) - 1)];
            sp.visible = false;
            if (sp.mode == SourcePickerState::Mode::RouteSource) {
                sp.has_last_route = true;
                sp.last_route_kind = chosen.kind;
                sp.last_route_id = chosen.id;
                app_.with_polyphonic([&](auto& s) {
                    if (!s.tracks) return;
                    const auto* route = s.tracks->parts[sp.slot].cc_routes.find(sp.address);
                    if (!route) return;
                    const int next_cc = chosen.kind == CcRouteSource::I2cEncoder
                        ? (route->source_kind == CcRouteSource::I2cEncoder ? int(route->cc) : 0)
                        : (route->source_kind == CcRouteSource::MidiCc ? int(route->cc) : 74);
                    const int next_ch = chosen.kind == CcRouteSource::I2cEncoder ? 0 : int(route->channel);
                    const auto rev = s.seq.revision;
                    if (s.reassign_route_address(sp.slot, sp.address, next_cc, next_ch, false,
                                                 chosen.id.c_str(), route->scope, chosen.kind)) {
                        if (s.seq.revision != rev) s.history.describe_routing("Change route source");
                        lm.notice = "Source: " + chosen.label;
                    } else if (s.reassign_route_address(sp.slot, sp.address, next_cc, next_ch, false,
                                                        chosen.id.c_str(), CcRouteScope::Global, chosen.kind)) {
                        if (s.seq.revision != rev) s.history.describe_routing("Change route source");
                        lm.notice = "Source: " + chosen.label + " (GLB)";
                    } else {
                        lm.notice = s.parameter_status();
                    }
                    status_ = lm.notice;
                });
            } else if (sp.mode == SourcePickerState::Mode::MidiOutDest) {
                sp.has_last_out_port = true;
                sp.last_out_port = chosen.id;
                app_.with_polyphonic([&](auto& s) {
                    if (!s.tracks) return;
                    const auto* r = s.tracks->i2c_midi_routes.find(sp.i2c_midi_id);
                    if (!r) return;
                    const auto rev = s.seq.revision;
                    if (s.set_i2c_midi_route_target(r->id, chosen.id.c_str(), r->channel, r->cc) && s.seq.revision != rev)
                        s.history.describe_routing("Edit MIDI out port");
                    lm.notice = "DST: " + chosen.label;
                    status_ = lm.notice;
                });
            } else if (sp.mode == SourcePickerState::Mode::I2cOutUnit) {
                sp.has_last_out_unit = true;
                sp.last_out_unit = chosen.id;
                app_.with_polyphonic([&](auto& s) {
                    if (!s.tracks) return;
                    const auto* r = s.tracks->i2c_midi_routes.find(sp.i2c_midi_id);
                    if (!r) return;
                    const auto rev = s.seq.revision;
                    if (s.set_i2c_midi_route_source(r->id, chosen.id.c_str(), r->dial) && s.seq.revision != rev)
                        s.history.describe_routing("Edit MIDI out unit");
                    lm.notice = "8ENC: " + chosen.label;
                    status_ = lm.notice;
                });
            }
        };

        if (action == InputAction::Unwind) { sp.visible = false; lm.notice = "Source unchanged"; return true; }
        if (action == InputAction::Pane) {
            if (sp.categories.size() > 1) sp.right_focus = !sp.right_focus;
            return true;
        }
        if (action == InputAction::Softkey) {
            if (key == 5 && sp.categories.size() > 1) sp.right_focus = !sp.right_focus;
            else if (key == 7) { sp.visible = false; lm.notice = "Source unchanged"; }
            else if (key == 8) apply_choice();
            return true;
        }
        if (action == InputAction::PageStep) {
            if (!sp.right_focus)
                select_cat(command.page_target(sp.category, int(sp.categories.size()) - 1, SourcePickerView::kVisibleCategories));
            else
                select_item(command.page_target(sp.item, int(cur_items().size()) - 1, SourcePickerView::kVisibleItems));
            return true;
        }
        if (action == InputAction::Steer) {
            if (key == '\n') { apply_choice(); return true; }
            if (key == 'z') { if (sp.categories.size() > 1) sp.right_focus = false; return true; }
            if (key == 'c') { sp.right_focus = true; return true; }
            if (key == 'f' || key == 'x') {
                const int delta = key == 'f' ? -1 : 1;
                if (!sp.right_focus) select_cat(sp.category + delta);
                else select_item(sp.item + delta);
            }
            return true;
        }
        if (action == InputAction::Property) {
            const int delta = (key == 'm' || key == 'k') ? 1 : -1;
            if (!sp.right_focus) select_cat(sp.category + delta);
            else select_item(sp.item + delta);
            return true;
        }
        return true;
    }
    if (action == InputAction::Unwind) {
        bool cancelled_learn = false;
        app_.with_polyphonic([&](auto& s) {
            if (!s.tracks) return;
            if (s.learning_i2c_midi_route_id()) {
                s.cancel_i2c_midi_learn();
                cancelled_learn = true;
                return;
            }
            for (int t = 0; t < LAB_TRACKS; ++t) {
                if (!s.seq.project.tracks[t].id) continue;
                for (const auto& route : s.tracks->parts[t].cc_routes) {
                    if (s.learning_address(t, route.address)) {
                        s.cancel_learn(t);
                        cancelled_learn = true;
                        break;
                    }
                }
            }
        });
        if (cancelled_learn) {
            lm.notice = "Learn cancelled";
            return true;
        }
        browser_ = Browser::None;
        lm.notice.clear();
        return true;
    }
    if (action == InputAction::Pane) {
        lm.filter_focus = !lm.filter_focus;
        lm.notice.clear();
        return true;
    }
    if (action == InputAction::Softkey) {
        if (key == 4) {
            lm.channel_filter = (lm.channel_filter + 1) % 19;
            lm.focus_track = 0;
            lm.focus_address = -1;
            lm.focus_i2c_midi_id = 0;
            lm.row = 0;
            lm.notice.clear();
            return true;
        }
    }

    if (lm.filter_focus && action == InputAction::Steer && key == '\n') {
        const bool next = !app_.external_settings().midi_learn_all_channels;
        std::string err;
        const bool saved = app_.apply_learn_all_channels(next, true, err);
        if (setup_draft_loaded_) setup_draft_.midi_learn_all_channels = next;
        lm.notice = next ? (saved ? "Learn: All channels (saved)" : "Learn: All channels")
                         : (saved ? "Learn: Track channel (saved)" : "Learn: Track channel");
        status_ = lm.notice;
        return true;
    }

    bool open_replace_dialog = false;
    bool replace_cross_track = false;
    TrackId replace_track = 0;
    int replace_address = -1, replace_cc = 0, replace_channel = 0, replace_eff_ch = 1, replace_others = 0;
    CcRouteSource replace_kind = CcRouteSource::MidiCc;
    std::string replace_source, replace_target;

    const auto ext_status = app_.external_status();
    const auto& ext_settings = app_.external_settings();

    app_.with_polyphonic([&](auto& s) {
        if (!s.tracks) return;
        const auto list = collect_learn_entries(s, lm.channel_filter);
        const auto& entries = list.entries;
        const int idx = resolve_learn_row(entries, lm.focus_track, lm.focus_address, lm.focus_i2c_midi_id, lm.row);
        if (!entries.empty()) {
            lm.row = idx;
            lm.focus_track = entries[idx].track_id;
            lm.focus_address = entries[idx].is_midi_out ? -1 : int(entries[idx].address);
            lm.focus_i2c_midi_id = entries[idx].i2c_midi_id;
        } else {
            lm.row = 0;
            lm.focus_track = 0;
            lm.focus_address = -1;
            lm.focus_i2c_midi_id = 0;
        }

        const auto select_row = [&](int next) {
            if (entries.empty()) return;
            lm.row = std::clamp(next, 0, int(entries.size()) - 1);
            lm.focus_track = entries[lm.row].track_id;
            lm.focus_address = entries[lm.row].is_midi_out ? -1 : int(entries[lm.row].address);
            lm.focus_i2c_midi_id = entries[lm.row].i2c_midi_id;
        };

        const auto do_delete = [&] {
            if (entries.empty()) { lm.notice = "No mapping selected"; return; }
            const auto& e = entries[lm.row];
            bool ok = false;
            if (e.is_midi_out) {
                ok = s.remove_i2c_midi_route(e.i2c_midi_id);
                if (ok) {
                    s.history.describe_routing("Remove 8ENC MIDI out");
                    lm.notice = "MIDI OUT route removed (Ctrl+Z undo)";
                }
            } else {
                ok = s.clear_cc_address(e.slot, e.address);
                if (ok) {
                    s.history.describe_routing(e.is_i2c ? "Unassign 8ENC dial" : "Unassign MIDI CC");
                    lm.notice = e.is_i2c ? "8ENC route removed (Ctrl+Z undo)" : "CC route removed (Ctrl+Z undo)";
                }
            }
            if (ok) {
                status_ = lm.notice;
                if (lm.row + 1 < int(entries.size())) select_row(lm.row + 1);
                else if (lm.row > 0) select_row(lm.row - 1);
                else {
                    lm.focus_track = 0;
                    lm.focus_address = -1;
                    lm.focus_i2c_midi_id = 0;
                }
            }
        };

        const auto do_learn = [&] {
            if (entries.empty()) { lm.notice = "No mapping selected"; return; }
            const auto& e = entries[lm.row];
            if (e.is_midi_out) s.learn_i2c_midi_route(e.i2c_midi_id);
            else s.learn_cc_address(e.slot, e.address, false);
            lm.notice = s.parameter_status();
            status_ = lm.notice;
        };

        const auto do_add_out = [&] {
            std::string unit = s.last_i2c_unit();
            int dial = s.last_i2c_dial() >= 0 ? s.last_i2c_dial() : 0;
            if (unit.empty() && !ext_status.i2c_encoders.empty()) unit = ext_status.i2c_encoders.front().id;
            const uint32_t id = s.add_i2c_midi_route(unit.c_str(), dial, "", 1, 74);
            if (!id) {
                lm.notice = "MIDI OUT route list full";
                status_ = lm.notice;
                return;
            }
            s.history.describe_routing("Add 8ENC MIDI out");
            if (lm.channel_filter >= 1 && lm.channel_filter <= 16) lm.channel_filter = 18;
            lm.filter_focus = false;
            lm.focus_track = 0;
            lm.focus_address = -1;
            lm.focus_i2c_midi_id = id;
            lm.notice = "Added 8ENC -> MIDI OUT (5:LEARN dial)";
            status_ = lm.notice;
        };

        if (action == InputAction::Softkey) {
            if (key == 5) do_learn();
            else if (key == 6) do_delete();
            else if (key == 7) do_add_out();
            else if (key == 8) {
                const int field_count = (!entries.empty() && entries[lm.row].is_i2c) ? 7 : 6;
                lm.edit_field = (lm.edit_field + 1) % field_count;
                lm.notice.clear();
            }
            return;
        }

        if (action == InputAction::PageStep) {
            if (lm.filter_focus && !command.list_key()) {
                lm.channel_filter = wrap(lm.channel_filter + key, 19);
                lm.focus_track = 0;
                lm.focus_address = -1;
                lm.focus_i2c_midi_id = 0;
                lm.row = 0;
            } else {
                lm.filter_focus = false;
                select_row(command.page_target(lm.row, int(entries.size()) - 1, LearnManagerView::kVisibleRows));
            }
            lm.notice.clear();
            return;
        }

        if (action == InputAction::Steer) {
            if (lm.filter_focus) {
                if (key == 'z' || key == 'c') {
                    lm.channel_filter = wrap(lm.channel_filter + (key == 'c' ? 1 : -1), 19);
                    lm.focus_track = 0;
                    lm.focus_address = -1;
                    lm.focus_i2c_midi_id = 0;
                    lm.row = 0;
                    lm.notice.clear();
                } else if (key == 'x') {
                    lm.filter_focus = false;
                }
                return;
            }
            if (key == 'f') { select_row(lm.row - 1); lm.notice.clear(); return; }
            if (key == 'x') { select_row(lm.row + 1); lm.notice.clear(); return; }
            if (key == 'z' || key == 'c') {
                const bool has_led = !entries.empty() && entries[lm.row].is_i2c;
                if (has_led) {
                    constexpr int order[7] = {5, 3, 2, 4, 6, 0, 1};
                    int pos = 0;
                    for (int i = 0; i < 7; ++i) if (order[i] == lm.edit_field) pos = i;
                    pos = std::clamp(pos + (key == 'c' ? 1 : -1), 0, 6);
                    lm.edit_field = order[pos];
                } else {
                    constexpr int order[6] = {5, 3, 2, 4, 0, 1};
                    int pos = 0;
                    for (int i = 0; i < 6; ++i) if (order[i] == lm.edit_field) pos = i;
                    pos = std::clamp(pos + (key == 'c' ? 1 : -1), 0, 5);
                    lm.edit_field = order[pos];
                }
                lm.notice.clear();
                return;
            }
            if (key == '\b' || key == 127) { do_delete(); return; }
            if (key == '\n') {
                if (!entries.empty() && entries[lm.row].is_i2c && lm.edit_field == 6) {
                    const auto& e = entries[lm.row];
                    auto& lp = led_picker_;
                    lp.visible = true;
                    lp.rgb_pane = false;
                    lp.rgb_channel = 0;
                    lp.unit = e.i2c_unit;
                    lp.dial = e.i2c_dial;
                    const uint32_t auto_c = e.has_internal && e.has_midi_out ? pack_i2c_led_rgb(240, 160, 48)
                        : e.has_internal ? pack_i2c_led_rgb(72, 160, 255) : pack_i2c_led_rgb(176, 64, 255);
                    lp.auto_rgb = auto_c;
                    const uint32_t cur = s.i2c_dial_color(e.i2c_unit.c_str(), e.i2c_dial);
                    lp.is_auto = (cur == kI2cLedAuto);
                    const int match = find_i2c_led_preset(cur);
                    lp.preset_index = match >= 0 ? match : 0;
                    const uint32_t disp = lp.is_auto ? auto_c : cur;
                    lp.r = i2c_led_r(disp);
                    lp.g = i2c_led_g(disp);
                    lp.b = i2c_led_b(disp);
                    s.set_i2c_led_preview(lp.unit.c_str(), lp.dial, cur);
                    lm.notice.clear();
                    return;
                }
                if (!entries.empty() &&
                    ((!entries[lm.row].is_midi_out && (lm.edit_field == 3 || lm.edit_field == 4)) ||
                     (entries[lm.row].is_midi_out && (lm.edit_field == 4 || lm.edit_field == 5)))) {
                    const auto& e = entries[lm.row];
                    auto& sp = source_picker_;
                    sp.categories.clear();
                    sp.slot = e.slot;
                    sp.address = e.address;
                    sp.i2c_midi_id = e.i2c_midi_id;
                    sp.target_label = e.target;

                    const auto build_i2c_cat = [&] {
                        SourcePickerState::Category cat{"I2C", {}};
                        cat.items.push_back({CcRouteSource::I2cEncoder, "", "ANY 8ENC", "ALL", true});
                        std::vector<std::string> seen{""};
                        for (const auto& u : ext_status.i2c_encoders) {
                            seen.push_back(u.id);
                            const std::string topo = u.hub_channel >= 0
                                ? ("PaHUB Ch" + std::to_string(u.hub_channel) + " " + u.id)
                                : ("Direct " + u.id);
                            cat.items.push_back({CcRouteSource::I2cEncoder, u.id, topo, "LINK", true});
                        }
                        for (const auto& u : collect_i2c_unit_choices(s, ext_status)) {
                            if (std::find(seen.begin(), seen.end(), u) != seen.end()) continue;
                            seen.push_back(u);
                            cat.items.push_back({CcRouteSource::I2cEncoder, u, u, "MISS", false});
                        }
                        return cat;
                    };
                    const auto build_midi_cat = [&](const char* cat_name, const char* any_lbl, const std::string& saved_port, const std::string& cur_port) {
                        SourcePickerState::Category cat{cat_name, {}};
                        cat.items.push_back({CcRouteSource::MidiCc, "", any_lbl, "ALL", true});
                        std::vector<std::string> seen{""};
                        const auto push_port = [&](const std::string& p, const char* st, bool conn) {
                            if (p.empty() || p.size() >= LAB_MIDI_PORT || !lab_port_valid(p.c_str()) ||
                                std::find(seen.begin(), seen.end(), p) != seen.end()) return;
                            seen.push_back(p);
                            cat.items.push_back({CcRouteSource::MidiCc, p, p, st, conn});
                        };
                        for (const auto& p : ext_status.midi_ports) push_port(p, "LINK", true);
                        push_port(ext_status.input_name, "LINK", true);
                        push_port(saved_port, "SAVED", false);
                        push_port(cur_port, "MISS", false);
                        return cat;
                    };

                    CcRouteSource want_kind = e.is_i2c ? CcRouteSource::I2cEncoder : CcRouteSource::MidiCc;
                    std::string want_id = e.is_midi_out ? (lm.edit_field == 4 ? e.source : e.i2c_unit) : e.source;

                    if (!e.is_midi_out) {
                        sp.mode = SourcePickerState::Mode::RouteSource;
                        sp.categories.push_back(build_i2c_cat());
                        sp.categories.push_back(build_midi_cat("MIDI IN", "ANY MIDI port", ext_settings.source, e.is_i2c ? "" : e.source));
                        SourcePickerState::Category any_cat{"ANY", {}};
                        any_cat.items.push_back({CcRouteSource::I2cEncoder, "", "ANY 8ENC (I2C)", "ALL", true});
                        any_cat.items.push_back({CcRouteSource::MidiCc, "", "ANY MIDI port", "ALL", true});
                        sp.categories.push_back(std::move(any_cat));
                        if (sp.has_last_route) { want_kind = sp.last_route_kind; want_id = sp.last_route_id; }
                    } else if (lm.edit_field == 4) {
                        sp.mode = SourcePickerState::Mode::MidiOutDest;
                        sp.categories.push_back(build_midi_cat("MIDI OUT", "Default MIDI OUT", ext_settings.destination, e.source));
                        want_kind = CcRouteSource::MidiCc;
                        if (sp.has_last_out_port) want_id = sp.last_out_port;
                    } else {
                        sp.mode = SourcePickerState::Mode::I2cOutUnit;
                        sp.categories.push_back(build_i2c_cat());
                        want_kind = CcRouteSource::I2cEncoder;
                        if (sp.has_last_out_unit) want_id = sp.last_out_unit;
                    }

                    sp.category = 0;
                    sp.item = 0;
                    bool found = false;
                    for (int ci = 0; ci < int(sp.categories.size()) && !found; ++ci) {
                        for (int ii = 0; ii < int(sp.categories[ci].items.size()); ++ii) {
                            const auto& it = sp.categories[ci].items[ii];
                            if (it.kind == want_kind && it.id == want_id) {
                                sp.category = ci;
                                sp.item = ii;
                                found = true;
                                break;
                            }
                        }
                    }
                    sp.right_focus = true;
                    sp.visible = true;
                    lm.notice.clear();
                    return;
                }
                if (!entries.empty() && !entries[lm.row].is_midi_out && lm.edit_field == 2 && entries[lm.row].shared > 1) {
                    const auto& e = entries[lm.row];
                    const auto* route = s.tracks->parts[e.slot].cc_routes.find(e.address);
                    if (route) {
                        bool cross = false;
                        const int others = s.route_collision_count(e.slot, e.address, route->cc, route->channel,
                                                                   route->source.data(), &cross, route->source_kind);
                        if (others > 0) {
                            open_replace_dialog = true;
                            replace_cross_track = cross;
                            replace_track = e.track_id;
                            replace_address = e.address;
                            replace_cc = route->cc;
                            replace_channel = route->channel;
                            replace_kind = route->source_kind;
                            replace_source = route->source.data();
                            replace_eff_ch = e.channel;
                            replace_others = others;
                            replace_target = (route->source_kind == CcRouteSource::I2cEncoder
                                ? ("8ENC " + e.ch_text + " D" + std::to_string(route->cc + 1))
                                : ("CH" + std::to_string(e.channel) + " CC" + std::to_string(e.cc))) +
                                " -> " + e.target;
                            return;
                        }
                    }
                }
                do_learn();
                return;
            }
            return;
        }

        if (action == InputAction::Property) {
            const int dir = (key == 'm' || key == 'k') ? 1 : -1;
            if (lm.filter_focus) {
                lm.channel_filter = wrap(lm.channel_filter + dir, 19);
                lm.focus_track = 0;
                lm.focus_address = -1;
                lm.focus_i2c_midi_id = 0;
                lm.row = 0;
                lm.notice.clear();
                return;
            }
            if (entries.empty()) return;
            const auto& e = entries[lm.row];
            if (lm.edit_field == 6 && e.is_i2c && e.i2c_dial >= 0) {
                const uint32_t cur = s.i2c_dial_color(e.i2c_unit.c_str(), e.i2c_dial);
                int idx = find_i2c_led_preset(cur);
                idx = idx < 0 ? (dir > 0 ? 1 : int(kI2cLedPresets.size()) - 1)
                              : wrap(idx + dir, int(kI2cLedPresets.size()));
                const uint32_t next_c = kI2cLedPresets[idx].color;
                const auto rev = s.seq.revision;
                if (s.set_i2c_dial_color(e.i2c_unit.c_str(), e.i2c_dial, next_c) && s.seq.revision != rev) {
                    s.history.describe_routing("Set 8ENC LED color", "i2c-led/" + e.i2c_unit + "/" + std::to_string(e.i2c_dial));
                    lm.notice = "LED D" + std::to_string(e.i2c_dial + 1) + ": " + kI2cLedPresets[idx].name + " (OK=RGB)";
                    status_ = lm.notice;
                }
                return;
            }
            if (e.is_midi_out) {
                const auto* r = s.tracks->i2c_midi_routes.find(e.i2c_midi_id);
                if (!r) return;
                if (lm.edit_field == 0 || lm.edit_field == 1) {
                    const float delta = key == 'k' ? 0.10f : key == 'n' ? -0.10f : key == 'm' ? 0.01f : -0.01f;
                    const float next_d = lm.edit_field == 0 ? r->depth + delta : r->depth;
                    const float next_o = lm.edit_field == 1 ? r->offset + delta : r->offset;
                    const auto rev = s.seq.revision;
                    if (s.set_i2c_midi_route_shape(r->id, next_d, next_o) && s.seq.revision != rev) {
                        s.history.describe_routing(lm.edit_field == 0 ? "Edit MIDI out depth" : "Edit MIDI out offset",
                            "i2c-out-shape/" + std::to_string(r->id) + "/" + std::to_string(lm.edit_field));
                        lm.notice.clear();
                    }
                } else if (lm.edit_field == 2) {
                    const int step = key == 'k' ? 10 : key == 'n' ? -10 : key == 'm' ? 1 : -1;
                    const int next_cc = step_allowed_cc(r->cc, step, true);
                    const auto rev = s.seq.revision;
                    if (s.set_i2c_midi_route_target(r->id, r->port.data(), r->channel, next_cc) && s.seq.revision != rev) {
                        s.history.describe_routing("Edit MIDI out CC", "i2c-out-cc/" + std::to_string(r->id));
                        lm.notice = "OUT CC" + std::to_string(next_cc);
                    }
                } else if (lm.edit_field == 3) {
                    const int next_ch = wrap(int(r->channel) - 1 + dir, 16) + 1;
                    const auto rev = s.seq.revision;
                    if (s.set_i2c_midi_route_target(r->id, r->port.data(), next_ch, r->cc) && s.seq.revision != rev) {
                        s.history.describe_routing("Edit MIDI out channel", "i2c-out-ch/" + std::to_string(r->id));
                        lm.notice = "OUT CH" + std::to_string(next_ch);
                    }
                } else if (lm.edit_field == 4) {
                    std::vector<std::string> ports{""};
                    const auto push = [&](const std::string& p) {
                        if (!p.empty() && p.size() < LAB_MIDI_PORT && lab_port_valid(p.c_str()) &&
                            std::find(ports.begin(), ports.end(), p) == ports.end())
                            ports.push_back(p);
                    };
                    push(ext_settings.destination);
                    for (const auto& p : ext_status.midi_ports) push(p);
                    push(r->port.data());
                    const std::string cur(r->port.data());
                    const auto it = std::find(ports.begin(), ports.end(), cur);
                    const int cur_i = it == ports.end() ? 0 : int(it - ports.begin());
                    const std::string& next_p = ports[wrap(cur_i + dir, int(ports.size()))];
                    const auto rev = s.seq.revision;
                    if (s.set_i2c_midi_route_target(r->id, next_p.c_str(), r->channel, r->cc) && s.seq.revision != rev) {
                        s.history.describe_routing("Edit MIDI out port", "i2c-out-port/" + std::to_string(r->id));
                        lm.notice = next_p.empty() ? "DST: Default MIDI OUT" : ("DST: " + next_p);
                    }
                } else if (lm.edit_field == 5) {
                    const bool coarse = (key == 'k' || key == 'n');
                    if (coarse) {
                        const auto units = collect_i2c_unit_choices(s, ext_status);
                        const std::string cur(r->unit.data());
                        const auto it = std::find(units.begin(), units.end(), cur);
                        const int cur_i = it == units.end() ? 0 : int(it - units.begin());
                        const std::string& next_u = units[wrap(cur_i + dir, int(units.size()))];
                        const auto rev = s.seq.revision;
                        if (s.set_i2c_midi_route_source(r->id, next_u.c_str(), r->dial) && s.seq.revision != rev) {
                            s.history.describe_routing("Edit MIDI out unit", "i2c-out-unit/" + std::to_string(r->id));
                            lm.notice = "8ENC: " + i2c_unit_short_label(next_u);
                        }
                    } else {
                        const int next_d = wrap(int(r->dial) + dir, 8);
                        const auto rev = s.seq.revision;
                        if (s.set_i2c_midi_route_source(r->id, r->unit.data(), next_d) && s.seq.revision != rev) {
                            s.history.describe_routing("Edit MIDI out dial", "i2c-out-dial/" + std::to_string(r->id));
                            lm.notice = "Dial D" + std::to_string(next_d + 1);
                        }
                    }
                }
                status_ = lm.notice;
                return;
            }

            const auto* route = s.tracks->parts[e.slot].cc_routes.find(e.address);
            if (!route) return;
            if (lm.edit_field == 0 || lm.edit_field == 1) {
                const float delta = key == 'k' ? 0.10f : key == 'n' ? -0.10f : key == 'm' ? 0.01f : -0.01f;
                const float next_depth = lm.edit_field == 0 ? route->depth + delta : route->depth;
                const float next_offset = lm.edit_field == 1 ? route->offset + delta : route->offset;
                const auto rev = s.seq.revision;
                if (s.set_route_shape_address(e.slot, e.address, next_depth, next_offset) && s.seq.revision != rev) {
                    s.history.describe_routing(lm.edit_field == 0 ? "Edit route depth" : "Edit route offset",
                        "cc-shape/" + std::to_string(e.track_id) + "/" + std::to_string(e.address) +
                        "/" + std::to_string(lm.edit_field));
                    lm.notice.clear();
                }
            } else if (lm.edit_field == 2) {
                const int step = key == 'k' ? 10 : key == 'n' ? -10 : key == 'm' ? 1 : -1;
                const int next_cc = route->source_kind == CcRouteSource::I2cEncoder
                    ? wrap(int(route->cc) + dir, 8)
                    : step_allowed_cc(route->cc, step);
                if (next_cc != route->cc) {
                    const auto rev = s.seq.revision;
                    if (s.reassign_route_address(e.slot, e.address, next_cc, route->channel, false)) {
                        if (s.seq.revision != rev)
                            s.history.describe_routing(route->source_kind == CcRouteSource::I2cEncoder ? "Reassign 8ENC dial" : "Reassign MIDI CC",
                                "cc-num/" + std::to_string(e.track_id) + "/" + std::to_string(e.address));
                        const int others = s.route_collision_count(e.slot, e.address, next_cc, route->channel,
                                                                   route->source.data(), nullptr, route->source_kind);
                        const std::string tag = route->source_kind == CcRouteSource::I2cEncoder
                            ? ("D" + std::to_string(next_cc + 1)) : ("CC" + std::to_string(next_cc));
                        lm.notice = others > 0
                            ? tag + " shared (" + std::to_string(others + 1) + " dests) OK=dedup"
                            : tag + " assigned";
                    } else {
                        bool cross = false;
                        const int others = s.route_collision_count(e.slot, e.address, next_cc, route->channel,
                                                                   route->source.data(), &cross, route->source_kind);
                        if (others > 0 && cross) {
                            open_replace_dialog = true;
                            replace_cross_track = true;
                            replace_track = e.track_id;
                            replace_address = e.address;
                            replace_cc = next_cc;
                            replace_channel = route->channel;
                            replace_kind = route->source_kind;
                            replace_source = route->source.data();
                            replace_eff_ch = e.channel;
                            replace_others = others;
                            replace_target = (route->source_kind == CcRouteSource::I2cEncoder
                                ? ("8ENC " + e.ch_text + " D" + std::to_string(next_cc + 1))
                                : ("CH" + std::to_string(e.channel) + " CC" + std::to_string(next_cc))) +
                                " -> " + e.target;
                        } else {
                            lm.notice = s.parameter_status();
                        }
                    }
                    status_ = lm.notice;
                }
            } else if (lm.edit_field == 3) {
                if (route->source_kind == CcRouteSource::I2cEncoder) {
                    const auto units = collect_i2c_unit_choices(s, ext_status);
                    const std::string cur(route->source.data());
                    const auto it = std::find(units.begin(), units.end(), cur);
                    const int cur_i = it == units.end() ? 0 : int(it - units.begin());
                    const std::string& next_u = units[wrap(cur_i + dir, int(units.size()))];
                    const auto rev = s.seq.revision;
                    if (s.reassign_route_address(e.slot, e.address, route->cc, 0, false, next_u.c_str())) {
                        if (s.seq.revision != rev)
                            s.history.describe_routing("Change 8ENC unit", "cc-src/" + std::to_string(e.track_id) + "/" + std::to_string(e.address));
                        lm.notice = "8ENC: " + i2c_unit_short_label(next_u);
                    } else lm.notice = s.parameter_status();
                } else {
                    const int next_ch = wrap(int(route->channel) + dir, 17);
                    const auto rev = s.seq.revision;
                    if (s.reassign_route_address(e.slot, e.address, route->cc, next_ch, false)) {
                        if (s.seq.revision != rev)
                            s.history.describe_routing("Change CC channel",
                                "cc-ch/" + std::to_string(e.track_id) + "/" + std::to_string(e.address));
                        lm.notice = next_ch == 0 ? "Channel: Track receive" : ("Channel: CH" + std::to_string(next_ch));
                    } else lm.notice = s.parameter_status();
                }
                status_ = lm.notice;
            } else if (lm.edit_field == 4) {
                if (route->source_kind == CcRouteSource::I2cEncoder) {
                    const auto units = collect_i2c_unit_choices(s, ext_status);
                    const std::string cur(route->source.data());
                    const auto it = std::find(units.begin(), units.end(), cur);
                    const int cur_i = it == units.end() ? 0 : int(it - units.begin());
                    const std::string& next_u = units[wrap(cur_i + dir, int(units.size()))];
                    const auto rev = s.seq.revision;
                    if (s.reassign_route_address(e.slot, e.address, route->cc, 0, false, next_u.c_str())) {
                        if (s.seq.revision != rev)
                            s.history.describe_routing("Change 8ENC unit", "cc-src/" + std::to_string(e.track_id) + "/" + std::to_string(e.address));
                        lm.notice = next_u.empty() ? "8ENC: ANY unit" : ("8ENC: " + next_u);
                    } else lm.notice = s.parameter_status();
                } else {
                    std::vector<std::string> sources{""};
                    const auto push_unique = [&](const std::string& p) {
                        if (!p.empty() && p.size() < LAB_MIDI_PORT && lab_port_valid(p.c_str()) &&
                            std::find(sources.begin(), sources.end(), p) == sources.end())
                            sources.push_back(p);
                    };
                    push_unique(ext_status.input_name);
                    push_unique(ext_settings.source);
                    for (const auto& p : ext_status.midi_ports) push_unique(p);
                    push_unique(route->source.data());
                    const std::string cur(route->source.data());
                    const auto it = std::find(sources.begin(), sources.end(), cur);
                    const int cur_i = it == sources.end() ? 0 : int(it - sources.begin());
                    const std::string& next_src = sources[wrap(cur_i + dir, int(sources.size()))];
                    const auto rev = s.seq.revision;
                    if (s.reassign_route_address(e.slot, e.address, route->cc, route->channel, false, next_src.c_str())) {
                        if (s.seq.revision != rev)
                            s.history.describe_routing("Change CC input port",
                                "cc-src/" + std::to_string(e.track_id) + "/" + std::to_string(e.address));
                        lm.notice = next_src.empty() ? "Input: ANY MIDI port" : ("Input: " + next_src);
                    } else lm.notice = s.parameter_status();
                }
                status_ = lm.notice;
            } else if (lm.edit_field == 5) {
                const auto next_scope = route->scope == CcRouteScope::Track
                    ? CcRouteScope::Global : CcRouteScope::Track;
                const auto rev = s.seq.revision;
                if (s.set_route_scope_address(e.slot, e.address, next_scope)) {
                    if (s.seq.revision != rev)
                        s.history.describe_routing(next_scope == CcRouteScope::Global
                            ? "Set Global macro scope" : "Set Track macro scope");
                    lm.notice = next_scope == CcRouteScope::Global
                        ? "Macro: GLOBAL (multi-track)" : "Macro: TRACK (single-track)";
                } else {
                    lm.notice = s.parameter_status();
                }
                status_ = lm.notice;
            }
        }
    });

    if (open_replace_dialog) {
        ask(replace_kind == CcRouteSource::I2cEncoder ? "8ENC dial already assigned" : "CC already assigned",
            replace_target, "",
            [this, replace_track, replace_address, replace_cc, replace_channel, replace_source, replace_cross_track, replace_kind] {
                const bool replace = dialog_.field == 1;
                app_.with_polyphonic([&](auto& s) {
                    const int slot = lab_track_find(&s.seq.project, replace_track);
                    if (slot < 0 || !s.tracks) return;
                    const auto rev = s.seq.revision;
                    const CcRouteScope target_scope = replace ? CcRouteScope::Track
                        : replace_cross_track ? CcRouteScope::Global : CcRouteScope::Track;
                    if (s.reassign_route_address(slot, replace_address, replace_cc, replace_channel,
                                                 replace, replace_source.c_str(), target_scope, replace_kind)) {
                        if (s.seq.revision != rev)
                            s.history.describe_routing(replace ? "Replace route"
                                : replace_cross_track ? "Add Global route" : "Reassign route");
                        learn_manager_.notice = replace ? "Replaced other destinations"
                            : replace_cross_track ? "Added to Global macro" : "Kept all fan-out destinations";
                        status_ = learn_manager_.notice;
                    }
                });
            });
        dialog_.learn_conflict = true;
        dialog_.conflict_cross_track = replace_cross_track;
        dialog_.field = 0;
        dialog_.conflict_cc = replace_cc;
        dialog_.conflict_channel = replace_eff_ch;
        dialog_.conflict_others = replace_others;
    }
    return true;
}

void TrackViewModel::learn_manager_view(TrackView& v) const {
    const auto& lm = learn_manager_;
    auto& out = v.learn_manager;
    out.visible = true;
    out.channel_filter = lm.channel_filter;
    out.edit_field = lm.edit_field;
    out.filter_focus = lm.filter_focus;
    out.learn_all_channels = app_.external_settings().midi_learn_all_channels;
    out.notice = lm.notice;
    out.source_prefix = "SRC:";

    v.context = "MAP MANAGER";
    constexpr const char* field_names[] = {"DEPTH", "OFFS", "CTL", "CH/ID", "PORT", "SCP", "LED"};
    v.property = field_names[std::clamp(lm.edit_field, 0, 6)];

    app_.inspect_polyphonic([&](const auto& s) {
        if (!s.tracks) return;
        v.bpm = s.seq.project.bpm;
        v.playing = s.playing();
        v.dirty = s.history.dirty() || s.sample_pending();
        const int chosen = lab_track_find(&s.seq.project, selected_);
        const int slot = chosen < 0 ? s.seq.project.order[0] : chosen;
        const int pos = lab_track_position(&s.seq.project, slot) + 1;
        v.track_label = (pos < 10 ? "T-0" : "T-") + std::to_string(pos) + " " + s.seq.project.tracks[slot].name;

        const auto list = collect_learn_entries(s, lm.channel_filter);
        out.total_all = list.total_all;
        out.total_rows = int(list.entries.size());
        const int focus = resolve_learn_row(list.entries, lm.focus_track, lm.focus_address, lm.focus_i2c_midi_id, lm.row);
        out.focus = focus;
        const int vis = LearnManagerView::kVisibleRows;
        out.first = out.total_rows > vis
            ? std::clamp(focus - vis / 2, 0, std::max(0, out.total_rows - vis))
            : 0;
        out.row_count = std::min(vis, std::max(0, out.total_rows - out.first));
        v.page_back = lm.filter_focus || out.first > 0;
        v.page_forward = lm.filter_focus || out.first + out.row_count < out.total_rows;
        v.pager = out.total_rows > 0
            ? std::to_string(focus + 1) + "/" + std::to_string(out.total_rows)
            : "0/0";

        for (int i = 0; i < out.row_count; ++i) {
            const auto& e = list.entries[out.first + i];
            auto& row = out.rows[i];
            row.channel = e.channel;
            row.cc = e.cc;
            row.shared_count = e.shared;
            row.explicit_channel = e.explicit_channel;
            row.global_macro = e.global_macro;
            row.is_i2c = e.is_i2c;
            row.is_midi_out = e.is_midi_out;
            row.learning = e.learning;
            row.selected = (out.first + i == focus);
            row.scope_badge = e.scope_badge;
            row.ch_text = e.ch_text;
            row.ctl_text = e.ctl_text;
            row.source = e.source;
            row.target = e.target;
            row.depth = e.depth;
            row.offset = e.offset;
            row.depth_text = format_signed_2(e.depth);
            row.offset_text = format_signed_2(e.offset);
            if (e.is_i2c && e.i2c_dial >= 0) {
                const uint32_t eff = s.i2c_dial_effective_color(e.i2c_unit.c_str(), e.i2c_dial,
                                                                e.has_internal, e.has_midi_out);
                row.led_rgb = eff & 0xFFFFFFu;
            }
            if (row.selected) {
                out.selected_is_i2c = e.is_i2c;
                out.source_prefix = e.is_midi_out ? "DST:" : (e.is_i2c ? "I2C:" : "SRC:");
                out.selected_source = e.source.empty()
                    ? (e.is_midi_out ? "DEFAULT" : (e.is_i2c ? "ANY 8ENC" : "ANY"))
                    : e.source;
                if (e.is_i2c && e.i2c_dial >= 0) {
                    const uint32_t raw_c = s.i2c_dial_color(e.i2c_unit.c_str(), e.i2c_dial);
                    out.selected_led_rgb = row.led_rgb;
                    out.selected_led_name = format_i2c_led_name(raw_c);
                }
                out.formula = "clamp(" + row.offset_text + "+" + row.depth_text + "*x)";
                if (row.learning && out.notice.empty()) out.notice = s.parameter_status();
            }
        }
        if (led_picker_.visible) {
            auto& pv = out.led_picker;
            pv.visible = true;
            pv.rgb_pane = led_picker_.rgb_pane;
            pv.is_auto = led_picker_.is_auto;
            pv.preset_index = led_picker_.preset_index;
            pv.preset_first = std::clamp(led_picker_.preset_index - LedColorPickerView::kVisiblePresets / 2,
                                         0, std::max(0, int(kI2cLedPresets.size()) - LedColorPickerView::kVisiblePresets));
            pv.rgb_channel = led_picker_.rgb_channel;
            pv.r = led_picker_.r;
            pv.g = led_picker_.g;
            pv.b = led_picker_.b;
            pv.auto_rgb = led_picker_.auto_rgb & 0xFFFFFFu;
            pv.target_label = i2c_unit_short_label(led_picker_.unit) + " D" + std::to_string(led_picker_.dial + 1);
        }
        if (source_picker_.visible) {
            auto& sv = out.source_picker;
            const auto& sp = source_picker_;
            sv.visible = true;
            sv.right_focus = sp.right_focus;
            sv.title = sp.mode == SourcePickerState::Mode::MidiOutDest ? "SELECT MIDI OUT"
                : sp.mode == SourcePickerState::Mode::I2cOutUnit ? "SELECT 8ENC" : "SELECT SOURCE";
            sv.target_label = sp.target_label;
            sv.cat_total = int(sp.categories.size());
            const int cat_idx = std::clamp(sp.category, 0, std::max(0, sv.cat_total - 1));
            sv.cat_first = sv.cat_total > SourcePickerView::kVisibleCategories
                ? std::clamp(cat_idx - SourcePickerView::kVisibleCategories / 2, 0,
                             sv.cat_total - SourcePickerView::kVisibleCategories)
                : 0;
            sv.cat_count = std::min(SourcePickerView::kVisibleCategories, std::max(0, sv.cat_total - sv.cat_first));
            for (int i = 0; i < sv.cat_count; ++i) {
                const auto& c = sp.categories[sv.cat_first + i];
                sv.categories[i] = {c.name, int(c.items.size()), (sv.cat_first + i) == cat_idx};
            }
            if (sv.cat_total > 0) {
                const auto& items = sp.categories[cat_idx].items;
                sv.item_total = int(items.size());
                const int item_idx = std::clamp(sp.item, 0, std::max(0, sv.item_total - 1));
                sv.item_first = sv.item_total > SourcePickerView::kVisibleItems
                    ? std::clamp(item_idx - SourcePickerView::kVisibleItems / 2, 0,
                                 sv.item_total - SourcePickerView::kVisibleItems)
                    : 0;
                sv.item_count = std::min(SourcePickerView::kVisibleItems, std::max(0, sv.item_total - sv.item_first));
                for (int i = 0; i < sv.item_count; ++i) {
                    const auto& it = items[sv.item_first + i];
                    sv.items[i] = {it.label, it.status, it.connected, (sv.item_first + i) == item_idx};
                }
            }
        }
    });
}

void TrackViewModel::open_i2c_devices() {
    if (!setup_draft_loaded_) setup_sync_draft();
    i2c_devices_.row = 0;
    i2c_devices_.focus_id.clear();
    i2c_devices_.notice.clear();
    browser_ = Browser::I2cDevices;
}

bool TrackViewModel::i2c_devices_input(app::InputCommand command) {
    if (browser_ != Browser::I2cDevices || confirming() || naming() || help_.visible) return false;
    const auto action = command.action;
    const int key = command.value;
    if (action == InputAction::Reset || action == InputAction::Panic ||
        action == InputAction::QuitRequested || action == InputAction::System ||
        action == InputAction::Screen) {
        browser_ = Browser::None;
        i2c_devices_.notice.clear();
        return false;
    }
    if (action == InputAction::Project && key == 's') return false;
    if (action == InputAction::Unwind) {
        browser_ = Browser::None;
        i2c_devices_.notice.clear();
        return true;
    }

    auto& idv = i2c_devices_;
    const auto apply_enc = [&] {
        std::string err;
        if (!app_.apply_encoder_settings(setup_draft_.encoder, setup_draft_.encoder_bus, err)) {
            const auto& cur = app_.external_settings();
            setup_draft_.encoder = cur.encoder;
            setup_draft_.encoder_bus = cur.encoder_bus;
            idv.notice = err.empty() ? "Invalid I2C bus" : err;
        } else {
            idv.notice = setup_draft_.encoder ? ("I2C enabled on " + setup_draft_.encoder_bus) : "I2C disabled";
        }
        status_ = idv.notice;
    };

    if (action == InputAction::Softkey) {
        if (key == 4) {
            setup_draft_.encoder = !setup_draft_.encoder;
            apply_enc();
            return true;
        }
        if (key == 5) {
            std::vector<std::string> buses{"/dev/i2c-1", "/dev/i2c-0", "/dev/i2c-2", "/dev/i2c-3"};
            if (!setup_draft_.encoder_bus.empty() &&
                std::find(buses.begin(), buses.end(), setup_draft_.encoder_bus) == buses.end())
                buses.push_back(setup_draft_.encoder_bus);
            const auto it = std::find(buses.begin(), buses.end(), setup_draft_.encoder_bus);
            const int cur = it == buses.end() ? 0 : int(it - buses.begin());
            setup_draft_.encoder_bus = buses[(cur + 1) % buses.size()];
            apply_enc();
            return true;
        }
        if (key == 6) {
            app_.rescan_external_io();
            idv.notice = "Rescanning I2C bus & PaHUB...";
            status_ = idv.notice;
            return true;
        }
        if (key == 8) {
            open_learn_manager(17); // Open Map Manager filtered to I2C
            return true;
        }
    }

    const auto ext = app_.external_status();
    app_.with_polyphonic([&](auto& s) {
        const auto rows = collect_i2c_devices(s, ext);
        int idx = std::clamp(idv.row, 0, std::max(0, int(rows.size()) - 1));
        if (!idv.focus_id.empty()) {
            for (int i = 0; i < int(rows.size()); ++i)
                if (rows[i].id == idv.focus_id) { idx = i; break; }
        }
        if (!rows.empty()) { idv.row = idx; idv.focus_id = rows[idx].id; }
        else { idv.row = 0; idv.focus_id.clear(); }

        const auto select = [&](int next) {
            if (rows.empty()) return;
            idv.row = std::clamp(next, 0, int(rows.size()) - 1);
            idv.focus_id = rows[idv.row].id;
            idv.notice.clear();
        };
        const auto cycle_step = [&](int dir) {
            if (rows.empty() || !rows[idv.row].is_encoder) {
                idv.notice = "Select an 8ENC unit to adjust step";
                return;
            }
            const auto& r = rows[idv.row];
            const uint8_t next = next_unit_step(r.step, dir);
            const auto rev = s.seq.revision;
            if (s.set_i2c_unit_step(r.id.c_str(), next) && s.seq.revision != rev) {
                s.history.describe_routing("Change 8ENC step");
                idv.notice = r.port + " step: " + (next == 1 ? "Fine (+/-1)" : next == 4 ? "Fast (+/-4)" : "Std (+/-2)");
                status_ = idv.notice;
            }
        };

        if (action == InputAction::Softkey && key == 7) { cycle_step(1); return; }
        if (action == InputAction::PageStep) {
            select(command.page_target(idv.row, int(rows.size()) - 1, I2cDevicesView::kVisibleRows));
            return;
        }
        if (action == InputAction::Steer) {
            if (key == 'f') select(idv.row - 1);
            else if (key == 'x') select(idv.row + 1);
            else if (key == 'z' || key == 'c') cycle_step(key == 'c' ? 1 : -1);
            else if (key == '\n') cycle_step(1);
            return;
        }
        if (action == InputAction::Property) {
            cycle_step((key == 'm' || key == 'k') ? 1 : -1);
            return;
        }
    });
    return true;
}

void TrackViewModel::i2c_devices_view(TrackView& v) const {
    const auto& idv = i2c_devices_;
    auto& out = v.i2c_devices;
    out.visible = true;
    const auto& draft = setup_draft_loaded_ ? setup_draft_ : app_.external_settings();
    const auto ext = app_.external_status();
    out.enabled = draft.encoder;
    out.bus = draft.encoder_bus.empty() ? "/dev/i2c-1" : draft.encoder_bus;
    out.grove_powered = ext.grove_powered;
    out.hub_detected = ext.i2c_hub_detected;
    out.hub_address = ext.i2c_hub_address;
    out.notice = idv.notice;
    v.context = "I2C DEVICES";

    app_.inspect_polyphonic([&](const auto& s) {
        v.bpm = s.seq.project.bpm;
        v.playing = s.playing();
        v.dirty = s.history.dirty() || s.sample_pending();
        const int chosen = lab_track_find(&s.seq.project, selected_);
        const int slot = chosen < 0 ? s.seq.project.order[0] : chosen;
        const int pos = lab_track_position(&s.seq.project, slot) + 1;
        v.track_label = (pos < 10 ? "T-0" : "T-") + std::to_string(pos) + " " + s.seq.project.tracks[slot].name;

        const auto rows = collect_i2c_devices(s, ext);
        out.total_rows = int(rows.size());
        int focus = std::clamp(idv.row, 0, std::max(0, out.total_rows - 1));
        if (!idv.focus_id.empty()) {
            for (int i = 0; i < out.total_rows; ++i)
                if (rows[i].id == idv.focus_id) { focus = i; break; }
        }
        out.focus = focus;
        const int vis = I2cDevicesView::kVisibleRows;
        out.first = out.total_rows > vis
            ? std::clamp(focus - vis / 2, 0, std::max(0, out.total_rows - vis))
            : 0;
        out.row_count = std::min(vis, std::max(0, out.total_rows - out.first));
        for (int i = 0; i < out.row_count; ++i) {
            const auto& src = rows[out.first + i];
            auto& dst = out.rows[i];
            dst.id = src.id;
            dst.port = src.port;
            dst.kind = src.kind;
            dst.status = src.status;
            dst.detail = src.detail;
            dst.connected = src.connected;
            dst.is_encoder = src.is_encoder;
            dst.step = src.step;
            dst.selected = (out.first + i == focus);
        }
    });
}
}
