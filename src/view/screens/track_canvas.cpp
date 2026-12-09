// SPDX-License-Identifier: MIT
#include "track_canvas.h"
#include "display.h"
#include "track_view.h"

#include <algorithm>
#include <array>
#include <string_view>

namespace screen {
namespace {
using namespace viewmodel;
using model::Screen;

struct Palette {
    IGfxColor bg, panel, card, cellOff, border, borderStrong, text, muted;
    IGfxColor peach, peachDim, cyan, cyanDim, mint, mintDim, purple, purpleDim;
    IGfxColor yellow, yellowDim, red, redDim, blackKey;
};

constexpr Palette dark_palette{
    0x0f131a, 0x171d27, 0x1b2230, 0x171e2b, 0x2e384b, 0x64748b, 0xeef2f7, 0x8894a8,
    0xf4a27e, 0x4a2e25, 0x22d3ee, 0x163946, 0x35c99a, 0x153b31, 0xc084fc, 0x3b2454,
    0xfacc15, 0x423813, 0xef4444, 0x4a1b1f, 0x131822
};
constexpr Palette light_palette{
    0xffffff, 0xf1f5f9, 0xf8fafc, 0xe2e8f0, 0xcbd5e1, 0x475569, 0x1f2225, 0x64748b,
    0xc2410c, 0xffedd5, 0x0284c7, 0xe0f2fe, 0x18a058, 0xdcfce7, 0x9333ea, 0xf3e8ff,
    0xb45309, 0xfef3c7, 0xd03050, 0xffe4e6, 0xe2e8f0
};

enum class Align { Left, Center, Right };
enum class Layer { Normal, Time, Shift, Alt, Go, Scope };

struct Canvas {
    IGfx& gfx;
    const Palette& p;

