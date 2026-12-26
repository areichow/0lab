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
    int channel = 1;
    int cc = 0;
    int shared = 1;
    bool explicit_channel = false;
    bool global_macro = false;
    bool learning = false;
    float depth = 1.0f;
    float offset = 0.0f;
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

LearnList collect_learn_entries(const PolyphonicSession& s, int channel_filter) {
    LearnList result;
    if (!s.tracks) return result;
    const auto& settings = s.seq.project;
    for (int pos = 0; pos < settings.track_count; ++pos) {
        const int slot = settings.order[pos];
        result.total_all += int(s.tracks->parts[slot].cc_routes.count);
    }
    for (int pos = 0; pos < settings.track_count; ++pos) {
        const int slot = settings.order[pos];
        const auto& track = settings.tracks[slot];
        for (const auto& route : s.tracks->parts[slot].cc_routes) {
            const int eff = s.route_channel(slot, route);
            if (channel_filter > 0 && eff != channel_filter) continue;
            LearnEntry entry;
            entry.slot = slot;
            entry.track_num = pos + 1;
            entry.track_id = track.id;
            entry.address = route.address;
            entry.channel = eff;
            entry.cc = route.cc;
            entry.shared = 1 + s.route_collision_count(slot, route.address, route.cc, route.channel, route.source.data());
            entry.explicit_channel = route.channel != 0;
            entry.global_macro = route.scope == CcRouteScope::Global;
            entry.learning = s.learning_address(slot, route.address);
            entry.depth = route.depth;
            entry.offset = route.offset;
            entry.source = route.source.data();
            const int index = s.control_index(slot, route.address);
            const std::string tprefix = std::string(entry.track_num < 10 ? "T0" : "T") + std::to_string(entry.track_num) + " ";
            entry.target = tprefix + (index >= 0 ? s.control_name(slot, index) : ("#" + std::to_string(route.address)));
            result.entries.push_back(std::move(entry));
        }
    }
    std::sort(result.entries.begin(), result.entries.end(), [](const LearnEntry& a, const LearnEntry& b) {
        if (a.channel != b.channel) return a.channel < b.channel;
        if (a.cc != b.cc) return a.cc < b.cc;
        if (a.source != b.source) return a.source < b.source;
        if (a.track_num != b.track_num) return a.track_num < b.track_num;
        return a.address < b.address;
    });
    return result;
}

int resolve_learn_row(const std::vector<LearnEntry>& entries, TrackId focus_track, int focus_address, int fallback_row) {
    if (entries.empty()) return 0;
    if (focus_track && focus_address >= 0) {
        for (int i = 0; i < int(entries.size()); ++i)
            if (entries[i].track_id == focus_track && int(entries[i].address) == focus_address) return i;
    }
    return std::clamp(fallback_row, 0, int(entries.size()) - 1);
}

int step_allowed_cc(int cc, int delta) {
    if (!delta) return cc;
    const int dir = delta > 0 ? 1 : -1;
    int next = std::clamp(cc + delta, 0, 119);
    if (next == 64) next += dir;
    return std::clamp(next, 0, 119);
}
}

void TrackViewModel::open_learn_manager() {
    learn_manager_.channel_filter = 0;
    learn_manager_.row = 0;
    learn_manager_.edit_field = 0;
    learn_manager_.filter_focus = false;
    learn_manager_.focus_track = 0;
    learn_manager_.focus_address = -1;
    learn_manager_.notice.clear();
    browser_ = Browser::LearnManager;
}

