// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"
#include "data_home.h"
#include <algorithm>
#include <cctype>
#include <tuple>
#include <fstream>

namespace viewmodel {
using namespace model;
namespace fs = std::filesystem;
using app::InputAction;

void TrackViewModel::open_patch_manager() {
    if (browser_ == Browser::PatchManager) { browser_ = Browser::None; return; }
    patches_ = {};
    app_.inspect_polyphonic([&](const auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot < 0) return;
        const auto& track = s.seq.project.tracks[slot];
        patches_.owner = track.id;
        patches_.engine = s.patch_engine_id(slot);
        patches_.label = track.name;
        if (!s.is_plugin(slot)) {
            const auto& descriptor = s.descriptor(slot);
            for (unsigned i = 0; i < descriptor.patch_count; ++i) {
                const auto& rom = descriptor.patches[i];
                if (patch_engine(track.engine, rom.id, {}) == patches_.engine)
                    patches_.factory.push_back({rom.name, "[ROM]", {}, rom.id, {}});
            }
        }
    });
    if (patches_.engine.compare(0, 4, "lv2:") == 0) {
        ensure_lv2_catalog();
        const auto* plugin = instrument::lv2_plugin(patches_.engine.substr(4));
        if (plugin) {
            patches_.factory.push_back({"Default (Init)", "[RO]", {}, -1, {}});
            for (const auto& preset : plugin->presets)
                patches_.factory.push_back({preset.label, "[RO]", preset.uri, -1, {}});
        }
    }
    patches_.notice = "Enter recalls sound";
    if (patches_.engine.empty()) patches_.notice = "Select an audio track";
    else patches_.folder = patch_directory(data_home() / "patches", patches_.engine);
    patches_.tab = patches_.factory.empty() ? PatchManager::Tab::User : PatchManager::Tab::Factory;
    refresh_patch_list();
    if (!patches_.user.empty()) patches_.tab = PatchManager::Tab::User;
    plugin_category_.reset();
    native_category_.reset();
    auto_chooser_.reset();
    tracks_add_choice_.reset();
    tools_chooser_.reset();
    scale_picker_.reset();
    help_ = false;
    browser_ = Browser::PatchManager;
}

void TrackViewModel::refresh_patch_list() {
    auto& m = patches_;
    m.user.clear();
    m.files.clear();
    if (m.engine.empty()) return;
    const auto scan = [&](const fs::path& directory, auto add) {
        if (directory.empty()) return;
        std::error_code error;
        for (fs::directory_iterator it(directory, error), end; !error && it != end; it.increment(error)) {
            const auto path = it->path();
            if (auto stamp = file_stamp(path)) add(FileEntry{path, stamp});
        }
    };
    scan(m.folder, [&](FileEntry entry) {
        if (entry.path.extension() != ".patch") return;
        const auto p = read_patch(entry.path, true);
        if (p && p->engine == m.engine) m.user.push_back({p->name, "[USR]", {}, -1, std::move(entry)});
    });
    std::sort(m.user.begin(), m.user.end(), [](const auto& a, const auto& b) {
        return std::tie(a.name, a.file.path) < std::tie(b.name, b.file.path);
    });
    if (m.engine != "amy-dx7") return;
    const auto add_bank = [&](FileEntry entry, bool factory) {
        auto ext = entry.path.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
        if (ext == ".syx") m.files.push_back({entry.path.stem().string(), factory ? "[RO]" : "[FILE]", {}, -1, std::move(entry)});
    };
    scan(dx7_factory_, [&](FileEntry entry) { add_bank(std::move(entry), true); });
    scan(data_home() / "patches" / "dx7", [&](FileEntry entry) { add_bank(std::move(entry), false); });
    std::sort(m.files.begin(), m.files.end(), [](const auto& a, const auto& b) {
        return std::tie(a.name, a.file.path) < std::tie(b.name, b.file.path);
    });
}