    void box(int x, int y, int w, int h, IGfxColor fill, IGfxColor border) const {
        gfx.fillRect(x, y, w, h, fill);
        gfx.drawRect(x, y, w, h, border);
    }
    void label(int x, int y, int width, std::string_view value, IGfxColor color,
               GfxFont font = GfxFont::kDinaCompact, Align align = Align::Left) const {
        // Dina's track canvas fonts are fixed-width ASCII.
        char text[80];
        gfx.setFont(font);
        const int advance = gfx.textWidth("M");
        const auto count = std::min({value.size(), size_t(std::max(0, width) / advance), sizeof text - 1});
        for (size_t i = 0; i < count; ++i) {
            const unsigned char letter = value[i];
            text[i] = letter >= 32 && letter <= 126 ? letter : '?';
        }
        text[count] = 0;
        const int free = width - int(count) * advance;
        gfx.setTextColor(color);
        gfx.drawText(x + (align == Align::Right ? free : align == Align::Center ? free / 2 : 0), y, text);
    }
    void badge(int x, int y, int width, std::string_view value, IGfxColor fill, IGfxColor ink) const {
        box(x, y, width, 12, fill, ink);
        label(x + 1, y + 1, width - 2, value, ink, GfxFont::kDinaCompact, Align::Center);
    }
    void play(int x, int y, IGfxColor ink) const {
        for (int i = 0; i < 4; ++i) gfx.fillRect(x + i, y + i, 1, 7 - 2 * i, ink);
    }
    void queue(int x, int y, IGfxColor ink) const {
        gfx.setTextColor(ink);
        for (int offset : {0, 3}) {
            gfx.drawLine(x + offset, y, x + offset + 2, y + 2);
            gfx.drawLine(x + offset + 2, y + 2, x + offset, y + 4);
        }
    }
};

Layer layer(const TrackView& v) {
    if (v.go || v.ribbon_focus) return Layer::Go;
    if (v.alt != app::AltMode::Off) return Layer::Alt;
    if (v.shift) return Layer::Shift;
    if (v.screen == Screen::TimeDrawer) return Layer::Time;
    if (v.scope != app::Scope::None) return Layer::Scope;
    return Layer::Normal;
}

constexpr std::string_view screen_names[]{"PAT", "SEQ", "AUTO", "ENG", "FX", "PLAY", "TRACKS", "MIXER", "SONG",
                                           "TIME", "FILES", "SETUP"};
using Keys = std::array<std::string_view, 5>;
constexpr Keys base_keys[] = {
    {"4 NEW","5 DUP","6 H/D","7 CHN","8 CLR"},
    {"4 MOD","5 QNT","6 PRP","7 FLW","8 TLS"},
    {"4 PRM","5 WRT","6 LRP","7 FLW","8 CC"},
    {"4 PLG","5 VCE","6 RTE","7 SMP","8 RTE"},
    {"","","","",""},
    {"","","6 CHD","7 ACC","8 RTE"},
    {"4 ADD","5 DUP","6 MUT","7 SLO","8 ORD"},
    {"4 MUT","5 SLO","6 PAN","7 ALL","8 WAV"},
    {"4 SCT","5 ASN","6 MOD","7 LOP","8 WAV"},
    {"4 TAP","5 MTR","6 CNT","7 QNT","8 MOD"},
    {"4 LOAD","5 SAVE","6 NEW","7 WAV","8 SET"},
    {"4 THEME","","","",""}
};

void header(const Canvas& c, const TrackView& v, Layer top, int ribbon) {
    const auto& p = c.p;
    c.gfx.fillRect(0, 0, 320, 18, p.panel);
    c.gfx.fillRect(0, 17, 320, 1, p.border);
    const auto stripe = ribbon < 0 || v.type == model::TrackType::Plugin ? p.mint :
        v.type == model::TrackType::Midi ? p.purple : v.mode != model::SeqViewMode::Poly ? p.peach : p.cyan;
    c.gfx.fillRect(0, 2, 3, 14, stripe);
    const std::string_view title = ribbon < 0 ? screen_names[int(v.screen)] : std::string_view(v.track_label);
    c.label(6, 2, v.dirty ? 72 : 79, title, p.text, GfxFont::kDinaBold);
    if (v.dirty) c.label(78, 3, 7, "*", p.peach);
    int x = 86;
    for (int i = 0; i < 6; ++i) {
        if (i == ribbon) {
            const char key = "PQAERL"[i];
            c.badge(x, 3, 12, std::string_view(&key, 1), p.peachDim, p.peach);
            x += 14;
        } else {
            c.gfx.fillRect(x, 7, 4, 4, ribbon >= 0 ? p.muted : p.border);
            x += 6;
        }
    }
    if (top == Layer::Shift) c.badge(136, 3, 36, "KEYB", p.purpleDim, p.purple);
    else if (top == Layer::Alt) c.badge(136, 3, 48, v.alt == app::AltMode::Locked ? "PERFLCK" : "PERF", p.mintDim, p.mint);
    else if (top == Layer::Go && v.go) c.badge(136, 3, 48, "GO:" + v.go_buffer + "_", p.yellowDim, p.yellow);
    else if (top == Layer::Scope) {
        constexpr std::string_view scopes[]{"", "V:BEAT", "V:BAR", "V:PAT"};
        c.badge(136, 3, 46, scopes[int(v.scope)], p.peachDim, p.peach);
    } else if (ribbon < 0) {
        c.box(136, 3, 44, 12, p.card, p.border);
        c.label(137, 4, 42, "GLOBAL", p.mint, GfxFont::kDinaCompact, Align::Center);
    }
    if (v.taking || v.overdub) {
        const auto ink = v.taking ? IGfxColor::White() : p.red;
        c.box(186, 3, 36, 12, v.taking ? p.red : p.redDim, p.red);
        c.gfx.fillRect(191, 7, 4, 4, ink);
        c.label(199, 4, 20, v.taking ? "TAK" : "DUB", ink);
    }
    c.box(224, 2, 70, 14, p.card, p.border);
    const auto ink = v.playing ? p.mint : p.muted;
    c.label(229, 4, 22, v.song ? "SNG" : "PAT", ink);
    if (v.playing) c.play(253, 6, ink);
    else c.gfx.fillRect(253, 7, 5, 5, ink);
    c.label(264, 4, 26, std::to_string(v.bpm), ink);
    c.label(296, 4, 21, "TAB", p.muted, GfxFont::kDinaRegular, Align::Right);
}

void context(const Canvas& c, const TrackView& v, Layer top, int ribbon) {
    const auto& p = c.p;
    c.gfx.fillRect(0, 33, 320, 1, p.border);
    if (top == Layer::Go) {
        constexpr std::string_view names[]{"P:PAT","Q:SEQ","A:AUT","E:ENG","R:FX","L:PLY"};
        for (int i = 0; i < 6; ++i)
            c.badge(4 + 52 * i, 20, 48, names[i], i == ribbon ? p.yellowDim : p.card, i == ribbon ? p.yellow : p.borderStrong);
        return;
    }
    int x = 4;
    if (v.screen == Screen::Seq || v.screen == Screen::Pat) {
        if (!v.playing_pattern.empty()) {
            c.box(x, 20, 32, 12, p.mintDim, p.mint);
            c.play(x + 5, 22, p.mint);
            c.label(x + 14, 21, 15, v.playing_pattern, p.mint);
            x += 35;
        }
        if (!v.editing_pattern.empty() && v.editing_pattern != v.playing_pattern) {
            c.badge(x, 20, 36, "ED:" + v.editing_pattern, p.peachDim, p.peach);
            x += 39;
        }
        if (!v.queued_pattern.empty()) {
            c.queue(x + 1, 24, p.yellow);
            c.label(x + 9, 21, 15, v.queued_pattern, p.yellow);
            x += 29;
        }
    }
    c.label(x, 21, 210 - x, v.context.empty() ? v.title : v.context, p.muted);
    if (!v.property.empty()) c.badge(214, 20, 44, "[" + v.property + "]", p.cyanDim, p.cyan);
    if (!v.pager.empty()) {
        c.box(261, 20, 55, 12, p.card, p.border);
        const bool follow = v.follow && (v.screen == Screen::Seq || v.screen == Screen::Auto);
        c.label(262, 21, follow ? 44 : 53, v.pager, p.text, GfxFont::kDinaCompact, Align::Center);
        if (follow) c.queue(307, 24, p.mint);
    }
}

void softkeys(const Canvas& c, const TrackView& v, Layer top) {
    const auto& p = c.p;
    auto keys = base_keys[int(v.screen)];
    auto fill = p.card, border = p.border, text = p.text;
    if (top == Layer::Go) {
        keys = v.global_places && v.go ? Keys{"4 TRK","5 MXR","6 SNG","7 TIM","8 FIL"} : Keys{"4 PAT","5 SEQ","6 AUT","7 ENG","8 FX"};
        fill = p.yellowDim; border = text = p.yellow;
    } else if (top == Layer::Alt) {
        keys = {"4 ALL","5 SLO","6 SNP","7 BCK","8 Q:B"};
        fill = p.mintDim; border = text = p.mint;
    } else if (top == Layer::Shift) {
        keys = {"4 SCL","5 ROT","6 CHD","7 STP","8 VEL"};
        fill = p.purpleDim; border = text = p.purple;
    } else if (top == Layer::Scope) {
        keys = {"4 QNT","5 CPY","6 DUP","7 ROT","8 CLR"};
        fill = p.peachDim; border = text = p.peach;
    } else if (top == Layer::Time) {
        fill = p.cyanDim; border = text = p.cyan;
    }
    c.gfx.fillRect(0, 154, 320, 16, p.panel);
    c.gfx.fillRect(0, 154, 320, 1, p.border);
    c.box(1, 156, 18, 12, p.card, p.border);
    c.label(1, 157, 18, "<3", p.peach, GfxFont::kDinaCompact, Align::Center);
    for (int i = 0; i < 5; ++i) {
        const int x = 21 + i * 57;
        const bool active = keys[i] == "7 FLW" && v.follow;
        c.box(x, 156, 55, 12, active ? p.cyanDim : fill, active ? p.cyan : border);
        c.label(x, 157, 55, keys[i], active ? p.cyan : text, GfxFont::kDinaCompact, Align::Center);
    }
    c.box(306, 156, 13, 12, p.card, p.border);
    c.label(306, 157, 13, "9>", p.peach, GfxFont::kDinaCompact, Align::Center);
}

int steps_in_bar(const SequencerView& seq) {
    return std::clamp(seq.steps - int(seq.first_tick / LAB_STEP), 0, 16);
}
int tick_x(uint32_t tick, const SequencerView& seq, int x, int width) {
    const auto offset = std::clamp<int64_t>(int64_t(tick) - seq.first_tick, 0, LAB_BAR);
    return x + int(offset * width / LAB_BAR);
}
int row_y(int row) { return 36 + row * 17 / 2; }
int play_column(const SequencerView& seq) {
    const int local = seq.play_step - int(seq.first_tick / LAB_STEP);
    return local >= 0 && local < steps_in_bar(seq) ? local : -1;
}
std::string pitch_label(int pitch, bool short_sharp = false) {
    constexpr std::string_view pitches[]{"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    const auto name = pitches[pitch % 12];
    return std::string(name) + (short_sharp && name.size() == 2 ? "" : std::to_string(pitch / 12 - 1));
}
void loop_wall(const Canvas& c, int x, int right, int y, int height, int steps, bool count = false) {
    if (steps >= 16 || right <= x) return;
    c.gfx.fillRect(x, y, right - x, height, c.p.panel);
    for (int yy = y + 3; yy < y + height; yy += 5)
        c.gfx.fillRect(x + 3, yy, right - x - 3, 1, c.p.border);
    c.gfx.fillRect(x - 1, y, 2, height, c.p.yellow);
    if (count && right - x >= 15) {
        c.gfx.fillRect(x + 6, y + 42, 1, 9, c.p.yellow);
        c.gfx.fillRect(x + 8, y + 42, 1, 9, c.p.yellow);
        c.label(x + 2, y + 53, right - x - 2, std::to_string(steps), c.p.yellow, GfxFont::kDinaCompact, Align::Center);
    }
}

void scope_box(const Canvas& c, const SequencerView& seq, int gx, int width, int y, int h) {
    if (h <= 0 || seq.scope.end <= seq.first_tick || seq.scope.first >= seq.first_tick + LAB_BAR) return;
    const int first = tick_x(seq.scope.first, seq, gx, width);
    const int end = tick_x(seq.scope.end, seq, gx, width);
    c.gfx.drawRect(first, y, std::max(1, end - first), h, c.p.yellow);
}

void piano(const Canvas& c, const SequencerView& seq) {
    const auto& p = c.p;
    constexpr int gx = 24, width = 290;
    const int high = std::clamp(seq.pitch + 5, 11, 127);
    const int cursor_row = high - seq.pitch;
    const int local = seq.step % 16;
    for (int row = 0; row < 12; ++row) {
        const auto name = pitch_label(high - row, true);
        const bool sharp = name.find('#') != std::string::npos;
        const int y = row_y(row);
        c.gfx.fillRect(gx, y, width, row_y(row + 1) - y - 1, sharp ? p.blackKey : p.cellOff);
        c.label(4, y - 1, 19, name, row == cursor_row ? p.peach : sharp ? p.muted : p.text);
    }
    for (int step = 0; step < 16; step += 4)
        c.gfx.fillRect(gx + step * width / 16, 36, 1, 102, p.border);
    c.gfx.drawRect(gx + local * width / 16, row_y(cursor_row), width / 16, 8, p.peach);
    for (const auto& note : seq.notes) {
        const int row = high - note.pitch;
        if (row < 0 || row >= 12) continue;
        const int x = tick_x(note.start, seq, gx, width);
        const int end = tick_x(note.start + note.duration, seq, gx, width);
        if (end <= x && x >= gx + width) continue;
        const bool selected = note.start / LAB_STEP == unsigned(seq.step) && note.pitch == seq.pitch;
        const int y = row_y(row) + 1;
        const int w = std::max(1, end - x);
        c.gfx.fillRect(x, y, w, 6, selected || note.velocity >= 100 ? p.peach : p.cyan);
        if (selected) c.gfx.drawRect(x, y, w, 6, p.text);
    }
    const int top = std::max(0, high - int(seq.scope.high_pitch));
    const int bottom = std::min(12, high - int(seq.scope.low_pitch) + 1);
    const auto steps = steps_in_bar(seq);
    loop_wall(c, gx + steps * width / 16, gx + width, 36, 102, steps);
    if (top < bottom) scope_box(c, seq, gx, width, row_y(top), row_y(bottom) - row_y(top));
    if (const int playing = play_column(seq); playing >= 0)
        c.gfx.fillRect(gx + playing * width / 16, 36, 1, 102, p.mint);
    c.box(4, 140, 312, 12, p.panel, p.border);
    c.label(8, 141, 205, seq.inspector, p.text);
    c.label(215, 141, 97, "u:" + seq.timing, p.yellow, GfxFont::kDinaCompact, Align::Right);
}

void drums(const Canvas& c, const SequencerView& seq) {
    const auto& p = c.p;
    constexpr int gx = 36, cw = 17;
    const auto steps = steps_in_bar(seq);
    std::array<bool, 16> accent{};
    std::array<std::array<bool, 16>, 8> hits{};
    for (const auto& note : seq.notes) {
        if (note.start < seq.first_tick || note.start >= seq.first_tick + LAB_BAR) continue;
        const auto step = (note.start - seq.first_tick) / LAB_STEP;
        accent[step] |= note.velocity >= 100;
        for (int i = 0; i < 8 && i + seq.lane_first < seq.lane_count; ++i)
            if (seq.drums[i].pitch == note.pitch) hits[i][step] = true;
    }
    c.label(4, 37, 28, "ACC", p.muted);
    for (int s = 0; s < steps; ++s)
        c.gfx.fillRect(gx + s * cw + 6, 39, 4, 4, accent[s] ? p.peach : p.border);
    for (int i = 0; i < 8 && i + seq.lane_first < seq.lane_count; ++i) {
        const int y = 49 + i * 25 / 2;
        const auto& lane = seq.drums[i];
        const bool selected = i + seq.lane_first == seq.lane;
        c.label(4, y, lane.muted ? 24 : 30, lane.name, selected ? p.peach : p.text);
        if (lane.muted) c.label(28, y, 6, "M", p.red);
        for (int s = 0; s < steps; ++s) {
            const int x = gx + s * cw;
            const bool hit = hits[i][s];
            c.gfx.fillRect(x, y, cw - 2, 10, hit ? (lane.muted ? p.peachDim : p.peach) : p.cellOff);
            if (hit) c.gfx.fillRect(x + 6, y + 4, 3, 2, p.bg);
            if (selected && s == seq.step % 16) c.gfx.drawRect(x, y, cw - 2, 10, p.text);
            if (s == play_column(seq)) c.gfx.fillRect(x, y + 9, cw - 2, 2, p.mint);
        }
    }
    loop_wall(c, gx + steps * cw, gx + 16 * cw, 37, 113, steps, true);
    scope_box(c, seq, gx, 16 * cw, 49, 100);
    c.gfx.fillRect(314, 49, 3, 100, p.border);
    const int count = std::max(8, seq.lane_count);
    c.gfx.fillRect(314, 49 + 100 * seq.lane_first / count, 3, 800 / count, p.peach);
}

void mono(const Canvas& c, const SequencerView& seq) {
    const auto& p = c.p;
    constexpr int gx = 6, cw = 19;
    const int steps = steps_in_bar(seq);
    std::array<const model::TrackNote*, 16> notes{};
    for (const auto& note : seq.notes) {
        if (note.start < seq.first_tick || note.start >= seq.first_tick + LAB_BAR) continue;
        const auto step = (note.start - seq.first_tick) / LAB_STEP;
        if (!notes[step] || (step == unsigned(seq.step % 16) && note.pitch == seq.pitch)) notes[step] = &note;
    }
    for (int s = 0; s < steps; ++s) {
        const int x = gx + s * cw;
        const auto* note = notes[s];
        const bool selected = s == seq.step % 16;
        const bool accent = note && note->velocity >= 100;
        const bool slide = note && note->duration > LAB_STEP && s + 1 < steps &&
            (!notes[s + 1] || note->start + note->duration > notes[s + 1]->start);
        c.box(x, 37, cw - 1, 82, selected ? p.peachDim : p.card, selected ? p.text : p.border);
        c.label(x, 39, cw - 1, (s < 9 ? "0" : "") + std::to_string(s + 1), p.muted, GfxFont::kDinaCompact, Align::Center);
        if (note) c.label(x, 54, cw - 1, pitch_label(note->pitch), p.text, GfxFont::kDinaCompact, Align::Center);
        else c.gfx.fillRect(x + 8, 59, 2, 2, p.muted);
        if (accent) c.gfx.fillRect(x + 5, 72, 7, 6, p.peach);
        if (slide) c.gfx.fillRect(x + 3, 86, 12, 3, p.cyan);
        c.label(x, 97, cw - 1, slide ? "SLD" : accent ? "ACC" : "", slide ? p.cyan : p.peach,
                GfxFont::kDinaCompact, Align::Center);
        if (s == play_column(seq)) c.gfx.fillRect(x + 1, 116, cw - 3, 2, p.mint);
    }
    loop_wall(c, gx + steps * cw, gx + 16 * cw, 37, 82, steps);
    scope_box(c, seq, gx, cw * 16, 37, 82);
    const IGfxColor colors[]{p.peach, p.cyan, p.cyan, p.mint};
    for (int i = 0; i < 4; ++i) {
        const auto& control = seq.controls[i];
        const int x = 6 + 78 * i;
        const auto value = std::clamp(control.value, 0.f, 1.f);
        c.box(x, 124, 74, 26, p.card, p.border);
        c.label(x + 5, 125, 35, control.name, p.text, GfxFont::kDinaBold);
        if (!control.name.empty()) c.label(x + 40, 125, 29, std::to_string(int(value * 100 + .5f)) + "%",
                                           colors[i], GfxFont::kDinaRegular, Align::Right);
        c.gfx.fillRect(x + 5, 141, 64, 5, p.bg);
        c.gfx.fillRect(x + 5, 141, int(value * 64), 5, colors[i]);
    }
}

void fallback(const Canvas& c, const TrackView& v) {
    for (size_t row = 0; row < v.rows.size(); ++row)
        c.label(7, 36 + int(row) * 15, 306, v.rows[row], row == 0 || row == 2 ? c.p.text : c.p.muted);
    c.label(7, 143, 306, v.confirmation ? "ESC CANCEL                 ENTER DO IT" : v.status, c.p.text);
}
}

void draw_tracks(IGfx& gfx, const TrackView& v, bool dark) {
    const Canvas c{gfx, dark ? dark_palette : light_palette};
    const auto top = v.confirmation ? Layer::Normal : layer(v);
    const int ribbon = v.screen <= Screen::Play ? int(v.screen) : -1;
    gfx.clear(c.p.bg);
    header(c, v, top, ribbon);
    context(c, v, top, ribbon);
    if (v.body_ready && v.screen == Screen::Seq) {
        if (v.mode == model::SeqViewMode::Drum) drums(c, v.seq);
        else if (v.mode == model::SeqViewMode::Mono) mono(c, v.seq);
        else piano(c, v.seq);
    } else fallback(c, v);
    softkeys(c, v, top);
}
}
