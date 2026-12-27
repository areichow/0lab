// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"
#include "data_home.h"
#include "polyphonic/patch_store.h"
#include "polyphonic/project_file.h"
#include "wav_take.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace viewmodel {
namespace fs = std::filesystem;
using namespace model;

namespace {
constexpr const char* templates[] = {
    "Groove.0tr", "16-MIDI.0tr", "32-Mixed.0tr", "Blank.0tr",
    "Midnight-House.0tr", "Bark-Funk.0tr", "Velvet-Techno.0tr", "Solar-Crescendo.0tr",
    "Acid-Cathedral.0tr", "Velvet-Lofi.0tr", "Electric-Funk.0tr"
};

std::string uppercase(std::string name) {
    for (auto& c : name) c = char(std::toupper(static_cast<unsigned char>(c)));
    return name;
}

int keep_visible(int first, int row, int total, int visible) {
    return std::clamp(first, std::max(0, row - visible + 1), std::min(row, std::max(0, total - visible)));
}

std::string byte_count(uintmax_t bytes) {
    if (bytes < 1024) return std::to_string(bytes) + " B";
    const auto unit = bytes < 1024 * 1024 ? 1024 : 1024 * 1024;
    return std::to_string(bytes / unit) + "." + std::to_string(bytes % unit * 10 / unit) +
           (unit == 1024 ? " KiB" : " MiB");
}
}

TrackViewModel::FileKind TrackViewModel::file_kind(const fs::path& path) {
    const auto ext = uppercase(path.extension().string());
    if (ext == ".0TR" || ext == ".ZTRACK") return FileKind::Project;
    if (ext == ".0LAB") return FileKind::Bundle;
    if (ext == ".WAV") return FileKind::Wav;
    if (ext == ".MID" || ext == ".MIDI") return FileKind::Midi;
    return FileKind::Unsupported;
}

std::optional<TrackViewModel::FileStamp> TrackViewModel::file_stamp(const fs::path& path) {
    struct stat info{};
    std::error_code error;
    const auto name = path.string();
    if (lstat(name.c_str(), &info) || !S_ISREG(info.st_mode)) return {};
    const auto modified = fs::last_write_time(path, error);
    if (error) return {};
    return FileStamp{uintmax_t(info.st_dev), uintmax_t(info.st_ino), uintmax_t(info.st_size), modified};
}

bool TrackViewModel::file_unchanged(const FileEntry& file) {
    if (file.stamp && file_stamp(file.path) == file.stamp) return true;
    file_notice_ = status_ = "File changed or unavailable";
    return false;
}

const TrackViewModel::FileEntry* TrackViewModel::selected_file() const {
    return file_row_ < int(files_.size()) ? &files_[file_row_] : nullptr;
}

void TrackViewModel::refresh_files() {
    const auto selected = selected_file() ? selected_file()->path : fs::path{};
    files_.clear();
    files_recording_busy_ = app_.recording_busy();
    if (file_tab_ == FileTab::Templates) {
        for (const auto* name : templates) {
            const auto path = template_folder_.empty() ? fs::path{} : template_folder_ / name;
            files_.push_back({path, file_stamp(path)});
        }
    } else {
        const auto folder = file_tab_ == FileTab::Wav ? data_home() / "recordings" :
                            file_tab_ == FileTab::Midi ? data_home() / "midi" : folder_;
        const auto kind = file_tab_ == FileTab::Wav ? FileKind::Wav :
                          file_tab_ == FileTab::Midi ? FileKind::Midi : FileKind::Project;
        std::error_code error;
        for (auto it = fs::directory_iterator(folder, error); !error && it != fs::directory_iterator(); it.increment(error)) {
            const auto& path = it->path();
            if (file_kind(path) != kind) continue;
            if (auto stamp = file_stamp(path)) files_.push_back({path, stamp});
        }
        if (error && error != std::errc::no_such_file_or_directory) file_notice_ = "Cannot read folder";
        std::sort(files_.begin(), files_.end(), [](const auto& a, const auto& b) { return a.path < b.path; });
    }
    const auto at = std::find_if(files_.begin(), files_.end(), [&](const auto& entry) { return entry.path == selected; });
    file_row_ = at == files_.end() ? std::min(file_row_, std::max(0, int(files_.size()) - 1)) : int(at - files_.begin());
    inspect_file();
}

