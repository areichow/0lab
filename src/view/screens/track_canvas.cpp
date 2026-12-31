// SPDX-License-Identifier: MIT
#include "track_canvas.h"
#include "splash_canvas.h"
#include "display.h"
#include "track_view.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string_view>

namespace screen {
namespace {
using namespace viewmodel;
using model::Screen;

struct Palette {
    IGfxColor bg, panel, card, cellOff, border, borderStrong, text, muted;
    IGfxColor peach, peachDim, cyan, cyanDim, mint, mintDim, purple, purpleDim;
    IGfxColor yellow, yellowDim, red, redDim, tool, toolDim;
    IGfxColor paramGate, paramGateDim, paramVel, paramVelDim;
    IGfxColor paramMicro, paramMicroDim, paramProb, paramProbDim, paramPitch, paramPitchDim;
    IGfxColor blackKey, white, filesScrollbar;
};

constexpr Palette make_palette(const model::ThemeColors& t) {
    return {
        IGfxColor(t.bg), IGfxColor(t.panel), IGfxColor(t.card), IGfxColor(t.cell_off),
        IGfxColor(t.border), IGfxColor(t.border_strong), IGfxColor(t.text), IGfxColor(t.muted),
        IGfxColor(t.peach), IGfxColor(t.peach_dim), IGfxColor(t.cyan), IGfxColor(t.cyan_dim),
        IGfxColor(t.mint), IGfxColor(t.mint_dim), IGfxColor(t.purple), IGfxColor(t.purple_dim),
        IGfxColor(t.yellow), IGfxColor(t.yellow_dim), IGfxColor(t.red), IGfxColor(t.red_dim),
        IGfxColor(t.tool), IGfxColor(t.tool_dim),
        IGfxColor(t.param_gate), IGfxColor(t.param_gate_dim),
        IGfxColor(t.param_vel), IGfxColor(t.param_vel_dim),
        IGfxColor(t.param_micro), IGfxColor(t.param_micro_dim),
        IGfxColor(t.param_prob), IGfxColor(t.param_prob_dim),
        IGfxColor(t.param_pitch), IGfxColor(t.param_pitch_dim),
        IGfxColor(t.black_key), IGfxColor(t.white), IGfxColor(t.files_scrollbar)
    };
}

constexpr IGfxColor lerp_color(IGfxColor a, IGfxColor b, int num, int den) {
    if (den <= 0 || num <= 0) return a;
    if (num >= den) return b;
    const auto ca = a.color24(), cb = b.color24();
    const auto ch = [&](int shift) -> uint32_t {
        const int av = int((ca >> shift) & 0xff);
        const int bv = int((cb >> shift) & 0xff);
        return uint32_t(av + (bv - av) * num / den);
    };
    return (ch(16) << 16) | (ch(8) << 8) | ch(0);
}

bool contains_icase(std::string_view hay, std::string_view needle) {
    if (needle.empty() || hay.size() < needle.size()) return false;
    const auto lower = [](unsigned char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; };
    for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        bool ok = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (lower(hay[i + j]) != lower(needle[j])) { ok = false; break; }
        }
        if (ok) return true;
    }
    return false;
}

bool param_role_colors(const Palette& p, std::string_view name, IGfxColor& fg, IGfxColor& bg) {
    if (contains_icase(name, "gate")) { fg = p.paramGate; bg = p.paramGateDim; return true; }
    if (contains_icase(name, "vel")) { fg = p.paramVel; bg = p.paramVelDim; return true; }
    if (contains_icase(name, "micro") || contains_icase(name, "timing")) { fg = p.paramMicro; bg = p.paramMicroDim; return true; }
    if (contains_icase(name, "prob") || contains_icase(name, "chance")) { fg = p.paramProb; bg = p.paramProbDim; return true; }
    if (contains_icase(name, "pitch")) { fg = p.paramPitch; bg = p.paramPitchDim; return true; }
    if (contains_icase(name, "slide")) { fg = p.cyan; bg = p.cyanDim; return true; }
    return false;
}

enum class Align { Left, Center, Right };
enum class Layer { Normal, Time, Play, Shift, Alt, Go, Scope };

constexpr IGfxColor focus_outline(IGfxColor accent) {
    const auto rgb = accent.color24();
    const auto shade = [rgb](int shift) { return ((rgb >> shift) & 0xff) * 3 / 4; };
    return (shade(16) << 16) | (shade(8) << 8) | shade(0);
}

constexpr IGfxColor engine_accent(const Palette& p, bool drum) {
    return drum ? p.peach : p.cyan;
}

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
        badge(x, y, width, value, fill, ink, ink);
    }
    void badge(int x, int y, int width, std::string_view value, IGfxColor fill, IGfxColor ink,
               IGfxColor border) const {
        box(x, y, width, 12, fill, border);
        label(x + 1, y + 1, width - 2, value, ink, GfxFont::kDinaCompact, Align::Center);
    }
    void parameter(int x, int y, int w, std::string_view text, IGfxColor ink, Align align) const {
        if (text != "µ timing") { label(x, y, w, text, ink, GfxFont::kDinaCompact, align); return; }
        // The compact face has ASCII glyphs only. Draw a lowercase mu with a descender.
        gfx.setFont(GfxFont::kDinaCompact);
        if (align == Align::Right) x += w - gfx.textWidth("M timing");
        gfx.fillRect(x + 1, y + 3, 1, 7, ink);
        gfx.fillRect(x + 2, y + 7, 3, 1, ink);
        gfx.fillRect(x + 4, y + 3, 1, 5, ink);
        label(x + gfx.textWidth("M"), y, w, " timing", ink);
    }
    void mu_glyph(int x, int y, IGfxColor ink) const {
        gfx.fillRect(x + 1, y + 4, 1, 8, ink);
        gfx.fillRect(x + 4, y + 4, 1, 6, ink);
        gfx.fillRect(x + 2, y + 8, 2, 1, ink);
        gfx.drawPixel(x + 2, y + 9, ink);
    }
    void eighth_note(int x, int y, IGfxColor ink) const {
        gfx.fillRect(x + 3, y + 3, 1, 6, ink);
        gfx.drawPixel(x + 4, y + 4, ink);
        gfx.fillRect(x + 5, y + 5, 1, 3, ink);
        gfx.fillRect(x + 1, y + 8, 3, 2, ink);
    }
    void seq_param_pill(int label_x, int box_x, int box_w, int y, std::string_view name,
                        std::string_view value, IGfxColor fg, IGfxColor bg,
                        bool active, bool strip_focused) const {
        constexpr int h = 12;
        const auto label_ink = active && strip_focused ? p.text : p.muted;
        if (name == "\xc2\xb5") mu_glyph(label_x, y, label_ink);
        else if (name == "\xe2\x99\xaa") eighth_note(label_x, y, label_ink);
        else label(label_x, y + 1, box_x - label_x, name, label_ink);

        if (active) {
            gfx.fillRect(label_x, y, box_x + box_w - label_x, 1, fg);
            gfx.fillRect(box_x, y + 1, box_w, h - 1, bg);
            const int rx = box_x + box_w - 1;
            for (int dy = 0; dy < h; ++dy) {
                const auto col = dy <= 2 ? fg : lerp_color(fg, bg, dy - 2, h - 3);
                gfx.drawPixel(rx, y + dy, col);
            }
        } else {
            gfx.fillRect(box_x, y, box_w, h, bg);
        }
        label(box_x + 1, y + 1, box_w - 2, value, fg, GfxFont::kDinaCompact, Align::Center);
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
    void empty_set(int x, int y, IGfxColor ink) const {
        // Crisp 6x7 pixel slashed-circle glyph for silent-Continue warning (»∅).
        gfx.fillRect(x + 1, y, 4, 1, ink);
        gfx.fillRect(x + 1, y + 6, 4, 1, ink);
        gfx.fillRect(x, y + 1, 1, 5, ink);
        gfx.fillRect(x + 5, y + 1, 1, 5, ink);
        gfx.setTextColor(ink);
        gfx.drawLine(x, y + 6, x + 5, y);
    }
};

Layer layer(const TrackView& v) {
    if (v.alt != app::AltMode::Off) return Layer::Alt;
    if (v.shift) return Layer::Shift;
    if (v.go) return Layer::Go;
    if (v.time_drawer || v.screen == Screen::TimeDrawer) return Layer::Time;
    if (v.play_drawer) return Layer::Play;
    if (v.scope != app::Scope::None) return Layer::Scope;
    return Layer::Normal;
}

constexpr std::string_view screen_names[]{"PAT", "SEQ", "AUTO", "ENG", "FX", "PLAY", "TRACKS", "MIXER", "SONG",
                                           "TIME", "FILES", "SETUP"};
using Keys = std::array<std::string_view, 5>;
constexpr Keys base_keys[] = {
    {"4 NEW","5 DUP","6 H/D","7 CHN","8 TLS"},
    {"MODE","QUANT","PARAM","FOLLOW","TOOLS"},
    {"4 PRM","5 WRT","6 RSM","7 FLW","8 CC"},
    {"4 PLG","5 VCE","6 RTE","7 SMP","8 RTE"},
    {"","","","",""},
    {"SCALE","ROOT","HOLD","VELOCITY","MACROS"},
    {"4 +ADD","5 DUP","6 MUT","7 SLO","8 ORD"},
    {"4 MUT","5 SLO","6 PAN","7 ALL","8 WAV"},
    {"4 +SCT","5 ASN","6 MOD","7 LOP","8 WAV"},
    {"4 TAP","5 MTR","6 CNT","7 QNT","8 MODE"},
    {"LOAD","SAVE","RENAME","DUPE","ALL"},
    {"LOG","AUDIO","SCN MIDI","SAVE","RESET"}
};

void header(const Canvas& c, const TrackView& v, Layer top, int ribbon) {
    const auto& p = c.p;
    c.gfx.fillRect(0, 0, 320, 18, p.panel);
    c.gfx.fillRect(0, 17, 320, 1, p.border);
    const auto stripe = ribbon < 0 || v.type == model::TrackType::Plugin ? p.mint :
        v.type == model::TrackType::Audio ? p.yellow :
        v.type == model::TrackType::Midi ? p.purple : v.mode != model::SeqViewMode::Poly ? p.peach : p.cyan;
    c.gfx.fillRect(0, 2, 3, 14, stripe);
    const std::string_view title = ribbon < 0 ? screen_names[int(v.screen)] : std::string_view(v.track_label);
    c.label(5, 2, v.dirty ? 63 : 70, title, p.text, GfxFont::kDinaBold);
    if (v.dirty) c.label(68, 3, 7, "*", p.peach);
    // Global stereo master meter in the former 6-pip ribbon footprint (x=76..117, y=3..14, 42x12).
    const bool clip_latched = v.master_meter.clip_latched;
    c.box(76, 3, 42, 12, p.bg, clip_latched ? p.red : p.border);
    const auto draw_header_bar = [&](int y, float peak) {
        if (peak <= 1e-4f) return;
        const float norm = std::clamp(std::sqrt(peak), 0.0f, 1.0f);
        const int w = int(std::lround(38.0f * norm));
        if (w > 0) {
            const auto col = (clip_latched || peak >= 0.98f) ? p.red
                : peak >= 0.7f ? p.yellow : p.mint;
            c.gfx.fillRect(78, y, w, 3, col);
        }
    };
    draw_header_bar(5, v.master_meter.left);
    draw_header_bar(10, v.master_meter.right);
    if (top == Layer::Shift) c.badge(121, 3, 38, "SHIFT", p.purpleDim, p.purple);
    else if (top == Layer::Alt) c.badge(121, 3, 44, v.alt == app::AltMode::Locked ? "PERFLCK" : "PERF", p.mintDim, p.mint);
    else if (top == Layer::Go && v.go) c.badge(121, 3, 44, "GO:" + v.go_buffer + "_", p.yellowDim, p.yellow);
    else if (top == Layer::Scope) {
        constexpr std::string_view scopes[]{"", "V:BEAT", "V:BAR", "V:PAT"};
        c.badge(121, 3, 42, scopes[int(v.scope)], p.peachDim, p.peach);
    } else if (v.engine.valid && !v.engine.notice.empty()) {
        c.label(121, 4, v.taking || v.overdub || v.count_beats ? 44 : 82, v.engine.notice, p.peach);
    } else if (!v.engine.patch.empty() && !v.taking && !v.overdub && !v.count_beats) {
        c.label(121, 4, 84, v.engine.info, p.muted);
    } else if (ribbon < 0) {
        c.box(121, 3, 42, 12, p.card, p.border);
        c.label(122, 4, 40, "GLOBAL", p.mint, GfxFont::kDinaCompact, Align::Center);
    }
    if (v.count_beats) {
        const std::string mode = v.taking ? "TAKE " : v.overdub ? "DUB " : "CNT ";
        c.badge(166, 3, 38, mode + std::to_string(v.count_beats), p.redDim, p.red);
    } else if (v.taking || v.overdub) {
        const auto ink = v.taking ? p.white : p.red;
        c.box(166, 3, 38, 12, v.taking ? p.red : p.redDim, p.red);
        c.gfx.fillRect(171, 7, 4, 4, ink);
        c.label(179, 4, 22, v.taking ? "TAK" : "DUB", ink);
    }
    c.box(205, 2, 60, 14, p.card, p.border);
    const auto ink = v.playing ? p.mint : p.muted;
    c.label(208, 4, 18, v.song ? "SNG" : "PAT", ink);
    if (v.playing) c.play(228, 6, ink);
    else c.gfx.fillRect(228, 7, 5, 5, ink);
    c.label(236, 4, 26, std::to_string(v.bpm), ink);
    if (v.recording_master) c.badge(266, 3, 21, "REC", p.redDim, p.red);
    if (v.battery.present && v.battery.percent >= 0) {
        if (v.battery.low) {
            c.badge(288, 3, 31, std::to_string(v.battery.percent) + "%!", p.red, p.white, p.red);
        } else if (v.battery.charging) {
            const std::string text = v.battery.percent >= 100
                ? "100%"
                : ("+" + std::to_string(v.battery.percent) + "%");
            c.badge(288, 3, 31, text, p.mintDim, p.mint);
        } else {
            const bool warn_soon = v.battery.percent <= 25;
            c.badge(288, 3, 31, std::to_string(v.battery.percent) + "%",
                    warn_soon ? p.yellowDim : p.card,
                    warn_soon ? p.yellow : p.text,
                    warn_soon ? p.yellow : p.borderStrong);
        }
    }
}

void cpu_readout(const Canvas& c, int x, int y, const std::array<int32_t, 4>& cores) {
    const auto& p = c.p;
    c.box(x, y, 114, 12, p.card, p.border);
    c.label(x + 3, y + 1, 24, "CPU%", p.muted);
    for (size_t i = 0; i < cores.size(); ++i) {
        const auto core = cores[i];
        c.label(x + 28 + int(i) * 21, y + 1, 18, core < 0 ? "--" : std::to_string(core),
                core < 0 ? p.muted : p.text, GfxFont::kDinaCompact, Align::Right);
    }
}

