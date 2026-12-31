// SPDX-License-Identifier: MIT
#include "track_canvas.h"
#include "splash_canvas.h"
#include "track_view.h"
#include "sequence_labels.h"
#include "display.h"
#include "dina_bitmap.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <vector>

class Framebuffer final : public IGfx {
public:
    std::array<uint32_t, 320 * 170> pixels{};
    std::vector<std::string> labels;
    uint32_t at(int x, int y) const { return pixels.at(y * 320 + x); }
    bool says(std::string_view text) const {
        return std::find(labels.begin(), labels.end(), text) != labels.end();
    }
    void begin() override {}
    void clear(IGfxColor color) override { pixels.fill(color.color24()); labels.clear(); }
    void drawPixel(int x, int y, IGfxColor color) override {
        assert(x >= 0 && x < width() && y >= 0 && y < height());
        pixels.at(y * 320 + x) = color.color24();
    }
    void fillRect(int x, int y, int w, int h, IGfxColor color) override {
        for (int dy = 0; dy < h; ++dy) for (int dx = 0; dx < w; ++dx) drawPixel(x + dx, y + dy, color);
    }
    void drawRect(int x, int y, int w, int h, IGfxColor color) override {
        if (w <= 0 || h <= 0) return;
        fillRect(x, y, w, 1, color);
        fillRect(x, y + h - 1, w, 1, color);
        fillRect(x, y, 1, h, color);
        fillRect(x + w - 1, y, 1, h, color);
    }
    void drawText(int x, int y, const char* text) override {
        labels.emplace_back(text);
        for (unsigned char letter : std::string_view(text)) {
            assert(letter >= 32 && letter <= 126);
            for (int dy = 0; dy < fontHeight(); ++dy) {
                const auto bits = face_->rows[(letter - 32) * fontHeight() + dy];
                for (int dx = 0; dx < face_->advance; ++dx)
                    if (bits & (0x80 >> dx)) drawPixel(x + dx, y + dy, ink_);
            }
            x += face_->advance;
        }
    }
    void drawLine(int32_t x, int32_t y, int32_t x1, int32_t y1) override {
        const int dx = std::abs(x1 - x), dy = -std::abs(y1 - y);
        const int sx = x < x1 ? 1 : -1, sy = y < y1 ? 1 : -1;
        int error = dx + dy;
        while (true) {
            drawPixel(x, y, ink_);
            if (x == x1 && y == y1) break;
            const int twice = 2 * error;
            if (twice >= dy) { error += dy; x += sx; }
            if (twice <= dx) { error += dx; y += sy; }
        }
    }
    void drawImage(int, int, const uint16_t*, int, int) override { assert(false); }
    void drawCircle(int, int, int, IGfxColor) override { assert(false); }
    void drawKnobFace(int, int, int, IGfxColor, IGfxColor) override { assert(false); }
    void setRotation(int) override {}
    void setTextColor(IGfxColor color) override { ink_ = color; }
    void setFont(GfxFont font) override {
        face_ = font == GfxFont::kDinaBold ? &view::dina::bold :
            font == GfxFont::kDinaRegular ? &view::dina::regular : &view::dina::compact;
    }
    void startWrite() override {}
    void endWrite() override {}
    void flush() override {}
    int textWidth(const char* text) const override { return std::string_view(text).size() * face_->advance; }
    int fontHeight() const override { return face_->ascent + face_->descent; }
    int width() const override { return 320; }
    int height() const override { return 170; }
private:
    const view::dina::Face* face_ = &view::dina::compact;
    IGfxColor ink_{};
};

static void chrome() {
    viewmodel::TrackView view;
    view.track_label = "T-01 BASS";
    view.playing = true;
    view.playing_pattern = "A1";
    view.editing_pattern = "A2";
    view.queued_pattern = "A3";
    view.context = "15st ODD Q16";
    view.property = "G:1.0";
    view.pager = "B1/1";
    Framebuffer base;
    screen::draw_tracks(base, view, model::default_theme_colors());
    assert(!base.says("TAB") && !base.says("REC"));
    const uint32_t border = 0x2e384b, panel = 0x171d27;
    for (int x = 0; x < 320; ++x) for (int y : {17, 33, 154}) assert(base.at(x, y) == border);
    for (int x : {21, 78, 135, 192, 249}) {
        assert(base.at(x, 156) == border && base.at(x + 54, 167) == border);
        assert(base.at(x - 1, 156) == panel && base.at(x + 55, 167) == panel);
    }
    assert(base.at(1, 156) == border && base.at(318, 167) == border);
    // Global stereo master meter replaces Row-1 ribbon pips in x=76..117, y=3..14.
    const uint32_t bg = 0x0f131a;
    const uint32_t mint = 0x35c99a;
    const uint32_t yellow = 0xfacc15;
    const uint32_t red = 0xef4444;
    assert(base.at(76, 3) == border && base.at(117, 14) == border);
    assert(base.at(78, 6) == bg && base.at(78, 11) == bg);
    {
        Framebuffer metered, clipped;
        view.master_meter = {0.25f, 0.80f, false};
        screen::draw_tracks(metered, view, model::default_theme_colors());
        assert(metered.at(76, 3) == border);
        assert(metered.at(78, 6) == mint && metered.at(95, 6) == mint && metered.at(115, 6) == bg);
        assert(metered.at(78, 11) == yellow && metered.at(110, 11) == yellow);
        view.master_meter = {0.25f, 0.25f, true};
        screen::draw_tracks(clipped, view, model::default_theme_colors());
        assert(clipped.at(76, 3) == red && clipped.at(78, 6) == red && clipped.at(78, 11) == red);
        view.master_meter = {};
    }
    Framebuffer recording;
    view.recording_master = view.overdub = true;
    screen::draw_tracks(recording, view, model::default_theme_colors());
    assert(recording.says("REC") && recording.says("DUB") && !recording.says("TAB"));
    view.recording_master = view.overdub = false;
    Framebuffer shifted, expanded;
    view.shift = true;
    screen::draw_tracks(shifted, view, model::default_theme_colors());
    view.shift = false;
    view.go = true;
    view.go_buffer = "p4";
    screen::draw_tracks(expanded, view, model::default_theme_colors());
    assert(shifted.at(21, 156) == 0xc084fc);
    assert(expanded.at(56, 20) == 0xfacc15);
    assert(base.pixels != shifted.pixels && shifted.pixels != expanded.pixels);
}

static void sequencers() {
    viewmodel::TrackView view;
    view.body_ready = true;
    view.seq.steps = 15;
    view.seq.step = 1;
    view.seq.play_step = 6;
    view.seq.notes = {{LAB_STEP / 2, LAB_STEP * 2, 60, 101}, {LAB_STEP, 1, 36, 95}};
    view.seq.scope = {0, 4 * LAB_STEP};
    Framebuffer poly, drum, mono;
    screen::draw_tracks(poly, view, model::default_theme_colors());
    const auto cyan = 0x22d3eeu;
    const auto peach = 0xf4a27eu;
    const auto yellow = 0xfacc15u;
    assert(poly.at(34, 80) == peach);
    assert(poly.at(24 + 15 * 290 / 16 - 1, 120) == yellow);
    view.mode = model::SeqViewMode::Drum;
    view.type = model::TrackType::Drums;
    view.seq.drums[0] = {"KCK", 36, false};
    view.seq.drums[1] = {"SNR", 38, false};
    view.seq.lane_count = 2;
    view.seq.notes.push_back({LAB_STEP, 1, 38, 100});
    view.seq.notes.push_back({LAB_STEP + 1, 1, 38, 99});
    screen::draw_tracks(drum, view, model::default_theme_colors());
    const auto bg = 0x0f131au;
    const auto border = 0x2e384bu;
    const auto panel = 0x171d27u;
    assert(drum.at(59, 41) == peach); // Regular kick (row 0, y=37..46) has a solid center.
    assert(drum.at(59, 53) == bg); // Accented snare (row 1, y=49..58) has a center dot.
    assert(drum.at(36 + 15 * 17 - 1, 80) == yellow);
    assert(drum.at(56, 39) == peach);
    // Short DRUM pattern (< 16 steps) must show clean unbroken lines with no || or step-count artifacts.
    view.seq.steps = 4;
    Framebuffer drum4;
    screen::draw_tracks(drum4, view, model::default_theme_colors());
    for (int y = 37; y < 133; ++y) {
        for (int x = 36 + 4 * 17 + 2; x < 36 + 16 * 17; ++x) {
            const auto px = drum4.at(x, y);
            assert(px == panel || px == border);
        }
    }
    view.seq.steps = 15;
    view.mode = model::SeqViewMode::Mono;
    view.type = model::TrackType::Synth;
    view.seq.slide_text = "on";
    view.seq.active_prop = model::PropTarget::Slide;
    screen::draw_tracks(mono, view, model::default_theme_colors());
    assert(mono.at(11, 74) == peach && mono.at(10, 87) == cyan);
    assert(mono.at(177, 20) == cyan); // MONO slide top highlight bar when selected.
    assert(mono.at(210, 22) == 0x163946u); // MONO slide box bg (cyanDim).
    assert(poly.pixels != drum.pixels && drum.pixels != mono.pixels);
}