void TrackViewModel::inspect_file() {
    file_scroll_ = keep_visible(file_scroll_, file_row_, int(files_.size()), FilesView::kVisibleRows);
    file_detail_ = {};
    const auto* entry = selected_file();
    if (!entry) return;
    if (!entry->stamp) { file_detail_[0] = "File unavailable"; return; }
    if (file_tab_ == FileTab::Midi) {
        file_detail_[0] = "Standard MIDI file";
        file_detail_[2] = byte_count(entry->stamp->bytes);
        return;
    }
    if (file_tab_ == FileTab::Wav) {
        std::ifstream stream(entry->path, std::ios::binary);
        const auto take = read_wav_take(stream);
        file_detail_[2] = byte_count(entry->stamp->bytes);
        if (!take) { file_detail_[0] = "Invalid PCM WAV"; return; }
        file_detail_[0] = std::to_string(take->rate) + " Hz  " + (take->channels == 1 ? "Mono" : "Stereo");
        const uint64_t tenths = uint64_t(take->frames) * 10 / take->rate;
        file_detail_[1] = std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " s";
        return;
    }
    LabProject settings{};
    TrackProject project;
    if (track_file_load(entry->path, settings, project)) { file_detail_[0] = "Invalid track project"; return; }
    size_t assets = 0;
    const auto bytes_in = [](const instrument::Lv2State& state) {
        size_t bytes = 0;
        for (const auto& asset : state.assets) bytes += asset.bytes.size();
        return bytes;
    };
    for (const auto& part : project.parts) {
        assets += bytes_in(part.plugin_state);
        for (const auto& fx : part.fx_slots) assets += bytes_in(fx.lv2_state);
    }
    file_detail_[0] = std::to_string(settings.track_count) + " tracks  " + std::to_string(lab_voices(&settings)) + " voices";
    file_detail_[1] = std::to_string(settings.bpm) + " BPM";
    file_detail_[2] = "LV2 assets " + byte_count(assets);
    lab_project_clear(&settings);
}

void TrackViewModel::select_file_tab(FileTab tab) {
    app_.wav_audition().stop();
    if (tab != file_tab_) { file_row_ = file_scroll_ = 0; files_.clear(); }
    file_tab_ = tab;
    file_notice_.clear();
    refresh_files();
}

void TrackViewModel::open_file(const std::string& name) {
    if (!lab_file_name(name.c_str())) { file_notice_ = "Invalid project name"; return; }
    const auto find = [&](const std::string& stem) {
        const auto current = folder_ / (stem + kProjectExtension);
        const auto legacy = folder_ / (stem + kLegacyProjectExtension);
        if (const auto stamp = file_stamp(current)) return FileEntry{current, stamp};
        return FileEntry{legacy, file_stamp(legacy)};
    };
    auto file = find(name);
    if (!file.stamp) file = find(uppercase(name));
    if (!file.stamp) { file_notice_ = "Track project not found"; return; }
    open_entry(std::move(file), false);
}

void TrackViewModel::open_entry(FileEntry entry, bool from_template) {
    prompt_ = Prompt::None;
    const auto filename = entry.path.filename().string();
    discard_or((from_template ? "New from " : "Open ") + filename, [this, entry, from_template] {
        app_.wav_audition().stop();
        if (!file_unchanged(entry)) return;
        LabProject settings{};
        TrackProject project;
        if (const char* error = track_file_load(entry.path, settings, project)) {
            status_ = file_notice_ = error;
            return;
        }
        const bool installed = install(settings, std::move(project),
            from_template ? std::string{} : entry.path.stem().string(), !from_template);
        lab_project_clear(&settings);
        if (!installed) file_notice_ = status_;
        else if (!from_template) {
            active_file_ = entry.path;
            active_file_stamp_ = entry.stamp;
        }
    });
}

void TrackViewModel::save_prompt(bool portable) {
    portable_save_ = portable;
    app_.wav_audition().stop();
    prompt_ = Prompt::Save;
    typed_ = name_;
    file_notice_.clear();
}