void context(const Canvas& c, const TrackView& v, Layer top, int ribbon) {
    const auto& p = c.p;
    c.gfx.fillRect(0, 33, 320, 1, p.border);
    if (top == Layer::Go) {
        constexpr std::string_view names[]{"P:PAT","Q:SEQ","A:AUT","E:ENG","R:FX","L:PLY"};
        constexpr std::string_view global[]{"T:TRK","I:MXR","S:SNG","W:TIME","O:FILE","U:SET"};
        const auto& places = v.go && v.global_places ? global : names;
        const int focus = ribbon;
        for (int i = 0; i < 6; ++i)
            c.badge(4 + 52 * i, 20, 48, places[i], i == focus ? p.yellowDim : p.card,
                    i == focus ? p.yellow : p.borderStrong);
        return;
    }
    if (v.tracks.visible) {
        const auto& tv = v.tracks;
        const auto outline = focus_outline(p.mint);
        const std::array<std::string, 6> labels{
            "ALL" + std::to_string(tv.total_tracks), "DRM", "SYN", "PLG", "MID", "AUD"
        };
        c.box(3, 19, 139, 14, p.bg, tv.filter_focus ? outline : p.border);
        int fx = 5;
        for (int i = 0; i < 6; ++i) {
            const int w = i == 0 ? 30 : 20;
            const bool active = int(tv.filter) == i;
            const auto bdr = active ? (tv.filter_focus ? outline : p.peach) : p.border;
            c.box(fx, 20, w, 12, active ? p.peachDim : p.card, bdr);
            c.label(fx, 21, w, labels[i], active ? p.peach : p.muted, GfxFont::kDinaCompact, Align::Center);
            fx += w + 1;
        }
        c.label(144, 21, 68, tv.asset_summary, p.mint);
        if (!v.property.empty()) {
            const bool warn = v.property.back() == '!';
            const bool disabled = v.property.size() >= 2 && v.property.substr(v.property.size() - 2) == "--";
            c.badge(214, 20, 44, v.property,
                    warn ? p.yellowDim : disabled ? p.card : p.cyanDim,
                    warn ? p.yellow : disabled ? p.muted : p.cyan,
                    warn ? p.yellow : disabled ? p.border : p.cyan);
        }
        if (!v.pager.empty()) {
            c.box(261, 20, 55, 12, p.card, p.border);
            c.label(262, 21, 53, v.pager, p.text, GfxFont::kDinaCompact, Align::Center);
        }
        return;
    }
    if (v.mixer.visible) {
        const auto& mv = v.mixer;
        const auto outline = focus_outline(p.mint);
        static constexpr std::string_view bank_labels[]{"[01-08]", "[09-16]", "[17-24]", "[25-32]"};
        const auto bank_text = bank_labels[std::clamp(mv.bank, 0, 3)];
        c.badge(3, 20, 45, bank_text, p.mintDim, p.mint);

        c.box(50, 19, 126, 14, mv.master_focus ? p.mintDim : p.card, mv.master_focus ? outline : p.border);
        char db_buf[16];
        if (mv.master_peak > 1e-4f) {
            const float db = std::clamp(20.0f * std::log10(mv.master_peak), -60.0f, 12.0f);
            std::snprintf(db_buf, sizeof db_buf, "P%+.1f", double(db));
        } else {
            std::snprintf(db_buf, sizeof db_buf, "P-inf");
        }
        char master_buf[24];
        std::snprintf(master_buf, sizeof master_buf, "%+ddB %s", mv.master_level, db_buf);
        const auto db_ink = mv.master_peak >= 0.98f ? p.red : (mv.master_focus ? p.mint : p.text);
        c.label(52, 21, 72, master_buf, db_ink);

        const auto draw_mini_meter = [&](int y, float peak) {
            c.gfx.fillRect(125, y, 10, 3, p.bg);
            const float norm = peak <= 0.0f ? 0.0f : std::clamp(std::sqrt(peak), 0.0f, 1.0f);
            const int w = int(std::lround(10.0f * norm));
            if (w > 0) {
                const auto col = peak >= 0.98f ? p.red : peak >= 0.7f ? p.yellow : p.mint;
                c.gfx.fillRect(125, y, w, 3, col);
            }
        };
        draw_mini_meter(22, mv.master_left);
        draw_mini_meter(27, mv.master_right);

        const std::string clip_str = "CL:" + std::to_string(mv.clip_count);
        const auto clip_ink = mv.clip_count > 0 ? p.red : (mv.master_focus ? p.mint : p.muted);
        c.label(137, 21, 38, clip_str, clip_ink, GfxFont::kDinaCompact, Align::Right);

        if (mv.recording_wav) {
            char wav_buf[16];
            const unsigned mins = mv.wav_seconds / 60u;
            const unsigned secs = mv.wav_seconds % 60u;
            std::snprintf(wav_buf, sizeof wav_buf, "W%02u:%02u", mins % 100u, secs);
            c.box(178, 20, 50, 12, p.redDim, p.red);
            c.gfx.fillRect(181, 24, 4, 4, p.red);
            c.label(187, 21, 40, wav_buf, p.red);
        } else {
            c.box(178, 20, 50, 12, p.card, p.border);
            c.label(179, 21, 48, "WAV --", p.muted, GfxFont::kDinaCompact, Align::Center);
        }

        const auto prop_bg = mv.pan_focus ? p.cyanDim : p.peachDim;
        const auto prop_ink = mv.pan_focus ? p.cyan : p.peach;
        c.badge(230, 20, 48, v.property, prop_bg, prop_ink,
                !mv.master_focus ? focus_outline(prop_ink) : prop_ink);

        c.box(280, 20, 37, 12, p.card, p.border);
        c.label(281, 21, 35, "B" + std::to_string(mv.bank + 1) + "/" + std::to_string(mv.banks),
                p.text, GfxFont::kDinaCompact, Align::Center);
        return;
    }
    if (v.song_matrix.visible) {
        const auto& sv = v.song_matrix;
        c.badge(3, 20, 48, sv.song_mode ? "MOD:SNG" : "MOD:PAT",
                sv.song_mode ? p.yellowDim : p.card,
                sv.song_mode ? p.yellow : p.muted,
                sv.song_mode ? p.yellow : p.border);
        c.badge(53, 20, 46, sv.loop ? "LOP:ON" : "LOP:OFF",
                sv.loop ? p.mintDim : p.card,
                sv.loop ? p.mint : p.muted,
                sv.loop ? p.mint : p.border);
        const std::string sec_str = sv.total_sections > 0
            ? ("SEC " + std::to_string(sv.selected_section + 1) + "/" + std::to_string(sv.total_sections))
            : "SEC 0/0";
        c.label(101, 21, 62, sec_str, sv.header_focus ? p.peach : p.text, GfxFont::kDinaCompact, Align::Center);
        const bool warn_prop = !sv.header_focus && !v.property.empty() && v.property.back() == '!';
        const auto prop_bg = sv.header_focus ? p.peachDim : warn_prop ? p.yellowDim : p.cyanDim;
        const auto prop_ink = sv.header_focus ? p.peach : warn_prop ? p.yellow : p.cyan;
        c.badge(165, 20, 68, v.property, prop_bg, prop_ink, focus_outline(prop_ink));
        c.box(235, 20, 82, 12, p.card, p.border);
        c.label(236, 21, 80, v.pager, p.text, GfxFont::kDinaCompact, Align::Center);
        return;
    }
    if (v.routing.visible) {
        c.label(6, 21, 249, v.routing.notice.empty() ? v.routing.summary : v.routing.notice,
            v.routing.notice.empty() ? p.purple : p.peach);
        c.label(262, 21, 53, v.pager, p.text, GfxFont::kDinaCompact, Align::Center);
        return;
    }
    if (v.macros.focus >= 0) {
        c.label(6, 21, 248, v.status.empty() ? v.macros.route : v.status, v.status.empty() ? p.text : p.peach);
        c.badge(260, 20, 56, v.pager, p.card, p.borderStrong);
        return;
    }
    if (v.fx.visible && !v.fx.routing_only) {
        c.label(5, 21, 14, "IN", p.muted);
        for (int i = 0; i < int(v.fx.slots.size()); ++i) {
            const int x = 32 + i * 51;
            const auto& slot = v.fx.slots[i];
            const bool selected = i == v.fx.selected;
            const auto ink = selected ? p.peach : slot.active ? p.mint : p.muted;
            c.label(x - 12, 21, 8, ">", p.muted);
            c.badge(x, 20, 37, std::to_string(i + 1) + ":" + slot.signal, selected ? p.peachDim : p.card, ink);
        }
        c.label(227, 21, 8, ">", p.muted);
        c.label(237, 21, 21, "MIX", p.muted);
        c.badge(261, 20, 55, v.pager, p.card, p.borderStrong);
        return;
    }
    if (v.patch_manager.visible) {
        c.label(5, 21, 310, "PATCH MANAGER", p.cyan);
        return;
    }
    if (v.eng_browser.visible) {
        const auto& eb = v.eng_browser;
        c.label(5, 21, 228, eb.breadcrumb, p.cyan);
        c.badge(236, 20, 80, eb.details_expanded ? "TAB COLUMNS" : "TAB DETAILS",
                eb.details_expanded ? p.cyanDim : p.card, p.cyan, focus_outline(p.cyan));
        return;
    }
    if (v.audio_eng.visible) {
        const auto& av = v.audio_eng;
        c.label(5, 21, 118, av.pattern_label, p.yellow);
        c.label(125, 21, 190, av.format_info, av.file_ok ? p.muted : (av.has_file ? p.red : p.muted),
                GfxFont::kDinaCompact, Align::Right);
        return;
    }
    if (v.engine.valid) {
        const auto& engine = v.engine;
        const bool drum = v.mode == model::SeqViewMode::Drum;
        const auto outline = focus_outline(engine_accent(p, drum));
        const auto scope_text = engine.scope_focus ? p.text : p.borderStrong;
        const auto scope_border = engine.scope_focus ? outline : p.borderStrong;
        if (drum) {
            c.label(4, 21, 54, engine.info, p.muted);
            c.label(58, 21, 60, engine.previous_scope, p.muted);
            c.badge(118, 20, 80, engine.scope, engine.scope_focus ? p.peachDim : p.card,
                scope_text, scope_border);
            c.label(199, 21, 60, engine.next_scope, p.muted);
        } else if (v.type == model::TrackType::Plugin) {
            c.label(6, 21, 114, engine.scope, p.text);
            c.box(122, 20, 134, 12, engine.scope_focus ? p.mintDim : p.card,
                engine.scope_focus ? outline : p.border);
            c.label(126, 21, 127, engine.info, engine.scope_focus ? p.mint : p.text);
        } else {
            c.label(4, 21, 64, engine.patch, p.text);
            c.label(69, 21, 54, engine.previous_scope, p.muted);
            c.badge(124, 20, 78, engine.scope, engine.scope_focus ? p.cyanDim : p.card,
                    scope_text, scope_border);
            c.label(204, 21, 54, engine.next_scope, p.muted);
        }
        c.badge(260, 20, 56, v.pager, p.card, p.borderStrong);
        return;
    }
    int x = v.screen == Screen::Seq ? 1 : 4;
    if (v.screen == Screen::Auto) {
        IGfxColor active_fg = p.peach, active_bg = p.peachDim;
        if (v.automation.valid) param_role_colors(p, v.automation.parameters[0].name, active_fg, active_bg);
        const auto outline = focus_outline(active_fg);
        c.box(3, 19, 142, 14, p.card, v.second_pane ? p.border : outline);
        if (!v.automation.valid) c.label(8, 21, 130, "No active lane", p.muted);
        for (size_t i = 0; i < v.automation.parameters.size(); ++i) {
            const auto& param = v.automation.parameters[i];
            if (param.name.empty()) break;
            const int left = 4 + int(i) * 35;
            IGfxColor pfg = p.peach, pbg = p.peachDim;
            const bool matched = param_role_colors(p, param.name, pfg, pbg);
            if (i == 0) c.box(left + 1, 20, 34, 12, pbg, v.second_pane ? p.borderStrong : outline);
            if (param.authored) c.gfx.fillRect(left + 2, 25, 3, 3, pfg);
            c.label(left + (param.authored ? 7 : 2), 21, param.authored ? 28 : 32, param.name,
                i == 0 ? (v.second_pane ? p.muted : (matched ? pfg : p.text)) : (matched ? pfg : p.muted));
        }
        const auto base = int(v.automation.base * 100 + .5f);
        if (v.automation.valid) c.badge(146, 20, 65, "B:" + std::to_string(base) + "%" + (v.automation.override ? " OVR" : ""),
                p.yellowDim, p.yellow);
        x = 211;
    }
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
    const bool notice = (v.screen == Screen::Seq || v.screen == Screen::Pat) && !v.seq_notice.empty();
    if (v.screen == Screen::Seq) {
        const bool parameter = v.seq_focus == viewmodel::SeqFocus::Parameter;
        const bool bar = v.seq_focus == viewmodel::SeqFocus::Bar;
        const bool mono_mode = v.mode == model::SeqViewMode::Mono;
        const int ctx_right = mono_mode ? 174 : 241;
        std::string ctx_text = notice ? v.seq_notice : v.context;
        if (!notice && v.seq.skipped_notes > 0)
            ctx_text += " SKP:" + std::to_string(v.seq.skipped_notes);
        const auto ctx_ink = notice ? p.peach : (v.seq.skipped_notes > 0 ? p.yellow : p.muted);
        c.label(x + 2, 21, std::max(0, ctx_right - (x + 2)), ctx_text, ctx_ink);
        if (mono_mode) {
            c.seq_param_pill(177, 209, 30, 20, "slide",
                             v.seq.slide_text.empty() ? "off" : v.seq.slide_text,
                             p.cyan, p.cyanDim,
                             v.seq.active_prop == model::PropTarget::Slide, parameter);
        }
        c.box(244, 20, 75, 12, bar ? p.cyanDim : p.card, bar ? focus_outline(p.cyan) : p.border);
        c.label(245, 21, v.follow ? 65 : 73, v.pager, bar ? p.cyan : p.text, GfxFont::kDinaCompact, Align::Center);
        if (v.follow) c.queue(311, 24, p.mint);
        return;
    }
    c.label(x, 21, 210 - x, notice ? v.seq_notice : (v.context.empty() ? v.title : v.context),
            notice ? p.peach : p.muted);
    if (!v.property.empty()) {
        const auto label = v.property.size() <= 5 && v.property.rfind("pr:", 0) != 0 ? "[" + v.property + "]" : v.property;
        c.badge(214, 20, 44, label, p.cyanDim, p.cyan);
    }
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
    if (v.files.audition) keys[0] = "STOP";
    const bool help = v.help.visible && v.modal.kind == ModalKind::None;
    const bool midi = !help && v.midi_monitor.visible && v.modal.kind == ModalKind::None;
    std::string midi_type, midi_direction;
    if (help) {
        if (v.help.toc_focus)
            keys = {"TAB BDY", "F/X SEL", "Z/C SEC", "OK OPEN", "ESC CLS"};
        else
            keys = {"TAB TOC", "F/X SCR", "Z/C SEC", "3/9 PG", "ESC CLS"};
    } else if (midi) {
        midi_type = "T:" + v.midi_monitor.type;
        midi_direction = "DIR " + v.midi_monitor.direction;
        keys = {"", "CLEAR", "RESET", midi_type, midi_direction};
    } else if (v.patch_manager.visible) {
        keys = v.patch_manager.keys;
    } else if (v.learn_manager.visible) {
        if (v.learn_manager.led_picker.visible)
            keys = {"AUTO", "PANE", "", "CANCEL", "APPLY"};
        else if (v.learn_manager.source_picker.visible)
            keys = {"", "COL", "", "CANCEL", "SELECT"};
        else
            keys = {"FILTER", "LEARN", "DELETE", "ADD", "FIELD"};
    } else if (v.i2c_devices.visible) {
        keys = {"I2C", "BUS", "SCN", "STP", "MAP"};
    } else if (v.seq_settings.visible) {
        keys = {"", "", "", "SAVE", "DEFAULTS"};
    } else if (v.eng_browser.visible) {
        if (v.eng_browser.details_expanded)
            keys = {"F/X SCR", "TAB COL", "SPC PLY", "OK SEL", "ESC BCK"};
        else
            keys = {"Z PAR", "C CHD", "TAB DTL", "OK SEL", "ESC BCK"};
    } else if (v.audio_eng.visible)
        keys = {"4 ENG", "5 WAV", "6 LOP",
                v.audio_eng.focus == 0 ? "7 RST" : v.audio_eng.focus == 6 ? "7 RND" : "7 BAR",
                "8 FX"};
    else if (v.engine.valid && v.type == model::TrackType::Plugin)
        keys = {"4 PLG", "5 VCE", v.engine.scope_focus ? "6 MAP" : "6 LRN", "7 SMP", "8 INT"};
    else if (v.engine.valid) keys = {v.mode == model::SeqViewMode::Drum ? "4 KIT" : "4 ENG",
        "5 VCE", v.engine.scope_focus ? "6 MAP" : "6 LRN", "7 INT", "8 RTE"};
    else if (v.routing.visible) {
        if (v.screen == model::Screen::Eng) keys = {"4 PRT", "5 CHN", "6 CC#", "7 SNC", "8 RTE"};
        else if (v.type == model::TrackType::Midi) keys = {"4 PRT", "5 CHN", "6 THR", "7 SNC", "8 CC#"};
        else if (v.type == model::TrackType::Drums)
            keys = {"4 PRT", "5 CHN", "6 MAP", "7 SNC", v.routing.drum_map ? "8 IN/OUT" : ""};
        else keys = {"", "5 CHN", "6 MAP", "7 SNC", ""};
    }
    else if (v.macros.focus >= 0) keys = {"4 TGT", "5 LRN", "6 CLR", "7 8EN", "8 DEF"};
    else if (v.fx.visible && !v.fx.routing_only && v.fx.choice < 0 && v.fx.destination < 0)
        keys = {"4 BYP", "5 LOD", "6 MOV", "7 INT", "8 REM"};
    else if (v.tracks.visible && v.tracks.reorder_mode)
        keys = {"4 UP", "5 DN", "6 REN", "7 DEL", "8 DONE"};
    else if (v.song_matrix.visible && v.song_matrix.header_focus)
        keys = {"4 +SCT", "5 REN", "6 MOD", "7 LOP", "8 DEL"};
    std::array<std::string, 5> alt_keys;
    auto fill = p.card, border = p.border, text = p.text;
    if (top == Layer::Go) {
        if (v.go && !v.go_places) keys = {"4 TRK#","5 TRK#","6 TRK#","7 TRK#","8 TRK#"};
        else keys = v.global_places && v.go ? Keys{"4 TRK","5 MXR","6 SNG","7 TIM","8 FIL"} : Keys{"4 PAT","5 SEQ","6 AUT","7 ENG","8 FX"};
        fill = p.yellowDim; border = text = p.yellow;
    } else if (top == Layer::Alt) {
        for (int i = 0; i < 5; ++i) {
            const int key = i + 4;
            const int target = v.pattern_queue ? key : v.mute_bank * 8 + key;
            const bool exists = target <= (v.pattern_queue ? v.pattern_count : v.track_count);
            alt_keys[i] = std::to_string(key) + " " +
                (exists ? (v.pattern_queue ? "P" : "T") + std::to_string(target) : "--");
            keys[i] = alt_keys[i];
        }
        fill = p.mintDim; border = text = p.mint;
    } else if (top == Layer::Shift) {
        keys = {"SCALE","ROOT","CHORD",v.shift_compact ? "COMPACT" : "FULL","VELOCITY"};
        if (v.mode == model::SeqViewMode::Drum) keys[0] = keys[1] = "";
        fill = p.purpleDim; border = text = p.purple;
    } else if (top == Layer::Scope) {
        keys = {"4 QNT","5 CPY","6 DUP","7 ROT","8 CLR"};
        fill = p.peachDim; border = text = p.peach;
    } else if (top == Layer::Time) {
        keys = base_keys[int(Screen::TimeDrawer)];
        fill = p.cyanDim; border = text = p.cyan;
    } else if (top == Layer::Play) {
        keys = base_keys[int(Screen::Play)];
        if (v.keyboard.drums) keys[0] = keys[1] = "";
        fill = p.cyanDim; border = text = p.cyan;
    }
    c.gfx.fillRect(0, 154, 320, 16, p.panel);
    c.gfx.fillRect(0, 154, 320, 1, p.border);
    c.box(1, 156, 18, 12, p.card, p.border);
    const bool page_keys = !v.input_overlay && v.modal.kind == ModalKind::None &&
        (!v.time_drawer || v.go || top == Layer::Alt);
    const bool play_back = !v.keyboard.drums && v.keyboard.octave > 0;
    const bool play_forward = !v.keyboard.drums && v.keyboard.octave < model::KeyboardSettings::max_octave;
    const bool back = help ? v.help.page_back : midi ? v.midi_monitor.back : page_keys && top != Layer::Alt && (v.go || (v.play_drawer ? play_back : v.page_back));
    const bool forward = help ? v.help.page_forward : midi ? v.midi_monitor.forward : page_keys && (v.go || top == Layer::Alt || (v.play_drawer ? play_forward : v.page_forward));
    c.label(1, 157, 18, "<3", back ? p.peach : p.muted, GfxFont::kDinaCompact, Align::Center);
    for (int i = 0; i < 5; ++i) {
        const int x = 21 + i * 57;
        if (midi && i == 0) {
            const bool paused = v.midi_monitor.paused;
            const auto ink = paused ? p.yellow : p.mint;
            c.box(x, 156, 55, 12, paused ? p.yellowDim : p.mintDim, ink);
            if (paused) {
                for (int col = 0; col < 4; ++col)
                    c.gfx.fillRect(x + 26 + col, 158 + col, 1, 8 - 2 * col, ink);
            } else {
                c.gfx.fillRect(x + 24, 158, 2, 8, ink);
                c.gfx.fillRect(x + 28, 158, 2, 8, ink);
            }
            continue;
        }
        const bool play = top == Layer::Play;
        const bool mixer_active = v.mixer.visible && top == Layer::Normal &&
            ((i == 2 && v.mixer.pan_focus) || (i == 4 && v.mixer.recording_wav));
        const bool active = ((keys[i] == "7 FLW" || keys[i] == "FOLLOW") && v.follow) || mixer_active ||
            (v.i2c_devices.visible && i == 0 && v.i2c_devices.enabled) ||
            (top == Layer::Shift && i == 2 && v.chord_stack) ||
            (play && ((i == 2 && v.keyboard.latch) || (i == 4 && !v.keyboard.meters)));
        c.box(x, 156, 55, 12, active ? p.cyanDim : fill, active ? p.cyan : border);
        c.label(x, 157, 55, keys[i], active ? p.cyan : text, GfxFont::kDinaCompact, Align::Center);
    }
    c.box(306, 156, 13, 12, p.card, p.border);
    c.label(306, 157, 13, top == Layer::Alt ? "9" : "9>", forward ? p.peach : p.muted,
            GfxFont::kDinaCompact, Align::Center);
}

