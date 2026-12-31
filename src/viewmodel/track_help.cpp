// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <string>
#include <string_view>

namespace viewmodel {
namespace {
using namespace model;
using app::InputAction;

std::string trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n'))
        s.remove_suffix(1);
    return std::string(s);
}

std::string to_upper_ascii(std::string_view s) {
    std::string out(s);
    for (char& ch : out)
        if (ch >= 'a' && ch <= 'z') ch = char(ch - 'a' + 'A');
    return out;
}

bool parse_comment_id(std::string_view line, std::string& id_out) {
    if (line.rfind("<!--", 0) != 0) return false;
    const auto end = line.find("-->");
    if (end == std::string_view::npos) return false;
    const auto inner = trim(line.substr(4, end - 4));
    if (inner.rfind("id:", 0) != 0) return false;
    id_out = trim(std::string_view(inner).substr(3));
    return !id_out.empty();
}

template<typename Topics>
int first_topic_in_section(const Topics& topics, int section_count, int section) {
    if (topics.empty()) return 0;
    section = std::clamp(section, 0, std::max(0, section_count - 1));
    for (int t = 0; t < int(topics.size()); ++t)
        if (topics[t].section == section) return t;
    return 0;
}

template<typename Toc>
int toc_row_for_topic(const Toc& toc, int topic) {
    for (int r = 0; r < int(toc.size()); ++r)
        if (!toc[r].is_section && toc[r].index == topic) return r;
    return toc.size() > 1 ? 1 : 0;
}

template<typename Toc>
void ensure_toc_visible(const Toc& toc, int& scroll, int topic) {
    const int row = toc_row_for_topic(toc, topic);
    const int desired_top = (row > 0 && toc[row - 1].is_section) ? row - 1 : row;
    if (desired_top < scroll) scroll = desired_top;
    if (row >= scroll + HelpView::kVisibleRows) scroll = row - HelpView::kVisibleRows + 1;
    scroll = std::clamp(scroll, 0, std::max(0, int(toc.size()) - HelpView::kVisibleRows));
}
} // namespace

