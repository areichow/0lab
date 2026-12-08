// SPDX-License-Identifier: MIT
#pragma once

#include "linux_input.h"
#include "zero_keys.h"
#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace app {

class Hotkeys {
    struct Binding {
        const char* context;
        const char* action;
        const char* factory;
    };
    static constexpr Binding bindings_[] = {
        {"global", "system_mute", "Fn+A"},
        {"global", "system_volume_down", "Fn+S"}, {"global", "system_volume_up", "Fn+D"},
        {"global", "system_brightness_down", "Fn+U"}, {"global", "system_brightness_up", "Fn+I"},
        {"global", "polyphonic", "Ctrl+J"},
        {"tracks", "undo", "Ctrl+Z"}, {"tracks", "redo", "Ctrl+Y"},
        {"tracks", "copy", "Ctrl+C"}, {"tracks", "paste", "Ctrl+V"},
        {"tracks", "mixer", "Ctrl+Shift+Y"}, {"tracks", "capture_mode", "Ctrl+Shift+G"},
        {"tracks", "swing_down", "Ctrl+Shift+K"}, {"tracks", "swing_up", "Ctrl+Shift+L"},
        {"track_patterns", "quantize", "Q"}, {"track_patterns", "clear", "C"},
        {"track_patterns", "clear_notes", "U"}, {"track_patterns", "clear_automation", "W"},
        {"track_patterns", "double", "O"}, {"track_patterns", "halve", "I"},
        {"track_patterns", "capture_mode", "T"},
        {"tracks", "controls", "Ctrl+L"}, {"tracks", "audition_at", "Ctrl+Enter"},
        {"polyphonic", "next_card", "Alt+M"}, {"polyphonic", "previous_card", "Alt+L"},
        {"polyphonic", "files", "Ctrl+O"}, {"polyphonic", "instrument", "Ctrl+I"},
        {"polyphonic", "automation", "Ctrl+A"}, {"polyphonic", "midi", "Ctrl+M"},
        {"polyphonic", "write_automation", "Ctrl+W"}, {"polyphonic", "resume_automation", "Ctrl+X"}, {"poly_files", "legacy", "L"}, {"poly_files", "new_project", "N"},
        {"polyphonic", "patterns", "Ctrl+B"}, {"polyphonic", "arrangement", "Ctrl+T"},
        {"polyphonic", "transport_mode", "Ctrl+P"},
        {"polyphonic", "track_a", "1"}, {"polyphonic", "track_b", "2"},
        {"polyphonic", "track_drums", "6"},
        {"polyphonic", "track_bank_previous", "Alt+3"}, {"polyphonic", "track_bank_next", "Alt+4"},
        {"polyphonic", "track_previous", "Alt+1"}, {"polyphonic", "track_next", "Alt+2"},
        {"polyphonic", "mixer", "Ctrl+Y"}, {"polyphonic", "track_panic", "Ctrl+9"},
        {"polyphonic", "octave_down", "3"}, {"polyphonic", "octave_up", "4"},
        {"polyphonic", "arm", "5"}, {"polyphonic", "panic", "9"},
        {"polyphonic", "live", "Enter"}, {"polyphonic", "edit", "Ctrl+E"},
        {"polyphonic", "field", "F"}, {"polyphonic", "decrease", "7"},
        {"polyphonic", "increase", "8"},
        {"poly_edit", "step_left", "A"}, {"poly_edit", "step_right", "D"},
        {"poly_edit", "bar", "S"}, {"poly_edit", "tone", "G"},
        {"poly_edit", "delete", "Backspace"},
        {"poly_edit", "lane_previous", "Shift+G"}, {"poly_edit", "lane_mute", "Alt+G"},
        {"poly_edit", "hit", "Ctrl+G"},
        {"poly_edit", "copy", "H"}, {"poly_edit", "paste", "J"},
        {"poly_edit", "transpose_down", "K"}, {"poly_edit", "transpose_up", "L"},
        {"poly_edit", "octave_bar_down", "Shift+K"}, {"poly_edit", "octave_bar_up", "Shift+L"},
        {"poly_mix", "mute", "G"}, {"poly_mix", "solo", "S"},
        {"poly_mix", "track_overview", "H"}, {"poly_mix", "track_new_synth", "N"},
        {"poly_mix", "track_new_drum", "D"}, {"poly_mix", "track_new_midi", "M"}, {"poly_mix", "track_duplicate", "J"},
        {"poly_mix", "track_rename", "R"}, {"poly_mix", "track_delete", "Backspace"},
        {"poly_mix", "track_up", "K"}, {"poly_mix", "track_down", "L"}, {"poly_timing", "inherit", "G"},
        {"poly_kit", "parameter_next", "G"}, {"poly_kit", "parameter_previous", "Shift+G"},
        {"poly_kit", "factory", "Backspace"},
        {"poly_auto", "parameter_next", "G"}, {"poly_auto", "parameter_previous", "Shift+G"},
        {"poly_auto", "step_left", "A"}, {"poly_auto", "step_right", "D"}, {"poly_auto", "bar", "S"},
        {"poly_auto", "point_add", "H"}, {"poly_auto", "point_copy", "C"}, {"poly_auto", "point_paste", "V"}, {"poly_auto", "point_remove", "Backspace"},
        {"poly_midi", "enable_midi", "M"}, {"poly_midi", "midi_sync", "U"}, {"poly_midi", "parameter_next", "G"},
        {"poly_midi", "parameter_previous", "Shift+G"}, {"poly_midi", "cc_learn", "H"},
        {"poly_midi", "cc_clear", "Backspace"},
        {"poly_kit", "cc_learn", "H"}, {"poly_kit", "cc_clear", "Shift+Backspace"},
        {"poly_kit", "encoder_view", "B"}, {"poly_kit", "bank_next", "K"},
        {"poly_kit", "bank_previous", "J"},
        {"poly_files", "save", "1"}, {"poly_files", "save_as", "2"},
        {"poly_files", "load", "3"}, {"poly_files", "demo", "4"}, {"poly_files", "example_song", "D"}, {"poly_files", "filter_sweep", "F"}, {"poly_files", "multitrack_demo", "M"},
        {"poly_files", "track_workspace", "T"}, {"global", "track_workspace", "Ctrl+Shift+T"},
        {"poly_files", "large_groove", "G"}, {"poly_files", "external_template", "E"}, {"poly_files", "mixed_project", "X"},
        {"poly_edit", "rotate_right", "Alt+F"}, {"poly_edit", "rotate_left", "Alt+V"},
        {"poly_edit", "bar_previous", "Shift+S"}, {"poly_auto", "bar_previous", "Shift+S"},
        {"poly_patterns", "pattern_previous", "A"}, {"poly_patterns", "pattern_next", "D"},
        {"poly_patterns", "pattern_new", "N"}, {"poly_patterns", "pattern_duplicate", "J"},
        {"poly_patterns", "pattern_rename", "F"}, {"poly_patterns", "pattern_delete", "Backspace"},
        {"poly_patterns", "pattern_playback", "G"}, {"poly_patterns", "queue_cancel", "X"},
        {"poly_patterns", "pattern_up", "K"}, {"poly_patterns", "pattern_down", "L"},
        {"poly_song", "entry_previous", "A"}, {"poly_song", "entry_next", "D"},
        {"poly_song", "entry_add", "H"}, {"poly_song", "entry_remove", "Backspace"},
        {"poly_song", "entry_pattern", "G"}, {"poly_song", "entry_up", "K"},
        {"poly_song", "entry_down", "L"}, {"poly_song", "entry_play", "Enter"},
        {"poly_song", "song_loop", "Ctrl+L"},
        {"global", "setup", "Ctrl+U"}, {"global", "quit", "Ctrl+Q"},
        {"global", "record", "Ctrl+R"}, {"global", "save", "Ctrl+S"},
        {"global", "play", "Space"}, {"global", "song_mode", "Ctrl+P"},
        {"global", "help", "Esc"}, {"global", "previous_subpage", "Alt+L"},
        {"global", "next_subpage", "Alt+M"},
        {"global", "previous_card_alias", "Ctrl+K"}, {"global", "next_card_alias", "Ctrl+N"},
        {"global", "previous_page", "["}, {"global", "next_page", "]"},
        {"global", "tempo_down", "K"}, {"global", "tempo_up", "L"},
        {"global", "master_down", "-"}, {"global", "master_up", "="},
        {"global", "mute_303a", "1"}, {"global", "mute_303b", "2"},
        {"global", "mute_kick", "3"}, {"global", "mute_snare", "4"},
        {"global", "mute_hat", "5"}, {"global", "mute_open_hat", "6"},
        {"global", "mute_mid_tom", "7"}, {"global", "mute_high_tom", "8"},
        {"global", "mute_rim", "9"}, {"global", "mute_clap", "0"},
        {"global", "randomize_303a", "Alt+I"}, {"global", "randomize_303b", "Alt+O"},
        {"global", "randomize_drums", "Alt+P"},
        {"global", "copy", "Ctrl+C"}, {"global", "paste", "Ctrl+V"},
        {"song", "cut", "Ctrl+X"}, {"song", "undo", "Ctrl+Z"}, {"song", "loop", "Ctrl+L"},
        {"automation", "toggle_point", "Enter"}, {"automation", "delete_point", "Backspace"},
        {"automation", "jump_left", "Alt+Left"}, {"automation", "jump_right", "Alt+Right"},
        {"dialog", "close", "Esc"}, {"dialog", "confirm", "Enter"},
        {"dialog", "previous", "Up"}, {"dialog", "next", "Down"},
        {"bass", "transpose_up", "Alt+D"}, {"bass", "transpose_down", "Alt+C"},
        {"bass", "rotate_right", "Alt+F"}, {"bass", "rotate_left", "Alt+V"},
        {"bass", "repeat_half", "Alt+R"},
        {"drums", "rows_up", "Alt+D"}, {"drums", "rows_down", "Alt+C"},
        {"drums", "rotate_right", "Alt+F"}, {"drums", "rotate_left", "Alt+V"},
        {"drums", "repeat_half", "Alt+R"},
        {"synth_output", "volume_up", "A"}, {"synth_output", "volume_down", "Z"},
        {"drum_settings", "drive_up", "A"}, {"drum_settings", "drive_down", "Z"},
        {"drum_settings", "compression_up", "S"}, {"drum_settings", "compression_down", "X"},
        {"drum_settings", "sustain_up", "D"}, {"drum_settings", "sustain_down", "C"},
        {"drum_settings", "reverb_up", "F"}, {"drum_settings", "reverb_down", "V"},
        {"drum_settings", "tail_up", "G"}, {"drum_settings", "tail_down", "B"},
        {"bass", "semitone_up", "D"}, {"bass", "semitone_down", "Z"},
        {"bass", "octave_up", "F"}, {"bass", "octave_down", "X"},
        {"params", "cutoff_up", "D"}, {"params", "cutoff_down", "Z"},
        {"params", "resonance_up", "F"}, {"params", "resonance_down", "X"},
        {"params", "envelope_up", "G"}, {"params", "envelope_down", "C"},
        {"params", "decay_up", "H"}, {"params", "decay_down", "V"},
    };