void play_panel(const Canvas& c, const PlayView& play) {
    const auto& p = c.p;
    const bool scale_focus = play.focus == PlayFocus::ScaleRoot;
    const bool velocity_focus = play.focus == PlayFocus::Velocity;
    c.box(2, 34, 316, 119, p.panel, p.cyan);
    c.label(8, 39, 34, "PLAY", p.cyan, GfxFont::kDinaBold);
    const auto scale = play.drums ? play.scale : play.root + " " + play.scale;
    c.box(43, 37, 96, 12, scale_focus ? p.cyanDim : p.card, scale_focus ? focus_outline(p.cyan) : p.border);
    c.label(47, 38, 90, scale, scale_focus ? p.cyan : p.text);
    c.box(142, 37, 48, 12, velocity_focus ? p.cyanDim : p.card, velocity_focus ? focus_outline(p.cyan) : p.border);
    c.label(142, 38, 48, "VEL " + std::to_string(play.velocity), velocity_focus ? p.cyan : p.text,
            GfxFont::kDinaCompact, Align::Center);
    if (!play.drums) {
        auto chord = play.chord;
        if (chord.size() > 12) chord = chord.substr(0, chord.rfind(' ', 10)) + " +";
        c.label(192, 38, 66, chord, p.peach, GfxFont::kDinaCompact);
        c.badge(260, 37, 54, "OCT " + std::to_string(play.octave), p.card, p.borderStrong);
    }
    if (play.meters) {
        const IGfxColor colors[]{p.peach, p.cyan, p.cyan, p.mint, p.cyan, p.purple, p.peach, p.mint};
        for (int i = 0; i < int(play.levels.size()); ++i) {
            const int x = 6 + i * 39;
            const float level = play.levels[i];
            c.box(x, 53, 36, 20, p.card, p.border);
            c.label(x + 4, 55, 28, "M" + std::to_string(i + 1), p.muted);
            c.gfx.fillRect(x + 4, 65, 28, 4, p.bg);
            if (level > 0.f) c.gfx.fillRect(x + 4, 65, std::lround(28 * std::min(level, 1.f)), 4, colors[i]);
            else if (level < 0.f) c.label(x + 23, 55, 8, "-", p.muted);
        }
    } else if (!play.chord.empty()) {
        c.label(8, 58, 304, play.chord, p.peach, GfxFont::kDinaBold);
    }

    c.gfx.drawRect(4, 75, 312, 76, play.focus == PlayFocus::Keys ? focus_outline(p.cyan) : p.border);
    for (int i = 0; i < int(model::musical_keys.size()); ++i) {
        const auto key = model::musical_keys[i];
        if (play.drums && key.lane() < 0) continue;
        const auto& card = play.keys[i];
        if (card.gap && !card.active) continue;
        const bool lower = !key.upper;
        const int x = play.drums ? 5 + key.column * 39 : 6 + key.column * 31;
        const int y = lower ? 114 : 77;
        const int w = play.drums ? 37 : 29, h = 35;
        const auto active = lower ? p.peach : p.cyan;
        c.box(x, y, w, h, card.active ? (lower ? p.peachDim : p.cyanDim) :
              card.root ? p.mintDim : card.available ? p.card : p.bg,
              card.active ? active : card.root ? p.mint : p.border);
        const char letter = key.letter - 'a' + 'A';
        if (!play.drums) {
            if (!card.available && !card.active) continue;
            c.label(x, y + 5, w, card.label, card.active ? active : card.root ? p.mint : p.text,
                    GfxFont::kDinaBold, Align::Center);
        } else {
            const bool assigned = card.available || card.active;
            const auto name = assigned ? std::string_view(card.label) : std::string_view("-");
            const auto ink = card.muted ? p.red : assigned ? p.text : p.muted;
            if (name.size() <= 6) {
                c.label(x, y + 5, w, name, ink, GfxFont::kDinaCompact, Align::Center);
            } else {
                const auto space = name.find(' ');
                const bool wrap = space <= 6 && name.size() - space - 1 <= 6;
                const auto split = wrap ? space : (name.size() + 1) / 2;
                c.label(x, y + 1, w, name.substr(0, split), ink, GfxFont::kDinaCompact, Align::Center);
                c.label(x, y + 11, w, name.substr(split + wrap), ink, GfxFont::kDinaCompact, Align::Center);
            }
        }
        c.label(x, y + 22, w, std::string_view(&letter, 1), p.muted, GfxFont::kDinaCompact, Align::Center);
    }
}

void scrollbar(const Canvas& c, int x, int y, int h, int visible, int first, int total, IGfxColor accent) {
    if (total <= visible) return;
    const int thumb = std::max(1, h * visible / total);
    const int offset = (h - thumb) * std::clamp(first, 0, total - visible) / (total - visible);
    c.gfx.fillRect(x, y + offset, 1, thumb, accent);
}

void scale_picker(const Canvas& c, const ScalePickerView& picker) {
    const auto& p = c.p;
    const auto outline = focus_outline(p.cyan);
    const int root = std::clamp(picker.root, 0, int(model::pitch_names.size()) - 1);
    const int scale = std::clamp(picker.scale, 0, int(std::size(model::play_scales)) - 1);
    const int root_first = std::clamp(picker.root_first, 0, int(model::pitch_names.size()) - 7);
    const int scale_first = std::clamp(picker.scale_first, 0, int(std::size(model::play_scales)) - 7);
    const bool root_col = picker.column == 0;

    c.box(18, 36, 284, 116, p.panel, p.cyan);
    c.badge(20, 38, 280, std::string("SCALE PICKER  ") + model::pitch_names[root] + " " +
            model::play_scales[scale].name, p.cyanDim, p.cyan);
    c.label(24, 51, 88, "ROOT (12)", root_col ? p.cyan : p.muted, GfxFont::kDinaCompact);
    c.label(118, 51, 178, "SCALE (14)", !root_col ? p.cyan : p.muted, GfxFont::kDinaCompact);

    c.box(24, 62, 88, 76, p.bg, root_col ? outline : p.border);
    for (int i = 0; i < 7; ++i) {
        const int idx = root_first + i;
        const int ry = 64 + i * 10;
        const bool selected = idx == root;
        if (selected) c.box(26, ry, 80, 10, root_col ? p.cyanDim : p.card, root_col ? outline : p.borderStrong);
        c.label(29, ry, 74, std::string(selected ? "> " : "  ") + model::pitch_names[idx],
                selected ? (root_col ? p.cyan : p.text) : p.muted);
    }
    scrollbar(c, 108, 64, 72, 7, root_first, int(model::pitch_names.size()), p.cyan);


    c.box(118, 62, 178, 76, p.bg, !root_col ? outline : p.border);
    for (int i = 0; i < 7; ++i) {
        const int idx = scale_first + i;
        const int ry = 64 + i * 10;
        const bool selected = idx == scale;
        if (selected) c.box(120, ry, 170, 10, !root_col ? p.cyanDim : p.card, !root_col ? outline : p.borderStrong);
        c.label(123, ry, 164, std::string(selected ? "> " : "  ") + model::play_scales[idx].name,
                selected ? (!root_col ? p.cyan : p.text) : p.muted);
    }
    scrollbar(c, 292, 64, 72, 7, scale_first, int(std::size(model::play_scales)), p.cyan);


    c.label(22, 140, 276, "Z/C Col  F/X Select  ENTER Apply  ESC Cancel", p.muted,
            GfxFont::kDinaCompact, Align::Center);
}

int steps_in_bar(const SequencerView& seq) {
    return std::clamp(seq.steps - int(seq.first_tick / LAB_STEP), 0, 16);
}
int steps_in_view(const SequencerView& seq) {
    const int visible = poly_zoom_steps(seq.zoom);
    return std::clamp(seq.steps - int(seq.first_tick / LAB_STEP), 0, visible);
}
int tick_x(uint32_t tick, const SequencerView& seq, int x, int width) {
    const uint32_t span = seq.visible_ticks ? seq.visible_ticks : uint32_t(LAB_BAR);
    const auto offset = std::clamp<int64_t>(int64_t(tick) - seq.first_tick, 0, span);
    return x + int(offset * width / span);
}
int row_y(int row) { return 36 + row * 17 / 2; }
int poly_row_y(int row, int rows) { return rows == 12 ? row_y(row) : 36 + row * 102 / rows; }
int play_column(const SequencerView& seq) {
    const int local = seq.play_step - int(seq.first_tick / LAB_STEP);
    return local >= 0 && local < steps_in_bar(seq) ? local : -1;
}
std::string pitch_label(int pitch, bool short_sharp = false) {
    constexpr std::string_view pitches[]{"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    const auto name = pitches[pitch % 12];
    return std::string(name) + (short_sharp && name.size() == 2 ? "" : std::to_string(pitch / 12 - 1));
}
void loop_wall(const Canvas& c, int x, int right, int y, int height, int steps, int visible_steps = 16) {
    if (steps >= visible_steps || right <= x) return;
    c.gfx.fillRect(x, y, right - x, height, c.p.panel);
    for (int yy = y + 3; yy < y + height; yy += 5)
        c.gfx.fillRect(x + 3, yy, right - x - 3, 1, c.p.border);
    c.gfx.fillRect(x - 1, y, 2, height, c.p.yellow);
}

void seq_param_strip(const Canvas& c, const TrackView& v) {
    const auto& p = c.p;
    const auto& seq = v.seq;
    const bool drum = v.mode == model::SeqViewMode::Drum;
    const bool strip_focus = v.seq_focus == viewmodel::SeqFocus::Parameter;
    const auto active = seq.active_prop;
    constexpr int y = 140;

    if (!seq.quant_text.empty()) {
        c.label(4, y + 1, drum ? 55 : 70, seq.quant_text, p.muted);
    }

    const int gate_lx = drum ? 61 : 77;
    const int gate_bx = drum ? 86 : 103;
    const int vel_lx  = drum ? 123 : 141;
    const int vel_bx  = drum ? 142 : 161;
    const int mic_lx  = drum ? 167 : 187;
    const int mic_bx  = drum ? 174 : 195;
    const int prb_lx  = drum ? 205 : 227;
    const int prb_bx  = drum ? 230 : 253;
    const int pit_lx  = drum ? 261 : 285;
    const int pit_bx  = drum ? 269 : 293;
    const int pit_bw  = drum ? 50  : 26;

    c.seq_param_pill(gate_lx, gate_bx, 34, y, "gate", seq.gate_text,
                     p.paramGate, p.paramGateDim, active == model::PropTarget::Gate, strip_focus);
    c.seq_param_pill(vel_lx, vel_bx, 22, y, "vel", seq.vel_text,
                     p.paramVel, p.paramVelDim,
                     active == model::PropTarget::Velocity || active == model::PropTarget::Accent, strip_focus);
    c.seq_param_pill(mic_lx, mic_bx, 28, y, "\xc2\xb5", seq.micro_text,
                     p.paramMicro, p.paramMicroDim, active == model::PropTarget::Micro, strip_focus);
    c.seq_param_pill(prb_lx, prb_bx, 28, y, "prob", seq.prob_text,
                     p.paramProb, p.paramProbDim, active == model::PropTarget::Probability, strip_focus);
    c.seq_param_pill(pit_lx, pit_bx, pit_bw, y, "\xe2\x99\xaa", seq.pitch_text,
                     p.paramPitch, p.paramPitchDim,
                     active == model::PropTarget::Pitch || active == model::PropTarget::Octave, strip_focus);
}

void scope_box(const Canvas& c, const SequencerView& seq, int gx, int width, int y, int h) {
    const uint32_t span = seq.visible_ticks ? seq.visible_ticks : uint32_t(LAB_BAR);
    if (h <= 0 || seq.scope.end <= seq.first_tick || seq.scope.first >= seq.first_tick + span) return;
    const int first = tick_x(seq.scope.first, seq, gx, width);
    const int end = tick_x(seq.scope.end, seq, gx, width);
    c.gfx.drawRect(first, y, std::max(1, end - first), h, c.p.yellow);
}

void piano(const Canvas& c, const SequencerView& seq) {
    const auto& p = c.p;
    constexpr int gx = 24, width = 290;
    const int visible_steps = poly_zoom_steps(seq.zoom);
    const int rows = poly_zoom_rows(seq.zoom);
    const int first_step = int(seq.first_tick / LAB_STEP);
    const int high = std::clamp(seq.pitch + (rows / 2 - 1), rows - 1, 127);
    const int cursor_row = high - seq.pitch;
    const int local = std::clamp(seq.step - first_step, 0, visible_steps - 1);
    if (rows == 12) {
        for (int row = 0; row < 12; ++row) {
            const auto name = pitch_label(high - row, true);
            const bool sharp = name.find('#') != std::string::npos;
            const int y = row_y(row);
            c.gfx.fillRect(gx, y, width, row_y(row + 1) - y - 1, sharp ? p.blackKey : p.cellOff);
            c.label(4, y - 1, 19, name, row == cursor_row ? p.peach : sharp ? p.muted : p.text);
        }
    } else {
        for (int row = 0; row < rows; ++row) {
            const int pitch = high - row;
            const bool sharp = model::black_key(pitch);
            const int y = poly_row_y(row, rows);
            const int rh = poly_row_y(row + 1, rows) - y;
            c.gfx.fillRect(gx, y, width, rh > 2 ? rh - 1 : rh, sharp ? p.blackKey : p.cellOff);
            if (pitch % 12 == 0 && row + 1 < rows)
                c.gfx.fillRect(gx, poly_row_y(row + 1, rows) - 1, width, 1, p.border);
        }
        const int cursor_label_y = std::clamp(poly_row_y(cursor_row, rows) - 3, 35, 128);
        for (int row = 0; row < rows; ++row) {
            const int pitch = high - row;
            if (pitch % 12 != 0) continue;
            const int oy = std::clamp(poly_row_y(row, rows) - 3, 35, 128);
            if (std::abs(oy - cursor_label_y) < 10) continue;
            c.label(4, oy, 19, pitch_label(pitch, true), p.muted);
        }
        c.label(4, cursor_label_y, 19, pitch_label(seq.pitch, true), p.peach);
    }

    if (seq.zoom == PolyZoom::Normal) {
        for (int step = 0; step < 16; step += 4)
            c.gfx.fillRect(gx + step * width / 16, 36, 1, 102, p.border);
    } else if (seq.zoom == PolyZoom::Half || seq.zoom == PolyZoom::Quarter) {
        for (int step = 0; step < visible_steps; step += 4) {
            const bool bar = (first_step + step) % 16 == 0;
            c.gfx.fillRect(gx + step * width / visible_steps, 36, 1, 102, bar ? p.borderStrong : p.border);
        }
    } else {
        for (int step = 0; step < visible_steps; ++step) {
            const bool beat = (first_step + step) % 4 == 0;
            c.gfx.fillRect(gx + step * width / visible_steps, 36, 1, 102, beat ? p.borderStrong : p.border);
            const int hx = gx + (2 * step + 1) * width / (2 * visible_steps);
            for (int yy = 37; yy < 138; yy += 4) c.gfx.fillRect(hx, yy, 1, 2, p.border);
            if (seq.zoom == PolyZoom::Quad) {
                for (int q : {4 * step + 1, 4 * step + 3}) {
                    const int qx = gx + q * width / (4 * visible_steps);
                    for (int row = 0; row < 12; ++row) c.gfx.drawPixel(qx, row_y(row), p.border);
                }
            }
        }
    }

    const int cx = gx + local * width / visible_steps;
    const int cx_end = gx + (local + 1) * width / visible_steps;
    const int cw = seq.zoom == PolyZoom::Normal ? width / 16 : std::max(3, cx_end - cx);
    const int ch = rows == 12 ? 8 : std::max(3, poly_row_y(cursor_row + 1, rows) - poly_row_y(cursor_row, rows));
    c.gfx.drawRect(cx, poly_row_y(cursor_row, rows), cw, ch, p.peach);
    for (const auto& note : seq.notes) {
        const int row = high - note.pitch;
        if (row < 0 || row >= rows) continue;
        const int x = tick_x(note.start, seq, gx, width);
        const int end = tick_x(note.start + note.duration, seq, gx, width);
        if (end <= x && x >= gx + width) continue;
        const bool skipped = seq.track_transpose != 0 &&
            model::transposed_pitch(note.pitch, seq.track_transpose) < 0;
        const bool selected = note.start / LAB_STEP == unsigned(seq.step) && note.pitch == seq.pitch;
        const int y0 = poly_row_y(row, rows);
        const int rh = poly_row_y(row + 1, rows) - y0;
        const int y = rows == 12 ? y0 + 1 : y0 + (rh > 3 ? 1 : 0);
        const int nh = rows == 12 ? 6 : std::max(2, rh - (rh > 3 ? 2 : 1));
        const int w = std::min(gx + width - x, std::max(1, end - x));
        if (w <= 0) continue;
        c.gfx.fillRect(x, y, w, nh, skipped ? p.redDim : selected || note.velocity >= 100 ? p.peach : p.cyan);
        if (skipped) c.gfx.drawRect(x, y, w, nh, p.yellow);
        else if (selected) c.gfx.drawRect(x, y, w, nh, p.text);
    }
    const int top = std::max(0, high - int(seq.scope.high_pitch));
    const int bottom = std::min(rows, high - int(seq.scope.low_pitch) + 1);
    const auto steps = steps_in_view(seq);
    loop_wall(c, gx + steps * width / visible_steps, gx + width, 36, 102, steps, visible_steps);
    if (top < bottom) scope_box(c, seq, gx, width, poly_row_y(top, rows), poly_row_y(bottom, rows) - poly_row_y(top, rows));
    const int local_play = seq.play_step - first_step;
    if (seq.play_step >= 0 && local_play >= 0 && local_play < steps)
        c.gfx.fillRect(gx + local_play * width / visible_steps, 36, 1, 102, p.mint);
}

void drums(const Canvas& c, const SequencerView& seq) {
    const auto& p = c.p;
    constexpr int gx = 36, cw = 17;
    const auto steps = steps_in_bar(seq);
    std::array<std::array<uint8_t, 16>, 8> velocity{};
    for (const auto& note : seq.notes) {
        if (note.start < seq.first_tick || note.start >= seq.first_tick + LAB_BAR) continue;
        const auto step = (note.start - seq.first_tick) / LAB_STEP;
        for (int i = 0; i < 8 && i + seq.lane_first < seq.lane_count; ++i)
            if (seq.drums[i].pitch == note.pitch) velocity[i][step] = std::max(velocity[i][step], note.velocity);
    }
    for (int i = 0; i < 8 && i + seq.lane_first < seq.lane_count; ++i) {
        const int y = 37 + i * 12;
        const auto& lane = seq.drums[i];
        const bool selected = i + seq.lane_first == seq.lane;
        c.label(4, y, lane.muted ? 24 : 30, lane.name, selected ? p.peach : p.text);
        if (lane.muted) c.label(28, y, 6, "M", p.red);
        for (int s = 0; s < steps; ++s) {
            const int x = gx + s * cw;
            const bool hit = velocity[i][s] > 0;
            const bool beat = seq.steps % 4 == 0 && (seq.first_tick / LAB_STEP + s) % 4 == 0;
            c.gfx.fillRect(x, y, cw - 2, 10, hit ? (lane.muted ? p.peachDim : p.peach) :
                           beat ? p.border : p.cellOff);
            if (velocity[i][s] >= 100) c.gfx.fillRect(x + 6, y + 4, 3, 2, p.bg);
            if (selected && s == seq.step % 16) c.gfx.drawRect(x, y, cw - 2, 10, p.text);
            if (s == play_column(seq)) c.gfx.fillRect(x, y + 9, cw - 2, 2, p.mint);
        }
    }
    loop_wall(c, gx + steps * cw, gx + 16 * cw, 37, 96, steps);
    scope_box(c, seq, gx, 16 * cw, 37, 96);
    c.gfx.fillRect(314, 37, 3, 96, p.border);
    const int count = std::max(8, seq.lane_count);
    c.gfx.fillRect(314, 37 + 96 * seq.lane_first / count, 3, 768 / count, p.peach);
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
        const bool skipped = note && seq.track_transpose != 0 &&
            model::transposed_pitch(note->pitch, seq.track_transpose) < 0;
        if (note) c.label(x, 54, cw - 1, pitch_label(note->pitch), skipped ? p.yellow : p.text, GfxFont::kDinaCompact, Align::Center);
        else c.gfx.fillRect(x + 8, 59, 2, 2, p.muted);
        if (accent) c.gfx.fillRect(x + 5, 72, 7, 6, p.peach);
        if (slide) c.gfx.fillRect(x + 3, 86, 12, 3, p.cyan);
        c.label(x, 97, cw - 1, skipped ? "SKP" : slide ? "SLD" : accent ? "ACC" : "",
                skipped ? p.yellow : slide ? p.cyan : p.peach,
                GfxFont::kDinaCompact, Align::Center);
        if (s == play_column(seq)) c.gfx.fillRect(x + 1, 116, cw - 3, 2, p.mint);
    }
    loop_wall(c, gx + steps * cw, gx + 16 * cw, 37, 82, steps);
    scope_box(c, seq, gx, cw * 16, 37, 82);
}

