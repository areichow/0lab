// SPDX-License-Identifier: MIT
#include "user_migration.h"
#include "splash_canvas.h"
#include "polyphonic/project_file.h"
#include "polyphonic/track_file.h"
#include "display.h"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

class CaptureGfx final : public IGfx {
public:
    CaptureGfx(int w, int h) : w_(w), h_(h), pixels_(size_t(w) * h, 0) {}

    void begin() override {}
    void clear(IGfxColor color) override { std::fill(pixels_.begin(), pixels_.end(), color.color24()); }
    void drawPixel(int x, int y, IGfxColor color) override {
        if (x >= 0 && x < w_ && y >= 0 && y < h_) pixels_[size_t(y) * w_ + x] = color.color24();
    }
    void drawText(int x, int y, const char* text) override {
        texts_.push_back({x, y, text ? text : ""});
    }
    void drawImage(int, int, const uint16_t*, int, int) override {}
    void drawRect(int x, int y, int w, int h, IGfxColor color) override {
        fillRect(x, y, w, 1, color);
        fillRect(x, y + h - 1, w, 1, color);
        fillRect(x, y, 1, h, color);
        fillRect(x + w - 1, y, 1, h, color);
    }
    void drawCircle(int, int, int, IGfxColor) override {}
    void drawKnobFace(int, int, int, IGfxColor, IGfxColor) override {}
    void fillRect(int x, int y, int w, int h, IGfxColor color) override {
        for (int yy = std::max(0, y); yy < std::min(h_, y + h); ++yy)
            for (int xx = std::max(0, x); xx < std::min(w_, x + w); ++xx)
                pixels_[size_t(yy) * w_ + xx] = color.color24();
    }
    void drawLine(int32_t x0, int32_t y0, int32_t x1, int32_t y1) override {
        drawPixel(x0, y0, text_color_);
        drawPixel(x1, y1, text_color_);
    }
    void setRotation(int) override {}
    void setTextColor(IGfxColor color) override { text_color_ = color; }
    void setFont(GfxFont) override {}
    void startWrite() override {}
    void endWrite() override {}
    void flush() override {}
    int textWidth(const char* text) const override { return text ? int(std::string(text).size()) * 6 : 0; }
    int fontHeight() const override { return 10; }
    int width() const override { return w_; }
    int height() const override { return h_; }

    uint32_t at(int x, int y) const { return pixels_[size_t(y) * w_ + x]; }
    bool has_color_in_box(uint32_t rgb, int x0, int y0, int x1, int y1) const {
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
                if (at(x, y) == rgb) return true;
        return false;
    }
    bool has_text(const std::string& needle) const {
        for (const auto& t : texts_)
            if (t.text.find(needle) != std::string::npos) return true;
        return false;
    }

private:
    struct TextDraw { int x; int y; std::string text; };
    int w_, h_;
    std::vector<uint32_t> pixels_;
    std::vector<TextDraw> texts_;
    IGfxColor text_color_ = IGfxColor::White();
};

void write_bytes(const fs::path& p, const std::string& data) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    assert(out.good());
    out.write(data.data(), std::streamsize(data.size()));
    assert(out.good());
}