bool TrackViewModel::learn_manager_input(app::InputCommand command) {
    if (browser_ != Browser::LearnManager || confirming() || naming() || help_.visible) return false;
    const auto action = command.action;
    const int key = command.value;
    if (action == InputAction::Reset || action == InputAction::Panic ||
        action == InputAction::QuitRequested || action == InputAction::System) {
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
    if (action == InputAction::Unwind) {
        bool cancelled_learn = false;
        app_.with_polyphonic([&](auto& s) {
            if (!s.tracks) return;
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
            lm.notice = "MIDI learn cancelled";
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
            lm.channel_filter = (lm.channel_filter + 1) % 17;
            lm.focus_track = 0;
            lm.focus_address = -1;
            lm.row = 0;
            lm.notice.clear();
            return true;
        }
        if (key == 7) {
            const bool next = !app_.external_settings().midi_learn_all_channels;
            std::string err;
            const bool saved = app_.apply_learn_all_channels(next, true, err);
            if (setup_draft_loaded_) setup_draft_.midi_learn_all_channels = next;
            lm.notice = next ? (saved ? "Learn: All channels (saved)" : "Learn: All channels")
                             : (saved ? "Learn: Track channel (saved)" : "Learn: Track channel");
            status_ = lm.notice;
            return true;
        }
        if (key == 8) {
            lm.edit_field = (lm.edit_field + 1) % 6;
            lm.notice.clear();
            return true;
        }
    }

    bool open_replace_dialog = false;
    bool replace_cross_track = false;
    TrackId replace_track = 0;
    int replace_address = -1, replace_cc = 0, replace_channel = 0, replace_eff_ch = 1, replace_others = 0;
    std::string replace_source, replace_target;

    const auto ext_status = app_.external_status();
    const auto& ext_settings = app_.external_settings();

    app_.with_polyphonic([&](auto& s) {
        if (!s.tracks) return;
        const auto list = collect_learn_entries(s, lm.channel_filter);
        const auto& entries = list.entries;
        const int idx = resolve_learn_row(entries, lm.focus_track, lm.focus_address, lm.row);
        if (!entries.empty()) {
            lm.row = idx;
            lm.focus_track = entries[idx].track_id;
            lm.focus_address = entries[idx].address;
        } else {
            lm.row = 0;
            lm.focus_track = 0;
            lm.focus_address = -1;
        }

        const auto select_row = [&](int next) {
            if (entries.empty()) return;
            lm.row = std::clamp(next, 0, int(entries.size()) - 1);
            lm.focus_track = entries[lm.row].track_id;
            lm.focus_address = entries[lm.row].address;
        };

        const auto do_delete = [&] {
            if (entries.empty()) { lm.notice = "No CC mapping selected"; return; }
            const auto& e = entries[lm.row];
            if (s.clear_cc_address(e.slot, e.address)) {
                s.history.describe("Unassign MIDI CC");
                lm.notice = "CC unassigned (macro kept)";
                status_ = lm.notice;
                if (lm.row + 1 < int(entries.size())) {
                    lm.focus_track = entries[lm.row + 1].track_id;
                    lm.focus_address = entries[lm.row + 1].address;
                } else if (lm.row > 0) {
                    lm.focus_track = entries[lm.row - 1].track_id;
                    lm.focus_address = entries[lm.row - 1].address;
                    --lm.row;
                } else {
                    lm.focus_track = 0;
                    lm.focus_address = -1;
                }
            }
        };

        const auto do_learn = [&] {
            if (entries.empty()) { lm.notice = "No CC mapping selected"; return; }
            const auto& e = entries[lm.row];
            s.learn_cc_address(e.slot, e.address, false);
            lm.notice = s.parameter_status();
            status_ = lm.notice;
        };

        if (action == InputAction::Softkey) {
            if (key == 5) do_learn();
            else if (key == 6) do_delete();
            return;
        }

        if (action == InputAction::PageStep) {
            if (lm.filter_focus && !command.list_key()) {
                lm.channel_filter = wrap(lm.channel_filter + key, 17);
                lm.focus_track = 0;
                lm.focus_address = -1;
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
                    lm.channel_filter = wrap(lm.channel_filter + (key == 'c' ? 1 : -1), 17);
                    lm.focus_track = 0;
                    lm.focus_address = -1;
                    lm.row = 0;
                    lm.notice.clear();
                } else if (key == 'x' || key == '\n') {
                    lm.filter_focus = false;
                }
                return;
            }
            if (key == 'f') { select_row(lm.row - 1); lm.notice.clear(); return; }
            if (key == 'x') { select_row(lm.row + 1); lm.notice.clear(); return; }
            if (key == 'z' || key == 'c') {
                // Visual left-to-right column order: SCP(5) <-> CH(3) <-> CC#(2) <-> SRC(4) <-> DEPTH(0) <-> OFFS(1).
                constexpr int order[6] = {5, 3, 2, 4, 0, 1};
                int pos = 0;
                for (int i = 0; i < 6; ++i) if (order[i] == lm.edit_field) pos = i;
                pos = std::clamp(pos + (key == 'c' ? 1 : -1), 0, 5);
                lm.edit_field = order[pos];
                lm.notice.clear();
                return;
            }
            if (key == '\b' || key == 127) { do_delete(); return; }
            if (key == '\n') {
                if (!entries.empty() && lm.edit_field == 2 && entries[lm.row].shared > 1) {
                    const auto& e = entries[lm.row];
                    const auto* route = s.tracks->parts[e.slot].cc_routes.find(e.address);
                    if (route) {
                        bool cross = false;
                        const int others = s.route_collision_count(e.slot, e.address, route->cc, route->channel,
                                                                   route->source.data(), &cross);
                        open_replace_dialog = true;
                        replace_cross_track = cross;
                        replace_track = e.track_id;
                        replace_address = e.address;
                        replace_cc = route->cc;
                        replace_channel = route->channel;
                        replace_source = route->source.data();
                        replace_eff_ch = e.channel;
                        replace_others = others;
                        replace_target = "CH" + std::to_string(e.channel) + " CC" + std::to_string(e.cc) +
                            " -> " + e.target;
                    }
                    return;
                }
                do_learn();
                return;
            }
            return;
        }

        if (action == InputAction::Property) {
            if (lm.filter_focus) {
                const int dir = (key == 'm' || key == 'k') ? 1 : -1;
                lm.channel_filter = wrap(lm.channel_filter + dir, 17);
                lm.focus_track = 0;
                lm.focus_address = -1;
                lm.row = 0;
                lm.notice.clear();
                return;
            }
            if (entries.empty()) return;
            const auto& e = entries[lm.row];
            const auto* route = s.tracks->parts[e.slot].cc_routes.find(e.address);
            if (!route) return;
            const int dir = (key == 'm' || key == 'k') ? 1 : -1;
            if (lm.edit_field == 0 || lm.edit_field == 1) {
                const float delta = key == 'k' ? 0.10f : key == 'n' ? -0.10f : key == 'm' ? 0.01f : -0.01f;
                const float next_depth = lm.edit_field == 0 ? route->depth + delta : route->depth;
                const float next_offset = lm.edit_field == 1 ? route->offset + delta : route->offset;
                const auto rev = s.seq.revision;
                if (s.set_route_shape_address(e.slot, e.address, next_depth, next_offset) && s.seq.revision != rev) {
                    s.history.describe(lm.edit_field == 0 ? "Edit CC depth" : "Edit CC offset",
                        "cc-shape/" + std::to_string(e.track_id) + "/" + std::to_string(e.address) +
                        "/" + std::to_string(lm.edit_field));
                    lm.notice.clear();
                }
            } else if (lm.edit_field == 2) {
                const int step = key == 'k' ? 10 : key == 'n' ? -10 : key == 'm' ? 1 : -1;
                const int next_cc = step_allowed_cc(route->cc, step);
                if (next_cc != route->cc) {
                    const auto rev = s.seq.revision;
                    if (s.reassign_route_address(e.slot, e.address, next_cc, route->channel, false)) {
                        if (s.seq.revision != rev)
                            s.history.describe("Reassign MIDI CC",
                                "cc-num/" + std::to_string(e.track_id) + "/" + std::to_string(e.address));
                        const int others = s.route_collision_count(e.slot, e.address, next_cc, route->channel,
                                                                   route->source.data());
                        lm.notice = others > 0
                            ? "CC" + std::to_string(next_cc) + " shared (" + std::to_string(others + 1) + " dests) OK=dedup"
                            : "CC" + std::to_string(next_cc) + " assigned";
                    } else {
                        bool cross = false;
                        const int others = s.route_collision_count(e.slot, e.address, next_cc, route->channel,
                                                                   route->source.data(), &cross);
                        if (others > 0 && cross) {
                            open_replace_dialog = true;
                            replace_cross_track = true;
                            replace_track = e.track_id;
                            replace_address = e.address;
                            replace_cc = next_cc;
                            replace_channel = route->channel;
                            replace_source = route->source.data();
                            replace_eff_ch = e.channel;
                            replace_others = others;
                            replace_target = "CH" + std::to_string(e.channel) + " CC" + std::to_string(next_cc) +
                                " -> " + e.target;
                        } else {
                            lm.notice = s.parameter_status();
                        }
                    }
                    status_ = lm.notice;
                }
            } else if (lm.edit_field == 3) {
                // Cycle channel: 0 (Track Ch) -> 1..16 -> 0.
                const int next_ch = wrap(int(route->channel) + dir, 17);
                const auto rev = s.seq.revision;
                if (s.reassign_route_address(e.slot, e.address, route->cc, next_ch, false)) {
                    if (s.seq.revision != rev)
                        s.history.describe("Change CC channel",
                            "cc-ch/" + std::to_string(e.track_id) + "/" + std::to_string(e.address));
                    lm.notice = next_ch == 0 ? "Channel: Track receive" : ("Channel: CH" + std::to_string(next_ch));
                } else {
                    lm.notice = s.parameter_status();
                }
                status_ = lm.notice;
            } else if (lm.edit_field == 4) {
                // Cycle source MIDI input port: "" (ANY) + discovered/configured/current input ports.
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
                        s.history.describe("Change CC input port",
                            "cc-src/" + std::to_string(e.track_id) + "/" + std::to_string(e.address));
                    lm.notice = next_src.empty() ? "Input: ANY MIDI port" : ("Input: " + next_src);
                } else {
                    lm.notice = s.parameter_status();
                }
                status_ = lm.notice;
            } else if (lm.edit_field == 5) {
                const auto next_scope = route->scope == CcRouteScope::Track
                    ? CcRouteScope::Global : CcRouteScope::Track;
                const auto rev = s.seq.revision;
                if (s.set_route_scope_address(e.slot, e.address, next_scope)) {
                    if (s.seq.revision != rev)
                        s.history.describe(next_scope == CcRouteScope::Global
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
        ask("CC already assigned", replace_target, "",
            [this, replace_track, replace_address, replace_cc, replace_channel, replace_source, replace_cross_track] {
                const bool replace = dialog_.field == 1;
                app_.with_polyphonic([&](auto& s) {
                    const int slot = lab_track_find(&s.seq.project, replace_track);
                    if (slot < 0 || !s.tracks) return;
                    const auto rev = s.seq.revision;
                    const CcRouteScope target_scope = replace ? CcRouteScope::Track
                        : replace_cross_track ? CcRouteScope::Global : CcRouteScope::Track;
                    if (s.reassign_route_address(slot, replace_address, replace_cc, replace_channel,
                                                 replace, replace_source.c_str(), target_scope)) {
                        if (s.seq.revision != rev)
                            s.history.describe(replace ? "Replace MIDI CC"
                                : replace_cross_track ? "Add Global MIDI CC" : "Reassign MIDI CC");
                        learn_manager_.notice = replace ? "Replaced other CC destinations"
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

    v.context = "MIDI CC ASSIGNMENTS";
    constexpr const char* field_names[] = {"DEPTH", "OFFS", "CC#", "CH", "SRC", "SCP"};
    v.property = field_names[std::clamp(lm.edit_field, 0, 5)];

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
        const int focus = resolve_learn_row(list.entries, lm.focus_track, lm.focus_address, lm.row);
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
            row.learning = e.learning;
            row.selected = (out.first + i == focus);
            row.source = e.source;
            row.target = e.target;
            row.depth = e.depth;
            row.offset = e.offset;
            row.depth_text = format_signed_2(e.depth);
            row.offset_text = format_signed_2(e.offset);
            if (row.selected) {
                out.selected_source = e.source.empty() ? "ANY" : e.source;
                out.formula = "clamp(" + row.offset_text + "+" + row.depth_text + "*x)";
                if (row.learning && out.notice.empty()) out.notice = s.parameter_status();
            }
        }
    });
}
}