void patterns(const Canvas& c, const TrackView& view) {
    const auto& p = c.p;
    const auto& bank = view.bank;
    const auto outline = focus_outline(p.mint);
    c.gfx.drawRect(4, 35, 312, 69, view.second_pane ? p.border : outline);
    for (int i = 0; i < 8; ++i) {
        const int x = 6 + (i % 4) * 78, y = 37 + (i / 4) * 34;
        const auto& card = bank.cards[i];
        const auto border = card.editing ? (view.second_pane ? p.borderStrong : outline) :
            card.playing ? p.mint : card.queued ? p.yellow : p.border;
        c.box(x, y, 74, 30, card.editing ? p.peachDim : p.card, border);
        if (!card.steps) {
            c.gfx.fillRect(x + 32, y + 15, 10, 1, p.muted);
            continue;
        }
        c.label(x + 4, y + 2, 66, card.tag + " " + card.name, p.text, GfxFont::kDinaBold);
        c.label(x + 4, y + 17, 54, std::to_string(card.steps) + "st " + (card.quantized ? "Q16" : "FR"), p.muted);
        // Tight cards can show independent markers together.
        if (card.playing) c.play(x + 51, y + 18, p.mint);
        else if (card.start) {
            const auto start_ink = card.start_song ? p.yellow : p.cyan;
            if (card.start_chain) c.label(x + 48, y + 17, 13, "CH", start_ink);
            else c.play(x + 51, y + 18, start_ink);
        }
        if (card.queued) c.queue(x + 57, y + 19, p.yellow);
        if (card.editing && !card.playing && !card.queued && !card.start) c.label(x + 59, y + 17, 12, "ED", p.peach);
        else if (card.editing) c.gfx.fillRect(x + 66, y + 21, 3, 3, p.peach);
    }
    c.box(6, 109, 308, 41, p.panel, view.second_pane ? outline : p.border);
    c.label(11, 110, 191, "TRACK CHAIN  " + std::to_string(bank.chain_steps) + "st", p.muted, GfxFont::kDinaBold);
    c.label(211, 111, 97, bank.chain_on ? "CHAIN: ON" : "CHAIN: OFF", bank.chain_on ? p.mint : p.muted,
            GfxFont::kDinaCompact, Align::Right);
    if (bank.chain[0].empty()) c.label(11, 128, 283, "No entries  Tab, then J to append", p.muted);
    for (int i = 0; i < 5 && !bank.chain[i].empty(); ++i) {
        const int x = 11 + i * 59;
        const bool focused = i == bank.chain_focus;
        c.box(x, 126, 48, 18, focused ? p.peachDim : p.card, focused ? (view.second_pane ? outline : p.borderStrong) : p.border);
        c.label(x, 129, 48, bank.chain[i], p.text, GfxFont::kDinaCompact, Align::Center);
        if (i < 4 && !bank.chain[i + 1].empty()) c.queue(x + 51, 132, p.muted);
    }
    scrollbar(c, 311, 126, 18, int(bank.chain.size()), bank.chain_first, bank.chain_total, p.mint);
}

void automation(const Canvas& c, const TrackView& v) {
    const auto& p = c.p;
    const auto& view = v.automation;
    IGfxColor bar_fg = p.peach, bar_bg = p.peachDim;
    if (view.valid) param_role_colors(p, view.parameters[0].name, bar_fg, bar_bg);
    const auto outline = focus_outline(bar_fg);
    c.box(6, 37, 308, 98, p.card, v.second_pane ? outline : p.border);
    if (!view.valid) {
        c.label(12, 45, 296, v.status.empty() ? "No active lane" : v.status, p.muted);
        return;
    }
    const auto yy = [](float value) { return 131 - int(std::clamp(value, 0.f, 1.f) * 86); };
    const int steps = steps_in_bar(v.seq);
    const auto step_x = [](int step) { return 12 + step * 37 / 2; };
    for (int i = 0; i < steps; ++i) {
        const int x = step_x(i), y = yy(view.bars[i]);
        const bool selected = i == v.seq.step % 16;
        c.gfx.fillRect(x, y, 14, 132 - y, selected ? bar_fg : bar_bg);
        c.gfx.fillRect(x, y, 14, std::min(2, 132 - y), bar_fg);
    }
    const int base_y = yy(view.base);
    for (int x = 10; x < 310; x += 6) c.gfx.fillRect(x, base_y, 3, 1, p.yellow);
    c.label(10, base_y - 10, 30, "BASE", p.yellow);
    if (const int column = play_column(v.seq); column >= 0)
        c.gfx.fillRect(step_x(column), 38, 1, 95, p.mint);
    int previous_x = -1, previous_y = 0;
    for (const auto& point : view.points) {
        const int x = tick_x(point.tick, v.seq, 12, 296), y = yy(point.value);
        if (previous_x >= 0) {
            c.gfx.setTextColor(p.cyan);
            c.gfx.drawLine(previous_x, previous_y, x, y);
        }
        previous_x = x;
        previous_y = y;
    }
    for (const auto& point : view.points) {
        const int x = tick_x(point.tick, v.seq, 12, 296);
        c.gfx.fillRect(x - 2, yy(point.value) - 2, 4, 4, p.cyan);
    }
    if (steps) {
        const int selected = v.seq.step % 16;
        const int x = step_x(selected);
        c.gfx.drawRect(x, 42, 14, 90, v.second_pane ? outline : p.borderStrong);
        if (v.second_pane) c.gfx.fillRect(x, std::max(43, yy(view.bars[selected]) - 4), 14, 2, outline);
    }
    c.box(6, 140, 308, 12, p.panel, p.border);
    c.label(10, 141, 241, v.status == "No automatable ENG control" ? v.status : view.inspector, p.text);
    if (view.writing) {
        c.gfx.fillRect(255, 144, 4, 4, p.red);
        c.label(262, 141, 18, "WRT", p.red);
    }
    if (view.override) c.label(288, 141, 24, "OVR", p.yellow);
}

void slider(const Canvas& c, const EngineView::Control& control, int x, int y, int width, int height,
            bool selected, IGfxColor fill, IGfxColor trough, IGfxColor bar) {
    const auto& p = c.p;
    c.box(x, y, width, height, fill, selected ? focus_outline(bar) : p.border);
    c.gfx.setFont(GfxFont::kDinaCompact);
    const int value_width = std::min(62, int(control.value.size()) * c.gfx.textWidth("M"));
    c.label(x + 5, y + 4, width - 14 - value_width, control.name, selected ? p.text : p.muted);
    c.label(x + width - 6 - value_width, y + 4, value_width, control.value, control.active ? p.text : p.muted,
        GfxFont::kDinaCompact, Align::Right);
    const int bar_width = width - 10;
    c.gfx.fillRect(x + 5, y + 17, bar_width, 5, trough);
    const int base = std::lround(bar_width * control.base);
    if (base) c.gfx.fillRect(x + 5, y + 17, base, 5, control.active ? bar : p.borderStrong);
    const int tick = std::min(bar_width - 2, int(std::lround(bar_width * control.effective)));
    if (control.effective_marker)
        c.gfx.fillRect(x + 5 + tick, y + 15, 2, 9, control.active ? p.text : p.muted);
}

void eng_browser_screen(const Canvas& c, const EngBrowserView& eb, bool patch_library = false) {
    const auto& p = c.p;
    const auto accent = focus_outline(p.cyan);
    if (eb.details_expanded) {
        c.box(4, 35, 312, 117, p.panel, accent);
        c.box(5, 36, 310, 15, p.cyanDim, p.border);
        const auto fam_ink = eb.detail_family == "DRM" ? p.peach :
            eb.detail_family == "LV2" ? p.mint :
            eb.detail_family == "MID" ? p.purple : p.cyan;
        c.badge(7, 37, 26, eb.detail_family, p.card, fam_ink);
        c.label(36, 38, 222, eb.detail_title, p.text, GfxFont::kDinaBold);
        const auto status_ink = !eb.detail_available ? p.red :
            eb.detail_status == "CURRENT" || eb.detail_status == "OK" ? p.mint : p.cyan;
        c.badge(260, 37, 52, eb.detail_status, p.card, status_ink);

        constexpr int visible = 7;
        const int total = int(eb.detail_lines.size());
        for (int i = 0; i < visible && eb.detail_scroll + i < total; ++i) {
            const auto& line = eb.detail_lines[eb.detail_scroll + i];
            auto ink = p.text;
            if (line.rfind("Impact:", 0) == 0) ink = eb.detail_available ? p.peach : p.red;
            else if (line.rfind("Health:", 0) == 0)
                ink = !eb.detail_available ? p.red :
                    line.find("Verified") != std::string::npos ? p.mint : p.yellow;
            else if (line.rfind("URI:", 0) == 0 || line.rfind("Desc:", 0) == 0) ink = p.muted;
            c.label(9, 54 + i * 12, 297, line, ink, GfxFont::kDinaCompact);
        }
        scrollbar(c, 313, 54, 84, visible, eb.detail_scroll, total, p.cyan);
        c.gfx.fillRect(5, 138, 310, 1, p.border);
        c.label(9, 140, 302, "F/X Scroll   TAB Columns   ENTER Select   ESC Back", p.muted, GfxFont::kDinaCompact);
        return;
    }

    const int col_x[3] = {4, patch_library ? 101 : 72, 178};
    const int col_w[3] = {patch_library ? 95 : 66, patch_library ? 75 : 104, 138};
    for (int ci = 0; ci < 3; ++ci) {
        const auto& col = eb.columns[ci];
        const int x = col_x[ci], w = col_w[ci];
        c.box(x, 35, w, 90, p.panel, col.active ? accent : p.border);
        const int pos_w = ci == 2 ? 48 : ci == 1 ? 36 : 26;
        c.label(x + 3, 36, w - pos_w - 6, col.title, col.active ? p.cyan : p.muted, GfxFont::kDinaCompact);
        c.label(x + w - pos_w - 3, 36, pos_w, col.position, p.muted, GfxFont::kDinaCompact, Align::Right);
        c.gfx.fillRect(x + 1, 47, w - 2, 1, p.border);
        if (col.count == 0) {
            c.label(x + 4, 54, w - 8, "(empty)", p.muted, GfxFont::kDinaCompact);
            continue;
        }
        for (int r = 0; r < col.count; ++r) {
            const auto& row = col.rows[r];
            const int ry = 49 + r * 12;
            if (row.selected) {
                c.box(x + 2, ry, w - 4, 11, col.active ? p.cyanDim : p.card,
                      col.active ? accent : p.borderStrong);
            }
            const int badge_w = row.badge.empty() ? 0 : std::min(30, int(row.badge.size()) * 6 + 2);
            const auto ink = !row.available ? p.red :
                row.selected ? p.text :
                row.current ? p.mint : p.muted;
            c.label(x + 4, ry + 1, w - 8 - badge_w, row.label, ink, GfxFont::kDinaCompact);
            if (!row.badge.empty()) {
                const auto b_ink = row.badge == "!" ? p.red :
                    row.current ? p.mint : p.peach;
                c.label(x + w - 4 - badge_w, ry + 1, badge_w, row.badge, b_ink,
                        GfxFont::kDinaCompact, Align::Right);
            }
        }
        scrollbar(c, x + w - 2, 49, 72, EngBrowserView::kVisibleRows, col.first, col.total, p.cyan);
    }

    c.box(4, 126, 312, 26, p.card, p.borderStrong);
    c.label(8, 128, 304, eb.summary_line1, p.text, GfxFont::kDinaCompact);
    c.label(8, 139, 304, eb.summary_line2, eb.detail_available ? p.peach : p.red, GfxFont::kDinaCompact);
}

void engine_cards(const Canvas& c, const EngineView& v, bool drum) {
    const auto& p = c.p;
    const auto accent = engine_accent(p, drum);
    const auto outline = focus_outline(accent);
    c.gfx.drawRect(4, 35, 312, 116, v.scope_focus ? p.border : outline);
    for (size_t i = 0; i < v.cards.size(); ++i) {
        const auto& card = v.cards[i];
        if (card.index < 0 && !card.asset) continue;
        const int x = 6 + int(i % 2) * 156, y = 37 + (57 * int(i / 2) + 1) / 2;
        const bool retained = int(i) == v.focus;
        const bool selected = retained && !v.scope_focus;
        if (card.asset) {
            c.box(x, y, 152, 26, p.card, selected ? outline : p.border);
            c.label(x + 5, y + 3, 142, card.name, selected ? p.mint : p.muted);
            c.label(x + 5, y + 14, 142, card.value, p.text);
            continue;
        }
        slider(c, card, x, y, 152, 26, selected, p.card, p.bg, accent);
        if (retained && v.scope_focus) c.gfx.drawRect(x, y, 152, 26, p.borderStrong);
    }
    if (!v.summary.empty()) c.label(12, 100, 296, v.summary, p.muted);
    if (v.cards.front().index < 0 && !v.cards.back().asset) c.label(12, 45, 296, "No available controls", p.muted);
}

void control_chooser(const Canvas& c, const ControlChooserView& categories) {
    const auto& p = c.p;
    const bool copy_dlg = categories.title == "COPY SETTINGS";
    const bool param_colored = copy_dlg || categories.title == "SEQ PARAM" || categories.title == "AUTO PARAMETER";
    c.box(25, 35, 270, 117, p.panel, p.mint);
    c.badge(27, 37, 266, categories.title + "  " + std::to_string(categories.focus + 1) + "/" +
            std::to_string(categories.total), p.mintDim, p.mint);
    for (int i = 0; i < int(categories.names.size()) && !categories.names[i].empty(); ++i) {
        const int y = 50 + 11 * i;
        const bool selected = categories.first + i == categories.focus;
        IGfxColor row_fg = p.mint, row_bg = p.mintDim;
        const bool matched = param_colored && param_role_colors(p, categories.names[i], row_fg, row_bg);
        if (selected) c.box(31, y, 258, 11, matched ? row_bg : p.mintDim, focus_outline(matched ? row_fg : p.mint));
        if (copy_dlg && matched && categories.names[i].size() > 4 && categories.names[i][0] == '[') {
            const bool checked = categories.names[i][1] == 'x';
            c.label(35, y, 24, categories.names[i].substr(0, 4), checked ? row_fg : p.muted);
            c.label(59, y, 226, categories.names[i].substr(4), row_fg);
        } else {
            c.parameter(35, y, 250, categories.names[i],
                        matched ? row_fg : (selected ? p.text : p.muted), Align::Left);
        }
    }
    scrollbar(c, 291, 50, 77, int(categories.names.size()), categories.first, categories.total, p.mint);
    c.label(33, 138, 254, "F/X Move   ENTER Select   ESC Cancel", p.muted);
}

void routing_cards(const Canvas& c, const RoutingView& route) {
    const auto& p = c.p;
    if (route.drum_map) {
        constexpr std::string_view keys = "ASDFGHJKQWERTYUI";
        for (int i = 0; i < int(route.pads.size()); ++i) {
            const int x = 4 + (i % 8) * 39, y = i < 8 ? 94 : 40;
            const auto& pad = route.pads[i];
            const bool enabled = !pad.name.empty(), selected = enabled && i == route.focus;
            c.box(x, y, 37, 48, enabled ? p.card : p.cellOff, selected ? p.text : p.border);
            c.label(x + 3, y + 3, 31, keys.substr(i, 1), selected ? p.peach : p.muted);
            if (!enabled) continue;
            c.label(x + 3, y + 14, 31, pad.name, p.text);
            c.label(x + 3, y + 25, 31, "I" + std::to_string(pad.input),
                selected && !route.output_map ? p.peach : p.muted);
            c.label(x + 3, y + 36, 31, "O" + std::to_string(pad.output),
                selected && route.output_map ? p.peach : p.muted);
        }
        return;
    }
    const IGfxColor colors[]{p.purple, p.purple, p.cyan, p.mint, p.peach, p.cyan, p.mint, p.cyan};
    for (int i = 0; i < int(route.cards.size()); ++i) {
        const auto& card = route.cards[i];
        if (card.index < 0) continue;
        const int x = 6 + (i % 2) * 156, y = 37 + (57 * (i / 2) + 1) / 2;
        slider(c, card, x, y, 152, 26, i == route.focus, p.card, p.bg, colors[i]);
    }
}