void TrackViewModel::load_help_catalog() {
    std::error_code ec;
    const bool exists = !help_.path.empty() && std::filesystem::is_regular_file(help_.path, ec);
    if (help_.loaded && exists) {
        const auto mtime = std::filesystem::last_write_time(help_.path, ec);
        if (!ec && mtime == help_.mtime) return;
    }

    help_.sections.clear();
    help_.topics.clear();
    help_.toc.clear();

    if (exists) {
        std::ifstream in(help_.path);
        std::string raw;
        int current_section = -1;
        int current_topic = -1;
        while (std::getline(in, raw)) {
            const std::string line = trim(raw);
            if (line.empty() || line == "---" || line[0] == '>') continue;
            if (line.rfind("# ", 0) == 0) continue; // Document title
            if (line.rfind("## ", 0) == 0) {
                help_.sections.push_back(trim(std::string_view(line).substr(3)));
                current_section = int(help_.sections.size()) - 1;
                current_topic = -1;
                continue;
            }
            if (line.rfind("### ", 0) == 0) {
                if (current_section < 0) {
                    help_.sections.push_back("HELP");
                    current_section = 0;
                }
                std::string title = trim(std::string_view(line).substr(4));
                std::string id;
                // Optional inline "{#id}" syntax supported alongside HTML comment "<!-- id: ... -->".
                const auto brace = title.rfind("{#");
                if (brace != std::string::npos && title.back() == '}') {
                    id = trim(std::string_view(title).substr(brace + 2, title.size() - brace - 3));
                    title = trim(std::string_view(title).substr(0, brace));
                }
                HelpTopic topic;
                topic.section = current_section;
                topic.id = id;
                topic.toc_title = title;
                topic.title = to_upper_ascii(title);
                help_.topics.push_back(std::move(topic));
                current_topic = int(help_.topics.size()) - 1;
                continue;
            }
            if (current_topic < 0) continue;
            std::string comment_id;
            if (parse_comment_id(line, comment_id)) {
                help_.topics[current_topic].id = std::move(comment_id);
                continue;
            }
            if (line.rfind("<!--", 0) == 0) continue;
            if (line.rfind("#### ", 0) == 0) {
                help_.topics[current_topic].lines.push_back({"", trim(std::string_view(line).substr(5)), true});
                continue;
            }
            if (line.rfind("- `", 0) == 0 || line.rfind("* `", 0) == 0) {
                const auto close = line.find('`', 3);
                if (close != std::string::npos) {
                    const std::string key = trim(std::string_view(line).substr(3, close - 3));
                    std::string_view rest = std::string_view(line).substr(close + 1);
                    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t' ||
                                             rest.front() == '-' || rest.front() == ':')) {
                        rest.remove_prefix(1);
                    }
                    // Strip UTF-8 em-dash (E2 80 94) or en-dash (E2 80 93) if used by human editors.
                    if (rest.size() >= 3 &&
                        static_cast<unsigned char>(rest[0]) == 0xE2 &&
                        static_cast<unsigned char>(rest[1]) == 0x80 &&
                        (static_cast<unsigned char>(rest[2]) == 0x94 || static_cast<unsigned char>(rest[2]) == 0x93)) {
                        rest.remove_prefix(3);
                    }
                    help_.topics[current_topic].lines.push_back({key, trim(rest), false});
                    continue;
                }
            }
            if (line.rfind("- ", 0) == 0 || line.rfind("* ", 0) == 0) {
                help_.topics[current_topic].lines.push_back({"", trim(std::string_view(line).substr(2)), false});
                continue;
            }
            help_.topics[current_topic].lines.push_back({"", line, false});
        }
        help_.mtime = std::filesystem::last_write_time(help_.path, ec);
    }

    if (help_.topics.empty()) {
        help_.sections = {"HELP"};
        HelpTopic fallback;
        fallback.section = 0;
        fallback.id = "core_rules";
        fallback.toc_title = "Help file unavailable";
        fallback.title = "HELP FILE UNAVAILABLE";
        fallback.lines = {
            {"", "Could not load help.md", true},
            {"Path", help_.path.empty() ? "/usr/share/0lab/help.md" : help_.path.string(), false},
            {"Esc / Fn+H", "Close Help overlay", false},
        };
        help_.topics.push_back(std::move(fallback));
    }

    for (int s = 0; s < int(help_.sections.size()); ++s) {
        help_.toc.push_back({true, s});
        for (int t = 0; t < int(help_.topics.size()); ++t) {
            if (help_.topics[t].section == s) help_.toc.push_back({false, t});
        }
    }
    help_.loaded = true;
}

