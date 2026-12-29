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

std::vector<TrackViewModel::LibraryEntry> TrackViewModel::user_patches(const std::string& engine) const {
    std::vector<LibraryEntry> entries;
    const auto folder = patch_directory(data_home() / "patches", engine);
    std::error_code error;
    for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        auto path = it->path();
        if (engine == "pcm" && fs::is_directory(it->symlink_status(error))) {
            if (path.filename().string().front() == '.') continue;
            path /= path.filename().string() + ".patch";
        }
        if (path.extension() != ".patch") continue;
        const auto stamp = file_stamp(path);
        if (!stamp) continue;
        const auto preset = read_patch(path, true);
        if (preset && preset->engine == engine)
            entries.push_back({preset->name, "[USR]", {}, preset->rom, {path, stamp}});
    }
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
        return std::tie(a.name, a.file.path) < std::tie(b.name, b.file.path);
    });
    return entries;
}

std::vector<TrackViewModel::LibraryEngine> TrackViewModel::patch_engines(bool user_only) const {
    std::vector<LibraryEngine> engines{
        {"amy-juno", "AMY Juno", "AMY", ENGINE_AMY, {}},
        {"amy-dx7", "AMY DX-7", "AMY", ENGINE_AMY, {}},
        {"amy-piano", "AMY Piano", "AMY", ENGINE_AMY, {}},
        {"amy-board", "AMYBoard", "AMY", ENGINE_AMY, {}}
    };
    for (const auto id : {ENGINE_6W6, ENGINE_8W8, ENGINE_9W9, ENGINE_PCM}) {
        const auto* desc = instrument_descriptor(id);
        engines.push_back({desc->id, id == ENGINE_PCM ? desc->name : std::string("Drum ") + desc->id, "DRM", id, {}});
    }
    for (const auto& plugin : instrument::lv2_instruments())
        engines.push_back({patch_engine(ENGINE_MIDI, 0, plugin.uri), plugin.name, "LV2", ENGINE_MIDI, {}});

    const auto root = data_home() / "patches";
    std::error_code error;
    for (fs::recursive_directory_iterator it(root / "lv2", error), end; !error && it != end; it.increment(error)) {
        const auto& path = it->path();
        if (path.extension() != ".patch" || !file_stamp(path)) continue;
        const auto saved = read_patch(path, true);
        if (!saved || saved->engine.compare(0, 4, "lv2:") != 0 ||
            path.parent_path() != patch_directory(root, saved->engine)) continue;
        if (std::none_of(engines.begin(), engines.end(), [&](const auto& engine) { return engine.id == saved->engine; }))
            engines.push_back({saved->engine, saved->engine.substr(4), "LV2", ENGINE_MIDI, {}});
    }
    if (user_only) {
        for (auto& engine : engines) engine.user = user_patches(engine.id);
        engines.erase(std::remove_if(engines.begin(), engines.end(),
            [](const auto& engine) { return engine.user.empty(); }), engines.end());
    }
    return engines;
}

std::optional<TrackViewModel::LibraryEntry> TrackViewModel::pcm_preset_entry(int row) const {
    if (unsigned(row) >= factory_kits.size()) return {};
    const auto* name = factory_kits[row];
    const auto path = dx7_factory_.parent_path() / "pcm" / name / "kit.patch";
    if (auto stamp = file_stamp(path)) return LibraryEntry{name, "[KIT]", {}, 0, {path, stamp}};
    return {};
}

