// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"

#include <algorithm>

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
    if ((!eng && !hub) || confirming() || naming() || help_ || browsing()) return false;
    const auto action = command.action;
    const int key = command.value;
    if (action != InputAction::Steer && action != InputAction::Property && action != InputAction::Softkey &&
        action != InputAction::Pane && action != InputAction::PageStep && action != InputAction::Unwind &&
        action != InputAction::Edit) return false;

    bool handled = false;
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
        if (action == InputAction::PageStep) return;
        routing_notice_.clear();
        if (action == InputAction::Pane) {
            if (hub && drums) routing_pads_ = !routing_pads_;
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
            route.pads[i] = {d.voices[i].name, s.drum_input_note(slot, i), s.drum_output_note(slot, i)};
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
}