void TrackViewModel::refresh_patch_midi() {
    auto bytes = app_.take_dx7_dump();
    if (bytes.empty()) return;
    auto voices = read_dx7(bytes.data(), bytes.size());
    const bool visible = browser_ == Browser::PatchManager && patches_.engine == "amy-dx7";
    if (voices.empty()) {
        if (visible) patches_.notice = "Invalid Yamaha DX7 dump";
        return;
    }
    midi_dx7_ = std::move(voices);
    if (visible) patches_.notice = "MIDI dump ready in MIDI tab";
}

void TrackViewModel::load_dx7_file(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::array<uint8_t, dx7_bank_bytes + 1> bytes{};
    file.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
    auto voices = read_dx7(bytes.data(), file.gcount());
    if (voices.empty()) { patches_.notice = "Invalid or unreadable DX7 dump"; return; }
    patches_.imported = std::move(voices);
    patches_.source = path.stem().string();
    patches_.file_row = patches_.row;
    patches_.row = 0;
    patches_.mode = PatchManager::Mode::Voices;
    patches_.notice = "Enter loads  Shift+keys audition";
}

void TrackViewModel::patch_prompt(std::string title, std::string initial, bool path,
                                  std::function<void(std::string)> accept) {
    patches_.prompt_title = std::move(title);
    patches_.path_prompt = path;
    patches_.accept = std::move(accept);
    typed_ = std::move(initial);
    text_cursor_ = typed_.size();
    prompt_ = Prompt::Patch;
}

void TrackViewModel::recall_patch(const PatchPreset& p, const std::string& factory_uri) {
    std::string error;
    bool ok = false;
    if (p.engine.compare(0, 4, "lv2:") == 0) {
        PolyphonicSession::PatchStage stage;
        app_.inspect_polyphonic([&](const auto& s) { ok = s.begin_patch_stage(patches_.owner, p, factory_uri, stage, error); });
        if (ok) ok = stage.prepare(error);
        if (ok) app_.with_polyphonic([&](auto& s) { ok = s.commit_patch_stage(stage, error); });
    } else {
        app_.with_polyphonic([&](auto& s) { ok = s.recall_native_patch(patches_.owner, p, error); });
    }
    if (ok) app_.prepare_audio_transition();
    patches_.notice = ok ? "Loaded " + p.name : error.empty() ? "Recall failed" : error;
}

void TrackViewModel::store_patch(PatchPreset patch, std::optional<FileEntry> rename) {
    if (!patch_name_valid(patch.name)) { patches_.notice = "Enter a preset name"; return; }
    if (rename && !(file_stamp(rename->path) == rename->stamp)) { patches_.notice = "Preset changed"; return; }
    const auto existing = std::find_if(patches_.user.begin(), patches_.user.end(), [&](const auto& entry) {
        return entry.name == patch.name && (!rename || entry.file.path != rename->path);
    });
    if (rename && existing != patches_.user.end()) { patches_.notice = "Name already in use"; return; }
    const bool overwrite = existing != patches_.user.end();
    FileEntry target;
    if (rename) target = *rename;
    else if (overwrite) target = existing->file;
    else {
        // The filename identifies the record independently of its display name.
        for (size_t i = 1; ; ++i) {
            auto path = patches_.folder / (std::to_string(i) + ".patch");
            std::error_code error;
            const auto status = fs::symlink_status(path, error);
            if (status.type() == fs::file_type::not_found) { target.path = std::move(path); break; }
            if (error) break;
        }
        if (target.path.empty()) { patches_.notice = "No available preset filename"; return; }
    }
    const auto name = patch.name;
    const auto save = [this, p = std::move(patch), target, rename]() {
        if (target.stamp && !(file_stamp(target.path) == target.stamp)) { patches_.notice = "Preset changed"; return; }
        if (!write_patch(target.path, p, target.stamp.has_value())) { patches_.notice = "Could not save preset"; return; }
        refresh_patch_list();
        if (patches_.mode == PatchManager::Mode::List) {
            patches_.tab = PatchManager::Tab::User;
            const auto it = std::find_if(patches_.user.begin(), patches_.user.end(),
                [&](const auto& entry) { return entry.file.path == target.path; });
            patches_.row = it == patches_.user.end() ? 0 : int(it - patches_.user.begin());
        }
        patches_.notice = std::string(rename ? "Renamed " : "Saved ") + p.name;
    };
    if (overwrite) ask("Overwrite user preset", name, "Saved sound and sample assets replaced", save);
    else save();
}