    static std::string lower(std::string value) {
        for (auto& c : value) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return value;
    }
    static std::optional<platform::KeyboardEvent> parse(std::string value) {
        platform::KeyboardEvent key{};
        value = lower(value);
        if (value == "fn+a") { key.key = platform::kKeyMute; return key; }
        if (value == "fn+s") { key.key = platform::kKeyVolumeDown; return key; }
        if (value == "fn+d") { key.key = platform::kKeyVolumeUp; return key; }
        if (value == "fn+u") { key.key = platform::kKeyBrightnessDown; return key; }
        if (value == "fn+i") { key.key = platform::kKeyBrightnessUp; return key; }
        for (;;) {
            const auto split = value.find('+');
            if (split == std::string::npos) break;
            const auto modifier = value.substr(0, split);
            if (modifier == "ctrl" && !key.ctrl) key.ctrl = true;
            else if (modifier == "alt" && !key.alt) key.alt = true;
            else if (modifier == "shift" && !key.shift) key.shift = true;
            else if (modifier == "meta" && !key.meta) key.meta = true;
            else return {};
            value.erase(0, split + 1);
        }
        if (value == "space") key.key = ' ';
        else if (value == "esc") key.key = LV_KEY_ESC;
        else if (value == "backspace") key.key = LV_KEY_BACKSPACE;
        else if (value == "enter") key.key = LV_KEY_ENTER;
        else if (value == "left") key.key = LV_KEY_LEFT;
        else if (value == "right") key.key = LV_KEY_RIGHT;
        else if (value == "up") key.key = LV_KEY_UP;
        else if (value == "down") key.key = LV_KEY_DOWN;
        else if (value == "apostrophe") key.key = 39;
        else if (value.size() == 1 && value[0] >= 33 && value[0] <= 126) key.key = value[0];
        else return {};
        return key;
    }
    static bool equal(platform::KeyboardEvent a, platform::KeyboardEvent b) {
        if (a.key <= 127) a.key = std::tolower(static_cast<unsigned char>(a.key));
        return a.key == b.key && a.ctrl == b.ctrl && a.shift == b.shift && a.alt == b.alt && a.meta == b.meta;
    }

public:
    explicit Hotkeys(const std::map<std::string,std::string>& overrides) {
        for (const auto& [name, value] : overrides) {
            const auto match = std::find_if(std::begin(bindings_), std::end(bindings_), [&](const auto& item) {
                return name == std::string(item.context) + "." + item.action;
            });
            const auto new_key = parse(value);
            bool conflict = false;
            if (match != std::end(bindings_) && new_key) {
                const std::string action = match->action;
                if (new_key->ctrl && !new_key->alt && !new_key->meta && !new_key->shift) {
                    const auto key = new_key->key;
                    if (key == LV_KEY_UP) conflict = action != "previous_subpage";
                    if (key == LV_KEY_DOWN) conflict = action != "next_subpage";
                    if (key == LV_KEY_LEFT) conflict = action != "previous_page";
                    if (key == LV_KEY_RIGHT) conflict = action != "next_page";
                }
                for (const auto& item : bindings_) {
                    const std::string_view item_scope(item.context), match_scope(match->context);
                    const bool item_poly = item_scope == "polyphonic" || item_scope.substr(0, 5) == "poly_";
                    const bool match_poly = match_scope == "polyphonic" || match_scope.substr(0, 5) == "poly_";
                    if (item_poly != match_poly) continue;
                    if (item_scope == "global" && match_scope == "tracks" &&
                        (action == "copy" || action == "paste") && action == item.action) continue;
                    const bool modal_pair = (std::string(item.context) == "dialog") !=
                                            (std::string(match->context) == "dialog");
                    if (&item == match || (modal_pair && std::string(item.action) != "quit" &&
                        std::string(match->action) != "quit") || (std::string(item.context) != match->context &&
                        std::string(item.context) != "global" && std::string(match->context) != "global")) continue;
                    const auto chosen = labels_.find(std::string(item.context) + "." + item.action);
                    if (equal(*new_key, *parse(chosen == labels_.end() ? item.factory : chosen->second))) {
                        conflict = true;
                        break;
                    }
                }
            }
            if (match == std::end(bindings_) || !new_key || conflict ||
                ((std::string(match->context) == "global" || std::string(match->context) == "dialog") && !new_key->ctrl && !new_key->alt &&
                 !new_key->meta && new_key->key >= 33 && new_key->key <= 126 &&
                 !equal(*new_key, *parse(match->factory)))) {
                if (!errors.empty()) errors += ", ";
                errors += name;
            } else labels_[name] = value;
        }
    }