static void home_and_overlays() {
    using namespace viewmodel;
    TrackView view;
    view.body_ready = true;
    view.screen = model::Screen::Pat;
    view.playing_pattern = "A1";
    view.editing_pattern = "A2";
    view.queued_pattern = "A3";
    view.bank.cards[0] = {"A1", "MAIN", 64, true, true, false, false};
    view.bank.cards[1] = {"A2", "FILL", 16, false, false, true, false};
    view.bank.cards[2] = {"A3", "BREAK", 15, true, false, false, true};
    view.bank.chain = {"A1x2", "A2x1"};
    view.bank.chain_steps = 144;
    view.bank.chain_focus = 1;
    view.bank.chain_on = true;
    view.second_pane = true;
    const auto peach = 0xf4a27eu;
    const auto mint = 0x35c99au;
    const auto yellow = 0xfacc15u;
    const auto cyan = 0x22d3eeu;
    const auto purple = 0xc084fcu;
    const auto red = 0xef4444u;
    Framebuffer frame;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(4, 20) == mint && frame.at(39, 20) == peach);
    assert(frame.at(6, 37) == mint && frame.at(162, 37) == yellow);
    const auto green_focus = 0x279673u;
    const auto peach_focus = 0xb7795eu;
    const auto cyan_focus = 0x199eb2u;
    assert(frame.at(6, 109) == green_focus && frame.at(70, 126) == green_focus);
    view.screen = model::Screen::Auto;
    view.automation.valid = true;
    view.automation.parameters[0] = {"CUT", true};
    view.automation.base = .5f;
    view.automation.points = {{LAB_STEP / 2, .75f}, {2 * LAB_STEP, .25f}};
    view.automation.bars[0] = .75f;
    view.automation.inspector = "B1 S1 CUTOFF 75%";
    view.automation.writing = view.automation.override = true;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(10, 88) == yellow && frame.at(21, 67) == cyan);
    assert(frame.at(6, 37) == peach_focus && frame.at(12, 42) == peach_focus);
    view.second_pane = false;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(3, 19) == peach_focus && frame.at(12, 42) != peach_focus);
    view.second_pane = true;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(255, 145) == red);
    const auto base = frame.pixels;
    view.shift = true;
    view.keyboard.root = "C";
    view.keyboard.octave = 4;
    view.keyboard.scale = "Dorian";
    view.keyboard.keys[0] = {"C4", false, true, false, false, true};
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(2, 98) == purple && frame.pixels != base && frame.says("SHIFT") &&
           frame.says("SCALE") && frame.says("ROOT") && frame.says("CHORD") &&
           frame.says("FULL") && frame.says("VELOCITY") && frame.says("C4 Dorian"));
    assert(!frame.says("Z/C STEP"));
    view.shift_compact = true;
    Framebuffer shift_cmp;
    screen::draw_tracks(shift_cmp, view, model::default_theme_colors());
    assert(shift_cmp.at(2, 138) == purple && shift_cmp.at(2, 98) != purple &&
           shift_cmp.says("SHIFT") && shift_cmp.says("COMPACT") && shift_cmp.says("C4 Dorian") &&
           !shift_cmp.says("X:ACC  V/B:OCT  N:CHD  M:TIE  ENT:RPT  MIDI:IN"));
    view.shift_compact = false;
    view.shift = false;
    view.alt = app::AltMode::Locked;
    view.track_count = 12;
    view.muted[2] = true;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(2, 114) == mint && frame.at(56, 130) == red && frame.says("4 T4"));
    view.mute_bank = 1;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.says("BANK 2") && frame.says("4 T12") && frame.says("5 --"));
    view.pattern_queue = true;
    view.pattern_count = 5;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.says("QUEUE BAR") && frame.says("4 P4") && frame.says("5 P5") && frame.says("6 --"));
    view.alt = app::AltMode::Off;
    view.go = true;
    view.global_places = true;
    view.go_buffer = "3p4";
    view.go_destination = "T-03 EDIT P4";
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(2, 118) == yellow && frame.at(249, 156) == yellow);
    assert(frame.says("GO: [3p4_]   T-03 EDIT P4") && frame.says("5 TRK#"));
    view.go_places = true;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.says("5 MXR"));
    view.go = false;
    view.time_drawer = true;
    view.time_fields = {"120.0", "54%", "INH", "REC", "2 BARS", "1 BEAT", "1/16", "INH", "PAT"};
    const auto border = 0x2e384bu;
    for (int focus = 0; focus < 9; ++focus) {
        view.time_focus = focus;
        screen::draw_tracks(frame, view, model::default_theme_colors());
        assert(frame.at(2, 46) == cyan && frame.at(2, 152) == cyan);
        for (int field = 0; field < 9; ++field)
            assert(frame.at(8 + 102 * (field % 3), 66 + 28 * (field / 3)) == (focus == field ? cyan_focus : border));
        for (auto label : {"4 TAP", "5 MTR", "6 CNT", "7 QNT", "8 MODE"}) assert(frame.says(label));
        for (const auto& value : view.time_fields) assert(frame.says(value));
    }
    const auto time = frame.pixels;
    view.modal.title = "CLEAR RANGE";
    view.modal.target = "T-01 BASS / A2";
    view.modal.scope = "BAR 1";
    view.modal.loss = "14 notes and 6 points";
    view.modal.hint = "1.1.1 - 2.1.1";
    view.modal.fields = {"Notes On", "Automation On", "Start 1.1.1", "End 2.1.1", "Note ends Off"};
    view.modal.field = 2;
    for (auto kind : {ModalKind::Confirm, ModalKind::Clear, ModalKind::Quantize, ModalKind::Text}) {
        view.modal.kind = kind;
        screen::draw_tracks(frame, view, model::default_theme_colors());
        const auto color = kind == ModalKind::Confirm ? red : kind == ModalKind::Clear ? yellow : cyan;
        assert(frame.at(24, 38) == color && frame.at(295, 148) == color);
        const int buttons = kind == ModalKind::Quantize ? 132 : 126;
        assert(frame.at(168, buttons) == color && frame.at(32, buttons) == 0x2e384bu);
        assert(frame.at(2, 74) != cyan && frame.pixels != time);
        if (kind == ModalKind::Clear || kind == ModalKind::Quantize) assert(frame.at(32, 87) == color);
    }
    const auto card = 0x1b2230u;
    view.modal.kind = ModalKind::Loading;
    view.modal.title = "LOADING MATCHED";
    view.modal.target = "Loading samplv1...";
    view.modal.hint = "Please wait...";
    view.modal.progress = 0.5f;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(24, 38) == cyan && frame.at(295, 148) == cyan);
    assert(frame.at(36, 92) == mint && frame.at(280, 92) == card);
    assert(frame.at(168, 126) != cyan);
}

static void engine_cards() {
    using namespace viewmodel;
    TrackView view;
    view.screen = model::Screen::Eng;
    view.engine.valid = true;
    view.engine.patch = "Juno Synth Bass I";
    view.engine.scope = "VCF";
    view.engine.info = "64/64V416/416O";
    view.pager = "1/1";
    view.engine.cards[0] = {1, "Cutoff offset", "24st", .25f, .75f};
    view.engine.cards[7] = {10, "Pan", "50", .5f, .5f};
    view.engine.focus = 0;
    Framebuffer frame;
    const auto text = 0xeef2f7u;
    const auto border = 0x2e384bu;
    const auto cyan_focus = 0x199eb2u;
    const auto peach_focus = 0xb7795eu;
    const auto green_focus = 0x279673u;
    const auto bg = 0x0f131au;
    const auto cyan = 0x22d3eeu;
    const auto peach = 0xf4a27eu;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.says("64/64V416/416O"));
    assert(frame.at(4, 35) == cyan_focus && frame.at(6, 37) == cyan_focus);
    assert(frame.at(20, 55) == cyan && frame.at(85, 55) == bg);
    assert(frame.at(118, 52) == text);
    assert(frame.at(162, 37) == bg && frame.at(6, 66) == bg && frame.at(6, 94) == bg);
    assert(frame.at(171, 141) == cyan);
    view.shift = true;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(6, 37) == cyan_focus && frame.at(2, 120) == 0xc084fc);
    view.shift = false;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(171, 141) == cyan);
    view.mode = model::SeqViewMode::Drum;
    view.type = model::TrackType::Drums;
    view.engine.scope = "1 Kick";
    view.engine.scope_focus = true;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(118, 20) == peach_focus && frame.at(20, 55) == peach);
    assert(frame.at(4, 35) == border && frame.at(6, 37) == 0x64748bu);
    view.engine.scope_focus = false;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(4, 35) == peach_focus && frame.at(6, 37) == peach_focus);
    view.engine.categories.total = 1;
    view.engine.categories.focus = 0;
    view.engine.categories.names[0] = "Kick";
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(31, 50) == green_focus);
    view.engine.categories.total = 0;

    view.mode = model::SeqViewMode::Poly;
    view.type = model::TrackType::Plugin;
    view.engine.scope = "samplv1";
    view.engine.info = "[OK] GEN1";
    view.engine.scope_focus = false;
    view.engine.cards[7] = {-1, "ASSET", "sample-0.wav 44 KiB", 0, 0, true};
    view.engine.focus = 7;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(162, 123) == cyan_focus);
    assert(frame.at(165, 144) != bg); // Asset occupies the real bottom-right card.
    assert(frame.at(20, 55) == cyan && frame.at(118, 52) == text);
    view.engine.scope_focus = true;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(122, 20) == cyan_focus && frame.at(4, 35) == border);
}