void TrackViewModel::export_patch(std::vector<Dx7Voice> voices) {
    auto bytes = write_dx7(voices);
    if (bytes.empty()) { patches_.notice = "Select one voice or a bank of 32"; return; }
    patch_prompt("Export .syx to path", (data_home() / "patches" / "dx7" /
        (voices.size() == 1 ? "voice.syx" : "bank.syx")).string(), true,
        [this, bytes = std::move(bytes)](const std::string& name) {
            const fs::path path(name);
            auto ext = path.extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
            if (ext != ".syx") { patches_.notice = "Use a .syx filename"; return; }
            const auto stamp = file_stamp(path);
            const auto save = [this, path, stamp, bytes]() {
                if (stamp && !(file_stamp(path) == stamp)) { patches_.notice = "File changed"; return; }
                patches_.notice = write_patch_bytes(path, bytes, stamp.has_value()) ? "Exported " + path.filename().string() : "Export failed";
                patches_.mode = patches_.export_return;
                refresh_patch_list();
            };
            if (stamp) ask("Overwrite SysEx file", path.filename().string(), "Existing dump will be replaced", save);
            else save();
        });
}

bool TrackViewModel::patch_manager_input(app::InputCommand command) {
    if (browser_ != Browser::PatchManager || confirming() || naming()) return false;
    auto& m = patches_;
    using Tab = PatchManager::Tab;
    using Mode = PatchManager::Mode;
    const bool dx7 = m.engine == "amy-dx7";
    if (command.action == InputAction::Unwind) {
        if (m.mode == Mode::Export) m.mode = m.export_return;
        else if (m.mode == Mode::Voices) { m.mode = Mode::List; m.row = m.file_row; }
        else browser_ = Browser::None;
        return true;
    }
    if (m.engine.empty()) return command.action == InputAction::Steer || command.action == InputAction::Softkey;
    if (command.action == InputAction::Project && command.value == 's') { action("save"); return true; }

    if (m.mode == Mode::Export) {
        if (command.action != InputAction::Softkey) return command.action == InputAction::Steer;
        const int key = command.value;
        if (key == 7) {
            const auto& bank = m.bank.empty() ? m.imported : m.bank;
            export_patch(bank.size() == 32 ? bank : std::vector<Dx7Voice>{});
        } else if (key == 8) {
            m.bank.clear();
            m.notice = "Bank selection cleared";
        } else if (key >= 4 && key <= 6) {
            std::optional<Dx7Voice> voice;
            if ((key == 5 || key == 6) && m.export_return == Mode::Voices && unsigned(m.row) < m.imported.size()) {
                voice = m.imported[m.row];
            } else if (key != 5) {
                Dx7Base base{};
                std::string name;
                std::optional<Dx7Voice> original;
                app_.inspect_polyphonic([&](const auto& s) { original = s.export_dx7(m.owner, base, name); });
                if (base[AMY_DX_ALGORITHM]) voice = dx7_voice(base, name, original ? &*original : nullptr);
            }
            if (!voice) m.notice = "No DX7 voice selected";
            else if (key != 6) export_patch({*voice});
            else if (m.bank.size() >= 32) m.notice = "Bank is full";
            else {
                m.bank.push_back(*voice);
                m.mode = m.export_return;
                m.notice = "Bank " + std::to_string(m.bank.size()) + "/32";
            }
        }
        return true;
    }
    if (command.action == InputAction::Pane ||
        (command.action == InputAction::Steer && (command.value == 'z' || command.value == 'c'))) {
        const int delta = command.value == 'z' ? -1 : 1;
        const int tabs = dx7 ? 4 : 2;
        m.tab = Tab((int(m.tab) + delta + tabs) % tabs);
        m.mode = Mode::List;
        m.row = 0;
        m.notice.clear();
        return true;
    }

    const auto& entries = m.tab == Tab::Factory ? m.factory : m.tab == Tab::Files ? m.files : m.user;
    const bool voices = m.mode == Mode::Voices;
    const int count = voices ? int(m.imported.size()) : m.tab == Tab::Midi ? int(!midi_dx7_.empty()) : int(entries.size());
    if (command.action == InputAction::PageStep ||
        (command.action == InputAction::Steer && (command.value == 'f' || command.value == 'x'))) {
        const int change = command.action == InputAction::PageStep ? 6 * command.value : command.value == 'f' ? -1 : 1;
        m.row = std::clamp(m.row + change, 0, std::max(0, count - 1));
        return true;
    }
    if (command.action != InputAction::Softkey && command.action != InputAction::Steer) return false;
    const int key = command.value;
    if (command.action == InputAction::Softkey && key == 8 && dx7) {
        m.export_return = m.mode;
        m.mode = Mode::Export;
        m.notice.clear();
        return true;
    }
    if (!voices && m.tab == Tab::Files && key == 4) {
        patch_prompt("Import .syx by path", {}, true, [this](std::string name) { load_dx7_file(name); });
        return true;
    }
    if (!voices && (m.tab == Tab::User || m.tab == Tab::Factory) && key == 4) {
        patch_prompt("Save current sound", {}, false, [this](std::string name) {
            std::string error;
            std::optional<PolyphonicSession::PatchCapture> capture;
            app_.inspect_polyphonic([&](const auto& s) {
                capture = s.capture_patch(patches_.owner, patches_.engine, error);
            });
            if (!capture || !capture->finish(error)) { patches_.notice = error.empty() ? "Could not capture sound" : error; return; }
            capture->preset.name = std::move(name);
            store_patch(std::move(capture->preset));
        });
        return true;
    }
    if (m.row >= count) return true;
    if (voices) {
        auto p = dx7_preset(m.imported[m.row]);
        if (key == '\n') recall_patch(p);
        if (key == 4) {
            const auto initial = p.name;
            patch_prompt("Save DX7 voice", initial, false, [this, p = std::move(p)](std::string name) mutable {
                p.name = std::move(name);
                store_patch(std::move(p));
            });
        }
        return true;
    }
    if (m.tab == Tab::Midi) {
        if (key == '\n') {
            m.imported = midi_dx7_;
            m.source = "MIDI";
            m.mode = Mode::Voices;
            m.row = m.file_row = 0;
            m.notice = "Enter loads  Shift+keys audition";
        }
        return true;
    }
    const auto entry = entries[m.row];
    if (m.tab == Tab::Files) {
        if (key == '\n') load_dx7_file(entry.file.path);
        return true;
    }
    if (m.tab == Tab::Factory) {
        if (key == '\n') {
            PatchPreset p;
            p.name = entry.name;
            p.engine = m.engine;
            p.rom = entry.rom;
            recall_patch(p, entry.uri);
        }
        return true;
    }
    if (key == 7 || key == '\b') {
        ask("Delete user preset", entry.name, "Saved sound and sample assets removed", [this, entry] {
            std::error_code error;
            if (!(file_stamp(entry.file.path) == entry.file.stamp) || !fs::remove(entry.file.path, error)) {
                patches_.notice = "Preset changed or unavailable";
                return;
            }
            refresh_patch_list();
            patches_.row = std::clamp(patches_.row, 0, std::max(0, int(patches_.user.size()) - 1));
            patches_.notice = "Deleted " + entry.name;
        });
    } else if (key == '\n' || key == 5 || key == 6) {
        auto p = read_patch(entry.file.path);
        if (!p || p->engine != m.engine || !(file_stamp(entry.file.path) == entry.file.stamp)) {
            m.notice = "Preset changed or invalid";
            return true;
        }
        if (key == '\n') recall_patch(*p);
        else {
            const auto initial = key == 5 ? p->name : p->name.substr(0, 43) + " Copy";
            patch_prompt(key == 5 ? "Rename user preset" : "Duplicate user preset", initial, false,
                [this, p = std::move(*p), rename = key == 5 ? std::optional<FileEntry>(entry.file) : std::nullopt]
                (std::string name) mutable {
                    p.name = std::move(name);
                    store_patch(std::move(p), rename);
                });
        }
    }
    return true;
}