    bool resolve(const std::string& context, platform::KeyboardEvent& key) const {
        if (context != "dialog" && context != "setup") {
            const int navigation = card_alias(key);
            if (navigation) {
                const bool repeat = key.repeat;
                key = *parse(navigation < 0 ? "Ctrl+Up" : "Ctrl+Down");
                key.repeat = repeat;
                return true;
            }
        }
        bool original = false;
        for (const auto& item : bindings_) {
            const std::string scope = item.context;
            const bool setup = context == "setup";
            if (scope != (setup ? "dialog" : context) && scope != "global") continue;
            if ((context == "dialog" || setup) && scope == "global" && std::string(item.action) != "quit" &&
                !(setup && (std::string(item.action) == "save" || std::string(item.action) == "setup"))) continue;
            const auto found = labels_.find(scope + "." + item.action);
            if (found == labels_.end()) continue;
            auto canonical = *parse(item.factory);
            if (equal(key, *parse(found->second))) {
                canonical.repeat = key.repeat;
                key = canonical;
                return true;
            }
            original |= equal(key, canonical);
        }
        return !original;
    }

    bool matches(const std::string& name, const platform::KeyboardEvent& key) const {
        for (const auto& item : bindings_) {
            if (name == std::string(item.context) + "." + item.action)
                return equal(key, *parse(label(name, item.factory)));
        }
        return false;
    }