static void fx_slots() {
    viewmodel::TrackView view;
    view.screen = model::Screen::RouteFx;
    view.pager = "PG 1/3";
    view.fx.visible = true;
    view.fx.slots[0] = {"Drive Saturator", "SAT", "INT", true};
    view.fx.slots[1] = {"Juno Chorus", "CHR", "BYP", false};
    view.fx.slots[2] = view.fx.slots[3] = {"Empty", "---", "--", false};
    view.fx.state = "ACTIVE";
    view.fx.sliders[0] = {6, "Drive", "18 dB", .5f, .75f};
    view.fx.sliders[1] = {7, "Tone", "6500 Hz", .7f, .7f};
    view.fx.sliders[2] = {8, "Bias", "0.1", .6f, .6f};
    const auto text = 0xeef2f7u;
    const auto cyan_focus = 0x199eb2u;
    const auto border = 0x2e384bu;
    const auto cyan = 0x22d3eeu;
    const auto yellow = 0xfacc15u;
    Framebuffer frame;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(4, 36) == cyan_focus && frame.at(6, 38) == cyan_focus && frame.at(6, 66) == border && frame.at(6, 122) == border);
    assert(frame.at(134, 38) == border && frame.at(313, 146) == border);
    assert(frame.at(139, 57) == border && frame.at(139, 86) == border && frame.at(139, 115) == border);
    assert(frame.at(144, 74) == cyan && frame.at(264, 73) == text);

    view.fx.parameter_focus = true;
    view.fx.focus = 1;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(4, 36) == border && frame.at(134, 38) == cyan_focus && frame.at(139, 86) == cyan_focus);
    view.fx.destination = 3;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(6, 122) == yellow && frame.at(139, 86) != cyan_focus);

    view.fx.destination = -1;
    view.fx.choice = 0;
    view.fx.choices[0] = {"Unavailable Fixture", "LV2", false};
    view.fx.detail = "Requires a feature the host does not support";
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(14, 38) == cyan && frame.at(20, 55) == cyan);

    view.fx.choice = -1;
    view.fx.routing_only = true;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(6, 122) == border && frame.at(6, 38) == border);
}

static void macro_cards() {
    viewmodel::TrackView view;
    view.screen = model::Screen::RouteFx;
    view.pager = "PG 2/3";
    view.macros.focus = 7;
    view.macros.route = "MACROS / 8EN 1  IN:CH1  THRU:OFF";
    view.macros.cards[0] = {4, "Cutoff", "36%", .25f, .75f};
    view.macros.cc[0] = "CC74";
    view.macros.cards[7].name = "Unmapped";
    Framebuffer frame;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    const auto border = 0x2e384bu;
    const auto text = 0xeef2f7u;
    const auto cyan = 0x22d3eeu;
    assert(frame.at(6, 37) == border && frame.at(162, 123) == text);
    assert(frame.at(109, 54) == cyan && frame.at(142, 52) == text);
    view.fx.choice = 0;
    view.fx.browser_title = "TARGET / M8";
    view.fx.choices[0] = {"Cutoff", "ENG", true};
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(14, 38) == cyan && frame.at(20, 55) == cyan);
}

static void routing_cards() {
    viewmodel::TrackView view;
    auto& route = view.routing;
    view.screen = model::Screen::Eng;
    view.type = model::TrackType::Midi;
    view.pager = "PG 1/1";
    route.visible = true;
    route.summary = "CH345:0>CH4 IN:CH4 THRU:OFF";
    route.cards[0] = {0, "OUT PORT", "CH345:0", 1, 1};
    route.cards[7] = {7, "CC93", "127", 1, 1};
    route.focus = 7;
    const auto border = 0x2e384bu;
    const auto text = 0xeef2f7u;
    Framebuffer frame;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(6, 37) == border && frame.at(162, 123) == 0x199eb2u);
    assert(frame.at(302, 140) != frame.at(302, 139));

    view.screen = model::Screen::RouteFx;
    view.type = model::TrackType::Drums;
    view.pager = "PG 3/3";
    route.drum_map = true;
    route.focus = 0;
    route.pads[0] = {"Kick", 0, 127};
    route.pads[8] = {"Clap", 39, 1};
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(4, 94) == text && frame.at(4, 40) == border);
    assert(frame.at(313, 141) == border && frame.at(40, 87) == border);
    const auto input_focus = frame.pixels;
    route.output_map = true;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    for (int row : {119, 130}) {
        const auto start = row * 320 + 7;
        assert(!std::equal(input_focus.begin() + start, input_focus.begin() + start + 8 * 320,
                           frame.pixels.begin() + start));
    }
}

static void play_keys() {
    const auto background = 0x0f131au;
    const auto panel = 0x171d27u;
    const auto border = 0x2e384bu;
    const auto cyan_focus = 0x199eb2u;
    const auto peach = 0xf4a27eu;
    const auto cyan = 0x22d3eeu;
    viewmodel::TrackView view;
    view.screen = model::Screen::Seq;
    view.body_ready = true;
    view.play_drawer = true;
    auto& play = view.keyboard;
    play.scale = "Chromatic";
    play.root = "C";
    play.chord = "E3";
    play.velocity = 127;
    play.keys[model::musical_key('d')] = {"E3", true, true};
    play.keys[model::musical_key('r')].gap = true;
    play.levels[0] = .5f;
    play.latch = true;
    play.focus = viewmodel::PlayFocus::ScaleRoot;
    Framebuffer frame;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(2, 34) == cyan && frame.at(317, 152) == cyan);
    assert(frame.at(10, 65) == peach && frame.at(24, 65) == background);
    assert(frame.at(6 + 7 * 39, 53) == border);
    assert(frame.at(6 + 3 * 31, 77) == panel && frame.at(6 + 9 * 31, 77) == border);
    assert(frame.at(6 + 2 * 31, 114) == peach && frame.at(6 + 8 * 31 + 28, 148) == border);
    assert(frame.at(43, 37) == cyan_focus && frame.at(142, 37) == border);
    assert(frame.at(78, 156) == cyan && frame.at(135, 156) == cyan);
    for (auto label : {"SCALE", "ROOT", "HOLD", "VELOCITY", "MACROS"}) assert(frame.says(label));
    assert(frame.at(4, 75) == border);
    play.focus = viewmodel::PlayFocus::Velocity;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(43, 37) == border && frame.at(142, 37) == cyan_focus);
    assert(frame.says("VEL 127"));
    play.focus = viewmodel::PlayFocus::Keys;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(43, 37) == border && frame.at(4, 75) == cyan_focus);
    play.scale = "Minor";
    play.keys[model::musical_key('r')] = {"G4", false, true};
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(6 + 3 * 31, 77) == border);

    play.drums = true;
    play.meters = false;
    play.keys = {};
    play.keys[model::musical_key('a')] = {"Closed Hat", true, true};
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(6, 53) == panel);
    assert(frame.at(5, 146) == peach && frame.at(5 + 7 * 39 + 36, 111) == border);
    assert(frame.at(314, 77) == border && frame.at(315, 77) == cyan_focus);
    assert(!frame.says("SCALE") && !frame.says("ROOT"));
    assert(frame.says("HOLD") && frame.says("VELOCITY") && frame.says("MACROS"));
    assert(frame.says("Closed") && frame.says("Hat") && frame.says("A"));
    const auto pads = frame.pixels;
    play.meters = true;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(std::equal(pads.begin() + 75 * 320, pads.begin() + 151 * 320, frame.pixels.begin() + 75 * 320));
}