void macro_cards(const Canvas& c, const TrackView& v) {
    const auto& p = c.p;
    constexpr std::string_view labels[]{
        "M1 Q/A", "M2 W/S", "M3 E/D", "M4 R/F", "M5 T/G", "M6 Y/H", "M7 U/J", "M8 I/K"
    };
    for (int i = 0; i < LAB_ENCODERS; ++i) {
        const auto& card = v.macros.cards[i];
        const int x = 6 + i % 2 * 156, y = 37 + (57 * (i / 2) + 1) / 2;
        const bool focus = i == v.macros.focus;
        c.box(x, y, 152, 26, p.card, focus ? p.text : p.border);
        c.label(x + 4, y + 1, 42, labels[i], focus ? p.peach : p.muted);
        c.label(x + 46, y + 1, 100, card.name, card.index < 0 ? p.muted : p.text);
        c.label(x + 4, y + 12, 36, v.macros.cc[i], p.mint);
        if (card.index < 0) continue;
        c.label(x + 41, y + 12, 59, card.value, p.text);
        constexpr int width = 44;
        c.gfx.fillRect(x + 103, y + 17, width, 4, p.bg);
        const int base = std::lround(width * card.base);
        if (base) c.gfx.fillRect(x + 103, y + 17, base, 4, focus ? p.peach : p.cyan);
        const int tick = std::min(width - 1, int(std::lround(width * card.effective)));
        c.gfx.fillRect(x + 103 + tick, y + 15, 1, 8, p.text);
    }
}

void fx_rack(const Canvas& c, const FxRackView& fx) {
    const auto& p = c.p;
    if (fx.routing_only) {
        c.box(6, 38, 308, 109, p.card, p.border);
        c.label(14, 50, 292, "EXTERNAL MIDI", p.purple, GfxFont::kDinaBold);
        c.label(14, 73, 292, "This track sends MIDI only.", p.text);
        c.label(14, 86, 292, "Audio inserts need an audio track.", p.text);
        c.label(14, 125, 292, "3 / 9  Hub pages", p.muted);
        return;
    }
    const auto outline = focus_outline(p.cyan);
    c.gfx.drawRect(4, 36, 128, 113, !fx.parameter_focus && fx.destination < 0 ? outline : p.border);
    for (int i = 0; i < int(fx.slots.size()); ++i) {
        const int y = 38 + i * 28;
        const auto& slot = fx.slots[i];
        const bool selected = i == fx.selected, destination = i == fx.destination;
        const auto border = destination ? p.yellow : selected ? (fx.parameter_focus ? p.borderStrong : outline) : p.border;
        c.box(6, y, 124, 25, destination ? p.yellowDim : selected ? p.card : p.panel, border);
        c.gfx.fillRect(10, y + 10, 5, 5, slot.active ? p.mint : p.muted);
        c.label(19, y + 8, 82, std::to_string(i + 1) + " " + slot.name, slot.active || selected ? p.text : p.muted);
        c.label(103, y + 8, 22, slot.label, slot.active ? p.peach : p.muted, GfxFont::kDinaCompact, Align::Right);
    }
    c.box(134, 38, 180, 109, p.card, fx.parameter_focus && fx.destination < 0 ? outline : p.border);
    const auto selected = std::to_string(fx.selected + 1) + " " + fx.slots[fx.selected].name;
    if (fx.destination >= 0) {
        c.label(140, 42, 169, selected, p.cyan);
        c.label(140, 67, 169, "SLOT " + std::to_string(fx.selected + 1) + " > SLOT " +
            std::to_string(fx.destination + 1), p.yellow, GfxFont::kDinaBold);
        c.label(140, 89, 169, "F/X choose destination", p.text);
        c.label(140, 123, 169, "ESC CANCEL  ENTER MOVE", p.muted);
        return;
    }
    const int state_width = int(fx.state.size()) * 6;
    c.label(140, 42, 163 - state_width, selected, p.cyan);
    c.label(309 - state_width, 42, state_width, fx.state, fx.slots[fx.selected].active ? p.mint : p.muted);
    for (int i = 0; i < int(fx.sliders.size()); ++i) {
        const auto& control = fx.sliders[i];
        if (control.index < 0) break;
        slider(c, control, 139, 57 + i * 29, 170, 25, i == fx.focus && fx.parameter_focus, p.bg, p.panel, p.cyan);
    }
    scrollbar(c, 311, 57, 83, int(fx.sliders.size()), fx.parameter_first, fx.parameter_total, p.cyan);
    if (!fx.notice.empty()) c.label(140, 140, 170, fx.notice, p.peach);
    else if (fx.sliders.front().index < 0)
        c.label(140, 70, 169, fx.state == "EMPTY" ? "5 LOD to load an effect" : "No available parameters", p.muted);
}

void fx_browser(const Canvas& c, const FxRackView& fx) {
    const auto& p = c.p;
    c.box(14, 38, 292, 112, p.panel, p.cyan);
    const bool choosing_target = !fx.browser_title.empty();
    c.label(20, 40, 204, choosing_target ? fx.browser_title : "LOAD FX / SLOT " + std::to_string(fx.selected + 1),
        p.cyan, GfxFont::kDinaBold);
    c.label(230, 41, 68, fx.browser_position, p.muted, GfxFont::kDinaCompact, Align::Right);
    for (int i = 0; i < int(fx.choices.size()); ++i) {
        const auto& choice = fx.choices[i];
        if (choice.name.empty()) break;
        const int y = 55 + 12 * i;
        const bool selected = i == fx.choice;
        c.box(20, y, 280, 12, selected ? p.cyanDim : p.card, selected ? p.cyan : p.border);
        c.label(24, y + 1, 227, choice.name, choice.available ? p.text : p.muted);
        c.label(255, y + 1, 41, choice.label, p.peach, GfxFont::kDinaCompact, Align::Right);
    }
    scrollbar(c, 302, 55, 60, int(fx.choices.size()), fx.choice_first, fx.choice_total, p.cyan);
    const auto& selected = fx.choices[fx.choice];
    const std::string_view detail = fx.notice.empty() ? fx.detail : fx.notice;
    constexpr size_t line = FxRackView::detail_columns;
    const auto detail_color = selected.available && fx.notice.empty() ? p.muted : p.peach;
    c.label(21, 116, 276, detail.substr(0, line), detail_color);
    if (detail.size() > line) c.label(21, 127, 276, detail.substr(line, line), detail_color);
    if (choosing_target) {
        c.label(21, 138, 276, "F/X Browse Z/C Page  ESC CANCEL  ENTER SELECT", p.text);
        return;
    }
    c.label(21, 138, 276, selected.available ? "F/X Browse Z/C Details  ESC CANCEL  ENTER LOAD" :
        "F/X Browse Z/C Details  ESC CANCEL", p.text);
}

void hud(const Canvas& c, const TrackView& v, Layer top) {
    const auto& p = c.p;
    if (top == Layer::Time) {
        c.box(2, 46, 316, 107, p.panel, p.cyan);
        c.label(8, 50, 224, v.time_mode_blocked ? "STOP TO CHANGE MODE" :
            "TIME & TRANSPORT", v.time_mode_blocked ? p.peach : p.cyan, GfxFont::kDinaBold);
        c.label(235, 50, 77, "ESC CLOSE", p.muted, GfxFont::kDinaCompact, Align::Right);
        constexpr std::string_view labels[]{"BPM","SNG SWG","TRK SWG","METRO","CNT-IN","LAUNCH Q","PRJ IN Q","TRK IN Q","MODE"};
        for (int i = 0; i < 9; ++i) {
            const int x = 8 + (i % 3) * 102, y = 66 + (i / 3) * 28;
            const bool focused = i == v.time_focus;
            c.box(x, y, 98, 24, p.card, focused ? focus_outline(p.cyan) : p.border);
            c.label(x + 5, y + 3, 88, labels[i], p.muted);
            c.label(x + 5, y + 11, 88, v.time_fields[i], focused ? p.peach : p.text, GfxFont::kDinaBold, Align::Right);
        }
    } else if (top == Layer::Shift) {
        const auto abbrev_scale = [](std::string_view s) -> std::string {
            if (s == "Chromatic") return "Chrom";
            if (s == "Major Pent") return "MajPnt";
            if (s == "Phrygian") return "Phryg";
            if (s == "Mixolydian") return "Mixol";
            if (s == "Minor Pent") return "MinPnt";
            if (s == "Minor Blues") return "MinBlu";
            if (s == "Major Blues") return "MajBlu";
            if (s == "Harm Minor") return "HarmMn";
            if (s == "Mel Minor") return "MelMin";
            return std::string(s.substr(0, 7));
        };
        const bool drum = v.mode == model::SeqViewMode::Drum || v.keyboard.drums;
        const bool compact = v.shift_compact;
        const int top_y = compact ? 138 : 98;
        const int box_h = compact ? 15 : 55;
        c.box(2, top_y, 316, box_h, compact ? p.purpleDim : p.panel, p.purple);
        if (!compact) {
            c.gfx.fillRect(3, top_y + 1, 314, 13, p.purpleDim);
            c.gfx.fillRect(3, top_y + 14, 314, 1, p.border);
        }
        const int hy = top_y + 2;
        c.label(7, hy, 42, "SHIFT", p.purple, GfxFont::kDinaBold);

        // Compact live status chips in header band.
        c.gfx.fillRect(49, hy, 24, 11, v.accent ? p.peachDim : p.card);
        c.label(49, hy + 1, 24, "ACC", v.accent ? p.peach : p.muted, GfxFont::kDinaCompact, Align::Center);
        c.gfx.fillRect(75, hy, 24, 11, v.chord_stack ? p.cyanDim : p.card);
        c.label(75, hy + 1, 24, "CHD", v.chord_stack ? p.cyan : p.muted, GfxFont::kDinaCompact, Align::Center);
        c.gfx.fillRect(101, hy, 38, 11, p.paramVelDim);
        c.label(101, hy + 1, 38, "V:" + std::to_string(v.keyboard.velocity ? v.keyboard.velocity : v.velocity),
                p.paramVel, GfxFont::kDinaCompact, Align::Center);
        c.gfx.fillRect(141, hy, 28, 11, v.step_entry_gate ? p.paramGateDim : p.card);
        c.label(141, hy + 1, 28, v.step_entry_gate ? "GAT" : "STP",
                v.step_entry_gate ? p.paramGate : p.muted, GfxFont::kDinaCompact, Align::Center);

        // Upper-right succinct root + octave + scale (or kit) badge.
        std::string scale_badge;
        if (drum) {
            scale_badge = v.keyboard.scale.empty() ? "Drums" : v.keyboard.scale.substr(0, 14);
        } else {
            const std::string root = v.keyboard.root.empty() ? "C" : v.keyboard.root;
            const int oct = v.keyboard.root.empty() ? v.octave : v.keyboard.octave;
            const std::string sc = v.keyboard.scale.empty() ? "Chrom" : abbrev_scale(v.keyboard.scale);
            scale_badge = root + std::to_string(oct) + " " + sc;
        }
        c.box(221, hy, 93, 11, p.card, drum ? p.peach : p.purple);
        c.label(222, hy + 1, 91, scale_badge, drum ? p.peach : p.text, GfxFont::kDinaCompact, Align::Center);

        if (!compact) {
            // Ortholinear 2-row hardware key + note/pad grid matching CardputerZero physical layout:
            //   Q W E R T Y U I O P
            //   A S D F G H J K L
            for (int i = 0; i < int(model::musical_keys.size()); ++i) {
                const auto mk = model::musical_keys[i];
                if (drum && mk.lane() < 0) continue;
                const auto& card = v.keyboard.keys[i];
                const char letter = char(mk.letter - 'a' + 'A');
                const bool upper = mk.upper;
                const int x = drum ? (5 + mk.column * 39) : (5 + mk.column * 31);
                const int y = upper ? 114 : 127;
                const int w = drum ? 37 : 30;
                const bool gap = !drum && card.gap && !card.active;
                const bool avail = card.available || card.active;
                if (gap) {
                    c.box(x, y, w, 12, p.bg, p.border);
                    c.label(x + 2, y + 1, 7, std::string_view(&letter, 1), p.border);
                    continue;
                }
                const auto fill = card.active ? p.purpleDim : (card.root && !drum) ? p.mintDim : p.card;
                const auto bdr = card.active ? p.purple : (card.root && !drum) ? p.mint : p.border;
                c.box(x, y, w, 12, fill, bdr);
                c.label(x + 2, y + 1, 7, std::string_view(&letter, 1), card.active ? p.purple : p.muted);
                const std::string_view note_lbl = avail ? std::string_view(card.label) : std::string_view("-");
                const auto note_ink = card.muted ? p.red : card.active ? p.white :
                    (card.root && !drum) ? p.mint : avail ? p.text : p.muted;
                c.label(x + 9, y + 1, w - 10, note_lbl, note_ink, GfxFont::kDinaCompact, Align::Right);
            }

            // Bottom help row (no Z/C STEP).
            c.gfx.fillRect(3, 140, 314, 1, p.border);
            c.label(4, 142, 312, "X:ACC  V/B:OCT  N:CHD  M:TIE  ENT:RPT  MIDI:IN",
                    p.text, GfxFont::kDinaCompact, Align::Center);
        }
    } else if (top == Layer::Alt) {
        c.box(2, 114, 316, 39, p.panel, p.mint);
        c.label(8, 117, 304, v.mode == model::SeqViewMode::Drum && !v.kit_macros ?
            "ALT PERF  A..K/Q..I PADS  SHIFT SOLO" : "ALT PERF  Q/A..I/K MACROS  B/N/M BPM", p.mint, GfxFont::kDinaBold);
        for (int i = 0; i < 8; ++i) {
            const int track = v.mute_bank * 8 + i;
            const bool exists = v.pattern_queue ? i < v.pattern_count : track < v.track_count;
            const bool muted = !v.pattern_queue && v.muted[track];
            const bool solo = !v.pattern_queue && v.soloed[track];
            const auto target = v.pattern_queue ? "P" + std::to_string(i + 1) :
                (track < 9 ? "0" : "") + std::to_string(track + 1) + (muted ? "X" : solo ? "S" : "");
            c.badge(8 + i * 24, 130, 23, exists ? target : "-",
                muted ? p.redDim : p.card, muted ? p.red : solo ? p.mint : p.borderStrong);
        }
        const auto launch = v.launch_quantize == model::LaunchQuantize::Imm ? "IMM" :
            v.launch_quantize == model::LaunchQuantize::Beat ? "BEAT" : "BAR";
        c.label(203, 131, 107, (v.pattern_queue ? "QUEUE " + std::string(launch) :
            "BANK " + std::to_string(v.mute_bank + 1)), p.text);
        c.label(8, 142, 304, "9 ALL  P QUEUE  L QUANT  ENTER SNAP  BKSP BACK", p.text);
    } else if (top == Layer::Go && v.go) {
        c.box(2, 118, 316, 35, p.panel, p.yellow);
        c.label(8, 122, 304, "GO: [" + v.go_buffer + "_]   " + v.go_destination, p.yellow, GfxFont::kDinaBold);
        c.label(8, 138, 304, v.go_places ? "4-8 PLACE  ENTER GO  G G LAST SCREEN" :
            "3/9 THEN 4-8 PLACES  ENTER GO  G G LAST", p.text);
    }
}

void modal(const Canvas& c, const TrackModalView& view) {
    const auto& p = c.p;
    const bool fields = view.kind == ModalKind::Clear || view.kind == ModalKind::Quantize;
    const bool warning = view.kind == ModalKind::Clear || view.kind == ModalKind::Transpose ||
        view.kind == ModalKind::LearnConflict;
    const auto ink = view.kind == ModalKind::Confirm ? p.red : warning ? p.yellow : p.cyan;
    const auto dim = view.kind == ModalKind::Confirm ? p.redDim : warning ? p.yellowDim : p.cyanDim;
    c.box(24, 38, 272, 111, p.panel, ink);
    c.box(24, 38, 272, 16, dim, ink);
    c.label(32, 39, 256, view.kind == ModalKind::Confirm ? "CONFIRM " + view.title : view.title, ink, GfxFont::kDinaBold);
    if (fields) {
        c.label(32, 54, 256, view.target, p.text);
        for (int i = 0; i < 5 && !view.fields[i].empty(); ++i) {
            const int y = 65 + 11 * i;
            const bool selected = i == view.field;
            c.box(32, y, 256, 11, p.card, selected ? ink : p.border);
            c.label(35, y, 250, (selected ? "> " : "  ") + view.fields[i], selected ? ink : p.text);
        }
        if (view.kind == ModalKind::Clear) {
            c.label(33, 110, 180, view.loss, p.peach);
            c.label(214, 110, 74, view.hint, p.muted, GfxFont::kDinaCompact, Align::Right);
        } else c.label(33, 121, 185, "SCOPE " + view.hint, p.muted);
    } else if (view.kind == ModalKind::Transpose || view.kind == ModalKind::LearnConflict) {
        c.label(32, 55, 256, view.target, p.text);
        for (int i = 0; i < 2 && !view.fields[i].empty(); ++i) {
            const int y = 68 + 14 * i;
            const bool selected = i == view.field;
            c.box(32, y, 256, 12, p.card, selected ? ink : p.border);
            c.label(35, y + 1, 250, (selected ? "> " : "  ") + view.fields[i], selected ? ink : p.text);
        }
        c.label(33, 98, 254, view.loss, p.peach);
        c.label(33, 111, 254, view.hint, p.muted);
    } else if (view.kind == ModalKind::EngineReset) {
        c.label(32, 55, 256, view.target + " / " + view.scope, p.text);
        scrollbar(c, 291, 69, 36, 3, view.first, view.total, ink);
        for (int i = 0; i < 3 && !view.fields[i].empty(); ++i)
            c.label(34, 69 + 12 * i, 250, view.fields[i], p.text);
        c.label(34, 109, 200, "Stored Base and overrides replaced", p.peach);
        c.label(228, 109, 60, view.hint, p.muted, GfxFont::kDinaCompact, Align::Right);
    } else if (view.kind == ModalKind::Text) {
        c.box(32, 69, 256, 20, p.card, ink);
        c.label(36, 73, 248, view.target, p.text);
        c.label(36, 99, 248, view.hint, p.muted);
    } else if (view.kind == ModalKind::Loading) {
        c.label(34, 64, 252, view.target.empty() ? std::string("Loading...") : view.target, p.text);
        const int bar_x = 34, bar_y = 88, bar_w = 252, bar_h = 9;
        c.box(bar_x, bar_y, bar_w, bar_h, p.card, p.border);
        const float clamped = std::clamp(view.progress, 0.0f, 1.0f);
        const int fill = int(std::lround(float(bar_w - 2) * clamped));
        if (fill > 0) c.gfx.fillRect(bar_x + 1, bar_y + 1, fill, bar_h - 2, p.mint);
        if (!view.hint.empty()) c.label(34, 108, 252, view.hint, p.muted);
        return;
    } else {
        c.label(34, 60, 252, "TARGET " + view.target, p.text);
        c.label(34, 73, 252, "SCOPE  " + (view.scope.empty() ? view.target : view.scope), p.text);
        const auto loss = "LOSS   " + view.loss;
        size_t split = loss.size();
        if (split > 42) {
            split = loss.rfind(' ', 42);
            if (split == std::string::npos) split = 42;
        }
        c.label(34, 87, 252, std::string_view(loss).substr(0, split), p.peach);
        if (split < loss.size()) c.label(34, 98, 252, std::string_view(loss).substr(split), p.peach);
    }
    const int y = view.kind == ModalKind::Quantize ? 132 : 126;
    const int height = view.kind == ModalKind::Quantize ? 14 : 17;
    c.box(32, y, 120, height, p.card, p.border);
    c.box(168, y, 120, height, dim, ink);
    c.label(32, y + 2, 120, "ESC  CANCEL", p.text, GfxFont::kDinaCompact, Align::Center);
    c.label(168, y + 2, 120, "OK  DO IT", ink, GfxFont::kDinaCompact, Align::Center);
    c.gfx.fillRect(191, y + 4, 1, 5, ink);
    c.gfx.fillRect(187, y + 8, 5, 1, ink);
    c.gfx.drawPixel(188, y + 7, ink);
    c.gfx.drawPixel(188, y + 9, ink);
}