void TrackViewModel::select_patch_engine() {
    auto& m = patches_;
    const auto& engine = m.engines[m.engine_row];
    m.engine = engine.id;
    m.folder = patch_directory(data_home() / "patches", m.engine);
    m.row = 0;
    m.factory.clear();
    if (engine.native == ENGINE_PCM) {
        for (int i = 0; i < int(factory_kits.size()); ++i)
            if (auto entry = pcm_preset_entry(i)) m.factory.emplace_back(std::move(*entry));
        m.factory.push_back({"Empty kit", "[INIT]", {}, 0, {}});
    } else if (engine.native != ENGINE_MIDI) {
        const auto& descriptor = *instrument_descriptor(engine.native);
        for (unsigned i = 0; i < descriptor.patch_count; ++i) {
            const auto& rom = descriptor.patches[i];
            if (patch_engine(engine.native, rom.id, {}) == engine.id)
                m.factory.push_back({rom.name, "[ROM]", {}, rom.id, {}});
        }
    } else if (const auto* plugin = instrument::lv2_plugin(engine.id.substr(4))) {
        m.factory.push_back({"Default (Init)", "[RO]", {}, -1, {}});
        for (const auto& preset : plugin->presets)
            m.factory.push_back({preset.label, "[RO]", preset.uri, -1, {}});
    }
    m.tab = m.factory.empty() ? PatchManager::Tab::User : PatchManager::Tab::Factory;
    refresh_patch_list();
    if (!m.user.empty()) m.tab = PatchManager::Tab::User;
}

void TrackViewModel::open_patch_manager() {
    if (browser_ == Browser::PatchManager) { browser_ = Browser::None; return; }
    help_.visible = false;
    midi_monitor_.visible = false;
    if (led_picker_.visible) {
        led_picker_.visible = false;
        app_.with_polyphonic([](auto& s) { s.clear_i2c_led_preview(); });
    }
    source_picker_.visible = false;
    patches_ = {};
    app_.inspect_polyphonic([&](const auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot < 0) return;
        const auto& track = s.seq.project.tracks[slot];
        patches_.owner = track.id;
        patches_.active_engine = s.patch_engine_id(slot);
        patches_.label = track.name;
    });
    ensure_lv2_catalog();
    auto& m = patches_;
    m.engines = patch_engines(false);
    const auto current = std::find_if(m.engines.begin(), m.engines.end(),
        [&](const auto& engine) { return engine.id == m.active_engine; });
    if (current != m.engines.end()) m.engine_row = int(current - m.engines.begin());
    else m.depth = 0;
    select_patch_engine();
    plugin_category_.reset();
    native_category_.reset();
    auto_chooser_.reset();
    tracks_add_choice_.reset();
    tools_chooser_.reset();
    scale_picker_.reset();
    help_.visible = false;
    browser_ = Browser::PatchManager;
}