std::pair<std::string, std::string> TrackViewModel::detect_help_context() const {
    if (scale_picker_) return {"mod_overlays", "PLAY / SCALE PICKER"};
    if (tools_chooser_) return {"mod_overlays", "TOOLS CHOOSER"};
    if (auto_chooser_) return {"mod_overlays", "AUTO PARAMETER CHOOSER"};
    if (tracks_add_choice_) return {"mod_overlays", "ADD TRACK CHOOSER"};
    if (plugin_category_ || native_category_) return {"mod_overlays", "CATEGORY CHOOSER"};
    if (fx_destination_ >= 0 || browser_ == Browser::Macro) return {"mod_overlays", "MACRO TARGET CHOOSER"};
    if (browser_ == Browser::Fx) return {"mod_overlays", "FX SLOT BROWSER"};
    if (midi_monitor_.visible) return {"midi_log", "MIDI LOG"};
    if (browser_ == Browser::PatchManager) return {"patch_manager", "PATCH MANAGER"};
    if (browser_ == Browser::LearnManager) return {"learn_manager", "MAP MANAGER"};
    if (browser_ == Browser::I2cDevices) return {"i2c_devices", "I2C DEVICES"};
    if (browser_ == Browser::SeqSettings) return {"setup_screen", "SEQ SETTINGS"};
    if (browser_ == Browser::EngBrowser) return {"eng_browser", "ENG BROWSER"};
    if (page_ == Screen::TimeDrawer) return {"time_drawer", "TIME DRAWER"};
    if (page_ == Screen::Play) return {"play_screen", play_focus_ != PlayFocus::Keys ? "PLAY CONTROLS" : "PLAY KEYBOARD"};
    switch (page_) {
        case Screen::Seq: {
            SeqViewMode mode = SeqViewMode::Poly;
            app_.inspect_polyphonic([&](const auto& s) {
                const auto* part = s.tracks ? s.tracks->find(selected_) : nullptr;
                if (part) mode = part->engine.type == TrackType::Drums ? SeqViewMode::Drum :
                    part->voice == VoiceMode::Mono ? SeqViewMode::Mono : SeqViewMode::Poly;
            });
            if (mode == SeqViewMode::Drum) return {"seq_drum", "SEQ DRUM"};
            if (mode == SeqViewMode::Mono) return {"seq_mono", "SEQ MONO"};
            return {"seq_poly", "SEQ POLY"};
        }
        case Screen::Pat:
            return second_pane_ ? std::pair<std::string, std::string>{"pat_chain", "PAT CHAIN"}
                                : std::pair<std::string, std::string>{"pat_bank", "PAT BANK"};
        case Screen::Auto:
            return {"auto_screen", second_pane_ ? "AUTO GRAPH" : "AUTO LANES"};
        case Screen::Eng: {
            std::string topic = "eng_juno";
            std::string label = "ENG JUNO";
            app_.inspect_polyphonic([&](const auto& s) {
                const int slot = lab_track_find(&s.seq.project, selected_);
                const auto* part = s.tracks ? s.tracks->find(selected_) : nullptr;
                if (!part || slot < 0) return;
                if (part->engine.type == TrackType::Midi) {
                    topic = "eng_midi"; label = "ENG MIDI";
                } else if (part->engine.type == TrackType::Drums) {
                    topic = "eng_drum"; label = "ENG DRUM";
                } else if (part->engine.type == TrackType::Plugin) {
                    topic = "eng_lv2"; label = "ENG LV2";
                } else if (part->engine.type == TrackType::Audio) {
                    topic = "eng_audio"; label = "ENG AUDIO";
                } else {
                    const auto& track = s.seq.project.tracks[slot];
                    if (amy_patch_family(track.patch) == AMY_FAMILY_DX7) {
                        topic = "eng_dx7"; label = "ENG DX-7";
                    } else {
                        topic = "eng_juno"; label = "ENG JUNO";
                    }
                }
            });
            return {topic, label};
        }
        case Screen::RouteFx:
            if (fx_page_ == 1) return {"fx_macros", "FX MACROS"};
            if (fx_page_ == 2) return {"fx_routing", "FX MIDI I/O"};
            return {"fx_slots", fx_parameter_focus_ ? "FX PARAMS" : "FX SLOTS"};
        case Screen::Tracks:
            return {"tracks_screen", tracks_filter_focus_ ? "TRACKS FILTER" : tracks_reorder_ ? "TRACKS REORDER" : "TRACKS"};
        case Screen::Mixer:
            return {"mixer_screen", second_pane_ ? "MIXER MASTER" : "MIXER STRIPS"};
        case Screen::Song:
            return {"song_screen", song_header_focus_ ? "SONG HEADER" : "SONG MATRIX"};
        case Screen::Files:
            return {"files_screen", midi_import_ ? "MIDI IMPORT" : file_picker_ ? "BROWSE FILES" :
                   file_tabs_focus_ ? "FILES TABS" : "FILES LIST"};
        case Screen::Setup:
            return {"setup_screen", "SETUP"};
        default:
            return {"core_rules", "CORE"};
    }
}