void tracks_screen(const Canvas& c, const TrackView& v) {
    const auto& p = c.p;
    const auto& tv = v.tracks;
    const auto outline = focus_outline(p.mint);
    c.gfx.drawRect(2, 35, 316, 117, !tv.filter_focus ? outline : p.border);
    if (tv.row_count == 0) {
        c.label(10, 52, 300, "No matching tracks", p.muted);
    }
    scrollbar(c, 318, 37, 114, TracksView::kRowsPerPage, tv.page * TracksView::kRowsPerPage, tv.filtered_tracks, p.mint);
    for (int i = 0; i < tv.row_count; ++i) {
        const auto& row = tv.rows[i];
        const int y = 37 + i * 19;
        const bool sel = row.selected;
        const auto accent = row.type == model::TrackType::Plugin ? p.mint :
            row.type == model::TrackType::Audio ? p.yellow :
            row.type == model::TrackType::Midi ? p.purple :
            (row.type == model::TrackType::Drums || row.mono) ? p.peach : p.cyan;
        const auto fill = sel ? (tv.reorder_mode ? p.yellowDim : p.card) : p.bg;
        const auto border = sel ? (tv.reorder_mode ? p.yellow : tv.filter_focus ? p.borderStrong : outline) : p.border;
        c.box(4, y, 312, 17, fill, border);

        const std::string num = (row.track_number < 10 ? "0" : "") + std::to_string(row.track_number);
        c.label(7, y + 4, 12, num, sel ? p.peach : p.muted);

        const auto dot = row.muted ? p.red : row.soloed ? p.cyan : row.active ? p.mint : p.muted;
        c.gfx.fillRect(21, y + 6, 5, 5, dot);

        c.label(29, y + 4, 54, row.name, sel ? p.text : p.text);

        c.box(85, y + 3, 23, 11, p.panel, accent);
        c.label(86, y + 4, 21, row.type_badge, accent, GfxFont::kDinaCompact, Align::Center);

        c.label(111, y + 4, 36, row.engine_label, p.muted);

        const auto start_ink = row.start_queued ? p.yellow :
            row.playing ? p.mint : row.start_song ? p.yellow :
            row.start_pattern == "--" ? p.muted : p.cyan;
        if (row.start_play_icon) {
            c.play(150, y + 5, start_ink);
            c.label(156, y + 4, 26, row.start_pattern, start_ink);
        } else {
            c.label(149, y + 4, 34, row.start_pattern, start_ink);
        }

        if (row.type == model::TrackType::Drums) {
            c.label(185, y + 4, 28, "-", p.muted, GfxFont::kDinaCompact, Align::Center);
        } else if (row.transpose != 0) {
            const bool warn = row.skipped_notes > 0;
            const std::string badge = (row.transpose > 0 ? "+" : "") + std::to_string(row.transpose) +
                (warn ? "!" : "");
            c.box(185, y + 3, 28, 11, warn ? p.yellowDim : p.cyanDim, warn ? p.yellow : p.cyan);
            c.label(186, y + 4, 26, badge, warn ? p.yellow : p.cyan, GfxFont::kDinaCompact, Align::Center);
        }

        c.gfx.fillRect(215, y + 5, 32, 6, p.bg);
        if (row.steps > 0 && row.step > 0) {
            const int fill_w = std::clamp(int(std::lround(32.0 * double(row.step) / double(row.steps))), 1, 32);
            c.gfx.fillRect(215, y + 5, fill_w, 6, accent);
        }

        c.gfx.fillRect(249, y + 7, 21, 3, p.bg);
        if (row.peak > 1e-4f) {
            const float norm = std::clamp(std::sqrt(row.peak), 0.0f, 1.0f);
            const int mw = int(std::lround(21.0f * norm));
            if (mw > 0) {
                const auto mcol = row.peak >= 0.98f ? p.red : row.peak >= 0.7f ? p.yellow : p.mint;
                c.gfx.fillRect(249, y + 7, mw, 3, mcol);
            }
        }

        const std::string step_str = (row.step < 10 ? "0" : "") + std::to_string(row.step) + "/" +
            std::to_string(row.steps);
        c.label(272, y + 4, 42, step_str, sel ? p.peach : p.muted, GfxFont::kDinaCompact, Align::Right);
    }
    if (!tv.notice.empty()) {
        c.box(44, 138, 232, 13, p.panel, p.peach);
        c.label(48, 140, 224, tv.notice, p.peach, GfxFont::kDinaCompact, Align::Center);
    }
}

void mixer_screen(const Canvas& c, const TrackView& v) {
    const auto& p = c.p;
    const auto& mv = v.mixer;
    const auto pan_outline = focus_outline(p.cyan);
    const auto lvl_outline = focus_outline(p.peach);
    for (int i = 0; i < 8; ++i) {
        const auto& strip = mv.strips[i];
        const int x = 4 + i * 39;
        if (strip.empty) {
            c.box(x, 37, 37, 113, p.bg, p.border);
            c.label(x + 1, 40, 35, strip.label, p.muted, GfxFont::kDinaCompact, Align::Center);
            continue;
        }
        const bool sel = strip.selected;
        const bool active = sel && !mv.master_focus;
        const auto strip_col = strip.muted ? p.muted : strip.soloed ? p.cyan :
            strip.type == model::TrackType::Plugin ? p.mint :
            strip.type == model::TrackType::Audio ? p.yellow :
            strip.type == model::TrackType::Midi ? p.purple :
            (strip.type == model::TrackType::Drums || strip.mode == model::SeqViewMode::Mono) ? p.peach : p.cyan;
        c.box(x, 37, 37, 113, p.card, active ? focus_outline(p.text) : sel ? p.borderStrong : p.border);
        c.label(x + 1, 40, 35, strip.label, sel ? p.peach : p.muted, GfxFont::kDinaCompact, Align::Center);

        // Top Pan bar (x+5..x+32, y=51..57)
        if (active && mv.pan_focus) c.box(x + 3, 49, 31, 10, p.cyanDim, pan_outline);
        c.gfx.fillRect(x + 5, 52, 27, 4, p.bg);
        c.gfx.fillRect(x + 18, 51, 1, 6, p.border);
        const int pan_px = x + 5 + int(std::lround(23.0 * double(strip.pan + 50) / 100.0));
        c.gfx.fillRect(pan_px, 51, 4, 6, active && mv.pan_focus ? pan_outline : p.cyan);

        // Vertical Level fader (x+13..x+24, y=61..119)
        if (active && !mv.pan_focus) c.box(x + 11, 60, 15, 60, p.bg, lvl_outline);
        else c.gfx.fillRect(x + 13, 61, 11, 58, p.bg);
        const int fh = int(std::lround(56.0 * double(strip.level) / 100.0));
        if (fh > 0) c.gfx.fillRect(x + 14, 118 - fh, 9, fh, strip_col);
        c.gfx.fillRect(x + 14, std::max(61, 118 - fh - 2), 9, 2, p.text);

        // Live peak meter bar beside fader (x+27..x+31, y=61..119)
        c.gfx.fillRect(x + 27, 61, 4, 58, p.bg);
        const float norm = strip.peak <= 0.0f ? 0.0f : std::clamp(std::sqrt(strip.peak), 0.0f, 1.0f);
        const int mh = int(std::lround(56.0f * norm));
        if (mh > 0) {
            const auto mcol = strip.peak >= 0.98f ? p.red : strip.peak >= 0.7f ? p.yellow : p.mint;
            c.gfx.fillRect(x + 28, 118 - mh, 2, mh, mcol);
            c.gfx.fillRect(x + 27, std::max(61, 118 - mh - 1), 4, 2, p.text);
        }

        // Numeric level 0-100
        c.label(x + 1, 122, 35, std::to_string(strip.level), sel ? p.text : p.muted, GfxFont::kDinaCompact, Align::Center);

        // Bottom status button: 1 ON / 4 MT / 6 SL
        const char* st = strip.muted ? "MT" : strip.soloed ? "SL" : "ON";
        const auto st_col = strip.muted ? p.red : strip.soloed ? p.cyan : p.mint;
        const auto st_bg = strip.muted ? p.redDim : strip.soloed ? p.cyanDim : p.mintDim;
        c.box(x + 4, 134, 29, 12, st_bg, st_col);
        c.label(x + 4, 135, 29, std::to_string(i + 1) + " " + st, st_col, GfxFont::kDinaCompact, Align::Center);
    }
}

void song_screen(const Canvas& c, const TrackView& v) {
    const auto& p = c.p;
    const auto& sv = v.song_matrix;
    const auto cell_outline = focus_outline(p.cyan);
    const auto hdr_outline = focus_outline(p.peach);

    // Matrix header bar (x=6..314, y=36..49)
    c.box(6, 36, 308, 13, p.panel, p.border);
    c.label(9, 38, 98, "SEC (LENxREP)", sv.header_focus ? p.peach : p.muted);
    for (int col = 0; col < 8; ++col) {
        const int cx = 112 + col * 25;
        const bool active_col = !sv.header_focus && col == sv.focus_col && sv.track_exists[col];
        const auto col_ink = !sv.track_exists[col] ? p.border : active_col ? p.cyan : p.muted;
        c.label(cx, 38, 23, "T" + std::to_string(sv.track_numbers[col]), col_ink,
                GfxFont::kDinaCompact, Align::Center);
    }

    if (sv.total_sections == 0) {
        c.box(6, 52, 308, 93, p.card, p.border);
        c.label(10, 91, 300, "No song sections - press 4 +SCT to add", p.muted,
                GfxFont::kDinaCompact, Align::Center);
    } else {
        // Optional vertical scrollbar when > 5 sections exist
        scrollbar(c, 2, 52, 93, SongView::kVisibleRows, sv.first_row, sv.total_sections,
                  sv.header_focus ? p.peach : p.mint);

        for (int r = 0; r < sv.row_count; ++r) {
            const auto& row = sv.rows[r];
            const int y = 52 + r * 19;

            // Left Section Header box (x=6..108, w=102, h=17)
            const bool hdr_sel = row.selected && sv.header_focus;
            const auto hdr_fill = row.playing ? p.mintDim : hdr_sel ? p.peachDim : p.card;
            const auto hdr_border = hdr_sel ? hdr_outline : row.playing ? p.mint :
                row.selected ? p.borderStrong : p.border;
            c.box(6, y, 102, 17, hdr_fill, hdr_border);

            const std::string idx_str = std::to_string(row.index + 1);
            const int idx_w = int(idx_str.size()) * 6;
            c.label(8, y + 4, idx_w, idx_str, row.playing ? p.mint : row.selected ? p.peach : p.muted);
            int name_x = 8 + idx_w + 2;
            if (row.playing) {
                c.play(name_x, y + 5, p.mint);
                name_x += 6;
            }

            const std::string steps_str = std::to_string(row.steps);
            const std::string rep_str = std::to_string(row.repeats);
            const int rep_w = int(rep_str.size()) * 6;
            const int steps_w = int(steps_str.size()) * 6;
            const int rep_x = 106 - rep_w;
            const int x_x = rep_x - 6;
            const int steps_x = x_x - steps_w;
            const int name_w = std::max(0, steps_x - name_x - 2);
            if (name_w >= 6) {
                c.label(name_x, y + 4, name_w, row.name,
                        row.playing ? p.mint : row.selected ? p.text : p.text);
            }
            const auto len_ink = hdr_sel && sv.header_field == 0 ? p.peach :
                row.playing ? p.mint : p.muted;
            const auto rep_ink = hdr_sel && sv.header_field == 1 ? p.peach :
                row.playing ? p.mint : p.muted;
            c.label(steps_x, y + 4, steps_w, steps_str, len_ink);
            c.label(x_x, y + 4, 6, "x", p.muted);
            c.label(rep_x, y + 4, rep_w, rep_str, rep_ink);

            // 8 Track launch cells (cx = 112 + col*25, w=23, h=17)
            for (int col = 0; col < 8; ++col) {
                const auto& cell = row.cells[col];
                const int cx = 112 + col * 25;
                if (!cell.exists) {
                    c.box(cx, y, 23, 17, p.bg, p.border);
                    continue;
                }
                const bool cur = cell.focused && !sv.header_focus;
                const auto fill = cell.silent_continue ? p.yellowDim : cur ? p.cyanDim : p.card;
                const auto border = cur ? (cell.silent_continue ? p.text : cell_outline) :
                    cell.silent_continue ? p.yellow : p.border;
                c.box(cx, y, 23, 17, fill, border);

                if (cell.mode == model::SectionMode::Stop) {
                    c.gfx.fillRect(cx + 10, y + 7, 3, 3, p.muted);
                } else if (cell.mode == model::SectionMode::Pattern) {
                    c.label(cx + 1, y + 4, 21, cell.label, p.cyan, GfxFont::kDinaCompact, Align::Center);
                } else if (cell.mode == model::SectionMode::Chain) {
                    c.label(cx + 1, y + 4, 21, "CH", p.purple, GfxFont::kDinaCompact, Align::Center);
                } else if (cell.silent_continue) {
                    c.queue(cx + 4, y + 6, p.yellow);
                    c.empty_set(cx + 13, y + 5, p.yellow);
                } else {
                    c.queue(cx + 8, y + 6, p.mint);
                }
            }
        }
    }

    if (!sv.notice.empty()) {
        c.box(44, 138, 232, 13, p.panel, p.peach);
        c.label(48, 140, 224, sv.notice, p.peach, GfxFont::kDinaCompact, Align::Center);
    }
}

void patch_manager_screen(const Canvas& c, const PatchManagerView& view) {
    const auto& p = c.p;
    if (view.library.visible) {
        eng_browser_screen(c, view.library, true);
        return;
    }
    c.label(7, 49, 306, view.heading, p.muted);
    for (size_t i = 0; i < view.rows.size(); ++i) {
        const int y = 61 + 11 * int(i);
        const bool active = view.focus == int(i);
        if (active) c.box(4, y - 1, 312, 11, p.cyanDim, focus_outline(p.cyan));
        c.label(8, y, 304, view.rows[i], active ? p.cyan : p.text);
    }
    scrollbar(c, 317, 60, 66, int(view.rows.size()), view.first, view.total, p.cyan);
    c.label(7, 129, 306, view.hint, p.muted);
    c.label(7, 142, 306, view.status, p.peach);
}

