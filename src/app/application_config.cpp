// SPDX-License-Identifier: MIT
#include "application_config.h"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <vector>

namespace app {
namespace {
namespace fs = std::filesystem;

std::string trim(const std::string& value) {
    const auto start = value.find_first_not_of(" \t\r\n");
    return start == std::string::npos ? "" : value.substr(start, value.find_last_not_of(" \t\r\n") - start + 1);
}

bool is_valid_section_name(const std::string& name) {
    if (name.empty()) return false;
    for (char c : name) {
        if (c == '[' || c == ']' || c == ' ' || c == '\t') return false;
    }
    return true;
}

std::string strip_inline_comment(const std::string& raw) {
    const std::string value = trim(raw);
    for (size_t i = 1; i < value.size(); ++i) {
        if (value[i] == '#' && (value[i - 1] == ' ' || value[i - 1] == '\t')) {
            return trim(value.substr(0, i));
        }
    }
    return value;
}

bool replace(const fs::path& path, const std::string& data, std::string& error) {
    fs::path temporary;
    FILE* file = nullptr;
    for (int i = 0; i < 16; ++i) {
        temporary = path;
        temporary += ".tmp-" + std::to_string(i);
        file = std::fopen(temporary.string().c_str(), "wbx");
        if (file || errno != EEXIST) break;
    }
    if (!file) { error = "Cannot write " + path.string(); return false; }
    const bool written = std::fwrite(data.data(), 1, data.size(), file) == data.size();
    const bool closed = std::fclose(file) == 0;
    std::error_code ec;
    if (written && closed) {
        fs::rename(temporary, path, ec);
        if (!ec) return true;
    }
    fs::remove(temporary, ec);
    error = "Cannot replace " + path.string();
    return false;
}

template<typename Field>
void active_fields(ApplicationConfig& c, Field field) {
    auto& e = c.external;
    field("application.theme", c.theme, 0, 1);
    field("external.midi_in", e.midi_in, 0, 1);
    field("external.midi_out", e.midi_out, 0, 1);
    field("external.usb_audio", e.usb_audio, 0, 1);
    field("external.encoder", e.encoder, 0, 1);
    field("external.midi_learn_all_channels", e.midi_learn_all_channels, 0, 1);
    field("external.source", e.source, 0, 0);
    field("external.destination", e.destination, 0, 0);
    field("external.audio_sink", e.audio_sink, 0, 0);
    field("external.encoder_bus", e.encoder_bus, 0, 0);
    field("seq.gate_normal_div", e.seq.gate_normal_div, 1, 64);
    field("seq.gate_fine_div", e.seq.gate_fine_div, 1, 64);
    field("seq.micro_normal_ticks", e.seq.micro_normal_ticks, 1, 12000);
    field("seq.micro_fine_ticks", e.seq.micro_fine_ticks, 1, 6000);
    field("seq.step_entry_mode", e.seq.step_entry_mode, 0, 1);
}

template<typename Field>
void legacy_routing_fields(ApplicationConfig& c, Field field) {
    auto& e = c.external;
    constexpr const char* channels[] = {"303a", "303b", "drums"};
    for (int i = 0; i < 3; ++i) {
        const auto prefix = std::string("routing.") + channels[i];
        field(prefix + "_receive", e.receive[i], 1, 16);
        field(prefix + "_send", e.send[i], 1, 16);
    }
    constexpr const char* lanes[] = {"kick", "snare", "hat", "open_hat", "mid_tom", "high_tom", "rim", "clap"};
    for (int i = 0; i < 8; ++i) {
        const auto prefix = std::string("routing.") + lanes[i];
        field(prefix + "_receive", e.drums[i].receive, 0, 16);
        field(prefix + "_send", e.drums[i].send, 0, 16);
        field(prefix + "_receive_note", e.drums[i].receive_note, 0, 127);
        field(prefix + "_send_note", e.drums[i].send_note, 0, 127);
    }
}

bool assign(model::ThemeSelection& target, const std::string& text, int, int) {
    if (model::parse_theme_selection(text, target)) return true;
    // An invalid selector overrides any prior factory value and resolves to Default.
    target = model::ThemeSelection::Default;
    return false;
}
bool assign(std::string& target, const std::string& text, int, int) {
    if (text.size() > 255) return false;
    target = text;
    return true;
}
bool assign(bool& target, const std::string& text, int, int) {
    if (text == "yes" || text == "true" || text == "1") { target = true; return true; }
    if (text == "no" || text == "false" || text == "0") { target = false; return true; }
    return false;
}
bool assign(int& target, const std::string& text, int min, int max) {
    int value;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size() || value < min || value > max) return false;
    target = value;
    return true;
}
bool assign(model::StepEntryMode& target, const std::string& text, int, int) {
    if (text == "step" || text == "step_length" || text == "0") { target = model::StepEntryMode::Step; return true; }
    if (text == "gate" || text == "gate_length" || text == "1") { target = model::StepEntryMode::Gate; return true; }
    return false;
}
std::string format(model::ThemeSelection value) { return model::format_theme_selection(value); }
std::string format(const std::string& value) { return value; }
std::string format(bool value) { return value ? "yes" : "no"; }
std::string format(int value) { return std::to_string(value); }
std::string format(model::StepEntryMode value) { return value == model::StepEntryMode::Gate ? "gate" : "step"; }

// Returns true when line is a section header (valid or malformed) and updates section.
bool parse_section_header(const std::string& clean, std::string& section) {
    if (clean.empty() || clean.front() != '[') return false;
    if (clean.size() >= 2 && clean.back() == ']') {
        const auto name = trim(clean.substr(1, clean.size() - 2));
        if (is_valid_section_name(name)) {
            section = name;
            return true;
        }
    }
    section.clear();
    return true;
}

std::string line_key(const std::string& line, std::string& section) {
    const auto clean = trim(line);
    if (clean.empty() || clean.front() == '#' || clean.front() == ';') return {};
    if (parse_section_header(clean, section)) return {};
    if (section.empty()) return {};
    const auto equals = clean.find('=');
    return equals == std::string::npos ? "" : section + "." + trim(clean.substr(0, equals));
}

bool read_file_text(const fs::path& file, std::string& out) {
    std::ifstream input(file, std::ios::binary);
    if (!input) return false;
    out.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    return !input.bad();
}

std::string content(const fs::path& file) {
    std::string out;
    read_file_text(file, out);
    return out;
}

} // namespace