void TrackViewModel::toggle_help() {
    if (help_.visible) {
        help_.visible = false;
        return;
    }
    load_help_catalog();
    const auto [topic_id, label] = detect_help_context();
    int resolved = 0;
    for (int i = 0; i < int(help_.topics.size()); ++i) {
        if (help_.topics[i].id == topic_id) {
            resolved = i;
            break;
        }
    }
    help_.visible = true;
    help_.toc_focus = false;
    help_.topic = resolved;
    help_.context_topic = resolved;
    help_.context_label = label;
    help_.toc_cursor = resolved;
    help_.body_scroll = 0;
    help_.toc_scroll = 0;
    ensure_toc_visible(help_.toc, help_.toc_scroll, help_.toc_cursor);
}

bool TrackViewModel::help_input(app::InputCommand command) {
    if (command.action == InputAction::System && command.value == int(platform::kKeyHelp)) {
        if (confirming() || naming()) return true;
        toggle_help();
        return true;
    }
    if (!help_.visible) return false;
    const int topic_count = int(help_.topics.size());
    const int section_count = int(help_.sections.size());
    if (topic_count == 0) {
        if (command.action == InputAction::Unwind) help_.visible = false;
        return true;
    }
    switch (command.action) {
        case InputAction::Panic:
        case InputAction::QuitRequested:
        case InputAction::MidiLog:
        case InputAction::MapManager:
            help_.visible = false;
            return false;
        case InputAction::Project:
            if (command.value == 'p' || command.value == 's') {
                help_.visible = false;
                return false;
            }
            return true;
        case InputAction::Reset:
        case InputAction::NoteUp:
            return false;
        case InputAction::TrackMute:
        case InputAction::PadMute:
            return command.mute_phase != app::MutePhase::Finish && command.mute_phase != app::MutePhase::Restore;
        case InputAction::Unwind:
            help_.visible = false;
            return true;
        case InputAction::Pane:
            help_.toc_focus = !help_.toc_focus;
            if (help_.toc_focus) {
                help_.toc_cursor = std::clamp(help_.topic, 0, topic_count - 1);
                ensure_toc_visible(help_.toc, help_.toc_scroll, help_.toc_cursor);
            }
            return true;
        case InputAction::Steer: {
            const int key = command.value;
            if (help_.toc_focus) {
                if (key == 'f') {
                    help_.toc_cursor = std::max(0, help_.toc_cursor - 1);
                    ensure_toc_visible(help_.toc, help_.toc_scroll, help_.toc_cursor);
                } else if (key == 'x') {
                    help_.toc_cursor = std::min(topic_count - 1, help_.toc_cursor + 1);
                    ensure_toc_visible(help_.toc, help_.toc_scroll, help_.toc_cursor);
                } else if (key == 'z' || key == 'c') {
                    const int cur_sec = help_.topics[help_.toc_cursor].section;
                    const int next_sec = std::clamp(cur_sec + (key == 'c' ? 1 : -1), 0, std::max(0, section_count - 1));
                    help_.toc_cursor = first_topic_in_section(help_.topics, section_count, next_sec);
                    ensure_toc_visible(help_.toc, help_.toc_scroll, help_.toc_cursor);
                } else if (key == '\n') {
                    help_.topic = help_.toc_cursor;
                    help_.body_scroll = 0;
                    help_.toc_focus = false;
                }
            } else {
                const int line_count = int(help_.topics[help_.topic].lines.size());
                const int max_scroll = std::max(0, line_count - HelpView::kVisibleRows);
                if (key == 'f') {
                    help_.body_scroll = std::max(0, help_.body_scroll - 1);
                } else if (key == 'x') {
                    help_.body_scroll = std::min(max_scroll, help_.body_scroll + 1);
                } else if (key == 'z' || key == 'c') {
                    const int cur_sec = help_.topics[help_.topic].section;
                    const int next_sec = std::clamp(cur_sec + (key == 'c' ? 1 : -1), 0, std::max(0, section_count - 1));
                    help_.topic = first_topic_in_section(help_.topics, section_count, next_sec);
                    help_.toc_cursor = help_.topic;
                    help_.body_scroll = 0;
                    ensure_toc_visible(help_.toc, help_.toc_scroll, help_.toc_cursor);
                }
            }
            return true;
        }
        case InputAction::PageStep: {
            if (help_.toc_focus) {
                help_.toc_cursor = command.page_target(help_.toc_cursor, topic_count - 1, HelpView::kVisibleRows - 1);
                ensure_toc_visible(help_.toc, help_.toc_scroll, help_.toc_cursor);
            } else {
                const int line_count = int(help_.topics[help_.topic].lines.size());
                const int max_scroll = std::max(0, line_count - HelpView::kVisibleRows);
                help_.body_scroll = command.page_target(help_.body_scroll, max_scroll, HelpView::kVisibleRows);
            }
            return true;
        }
        default:
            return true; // Strict modal isolation: block all underlying commands.
    }
}

