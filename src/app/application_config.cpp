// SPDX-License-Identifier: MIT
#include "application_config.h"

#include <cerrno>
#include <charconv>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>

namespace app {
namespace {
namespace fs = std::filesystem;
std::string trim(const std::string& value) {
    const auto start = value.find_first_not_of(" \t\r\n");
    return start == std::string::npos ? "" : value.substr(start, value.find_last_not_of(" \t\r\n") - start + 1);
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
void fields(ApplicationConfig& c, Field field) {
    auto& e = c.external;
    field("application.dark_mode", c.dark_mode, 0, 1);
    field("external.midi_in", e.midi_in, 0, 1);
    field("external.midi_out", e.midi_out, 0, 1);
    field("external.usb_audio", e.usb_audio, 0, 1);
    field("external.encoder", e.encoder, 0, 1);
    field("external.midi_learn_all_channels", e.midi_learn_all_channels, 0, 1);
    field("external.source", e.source, 0, 0);
    field("external.destination", e.destination, 0, 0);
    field("external.audio_sink", e.audio_sink, 0, 0);
    field("external.encoder_bus", e.encoder_bus, 0, 0);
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
std::string format(const std::string& value) { return value; }
std::string format(bool value) { return value ? "yes" : "no"; }
std::string format(int value) { return std::to_string(value); }

std::string line_key(const std::string& line, std::string& section) {
    const auto clean = trim(line);
    if (clean.empty() || clean.front() == '#' || clean.front() == ';') return {};
    if (clean.front() == '[' && clean.back() == ']') {
        section = trim(clean.substr(1, clean.size() - 2));
        return {};
    }
    const auto equals = clean.find('=');
    return equals == std::string::npos ? "" : section + "." + trim(clean.substr(0, equals));
}

std::string content(const fs::path& file) {
    std::ifstream input(file);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
}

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
        auto value = trim(line.substr(line.find('=') + 1));
        const auto comment = value.find(" #");
        if (comment != std::string::npos) value = trim(value.substr(0, comment));
        fields(config, [&](const std::string& name, auto& target, int min, int max) {
            if (key == name && !assign(target, value, min, max)) {
                if (!error.empty()) error += ", ";
                error += name;
            }
        });
        if (section == "hotkeys") config.hotkeys[key.substr(8)] = value;
    }
    return error.empty();
}

bool save_application_config(const std::string& path, const ApplicationConfig& config, std::string& error) {
    if (path.empty()) { error = "Config path unavailable"; return false; }
    auto copy = config;
    std::map<std::string,std::string> values;
    fields(copy, [&](const std::string& name, auto& field, int, int) { values[name] = format(field); });
    std::ifstream input(path);
    std::string line, section, result;
    std::set<std::string> rewritten;
    while (std::getline(input, line)) {
        const auto key = line_key(line, section);
        const auto value = values.find(key);
        if (value != values.end()) {
            const auto equals = line.find('=');
            const auto comment = line.find(" #", equals);
            line = line.substr(0, equals + 1) + value->second +
                   (comment == std::string::npos ? "" : line.substr(comment));
            rewritten.insert(key);
        }
        result += line + '\n';
    }
    section.clear();
    for (const auto& [name, value] : values) {
        if (rewritten.count(name)) continue;
        const auto dot = name.find('.');
        if (section != name.substr(0, dot)) {
            section = name.substr(0, dot);
            result += "\n[" + section + "]\n";
        }
        result += name.substr(dot + 1) + "=" + value + '\n';
    }
    return replace(path, result, error);
}
}