void learn_manager_screen(const Canvas& c, const TrackView& v) {
    const auto& p = c.p;
    const auto& lm = v.learn_manager;
    const auto focus_bdr = focus_outline(p.tool);

    // Full-screen top bar (y=19..31, 13px high): title + filter left + learn scope right.
    std::string filter_label;
    if (lm.channel_filter == 0)
        filter_label = "ALL (" + std::to_string(lm.total_all) + ")";
    else if (lm.channel_filter == 17)
        filter_label = "I2C (" + std::to_string(lm.total_rows) + "/" + std::to_string(lm.total_all) + ")";
    else if (lm.channel_filter == 18)
        filter_label = "OUT (" + std::to_string(lm.total_rows) + "/" + std::to_string(lm.total_all) + ")";
    else if (lm.channel_filter == 19)
        filter_label = "BTN (" + std::to_string(lm.total_rows) + "/" + std::to_string(lm.total_all) + ")";
    else
        filter_label = "CH" + std::string(lm.channel_filter < 10 ? "0" : "") + std::to_string(lm.channel_filter) +
            " (" + std::to_string(lm.total_rows) + "/" + std::to_string(lm.total_all) + ")";

    c.box(4, 19, 194, 12, lm.filter_focus ? p.toolDim : p.card, lm.filter_focus ? focus_bdr : p.tool);
    c.label(8, 20, 68, "MAP MGR", p.tool, GfxFont::kDinaBold);
    c.label(78, 20, 74, filter_label, lm.filter_focus ? p.text : p.muted);
    c.label(154, 20, 40, "TAB:F", p.muted, GfxFont::kDinaCompact, Align::Right);

    const std::string scope_label = lm.learn_all_channels ? "LRN: ALL CH" : "LRN: TRK CH";
    c.box(202, 19, 114, 12, lm.learn_all_channels ? p.toolDim : p.card,
          lm.learn_all_channels ? p.tool : p.border);
    c.label(204, 20, 110, scope_label, lm.learn_all_channels ? p.tool : p.muted,
            GfxFont::kDinaCompact, Align::Center);

    // Column headers (y=33..42).
    c.label(6, 33, 20, "SCP", lm.edit_field == 5 ? p.tool : p.muted);
    c.label(27, 33, 22, "SRC", lm.edit_field == 3 ? p.tool : p.muted);
    c.label(51, 33, 34, "CTL", lm.edit_field == 2 ? p.tool : p.muted);
    c.label(88, 33, 127, "TARGET", p.muted);
    c.label(217, 33, 46, "DEPTH", lm.edit_field == 0 ? p.tool : p.muted, GfxFont::kDinaCompact, Align::Right);
    c.label(266, 33, 46, "OFFS", lm.edit_field == 1 ? p.tool : p.muted, GfxFont::kDinaCompact, Align::Right);

    if (lm.row_count == 0) {
        c.box(4, 44, 312, 97, p.panel, p.border);
        const std::string empty = lm.channel_filter == 0
            ? "No mappings yet"
            : lm.channel_filter == 17 ? "No I2C mappings"
            : lm.channel_filter == 18 ? "No 8ENC -> MIDI OUT mappings"
            : lm.channel_filter == 19 ? "No button or CardKB mappings"
            : ("No mappings on CH " + std::to_string(lm.channel_filter));
        c.label(10, 62, 300, empty, p.text, GfxFont::kDinaCompact, Align::Center);
        c.label(10, 80, 300, "ENG/FX LRN binds synth & FX params to CC or 8ENC", p.muted, GfxFont::kDinaCompact, Align::Center);
        c.label(10, 96, 300, "Press ADD to bind Mixer, FX Bypass, Transport, Nav, MIDI OUT", p.tool, GfxFont::kDinaCompact, Align::Center);
        c.label(10, 112, 300, "FILTER cycles filter   Ctrl+M closes Map Manager", p.muted, GfxFont::kDinaCompact, Align::Center);
    } else {
        for (int i = 0; i < lm.row_count; ++i) {
            const auto& row = lm.rows[i];
            const int y = 44 + i * 14;
            const bool sel = row.selected;
            const auto row_fill = sel ? (row.learning ? p.peachDim : p.card) : p.bg;
            const auto row_bdr = sel ? (row.learning ? p.peach : lm.filter_focus ? p.borderStrong : focus_bdr) : p.border;
            c.box(4, y, 312, 13, row_fill, row_bdr);

            const bool scp_active = sel && !lm.filter_focus && lm.edit_field == 5;
            const auto scp_ink = scp_active ? p.yellow : (row.is_midi_out ? p.purple : (row.is_discrete || row.global_macro) ? p.mint : p.tool);
            if (scp_active) c.box(5, y + 1, 20, 11, p.toolDim, p.tool);
            c.label(6, y + 2, 18, row.scope_badge, scp_ink);

            const bool ch_active = sel && !lm.filter_focus && lm.edit_field == 3;
            if (ch_active) c.box(26, y + 1, 24, 11, p.toolDim, p.tool);
            const auto ch_ink = ch_active ? p.yellow : (row.is_i2c ? p.tool : row.explicit_channel ? p.purple : p.muted);
            c.label(27, y + 2, 22, row.ch_text, ch_ink);

            const bool ctl_active = sel && !lm.filter_focus && lm.edit_field == 2;
            const auto ctl_ink = row.learning ? p.peach : ctl_active ? p.yellow
                : (row.shared_count > 1 ? p.mint : row.is_midi_out ? p.purple : row.is_discrete ? p.mint : p.tool);
            if (ctl_active) c.box(50, y + 1, 32, 11, p.toolDim, p.tool);
            c.label(51, y + 2, 31, row.ctl_text, ctl_ink);
            if (row.has_led) {
                c.gfx.fillRect(83, y + 2, 3, 9, IGfxColor(row.led_rgb & 0xFFFFFFu));
            }

            c.label(88, y + 2, 127, row.target, sel ? p.text : p.muted);

            const bool d_active = sel && !lm.filter_focus && lm.edit_field == 0 && !row.is_discrete;
            const bool o_active = sel && !lm.filter_focus && lm.edit_field == 1 && !row.is_discrete;
            if (d_active) c.box(217, y + 1, 46, 11, p.toolDim, p.tool);
            if (o_active) c.box(266, y + 1, 46, 11, p.toolDim, p.tool);
            c.label(218, y + 2, 44, row.depth_text,
                    row.is_discrete ? p.mint : d_active ? p.tool : (row.depth < 0.0f ? p.peach : p.text),
                    GfxFont::kDinaCompact, Align::Right);
            c.label(267, y + 2, 44, row.offset_text,
                    row.is_discrete ? p.muted : o_active ? p.tool : (std::abs(row.offset) > 0.005f ? p.yellow : p.text),
                    GfxFont::kDinaCompact, Align::Right);
        }
    }

    scrollbar(c, 317, 44, 97, LearnManagerView::kVisibleRows, lm.first, lm.total_rows, p.tool);
    if (!lm.notice.empty()) {
        c.label(6, 144, 308, lm.notice, p.peach);
    } else if (lm.row_count > 0 && lm.selected_has_led) {
        const bool src_active = !lm.filter_focus && lm.edit_field == 4;
        const bool led_active = !lm.filter_focus && lm.edit_field == 6;
        if (src_active) c.box(4, 143, 112, 11, p.toolDim, p.tool);
        c.label(6, 144, 108, lm.source_prefix + lm.selected_source, src_active ? p.yellow : p.tool);

        if (led_active) c.box(118, 143, 90, 11, p.toolDim, p.tool);
        else c.box(118, 143, 90, 11, p.card, p.border);
        c.gfx.fillRect(121, 145, 7, 7, IGfxColor(lm.selected_led_rgb & 0xFFFFFFu));
        c.gfx.drawRect(121, 145, 7, 7, p.border);
        c.label(131, 144, 75, "LED:" + lm.selected_led_name, led_active ? p.yellow : p.text);

        c.label(210, 144, 104, (led_active || src_active || lm.edit_field == 3) ? "OK:Pick B/M:Set" : lm.formula,
                (led_active || src_active || lm.edit_field == 3) ? p.tool : p.muted, GfxFont::kDinaCompact, Align::Right);
    } else if (lm.row_count > 0) {
        const bool src_active = !lm.filter_focus && lm.edit_field == 4;
        if (src_active) c.box(4, 143, 180, 11, p.toolDim, p.tool);
        c.label(6, 144, 176, lm.source_prefix + lm.selected_source, src_active ? p.yellow : p.tool);
        c.label(186, 144, 128, (src_active || lm.edit_field == 3) ? "OK:Pick  B/M:Set" : lm.formula,
                (src_active || lm.edit_field == 3) ? p.tool : p.muted, GfxFont::kDinaCompact, Align::Right);
    } else {
        c.label(6, 144, 308, "Esc or Ctrl+M returns", p.muted);
    }

    if (lm.led_picker.visible) {
        const auto& lp = lm.led_picker;
        c.box(12, 22, 296, 128, p.panel, p.tool);
        c.label(18, 24, 90, "LED COLOR", p.tool, GfxFont::kDinaBold);
        c.label(112, 25, 96, lp.target_label, p.text);
        c.label(212, 25, 90, "TAB:PANE", p.muted, GfxFont::kDinaCompact, Align::Right);

        // Left pane: Auto + named presets list.
        c.box(18, 38, 124, 96, p.bg, !lp.rgb_pane ? focus_bdr : p.border);
        c.label(22, 40, 110, "PRESETS", !lp.rgb_pane ? p.tool : p.muted, GfxFont::kDinaBold);
        const int total_presets = int(model::kI2cLedPresets.size());
        for (int i = 0; i < LedColorPickerView::kVisiblePresets && lp.preset_first + i < total_presets; ++i) {
            const int idx = lp.preset_first + i;
            const int y = 53 + i * 13;
            const bool sel = (idx == lp.preset_index);
            if (sel) c.box(20, y, 117, 12, !lp.rgb_pane ? p.toolDim : p.card, !lp.rgb_pane ? p.tool : p.borderStrong);
            const uint32_t raw = model::kI2cLedPresets[idx].color;
            const uint32_t rgb24 = (raw == model::kI2cLedAuto) ? lp.auto_rgb : (raw & 0xFFFFFFu);
            c.gfx.fillRect(23, y + 2, 8, 8, IGfxColor(rgb24 & 0xFFFFFFu));
            c.gfx.drawRect(23, y + 2, 8, 8, p.border);
            c.label(35, y + 1, 98, model::kI2cLedPresets[idx].name,
                    sel ? (!lp.rgb_pane ? p.yellow : p.text) : p.text);
        }
        scrollbar(c, 139, 53, 78, LedColorPickerView::kVisiblePresets, lp.preset_first, total_presets, p.tool);

        // Right pane: RGB custom color swatch + 3 sliders.
        c.box(146, 38, 156, 96, p.bg, lp.rgb_pane ? focus_bdr : p.border);
        c.label(152, 40, 144, "RGB CUSTOM", lp.rgb_pane ? p.tool : p.muted, GfxFont::kDinaBold);
        const auto cur_sw = IGfxColor((uint32_t(lp.r) << 16) | (uint32_t(lp.g) << 8) | uint32_t(lp.b));
        c.gfx.fillRect(152, 53, 46, 18, cur_sw);
        c.gfx.drawRect(152, 53, 46, 18, p.borderStrong);
        char hex_buf[16];
        std::snprintf(hex_buf, sizeof hex_buf, "#%02X%02X%02X", unsigned(lp.r), unsigned(lp.g), unsigned(lp.b));
        c.label(204, 53, 92, hex_buf, p.text, GfxFont::kDinaBold);
        c.label(204, 63, 92, lp.is_auto ? "AUTO MODE" : "CUSTOM RGB", lp.is_auto ? p.tool : p.mint);

        const uint8_t vals[3] = {lp.r, lp.g, lp.b};
        const char* tags[3] = {"R", "G", "B"};
        const IGfxColor bar_cols[3] = {
            IGfxColor(0xEB4040u),
            IGfxColor(0x38D45Cu),
            IGfxColor(0x4094FFu)
        };
        for (int ch = 0; ch < 3; ++ch) {
            const int y = 78 + ch * 17;
            const bool active = lp.rgb_pane && lp.rgb_channel == ch;
            c.label(152, y + 1, 10, tags[ch], active ? p.yellow : p.muted, GfxFont::kDinaBold);
            c.box(164, y, 102, 11, p.card, active ? focus_bdr : p.border);
            const int fill_w = (int(vals[ch]) * 98 + 127) / 255;
            if (fill_w > 0) c.gfx.fillRect(166, y + 2, fill_w, 7, bar_cols[ch]);
            c.label(268, y + 1, 30, std::to_string(vals[ch]), active ? p.yellow : p.text,
                    GfxFont::kDinaCompact, Align::Right);
        }

        c.label(18, 137, 284, "F/X sel  Z/C/K/N adj  Tab pane  OK apply  Esc cancel",
                p.muted, GfxFont::kDinaCompact, Align::Center);
    } else if (lm.source_picker.visible) {
        const auto& sp = lm.source_picker;
        c.box(12, 22, 296, 128, p.panel, p.tool);
        c.label(18, 24, 112, sp.title, p.tool, GfxFont::kDinaBold);
        c.label(132, 25, 114, sp.target_label, p.text);
        c.label(248, 25, 54, "Z/C:COL", p.muted, GfxFont::kDinaCompact, Align::Right);

        // Left column: Bus / Category list.
        c.box(18, 38, 86, 96, p.bg, !sp.right_focus ? focus_bdr : p.border);
        c.label(22, 40, 78, sp.left_header, !sp.right_focus ? p.tool : p.muted, GfxFont::kDinaBold);
        for (int i = 0; i < sp.cat_count; ++i) {
            const auto& cat = sp.categories[i];
            const int y = 53 + i * 13;
            if (cat.selected)
                c.box(20, y, 81, 12, !sp.right_focus ? p.toolDim : p.card, !sp.right_focus ? p.tool : p.borderStrong);
            c.label(23, y + 1, 56, cat.name, cat.selected ? (!sp.right_focus ? p.yellow : p.text) : p.text);
            c.label(79, y + 1, 19, std::to_string(cat.count), p.muted, GfxFont::kDinaCompact, Align::Right);
        }
        scrollbar(c, 102, 53, 78, SourcePickerView::kVisibleCategories, sp.cat_first, sp.cat_total, p.tool);

        // Right column: Devices / Targets in selected category.
        c.box(108, 38, 194, 96, p.bg, sp.right_focus ? focus_bdr : p.border);
        c.label(112, 40, 184, sp.right_header, sp.right_focus ? p.tool : p.muted, GfxFont::kDinaBold);
        for (int i = 0; i < sp.item_count; ++i) {
            const auto& it = sp.items[i];
            const int y = 53 + i * 13;
            if (it.selected)
                c.box(110, y, 188, 12, sp.right_focus ? p.toolDim : p.card, sp.right_focus ? p.tool : p.borderStrong);
            c.label(113, y + 1, 146, it.label, it.selected ? (sp.right_focus ? p.yellow : p.text) : p.text);
            const auto st_ink = (it.status == "LINK" || it.status == "TGL") ? p.mint
                : it.status == "MISS" ? p.peach
                : it.status == "RNG" ? p.tool
                : it.status == "TRG" ? p.yellow
                : it.status == "OUT" ? p.purple
                : p.muted;
            c.label(260, y + 1, 35, it.status, st_ink, GfxFont::kDinaCompact, Align::Right);
        }
        scrollbar(c, 300, 53, 78, SourcePickerView::kVisibleItems, sp.item_first, sp.item_total, p.tool);

        c.label(18, 137, 284, "F/X sel  Z/C/Tab col  OK pick  Esc cancel",
                p.muted, GfxFont::kDinaCompact, Align::Center);
    }
}

void i2c_devices_screen(const Canvas& c, const TrackView& v) {
    const auto& p = c.p;
    const auto& idv = v.i2c_devices;
    const auto focus_bdr = focus_outline(p.tool);

    // Top bar (y=19..31): title, bus, Grove power, PaHUB2.1 status.
    c.box(4, 19, 312, 12, p.panel, p.tool);
    c.label(8, 20, 82, "I2C DEVICES", p.tool, GfxFont::kDinaBold);
    c.label(92, 20, 68, idv.bus, idv.enabled ? p.text : p.muted);
    const std::string grove_txt = idv.enabled ? (idv.grove_powered ? "5V:ON" : "5V:--") : "OFF";
    c.label(162, 20, 42, grove_txt, idv.grove_powered ? p.mint : p.muted);
    char hub_buf[24]{};
    if (idv.hub_detected) std::snprintf(hub_buf, sizeof(hub_buf), "PaHUB 0x%02X", idv.hub_address);
    else std::snprintf(hub_buf, sizeof(hub_buf), "DIRECT");
    c.label(210, 20, 102, hub_buf, idv.hub_detected ? p.tool : p.muted, GfxFont::kDinaCompact, Align::Right);

    // Column headers (y=33..42).
    c.label(6, 33, 28, "PORT", p.muted);
    c.label(36, 33, 34, "TYPE", p.muted);
    c.label(72, 33, 46, "ID", p.muted);
    c.label(122, 33, 36, "STAT", p.muted);
    c.label(162, 33, 150, "STEP / ROUTES / LIVE", p.muted);

    if (idv.row_count == 0) {
        c.box(4, 44, 312, 97, p.panel, p.border);
        const std::string msg = idv.enabled
            ? (idv.hub_detected ? "PaHUB detected - no 8ENC or CardKB found" : "Waiting for 8ENC or CardKB on " + idv.bus)
            : "I2C disabled (press I2C to enable)";
        c.label(10, 66, 300, msg, p.text, GfxFont::kDinaCompact, Align::Center);
        c.label(10, 86, 300, "Plug Unit 8Encoder (0x41) or CardKB (0x5F)", p.muted, GfxFont::kDinaCompact, Align::Center);
        c.label(10, 102, 300, "directly or via PaHUB2.1 (0x70-0x77), then SCN", p.tool, GfxFont::kDinaCompact, Align::Center);
    } else {
        for (int i = 0; i < idv.row_count; ++i) {
            const auto& row = idv.rows[i];
            const int y = 44 + i * 14;
            const bool sel = row.selected;
            c.box(4, y, 312, 13, sel ? p.toolDim : p.bg, sel ? focus_bdr : p.border);
            c.label(6, y + 2, 28, row.port, sel ? p.tool : p.text);
            c.label(36, y + 2, 34, row.kind, row.is_encoder ? p.tool : p.purple);
            c.label(72, y + 2, 46, row.id, p.muted);
            c.label(122, y + 2, 36, row.status, row.connected ? p.mint : p.peach);
            c.label(162, y + 2, 150, row.detail, sel ? p.text : p.muted);
        }
    }

    scrollbar(c, 317, 44, 97, I2cDevicesView::kVisibleRows, idv.first, idv.total_rows, p.tool);
    if (!idv.notice.empty()) {
        c.label(6, 144, 308, idv.notice, p.peach);
    } else {
        c.label(6, 144, 308, "STP/Enter: step  Push dial: Fine  MAP: routes", p.muted);
    }
}

void seq_settings_screen(const Canvas& c, const TrackView& v) {
    const auto& p = c.p;
    const auto& sv = v.seq_settings;
    const auto focus_bdr = focus_outline(p.tool);

    c.box(4, 19, 312, 12, p.panel, p.tool);
    c.label(8, 20, 120, "SEQ SETTINGS", p.tool, GfxFont::kDinaBold);
    c.label(132, 20, 128, "SETUP > SEQ", p.muted);
    c.badge(262, 19, 54, sv.dirty ? "UNSAVED" : "SAVED",
            sv.dirty ? p.yellowDim : p.mintDim, sv.dirty ? p.yellow : p.mint);

    for (int i = 0; i < SeqSettingsView::kRowCount; ++i) {
        const auto& row = sv.rows[i];
        const int y = 36 + i * 20;
        const bool sel = row.selected;
        const bool is_gate = i == 0 || i == 1;
        const bool is_micro = i == 2 || i == 3;
        const auto val_fg = is_gate ? p.paramGate : is_micro ? p.paramMicro : p.cyan;
        const auto val_bg = is_gate ? p.paramGateDim : is_micro ? p.paramMicroDim : p.cyanDim;
        c.box(4, y, 312, 17, sel ? p.toolDim : p.card, sel ? focus_bdr : p.border);
        if (is_micro) {
            const std::string_view prefix = i == 2 ? "Normal " : "Fine ";
            const int px = 10 + int(prefix.size()) * 6;
            c.label(10, y + 4, px - 10, prefix, sel ? p.text : p.muted);
            c.mu_glyph(px, y + 3, sel ? p.text : p.muted);
            c.label(px + 6, y + 4, 120, "-timing Change", sel ? p.text : p.muted);
        } else {
            c.label(10, y + 4, 170, row.label, sel ? p.text : p.muted);
        }
        c.gfx.fillRect(184, y + 2, 126, 13, val_bg);
        c.label(186, y + 4, 122, row.value, val_fg, GfxFont::kDinaCompact, Align::Center);
        if (row.modified) c.gfx.fillRect(6, y + 6, 2, 5, p.yellow);
    }

    if (!sv.notice.empty()) {
        c.label(6, 141, 308, sv.notice, p.peach);
    } else {
        c.label(6, 141, 308, "F/X Row  Z/C or K/N/B/M Adjust  7 SAVE  Esc Back", p.muted);
    }
}