std::string user_config_path(const std::string& factory, std::string& error) {
    const char* home = std::getenv("HOME");
    if (!home || !fs::path(home).is_absolute()) { error = "HOME unavailable"; return {}; }
    const auto user = fs::path(home) / ".0lab.conf";
    std::error_code ec;
    if (!fs::exists(user, ec) && !ec) {
        const char* xdg = std::getenv("XDG_CONFIG_HOME");
        const auto base = xdg && fs::path(xdg).is_absolute() ? fs::path(xdg) : fs::path(home) / ".config";
        auto original = content(base / "0lab" / "0lab.conf");
        if (original.empty()) original = content(factory);
        if (!replace(user, original, error)) return {};
    }
    return user.string();
}

bool load_application_config(const std::string& path, ApplicationConfig& config, std::string& error) {
    error.clear();
    std::ifstream input(path);
    if (!input) { error = "Cannot open " + path; return false; }
    std::string section, line;
    while (std::getline(input, line)) {
        const auto key = line_key(line, section);
        if (key.empty()) continue;
        const auto value = strip_inline_comment(line.substr(line.find('=') + 1));
        auto apply_field = [&](const std::string& name, auto& target, int min, int max) {
            if (key == name && !assign(target, value, min, max)) {
                if (!error.empty()) error += ", ";
                error += name;
            }
        };
        active_fields(config, apply_field);
        legacy_routing_fields(config, apply_field);
        if (section == "hotkeys") config.hotkeys[key.substr(8)] = value;
    }
    return error.empty();
}