static void tracks_overview_and_start_cues() {
    using namespace viewmodel;
    const auto border = 0x2e384bu;
    const auto green_focus = 0x279673u;
    const auto peach = 0xf4a27eu;
    const auto cyan = 0x22d3eeu;
    const auto mint = 0x35c99au;
    const auto yellow = 0xfacc15u;
    const auto red = 0xef4444u;

    TrackView view;
    view.screen = model::Screen::Tracks;
    view.body_ready = true;
    view.pager = "PG 1/6";
    view.property = "TRN+12!";
    view.page_forward = true;
    auto& tv = view.tracks;
    tv.visible = true;
    tv.total_tracks = 32;
    tv.filtered_tracks = 32;
    tv.pages = 6;
    tv.asset_summary = "14/64V 2.5M";
    tv.filter = TrackFilter::All;
    tv.filter_focus = false;
    tv.row_count = 6;
    tv.rows[0] = {1, "8W8 KIT", "DRM", "8W8", "A1", model::TrackType::Drums, false, true, false, false, false, true, false, false, true, 0, 0, 11, 15};
    tv.rows[1] = {2, "BASS", "MNO", "JUNO-Z", "CH:A1", model::TrackType::Synth, true, true, false, false, false, false, false, false, false, 3, 0, 0, 64};
    tv.rows[2] = {3, "CHORD", "SYN", "JUNO-Z", "A1", model::TrackType::Synth, false, true, false, false, true, true, false, false, false, 12, 2, 0, 128};
    tv.rows[3] = {4, "DX7 HW", "MID", "CH 04", "S:A2", model::TrackType::Midi, false, false, true, false, false, false, false, true, false, -12, 0, 0, 256};
    tv.rows[4] = {5, "SAMPLV1", "PLG", "LV2", "A1>B1", model::TrackType::Plugin, false, true, false, true, false, false, true, false, true, 0, 0, 96, 128};
    tv.rows[5] = {6, "PAD", "SYN", "DX-7", "--", model::TrackType::Synth, false, true, false, false, false, false, false, false, false, 0, 0, 0, 32};

    Framebuffer frame;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    // Focus outline on Track Rows pane (x=2, y=35), not Filter Strip (x=3, y=19).
    assert(frame.at(2, 35) == green_focus && frame.at(3, 19) == border);
    assert(frame.at(4, 37 + 2 * 19) == green_focus); // selected row 2
    assert(frame.at(21, 37 + 3 * 19 + 6) == red);    // muted dot on row 3
    assert(frame.at(21, 37 + 4 * 19 + 6) == cyan);   // solo dot on row 4
    assert(frame.at(185, 37 + 2 * 19 + 3) == yellow); // skipped transpose badge +12!
    assert(frame.at(214, 20) == yellow);              // [PROP: TRN+12!] yellow warning
    for (auto text : {"ALL32", "DRM", "SYN", "PLG", "MID", "14/64V 2.5M", "PG 1/6",
                      "CH:A1", "S:A2", "A1>B1", "+12!", "-12", "11/15", "4 +ADD", "8 ORD"})
        assert(frame.says(text));

    // Tab moves focus outline to Filter Strip; rows border turns subdued.
    tv.filter_focus = true;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(3, 19) == green_focus && frame.at(2, 35) == border);

    // Reorder mode swaps softkeys and highlights selected row in yellow.
    tv.filter_focus = false;
    tv.reorder_mode = true;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.at(4, 37 + 2 * 19) == yellow);
    for (auto text : {"4 UP", "5 DN", "6 REN", "7 DEL", "8 DONE"}) assert(frame.says(text));

    // Drum transpose notice & Add Track chooser.
    tv.reorder_mode = false;
    tv.notice = "Drums cannot transpose";
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.says("Drums cannot transpose"));
    tv.notice.clear();
    tv.add_chooser.title = "ADD TRACK";
    tv.add_chooser.total = 4;
    tv.add_chooser.focus = 1;
    tv.add_chooser.names = {"Synth (AMY Juno / DX-7)", "Drums (6W6 / 8W8 / 9W9)", "LV2 Plugin Instrument", "External MIDI"};
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.says("ADD TRACK  2/4") && frame.says("Drums (6W6 / 8W8 / 9W9)"));

    // PAT [P] start-pattern indicator when stopped (Pattern + Chain + Song).
    TrackView pat;
    pat.screen = model::Screen::Pat;
    pat.body_ready = true;
    pat.bank.cards[0] = {"A1", "MAIN", 16, false, false, true, false, true, false, false};
    pat.bank.cards[1] = {"A2", "CHN", 16, false, false, false, false, true, true, true};
    screen::draw_tracks(frame, pat, model::default_theme_colors());
    assert(frame.at(6 + 51, 37 + 18) == cyan); // Pattern start triangle on A1
    assert(frame.says("CH"));                  // Chain start cue on A2

    // SEQ [Q] skipped-note visual indication when track_transpose pushes note out of range.
    TrackView seq;
    seq.screen = model::Screen::Seq;
    seq.body_ready = true;
    seq.mode = model::SeqViewMode::Poly;
    seq.seq.pitch = 120;
    seq.seq.track_transpose = 12;
    seq.seq.skipped_notes = 1;
    seq.seq.notes = {{0, LAB_STEP * 2, 120, 100}};
    seq.context = "1/16 steps";
    format_sequence_step(seq, {LAB_STEP * 2, 100, 0, 1, 1}, model::PropTarget::Gate);
    screen::draw_tracks(frame, seq, model::default_theme_colors());
    assert(frame.says("1/16 steps SKP:1"));
    assert(frame.says("gate") && frame.says("2.00") && frame.says("vel") && frame.says("100") &&
           frame.says("+0%") && frame.says("prob") && frame.says("100%") && frame.says("C9"));
    assert(!frame.says("FREE")); // No text shown on left when FREE (unquantized).
    assert(frame.at(77, 140) == 0xa78bfau);  // Active gate top bar in paramGate.
    assert(frame.at(103, 142) == 0x292149u); // Gate box background in paramGateDim.
    assert(frame.at(136, 140) == 0xa78bfau && frame.at(136, 151) == 0x292149u); // Right-side gradient top->bottom.
    assert(frame.at(161, 140) == 0x4a2714u); // Vel box background in paramVelDim.
    assert(frame.at(195, 140) == 0x461c34u); // Micro box background in paramMicroDim.
    assert(frame.at(253, 140) == 0x143b2eu); // Prob box background in paramProbDim.
    assert(frame.at(293, 140) == 0x1a2e4cu); // Pitch box background in paramPitchDim.
    assert(frame.at(24, 36 + 5 * 17 / 2 + 1) == yellow); // skipped note bar outlined in yellow
    format_sequence_step(seq, {LAB_STEP, 95, 0, 1, 1, 37}, model::PropTarget::Probability);
    assert(seq.property_name == "chance" && seq.property == "37%" && seq.seq.prob_text == "37%");
    seq.seq.step = 9;
    seq.seq.pitch = 61;
    seq.seq.quantized = true;
    seq.seq.input_quantize = model::InputQuantize::Eighth;
    seq.seq.skipped_notes = 0;
    format_sequence_step(seq, {LAB_STEP / 2, 87, 25, 2, 3}, model::PropTarget::Pitch);
    assert(seq.property_name == "pitch" && seq.property == "C#4");
    screen::draw_tracks(frame, seq, model::default_theme_colors());
    assert(frame.says("QNT 1/8") && frame.says("0.50") && frame.says("87") && frame.says("+25%") && frame.says("C#4"));
    format_sequence_step(seq, {LAB_STEP, 95, 0, 0, 3}, model::PropTarget::Velocity);
    assert(seq.seq.inspector == "S10 C#4 G:1.0 V:95" && seq.property_name == "velocity" && seq.property == "95");
    seq.mode = model::SeqViewMode::Drum;
    seq.seq.drums[0].name = "Closed";
    format_sequence_step(seq, {LAB_STEP, 95, 0, 0, 0}, model::PropTarget::Pitch);
    assert(seq.property_name == "pitch" && seq.property == "Closed");
    format_sequence_step(seq, {LAB_STEP * 5 / 4, 95, 0, 0, 0}, model::PropTarget::Gate);
    seq.pager = "BAR 1/4";
    screen::draw_tracks(frame, seq, model::default_theme_colors());
    assert(frame.says("gate") && frame.says("1.25") && frame.says("Closed") && frame.says("BAR 1/4"));
    for (const auto mode : {model::SeqViewMode::Drum, model::SeqViewMode::Poly, model::SeqViewMode::Mono}) {
        seq.mode = mode;
        Framebuffer grid;
        screen::draw_tracks(grid, seq, model::default_theme_colors());
        assert(grid.says("MODE") && grid.says("QUANT") && grid.says("PARAM") &&
               grid.says("FOLLOW") && grid.says("TOOLS"));
    }
    (void)mint;
    (void)peach;
}

