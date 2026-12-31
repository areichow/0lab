// SPDX-License-Identifier: MIT
#include "theme_palette.h"

#include <cctype>
#include <string>

namespace model {
namespace {

std::string_view trim_view(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return sv;
}

bool eq_ignore_case(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool is_valid_section_name(std::string_view name) {
    if (name.empty()) return false;
    for (char c : name) {
        if (c == '[' || c == ']' || c == ' ' || c == '\t') return false;
    }
    return true;
}

// Check if a malformed "[..." header looks like an attempted [theme] header.
bool malformed_header_mentions_theme(std::string_view clean) {
    if (clean.empty() || clean.front() != '[') return false;
    std::string_view rest = clean.substr(1);
    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1);
    if (rest.size() < 5) return false;
    if (!eq_ignore_case(rest.substr(0, 5), "theme")) return false;
    if (rest.size() == 5) return true;
    const char next = rest[5];
    return next == ']' || next == ' ' || next == '\t' || next == '#' || next == ';';
}

// Strip an inline comment preceded by horizontal whitespace, preserving a leading '#'.
std::string_view strip_inline_comment_preserving_leading_hash(std::string_view value) {
    value = trim_view(value);
    for (std::size_t i = 1; i < value.size(); ++i) {
        if (value[i] == '#' && (value[i - 1] == ' ' || value[i - 1] == '\t')) {
            return trim_view(value.substr(0, i));
        }
    }
    return value;
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

} // namespace

const std::array<ThemeKeyDescriptor, kThemeKeyCount>& theme_key_descriptors() {
    static const std::array<ThemeKeyDescriptor, kThemeKeyCount> kKeys = {{
        {"bg", &ThemeColors::bg},
        {"panel", &ThemeColors::panel},
        {"card", &ThemeColors::card},
        {"cellOff", &ThemeColors::cell_off},
        {"border", &ThemeColors::border},
        {"borderStrong", &ThemeColors::border_strong},
        {"text", &ThemeColors::text},
        {"muted", &ThemeColors::muted},
        {"peach", &ThemeColors::peach},
        {"peachDim", &ThemeColors::peach_dim},
        {"cyan", &ThemeColors::cyan},
        {"cyanDim", &ThemeColors::cyan_dim},
        {"filesScrollbar", &ThemeColors::files_scrollbar},
        {"mint", &ThemeColors::mint},
        {"mintDim", &ThemeColors::mint_dim},
        {"purple", &ThemeColors::purple},
        {"purpleDim", &ThemeColors::purple_dim},
        {"yellow", &ThemeColors::yellow},
        {"yellowDim", &ThemeColors::yellow_dim},
        {"red", &ThemeColors::red},
        {"redDim", &ThemeColors::red_dim},
        {"tool", &ThemeColors::tool},
        {"toolDim", &ThemeColors::tool_dim},
        {"paramGate", &ThemeColors::param_gate},
        {"paramGateDim", &ThemeColors::param_gate_dim},
        {"paramVel", &ThemeColors::param_vel},
        {"paramVelDim", &ThemeColors::param_vel_dim},
        {"paramMicro", &ThemeColors::param_micro},
        {"paramMicroDim", &ThemeColors::param_micro_dim},
        {"paramProb", &ThemeColors::param_prob},
        {"paramProbDim", &ThemeColors::param_prob_dim},
        {"paramPitch", &ThemeColors::param_pitch},
        {"paramPitchDim", &ThemeColors::param_pitch_dim},
        {"blackKey", &ThemeColors::black_key},
        {"white", &ThemeColors::white},
        {"splashWaveInk", &ThemeColors::splash_wave_ink},
        {"lvglBg", &ThemeColors::lvgl_bg},
        {"lvglSurface", &ThemeColors::lvgl_surface},
        {"lvglBar", &ThemeColors::lvgl_bar},
        {"lvglButton", &ThemeColors::lvgl_button},
        {"lvglBorder", &ThemeColors::lvgl_border},
        {"lvglText", &ThemeColors::lvgl_text},
        {"lvglTextDisabled", &ThemeColors::lvgl_text_disabled},
        {"lvglPrimary", &ThemeColors::lvgl_primary},
        {"lvglSuccess", &ThemeColors::lvgl_success},
        {"lvglInfo", &ThemeColors::lvgl_info},
        {"lvglWarning", &ThemeColors::lvgl_warning},
        {"lvglError", &ThemeColors::lvgl_error},
        {"toastPanel", &ThemeColors::toast_panel},
        {"toastText", &ThemeColors::toast_text},
        {"toastSuccess", &ThemeColors::toast_success},
        {"toastWarning", &ThemeColors::toast_warning},
        {"toastError", &ThemeColors::toast_error},
        {"toastNeutral", &ThemeColors::toast_neutral},
    }};
    return kKeys;
}

bool ThemeColors::operator==(const ThemeColors& other) const {
    for (const auto& desc : theme_key_descriptors()) {
        if (this->*(desc.member) != other.*(desc.member)) return false;
    }
    return true;
}

ThemeColors default_theme_colors() {
    return ThemeColors{};
}

ThemeColors legacy_light_theme_colors() {
    ThemeColors c;
    c.bg = 0xFFFFFF;
    c.panel = 0xF1F5F9;
    c.card = 0xF8FAFC;
    c.cell_off = 0xE2E8F0;
    c.border = 0xCBD5E1;
    c.border_strong = 0x475569;
    c.text = 0x1F2225;
    c.muted = 0x64748B;
    c.peach = 0xC2410C;
    c.peach_dim = 0xFFEDD5;
    c.cyan = 0x0284C7;
    c.cyan_dim = 0xE0F2FE;
    c.files_scrollbar = c.cyan;
    c.mint = 0x18A058;
    c.mint_dim = 0xDCFCE7;
    c.purple = 0x9333EA;
    c.purple_dim = 0xF3E8FF;
    c.yellow = 0xB45309;
    c.yellow_dim = 0xFEF3C7;
    c.red = 0xD03050;
    c.red_dim = 0xFFE4E6;
    c.tool = 0x2563EB;
    c.tool_dim = 0xDBEAFE;
    c.param_gate = 0x7C3AED;
    c.param_gate_dim = 0xEDE9FE;
    c.param_vel = 0xEA580C;
    c.param_vel_dim = 0xFFEDD5;
    c.param_micro = 0xDB2777;
    c.param_micro_dim = 0xFCE7F3;
    c.param_prob = 0x059669;
    c.param_prob_dim = 0xD1FAE5;
    c.param_pitch = 0x2563EB;
    c.param_pitch_dim = 0xDBEAFE;
    c.black_key = 0xE2E8F0;
    c.white = 0xFFFFFF;
    c.splash_wave_ink = 0x000000;
    c.lvgl_bg = 0xFFFFFF;
    c.lvgl_surface = 0xFFFFFF;
    c.lvgl_bar = 0xFAFAFC;
    c.lvgl_button = 0xF5F5F5;
    c.lvgl_border = 0xE0E0E6;
    c.lvgl_text = 0x1F2225;
    c.lvgl_text_disabled = 0xC2C2C2;
    c.lvgl_primary = 0x18A058;
    c.lvgl_success = 0x18A058;
    c.lvgl_info = 0x2080F0;
    c.lvgl_warning = 0xF0A020;
    c.lvgl_error = 0xD03050;
    c.toast_panel = 0x232632;
    c.toast_text = 0xECEAF0;
    c.toast_success = 0x9CDEC4;
    c.toast_warning = 0xF2BC9F;
    c.toast_error = 0xF3A6B8;
    c.toast_neutral = 0xA9A9BB;
    return c;
}

bool is_dark_theme_colors(const ThemeColors& colors) {
    const uint32_t r = (colors.bg >> 16) & 0xFFu;
    const uint32_t g = (colors.bg >> 8) & 0xFFu;
    const uint32_t b = colors.bg & 0xFFu;
    return (299u * r + 587u * g + 114u * b) < 128000u;
}

bool parse_hex_rgb888(std::string_view text, uint32_t& out_rgb) {
    if (text.size() != 7 || text[0] != '#') return false;
    uint32_t rgb = 0;
    for (std::size_t i = 1; i < 7; ++i) {
        const int d = hex_digit(text[i]);
        if (d < 0) return false;
        rgb = (rgb << 4) | static_cast<uint32_t>(d);
    }
    out_rgb = rgb;
    return true;
}

bool parse_theme_selection(std::string_view text, ThemeSelection& out) {
    const auto clean = trim_view(text);
    if (eq_ignore_case(clean, "default")) {
        out = ThemeSelection::Default;
        return true;
    }
    if (eq_ignore_case(clean, "user")) {
        out = ThemeSelection::User;
        return true;
    }
    return false;
}

const char* format_theme_selection(ThemeSelection selection) {
    return selection == ThemeSelection::User ? "user" : "default";
}

ThemeParseResult parse_theme_block(std::string_view text) {
    ThemeParseResult result;
    const auto& keys = theme_key_descriptors();
    std::array<bool, kThemeKeyCount> seen{};
    ThemeColors parsed = default_theme_colors();

    bool in_theme = false;
    int theme_block_count = 0;
    bool malformed_non_theme_header = false;
    std::string first_error;
    auto record_error = [&](std::string msg) {
        if (first_error.empty()) first_error = std::move(msg);
    };

    std::size_t pos = 0;
    while (pos <= text.size()) {
        const std::size_t nl = text.find('\n', pos);
        const std::string_view raw_line = nl == std::string_view::npos ? text.substr(pos) : text.substr(pos, nl - pos);
        pos = nl == std::string_view::npos ? text.size() + 1 : nl + 1;

        const std::string_view clean = trim_view(raw_line);
        if (clean.empty() || clean.front() == '#' || clean.front() == ';') continue;

        if (clean.front() == '[') {
            if (clean.size() >= 2 && clean.back() == ']') {
                const std::string_view sec = trim_view(clean.substr(1, clean.size() - 2));
                if (is_valid_section_name(sec)) {
                    if (sec == "theme") {
                        result.block_present = true;
                        ++theme_block_count;
                        in_theme = true;
                        if (theme_block_count > 1) {
                            record_error("duplicate [theme]");
                        }
                    } else {
                        in_theme = false;
                    }
                    continue;
                }
            }
            // Malformed section header
            if (in_theme) {
                record_error("malformed section header");
                in_theme = false;
            } else if (malformed_header_mentions_theme(clean)) {
                result.block_present = true;
                record_error("malformed [theme] header");
            } else {
                malformed_non_theme_header = true;
            }
            continue;
        }

        if (!in_theme) continue;

        const std::size_t eq = clean.find('=');
        if (eq == std::string_view::npos) {
            record_error("malformed line in [theme]");
            continue;
        }

        const std::string_view key = trim_view(clean.substr(0, eq));
        const std::string_view val = strip_inline_comment_preserving_leading_hash(clean.substr(eq + 1));

        if (key.empty()) {
            record_error("malformed line in [theme]");
            continue;
        }

        std::size_t found = kThemeKeyCount;
        for (std::size_t i = 0; i < kThemeKeyCount; ++i) {
            if (key == keys[i].name) {
                found = i;
                break;
            }
        }
        if (found == kThemeKeyCount) {
            record_error("unknown key " + std::string(key));
            continue;
        }
        if (seen[found]) {
            record_error("duplicate key " + std::string(key));
            continue;
        }
        seen[found] = true;

        uint32_t rgb = 0;
        if (!parse_hex_rgb888(val, rgb)) {
            record_error("invalid " + std::string(key));
            continue;
        }
        parsed.*(keys[found].member) = rgb;
    }

    if (!result.block_present) {
        result.valid = false;
        result.colors = default_theme_colors();
        result.reason = "no [theme] block";
        return result;
    }

    if (malformed_non_theme_header) {
        record_error("malformed section header");
    }

    if (first_error.empty()) {
        std::size_t missing_count = 0;
        const char* first_missing = nullptr;
        const auto is_optional_role = [](uint32_t ThemeColors::* m) {
            return m == &ThemeColors::files_scrollbar ||
                   m == &ThemeColors::tool || m == &ThemeColors::tool_dim ||
                   m == &ThemeColors::param_gate || m == &ThemeColors::param_gate_dim ||
                   m == &ThemeColors::param_vel || m == &ThemeColors::param_vel_dim ||
                   m == &ThemeColors::param_micro || m == &ThemeColors::param_micro_dim ||
                   m == &ThemeColors::param_prob || m == &ThemeColors::param_prob_dim ||
                   m == &ThemeColors::param_pitch || m == &ThemeColors::param_pitch_dim;
        };
        for (std::size_t i = 0; i < kThemeKeyCount; ++i) {
            if (!seen[i] && !is_optional_role(keys[i].member)) {
                if (!first_missing) first_missing = keys[i].name;
                ++missing_count;
            }
        }
        if (missing_count > 0) {
            if (missing_count == 1) {
                first_error = std::string("missing ") + first_missing;
            } else {
                first_error = std::string("missing ") + first_missing + " (+" + std::to_string(missing_count - 1) + ")";
            }
        }
    }

    if (!first_error.empty()) {
        result.valid = false;
        result.colors = default_theme_colors();
        result.reason = std::move(first_error);
        return result;
    }

    result.valid = true;
    result.colors = parsed;
    result.reason.clear();
    return result;
}

} // namespace model