    std::string_view poly_action(std::string_view context, const platform::KeyboardEvent& key) const {
        for (auto scope : {context, std::string_view("polyphonic")})
            for (const auto& item : bindings_)
                if (scope == item.context &&
                    equal(key, *parse(label(std::string(scope) + "." + item.action, item.factory))))
                    return item.action;
        const int navigation = card_alias(key);
        if (navigation) return navigation < 0 ? "previous_card" : "next_card";
        return {};
    }

    std::vector<zero_keys::HelpBinding> poly_help(std::string_view context, bool drums) const {
        std::vector<zero_keys::HelpBinding> result;
        for (const auto& item : bindings_) {
            const std::string_view scope = item.context;
            const std::string_view action = item.action;
            if (scope != context && scope != "polyphonic" && !(scope == "global" &&
                (action.substr(0, 7) == "system_" || action == "play" || action == "record" || action == "save" ||
                 action == "help" || action == "setup" || action == "quit" || action == "polyphonic"))) continue;
            if (context == "poly_files" && scope == "polyphonic" &&
                (action == "track_a" || action == "track_b" || action == "octave_up" || action == "octave_down")) continue;
            if (drums && (action == "octave_up" || action == "octave_down" ||
                action == "transpose_up" || action == "transpose_down" ||
                action == "octave_bar_up" || action == "octave_bar_down")) continue;
            if (!drums && (action == "hit" || action == "lane_previous" || action == "lane_mute")) continue;
            const auto name = std::string(scope) + "." + item.action;
            auto description = descriptionFor(item);
            if (scope == "global" && action == "save") description = "Save project";
            if (scope == "global" && action == "polyphonic") description = "Open Legacy";
            if (drums && context == "poly_edit") {
                if (action == "tone") description = "Next drum lane";
                if (action == "hit") description = "Place hit in lane";
                if (action == "delete") description = "Delete selected hit";
                if (action == "decrease") description = "Lower hit velocity";
                if (action == "increase") description = "Raise hit velocity";
                if (action == "field") continue;
            }
            if (context == "poly_kit" || context == "poly_auto") {
                if (action == "field") description = drums ? "Next scope (kit or voice)" : "Next parameter group";
                if (action == "decrease") description = "Lower value";
                if (action == "increase") description = "Raise value";
            }
            if (context == "poly_patterns" && (action == "decrease" || action == "increase"))
                description = action == "increase" ? "Double pattern length" : "Halve pattern length";
            if (context == "poly_song" && (action == "decrease" || action == "increase"))
                description = action == "increase" ? "Increase repeats" : "Decrease repeats";
            if (context == "poly_song" && action == "live") continue;
            auto binding = label(name, item.factory);
            if (name == "polyphonic.previous_card") binding = "Ctrl+Up / " + label("global.previous_card_alias", "Ctrl+K") + " / " + binding;
            if (name == "polyphonic.next_card") binding = "Ctrl+Down / " + label("global.next_card_alias", "Ctrl+N") + " / " + binding;
            result.push_back({name, std::move(description), std::move(binding)});
        }
        return result;
    }