static void mixer_console() {
    using namespace viewmodel;
    TrackView view;
    view.screen = model::Screen::Mixer;
    view.body_ready = true;
    view.property = "LVL:90";
    view.pager = "BNK 1/4";
    view.page_back = false;
    view.page_forward = true;
    auto& mv = view.mixer;
    mv.visible = true;
    mv.bank = 0;
    mv.banks = 4;
    mv.focus_strip = 2;
    mv.pan_focus = false;
    mv.master_focus = false;
    mv.master_left = 0.85f;
    mv.master_right = 0.65f;
    mv.master_peak = 0.85f;
    mv.clip_count = 0;
    mv.recording_wav = true;
    mv.wav_seconds = 84;
    for (int i = 0; i < 6; ++i) {
        mv.strips[i].empty = false;
        mv.strips[i].track_number = i + 1;
        mv.strips[i].label = "0" + std::to_string(i + 1) + " TR" + std::to_string(i + 1);
        mv.strips[i].level = 60 + i * 5;
        mv.strips[i].pan = (i - 2) * 15;
        mv.strips[i].peak = 0.4f + i * 0.1f;
        mv.strips[i].muted = (i == 3);
        mv.strips[i].soloed = (i == 5);
        mv.strips[i].selected = (i == 2);
    }
    mv.strips[6].empty = true;
    mv.strips[6].label = "07 ---";
    mv.strips[7].empty = true;
    mv.strips[7].label = "08 ---";

    Framebuffer frame;
    const auto border = 0x2e384bu;
    const auto green_focus = 0x279673u;
    const auto cyan_focus = 0x199eb2u;
    const auto peach_focus = 0xb7795eu;
    const auto red = 0xef4444u;

    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.says("[01-08]") && frame.says("CL:0") && frame.says("W01:24") && frame.says("LVL:90"));
    assert(frame.says("1 ON") && frame.says("4 MT") && frame.says("6 SL"));
    // Level fader focus outline on strip 2 (x = 4 + 2*39 = 82 -> fader box at x+11 = 93, y=60).
    assert(frame.at(93, 60) == peach_focus);
    assert(frame.at(50, 19) == border); // Master box unfocused
    // Live peak meter bar beside strip 2 fader (x+28 = 110, y=110) is lit.
    assert(frame.at(110, 110) != 0x0f131au);

    // Hop to PAN focus: pan box outlined in cyan_focus (x+3 = 85, y=49).
    mv.pan_focus = true;
    view.property = "PAN:C";
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.says("PAN:C"));
    assert(frame.at(85, 49) == cyan_focus);

    // Tab to Master / Clip-reset focus + non-zero clip count in red.
    mv.master_focus = true;
    mv.clip_count = 7;
    mv.master_level = -12;
    mv.bank = 2;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.says("[17-24]") && frame.says("CL:7"));
    assert(frame.says("-12dB P-1.4"));
    assert(frame.at(50, 19) == green_focus);
    // Clip counter uses red when > 0 (check any red pixel in clip area x=134..174, y=21..31).
    bool saw_red = false;
    for (int y = 21; y < 31 && !saw_red; ++y)
        for (int x = 134; x < 174 && !saw_red; ++x)
            if (frame.at(x, y) == red) saw_red = true;
    assert(saw_red);
}

static void song_matrix() {
    using namespace viewmodel;
    TrackView view;
    view.screen = model::Screen::Song;
    view.body_ready = true;
    view.song = true;
    view.playing = true;
    view.property = "PTN:CH";
    view.pager = "TRK 1-8";
    view.page_back = false;
    view.page_forward = true;
    auto& sv = view.song_matrix;
    sv.visible = true;
    sv.song_mode = true;
    sv.loop = true;
    sv.bank = 0;
    sv.banks = 4;
    sv.focus_col = 2;
    sv.total_sections = 6;
    sv.selected_section = 1;
    sv.playing_section = 1;
    sv.first_row = 0;
    sv.row_count = 5;
    for (int c = 0; c < 8; ++c) {
        sv.track_numbers[c] = c + 1;
        sv.track_exists[c] = true;
    }
    const char* names[]{"Intro", "Main", "Break", "Build", "Outro"};
    for (int r = 0; r < 5; ++r) {
        auto& row = sv.rows[r];
        row.index = r;
        row.name = names[r];
        row.steps = r == 2 ? 65 : 64;
        row.repeats = r == 1 ? 2 : 1;
        row.selected = (r == 1);
        row.playing = (r == 1);
        for (int c = 0; c < 8; ++c) {
            auto& cell = row.cells[c];
            cell.exists = true;
            cell.focused = (r == 1 && c == 2);
            cell.mode = model::SectionMode::Stop;
            cell.label = ".";
        }
    }
    sv.rows[0].cells[0] = {model::SectionMode::Pattern, "A1", false, true, false};
    sv.rows[1].cells[0] = {model::SectionMode::Continue, ">>", false, true, false};
    sv.rows[1].cells[2] = {model::SectionMode::Chain, "CH", false, true, true};
    sv.rows[2].cells[4] = {model::SectionMode::Continue, ">>!", true, true, false};

    Framebuffer frame;
    const auto mint = 0x35c99au;
    const auto yellow = 0xfacc15u;
    const auto yellow_dim = 0x423813u;
    const auto cyan_focus = 0x199eb2u;
    const auto peach_focus = 0xb7795eu;

    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.says("MOD:SNG") && frame.says("LOP:ON") && frame.says("SEC 2/6") &&
           frame.says("PTN:CH") && frame.says("TRK 1-8"));
    assert(frame.says("SEC (LENxREP)") && frame.says("T1") && frame.says("T8"));
    assert(frame.says("4 +SCT") && frame.says("5 ASN") && frame.says("6 MOD") &&
           frame.says("7 LOP") && frame.says("8 WAV"));
    assert(frame.says("A1") && frame.says("CH"));

    // Focused Chain cell at row 1 (y = 52 + 19 = 71), col 2 (cx = 112 + 50 = 162) has cyan_focus border.
    assert(frame.at(162, 71) == cyan_focus);

    // Active Continue cell (row 1, col 0: cx = 112, y = 71) renders mint chevron (>>).
    bool saw_mint_cont = false;
    for (int y = 76; y < 84 && !saw_mint_cont; ++y)
        for (int x = 116; x < 130 && !saw_mint_cont; ++x)
            if (frame.at(x, y) == mint) saw_mint_cont = true;
    assert(saw_mint_cont);

    // Silent-Continue warning cell (row 2, col 4: cx = 112 + 100 = 212, y = 52 + 38 = 90) renders yellowDim fill + yellow border/glyph.
    assert(frame.at(212, 90) == yellow);
    assert(frame.at(213, 91) == yellow_dim);
    bool saw_yellow_glyph = false;
    for (int y = 95; y < 103 && !saw_yellow_glyph; ++y)
        for (int x = 215; x < 232 && !saw_yellow_glyph; ++x)
            if (frame.at(x, y) == yellow) saw_yellow_glyph = true;
    assert(saw_yellow_glyph);

    // The one-pixel mint thumb moves with the five-section viewport.
    assert(frame.at(2, 54) == mint && frame.at(3, 54) != mint);

    // Tab to Section Header focus: peach header outline, LEN property, 5 REN / 8 DEL softkeys, bank 2 TRK 17-24.
    sv.header_focus = true;
    sv.header_field = 0;
    sv.bank = 2;
    view.property = "LEN:64";
    view.pager = "TRK 17-24";
    for (int c = 0; c < 8; ++c) sv.track_numbers[c] = 17 + c;
    screen::draw_tracks(frame, view, model::default_theme_colors());
    assert(frame.says("LEN:64") && frame.says("TRK 17-24") && frame.says("T17") && frame.says("T24"));
    assert(frame.says("5 REN") && frame.says("8 DEL"));
    assert(frame.at(6, 71) == peach_focus);
}

static void wp57_zoom_transpose_scale_picker() {
    using namespace viewmodel;
    const auto cyan = 0x22d3eeu;
    const auto cyan_focus = 0x199eb2u;
    const auto yellow = 0xfacc15u;
    const auto border = 0x2e384bu;

    // 1. All 5 POLY SEQ zoom levels (0.25x, 0.5x, 1x, 2x, 4x), including extreme pitches 0 and 127.
    std::array<Framebuffer, 5> frames;
    const std::array<PolyZoom, 5> zooms{PolyZoom::Quarter, PolyZoom::Half, PolyZoom::Normal, PolyZoom::Double, PolyZoom::Quad};
    for (size_t i = 0; i < zooms.size(); ++i) {
        TrackView view;
        view.body_ready = true;
        view.screen = model::Screen::Seq;
        view.mode = model::SeqViewMode::Poly;
        view.context = std::string("64st FREE ") + poly_zoom_label(zooms[i]);
        view.pager = "B1-4/4";
        view.seq.zoom = zooms[i];
        view.seq.visible_ticks = unsigned(poly_zoom_steps(zooms[i])) * LAB_STEP;
        view.seq.steps = 32;
        view.seq.step = 2;
        view.seq.pitch = 60;
        view.seq.play_step = 1;
        view.seq.scope = {0, 4 * LAB_STEP};
        view.seq.notes = {
            {LAB_STEP / 4, LAB_STEP, 48, 95},
            {LAB_STEP, LAB_STEP * 2, 60, 105},
            {2 * LAB_STEP, LAB_STEP, 72, 90},
        };
        screen::draw_tracks(frames[i], view, model::default_theme_colors());
        if (i > 0) assert(frames[i].pixels != frames[i - 1].pixels);
        // Verify pitch extremes (0 and 127) never draw out of bounds.
        view.seq.pitch = 0;
        screen::draw_tracks(frames[i], view, model::default_theme_colors());
        view.seq.pitch = 127;
        screen::draw_tracks(frames[i], view, model::default_theme_colors());
    }

    // 2. Destructive pattern transpose modal.
    {
        TrackView view;
        view.body_ready = true;
        view.screen = model::Screen::Seq;
        view.confirmation = true;
        view.modal.kind = ModalKind::Transpose;
        view.modal.title = "Transpose pattern";
        view.modal.target = "Synth / A1 (16st)";
        view.modal.fields[0] = "Semitones  +12 st";
        view.modal.fields[1] = "Out of range  Clamp 0..127";
        view.modal.field = 0;
        view.modal.loss = "3 notes (1 clamped 0..127)";
        view.modal.hint = "Z/C +/-1  K/N +/-12  F/X field";
        Framebuffer modal_frame;
        screen::draw_tracks(modal_frame, view, model::default_theme_colors());
        assert(modal_frame.at(24, 38) == yellow);
        assert(modal_frame.says("Transpose pattern") && modal_frame.says("ESC  CANCEL") && modal_frame.says("OK  DO IT"));
        assert(modal_frame.says("3 notes (1 clamped 0..127)"));
    }

    // 3. PLAY [L] two-column Scale Picker (both column 0 = Root and column 1 = Scale focus).
    {
        TrackView view;
        view.body_ready = true;
        view.screen = model::Screen::Seq;
        view.play_drawer = true;
        view.input_overlay = true;
        view.keyboard.scale = "Dorian";
        view.keyboard.root = "D";
        view.keyboard.picker = {true, 0, 2, 4, 0, 1};
        Framebuffer left_col, right_col;
        screen::draw_tracks(left_col, view, model::default_theme_colors());
        assert(left_col.at(18, 36) == cyan);
        assert(left_col.at(24, 62) == cyan_focus && left_col.at(118, 62) == border);
        assert(left_col.says("ROOT (12)") && left_col.says("SCALE (14)"));
        assert(left_col.says("> D") && left_col.says("> Dorian"));

        view.keyboard.picker.column = 1;
        screen::draw_tracks(right_col, view, model::default_theme_colors());
        assert(right_col.at(24, 62) == border && right_col.at(118, 62) == cyan_focus);
        assert(left_col.pixels != right_col.pixels);
    }
}

