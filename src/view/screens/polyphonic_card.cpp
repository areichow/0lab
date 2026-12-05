// SPDX-License-Identifier: MIT
#include "polyphonic_card.h"
#include "ui_colors.h"
#include <algorithm>
#include <array>
#include <cstdio>

namespace screen {
using viewmodel::PolyCard;

std::string_view polyphonic_context(PolyCard card) {
    constexpr std::string_view contexts[]{"poly_edit", "poly_live", "poly_mix", "poly_timing", "poly_midi", "poly_files"};
    return contexts[static_cast<int>(card)];
}

void draw_polyphonic(IGfx& gfx, const viewmodel::PolyView& v, const platform::ExternalStatus& status,
                     const std::vector<zero_keys::HelpBinding>& help, unsigned help_page,
                     const std::string& shortcuts) {
    const std::array<const char*,6> cards{"Edit","Live","Mix","Timing","MIDI","Files"};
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

    if (v.card == PolyCard::Edit) {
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
        row(0, "Keyboard monitor   Octave " + std::to_string(v.editor.octave));
        row(1, "ZXCVBNMQWERTYUIOP");
        row(2, v.recording >= 0 ? "Recording replacement" :
               v.armed >= 0 ? "Armed for replacement" : "5 Arm replacement");
        row(3, "Muted tracks still monitor live", COLOR_LABEL);
    } else if (v.card == PolyCard::Mix && v.instrument) {
        const auto& d = *v.instrument;
        const auto* patch = std::find_if(d.patches, d.patches+d.patch_count,
                                        [&](const auto& option) { return option.id == track.patch; });
        row(0, std::string(d.name) + "  /  " + (track.mute ? "Sequence muted" : "Sequence on"));
        row(1, std::string(v.field == 0 ? "> Patch  " : "  Patch  ") + (patch == d.patches+d.patch_count ? "?" : patch->name));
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
    } else if (v.card == PolyCard::Files) {
        row(0, v.naming ? v.prompt : v.name.empty() ? "Untitled project" : v.name);
        row(1, v.naming ? v.name + "_" : "1 Save   2 Save As   3 Open");
        row(2, v.naming ? "Enter accept   Esc cancel" : "4 Timing demo");
    }
    if (!v.message.empty()) text(8, gfx.height()-30, v.message);
    footer(shortcuts);
}
}