void TrackViewModel::request_save(const std::string& input, bool confirm_existing) {
    app_.wav_audition().stop();
    const auto name = input == name_ ? input : uppercase(input);
    if (!lab_file_name(name.c_str())) { status_ = file_notice_ = "Invalid project name"; return; }
    const auto path = folder_ / (name + kProjectExtension);
    const auto stamp = file_stamp(path);
    if (stamp && (portable_save_ || confirm_existing || path != active_file_ || !(stamp == active_file_stamp_))) {
        prompt_ = Prompt::None;
        ask("Overwrite project", path.filename().string(), "Existing file contents will be lost",
            [this, name, stamp] { save(name, stamp); });
        dialog_.scope_label = "One project file";
    } else {
        save(name, stamp);
    }
}

void TrackViewModel::rename_file() {
    if (!lab_file_name(typed_.c_str())) { file_notice_ = "Invalid file name"; return; }
    if (file_tab_ == FileTab::Wav && app_.recording_busy()) { file_notice_ = "Finish recording first"; return; }
    if (!file_unchanged(rename_target_)) return;
    const auto source = rename_target_.path;
    const auto destination = source.parent_path() / (typed_ + source.extension().string());
    if (source != destination) {
#if defined(__linux__)
        if (::renameat2(AT_FDCWD, source.string().c_str(), AT_FDCWD,
                        destination.string().c_str(), RENAME_NOREPLACE)) {
            file_notice_ = "Rename failed (check destination)";
            return;
        }
#else
        // Publish only into a free name and roll back if removal fails.
        if (::link(source.string().c_str(), destination.string().c_str())) {
            file_notice_ = "Rename failed (check destination)";
            return;
        }
        if (::unlink(source.string().c_str())) {
            file_notice_ = ::unlink(destination.string().c_str()) == 0 ? "Rename failed" : "Rename left both names";
            return;
        }
#endif
        if (source == active_file_ && rename_target_.stamp == active_file_stamp_) {
            active_file_ = destination;
            name_ = destination.stem().string();
        }
        for (auto& file : files_) if (file.path == source) file.path = destination;
    }
    prompt_ = Prompt::None;
    file_notice_ = "Renamed " + destination.filename().string();
    refresh_files();
}

void TrackViewModel::file_name_prompt(bool duplicate) {
    if (!duplicate && file_tab_ == FileTab::Templates) {
        file_notice_ = "Factory templates are read-only";
        return;
    }
    if (file_tab_ == FileTab::Wav && app_.recording_busy()) {
        file_notice_ = "Finish recording first";
        return;
    }
    const auto* entry = selected_file();
    if (!entry || !file_unchanged(*entry)) return;
    app_.wav_audition().stop();
    rename_target_ = *entry;
    typed_ = entry->path.stem().string();
    file_notice_.clear();
    prompt_ = duplicate ? Prompt::DuplicateFile : Prompt::RenameFile;
}

void TrackViewModel::duplicate_file() {
    if (!lab_file_name(typed_.c_str())) { file_notice_ = "Invalid file name"; return; }
    if (file_tab_ == FileTab::Wav && app_.recording_busy()) { file_notice_ = "Finish recording first"; return; }
    if (!file_unchanged(rename_target_)) return;
    const auto& source = rename_target_.path;
    const auto folder = file_tab_ == FileTab::Templates ? data_home() / "midi" : source.parent_path();
    std::error_code error;
    fs::create_directories(folder, error);
    const auto destination = folder / (typed_ + source.extension().string());
    auto temporary = (folder / ".0lab-copy-XXXXXX").string();
    const int descriptor = error ? -1 : mkstemp(temporary.data());
    if (descriptor < 0) { file_notice_ = "Cannot create file copy"; return; }
    close(descriptor);
    const bool copied = fs::copy_file(source, temporary, fs::copy_options::overwrite_existing, error);
    if (copied) fs::permissions(temporary, fs::perms::owner_read | fs::perms::owner_write, error);
    if (!copied || error) file_notice_ = "Cannot copy file";
    else if (file_unchanged(rename_target_)) {
        if (link(temporary.c_str(), destination.string().c_str())) {
            file_notice_ = errno == EEXIST ? "Name already exists" : "Cannot publish file copy";
        } else {
            prompt_ = Prompt::None;
            file_notice_ = "Copied " + destination.filename().string();
            refresh_files();
        }
    }
    unlink(temporary.c_str());
}