    std::string label(const std::string& name, const char* factory) const {
        const auto found = labels_.find(name);
        if (found != labels_.end()) return found->second;
        if (name == "polyphonic.next_card") return label("global.next_subpage", factory);
        if (name == "polyphonic.previous_card") return label("global.previous_subpage", factory);
        if (name == "polyphonic.transport_mode") return label("global.song_mode", factory);
        if (name == "poly_song.song_loop") return label("song.loop", factory);
        return factory;
    }

    std::vector<zero_keys::HelpBinding> help(const std::string& context) const {
        std::vector<zero_keys::HelpBinding> result;
        for (const auto& item : bindings_) {
            const std::string scope = item.context;
            if (scope != "global" && scope != "dialog" && scope != context) continue;
            if (std::string_view(item.action).find("_card_alias") != std::string_view::npos) continue;
            // The individual parameter cards supply the meanings of these pairs.
            if (scope == "drum_settings" || scope == "synth_output") continue;
            const auto action = scope + "." + item.action;
            auto description = descriptionFor(item);
            auto binding = label(action, item.factory);
            if (action == "global.previous_subpage") binding = "Ctrl+Up / " + label("global.previous_card_alias", "Ctrl+K") + " / " + binding;
            if (action == "global.next_subpage") binding = "Ctrl+Down / " + label("global.next_card_alias", "Ctrl+N") + " / " + binding;
            result.push_back({action, std::move(description), std::move(binding)});
        }
        return result;
    }