static void wp510_eng_browser() {
    const auto border = 0x2e384bu;
    const auto cyan_focus = 0x199eb2u;
    viewmodel::TrackView view;
    view.screen = model::Screen::Eng;
    view.input_overlay = true;
    view.track_label = "T-01 Bass";
    view.bpm = 120;
    auto& eb = view.eng_browser;
    eb.visible = true;
    eb.breadcrumb = "ENG > AMY > Juno A";
    eb.summary_line1 = "Juno-106 | 6 osc/v | 12/416O 2/64V";
    eb.summary_line2 = "Patch Base and incompatible automation lost";
    eb.columns[0] = {"SRC", "1/4", {{{"AMY", "*", true, true, true, true}, {"Drums", ">", false, false, true, true}}}, 2, false, false, false};
    eb.columns[1] = {"BANK", "1/7", {{{"Juno A", "*", true, true, true, true}, {"DX7 B1", ">", false, false, true, true}}}, 2, false, false, false};
    eb.columns[2] = {"PATCH", "32/64", {{{"031 A48 Synth Bass I", "*", true, true, true, false}}}, 1, true, true, true};
    Framebuffer cols;
    screen::draw_tracks(cols, view, model::default_theme_colors());
    assert(cols.at(4, 35) == border && cols.at(72, 35) == border && cols.at(178, 35) == cyan_focus);
    assert(cols.says("TAB DETAILS") && cols.says("ENG > AMY > Juno A"));

    eb.details_expanded = true;
    eb.detail_title = "031 A48 Synth Bass I (unison)";
    eb.detail_family = "AMY";
    eb.detail_status = "CURRENT";
    eb.detail_lines = {"Family: Juno-106 Bank A (Juno-106)", "Cost:   6 osc/voice", "Impact: Current engine (no change)"};
    Framebuffer details;
    screen::draw_tracks(details, view, model::default_theme_colors());
    assert(details.at(4, 35) == cyan_focus);
    assert(details.says("TAB COLUMNS") && details.says("CURRENT"));
    assert(details.pixels != cols.pixels);
}

