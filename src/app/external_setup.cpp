// SPDX-License-Identifier: MIT
#include "external_setup.h"
#include "ui_colors.h"
#include "zero_keys.h"
#include "drum_lane_names.h"
#include <algorithm>
#include <cctype>

namespace app {
ExternalSetup::ExternalSetup(ApplicationConfig& config) : config_(config), saved_(config.external) {
    auto& e = config.external;
    rows_ = {{"MIDI In", &e.midi_in}, {"MIDI Out", &e.midi_out}, {"USB Audio Out", &e.usb_audio},
             {"MIDI source", &e.source}, {"MIDI destination", &e.destination}, {"Audio sink name", &e.audio_sink},
             {"Encoder (Grove ready)", &e.encoder}, {"Encoder bus", &e.encoder_bus}};
    constexpr const char* channels[] = {"303A", "303B", "Drums"};
    for (int i = 0; i < 3; ++i) {
        rows_.push_back({std::string(channels[i]) + " receive", &e.receive[i], 1,16});
        rows_.push_back({std::string(channels[i]) + " send", &e.send[i], 1,16});
    }
    constexpr const char* lanes[] = {"Kick","Snare","Hat","Open hat","Mid tom","High tom","Rim","Clap"};
    for (int i = 0; i < 8; ++i) {
        rows_.push_back({std::string(lanes[i]) + " receive ch", &e.drums[i].receive, 0,16});
        rows_.push_back({std::string(lanes[i]) + " receive note", &e.drums[i].receive_note, 0,127});
        rows_.push_back({std::string(lanes[i]) + " send ch", &e.drums[i].send, 0,16});
        rows_.push_back({std::string(lanes[i]) + " send note", &e.drums[i].send_note, 0,127});
    }
}

ExternalSetup::Result ExternalSetup::handle(UIEvent event, const platform::ExternalStatus& status) {
    auto& row = rows_[cursor_];
    if (event.ctrl && (event.key == 's' || event.key == 'S') && !event.repeat) return Result::Save;
    if (event.scancode == MINIACID_ESCAPE) {
        if (editing_) {
            **std::get_if<std::string*>(&row.value) = original_text_;
            editing_ = false;
        } else return Result::Close;
    } else if (editing_) {
        auto& value = **std::get_if<std::string*>(&row.value);
        if (event.key == '\n') editing_ = false;
        else if (event.key == '\b' && !value.empty()) value.pop_back();
        else if (!event.ctrl && !event.alt && !event.meta && event.key >= 32 && event.key < 127 && value.size() < 120)
            value += event.key;
    } else if (event.scancode == MINIACID_UP || event.scancode == MINIACID_DOWN) {
        cursor_ = std::clamp(cursor_ + (event.scancode == MINIACID_UP ? -1 : 1), 0,
                             groovebox_ ? 7 : static_cast<int>(rows_.size()) - 1);
    } else {
        const int delta = event.scancode == MINIACID_RIGHT ? 1 : event.scancode == MINIACID_LEFT ? -1 : 0;
        if (auto item = std::get_if<bool*>(&row.value); item && !event.repeat && (delta || event.key == '\n'))
            **item = !**item;
        else if (auto number = std::get_if<int*>(&row.value); number && delta)
            **number = std::clamp(**number + delta, row.min, row.max);
        else if (auto text = std::get_if<std::string*>(&row.value); text) {
            if (event.key == '\n' && !event.repeat) { original_text_ = **text; editing_ = true; }
            else if (cursor_ >= 3 && cursor_ <= 5 && delta) {
                const auto& ports = cursor_ == 5 ? status.audio_sinks : status.midi_ports;
                if (ports.empty()) return Result::Handled;
                const auto it = std::find(ports.begin(), ports.end(), **text);
                const auto offset = it == ports.end() ? -1 : static_cast<int>(it - ports.begin());
                const auto index = std::clamp(offset + delta, -1, static_cast<int>(ports.size()) - 1);
                **text = index < 0 ? "" : ports[index];
            }
        }
    }
    return Result::Handled;
}

void ExternalSetup::draw(IGfx& gfx, const platform::ExternalStatus& status, bool audio_connected, bool cr78, bool sixw6, bool groovebox) {
    groovebox_ = groovebox;
    if (groovebox_) cursor_ = std::min(cursor_, 7);
    const bool native = gfx.width() >= 280;
    const auto compact = native ? GfxFont::kDinaCompact : GfxFont::kFont5x7;
    gfx.setFont(native ? GfxFont::kDinaBold : compact);
    gfx.clear(COLOR_BACKGROUND);
    gfx.fillRect(0, 0, gfx.width(), 21, COLOR_PANEL);
    gfx.setTextColor(COLOR_TEXT);
    gfx.drawText(8, 4, "SETUP");
    gfx.setFont(compact);
    gfx.setTextColor(COLOR_LABEL);
    gfx.drawText(8, 24, "External audio replaces local output");
    const int visible = (gfx.height() - 55) / 14;
    const int start = std::max(0, cursor_ - visible + 1);
    const bool connected[] = {status.input,status.output,audio_connected,false,false,false,status.encoder};
    for (int i = start; i < start + visible && i < (groovebox_ ? 8 : static_cast<int>(rows_.size())); ++i) {
        const auto& row = rows_[i];
        const int y = 37 + (i - start) * 14;
        gfx.fillRect(8, y, gfx.width() - 16, 13, COLOR_PANEL);
        if (i == cursor_) gfx.drawRect(8, y, gfx.width() - 16, 13, COLOR_FOCUS);
        gfx.setTextColor(COLOR_LABEL);
        auto title = row.name;
        if (groovebox_ && (i == 0 || i == 1 || i == 4)) title += " (Legacy)";
        if ((cr78 || sixw6) && i >= 14) {
            constexpr const char* fields[] = {" receive ch", " receive note", " send ch", " send note"};
            title = std::string((cr78 ? kCr78LaneNames : k6W6LaneNames)[(i - 14) / 4]) + fields[(i - 14) % 4];
        }
        gfx.drawText(12, y + 1, title.c_str());
        std::string value;
        if (auto item = std::get_if<bool*>(&row.value); item) {
            value = !**item ? "Off" : connected[i] ? "On / connected" : "On / waiting";
            if (**item && !connected[i] && i == 2)
                value = config_.external.audio_sink.empty() ? "On / select sink" : "On / check USB sink";
            if (**item && !connected[i] && i == 6) value = "On / check Grove";
        } else if (auto num = std::get_if<int*>(&row.value); num) {
            value = **num == 0 && row.max == 16 ? "Kit default" : std::to_string(**num);
        } else {
            value = **std::get_if<std::string*>(&row.value);
            if (value.empty()) value = i == 3 || i == 4 ? "Auto" : "Unset";
            if (editing_ && i == cursor_) value += '_';
        }
        const auto limit = static_cast<size_t>(std::max(1, (gfx.width() - 152) / gfx.textWidth("M")));
        if (value.size() > limit) value = value.substr(value.size() - limit);
        gfx.setTextColor(COLOR_TEXT);
        gfx.drawText(145, y + 1, value.c_str());
    }
    gfx.setTextColor(COLOR_LABEL);
    const auto hint = zero_keys::label("dialog.confirm", "Enter") + " Edit  " +
                      zero_keys::label("global.save", "Ctrl+S") + " Apply  " +
                      zero_keys::label("dialog.close", "Esc") + " Back";
    gfx.drawText(8, gfx.height() - 14, hint.c_str());
}
}
