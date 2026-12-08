// SPDX-License-Identifier: MIT
#include "polyphonic_card.h"
#include "track_viewmodel.h"
#include "theme.h"
#include "ui_colors.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <optional>

namespace screen {
using viewmodel::PolyCard;

std::string_view polyphonic_context(PolyCard card) {
    constexpr std::string_view contexts[]{"poly_edit", "poly_live", "poly_mix", "poly_timing", "poly_midi", "poly_kit", "poly_auto", "poly_patterns", "poly_song", "poly_files"};
    return contexts[static_cast<int>(card)];
}

struct PolyColors {
    IGfxColor background = COLOR_BACKGROUND, panel = COLOR_PANEL, foreground = COLOR_TEXT, secondary = COLOR_LABEL;
};

static PolyColors card_colors(bool dark) {
    if (dark) return {};
    const auto theme = view::palette(false);
    const auto color = [](lv_color_t value) { return IGfxColor(lv_color_to_u32(value) & 0xffffff); };
    return {color(theme.background), color(theme.border), color(theme.text), color(lv_color_mix(theme.text, theme.background, 175))};
}

static void drum_grid(IGfx& gfx, const viewmodel::PolyView& v, const PolyColors& colors) {
    const auto& track = v.tracks[v.editor.track];
    const auto& kit = *v.instrument;
    const int selected = instrument_voice(&kit, v.editor.lane);
    constexpr int visible = 6;
    const int first = lab_clamp(selected - visible / 2, 0, std::max(0, static_cast<int>(kit.voice_count) - visible));
    const int left = gfx.width() >= 280 ? 96 : 73;
    const int cell = (gfx.width() - left - 4) / LAB_STEPS;
    std::array<std::array<int, LAB_STEPS>, DRUM_LANES> velocities{};
    for (int i = 0; i < v.pattern.used[v.editor.track]; ++i) {
        const auto& note = lab_notes_const(&v.pattern, v.editor.track)[i];
        if (!note.id || note.start / LAB_BAR != static_cast<unsigned>(v.editor.bar)) continue;
        const int voice = instrument_voice(&kit, note.pitch);
        if (voice >= 0) velocities[voice][note.start / LAB_STEP % LAB_STEPS] = note.velocity;
    }
    char heading[72];
    const int velocity = selected >= 0 ? velocities[selected][v.editor.step] : 0;
    std::snprintf(heading, sizeof heading, "%s  Bar %d/%d.%02d  Vel %d  Lane %d/%u",
                  kit.name, v.editor.bar+1, v.pattern.bars, v.editor.step+1, velocity, selected+1, kit.voice_count);
    gfx.setTextColor(colors.foreground);
    gfx.drawText(8, 41, heading);
    for (int i = first; i < first + visible && static_cast<unsigned>(i) < kit.voice_count; ++i) {
        const auto& lane = kit.voices[i];
        const bool muted = track.lane_mutes & (1u << drum_lane(lane.note));
        const int y = 55 + (i - first) * 13;
        gfx.setTextColor(i == selected ? colors.foreground : colors.secondary);
        const std::string label = std::string(i == selected ? ">" : " ") + lane.name + (muted ? " M" : "");
        gfx.drawText(4, y, label.c_str());
        for (int step = 0; step < LAB_STEPS; ++step) {
            const int x = left + step * cell;
            gfx.fillRect(x, y+1, cell-2, 9, velocities[i][step] && !muted ? colors.secondary : colors.panel);
            if (i == selected && step == v.editor.step) gfx.drawRect(x, y, cell-2, 11, colors.foreground);
            if (v.playing_step == v.editor.bar * LAB_STEPS + step)
                gfx.fillRect(x, y+10, cell-2, 2, colors.foreground);
        }
    }
}

void draw_polyphonic(IGfx& gfx, const viewmodel::PolyView& v, const platform::ExternalStatus& status,
                     const std::vector<zero_keys::HelpBinding>& help, unsigned help_page,
                     const std::string& shortcuts, bool dark) {
    const auto colors = card_colors(dark);
    const std::array<const char*,10> cards{"Edit","Live","Mix","Time","MIDI","Inst","Auto","Bank","Song","Files"};
    auto text = [&](int x, int y, const std::string& value, std::optional<IGfxColor> color = {}) {
        gfx.setTextColor(color.value_or(colors.foreground));
        auto clipped = value;
        while (!clipped.empty() && gfx.textWidth(clipped.c_str()) > gfx.width() - x - 5)
            clipped.pop_back();
        gfx.drawText(x, y, clipped.c_str());
    };
    auto row = [&](int i, const std::string& value, std::optional<IGfxColor> color = {}) {
        text(8, 44 + i*15, value, color);
    };
    const bool native = gfx.width() >= 280;
    const auto small = native ? GfxFont::kDinaCompact : GfxFont::kFont5x7;
    gfx.clear(colors.background);
    gfx.fillRect(0, 0, gfx.width(), 23, colors.panel);
    gfx.setFont(native ? GfxFont::kDinaBold : small);
    text(8, 5, std::string("Edit ") + v.pattern.name + "  " + std::to_string(v.pattern.bars) + "b");
    gfx.setFont(small);
    const int t = v.editor.track;
    const auto& track = v.tracks[t];
    char header[80];
    const std::string state = v.recording >= 0 ? std::string("REC ") + char('A'+v.recording) :
                              v.armed >= 0 ? std::string("ARM ") + char('A'+v.armed) :
                              v.position >= 0 ? "PLAY" : "STOP";
    std::snprintf(header, sizeof header, "%d/%d %s%s %s", v.track_position + 1, int(v.track_count), track.name, v.dirty ? "*" : "", state.c_str());
    text(native ? 156 : 130, 6, header);
    if (v.writing) text(gfx.width()-31, 6, "WRITE");
    else if (v.wav) text(gfx.width()-31, 6, "WAV");

    int tab_x = 7;
    for (unsigned i = 0; i < cards.size(); ++i) {
        const int width = gfx.textWidth(cards[i]) + (native ? 7 : 3);
        if (i == static_cast<unsigned>(v.card)) gfx.fillRect(tab_x-2, 25, width, 14, colors.panel);
        text(tab_x, 26, cards[i], i == static_cast<unsigned>(v.card) ? colors.foreground : colors.secondary);
        tab_x += width;
    }

    const auto footer = [&](const std::string& value) { text(8, gfx.height()-16, value, colors.secondary); };
    if (!help.empty()) {
        const unsigned per_page = (gfx.height() - 60) / 13;
        const unsigned first = std::min<unsigned>(help_page * per_page, (help.size()-1)/per_page*per_page);
        for (unsigned i = first; i < help.size() && i < first+per_page; ++i) {
            const auto& binding = help[i];
            text(8, 44+(i-first)*13, binding.binding + "  " + binding.description);
        }
        footer(zero_keys::label("polyphonic.decrease", "7") + "/" +
            zero_keys::label("polyphonic.increase", "8") + " Page  " +
            zero_keys::label("global.help", "Esc") + " Close");
        return;
    }

    const bool drums = track.kind == TRACK_DRUM;
    const bool external = track.engine == ENGINE_MIDI;
    if (v.card == PolyCard::Edit && drums && v.instrument) {
        drum_grid(gfx, v, colors);
    } else if (v.card == PolyCard::Edit) {
        char line[90];
        std::snprintf(line, sizeof line, "Bar %d/%d   Step %02d   Oct %d",
                      v.editor.bar+1, v.pattern.bars, v.editor.step+1, v.editor.octave);
        row(0, line);
        std::array<bool, LAB_STEPS> occupied{};
        const auto* notes = lab_notes_const(&v.pattern, t);
        for (int i = 0; i < v.pattern.used[t]; ++i) {
            const auto& note = notes[i];
            if (note.id && note.start / LAB_BAR == static_cast<unsigned>(v.editor.bar))
                occupied[note.start / LAB_STEP % LAB_STEPS] = true;
        }
        const int cell = (gfx.width()-16)/LAB_STEPS;
        for (int i = 0; i < LAB_STEPS; ++i) {
            const int x = 8+i*cell;
            gfx.fillRect(x, 62, cell-2, 14, occupied[i] ? colors.secondary : colors.panel);
            if (i == v.editor.step) gfx.drawRect(x, 61, cell-2, 16, colors.foreground);
            if (v.playing_step == v.editor.bar*LAB_STEPS+i) gfx.fillRect(x, 78, cell-2, 2, colors.foreground);
        }
        int slots[LAB_NOTES];
        int count = lab_tones(&v.editor, &v.pattern, track.kind, slots);
        const char* fields[]{"Pitch","Velocity","Duration"};
        if (count) {
            const int tone = lab_clamp(v.editor.tone, 0, count-1);
            const int visible = native ? 7 : 5;
            const int first = std::max(0, tone-visible/2);
            std::string list;
            for (int i = first; i < count && i < first+visible; ++i) {
                std::snprintf(line, sizeof line, "%c%03d ", i == tone ? '>' : ' ', notes[slots[i]].pitch);
                list += line;
            }
            text(8, 85, list);
            const auto& n = notes[slots[tone]];
            std::snprintf(line, sizeof line, "%d/%d   Vel %d   Dur %u ticks",
                          tone+1, count, n.velocity, n.duration);
            text(8, 100, line);
        } else text(8, 85, "Step empty");
        text(8, 115, std::string("Note field  ") + fields[v.field], colors.secondary);
    } else if (v.card == PolyCard::Live) {
        row(0, drums && v.instrument ? std::string(v.instrument->name) + " keyboard monitor" :
            "Keyboard monitor   Octave " + std::to_string(v.editor.octave));
        row(1, "ZXCVBNMQWERTYUIOP");
        row(2, v.recording >= 0 ? "Take holds " + v.take + " through its end" :
               v.armed >= 0 ? "Next boundary: record " + v.take :
               !v.take.empty() ? "Cancelled. Playback resumes at seam" : "5 Arm replacement");
        row(3, "Mute and solo affect sequence only", colors.secondary);
    } else if (v.card == PolyCard::Mix && v.instrument) {
        if (v.naming) {
            row(0, v.prompt);
            row(1, v.name + "_");
            row(2, "Enter accept   Esc cancel");
        } else if (v.track_overview) {
            const int first = lab_clamp(v.track_position - 2, 0, std::max(0, int(v.track_count) - 5));
            for (int i = first; i < first + 5 && i < int(v.track_count); ++i) {
                const int slot = v.order[i];
                const auto& member = v.tracks[slot];
                const auto* engine = instrument_descriptor(member.engine);
                char line[64];
                std::snprintf(line, sizeof line, "%c%d %-12s %-4s %3d%% %c%c %c",
                              slot == t ? '>' : ' ', i + 1, member.name, engine->name, member.level,
                              member.mute ? 'M' : ' ', member.solo ? 'S' : ' ', v.activity[slot] ? '*' : ' ');
                if (member.engine == ENGINE_MIDI)
                    std::snprintf(line, sizeof line, "%c%d %-12s %-11.11s %2u %c%c%c",
                                  slot == t ? '>' : ' ', i + 1, member.name,
                                  member.output[0] ? member.output : "No MIDI out", member.send_channel,
                                  member.mute ? 'M' : ' ', member.solo ? 'S' : ' ', v.activity[slot] ? '*' : ' ');
                row(i - first, line, slot == t ? colors.foreground : colors.secondary);
            }
            char meter[48];
            std::snprintf(meter, sizeof meter, "Bank %d/%d Peak %d%% %s Setup", v.track_position / 8 + 1, (int(v.track_count) + 7) / 8, int(v.peak * 100),
                          zero_keys::label("polyphonic.field", "F").c_str());
            row(5, meter, colors.secondary);
        } else if (external) {
            row(0, "External MIDI");
            row(1, track.output[0] ? std::string(track.output) + "  Channel " +
                std::to_string(track.send_channel) : "Output disabled");
            row(2, zero_keys::label("polyphonic.midi", "Ctrl+M") + " Routing and CC numbers");
        } else {
        const auto& d = *v.instrument;
        const auto* patch = std::find_if(d.patches, d.patches+d.patch_count,
                                        [&](const auto& option) { return option.id == track.patch; });
        row(0, std::to_string(v.voices) + "/" + std::to_string(LAB_MAX_VOICES) + " voices   " +
               std::to_string(v.oscillators) + "/" + std::to_string(LAB_OSCS) + " oscillators");
        const std::string field = drums ? "Engine  " : "Patch  ";
        row(1, std::string(v.field == 0 ? "> " : "  ") + field +
            (drums ? d.name : patch == d.patches+d.patch_count ? "?" : patch->name));
        row(2, std::string(v.field == 1 ? "> Level  " : "  Level  ") + std::to_string(track.level) + "%");
        row(3, std::string(v.field == 2 ? "> Pan  " : "  Pan  ") +
            (track.pan == 0 ? "Center" : std::to_string(std::abs(track.pan) * 2) + (track.pan < 0 ? "% left" : "% right")));
        if (!drums) row(4, std::string(v.field == 3 ? "> Polyphony  " : "  Polyphony  ") + std::to_string(track.voices));
        }
    } else if (v.card == PolyCard::Timing) {
        const std::string rows[]{"Tempo  " + std::to_string(v.bpm) + " BPM",
            "Song swing  " + std::to_string(v.project_swing) + "%",
            track.swing ? "Track swing  " + std::to_string(track.swing) + "%" : "Track swing  Inherited"};
        for (int i = 0; i < 3; ++i) row(i, std::string(i == v.field ? "> " : "  ") + rows[i]);
        row(3, "Effective  " + std::to_string(v.swing) + "%");
    } else if (v.card == PolyCard::Midi) {
        row(0, !v.midi ? "Input disabled" : status.input ? "Input  " + status.input_name : "Waiting for MIDI input");
        if (external) {
            const bool connected = std::find(status.groove_outputs.begin(), status.groove_outputs.end(),
                                             track.output) != status.groove_outputs.end();
            const std::string rows[] = {
                "Receive channel  " + std::to_string(track.channel) + (v.shared_input ? " shared" : ""),
                std::string("Output  ") + (track.output[0] ? track.output : "Off") + (track.output[0] && !connected ? " (waiting)" : ""),
                "Send channel  " + std::to_string(track.send_channel),
                std::string("Input thru  ") + (track.monitor ? "On" : "Off"),
                std::string("Program  ") + (track.program ? std::to_string(track.program) : "Off"),
                "CC 1 sends  " + std::to_string(track.send_cc[0]),
                "CC 2 sends  " + std::to_string(track.send_cc[1]),
                "CC 3 sends  " + std::to_string(track.send_cc[2]),
                "CC 4 sends  " + std::to_string(track.send_cc[3])
            };
            const int first = lab_clamp(v.field - 1, 0, 6);
            for (int i = first; i < first + 3; ++i)
                row(i - first + 1, std::string(i == v.field ? "> " : "  ") + rows[i]);
            static const char* sync[] = {"Off", "Clock", "Clock + transport"};
            row(4, std::string("Sync  ") + sync[v.sync_mode] + (v.sync_mode ? "  " + v.sync_output : ""));
            if (status.groove_output_overflows || status.groove_output_congestion)
                row(5, "Queue " + std::to_string(status.groove_output_queue_peak) + " Busy " +
                    std::to_string(status.groove_output_congestion) + " Lost " +
                    std::to_string(status.groove_output_overflows), colors.secondary);
        } else {
        row(1, "> Receive channel  " + std::to_string(track.channel) + (v.shared_input ? " shared" : ""));
        if (v.instrument && v.parameter_count) {
            row(2, std::string(v.instrument->parameters[v.parameter].name) +
                (v.cc < 0 ? "  Unassigned" : "  CC " + std::to_string(v.cc)));
            row(3, zero_keys::label("poly_midi.parameter_next", "G") + " Parameter  " +
                zero_keys::label("poly_midi.cc_learn", "H") + " Learn  " +
                zero_keys::label("poly_midi.cc_clear", "Backspace") + " Clear", colors.secondary);
        }
        }
    } else if (v.card == PolyCard::Kit || v.card == PolyCard::Automation) {
        if (v.card == PolyCard::Kit && v.encoder_view) {
            row(0, "8Encoder bank " + std::to_string(v.bank) + "/" + std::to_string(v.banks) + "  " +
                zero_keys::label("poly_kit.bank_previous", "J") + "/" +
                zero_keys::label("poly_kit.bank_next", "K") + " Change");
            for (int i = 0; i < LAB_ENCODERS; ++i) {
                const int left = 8 + (i / 4) * (gfx.width() / 2);
                auto label = std::to_string(i + 1) + " " + (v.encoders[i].empty() ? "-" : v.encoders[i]);
                while (gfx.textWidth(label.c_str()) > gfx.width() / 2 - 9) label.pop_back();
                text(left, 59 + (i % 4) * 15, label);
            }
        } else if (v.instrument && v.parameter_count) {
            const int parameter = v.parameter;
            const auto& d = *v.instrument;
            const auto& kit = drums ? v.pattern.kits[lab_kit_bank(&track)] : v.pattern.levels[t];
            const auto& control = d.parameters[parameter];
            const int voice = drums ? instrument_voice(&d, control.voice) : -1;
            auto value = [&](int n) {
                if (control.choices) return std::string(control.choices[n-control.minimum]);
                if (d.engine == ENGINE_AMY && parameter == AMY_PARAM_CUTOFF) n -= 48;
                if (!drums && std::string_view(control.unit) == "% ROM") n *= 2;
                return std::to_string(n) + " " + control.unit;
            };
            const int step = v.editor.bar * LAB_STEPS + v.editor.step;
            const int point = lab_automation_find(&kit, parameter, step);
            const auto* patch = lab_patch(track.patch);
            const std::string group = drums ? (voice >= 0 ? d.voices[voice].name : "Kit processing") :
                external ? "CC " + std::to_string(track.send_cc[parameter]) : amy_parameter_group(parameter);
            row(0, std::string(drums ? d.name : patch ? patch->name : d.name) + " / " + group);
            row(1, std::string("> ") + control.name + "  " + std::to_string(v.parameter_position) + "/" +
                std::to_string(v.parameter_count));
            row(2, "Base " + value(v.base_value) + (v.automatic ? "  Auto " + value(v.effective_value) : v.overridden ? "  Live " + value(v.effective_value) : ""));
            if (v.card == PolyCard::Automation) {
                row(3, "Bar " + std::to_string(v.editor.bar+1) + "/" + std::to_string(v.pattern.bars) +
                    " Step " + std::to_string(v.editor.step+1) +
                    (point < 0 ? "   No point" : "   Point " + value(kit.events[point].value)));
                const int cell = (gfx.width()-16) / LAB_STEPS;
                for (int j = 0; j < LAB_STEPS; ++j) {
                    const int x = 8 + j * cell;
                    bool has = lab_automation_find(&kit, parameter, v.editor.bar * LAB_STEPS + j) >= 0;
                    gfx.fillRect(x, 112, cell-2, 12, has ? colors.secondary : colors.panel);
                    if (j == v.editor.step) gfx.drawRect(x, 111, cell-2, 14, colors.foreground);
                    if (v.playing_step == v.editor.bar * LAB_STEPS + j)
                        gfx.fillRect(x, 126, cell-2, 2, colors.foreground);
                }
            } else {
                const auto midi = v.cc >= 0 ? "MIDI Ch " + std::to_string(track.channel) + " CC " +
                    std::to_string(v.cc) : zero_keys::label("poly_kit.cc_learn", "H") + " Learn MIDI CC";
                row(3, midi + "  |  " + zero_keys::label("poly_kit.encoder_view", "B") + " Encoders", colors.secondary);
            }
        }
    } else if (v.card == PolyCard::Patterns) {
        if (v.naming) {
            row(0, v.prompt);
            row(1, v.name + "_");
            row(2, "Enter accept   Esc cancel");
        } else {
            const int first = lab_clamp(v.slot - 2, 0, LAB_PATTERNS - 5);
            for (int i = first; i < first + 5; ++i) {
                row(i - first, std::string(i == v.slot ? "> " : "  ") + std::to_string(i + 1) + "  " +
                    (v.patterns[i].empty() ? "(empty)" : v.patterns[i]), i == v.slot ? colors.foreground : colors.secondary);
            }
        }
    } else if (v.card == PolyCard::Song) {
        row(0, std::string(v.loop ? "Loop on" : "Play once") +
            (v.repeats ? "   Repeat " + std::to_string(v.repeat) + "/" + std::to_string(v.repeats) : ""));
        if (v.entries[0].empty()) row(1, "Empty arrangement");
        const int first = lab_clamp(v.entry - 1, 0, std::max(0, v.entry_count - 5));
        for (int i = first; i < first + 5 && i < v.entry_count; ++i)
            row(i - first + 1, std::string(i == v.entry ? ">" : " ") +
                (i == v.sounding_entry ? "*" : " ") + std::to_string(i + 1) + "  " + v.entries[i]);
    } else if (v.card == PolyCard::Files) {
        row(0, v.naming ? v.prompt : v.name.empty() ? "Untitled project" : v.name);
        row(1, v.naming ? v.name + "_" : "1 Save   2 Save As   3 Open");
        row(2, v.naming ? "Enter accept   Esc cancel" : "4 Groove demo   D Example song");
        if (!v.naming) {
            row(4, zero_keys::label("poly_files.large_groove", "G") + " 16-track groove  " +
                zero_keys::label("poly_files.mixed_project", "X") + " Mixed 32");
            row(5, zero_keys::label("poly_files.external_template", "E") + " MIDI 16  " +
                zero_keys::label("poly_files.track_workspace", "T") + " Tracks  M Small demo");
            row(3, zero_keys::label("poly_files.filter_sweep", "F") + " Filter Sweep   " +
                zero_keys::label("poly_files.new_project", "N") + " New   " +
                zero_keys::label("poly_files.legacy", "L") + " Legacy");
        }
    }
    std::string playback = v.song ? "Song" : "Pattern";
    if (v.sounding_entry >= 0) playback += " #" + std::to_string(v.sounding_entry + 1);
    if (!v.playing.empty()) playback += "  P " + v.playing;
    if (v.position >= 0) playback += " " + std::to_string(v.position / LAB_STEPS + 1) + "." +
                                     std::to_string(v.position % LAB_STEPS + 1);
    if (!v.queued.empty()) playback += "  Q " + v.queued;
    if (v.position < 0 && v.card != PolyCard::Patterns && v.card != PolyCard::Song) {
        text(8, gfx.height()-29, v.message.empty() ? playback : v.message);
        footer(shortcuts);
    } else {
        if (!v.message.empty()) text(8, gfx.height()-29, v.message);
        footer(playback);
    }
}
void draw_tracks(IGfx& gfx, const viewmodel::TrackView& v, bool dark) {
    const auto colors = card_colors(dark);
    gfx.clear(colors.background);
    gfx.fillRect(0, 0, gfx.width(), 21, colors.panel);
    auto text = [&](int y, std::string line, IGfxColor color) {
        gfx.setTextColor(color);
        while (!line.empty() && gfx.textWidth(line.c_str()) > gfx.width() - 14) line.pop_back();
        gfx.drawText(7, y, line.c_str());
    };
    gfx.setFont(GfxFont::kDinaCompact);
    text(5, v.title, colors.foreground);
    for (size_t row = 0; row < v.rows.size(); ++row) {
        auto line = v.rows[row];
        if (line == "Ctrl+K Up   Ctrl+N Down") line = zero_keys::label("global.previous_card_alias", "Ctrl+K") +
            " Up   " + zero_keys::label("global.next_card_alias", "Ctrl+N") + " Down";
        text(26 + row * 16, line, row == 0 || row == 2 ? colors.foreground : colors.secondary);
    }
    if (v.grid) {
        const int w = (gfx.width() - 14) / 16;
        for (int i = 0; i < 16; ++i) {
            const int x = 7 + w * i;
            gfx.fillRect(x, 76, w - 2, 11, v.hits[i] ? colors.secondary : colors.panel);
            if (v.cursor == i) gfx.drawRect(x, 75, w - 2, 13, colors.foreground);
            if (v.sounding == i) gfx.fillRect(x, 88, w - 2, 2, colors.foreground);
        }
    }
    text(gfx.height() - 17, v.confirmation ? "Esc CANCEL                   Enter DO IT" : v.status, colors.foreground);
}

}