void TrackViewModel::refresh_patch_list() {
    auto& m = patches_;
    m.files.clear();
    const auto scan = [&](const fs::path& directory, auto add) {
        if (directory.empty()) return;
        std::error_code error;
        for (fs::directory_iterator it(directory, error), end; !error && it != end; it.increment(error)) {
            const auto path = it->path();
            if (auto stamp = file_stamp(path)) add(FileEntry{path, stamp});
        }
    };
    m.user = user_patches(m.engine);
    if (m.engine == "pcm") {
        scan(data_home() / "exports", [&](FileEntry folder) {
            if (folder.path.extension() == ".0lab") {
                m.files.push_back({folder.path.stem().string(), "[ZIP]", {}, -1, folder});
                return;
            }
            const auto path = folder.path / "kit.patch";
            auto stamp = file_stamp(path);
            if (!stamp) return;
            auto preset = read_patch(path, true);
            if (preset && preset->engine == "pcm")
                m.files.push_back({preset->name, "[KIT]", {}, preset->rom, {path, stamp}});
        });
    }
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

bool TrackViewModel::apply_library_patch(TrackId owner, const PatchPreset& p,
                                         const std::string& factory_uri, bool replace, std::string& error) {
    bool ok = false;
    const auto restore_encoder_target = [&](auto& s) {
        if (ok && replace) s.select_encoder_track(lab_track_find(&s.seq.project, owner));
    };
    if (p.engine.compare(0, 4, "lv2:") == 0) {
        PolyphonicSession::PatchStage stage;
        auto candidate = p;
        app_.inspect_polyphonic([&](const auto& s) {
            ok = s.begin_patch_stage(owner, std::move(candidate), factory_uri, stage, error, replace);
        });
        if (ok) ok = stage.prepare(error);
        if (ok) app_.with_polyphonic([&](auto& s) {
            ok = s.commit_patch_stage(stage, error);
            restore_encoder_target(s);
        });
    } else {
        app_.with_polyphonic([&](auto& s) {
            ok = s.recall_native_patch(owner, p, error, replace);
            restore_encoder_target(s);
        });
    }
    if (ok) app_.prepare_audio_transition();
    else if (error.empty()) error = "Could not recall patch";
    return ok;
}

void TrackViewModel::recall_patch(const PatchPreset& p, const std::string& factory_uri) {
    const auto owner = patches_.owner;
    const auto prior = patches_.active_engine;
    const auto recall = [this, owner, prior, p, factory_uri] {
        bool same_track = false;
        app_.inspect_polyphonic([&](const auto& s) {
            same_track = selected_ == owner && s.patch_engine_id(lab_track_find(&s.seq.project, owner)) == prior;
        });
        std::string error;
        if (!same_track) error = "Patch target changed";
        else if (apply_library_patch(owner, p, factory_uri, prior != p.engine, error)) {
            for (auto& held : held_) if (held.track == owner) held = {};
            patches_.active_engine = p.engine;
            patches_.notice = "Loaded " + p.name;
            if (p.pcm) for (int i = 0; i < PCM_PADS; ++i) {
                const auto& pad = p.pcm->pads[i];
                if (pad.path.empty() || pad.audio) continue;
                patches_.notice = "MISSING pad " + std::to_string(i + 1) + " " + pad.path;
                break;
            }
            return;
        }
        patches_.notice = std::move(error);
    };
    if (prior == p.engine) recall();
    else {
        ask("Replace track instrument", patches_.label + " > " + p.name,
            "Old state and incompatible notes, automation and mappings lost", recall);
        dialog_.scope_label = "Selected track";
    }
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
        if (p.pcm && (p.portable || p.pcm->portable)) {
            for (int lane = 0; lane < PCM_PADS; ++lane) {
                const auto& pad = p.pcm->pads[lane];
                if (pad.path.empty() || pad.audio) continue;
                patches_.notice = "MISSING pad " + std::to_string(lane + 1) + " " + pad.path;
                return;
            }
        }
        if (!write_patch(target.path, p, target.stamp.has_value())) { patches_.notice = "Could not save preset"; return; }
        refresh_patch_list();
        if (patches_.mode == PatchManager::Mode::List) {
            patches_.tab = PatchManager::Tab::User;
            patches_.depth = 2;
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
    const auto& entries = m.tab == Tab::Factory ? m.factory : m.tab == Tab::Files ? m.files : m.user;
    const bool voices = m.mode == Mode::Voices;
    const int count = voices ? int(m.imported.size()) : m.tab == Tab::Midi ? int(!midi_dx7_.empty()) : int(entries.size());
    const int groups = dx7 ? 4 : m.engine == "pcm" ? 3 : 2;
    const bool steer = command.action == InputAction::Steer;
    const int key = command.value;

    if (!voices && (command.action == InputAction::Pane || (steer && (key == 'z' || key == 'c')))) {
        const int next = command.action == InputAction::Pane ? (m.depth + 1) % 3 :
            std::clamp(m.depth + (key == 'z' ? -1 : 1), 0, 2);
        m.depth = next;
        return true;
    }
    if (command.action == InputAction::PageStep || (steer && (key == 'f' || key == 'x'))) {
        const auto next_row = [&](int row, int size, int rows) {
            return steer ? std::clamp(row + (key == 'f' ? -1 : 1), 0, std::max(0, size - 1)) :
                command.page_target(row, size - 1, rows);
        };
        if (!voices && m.depth == 0) {
            const int next = next_row(m.engine_row, m.engines.size(), command.list_key() ? EngBrowserView::kVisibleRows : 1);
            if (next != m.engine_row) {
                m.engine_row = next;
                m.imported.clear();
                m.bank.clear();
                select_patch_engine();
            }
        } else if (!voices && m.depth == 1) {
            const auto next = Tab(next_row(int(m.tab), groups, command.list_key() ? EngBrowserView::kVisibleRows : 1));
            if (next != m.tab) {
                m.tab = next;
                m.row = 0;
            }
        } else {
            m.row = next_row(m.row, count, EngBrowserView::kVisibleRows);
        }
        m.notice.clear();
        return true;
    }
    if (!voices && steer && key == '\n' && m.depth < 2) { ++m.depth; return true; }
    if (command.action != InputAction::Softkey && !steer) return false;
    if (command.action == InputAction::Softkey && key == 8 && dx7) {
        m.export_return = m.mode;
        m.mode = Mode::Export;
        m.notice.clear();
        return true;
    }
    if (!voices && m.engine == "pcm" && m.tab == Tab::Files && key == 4) {
        patch_prompt("Path to kit.patch", {}, true, [this](const std::string& path) {
            auto p = read_patch(path);
            if (p && p->engine == "pcm") recall_patch(*p);
            else patches_.notice = "Invalid Sample Drums kit";
        });
        return true;
    }
    if (!voices && m.engine == "pcm" && key == 8 && m.tab == Tab::User &&
        m.depth == 2 && unsigned(m.row) < m.user.size()) {
        auto entry = m.user[m.row];
        patch_prompt("Export .0lab kit", entry.name, false, [this, entry](std::string name) {
            if (fs::path(name).extension() == ".0lab") name = fs::path(name).stem().string();
            if (!patch_name_valid(name) || fs::path(name).has_parent_path() || name == "." || name == "..") {
                patches_.notice = "Invalid kit name";
                return;
            }
            auto p = read_patch(entry.file.path);
            if (!p || p->engine != "pcm" || !(file_stamp(entry.file.path) == entry.file.stamp)) {
                patches_.notice = "Preset changed or invalid";
                return;
            }
            std::string error;
            auto archive = data_home() / "exports" / (name + ".0lab");
            if (!export_pcm_patch(archive, *p, error)) {
                patches_.notice = error.empty() ? "Export failed" : error;
                return;
            }
            refresh_patch_list();
            patches_.notice = "Exported exports/" + archive.filename().string();
        });
        return true;
    }
    if (!voices && m.tab == Tab::Files && key == 4) {
        patch_prompt("Import .syx by path", {}, true, [this](std::string name) { load_dx7_file(name); });
        return true;
    }
    if (!voices && (m.tab == Tab::User || m.tab == Tab::Factory) &&
        (key == 4 || (m.engine == "pcm" && key == 8))) {
        if (m.engine != m.active_engine) { m.notice = "Save from the active track's engine"; return true; }
        patch_prompt(key != 4 ? "Save Portable" : "Save current sound", {}, false, [this, key](std::string name) {
            std::string error;
            std::optional<PolyphonicSession::PatchCapture> capture;
            app_.inspect_polyphonic([&](const auto& s) {
                capture = s.capture_patch(patches_.owner, patches_.engine, error);
            });
            if (!capture || !capture->finish(error)) { patches_.notice = error.empty() ? "Could not capture sound" : error; return; }
            capture->preset.portable = key != 4;
            capture->preset.name = std::move(name);
            store_patch(std::move(capture->preset));
        });
        return true;
    }
    if (!voices && m.depth != 2) return true;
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
        if (key == '\n' && entry.detail == "[ZIP]") {
            std::string name, error;
            if (!file_unchanged(entry.file)) { m.notice = "Archive changed"; return true; }
            if (!import_bundle(entry.file.path, data_home() / "patches", name, error)) {
                m.notice = error;
                return true;
            }
            refresh_patch_list();
            m.tab = Tab::User;
            const auto row = std::find_if(m.user.begin(), m.user.end(), [&](const auto& item) {
                return item.file.path == m.folder / name / (name + ".patch");
            });
            m.row = row == m.user.end() ? 0 : int(row - m.user.begin());
            m.notice = "Imported " + name;
        } else if (key == '\n' && m.engine == "pcm") {
            auto p = read_patch(entry.file.path);
            if (p && p->engine == "pcm") recall_patch(*p);
            else m.notice = "Invalid Sample Drums kit";
        } else if (key == '\n') load_dx7_file(entry.file.path);
        return true;
    }
    if (m.tab == Tab::Factory) {
        if (key == '\n' && m.engine == "pcm" && !entry.file.path.empty()) {
            auto sound = read_patch(entry.file.path);
            if (!sound || !sound->pcm || std::any_of(sound->pcm->pads.begin(), sound->pcm->pads.end(),
                    [](auto& pad) { return !pad.audio; })) m.notice = "Factory WAV missing or invalid";
            else recall_patch(*sound);
            return true;
        }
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
    const bool can_save = m.engine == m.active_engine;
    view.keys = {can_save ? "4 SAVE" : "", "", "", "", dx7 ? "8 EXPORT" : m.engine == "pcm" ? "8 PORT" : ""};
    if (m.tab == Tab::User && !m.user.empty() && m.depth == 2)
        view.keys = {can_save ? "4 SAVE" : "", "5 REN", "6 DUP", "7 DEL", dx7 || m.engine == "pcm" ? "8 EXPORT" : ""};
    if (m.tab == Tab::Files) {
        view.keys[0] = "4 PATH";
        if (m.engine == "pcm") view.keys[4] = "";
        view.hint = m.engine == "pcm" ? "Enter imports .0lab or loads kit.patch" : "Enter opens bank or voice";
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
        view.first = first;
        view.total = int(m.imported.size());
        view.focus = m.row - first;
        for (size_t i = 0; i < view.rows.size() && first + i < m.imported.size(); ++i)
            view.rows[i] = std::to_string(first + i + 1) + "  " + dx7_name(m.imported[first + i]);
    } else {
        auto& library = view.library;
        library.visible = true;
        const auto& engine = m.engines[m.engine_row];
        library.breadcrumb = "PATCH MANAGER";
        library.summary_line1 = engine.name + "  |  F/X move  Z/C column";
        library.summary_line2 = m.notice.empty() ? (m.depth < 2 ? "Enter opens the next column" :
            "Enter recalls  Shift+keys audition") : m.notice;

        std::vector<EngBrowserView::Row> engines, groups, rows;
        for (const auto& item : m.engines)
            engines.push_back({item.name, "", false, item.id == m.active_engine, true, true});
        groups = {{"User", "", false, false, true, true}, {"Factory", "", false, false, true, true}};
        if (m.engine == "pcm") groups.push_back({"Exports", "", false, false, true, true});
        if (dx7) {
            groups.push_back({"Import .syx", "", false, false, true, true});
            groups.push_back({"MIDI", "", false, false, true, true});
        }
        if (m.tab == Tab::Midi) {
            if (!midi_dx7_.empty()) rows.push_back({midi_dx7_.size() == 32 ? "Received bank" : dx7_name(midi_dx7_.front()), ">", false, false, true, true});
            if (m.notice.empty()) library.summary_line2 = view.hint;
        } else {
            const auto& entries = m.tab == Tab::Factory ? m.factory : m.tab == Tab::Files ? m.files : m.user;
            for (const auto& entry : entries)
                rows.push_back({entry.name, entry.detail, false, false, true, m.tab == Tab::Files});
        }
        library.columns[0].set_rows(engines, m.engine_row, "ENG", m.depth == 0);
        library.columns[1].set_rows(groups, int(m.tab), "GROUP", m.depth == 1);
        library.columns[2].set_rows(rows, m.row, "PATCH", m.depth == 2);
        const auto& active = library.columns[m.depth];
        v.page_back = active.first > 0;
        v.page_forward = active.first + active.count < active.total;
    }
    if (prompt_ == Prompt::Patch || prompt_ == Prompt::Save) {
        v.modal.kind = ModalKind::Text;
        v.modal.title = prompt_ == Prompt::Save ? (portable_save_ ? "Save Portable .0tr" : "Save project as .0tr") : m.prompt_title;
        const auto caret = std::min(text_cursor_, typed_.size());
        v.modal.target = typed_;
        v.modal.target.insert(caret, 1, '_');
        v.modal.target = v.modal.target.substr(caret > 38 ? caret - 38 : 0, 40);
        v.modal.hint = m.notice;
    }
}
}