void TrackViewModel::patch_manager_view(TrackView& v) const {
    const auto& m = patches_;
    auto& view = v.patch_manager;
    using Tab = PatchManager::Tab;
    using Mode = PatchManager::Mode;
    view.visible = true;
    v.title = "Patch Manager";
    v.play_drawer = false;
    v.track_label = m.label;
    v.playing = app_.is_playing();
    view.heading = m.engine.compare(0, 4, "lv2:") == 0 ? m.engine.substr(4) : m.engine;
    view.status = m.notice;
    const bool dx7 = m.engine == "amy-dx7";
    view.tabs = {"USER", "FACTORY", dx7 ? "IMPORT .SYX" : "", dx7 ? "MIDI" : ""};
    view.tab = int(m.tab);
    view.hint = "Z/C tabs  F/X select  Enter recall";
    if (!m.engine.empty()) view.keys = {"4 SAVE", "", "", "", dx7 ? "8 EXPORT" : ""};
    if (m.tab == Tab::User && !m.user.empty()) view.keys = {"4 SAVE", "5 REN", "6 DUP", "7 DEL", dx7 ? "8 EXPORT" : ""};
    if (m.tab == Tab::Files) {
        view.keys[0] = "4 PATH";
        view.hint = "Enter opens bank or voice";
    }
    if (m.tab == Tab::Midi) {
        view.keys[0] = {};
        view.hint = "Send Yamaha DX7 SysEx to MIDI IN";
    }
    if (m.mode == Mode::Export) {
        view.heading = "Export .syx  |  Bank " + std::to_string(m.bank.size()) + "/32";
        view.rows = {"4 Export current track voice", "5 Export selected imported voice",
                     "6 Add selected or current voice to bank", "7 Export selected bank or 32 added voices",
                     "8 Clear bank selection", ""};
        view.keys = {"4 TRACK", "5 VOICE", "6 ADD", "7 BANK", "8 CLEAR"};
        view.hint = "Esc returns to preset list";
    } else if (m.mode == Mode::Voices) {
        view.heading = m.source + "  " + std::to_string(m.row + 1) + "/" + std::to_string(m.imported.size());
        view.keys = {"4 SAVE", "", "", "", "8 EXPORT"};
        view.hint = "AMY omits Yamaha sync & transpose";
        const int first = std::clamp(m.row - 2, 0, std::max(0, int(m.imported.size()) - int(view.rows.size())));
        view.focus = m.row - first;
        for (size_t i = 0; i < view.rows.size() && first + i < m.imported.size(); ++i)
            view.rows[i] = std::to_string(first + i + 1) + "  " + dx7_name(m.imported[first + i]);
    } else if (m.tab == Tab::Midi) {
        if (!midi_dx7_.empty()) {
            view.rows[0] = midi_dx7_.size() == 32 ? "Received bank (32 voices)" : dx7_name(midi_dx7_.front());
            view.focus = 0;
        }
    } else {
        const auto& entries = m.tab == Tab::Factory ? m.factory : m.tab == Tab::Files ? m.files : m.user;
        if (entries.empty() && !m.engine.empty()) view.rows[0] = "No presets";
        if (!entries.empty()) {
            const int first = std::clamp(m.row - 2, 0, std::max(0, int(entries.size()) - int(view.rows.size())));
            view.focus = m.row - first;
            for (size_t i = 0; i < view.rows.size() && first + i < entries.size(); ++i) {
                const auto& e = entries[first + i];
                view.rows[i] = e.detail + " " + e.name;
            }
        }
    }
    if (prompt_ == Prompt::Patch || prompt_ == Prompt::Save) {
        v.modal.kind = ModalKind::Text;
        v.modal.title = prompt_ == Prompt::Save ? "Save project as .0tr" : m.prompt_title;
        const auto caret = std::min(text_cursor_, typed_.size());
        v.modal.target = typed_;
        v.modal.target.insert(caret, 1, '_');
        v.modal.target = v.modal.target.substr(caret > 38 ? caret - 38 : 0, 40);
        v.modal.hint = m.notice;
    }
}
}