void wp512_learn_manager() {
    using model::Screen;
    using viewmodel::ModalKind;
    using viewmodel::TrackView;
    TrackView view;
    view.screen = Screen::RouteFx;
    view.track_label = "T-01 Bass";
    view.context = "MAP MANAGER";
    view.property = "DEPTH";
    view.pager = "1/3";
    view.input_overlay = true;
    auto& lm = view.learn_manager;
    lm.visible = true;
    lm.total_all = 3;
    lm.total_rows = 3;
    lm.row_count = 3;
    lm.focus = 0;
    lm.edit_field = 0;
    lm.learn_all_channels = true;
    lm.source_prefix = "SRC:";
    lm.selected_source = "KnobBox:0";
    lm.formula = "clamp(+0.25++0.50*x)";
    auto make_row = [](int ch, int cc, int shared, bool exp_ch, bool glb, bool i2c, bool out, bool sel,
                       std::string badge, std::string ch_txt, std::string ctl_txt, std::string src,
                       std::string tgt, std::string d_txt, std::string o_txt, float d, float o) {
        viewmodel::LearnManagerView::Row r;
        r.channel = ch; r.cc = cc; r.shared_count = shared; r.explicit_channel = exp_ch;
        r.global_macro = glb; r.is_i2c = i2c; r.has_led = i2c; r.is_midi_out = out; r.selected = sel;
        r.scope_badge = std::move(badge); r.ch_text = std::move(ch_txt); r.ctl_text = std::move(ctl_txt);
        r.source = std::move(src); r.target = std::move(tgt); r.depth_text = std::move(d_txt);
        r.offset_text = std::move(o_txt); r.depth = d; r.offset = o;
        return r;
    };
    lm.rows[0] = make_row(10, 20, 2, true, true, false, false, true, "GLB", "10", "CC20*", "KnobBox:0", "T01 Cutoff", "+0.50", "+0.25", 0.50f, 0.25f);
    lm.rows[1] = make_row(1, 0, 1, false, false, true, false, false, "TRK", "H0", "D1", "pahub0:ch0", "T01 S1 Drive", "-1.00", "+1.00", -1.00f, 1.00f);
    lm.rows[2] = make_row(3, 74, 1, false, false, true, true, false, "OUT", "H0", "D1", "Default OUT", "OUT C03 CC74", "+1.00", "+0.00", 1.00f, 0.00f);

    Framebuffer mgr;
    screen::draw_tracks(mgr, view, model::default_theme_colors());
    assert(mgr.says("MAP MGR") && mgr.says("ALL (3)") && mgr.says("LRN: ALL CH"));
    assert(mgr.says("GLB") && mgr.says("TRK") && mgr.says("OUT") && mgr.says("CC20*") && mgr.says("D1"));
    assert(mgr.says("SRC:KnobBox:0") && mgr.says("+0.50") && mgr.says("+0.25"));
    assert(mgr.says("FILTER") && mgr.says("LEARN") && mgr.says("DELETE") && mgr.says("ADD") && mgr.says("FIELD"));
    // Full-screen Cobalt tool bar starts at y=19 with tool accent border (#60A5FA).
    assert(mgr.at(4, 19) == 0x60a5fau);

    // Selected 8ENC row displays LED color field and two-pane Presets / RGB color picker overlay.
    lm.selected_is_i2c = true;
    lm.selected_has_led = true;
    lm.edit_field = 6;
    lm.selected_led_rgb = 0x18E0F0u;
    lm.selected_led_name = "Cyan";
    lm.rows[1].led_rgb = 0x18E0F0u;
    Framebuffer led_bar;
    screen::draw_tracks(led_bar, view, model::default_theme_colors());
    assert(led_bar.says("LED:Cyan") && led_bar.says("OK:Pick B/M:Set"));
    assert(led_bar.at(84, 62) == 0x18e0f0u); // 3x9 LED pip on row 1

    // WP 5.21b: BTN filter, CardKB/8ENC button rows, and 2-column ADD MAPPING target browser.
    {
        auto btn_view = view;
        auto& blm = btn_view.learn_manager;
        blm.channel_filter = 19;
        blm.total_rows = 2;
        blm.total_all = 5;
        blm.row_count = 2;
        blm.selected_has_led = false;
        blm.source_prefix = "CKB:";
        blm.selected_source = "p1@5f";
        blm.formula = "Button/Key -> Toggle";
        blm.rows[0] = make_row(0, 'm', 1, false, false, true, false, true, "BTN", "P1", "K:'m'", "p1@5f", "T01 FX1 Byp", "TOGGLE", "---", 1.0f, 0.0f);
        blm.rows[0].is_control = true;
        blm.rows[0].is_discrete = true;
        blm.rows[0].has_led = false;
        blm.rows[1] = make_row(0, 2, 1, false, false, true, false, false, "BTN", "P0", "B3", "p0@41", "Go MIXER", "TRIG", "---", 1.0f, 0.0f);
        blm.rows[1].is_control = true;
        blm.rows[1].is_discrete = true;
        blm.rows[1].has_led = true;
        Framebuffer bfb;
        screen::draw_tracks(bfb, btn_view, model::default_theme_colors());
        assert(bfb.says("BTN (2/5)") && bfb.says("K:'m'") && bfb.says("TOGGLE") && bfb.says("TRIG"));
        assert(bfb.says("CKB:p1@5f"));

        blm.source_picker.visible = true;
        blm.source_picker.right_focus = true;
        blm.source_picker.title = "ADD MAPPING";
        blm.source_picker.left_header = "GROUP";
        blm.source_picker.right_header = "TARGET";
        blm.source_picker.target_label = "Choose target";
        blm.source_picker.cat_count = 2;
        blm.source_picker.cat_total = 2;
        blm.source_picker.categories[0] = {"MIXER", 7, false};
        blm.source_picker.categories[1] = {"FX BYP", 4, true};
        blm.source_picker.item_count = 2;
        blm.source_picker.item_total = 2;
        blm.source_picker.items[0] = {"T01 FX1 Drive Byp", "TGL", true, true};
        blm.source_picker.items[1] = {"Master Volume", "RNG", true, false};
        Framebuffer afb;
        screen::draw_tracks(afb, btn_view, model::default_theme_colors());
        assert(afb.says("ADD MAPPING") && afb.says("GROUP") && afb.says("TARGET"));
        assert(afb.says("FX BYP") && afb.says("T01 FX1 Drive Byp") && afb.says("TGL") && afb.says("RNG"));
    }

    // Copy Settings checkbox dialog (rendered via tools_chooser).
    {
        TrackView cview;
        cview.screen = Screen::Seq;
        cview.input_overlay = true;
        cview.tools_chooser.title = "COPY SETTINGS";
        cview.tools_chooser.total = 8;
        cview.tools_chooser.focus = 1;
        cview.tools_chooser.first = 0;
        cview.tools_chooser.names = {
            "[ ] Pitch", "[x] Gate", "[x] Velocity", "[ ] Probability",
            "[ ] Micro-timing", "All", "OK"
        };
        Framebuffer cfb;
        screen::draw_tracks(cfb, cview, model::default_theme_colors());
        assert(cfb.says("COPY SETTINGS  2/8") && cfb.says("[ ] ") && cfb.says("Pitch") &&
               cfb.says("[x] ") && cfb.says("Gate") && cfb.says("Velocity") && cfb.says("All") && cfb.says("OK"));
        assert(cfb.at(32, 62) == 0x292149u); // Focused Gate row uses paramGateDim fill.
    }

    lm.led_picker.visible = true;
    lm.led_picker.rgb_pane = true;
    lm.led_picker.is_auto = false;
    lm.led_picker.preset_index = 5;
    lm.led_picker.rgb_channel = 1;
    lm.led_picker.r = 0xFF;
    lm.led_picker.g = 0x40;
    lm.led_picker.b = 0xB0;
    lm.led_picker.target_label = "DIR D1";
    Framebuffer picker_fb;
    screen::draw_tracks(picker_fb, view, model::default_theme_colors());
    assert(picker_fb.says("LED COLOR") && picker_fb.says("DIR D1") && picker_fb.says("PRESETS") && picker_fb.says("RGB CUSTOM"));
    assert(picker_fb.says("#FF40B0") && picker_fb.says("CUSTOM RGB"));
    assert(picker_fb.says("AUTO") && picker_fb.says("PANE") && picker_fb.says("CANCEL") && picker_fb.says("APPLY"));
    assert(picker_fb.at(160, 60) == 0xff40b0u); // Live RGB swatch fill
    lm.led_picker.visible = false;

    // 2-column hierarchical Source Picker overlay renders cleanly.
    lm.source_picker.visible = true;
    lm.source_picker.right_focus = true;
    lm.source_picker.title = "SELECT SOURCE";
    lm.source_picker.target_label = "T01 Cutoff";
    lm.source_picker.cat_count = 2;
    lm.source_picker.cat_total = 2;
    lm.source_picker.categories[0] = {"I2C", 2, true};
    lm.source_picker.categories[1] = {"MIDI IN", 1, false};
    lm.source_picker.item_count = 2;
    lm.source_picker.item_total = 2;
    lm.source_picker.items[0] = {"ANY 8ENC", "ALL", true, false};
    lm.source_picker.items[1] = {"PaHUB Ch0 p0@41", "LINK", true, true};
    Framebuffer src_fb;
    screen::draw_tracks(src_fb, view, model::default_theme_colors());
    assert(src_fb.says("SELECT SOURCE") && src_fb.says("BUS") && src_fb.says("DEVICES"));
    assert(src_fb.says("PaHUB Ch0 p0@41") && src_fb.says("LINK"));
    assert(src_fb.says("COL") && src_fb.says("CANCEL") && src_fb.says("SELECT"));
    lm.source_picker.visible = false;

    // Learn collision modal overlay renders cleanly with Add to Global vs Replace options.
    view.modal.kind = ModalKind::LearnConflict;
    view.modal.title = "CC already assigned";
    view.modal.target = "CH10 CC20 -> T-02 / Cutoff";
    view.modal.field = 0;
    view.modal.fields[0] = "Add to Global macro";
    view.modal.fields[1] = "Replace existing (1)";
    view.modal.loss = "Multi-track Global fan-out (2 dests)";
    view.modal.hint = "F/X choose   Esc cancel   OK apply";
    Framebuffer modal_fb;
    screen::draw_tracks(modal_fb, view, model::default_theme_colors());
    assert(modal_fb.says("> Add to Global macro") && modal_fb.says("  Replace existing (1)"));
    assert(modal_fb.says("ESC  CANCEL") && modal_fb.says("OK  DO IT"));

    // WP 5.20 I2C Devices full-screen Cobalt tool panel.
    TrackView i2c_view;
    i2c_view.screen = Screen::Setup;
    i2c_view.input_overlay = true;
    i2c_view.i2c_devices.visible = true;
    i2c_view.i2c_devices.enabled = true;
    i2c_view.i2c_devices.bus = "/dev/i2c-1";
    i2c_view.i2c_devices.grove_powered = true;
    i2c_view.i2c_devices.hub_detected = true;
    i2c_view.i2c_devices.hub_address = 0x70;
    i2c_view.i2c_devices.total_rows = 2;
    i2c_view.i2c_devices.row_count = 2;
    i2c_view.i2c_devices.rows[0] = {"pahub0:ch0", "H0", "8ENC", "OK", "Std(2) 2rt", true, true, true, 2};
    i2c_view.i2c_devices.rows[1] = {"pahub0:ch1", "H1", "CKB", "OK", "CardKB ready", true, false, false, 0};
    Framebuffer i2c_fb;
    screen::draw_tracks(i2c_fb, i2c_view, model::default_theme_colors());
    assert(i2c_fb.says("I2C DEVICES") && i2c_fb.says("PaHUB 0x70") && i2c_fb.says("5V:ON"));
    assert(i2c_fb.says("8ENC") && i2c_fb.says("CKB") && i2c_fb.says("Std(2) 2rt"));
    assert(i2c_fb.says("I2C") && i2c_fb.says("BUS") && i2c_fb.says("SCN") && i2c_fb.says("STP") && i2c_fb.says("MAP"));
    assert(i2c_fb.at(4, 19) == 0x60a5fau);
}

static void midi_log() {
    viewmodel::TrackView view;
    auto& log = view.midi_monitor;
    log.visible = log.paused = log.back = true;
    log.focus = 0;
    log.cpu_cores = {100, 100, 100, 100};
    log.filters = {"Sequencer", "EXT", "1 4 10"};
    log.dropped = 12;
    log.type = "CC+Auto";
    log.direction = "OUT";
    Framebuffer fb;
    screen::draw_tracks(fb, view, model::default_theme_colors());
    assert(fb.says("CPU%") && fb.says("100") && fb.says("DROPPED 12"));
    assert(fb.says("CLEAR") && fb.says("RESET") && fb.says("T:CC+Auto") && fb.says("DIR OUT"));
    assert(!fb.says("4") && !fb.says("5 CLEAR") && fb.says("<3") && fb.says("9>"));
    assert(fb.at(2, 19) == 0x60a5fau);
    const auto has_ink = [&](int first, int end, uint32_t ink) {
        for (int y = 36; y < 46; ++y)
            for (int x = first; x < end; ++x)
                if (fb.at(x, y) == ink) return true;
        return false;
    };
    const auto muted = 0x8894a8u;
    const auto text = 0xeef2f7u;
    for (const auto& [label, value, end] : {std::array{9, 63, 176}, {184, 208, 230}, {238, 256, 311}}) {
        assert(has_ink(label, value, muted) && !has_ink(label, value, text));
        assert(has_ink(value, end, text) && !has_ink(value, end, muted));
    }
    log.cpu_cores = {-1, 15, 8, -1};
    screen::draw_tracks(fb, view, model::default_theme_colors());
    assert(fb.says("CPU%") && fb.says("--") && fb.says("15") && fb.says("8"));
    const auto check_cpu_box = [&](int x, int y) {
        assert(fb.at(x, y) == 0x2e384bu && fb.at(x + 113, y + 11) == 0x2e384bu);
        const auto label_has_ink = [&] {
            for (int py = y + 1; py < y + 11; ++py)
                for (int px = x + 3; px < x + 27; ++px)
                    if (fb.at(px, py) == muted) return true;
            return false;
        };
        assert(label_has_ink());
        // Core 2 (8%) uses the last character of its own 18-pixel field.
        bool right_aligned_ink = false;
        for (int py = y + 1; py < y + 11; ++py) {
            for (int px = x + 70; px < x + 82; ++px) assert(fb.at(px, py) == 0x1b2230u);
            for (int px = x + 82; px < x + 88; ++px) right_aligned_ink |= fb.at(px, py) == text;
        }
        assert(right_aligned_ink);
    };
    check_cpu_box(87, 20);
    view.midi_monitor.visible = false;
    view.screen = model::Screen::Setup;
    view.setup.visible = true;
    view.setup.cpu_cores = log.cpu_cores;
    screen::draw_tracks(fb, view, model::default_theme_colors());
    check_cpu_box(202, 136);
    assert(fb.says("DIAGNOSTICS") && fb.says("LOG") && fb.says("AUDIO"));
    assert(fb.says("SCN MIDI") && fb.says("SAVE") && fb.says("RESET"));
    assert(!fb.says("*") && !fb.says("SAVED") && !fb.says("HARDWARE & SYSTEM SETUP"));
    view.setup.dirty = true;
    screen::draw_tracks(fb, view, model::default_theme_colors());
    assert(fb.says("*") && !fb.says("UNSAVED"));
    view.go = true;
    view.go_places = true;
    screen::draw_tracks(fb, view, model::default_theme_colors());
    assert(fb.says("P:PAT") && fb.says("Q:SEQ"));
}