std::string read_bytes(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    assert(in.good());
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void test_fresh_user_noop(const fs::path& root) {
    const fs::path base = root / "fresh";
    app::MigrationPaths paths{base / "home", base / "config", base / "data"};
    fs::create_directories(paths.home);
    assert(!app::has_legacy_zeroacid_data(paths));
    const auto report = app::migrate_legacy_zeroacid_data(paths);
    assert(report.ok());
    assert(!report.any_legacy_found());
}

void test_full_one_way_migration(const fs::path& root) {
    const fs::path base = root / "full";
    app::MigrationPaths paths{base / "home", base / "config", base / "data"};
    const std::string conf_data = "[application]\ndark_mode=1\n";
    const std::string proj_data = "ZEROACID TRACKS 11\nlegacy-project-payload\n";
    const std::string wav_data = "RIFF\x24\x00\x00\x00WAVEfmt ";

    write_bytes(paths.home / ".zeroacid.conf", conf_data);
    write_bytes(paths.xdg_config_home / "zeroacid" / "zeroacid.conf", conf_data);
    write_bytes(paths.xdg_data_home / "zeroacid" / "tracks" / "BEAT.ztrack", proj_data);
    write_bytes(paths.xdg_data_home / "zeroacid" / "recordings" / "take1.wav", wav_data);

    assert(app::has_legacy_zeroacid_data(paths));
    std::vector<std::string> milestones;
    const auto report = app::migrate_legacy_zeroacid_data(paths, [&](const std::string& msg) {
        milestones.push_back(msg);
    });
    assert(report.ok());
    assert(report.migrated_config);
    assert(report.migrated_files == 2);
    assert(report.renamed_projects == 1);
    assert(report.collisions == 0);
    assert(!milestones.empty());

    assert(read_bytes(paths.home / ".0lab.conf") == conf_data);
    assert(read_bytes(paths.xdg_data_home / "0lab" / "tracks" / "BEAT.0tr") == proj_data);
    assert(read_bytes(paths.xdg_data_home / "0lab" / "recordings" / "take1.wav") == wav_data);

    assert(!fs::exists(paths.home / ".zeroacid.conf"));
    assert(!fs::exists(paths.xdg_config_home / "zeroacid"));
    assert(!fs::exists(paths.xdg_data_home / "zeroacid"));
    assert(!app::has_legacy_zeroacid_data(paths));
}

void test_collision_and_non_overwrite(const fs::path& root) {
    const fs::path base = root / "collision";
    app::MigrationPaths paths{base / "home", base / "config", base / "data"};

    const std::string existing_conf = "[application]\ndark_mode=0\n";
    const std::string legacy_conf = "[application]\ndark_mode=1\n";
    write_bytes(paths.home / ".0lab.conf", existing_conf);
    write_bytes(paths.home / ".zeroacid.conf", legacy_conf);

    const std::string existing_shared = "EXISTING 0TR DATA\n";
    const std::string legacy_shared = "LEGACY ZTRACK DATA\n";
    const std::string existing_long = "EXISTING LONG\n";
    const std::string legacy_long = "LEGACY LONG\n";
    const std::string existing_wav = "NEW_WAV";
    const std::string legacy_wav = "OLD_WAV";

    write_bytes(paths.xdg_data_home / "0lab" / "tracks" / "SHARED.0tr", existing_shared);
    write_bytes(paths.xdg_data_home / "zeroacid" / "tracks" / "SHARED.ztrack", legacy_shared);
    write_bytes(paths.xdg_data_home / "0lab" / "tracks" / "TWENTY_CHAR_PROJECT1.0tr", existing_long);
    write_bytes(paths.xdg_data_home / "zeroacid" / "tracks" / "TWENTY_CHAR_PROJECT1.ztrack", legacy_long);
    write_bytes(paths.xdg_data_home / "0lab" / "recordings" / "clip.wav", existing_wav);
    write_bytes(paths.xdg_data_home / "zeroacid" / "recordings" / "clip.wav", legacy_wav);

    const auto report = app::migrate_legacy_zeroacid_data(paths);
    assert(report.ok());
    assert(!report.migrated_config);
    assert(report.preserved_existing == 1);
    assert(report.collisions == 3);
    assert(report.migrated_files == 3);
    assert(report.renamed_projects == 2);

    // Existing destination data is never overwritten.
    assert(read_bytes(paths.home / ".0lab.conf") == existing_conf);
    assert(read_bytes(paths.home / ".zeroacid.conf") == legacy_conf);
    assert(read_bytes(paths.xdg_data_home / "0lab" / "tracks" / "SHARED.0tr") == existing_shared);
    assert(read_bytes(paths.xdg_data_home / "0lab" / "tracks" / "SHARED_MIG1.0tr") == legacy_shared);
    assert(lab_file_name("SHARED_MIG1"));

    assert(read_bytes(paths.xdg_data_home / "0lab" / "tracks" / "TWENTY_CHAR_PROJECT1.0tr") == existing_long);
    assert(read_bytes(paths.xdg_data_home / "0lab" / "tracks" / "TWENTY_CHAR_PRO_MIG1.0tr") == legacy_long);
    assert(lab_file_name("TWENTY_CHAR_PRO_MIG1"));

    assert(read_bytes(paths.xdg_data_home / "0lab" / "recordings" / "clip.wav") == existing_wav);
    assert(read_bytes(paths.xdg_data_home / "0lab" / "recordings" / "clip_migrated.wav") == legacy_wav);
    assert(!fs::exists(paths.xdg_data_home / "zeroacid"));
}

void test_failure_retains_sources(const fs::path& root) {
    const fs::path base = root / "fail";
    app::MigrationPaths paths{base / "home", base / "config", base / "data"};
    const fs::path src = paths.xdg_data_home / "zeroacid" / "tracks" / "KEEPME.ztrack";
    const fs::path target_tracks = paths.xdg_data_home / "0lab" / "tracks";
    write_bytes(src, "IMPORTANT PROJECT\n");
    fs::create_directories(target_tracks);
    fs::permissions(target_tracks, fs::perms::owner_read | fs::perms::owner_exec);

    const auto report = app::migrate_legacy_zeroacid_data(paths);
    fs::permissions(target_tracks, fs::perms::owner_all);

    assert(!report.ok());
    assert(fs::exists(src));
    assert(read_bytes(src) == "IMPORTANT PROJECT\n");
}

void test_0tr_and_ztrack_compatibility(const fs::path& root) {
    const fs::path dir = root / "formats";
    fs::create_directories(dir);
    LabProject settings{};
    model::TrackProject project = model::track_project_example(settings, false);

    const fs::path zero_tr = dir / "COMPAT.0tr";
    const fs::path ztrack = dir / "LEGACY.ztrack";
    assert(!model::track_file_save(zero_tr, settings, project, true));
    const std::string saved = read_bytes(zero_tr);
    assert(saved.rfind("ZEROACID TRACKS 14\n", 0) == 0);
    assert(saved.find("\nkeyboard 0 0 3\nmaster 0\n") != std::string::npos);
    write_bytes(ztrack, saved);

    LabProject loaded_a{}, loaded_b{};
    model::TrackProject proj_a, proj_b;
    assert(!model::track_file_load(zero_tr, loaded_a, proj_a));
    assert(!model::track_file_load(ztrack, loaded_b, proj_b));
    assert(loaded_a.bpm == loaded_b.bpm);
    assert(proj_a.parts.size() == proj_b.parts.size());
}

void test_splash_rendering() {
    for (bool dark : {true, false}) {
        CaptureGfx gfx(320, 170);
        screen::SplashState state{"Migrating ZeroAcid projects...", 0.5f, "v0.3.0"};
        screen::draw_splash(gfx, state, dark);

        const uint32_t expected_bg = dark ? 0x0f131au : 0xffffffu;
        assert(gfx.at(0, 0) == expected_bg);
        assert(gfx.has_text("POCKET MUSIC LABORATORY"));
        assert(gfx.has_text("v0.3.0"));
        assert(gfx.has_text("Migrating ZeroAcid projects..."));

        const uint32_t mint = dark ? 0x35c99au : 0x18a058u;
        const uint32_t peach = dark ? 0xf4a27eu : 0xc2410cu;
        const uint32_t cyan = dark ? 0x22d3eeu : 0x0284c7u;
        const uint32_t yellow = dark ? 0xfacc15u : 0xb45309u;
        const uint32_t purple = dark ? 0xc084fcu : 0x9333eau;
        for (uint32_t c : {mint, peach, cyan, yellow, purple}) {
            assert(gfx.has_color_in_box(c, 20, 18, 108, 120));
        }

        // Verify simple black '0' inside top green rim, no waveform in green body,
        // and 1px black waveforms in orange (saw), blue (sine), and yellow (square).
        int zero_px = 0;
        int green_body_ink = 0;
        int orange_ink = 0;
        int blue_ink = 0;
        int yellow_ink = 0;
        for (int py = 0; py < 102; ++py) {
            const float v = (float(py) + 0.5f) / 102.0f;
            for (int px = 0; px < 88; ++px) {
                if (gfx.at(20 + px, 18 + py) != 0x000000u) continue;
                const float u = (float(px) + 0.5f) / 88.0f;
                const float d = 0.84f * u + 0.44f * v;
                if (d < 0.50f) {
                    if (v <= 0.13f) ++zero_px;
                    else ++green_body_ink;
                } else if (d < 0.69f) {
                    ++orange_ink;
                } else if (d < 0.87f) {
                    ++blue_ink;
                } else if (d < 1.06f) {
                    ++yellow_ink;
                }
            }
        }
        assert(zero_px >= 12 && zero_px <= 24);
        assert(green_body_ink == 0);
        assert(orange_ink >= 30 && orange_ink <= 140);
        assert(blue_ink >= 20 && blue_ink <= 120);
        assert(yellow_ink >= 20 && yellow_ink <= 120);
    }
}

} // namespace

int main(int argc, char** argv) {
    assert(argc >= 2);
    const fs::path root(argv[1]);
    test_fresh_user_noop(root);
    test_full_one_way_migration(root);
    test_collision_and_non_overwrite(root);
    test_failure_retains_sources(root);
    test_0tr_and_ztrack_compatibility(root);
    test_splash_rendering();
    std::printf("WP 5.0 unit checks passed\n");
    return 0;
}