    std::string errors;
private:
    int card_alias(const platform::KeyboardEvent& key) const {
        if (equal(key, *parse(label("global.previous_card_alias", "Ctrl+K"))) ||
            equal(key, *parse("Ctrl+Up"))) return -1;
        if (equal(key, *parse(label("global.next_card_alias", "Ctrl+N"))) ||
            equal(key, *parse("Ctrl+Down"))) return 1;
        return 0;
    }

    static std::string descriptionFor(const Binding& binding) {
        const std::string action = binding.action;
        if (action == "previous_subpage") return "Previous card";
        if (action == "next_subpage") return "Next card";
        if (action == "save") return "Save scene";
        if (action == "record") return "Toggle recording";
        if (action == "polyphonic") return "Return to Groovebox";
        if (action == "legacy") return "Open Legacy";
        if (action == "track_a") return "Select track 1";
        if (action == "track_b") return "Select track 2";
        if (action == "track_drums") return "Select track 3";
        if (action == "track_delete") return "Delete track (press twice)";
        if (action == "track_panic") return "Panic selected track";
        if (action == "panic") return "Panic all tracks";
        if (action == "point_copy") return "Copy point";
        if (action == "point_paste") return "Paste point";
        if (action == "factory") return "Reset to factory / ROM";
        if (action == "instrument") return "Instrument";
        if (action == "automation") return "Automation";
        if (action == "midi") return "MIDI routing";
        if (action == "midi_sync") return "Cycle clock and transport on this port";
        if (action == "write_automation") return "Toggle automation write";
        if (action == "resume_automation") return "Resume stored automation";
        if (action == "cc_learn") return "Learn MIDI CC";
        if (action == "cc_clear") return "Clear MIDI CC";
        if (action == "encoder_view") return "Show encoder assignments";
        if (action == "bank_next") return "Next encoder bank";
        if (action == "bank_previous") return "Previous encoder bank";
        if (action == "multitrack_demo") return "Open multitrack example";
        if (action == "filter_sweep") return "Open Filter Sweep example";
        if (action == "new_project") return "New project";
        if (action == "files") return "Project files";
        if (action == "setup") return "Device setup";
        if (action == "play") return "Play / stop";
        if (action == "quit") return "Quit";
        if (action == "previous") return "Dialog previous";
        if (action == "next") return "Dialog next";
        if (action == "close") return "Close dialog";
        if (action == "confirm") return "Confirm dialog";
        if (action == "toggle_point") return "Toggle point / lane";
        if (action == "mute_303a") return "Mute 303 A";
        if (action == "mute_303b") return "Mute 303 B";
        if (action == "randomize_303a") return "Randomize 303 A";
        if (action == "randomize_303b") return "Randomize 303 B";
        auto description = action;
        std::replace(description.begin(), description.end(), '_', ' ');
        description.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(description.front())));
        return description;
    }

    std::map<std::string,std::string> labels_;
};
}