void TrackViewModel::delete_file() {
    const auto* selected = selected_file();
    if (!selected) return;
    const auto entry = *selected;
    const bool wav = file_tab_ == FileTab::Wav;
    const bool midi = file_tab_ == FileTab::Midi;
    const bool current = entry.path == active_file_ && entry.stamp == active_file_stamp_;
    if (wav && app_.recording_busy()) { file_notice_ = "Finish recording first"; return; }
    app_.wav_audition().stop();
    ask(wav ? "Delete recording" : midi ? "Delete MIDI file" : "Delete project", entry.path.filename().string(),
        current ? "Saved copy lost. Open project stays in memory." : "File permanently removed from disk",
        [this, entry, current, wav] {
            if (wav && app_.recording_busy()) { file_notice_ = "Finish recording first"; return; }
            if (!file_unchanged(entry)) return;
            std::error_code error;
            if (!fs::remove(entry.path, error)) { file_notice_ = "Could not delete file"; return; }
            if (current) {
                name_.clear();
                active_file_.clear();
                active_file_stamp_.reset();
                app_.with_polyphonic([](auto& s) { s.history.mark_saved(0); });
            }
            file_notice_ = "Deleted " + entry.path.filename().string();
            refresh_files();
        });
    dialog_.scope_label = wav ? "One WAV recording" : midi ? "One MIDI file" : "One project file";
}

void TrackViewModel::audition_file(const FileEntry& file) {
    auto& audition = app_.wav_audition();
    if (audition.active()) { audition.stop(); file_notice_ = "Audition stopped"; return; }
    if (app_.is_playing()) { file_notice_ = "Stop transport to audition"; return; }
    if (app_.playback_state() == platform::PlaybackState::Error) { file_notice_ = "Audio unavailable"; return; }
    if (!file_unchanged(file)) return;
    audition_failed_ = false;
    file_notice_.clear();
    audition.start(file.path);
}

void TrackViewModel::load_file() {
    const auto* entry = selected_file();
    if (!entry) return;
    switch (file_tab_) {
        case FileTab::Projects: open_entry(*entry, false); break;
        case FileTab::Templates: open_entry(*entry, true); break;
        case FileTab::Wav: audition_file(*entry); break;
        case FileTab::Midi: start_midi_import(*entry); break;
    }
}

void TrackViewModel::files_softkey(int key) {
    switch (key) {
        case 4: load_file(); break;
        case 5: save_prompt(); break;
        case 6: file_name_prompt(false); break;
        case 7: file_name_prompt(true); break;
        case 8:
            open_file_picker([](const auto& path) { return file_kind(path) != FileKind::Unsupported; },
                [this](const auto& file) {
                    switch (file_kind(file.path)) {
                        case FileKind::Project:
                            file_picker_.reset();
                            open_entry(file, false);
                            break;
                        case FileKind::Bundle: {
                            std::string name, error;
                            if (import_bundle(file.path, data_home() / "patches", name, error)) {
                                file_picker_.reset();
                                file_notice_ = "Imported " + name + " > Sample Drums / User";
                            } else file_notice_ = error;
                            break;
                        }
                        case FileKind::Wav: audition_file(file); break;
                        case FileKind::Midi: start_midi_import(file); break;
                        default: break;
                    }
                });
            break;
    }
}