static void wp515_help_overlay() {
    viewmodel::TrackView view;
    view.screen = model::Screen::Seq;
    view.help.visible = true;
    view.help.toc_focus = false;
    view.help.section_title = "RIBBON SCREENS";
    view.help.topic_title = "SEQ [Q] POLY PIANO ROLL";
    view.help.position_label = "PG 1/2";
    view.help.total_rows = 13;
    view.help.first_row = 0;
    view.help.row_count = 3;
    view.help.page_back = false;
    view.help.page_forward = true;
    view.help.rows[0] = {"", "SEQ [Q] POLY PIANO ROLL", true, false, false};
    view.help.rows[1] = {"Ctrl+J/K", "Zoom piano roll out / in", false, false, false};
    view.help.rows[2] = {"Fn+K/N", "Jump to current bar start / end", false, false, false};

    {
        const auto theme = model::default_theme_colors();
        Framebuffer fb;
        screen::draw_tracks(fb, view, theme);
        assert(fb.says("HELP") && fb.says("SEQ [Q] POLY PIANO ROLL") && fb.says("PG 1/2"));
        assert(fb.says("TOC") && fb.says("BODY"));
        assert(fb.says("Ctrl+J/K") && fb.says("Zoom piano roll out / in"));
        assert(fb.says("TAB TOC") && fb.says("F/X SCR") && fb.says("Z/C SEC") && fb.says("3/9 PG") && fb.says("ESC CLS"));
        // Verify panel fill and scrollbar thumb are drawn with theme colors.
        assert(fb.at(2, 20) == theme.cyan);
        assert(fb.at(311, 39) == theme.cyan && fb.at(312, 39) != theme.cyan);
        assert(fb.at(229, 22) != fb.at(192, 22)); // BODY pill focused vs TOC pill unfocused
    }

    // Switch to TOC mode
    view.help.toc_focus = true;
    view.help.topic_title = "SECTION INDEX (TOC)";
    view.help.position_label = "6/30";
    view.help.total_rows = 35;
    view.help.first_row = 2;
    view.help.page_back = true;
    view.help.page_forward = true;
    view.help.row_count = 3;
    view.help.rows[0] = {"", "3. RIBBON SCREENS", true, false, false};
    view.help.rows[1] = {"", "SEQ [Q] Poly Piano Roll", false, true, true};
    view.help.rows[2] = {"", "SEQ [Q] Mono Acid", false, false, false};
    {
        const auto theme = model::default_theme_colors();
        Framebuffer fb;
        screen::draw_tracks(fb, view, theme);
        assert(fb.says("SECTION INDEX (TOC)") && fb.says("6/30"));
        assert(fb.says("3. RIBBON SCREENS") && fb.says("SEQ [Q] Poly Piano Roll") && fb.says("*"));
        assert(fb.says("TAB BDY") && fb.says("F/X SEL") && fb.says("OK OPEN") && fb.says("ESC CLS"));
        assert(fb.at(192, 22) != fb.at(229, 22)); // TOC pill focused vs BODY pill unfocused
    }
}

static void wp516_files() {
    viewmodel::TrackView view;
    view.screen = model::Screen::Files;
    view.files.visible = true;
    view.files.total = 10;
    view.files.entries[0] = "GROOVE.0tr";
    auto palette = model::default_theme_colors();
    Framebuffer fb;
    screen::draw_tracks(fb, view, palette);
    assert(fb.says("PROJECTS") && fb.says("TEMPLATES") && fb.says("WAV") && fb.says("MIDI"));
    assert(fb.says("LOAD") && fb.says("SAVE") && fb.says("RENAME") && fb.says("DUPE") && fb.says("ALL"));
    assert(fb.at(6, 19) == palette.cyan && fb.at(9, 40) != palette.cyan);
    assert(fb.at(176, 40) == palette.files_scrollbar && fb.at(176, 80) == palette.files_scrollbar);
    assert(fb.at(176, 81) != palette.files_scrollbar);

    view.files.tabs_focused = false;
    view.files.first = 5;
    view.files.audition = true;
    palette.files_scrollbar = 0xBADA55;
    screen::draw_tracks(fb, view, palette);
    assert(fb.says("STOP") && fb.at(6, 19) != palette.cyan && fb.at(9, 40) == palette.cyan);
    assert(fb.at(176, 81) != palette.files_scrollbar && fb.at(176, 82) == palette.files_scrollbar);
    assert(fb.at(176, 122) == palette.files_scrollbar);

    viewmodel::TrackView setup;
    setup.screen = model::Screen::Setup;
    setup.setup.visible = true;
    const auto base = model::default_theme_colors();
    Framebuffer top, bottom;
    screen::draw_tracks(top, setup, base);
    setup.setup.first = viewmodel::SetupView::kRowCount - viewmodel::SetupView::kVisibleRows;
    setup.setup.focus = viewmodel::SetupView::kRowCount - 1;
    screen::draw_tracks(bottom, setup, base);
    assert(top.at(198, 20) == base.cyan && top.at(198, 151) != base.cyan);
    assert(bottom.at(198, 20) != base.cyan && bottom.at(198, 151) == base.cyan);
    assert(bottom.at(199, 151) != base.cyan);

    setup.setup.about = true;
    setup.playing = true;
    screen::draw_tracks(fb, setup, base);
    assert(fb.says("POCKET MUSIC LABORATORY") && fb.says("v" APP_VERSION));
    assert(fb.says("https://github.com/areichow/0lab") && fb.says("Esc Close"));
    assert(!fb.says("DIAGNOSTICS") && fb.says("SETUP"));

    viewmodel::TrackView seqset;
    seqset.screen = model::Screen::Setup;
    seqset.seq_settings.visible = true;
    seqset.seq_settings.focus = 0;
    seqset.seq_settings.dirty = true;
    seqset.seq_settings.rows[0] = {"Normal Gate Change", "1/8", false, true};
    seqset.seq_settings.rows[1] = {"Fine Gate Change", "1/32", false, false};
    seqset.seq_settings.rows[2] = {"Normal u-timing Change", "1200 ticks (5%)", false, false};
    seqset.seq_settings.rows[3] = {"Fine u-timing Change", "240 ticks (1%)", false, false};
    seqset.seq_settings.rows[4] = {"Step Seq Entry", "Gate Length", true, false};
    Framebuffer seqset_fb;
    screen::draw_tracks(seqset_fb, seqset, base);
    assert(seqset_fb.says("SEQ SETTINGS") && seqset_fb.says("1/8") && seqset_fb.says("1/32") &&
           seqset_fb.says("1200 ticks (5%)") && seqset_fb.says("240 ticks (1%)") &&
           seqset_fb.says("Gate Length") && seqset_fb.says("SAVE") && seqset_fb.says("DEFAULTS"));

    view.file_overlay.title = "MIDI IMPORT";
    view.file_overlay.notice = "Track 1 Bass: Overlapping same-pitch notes at step 1007";
    screen::draw_tracks(fb, view, palette);
    assert(fb.says("Track 1 Bass: Overlapping same-pitch notes at") && fb.says("step 1007"));
}

int main() {
    midi_log();
    chrome();
    sequencers();
    home_and_overlays();
    engine_cards();
    fx_slots();
    macro_cards();
    routing_cards();
    play_keys();
    tracks_overview_and_start_cues();
    mixer_console();
    song_matrix();
    wp57_zoom_transpose_scale_picker();
    wp510_eng_browser();
    wp512_learn_manager();
    wp515_help_overlay();
    wp516_files();
    std::cout << "Default theme, chrome, three sequencer grids, PAT, AUTO, ENG, FX, PLAY, TRACKS, MIXER, SONG, HUDs, WP 5.7/5.10/5.12/5.15/5.16 views and all modals passed\n";
}