bool save_application_config(const std::string& path, const ApplicationConfig& config, std::string& error) {
    if (path.empty()) { error = "Config path unavailable"; return false; }
    auto copy = config;
    std::vector<std::pair<std::string, std::string>> ordered_values;
    std::map<std::string, std::string> values;
    active_fields(copy, [&](const std::string& name, auto& field, int, int) {
        const auto formatted = format(field);
        ordered_values.emplace_back(name, formatted);
        values[name] = formatted;
    });

    std::ifstream input(path);
    std::vector<std::string> lines;
    std::string line, section;
    std::set<std::string> rewritten;
    std::map<std::string, size_t> section_end_line;

    while (std::getline(input, line)) {
        const std::string clean = trim(line);
        const std::string prev_section = section;
        const bool is_header = !clean.empty() && clean.front() == '[';
        if (is_header) {
            if (!prev_section.empty()) section_end_line[prev_section] = lines.size();
            parse_section_header(clean, section);
            lines.push_back(line);
            continue;
        }
        std::string key;
        if (!clean.empty() && clean.front() != '#' && clean.front() != ';' && !section.empty()) {
            const auto eq = clean.find('=');
            if (eq != std::string::npos) key = section + "." + trim(clean.substr(0, eq));
        }
        const auto value = values.find(key);
        if (value != values.end()) {
            const auto equals = line.find('=');
            const auto comment = line.find(" #", equals);
            line = line.substr(0, equals + 1) + value->second +
                   (comment == std::string::npos ? "" : line.substr(comment));
            rewritten.insert(key);
        }
        lines.push_back(line);
    }
    if (!section.empty()) section_end_line[section] = lines.size();

    // Group unrewritten keys by section while preserving insertion order.
    std::map<std::string, std::vector<std::string>> pending_by_section;
    for (const auto& [name, value] : ordered_values) {
        if (rewritten.count(name)) continue;
        const auto dot = name.find('.');
        pending_by_section[name.substr(0, dot)].push_back(name.substr(dot + 1) + "=" + value);
    }

    // Insert missing keys into existing sections (right before trailing blank lines of that section).
    // Process in reverse index order so earlier insertion indices stay valid.
    std::vector<std::pair<size_t, std::string>> existing_insertions;
    for (const auto& [sec, pending] : pending_by_section) {
        const auto it = section_end_line.find(sec);
        if (it != section_end_line.end()) {
            size_t pos = it->second;
            while (pos > 0 && trim(lines[pos - 1]).empty()) --pos;
            existing_insertions.emplace_back(pos, sec);
        }
    }
    std::sort(existing_insertions.begin(), existing_insertions.end(),
              [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& [pos, sec] : existing_insertions) {
        const auto& pending = pending_by_section[sec];
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(pos), pending.begin(), pending.end());
        pending_by_section.erase(sec);
    }

    std::string result;
    for (const auto& out_line : lines) {
        result += out_line + '\n';
    }
    for (const auto& [sec, pending] : pending_by_section) {
        if (!result.empty() && result.back() == '\n') result += '\n';
        result += "[" + sec + "]\n";
        for (const auto& entry : pending) result += entry + '\n';
    }
    return replace(path, result, error);
}

ResolvedTheme resolve_theme_config(model::ThemeSelection requested,
                                   const std::string& factory_path,
                                   const std::string& user_path) {
    ResolvedTheme out;
    out.requested = requested;
    out.colors = model::default_theme_colors();
    if (requested == model::ThemeSelection::Default) {
        return out;
    }

    std::error_code ec;
    if (!user_path.empty() && fs::exists(user_path, ec) && !ec) {
        std::string user_text;
        if (!read_file_text(user_path, user_text)) {
            out.fallback = true;
            out.fallback_reason = "cannot read config";
            return out;
        }
        const auto parsed = model::parse_theme_block(user_text);
        if (parsed.block_present) {
            if (parsed.valid) {
                out.colors = parsed.colors;
                return out;
            }
            out.fallback = true;
            out.fallback_reason = parsed.reason;
            return out;
        }
    }

    ec.clear();
    if (!factory_path.empty() && fs::exists(factory_path, ec) && !ec) {
        std::string factory_text;
        if (!read_file_text(factory_path, factory_text)) {
            out.fallback = true;
            out.fallback_reason = "cannot read factory config";
            return out;
        }
        const auto parsed = model::parse_theme_block(factory_text);
        if (parsed.block_present) {
            if (parsed.valid) {
                out.colors = parsed.colors;
                return out;
            }
            out.fallback = true;
            out.fallback_reason = parsed.reason;
            return out;
        }
    }

    out.fallback = true;
    out.fallback_reason = "no [theme] block";
    return out;
}

} // namespace app