bool TrackViewModel::files_input(app::InputCommand command) {
    if (page_ != Screen::Files || naming() || confirming() || help_.visible) return false;
    switch (command.action) {
        case app::InputAction::Pane:
            file_tabs_focus_ = !file_tabs_focus_;
            return true;
        case app::InputAction::PageStep:
        case app::InputAction::Steer:
            if ((command.value == 'z' || command.value == 'c') && file_tabs_focus_) {
                select_file_tab(FileTab((int(file_tab_) + (command.value == 'z' ? 3 : 1)) % 4));
            } else if (command.action == app::InputAction::PageStep || command.value == 'f' || command.value == 'x') {
                file_tabs_focus_ = false;
                const auto next = command.action == app::InputAction::PageStep ?
                    command.page_target(file_row_, int(files_.size()) - 1, FilesView::kVisibleRows) :
                    std::clamp(file_row_ + (command.value == 'f' ? -1 : 1), 0, std::max(0, int(files_.size()) - 1));
                if (next != file_row_) {
                    app_.wav_audition().stop();
                    file_row_ = next;
                    file_notice_.clear();
                    inspect_file();
                }
            }
            return true;
        case app::InputAction::Edit:
            if (command.value == '\n') load_file();
            else if (file_tab_ != FileTab::Templates && (command.value == '\b' || command.value == 127))
                delete_file();
            return true;
        case app::InputAction::TrackStep:
            save_prompt(command.value < 0);
            return true;
        default: return false;
    }
}

void TrackViewModel::files_view(TrackView& v) {
    auto& files = v.files;
    files.visible = true;
    files.tab = int(file_tab_);
    files.focus = file_row_ - file_scroll_;
    files.tabs_focused = file_tabs_focus_;
    files.first = file_scroll_;
    files.total = int(files_.size());
    files.details = file_detail_;
    files.audition = app_.wav_audition().active();
    files.notice = files.audition ? "Auditioning - Esc stops" : file_notice_;
    if (file_tab_ == FileTab::Projects && files.notice.empty()) files.notice = "1 Portable   2 Save";
    if (files_.empty()) files.entries[0] = file_tab_ == FileTab::Wav ? "No recordings" :
        file_tab_ == FileTab::Midi ? "No MIDI files" : "No projects";
    else for (int row = 0; row < FilesView::kVisibleRows && file_scroll_ + row < files.total; ++row) {
        const auto i = file_scroll_ + row;
        files.entries[row] = file_tab_ == FileTab::Templates ? fs::path(templates[i]).stem().string() :
                                                              files_[i].path.filename().string();
    }

    const auto ext = app_.external_status();
    const auto& settings = app_.external_settings();
    files.audio = app_.external_audio_connected() ? settings.audio_sink : "Default";
    files.midi = !ext.input_name.empty() ? ext.input_name :
                 ext.output ? (settings.destination.empty() ? "Auto out" : settings.destination) : "Off";
    files.encoder = ext.encoder ? "Linked" : settings.encoder ? "Waiting" : "Off";
    if (device_status_.cpu_temp_c > 0) files.encoder += "  " + std::to_string(device_status_.cpu_temp_c) + "C";
}

void TrackViewModel::open_file_picker(std::function<bool(const fs::path&)> eligible,
                                      std::function<void(const FileEntry&)> accept,
                                      bool hide_ineligible) {
    app_.wav_audition().stop();
    file_notice_.clear();
    file_picker_.emplace();
    file_picker_->hide_ineligible = hide_ineligible;
    file_picker_->eligible = std::move(eligible);
    file_picker_->accept = std::move(accept);
    const char* home = std::getenv("HOME");
#if defined(_WIN32)
    if (!home || !*home) home = std::getenv("USERPROFILE");
#endif
    const fs::path home_path = home && *home ? fs::path(home) : folder_;
    if (!last_browsed_.empty() && browse_directory(last_browsed_)) return;
    if (!browse_directory(home_path)) file_picker_.reset();
}