void TrackViewModel::help_view(TrackView& v) const {
    auto& h = v.help;
    h.visible = help_.visible;
    if (!h.visible || help_.topics.empty()) return;
    const int topic_count = int(help_.topics.size());
    const int toc_count = int(help_.toc.size());
    const int topic_idx = std::clamp(help_.topic, 0, topic_count - 1);
    const auto& topic = help_.topics[topic_idx];
    const auto section_name = [&](int idx) -> const std::string& {
        static const std::string kEmpty;
        return idx >= 0 && idx < int(help_.sections.size()) ? help_.sections[idx] : kEmpty;
    };
    h.toc_focus = help_.toc_focus;
    h.topic_id = topic.id;
    h.context_label = help_.context_label;
    if (help_.toc_focus) {
        const int cur_idx = std::clamp(help_.toc_cursor, 0, topic_count - 1);
        h.section_title = section_name(help_.topics[cur_idx].section);
        h.topic_title = "SECTION INDEX (TOC)";
        h.total_rows = toc_count;
        h.first_row = std::clamp(help_.toc_scroll, 0, std::max(0, toc_count - HelpView::kVisibleRows));
        h.row_count = std::min(HelpView::kVisibleRows, toc_count - h.first_row);
        h.position_label = std::to_string(cur_idx + 1) + "/" + std::to_string(topic_count);
        h.page_back = h.first_row > 0;
        h.page_forward = h.first_row + HelpView::kVisibleRows < toc_count;
        for (int i = 0; i < h.row_count; ++i) {
            const auto& entry = help_.toc[h.first_row + i];
            auto& row = h.rows[i];
            row = {};
            if (entry.is_section) {
                row.section = true;
                row.text = std::to_string(entry.index + 1) + ". " + section_name(entry.index);
            } else {
                row.section = false;
                row.selected = entry.index == cur_idx;
                row.current = entry.index == help_.context_topic;
                row.text = help_.topics[entry.index].toc_title;
            }
        }
    } else {
        const int line_count = int(topic.lines.size());
        h.section_title = section_name(topic.section);
        h.topic_title = topic.title;
        h.total_rows = line_count;
        const int max_scroll = std::max(0, line_count - HelpView::kVisibleRows);
        h.first_row = std::clamp(help_.body_scroll, 0, max_scroll);
        h.row_count = std::min(HelpView::kVisibleRows, line_count - h.first_row);
        const int total_pages = std::max(1, (line_count + HelpView::kVisibleRows - 1) / HelpView::kVisibleRows);
        const int cur_page = std::min(total_pages, h.first_row / HelpView::kVisibleRows + 1);
        h.position_label = "PG " + std::to_string(cur_page) + "/" + std::to_string(total_pages);
        h.page_back = h.first_row > 0;
        h.page_forward = h.first_row + HelpView::kVisibleRows < line_count;
        for (int i = 0; i < h.row_count; ++i) {
            const auto& line = topic.lines[h.first_row + i];
            auto& row = h.rows[i];
            row = {};
            row.key = line.key;
            row.text = line.text;
            row.section = line.section;
        }
    }
}
} // namespace viewmodel
