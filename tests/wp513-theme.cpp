// SPDX-License-Identifier: MIT
#include "application_config.h"
#include "theme_palette.h"
#include "track_canvas.h"
#include "splash_canvas.h"
#include "track_view.h"
#include "display.h"
#include "dina_bitmap.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

namespace {

class Framebuffer final : public IGfx {
public:
    std::array<uint32_t, 320 * 170> pixels{};
    uint32_t at(int x, int y) const { return pixels.at(static_cast<size_t>(y) * 320 + x); }
    void begin() override {}
    void clear(IGfxColor color) override { pixels.fill(color.color24()); }
    void drawPixel(int x, int y, IGfxColor color) override {
        if (x >= 0 && x < 320 && y >= 0 && y < 170) pixels.at(static_cast<size_t>(y) * 320 + x) = color.color24();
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
        for (unsigned char letter : std::string_view(text)) {
            if (letter < 32 || letter > 126) letter = '?';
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
        int err = dx + dy;
        while (true) {
            drawPixel(x, y, ink_);
            if (x == x1 && y == y1) break;
            const int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x += sx; }
            if (e2 <= dx) { err += dx; y += sy; }
        }
    }
    void drawImage(int, int, const uint16_t*, int, int) override {}
    void drawCircle(int, int, int, IGfxColor) override {}
    void drawKnobFace(int, int, int, IGfxColor, IGfxColor) override {}
    void setRotation(int) override {}
    void setTextColor(IGfxColor color) override { ink_ = color; }
    void setFont(GfxFont font) override {
        face_ = font == GfxFont::kDinaBold ? &view::dina::bold :
            font == GfxFont::kDinaRegular ? &view::dina::regular : &view::dina::compact;
    }
    void startWrite() override {}
    void endWrite() override {}
    void flush() override {}
    int textWidth(const char* text) const override { return static_cast<int>(std::string_view(text).size()) * face_->advance; }
    int fontHeight() const override { return face_->ascent + face_->descent; }
    int width() const override { return 320; }
    int height() const override { return 170; }
private:
    const view::dina::Face* face_ = &view::dina::compact;
    IGfxColor ink_{};
};

std::string read_text(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    assert(in.good());
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void write_text(const fs::path& p, const std::string& data) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    assert(out.good());
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    assert(out.good());
}

std::string extract_example(const std::string& conf, std::string_view marker) {
    const auto pos = conf.find(marker);
    assert(pos != std::string::npos);
    auto nl = conf.find('\n', pos);
    assert(nl != std::string::npos);
    std::string out;
    size_t cur = nl + 1;
    while (cur < conf.size()) {
        auto end = conf.find('\n', cur);
        if (end == std::string::npos) end = conf.size();
        const std::string line = conf.substr(cur, end - cur);
        cur = end + 1;
        if (line.empty()) break;
        if (line.rfind("# ", 0) == 0) out += line.substr(2) + "\n";
        else if (line.rfind("#", 0) == 0) out += line.substr(1) + "\n";
        else out += line + "\n";
    }
    assert(out.rfind("[theme]\n", 0) == 0);
    return out;
}

void test_factory_config_and_examples(const fs::path& factory_path) {
    const std::string text = read_text(factory_path);
    // Factory config has no legacy routing, no dark_mode assignment, and all defaults commented out.
    assert(text.find("[routing]") == std::string::npos);
    assert(text.find("\ndark_mode=") == std::string::npos);
    assert(text.find("# theme=default") != std::string::npos);
    assert(text.find("# global.system_mute=\n") != std::string::npos);
    assert(text.find("# global.system_brightness_up=\n") != std::string::npos);

    app::ApplicationConfig cfg;
    std::string err;
    assert(app::load_application_config(factory_path.string(), cfg, err));
    assert(err.empty());
    assert(cfg.theme == model::ThemeSelection::Default);
    assert(!cfg.external.midi_in && !cfg.external.midi_out && !cfg.external.usb_audio && !cfg.external.encoder);
    assert(!cfg.external.midi_learn_all_channels);
    assert(cfg.external.source.empty() && cfg.external.destination.empty() && cfg.external.audio_sink.empty());
    assert(cfg.external.encoder_bus == "/dev/i2c-1");
    assert(cfg.hotkeys.empty());

    // Factory file has no active [theme] block (examples are fully commented).
    const auto factory_raw = model::parse_theme_block(text);
    assert(!factory_raw.block_present);

    // Example 1 matches Default (dark) exactly.
    const std::string dark_example = extract_example(text, "# --- Example 1:");
    const auto parsed_dark = model::parse_theme_block(dark_example);
    assert(parsed_dark.block_present && parsed_dark.valid);
    assert(parsed_dark.colors == model::default_theme_colors());
    assert(model::is_dark_theme_colors(parsed_dark.colors));
}

void test_parser_validation_and_edge_cases(const std::string& dark_example) {
    // Spaces around '=' must preserve leading '#'.
    std::string spaced = dark_example;
    const auto pos = spaced.find("bg=#0F131A");
    assert(pos != std::string::npos);
    spaced.replace(pos, 10, "bg = #123456");
    const auto spaced_res = model::parse_theme_block(spaced);
    assert(spaced_res.block_present && spaced_res.valid);
    assert(spaced_res.colors.bg == 0x123456);

    // Themes saved before filesScrollbar / tool / toolDim / param* roles were introduced still resolve.
    std::string older_theme = dark_example;
    for (const char* opt : {"filesScrollbar=", "tool=", "toolDim=",
                            "paramGate=", "paramGateDim=", "paramVel=", "paramVelDim=",
                            "paramMicro=", "paramMicroDim=", "paramProb=", "paramProbDim=",
                            "paramPitch=", "paramPitchDim="}) {
        const auto pos_opt = older_theme.find(opt);
        assert(pos_opt != std::string::npos);
        older_theme.erase(pos_opt, older_theme.find('\n', pos_opt) - pos_opt + 1);
    }
    const auto older = model::parse_theme_block(older_theme);
    assert(older.valid && older.colors == model::default_theme_colors());
    assert(older.colors.tool == 0x60A5FA && older.colors.tool_dim == 0x1E3A5F);
    assert(older.colors.param_gate == 0xA78BFA && older.colors.param_gate_dim == 0x292149);
    assert(older.colors.param_vel == 0xFB923C && older.colors.param_vel_dim == 0x4A2714);
    assert(older.colors.param_micro == 0xF472B6 && older.colors.param_micro_dim == 0x461C34);
    assert(older.colors.param_prob == 0x34D399 && older.colors.param_prob_dim == 0x143B2E);
    assert(older.colors.param_pitch == 0x60A5FA && older.colors.param_pitch_dim == 0x1A2E4C);

    // Partial block (missing 1 key).
    std::string partial = dark_example;
    const auto rm = partial.find("white=#FFFFFF");
    assert(rm != std::string::npos);
    partial.erase(rm, partial.find('\n', rm) - rm + 1);
    const auto partial_res = model::parse_theme_block(partial);
    assert(partial_res.block_present && !partial_res.valid);
    assert(partial_res.colors == model::default_theme_colors());
    assert(partial_res.reason.find("white") != std::string::npos);

    // Malformed line inside [theme].
    const auto mal_line = model::parse_theme_block(dark_example + "not_a_key_value_line\n");
    assert(mal_line.block_present && !mal_line.valid);

    // Malformed [theme header (missing ']').
    std::string mal_hdr = dark_example;
    mal_hdr.replace(0, 7, "[theme");
    const auto mal_hdr_res = model::parse_theme_block(mal_hdr);
    assert(mal_hdr_res.block_present && !mal_hdr_res.valid);

    // Malformed section header after [theme].
    const auto mal_after = model::parse_theme_block(dark_example + "[broken\n");
    assert(mal_after.block_present && !mal_after.valid);

    // Duplicate [theme] block.
    const auto dup_block = model::parse_theme_block(dark_example + "\n" + dark_example);
    assert(dup_block.block_present && !dup_block.valid);
    assert(dup_block.reason.find("duplicate") != std::string::npos);

    // Duplicate key.
    const auto dup_key = model::parse_theme_block(dark_example + "bg=#0F131A\n");
    assert(dup_key.block_present && !dup_key.valid);
    assert(dup_key.reason.find("duplicate key bg") != std::string::npos);

    // Unknown key.
    const auto unk_key = model::parse_theme_block(dark_example + "accentExtra=#112233\n");
    assert(unk_key.block_present && !unk_key.valid);
    assert(unk_key.reason.find("unknown key") != std::string::npos);

    // Invalid hex formats: missing #, 3-digit, 8-digit, non-hex, trailing junk, empty.
    for (const char* bad : {"0F131A", "#FFF", "#0F131AFF", "#0F131G", "#0F131A extra", "#0F131A#112233", ""}) {
        std::string invalid = dark_example;
        const auto p = invalid.find("bg=#0F131A");
        assert(p != std::string::npos);
        const auto nl = invalid.find('\n', p);
        invalid.replace(p, nl - p, std::string("bg=") + bad);
        const auto r = model::parse_theme_block(invalid);
        assert(r.block_present && !r.valid);
        assert(r.colors == model::default_theme_colors());
    }
}

void test_precedence_and_save_preservation(const fs::path& scratch,
                                           const std::string& dark_example) {
    const fs::path factory = scratch / "factory.conf";
    const fs::path user = scratch / "user.conf";

    // 1. Factory has a complete Default example and no user config.
    write_text(factory, "[application]\ntheme=user\n\n" + dark_example);
    fs::remove(user);
    {
        const auto r = app::resolve_theme_config(model::ThemeSelection::User, factory.string(), user.string());
        assert(!r.fallback && r.colors == model::default_theme_colors());
    }

    // 2. User settings without a theme block retain the factory colors.
    write_text(user, "[application]\ndark_mode=no\n[external]\nmidi_learn_all_channels=yes\n");
    {
        app::ApplicationConfig cfg;
        std::string err;
        assert(app::load_application_config(factory.string(), cfg, err));
        assert(cfg.theme == model::ThemeSelection::User);
        assert(app::load_application_config(user.string(), cfg, err));
        assert(cfg.theme == model::ThemeSelection::User); // user omitted theme=, so factory selection holds; dark_mode ignored
        assert(cfg.external.midi_learn_all_channels);
        const auto r = app::resolve_theme_config(cfg.theme, factory.string(), user.string());
        assert(!r.fallback && r.colors == model::default_theme_colors());
    }

    // 3. Invalid user selector overrides factory theme=user and resolves to Default.
    write_text(user, "[application]\ntheme=bogus\n[external]\nencoder=yes\n");
    {
        app::ApplicationConfig cfg;
        std::string err;
        assert(app::load_application_config(factory.string(), cfg, err));
        assert(cfg.theme == model::ThemeSelection::User);
        assert(!app::load_application_config(user.string(), cfg, err));
        assert(cfg.theme == model::ThemeSelection::Default);
        assert(cfg.external.encoder); // other valid settings still apply
    }

    // 4. User has PARTIAL [theme] block while factory has complete valid [theme] -> MUST NOT combine or fall through to factory!
    write_text(user, "[application]\ntheme=user\n[theme]\nbg=#123456\n");
    {
        const auto r = app::resolve_theme_config(model::ThemeSelection::User, factory.string(), user.string());
        assert(r.fallback);
        assert(r.requested == model::ThemeSelection::User);
        assert(r.colors == model::default_theme_colors());
        assert(!r.fallback_reason.empty());
    }

    // 5. User has complete valid customized [theme] -> overrides factory valid [theme].
    std::string custom = dark_example;
    custom.replace(custom.find("bg=#0F131A"), 10, "bg=#123456");
    write_text(user, "# top comment\n[application]\ndark_mode=no\ntheme=user # user inline\n\n"
                     "[hotkeys]\nglobal.system_mute=Ctrl+Alt+M\n\n" + custom);
    {
        const auto r = app::resolve_theme_config(model::ThemeSelection::User, factory.string(), user.string());
        assert(!r.fallback && r.colors.bg == 0x123456);
    }

    // 6. Save preserves [theme] text verbatim, preserves comments/dark_mode/hotkeys, does not add [routing].
    {
        app::ApplicationConfig cfg;
        std::string err;
        assert(app::load_application_config(user.string(), cfg, err));
        cfg.theme = model::ThemeSelection::Default;
        cfg.external.encoder = true;
        assert(app::save_application_config(user.string(), cfg, err));
        const std::string saved = read_text(user);
        assert(saved.find("# top comment\n") != std::string::npos);
        assert(saved.find("dark_mode=no\n") != std::string::npos);
        assert(saved.find("theme=default # user inline\n") != std::string::npos);
        assert(saved.find("global.system_mute=Ctrl+Alt+M\n") != std::string::npos);
        assert(saved.find(custom) != std::string::npos);
        assert(saved.find("[routing]") == std::string::npos);
        assert(saved.find("encoder=yes\n") != std::string::npos);
    }

    // 7. Save preserves an INVALID [theme] block and requested theme=user verbatim.
    const std::string broken_block = "[theme]\nbg = #123456\n# broken partial\n";
    write_text(user, "[application]\n# theme=default\n\n" + broken_block);
    {
        app::ApplicationConfig cfg;
        cfg.theme = model::ThemeSelection::User;
        std::string err;
        assert(app::save_application_config(user.string(), cfg, err));
        const std::string saved = read_text(user);
        assert(saved.find("theme=user\n") != std::string::npos);
        assert(saved.find(broken_block) != std::string::npos);
        // Should not have created a duplicate [application] section.
        const auto first_app = saved.find("[application]");
        assert(first_app != std::string::npos);
        assert(saved.find("[application]", first_app + 1) == std::string::npos);
    }
}

void test_canvas_and_splash_parity(const std::string& dark_example) {
    const auto parsed_dark = model::parse_theme_block(dark_example);
    assert(parsed_dark.valid);

    viewmodel::TrackView view;
    view.track_label = "T-01 BASS";
    view.playing = true;
    view.taking = true;
    view.battery = {true, false, true, 12};
    view.playing_pattern = "A1";
    view.editing_pattern = "A2";
    view.context = "16st";
    view.property = "G:1.0";
    view.pager = "B1/1";

    // Built-in Default vs copied dark User block: bit-exact framebuffer match.
    Framebuffer fb_default, fb_user_dark;
    screen::draw_tracks(fb_default, view, model::default_theme_colors());
    screen::draw_tracks(fb_user_dark, view, parsed_dark.colors);
    assert(fb_default.pixels == fb_user_dark.pixels);

    // Custom 'white' role visibly changes TAKE & critical-battery foreground!
    model::ThemeColors custom = model::default_theme_colors();
    custom.white = 0xFFE066;
    Framebuffer fb_custom;
    screen::draw_tracks(fb_custom, view, custom);
    assert(fb_custom.pixels != fb_default.pixels);
    bool found_custom_white = false;
    for (int y = 3; y < 15; ++y) {
        for (int x = 166; x < 204; ++x) {
            if (fb_custom.at(x, y) == 0xFFE066) found_custom_white = true;
        }
    }
    assert(found_custom_white);

    // Legacy splashWaveInk remains accepted but no longer changes the flask.
    screen::SplashState splash{"Loading...", 0.5f, "v0.3.0"};
    Framebuffer sp_default, sp_user_dark, sp_custom;
    screen::draw_splash(sp_default, splash, model::default_theme_colors());
    screen::draw_splash(sp_user_dark, splash, parsed_dark.colors);
    assert(sp_default.pixels == sp_user_dark.pixels);

    custom.splash_wave_ink = 0xFF00AA;
    screen::draw_splash(sp_custom, splash, custom);
    assert(sp_custom.pixels == sp_default.pixels);
}

} // namespace

int main(int argc, char** argv) {
    assert(argc >= 3);
    const fs::path factory_path = argv[1];
    const fs::path scratch = argv[2];
    fs::create_directories(scratch);

    const std::string factory_text = read_text(factory_path);
    const std::string dark_example = extract_example(factory_text, "# --- Example 1:");

    test_factory_config_and_examples(factory_path);
    test_parser_validation_and_edge_cases(dark_example);
    test_precedence_and_save_preservation(scratch, dark_example);
    test_canvas_and_splash_parity(dark_example);

    std::cout << "WP 5.13 theme schema, parser, precedence, save preservation and canvas/splash parity passed\n";
    return 0;
}