bool TrackViewModel::browse_directory(const fs::path& path, const fs::path& select) {
    std::error_code error;
    const auto folder = fs::absolute(path, error).lexically_normal();
    if (error) { file_notice_ = "Cannot read folder"; return false; }
    std::vector<FilePicker::Entry> entries{{folder, ".", true, {}}, {folder.parent_path(), "..", true, {}}};
    for (auto it = fs::directory_iterator(folder, error);
         !error && it != fs::directory_iterator(); it.increment(error)) {
        const auto& child = it->path();
        std::error_code entry_error;
        const bool directory = it->is_directory(entry_error);
        const bool ok = directory || file_picker_->eligible(child);
        if (file_picker_->hide_ineligible && !ok) continue;
        const auto stamp = !directory && ok ? file_stamp(child) : std::nullopt;
        entries.push_back({child, child.filename().string(), directory, stamp});
    }
    if (error) { file_notice_ = "Cannot read folder"; return false; }
    std::sort(entries.begin() + 2, entries.end(), [](const auto& a, const auto& b) {
        if (a.directory != b.directory) return a.directory;
        return a.label < b.label;
    });
    auto& picker = *file_picker_;
    picker.directory = last_browsed_ = folder;
    picker.entries = std::move(entries);
    const auto selected = std::find_if(picker.entries.begin(), picker.entries.end(),
        [&](const auto& entry) { return entry.path == select; });
    picker.row = selected == picker.entries.end() ? 0 : int(selected - picker.entries.begin());
    picker.first = keep_visible(0, picker.row, int(picker.entries.size()), FileOverlayView::kVisibleRows);
    file_notice_.clear();
    return true;
}

bool TrackViewModel::file_overlay_input(app::InputCommand command) {
    if ((!midi_import_ && !file_picker_) || confirming() || naming()) return false;
    using app::InputAction;
    if (command.action == InputAction::Panic || command.action == InputAction::System ||
        command.action == InputAction::NoteUp || command.action == InputAction::Reset) return false;
    if (midi_import_) { midi_import_input(command); return true; }

    auto& picker = *file_picker_;
    if (command.action == InputAction::Unwind) {
        file_picker_.reset();
        app_.wav_audition().stop();
        file_notice_.clear();
    } else if (command.action == InputAction::Steer && command.value == '\n') {
        const auto entry = picker.entries[picker.row];
        if (entry.directory) {
            app_.wav_audition().stop();
            browse_directory(entry.path, entry.label == ".." ? picker.directory : fs::path{});
        } else if (!picker.eligible(entry.path)) {
            file_notice_ = "Unsupported file type";
            setup_notice_ = SetupNotice{file_notice_, SetupNotice::Warning};
        } else {
            const FileEntry file{entry.path, entry.stamp};
            if (file_unchanged(file)) {
                const auto accept = picker.accept;
                accept(file);
            }
        }
    } else if (command.action == InputAction::Steer || command.action == InputAction::PageStep) {
        int delta = command.value == 'f' || command.value == 'z' ? -1 :
                    command.value == 'x' || command.value == 'c' ? 1 : 0;
        const int last = std::max(0, int(picker.entries.size()) - 1);
        const auto next = command.action == InputAction::PageStep ?
            command.page_target(picker.row, last, FileOverlayView::kVisibleRows) : std::clamp(picker.row + delta, 0, last);
        if (next != picker.row) {
            app_.wav_audition().stop();
            picker.row = next;
            picker.first = keep_visible(picker.first, picker.row, int(picker.entries.size()), FileOverlayView::kVisibleRows);
            file_notice_.clear();
        }
    }
    return true;
}

void TrackViewModel::file_overlay_view(FileOverlayView& view) const {
    if (midi_import_) { midi_import_view(view); return; }
    if (!file_picker_) return;
    const auto& picker = *file_picker_;
    view.title = "BROWSE FILES";
    view.subtitle = picker.directory.string();
    if (view.subtitle.size() > 48) view.subtitle = "..." + view.subtitle.substr(view.subtitle.size() - 45);
    view.notice = app_.wav_audition().active() ? "Auditioning WAV" : file_notice_;
    const bool bundle = !picker.entries.empty() && !picker.entries[picker.row].directory &&
        file_kind(picker.entries[picker.row].path) == FileKind::Bundle;
    view.hint = bundle ? "Enter imports .0lab    Esc closes" : "Arrows move    Enter open    Esc close";
    view.first = picker.first;
    view.total = int(picker.entries.size());
    view.focus = picker.row - picker.first;
    for (int i = 0; i < FileOverlayView::kVisibleRows && picker.first + i < view.total; ++i) {
        const auto& entry = picker.entries[picker.first + i];
        view.rows[i] = entry.directory && entry.label != "." && entry.label != ".." ? entry.label + "/" : entry.label;
    }
}

}
