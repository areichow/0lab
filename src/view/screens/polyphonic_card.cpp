// SPDX-License-Identifier: MIT
#include "polyphonic_card.h"
#include "ui_colors.h"
#include <algorithm>
#include <array>
#include <cstdio>

namespace screen {
using viewmodel::PolyCard;

std::string_view polyphonic_context(PolyCard card) {
    constexpr std::string_view contexts[]{"poly_edit", "poly_live", "poly_mix", "poly_timing", "poly_midi", "poly_kit", "poly_auto", "poly_files"};
    return contexts[static_cast<int>(card)];
}

static void drum_grid(IGfx& gfx, const viewmodel::PolyView& v) {
    const auto& track = v.project.tracks[v.editor.track];
    const auto& kit = *v.instrument;
    const int selected = instrument_voice(&kit, v.editor.lane);
    constexpr int visible = 6;
    const int first = lab_clamp(selected - visible / 2, 0, std::max(0, static_cast<int>(kit.voice_count) - visible));
    const int left = gfx.width() >= 280 ? 96 : 73;
    const int cell = (gfx.width() - left - 4) / LAB_STEPS;
    std::array<std::array<int, LAB_STEPS>, DRUM_LANES> velocities{};
    for (const auto& note : track.notes) {
        if (!note.id || note.start / LAB_BAR != static_cast<unsigned>(v.editor.bar)) continue;
        const int voice = instrument_voice(&kit, note.pitch);
        if (voice >= 0) velocities[voice][note.start / LAB_STEP % LAB_STEPS] = note.velocity;
    }
    char heading[72];
    const int velocity = selected >= 0 ? velocities[selected][v.editor.step] : 0;
    std::snprintf(heading, sizeof heading, "%s  Bar %d.%02d  Vel %d  Lane %d/%u",
                  kit.name, v.editor.bar+1, v.editor.step+1, velocity, selected+1, kit.voice_count);
    gfx.setTextColor(COLOR_TEXT);
    gfx.drawText(8, 41, heading);
    for (int i = first; i < first + visible && static_cast<unsigned>(i) < kit.voice_count; ++i) {
        const auto& lane = kit.voices[i];
        const bool muted = track.lane_mutes & (1u << drum_lane(lane.note));
        const int y = 55 + (i - first) * 13;
        gfx.setTextColor(i == selected ? COLOR_TEXT : COLOR_LABEL);
        const std::string label = std::string(i == selected ? ">" : " ") + lane.name + (muted ? " M" : "");
        gfx.drawText(4, y, label.c_str());
        for (int step = 0; step < LAB_STEPS; ++step) {
            const int x = left + step * cell;
            gfx.fillRect(x, y+1, cell-2, 9, velocities[i][step] && !muted ? COLOR_LABEL : COLOR_PANEL);
            if (i == selected && step == v.editor.step) gfx.drawRect(x, y, cell-2, 11, COLOR_TEXT);
            if (v.playing_step == v.editor.bar * LAB_STEPS + step)
                gfx.fillRect(x, y+10, cell-2, 2, COLOR_TEXT);
        }
    }
}

void draw_polyphonic(IGfx& gfx, const viewmodel::PolyView& v, const platform::ExternalStatus& status,
                     const std::vector<zero_keys::HelpBinding>& help, unsigned help_page,
                     const std::string& shortcuts) {
    const std::array<const char*,8> cards{"Edit","Live","Mix","Time","MIDI","Kit","Auto","Files"};
    auto text = [&](int x, int y, const std::string& value, IGfxColor color = COLOR_TEXT) {
        gfx.setTextColor(color);
        auto clipped = value;
        while (!clipped.empty() && gfx.textWidth(clipped.c_str()) > gfx.width() - x - 5)
            clipped.pop_back();
        gfx.drawText(x, y, clipped.c_str());
    };
    auto row = [&](int i, const std::string& value, IGfxColor color = COLOR_TEXT) {
        text(8, 44 + i*15, value, color);
    };
    const bool native = gfx.width() >= 280;
    const auto small = native ? GfxFont::kDinaCompact : GfxFont::kFont5x7;
    gfx.clear(COLOR_BACKGROUND);
    gfx.fillRect(0, 0, gfx.width(), 23, COLOR_PANEL);
    gfx.setFont(native ? GfxFont::kDinaBold : small);
    text(8, 5, "POLYPHONIC");
    gfx.setFont(small);
    const int t = v.editor.track;
    const auto& track = v.project.tracks[t];
    char header[80];
    const std::string state = v.recording >= 0 ? std::string("REC ") + char('A'+v.recording) :
                              v.armed >= 0 ? std::string("ARM ") + char('A'+v.armed) :
                              v.playing_step >= 0 ? "PLAY" : "STOP";
    std::snprintf(header, sizeof header, "%c %s%s  %s", 'A'+t, track.name, v.dirty ? "*" : "", state.c_str());
    text(native ? 125 : 90, 6, header);
    if (v.wav) text(gfx.width()-31, 6, "WAV");

    int tab_x = 7;
    for (unsigned i = 0; i < cards.size(); ++i) {
        const int width = gfx.textWidth(cards[i]) + 10;
        if (i == static_cast<unsigned>(v.card)) gfx.fillRect(tab_x-2, 25, width, 14, COLOR_PANEL);
        text(tab_x, 26, cards[i], i == static_cast<unsigned>(v.card) ? COLOR_TEXT : COLOR_LABEL);
        tab_x += width;
    }

    const auto footer = [&](const std::string& value) { text(8, gfx.height()-16, value, COLOR_LABEL); };
    if (!help.empty()) {
        const unsigned per_page = (gfx.height() - 60) / 13;
        const unsigned first = std::min<unsigned>(help_page * per_page, (help.size()-1)/per_page*per_page);
        for (unsigned i = first; i < help.size() && i < first+per_page; ++i) {
            const auto& binding = help[i];
            text(8, 44+(i-first)*13, binding.binding + "  " + binding.description);
        }
        footer("7/8 page   Esc close");
        return;
    }

    const bool drums = track.kind == TRACK_DRUM;
    if (v.card == PolyCard::Edit && drums && v.instrument) {
        drum_grid(gfx, v);
    } else if (v.card == PolyCard::Edit) {
        char line[90];
        const std::string play = v.playing_step < 0 ? "Stopped" :
            "Play " + std::to_string(v.playing_step / LAB_STEPS + 1) + "/" +
            std::to_string(v.playing_step % LAB_STEPS + 1);
        std::snprintf(line, sizeof line, "Bar %d   Step %02d   Oct %d   %s",
                      v.editor.bar+1, v.editor.step+1, v.editor.octave, play.c_str());
        row(0, line);
        std::array<bool, LAB_STEPS> occupied{};
        for (const auto& n : track.notes)
            if (n.id && n.start / LAB_BAR == static_cast<unsigned>(v.editor.bar))
                occupied[n.start / LAB_STEP % LAB_STEPS] = true;
        const int cell = (gfx.width()-16)/LAB_STEPS;
        for (int i = 0; i < LAB_STEPS; ++i) {
            const int x = 8+i*cell;
            gfx.fillRect(x, 62, cell-2, 14, occupied[i] ? COLOR_LABEL : COLOR_PANEL);
            if (i == v.editor.step) gfx.drawRect(x, 61, cell-2, 16, COLOR_TEXT);
            if (v.playing_step == v.editor.bar*LAB_STEPS+i) gfx.fillRect(x, 78, cell-2, 2, COLOR_TEXT);
        }
        int slots[LAB_NOTES];
        int count = lab_tones(&v.editor, &v.project, slots);
        const char* fields[]{"Pitch","Velocity","Duration"};
        if (count) {
            const int tone = lab_clamp(v.editor.tone, 0, count-1);
            const int visible = native ? 7 : 5;
            const int first = std::max(0, tone-visible/2);
            std::string list;
            for (int i = first; i < count && i < first+visible; ++i) {
                std::snprintf(line, sizeof line, "%c%03d ", i == tone ? '>' : ' ', track.notes[slots[i]].pitch);
                list += line;
            }
            text(8, 85, list);
            const auto& n = track.notes[slots[tone]];
            std::snprintf(line, sizeof line, "%d/%d   Vel %d   Dur %u ticks",
                          tone+1, count, n.velocity, n.duration);
            text(8, 100, line);
        } else text(8, 85, "Step empty");
        text(8, 115, std::string("Note field  ") + fields[v.field], COLOR_LABEL);
    } else if (v.card == PolyCard::Live) {
        row(0, drums && v.instrument ? std::string(v.instrument->name) + " keyboard monitor" :
            "Keyboard monitor   Octave " + std::to_string(v.editor.octave));
        row(1, "ZXCVBNMQWERTYUIOP");
        row(2, v.recording >= 0 ? "Recording replacement" :
               v.armed >= 0 ? "Armed for replacement" : "5 Arm replacement");
        row(3, drums ? "MIDI note-on triggers a one-shot" : "Muted synths still monitor live", COLOR_LABEL);
    } else if (v.card == PolyCard::Mix && v.instrument) {
        const auto& d = *v.instrument;
        const auto* patch = std::find_if(d.patches, d.patches+d.patch_count,
                                        [&](const auto& option) { return option.id == track.patch; });
        row(0, std::string(d.name) + "  /  " + (track.mute ? "Muted" : "On"));
        const std::string field = drums ? "Engine  " : "Patch  ";
        row(1, std::string(v.field == 0 ? "> " : "  ") + field +
            (drums ? d.name : patch == d.patches+d.patch_count ? "?" : patch->name));
        row(2, std::string(v.field == 1 ? "> Level  " : "  Level  ") + std::to_string(track.level) + "%");
    } else if (v.card == PolyCard::Timing) {
        const std::string rows[]{"Tempo  " + std::to_string(v.project.bpm) + " BPM",
            "Song swing  " + std::to_string(v.project.swing) + "%",
            track.swing ? "Track swing  " + std::to_string(track.swing) + "%" : "Track swing  Inherited"};
        for (int i = 0; i < 3; ++i) row(i, std::string(i == v.field ? "> " : "  ") + rows[i]);
        row(3, "Effective  " + std::to_string(v.swing) + "%");
    } else if (v.card == PolyCard::Midi) {
        row(0, !v.project.midi ? "Input disabled" : status.input ? "Input  " + status.input_name : "Waiting for MIDI input");
        row(1, "> Receive channel  " + std::to_string(track.channel));
        row(2, "Input routes by channel on every card", COLOR_LABEL);
    } else if (v.card == PolyCard::Kit || v.card == PolyCard::Automation) {
        if (!drums || !v.instrument) {
            row(0, "Select the drum track for kit controls");
        } else {
            const auto& d = *v.instrument;
            const auto& kit = v.project.kits[track.engine - ENGINE_6W6];
            const auto& control = d.parameters[v.parameter];
            const int voice = instrument_voice(&d, control.voice);
            auto value = [&](int n) {
                return control.choices ? std::string(control.choices[n-control.minimum]) :
                    std::to_string(n) + " " + control.unit;
            };
            const int base = kit.base[v.parameter] ? kit.base[v.parameter] - 1 : control.initial;
            const int step = v.editor.bar * LAB_STEPS + v.editor.step;
            const int point = lab_automation_find(&kit, v.parameter, step);
            int index = 0, count = 0;
            for (unsigned i = 0; i < d.parameter_count; ++i)
                if (d.parameters[i].voice == control.voice) {
                    ++count;
                    if (i <= static_cast<unsigned>(v.parameter)) ++index;
                }
            row(0, std::string(d.name) + " / " + (voice >= 0 ? d.voices[voice].name : "Kit processing"));
            row(1, std::string("> ") + control.name + "  " + std::to_string(index) + "/" + std::to_string(count));
            row(2, "Base  " + value(base) + (kit.base[v.parameter] ? "" : "  (factory)"));
            if (v.card == PolyCard::Automation) {
                row(3, "Bar " + std::to_string(v.editor.bar+1) + " Step " + std::to_string(v.editor.step+1) +
                    (point < 0 ? "   No point" : "   Point " + value(kit.events[point].value)));
                const int cell = (gfx.width()-16) / LAB_STEPS;
                for (int j = 0; j < LAB_STEPS; ++j) {
                    const int x = 8 + j * cell;
                    bool has = lab_automation_find(&kit, v.parameter, v.editor.bar * LAB_STEPS + j) >= 0;
                    gfx.fillRect(x, 112, cell-2, 12, has ? COLOR_LABEL : COLOR_PANEL);
                    if (j == v.editor.step) gfx.drawRect(x, 111, cell-2, 14, COLOR_TEXT);
                    if (v.playing_step == v.editor.bar * LAB_STEPS + j)
                        gfx.fillRect(x, 126, cell-2, 2, COLOR_TEXT);
                }
            } else row(3, control.automatable ? "Step automation available" : "Base value only", COLOR_LABEL);
        }
    } else if (v.card == PolyCard::Files) {
        row(0, v.naming ? v.prompt : v.name.empty() ? "Untitled project" : v.name);
        row(1, v.naming ? v.name + "_" : "1 Save   2 Save As   3 Open");
        row(2, v.naming ? "Enter accept   Esc cancel" : "4 Groove demo");
    }
    if (!v.message.empty()) text(8, gfx.height()-30, v.message);
    footer(shortcuts);
}
}