void help_screen(const Canvas& c, const HelpView& v) {
    const auto& p = c.p;
    c.box(2, 20, 316, 133, p.panel, p.cyan);
    c.label(7, 22, 28, "HELP", p.cyan, GfxFont::kDinaBold);
    c.label(37, 23, 152, v.topic_title, p.peach, GfxFont::kDinaCompact);
    c.box(192, 22, 34, 12, v.toc_focus ? p.cyanDim : p.card, v.toc_focus ? focus_outline(p.cyan) : p.border);
    c.label(192, 23, 34, "TOC", v.toc_focus ? p.cyan : p.muted, GfxFont::kDinaCompact, Align::Center);
    c.box(229, 22, 38, 12, !v.toc_focus ? p.cyanDim : p.card, !v.toc_focus ? focus_outline(p.cyan) : p.border);
    c.label(229, 23, 38, "BODY", !v.toc_focus ? p.cyan : p.muted, GfxFont::kDinaCompact, Align::Center);
    c.label(270, 23, 44, v.position_label, p.muted, GfxFont::kDinaCompact, Align::Right);
    c.gfx.fillRect(5, 36, 310, 1, p.border);

    for (int i = 0; i < v.row_count; ++i) {
        const auto& row = v.rows[i];
        const int y = 39 + i * 12;
        if (v.toc_focus) {
            if (row.section) {
                c.label(8, y + 1, 298, row.text, p.peach, GfxFont::kDinaBold);
            } else {
                if (row.selected) c.box(6, y, 302, 12, p.cyanDim, focus_outline(p.cyan));
                else if (i % 2 == 0) c.gfx.fillRect(6, y, 302, 12, p.card);
                if (row.current) c.label(10, y + 1, 10, "*", p.mint, GfxFont::kDinaBold);
                c.label(22, y + 1, 282, row.text, row.selected ? p.cyan : p.text, GfxFont::kDinaCompact);
            }
        } else {
            if (row.section) {
                c.label(8, y + 1, 298, row.text, p.peach, GfxFont::kDinaBold);
            } else {
                if (i % 2 == 0) c.gfx.fillRect(6, y, 302, 12, p.card);
                if (!row.key.empty()) {
                    c.label(8, y + 1, 66, row.key, p.cyan, GfxFont::kDinaCompact);
                    c.label(76, y + 1, 230, row.text, p.text, GfxFont::kDinaCompact);
                } else {
                    c.label(8, y + 1, 298, row.text, p.muted, GfxFont::kDinaCompact);
                }
            }
        }
    }

    scrollbar(c, 311, 39, 108, HelpView::kVisibleRows, v.first_row, v.total_rows, p.cyan);
}

void midi_monitor_screen(const Canvas& c, const MidiMonitorView& v) {
    const auto& p = c.p;
    c.box(2, 19, 316, 134, p.panel, p.tool);
    c.label(8, 21, 76, "MIDI LOG", p.tool, GfxFont::kDinaBold);
    cpu_readout(c, 87, 20, v.cpu_cores);
    c.label(204, 21, 108, "DROPPED " + std::to_string(v.dropped), v.dropped ? p.yellow : p.muted,
            GfxFont::kDinaCompact, Align::Right);

    constexpr std::string_view names[]{"ENDPOINT", "SRC", "CH"};
    constexpr int filter_x[]{6, 181, 235, 316};
    for (int i = 0; i < 3; ++i) {
        const int x = filter_x[i], width = filter_x[i + 1] - x - 2;
        const bool focus = i == v.focus;
        c.box(x, 35, width, 12, focus ? p.toolDim : p.card, focus ? focus_outline(p.tool) : p.border);
        c.label(x + 3, 36, width - 6, names[i], p.muted);
        const int offset = int(names[i].size() + 1) * c.gfx.textWidth("M");
        c.label(x + 3 + offset, 36, width - 6 - offset, v.filters[i], p.text);
    }
    c.gfx.drawRect(4, 49, 312, 102, v.focus < 0 ? focus_outline(p.tool) : p.border);
    constexpr const char* columns[]{"TIME", "I/O", "PORT", "SRC", "CH", "TYPE", "DATA"};
    constexpr int column_x[]{8, 57, 81, 161, 185, 205, 244, 315};
    for (size_t col = 0; col < std::size(columns); ++col)
        c.label(column_x[col], 51, column_x[col + 1] - column_x[col] - 1, columns[col], p.muted);
    if (!v.row_count) c.label(8, 72, 302, "No matching events", p.muted);
    for (int row = 0; row < v.row_count; ++row) {
        const int y = 62 + row * 12;
        if (row % 2 == 0) c.gfx.fillRect(6, y, 308, 12, p.card);
        for (size_t col = 0; col < v.rows[row].size(); ++col)
            c.label(column_x[col], y + 1, column_x[col + 1] - column_x[col] - 1, v.rows[row][col], p.text);
    }
    if (v.options.empty()) scrollbar(c, 316, 62, 84, MidiMonitorView::page_size, v.first, v.total, p.tool);
    if (!v.options.empty()) {
        c.box(6, 48, 308, 103, p.panel, p.tool);
        scrollbar(c, 312, 62, 84, 7, v.first_option, int(v.options.size()), p.tool);
        c.label(10, 50, 270, v.menu_title, p.tool, GfxFont::kDinaBold);
        for (int i = 0; i < 7 && i + v.first_option < int(v.options.size()); ++i) {
            const int option = i + v.first_option, y = 62 + i * 12;
            if (option == v.option) c.box(8, y, 304, 12, p.toolDim, focus_outline(p.tool));
            c.label(12, y + 1, 300, v.options[option], p.text);
        }
    }
}

void setup_screen(const Canvas& c, const TrackView& v) {
    const auto& p = c.p;
    const auto& s = v.setup;
    const auto focus_bdr = focus_outline(p.cyan);
    for (int i = 0; i < SetupView::kVisibleRows; ++i) {
        const int idx = s.first + i;
        if (idx >= SetupView::kRowCount) break;
        const int y = 20 + i * 12;
        const bool focused = idx == s.focus;
        const auto& row = s.rows[idx];
        c.box(4, y, 194, 11, focused ? p.cyanDim : p.card, focused ? focus_bdr : p.border);
        c.label(8, y + 1, 66, row.label, focused ? p.cyan : p.muted);
        const auto val_ink = focused ? p.text : (row.modified ? p.yellow : (row.active ? p.mint : p.text));
        c.label(75, y + 1, 112, row.value, val_ink, GfxFont::kDinaCompact, Align::Right);
    }
    scrollbar(c, 198, 20, 132, SetupView::kVisibleRows, s.first, SetupView::kRowCount, p.cyan);
    c.box(200, 20, 118, 131, p.panel, p.border);
    constexpr std::string_view title = "DIAGNOSTICS";
    c.label(206, 23, 106, title, p.mint, GfxFont::kDinaBold);
    if (s.dirty) c.label(209 + c.gfx.textWidth(title.data()), 23, 8, "*", p.peach);
    c.gfx.fillRect(203, 36, 112, 1, p.border);
    const auto draw_diag = [&](int y, std::string_view tag, const std::string& val, IGfxColor ink) {
        c.label(206, y, 26, tag, p.muted);
        c.label(232, y, 80, val, ink, GfxFont::kDinaCompact, Align::Right);
    };
    const auto bat_ink = v.battery.low ? p.red : (v.battery.charging ? p.mint : p.text);
    draw_diag(43, "BAT", s.diag_battery, bat_ink);
    draw_diag(61, "SYS", s.diag_cpu, p.text);
    draw_diag(79, "AUD", s.diag_audio, p.cyan);
    draw_diag(97, "MID", s.diag_midi, p.purple);
    draw_diag(115, "ENC", s.diag_encoder, p.peach);
    cpu_readout(c, 202, 136, s.cpu_cores);
}

void files_screen(const Canvas& c, const FilesView& v) {
    const auto& p = c.p;
    constexpr const char* tabs[]{"PROJECTS", "TEMPLATES", "WAV", "MIDI"};
    constexpr int x[]{6, 88, 177, 246};
    constexpr int widths[]{78, 85, 65, 68};
    c.box(0, 18, 320, 16, p.bg, p.bg);
    for (int i = 0; i < 4; ++i) {
        const bool current = i == v.tab;
        c.box(x[i], 19, widths[i], 13, current ? p.cyanDim : p.card,
              current ? (v.tabs_focused ? p.cyan : focus_outline(p.cyan)) : p.border);
        c.label(x[i], 20, widths[i], tabs[i], current ? p.cyan : p.muted, GfxFont::kDinaCompact, Align::Center);
    }

    c.box(6, 36, 174, 114, p.card, p.border);
    c.box(184, 36, 130, 114, p.panel, p.border);
    for (int i = 0; i < FilesView::kVisibleRows; ++i) {
        const int y = 40 + i * 17;
        const bool current = i == v.focus && v.total;
        if (current) c.box(9, y, 164, 15, p.cyanDim, v.tabs_focused ? focus_outline(p.cyan) : p.cyan);
        c.label(13, y + 2, 160, v.entries[i], current ? p.cyan : p.text);
    }
    scrollbar(c, 176, 40, 83, FilesView::kVisibleRows, v.first, v.total, c.p.filesScrollbar);
    c.label(11, 127, 164, v.notice, v.audition ? p.mint : p.peach, GfxFont::kDinaCompact);

    for (int i = 0; i < int(v.details.size()); ++i)
        c.label(190, 41 + i * 14, 118, v.details[i], p.text);
    c.label(190, 87, 118, "SYSTEM & I/O", p.peach);
    c.label(190, 102, 118, "Audio " + v.audio, p.cyan);
    c.label(190, 116, 118, "MIDI  " + v.midi, p.purple);
    c.label(190, 130, 118, "8Enc  " + v.encoder, p.muted);
}

void file_overlay(const Canvas& c, const FileOverlayView& v) {
    const auto& p = c.p;
    c.box(6, 19, 308, 149, p.panel, p.cyan);
    c.box(6, 19, 308, 16, p.cyanDim, p.cyan);
    c.label(12, 20, 294, v.title, p.cyan, GfxFont::kDinaBold);
    c.label(12, 37, 294, v.subtitle, p.muted);
    for (int i = 0; i < FileOverlayView::kVisibleRows && v.first + i < v.total; ++i) {
        const int y = 53 + 16 * i;
        const bool active = i == v.focus;
        c.box(10, y, 297, 14, active ? p.cyanDim : p.card, active ? p.cyan : p.border);
        c.label(14, y + 1, 289, v.rows[i], active ? p.cyan : p.text);
    }
    scrollbar(c, 309, 53, 78, FileOverlayView::kVisibleRows, v.first, v.total, c.p.filesScrollbar);
    c.gfx.setFont(GfxFont::kDinaCompact);
    const auto notice_width = size_t(294 / std::max(1, c.gfx.textWidth("M")));
    if (v.notice.size() > notice_width) {
        const auto space = v.notice.rfind(' ', notice_width);
        const auto end = space == std::string::npos ? notice_width : space;
        const auto next = space == std::string::npos ? end : end + 1;
        c.label(12, 133, 294, std::string_view(v.notice).substr(0, end), p.peach);
        c.label(12, 142, 294, std::string_view(v.notice).substr(next), p.peach);
    } else c.label(12, 135, 294, v.notice, p.peach);
    c.label(12, 153, 294, v.hint, p.text, GfxFont::kDinaCompact, Align::Center);
}

void fallback(const Canvas& c, const TrackView& v) {
    scrollbar(c, 315, 51, 60, 4, v.list_first, v.list_total, c.p.cyan);
    for (size_t row = 0; row < v.rows.size(); ++row)
        c.label(7, 36 + int(row) * 15, 306, v.rows[row], row == 0 || row == 2 ? c.p.text : c.p.muted);
    c.label(7, 143, 306, v.status, c.p.text);
}
}

void audio_eng_screen(const Canvas& c, const AudioEngineView& av) {
    const auto& p = c.p;
    const auto outline = focus_outline(p.yellow);
    c.gfx.drawRect(2, 35, 316, 117, p.border);
    const std::array<std::pair<const char*, std::string>, 7> rows{{
        {"WAV FILE", av.file_name},
        {"START", av.start_text},
        {"STOP", av.end_text},
        {"LOOP", av.loop_text},
        {"LOOP START", av.loop_start_text},
        {"LOOP END", av.loop_end_text},
        {"BPM / SYNC", av.bpm_text},
    }};
    for (int i = 0; i < 7; ++i) {
        const int y = 36 + i * 15;
        const bool sel = av.focus == i;
        c.box(4, y, 312, 14, sel ? p.card : p.bg, sel ? outline : p.border);
        c.label(8, y + 3, 84, rows[i].first, sel ? p.yellow : p.muted);
        if (i == 3) {
            const auto bg = av.loop_on ? p.mintDim : p.panel;
            const auto fg = av.loop_on ? p.mint : p.muted;
            c.badge(96, y + 1, 34, rows[i].second, bg, fg);
        } else if (i == 6) {
            const auto bg = av.stretch_mode == model::AudioStretchMode::Wsola ? p.mintDim :
                            av.stretch_mode == model::AudioStretchMode::Repitch ? p.cyanDim : p.panel;
            const auto fg = av.stretch_mode == model::AudioStretchMode::Wsola ? p.mint :
                            av.stretch_mode == model::AudioStretchMode::Repitch ? p.cyan : p.muted;
            c.badge(96, y + 1, 38, av.sync_text, bg, fg);
            c.label(140, y + 3, 170, av.bpm_text, av.has_file ? p.text : p.muted);
        } else {
            const auto val_col = (i == 0 && av.has_file && !av.file_ok) ? p.red :
                (i == 0 && !av.has_file) ? p.muted : p.text;
            c.label(96, y + 3, 214, rows[i].second, val_col);
        }
    }
    const std::string footer = !av.notice.empty() ? av.notice :
        (!av.step_label.empty() ? av.step_label : "3/9 Step   B/M Fine   K/N Coarse");
    c.label(6, 142, av.underruns ? 250 : 308, footer,
            !av.notice.empty() ? p.peach : p.muted);
    if (av.underruns) {
        c.label(260, 142, 54, "XR:" + std::to_string(av.underruns), p.red, GfxFont::kDinaCompact, Align::Right);
    }
}

void draw_tracks(IGfx& gfx, const TrackView& v, const model::ThemeColors& colors) {
    const Palette palette = make_palette(colors);
    const Canvas c{gfx, palette};
    const bool overlay = v.help.visible || v.midi_monitor.visible || v.input_overlay || v.fx.choice >= 0 || v.fx.destination >= 0 || v.modal.kind != ModalKind::None;
    const auto top = overlay ? Layer::Normal : layer(v);
    const int ribbon = v.screen <= Screen::Play ? int(v.screen) : -1;
    gfx.clear(c.p.bg);
    header(c, v, top, ribbon);
    if (v.setup.about && v.modal.kind == ModalKind::None) {
        screen::draw_about(gfx, colors);
        c.label(0, 155, 320, "Esc Close", c.p.muted, GfxFont::kDinaCompact, Align::Center);
        return;
    }
    if (v.screen != Screen::Setup && !v.learn_manager.visible && !v.i2c_devices.visible && !v.seq_settings.visible && !v.midi_monitor.visible) context(c, v, top, ribbon);
    if (v.patch_manager.visible) patch_manager_screen(c, v.patch_manager);
    else if (v.learn_manager.visible) learn_manager_screen(c, v);
    else if (v.i2c_devices.visible) i2c_devices_screen(c, v);
    else if (v.seq_settings.visible) seq_settings_screen(c, v);
    else if (v.body_ready && v.screen == Screen::Seq) {
        if (v.type == model::TrackType::Audio) {
            c.box(12, 54, 296, 62, c.p.card, c.p.yellow);
            c.label(20, 66, 280, "AUDIO TRACK (STREAMED WAV)", c.p.yellow, GfxFont::kDinaBold, Align::Center);
            c.label(20, 84, 280, "Press E (ENG) to pick WAV, range & loop", c.p.text, GfxFont::kDinaCompact, Align::Center);
            c.label(20, 98, 280, "Use P (PAT), R (FX), I (MIXER), S (SONG)", c.p.muted, GfxFont::kDinaCompact, Align::Center);
        } else if (v.mode == model::SeqViewMode::Drum) { drums(c, v.seq); seq_param_strip(c, v); }
        else if (v.mode == model::SeqViewMode::Mono) { mono(c, v.seq); seq_param_strip(c, v); }
        else { piano(c, v.seq); seq_param_strip(c, v); }
    } else if (v.body_ready && v.screen == Screen::Pat) patterns(c, v);
    else if (v.body_ready && v.screen == Screen::Auto) automation(c, v);
    else if (v.tracks.visible) tracks_screen(c, v);
    else if (v.mixer.visible) mixer_screen(c, v);
    else if (v.song_matrix.visible) song_screen(c, v);
    else if (v.setup.visible) {
        setup_screen(c, v);
        if (top == Layer::Go) {
            gfx.fillRect(0, 18, 320, 16, c.p.bg);
            context(c, v, top, ribbon);
        }
    } else if (v.files.visible) files_screen(c, v.files);
    else if (v.routing.visible) routing_cards(c, v.routing);
    else if (v.eng_browser.visible) eng_browser_screen(c, v.eng_browser);
    else if (v.audio_eng.visible) audio_eng_screen(c, v.audio_eng);
    else if (v.engine.valid) engine_cards(c, v.engine, v.mode == model::SeqViewMode::Drum);
    else if (v.macros.focus >= 0) macro_cards(c, v);
    else if (v.fx.visible) fx_rack(c, v.fx);
    else fallback(c, v);
    if (v.modal.kind != ModalKind::None) modal(c, v.modal);
    else if (v.help.visible) help_screen(c, v.help);
    else if (v.midi_monitor.visible) midi_monitor_screen(c, v.midi_monitor);
    else if (v.play_drawer && v.keyboard.picker.visible) {
        play_panel(c, v.keyboard);
        scale_picker(c, v.keyboard.picker);
    } else if (v.tools_chooser.total) control_chooser(c, v.tools_chooser);
    else if (v.tracks.add_chooser.total) control_chooser(c, v.tracks.add_chooser);
    else if (v.engine.categories.total) control_chooser(c, v.engine.categories);
    else if (v.auto_chooser.total) control_chooser(c, v.auto_chooser);
    else if (v.fx.choice >= 0) fx_browser(c, v.fx);
    else {
        if (v.play_drawer && !overlay) play_panel(c, v.keyboard);
        hud(c, v, top);
    }
    if (!v.file_overlay.title.empty() && !v.help.visible && !v.midi_monitor.visible && v.modal.kind == ModalKind::None)
        file_overlay(c, v.file_overlay);
    else softkeys(c, v, top);
}

void draw_tracks(IGfx& gfx, const TrackView& v, bool dark) {
    draw_tracks(gfx, v, dark ? model::default_theme_colors() : model::legacy_light_theme_colors());
}
}
