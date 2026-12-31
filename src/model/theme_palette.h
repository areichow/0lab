// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace model {

enum class ThemeSelection : uint8_t {
    Default = 0,
    User = 1,
};

// Resolved RGB888 semantic colors shared across track canvas, splash, LVGL widgets, and toasts.
struct ThemeColors {
    // Track canvas (23 keys)
    uint32_t bg = 0x0F131A;
    uint32_t panel = 0x171D27;
    uint32_t card = 0x1B2230;
    uint32_t cell_off = 0x171E2B;
    uint32_t border = 0x2E384B;
    uint32_t border_strong = 0x64748B;
    uint32_t text = 0xEEF2F7;
    uint32_t muted = 0x8894A8;
    uint32_t peach = 0xF4A27E;
    uint32_t peach_dim = 0x4A2E25;
    uint32_t cyan = 0x22D3EE;
    uint32_t files_scrollbar = 0x22D3EE;
    uint32_t cyan_dim = 0x163946;
    uint32_t mint = 0x35C99A;
    uint32_t mint_dim = 0x153B31;
    uint32_t purple = 0xC084FC;
    uint32_t purple_dim = 0x3B2454;
    uint32_t yellow = 0xFACC15;
    uint32_t yellow_dim = 0x423813;
    uint32_t red = 0xEF4444;
    uint32_t red_dim = 0x4A1B1F;
    uint32_t tool = 0x60A5FA;
    uint32_t tool_dim = 0x1E3A5F;
    uint32_t param_gate = 0xA78BFA;
    uint32_t param_gate_dim = 0x292149;
    uint32_t param_vel = 0xFB923C;
    uint32_t param_vel_dim = 0x4A2714;
    uint32_t param_micro = 0xF472B6;
    uint32_t param_micro_dim = 0x461C34;
    uint32_t param_prob = 0x34D399;
    uint32_t param_prob_dim = 0x143B2E;
    uint32_t param_pitch = 0x60A5FA;
    uint32_t param_pitch_dim = 0x1A2E4C;
    uint32_t black_key = 0x131822;
    uint32_t white = 0xFFFFFF;

    // Legacy compatibility key, unused (1 key)
    uint32_t splash_wave_ink = 0x000000;

    // LVGL surfaces and widgets (14 keys)
    uint32_t lvgl_bg = 0x101014;
    uint32_t lvgl_surface = 0x18181C;
    uint32_t lvgl_bar = 0x0F0F0F;
    uint32_t lvgl_button = 0x141414;
    uint32_t lvgl_border = 0x3D3D3D;
    uint32_t lvgl_text = 0xE6E6E6;
    uint32_t lvgl_text_disabled = 0x616161;
    uint32_t lvgl_primary = 0x63E2B7;
    uint32_t lvgl_success = 0x63E2B7;
    uint32_t lvgl_info = 0x70C0E8;
    uint32_t lvgl_warning = 0xF2C97D;
    uint32_t lvgl_error = 0xE88080;

    // Toasts (6 keys)
    uint32_t toast_panel = 0x232632;
    uint32_t toast_text = 0xECEAF0;
    uint32_t toast_success = 0x9CDEC4;
    uint32_t toast_warning = 0xF2BC9F;
    uint32_t toast_error = 0xF3A6B8;
    uint32_t toast_neutral = 0xA9A9BB;

    bool operator==(const ThemeColors& other) const;
    bool operator!=(const ThemeColors& other) const { return !(*this == other); }
};

struct ThemeKeyDescriptor {
    const char* name;
    uint32_t ThemeColors::* member;
};

constexpr std::size_t kThemeKeyCount = 54;

const std::array<ThemeKeyDescriptor, kThemeKeyCount>& theme_key_descriptors();

ThemeColors default_theme_colors();
ThemeColors legacy_light_theme_colors();

// Perceived-luminance check on canvas background for LVGL default theme & desktop simulator shell.
bool is_dark_theme_colors(const ThemeColors& colors);

bool parse_hex_rgb888(std::string_view text, uint32_t& out_rgb);

struct ThemeParseResult {
    bool block_present = false;
    bool valid = false;
    ThemeColors colors = default_theme_colors();
    std::string reason; // Concise failure reason when block_present && !valid (or absent)
};

// Parse and strictly validate the [theme] block from INI text.
ThemeParseResult parse_theme_block(std::string_view text);

// Parse [application] theme selector string ("default" or "user").
bool parse_theme_selection(std::string_view text, ThemeSelection& out);
const char* format_theme_selection(ThemeSelection selection);

} // namespace model
