// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"
#include "sequence_labels.h"
#include "data_home.h"
#include "polyphonic/project_file.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cmath>

namespace viewmodel {
using namespace model;
namespace {
const char* page_name(Screen page) {
    constexpr const char* names[] = {"PAT [P]", "SEQ [Q]", "AUTO [A]", "ENG [E]", "ROUTE/FX [R]",
                                    "PLAY [L]", "TRACKS [T]", "MIXER [I]", "SONG [S]", "TIME [W]",
                                    "FILES [O]", "SETUP [U]"};
    return names[static_cast<unsigned>(page)];
}
int wrap(int value, int count) { return (value % count + count) % count; }
const char* assignment_name(SectionMode mode) {
    switch (mode) {
        case SectionMode::Stop: return "Stop";
        case SectionMode::Pattern: return "Restart pattern";
        case SectionMode::Chain: return "Restart chain";
        case SectionMode::Continue: return "Continue";
    }
    return "";
}
}

TrackViewModel::TrackViewModel(BaseViewModel& app) : app_(app), folder_(data_home() / "tracks") {}
bool TrackViewModel::mode() {
    bool result = false;
    app_.with_polyphonic([&](auto& s) { result = s.track_mode(); });
    return result;
}
bool TrackViewModel::open(bool blank, ProgressPresenter startup_progress) {
    example(false, blank, false, false, std::move(startup_progress));
    return mode();
}
void TrackViewModel::ask(std::string title, std::string target, std::string detail, std::function<void()> accept) {
    dialog_ = {};
    dialog_.title = std::move(title);
    dialog_.target = std::move(target);
    dialog_.detail = std::move(detail);
    dialog_.accept = std::move(accept);
}

void TrackViewModel::discard_or(std::string operation, std::function<void()> accept) {
    bool dirty = false;
    app_.with_polyphonic([&](auto& s) {
        dirty = s.history.dirty() || s.sample_pending() ||
                s.track_transport.taking() || s.track_transport.pending_take();
    });
    if (!dirty) { accept(); return; }
    ask(std::move(operation), name_.empty() ? "Current project" : name_,
        "Unsaved edits and takes will be lost", std::move(accept));
    dialog_.scope_label = "Project";
}

namespace {
constexpr uint32_t grids[] = {PHRASE_BEAT, PHRASE_BEAT / 2, LAB_STEP, LAB_STEP / 2,
                              PHRASE_BEAT / 3, PHRASE_BEAT / 6, PHRASE_BEAT / 12, PHRASE_BEAT / 24};
constexpr const char* grid_names[] = {"1/4", "1/8", "1/16", "1/32", "1/4T", "1/8T", "1/16T", "1/32T"};
constexpr const char* range_units[] = {"bar", "beat", "1/32"};

std::string musical_position(uint32_t tick) {
    return std::to_string(tick / LAB_BAR + 1) + "." +
        std::to_string(tick % LAB_BAR / PHRASE_BEAT + 1) + "." +
        std::to_string(tick % PHRASE_BEAT / (LAB_STEP / 2) + 1);
}
}

void TrackViewModel::confirm_pattern(TrackId owner, const TrackPattern& pattern, PatternAction command, int value) {
    const char* title = command == PatternAction::Clear ? "Clear pattern" :
        command == PatternAction::Halve ? "Halve pattern" :
        command == PatternAction::Trim ? "Trim pattern" :
        command == PatternAction::Transpose ? "Transpose pattern" : "Quantize pattern";
    const int new_length = command == PatternAction::Halve ? (pattern.steps + 1) / 2 : value;
    std::string detail;
    if (command == PatternAction::Trim || command == PatternAction::Halve) {
        const auto end = unsigned(new_length) * LAB_STEP;
        const auto counts = pattern_counts(pattern, {end, pattern.duration()});
        const auto clipped = std::count_if(pattern.notes.begin(), pattern.notes.end(), [end](auto note) {
            return note.start < end && note.start + note.duration > end;
        });
        detail = std::to_string(counts.notes) + " notes, " + std::to_string(counts.automation) + " points removed";
        ask(title, pattern.name + " to " + std::to_string(new_length) + " steps", detail,
            [this, owner, id = pattern.id, command, new_length] {
                app_.with_polyphonic([&](auto& s) {
                    if (s.edit_track_pattern(owner, id, command, status_, {}, {}, new_length))
                        step_ = std::min(step_, new_length - 1);
                });
            });
        dialog_.range.first = clipped;
        dialog_.action = command;
        return;
    }
    if (command == PatternAction::Transpose) {
        ask(title, pattern.name + " (" + std::to_string(pattern.steps) + "st)", "",
            [this, owner, id = pattern.id] {
                const auto options = dialog_.transpose;
                app_.with_polyphonic([&](auto& s) {
                    s.edit_track_pattern(owner, id, PatternAction::Transpose, status_, {}, {}, 0, options);
                });
            });
        dialog_.action = PatternAction::Transpose;
        dialog_.track = owner;
        dialog_.pattern = pattern.id;
        dialog_.transpose = {std::clamp(value, pattern_transpose_min, pattern_transpose_max), false};
        dialog_.field = 0;
        return;
    }
    ask(title, pattern.name + " (" + std::to_string(pattern.steps) + " steps)", "",
        [this, owner, id = pattern.id, command] {
            app_.with_polyphonic([&](auto& s) {
                s.edit_track_pattern(owner, id, command, status_, dialog_.range, dialog_.quantize);
            });
        });
    dialog_.action = command;
    dialog_.track = owner;
    dialog_.pattern = pattern.id;
    dialog_.end = pattern.duration();
    dialog_.range = {0, dialog_.end, value != 2, value != 1};
}

void TrackViewModel::confirm_key(std::string_view key) {
    if (!confirming()) return;
    if (key == "esc") {
        const bool was_conflict = dialog_.learn_conflict;
        dialog_ = {};
        if (was_conflict) {
            app_.with_polyphonic([](auto& s) { s.cancel_learn_conflict(); });
            status_ = "MIDI learn cancelled";
            learn_manager_.notice = status_;
        }
        return;
    }
    if (key == "enter") {
        dialog_.finish(true);
        if (!confirming()) dialog_ = {};
        return;
    }
    const int delta = key == "n" ? 10 : key == "k" ? -10 :
        (key == "c" || key == "m" || key == "8") ? 1 :
        (key == "z" || key == "b" || key == "7") ? -1 : 0;
    const int field = key == "f" ? -1 : key == "x" ? 1 : 0;
    auto& d = dialog_;
    if (d.learn_conflict) {
        if (field || delta) d.field = d.field ? 0 : 1;
        return;
    }
    if (d.action == PatternAction::Clear) {
        if (field) d.field = wrap(d.field + field, d.step_clear ? 2 : 4);
        if (d.step_clear && key != "z" && key != "c") return;
        if (key == "g") d.unit = (d.unit + 1) % 3;
        if (!delta) return;
        if (d.field == 0) d.range.notes = !d.range.notes;
        if (d.field == 1) d.range.automation = !d.range.automation;
        if (d.remember_clear) {
            clear_notes_ = d.range.notes;
            clear_automation_ = d.range.automation;
        }
        constexpr int units[] = {LAB_BAR, PHRASE_BEAT, LAB_STEP / 2};
        if (d.field == 2) d.range.first = std::clamp<int>(int(d.range.first) + delta * units[d.unit], 0, d.range.end - LAB_STEP / 2);
        if (d.field == 3) d.range.end = std::clamp<int>(int(d.range.end) + delta * units[d.unit], d.range.first + LAB_STEP / 2, d.end);
    } else if (!d.base_values.empty() && field) {
        d.base_offset = std::clamp(d.base_offset + field, 0, std::max(0, int(d.base_values.size()) - 3));
    } else if (d.action == PatternAction::Quantize) {
        if (field) d.field = wrap(d.field + field, 5);
        if (!delta) return;
        if (d.field == 0) {
            d.grid = wrap(d.grid + delta, std::size(grids));
            d.quantize.grid = grids[d.grid];
        }
        if (d.field == 1) d.quantize.strength = std::clamp(d.quantize.strength + delta, 0, 100);
        if (d.field == 2) d.quantize.mode = static_cast<QuantizeSwing>(wrap(int(d.quantize.mode) + delta, 3));
        if (d.field == 3) {
            d.quantize.mode = QuantizeSwing::Explicit;
            d.quantize.swing = std::clamp(d.quantize.swing + delta, 50, 75);
        }
        if (d.field == 4) d.quantize.ends = !d.quantize.ends;
    } else if (d.action == PatternAction::Transpose) {
        if (field) d.field = wrap(d.field + field, 2);
        if (d.field == 0) {
            const int step = key == "k" ? 12 : key == "n" ? -12 :
                (key == "c" || key == "m" || key == "8") ? 1 :
                (key == "z" || key == "b" || key == "7") ? -1 : 0;
            if (step) d.transpose.semitones = std::clamp(d.transpose.semitones + step,
                pattern_transpose_min, pattern_transpose_max);
        } else if (delta) {
            d.transpose.drop_out_of_range = !d.transpose.drop_out_of_range;
        }
    }
}

void TrackViewModel::dialog_view(TrackView& v) const {
    const auto& d = dialog_;
    auto& modal = v.modal;
    v.confirmation = true;
    modal.kind = ModalKind::Confirm;
    modal.title = d.title;
    modal.target = d.target;
    modal.scope = d.scope_label;
    modal.loss = d.detail;
    if (!d.base_values.empty()) {
        modal.kind = ModalKind::EngineReset;
        modal.first = d.base_offset;
        modal.total = int(d.base_values.size());
        modal.hint = "F/X  " + std::to_string(d.base_offset + 1) + "/" + std::to_string(d.base_values.size());
        for (int i = 0; i < 3 && i + d.base_offset < int(d.base_values.size()); ++i)
            modal.fields[i] = d.base_values[d.base_offset + i];
    }
    if (d.action == PatternAction::Halve || d.action == PatternAction::Trim)
        modal.scope = std::to_string(d.range.first) + " surviving gates clipped";
    if (d.action == PatternAction::Clear) {
        modal.kind = ModalKind::Clear;
        modal.field = d.field;
        modal.fields[0] = std::string("Notes ") + (d.range.notes ? "On" : "Off");
        modal.fields[1] = std::string("Automation & CC ") + (d.range.automation ? "On" : "Off");
        modal.fields[2] = "Start " + musical_position(d.range.first) + " inclusive";
        modal.fields[3] = "End   " + musical_position(d.range.end) + " exclusive";
        app_.inspect_polyphonic([&](const auto& s) {
            const auto* part = s.tracks->find(d.track);
            if (const auto* pattern = part ? part->find(d.pattern) : nullptr) {
                const auto count = pattern_counts(*pattern, d.range);
                modal.loss = "Remove " + std::to_string(count.notes) + " notes, " +
                            std::to_string(count.automation) + " points";
                const int t = lab_track_find(&s.seq.project, d.track);
                if (t >= 0) modal.target = std::string(s.seq.project.tracks[t].name) + " / " + d.target;
            }
        });
        if (!d.step_clear) modal.hint = "G unit: " + std::string(range_units[d.unit]);
    } else if (d.action == PatternAction::Quantize) {
        const auto& q = d.quantize;
        modal.kind = ModalKind::Quantize;
        modal.field = d.field;
        modal.fields[0] = std::string("Grid ") + grid_names[d.grid];
        modal.fields[1] = "Strength " + std::to_string(q.strength) + "%";
        modal.fields[2] = std::string("Swing ") + (q.mode == QuantizeSwing::Track ? "Track" :
            q.mode == QuantizeSwing::Straight ? "Straight" : "Explicit");
        modal.fields[3] = "Selected swing " + std::to_string(q.swing) + "%";
        modal.fields[4] = std::string("Note ends ") + (q.ends ? "On" : "Off / keep duration");
        modal.hint = musical_position(d.range.first) + " - " + musical_position(d.range.end);
    } else if (d.action == PatternAction::Transpose) {
        const int st = d.transpose.semitones;
        modal.kind = ModalKind::Transpose;
        modal.field = d.field;
        modal.fields[0] = "Semitones  " + std::string(st > 0 ? "+" : "") + std::to_string(st) + " st";
        modal.fields[1] = std::string("Out of range  ") + (d.transpose.drop_out_of_range ? "Drop" : "Clamp 0..127");
        modal.hint = "Z/C +/-1  K/N +/-12  F/X field";
        app_.inspect_polyphonic([&](const auto& s) {
            const auto* part = s.tracks ? s.tracks->find(d.track) : nullptr;
            if (const auto* pattern = part ? part->find(d.pattern) : nullptr) {
                const auto summary = pattern_transpose_summary(*pattern, st);
                const int t = lab_track_find(&s.seq.project, d.track);
                if (t >= 0) modal.target = std::string(s.seq.project.tracks[t].name) + " / " + d.target;
                if (st == 0) {
                    modal.loss = "0 st: no change (" + std::to_string(summary.total) + " notes)";
                } else if (summary.total == 0) {
                    modal.loss = "Pattern has 0 notes";
                } else if (summary.out_of_range == 0) {
                    modal.loss = std::to_string(summary.total) + " notes (all in 0..127)";
                } else {
                    modal.loss = std::to_string(summary.total) + " notes (" +
                        std::to_string(summary.out_of_range) +
                        (d.transpose.drop_out_of_range ? " dropped)" : " clamped 0..127)");
                }
            }
        });
    } else if (d.learn_conflict) {
        modal.kind = ModalKind::LearnConflict;
        modal.field = d.field;
        modal.fields[0] = d.conflict_cross_track ? "Add to Global macro" : "Add to Track macro";
        modal.fields[1] = "Replace existing (" + std::to_string(d.conflict_others) + ")";
        modal.loss = d.field == 0
            ? (d.conflict_cross_track
                ? "Multi-track Global fan-out (" + std::to_string(d.conflict_others + 1) + " dests)"
                : "Keep " + std::to_string(d.conflict_others) + " dest(s) on this track")
            : "Removes " + std::to_string(d.conflict_others) + " mapping(s) on CH" +
              std::to_string(d.conflict_channel) + " CC" + std::to_string(d.conflict_cc);
        modal.hint = "F/X choose   Esc cancel   OK apply";
    }
}

const std::string& TrackViewModel::copy_text() { text_clipboard_ = typed_; return text_clipboard_; }
void TrackViewModel::paste_text(std::string_view text) {
    for (unsigned char c : text.empty() ? std::string_view(text_clipboard_) : text)
        if (c >= 32 && c < 127) name_key(c);
}

void TrackViewModel::select(const LabProject& p, int slot) {
    if (selected_ != p.tracks[slot].id) {
        fx_slot_ = fx_parameter_ = 0;
        fx_parameter_focus_ = false;
        fx_notice_.clear();
        close_fx_overlay();
    }
    routing_channel_ = ChannelField::Send;
    routing_card_ = routing_pad_ = 0;
    routing_cc_ = routing_out_ = false;
    routing_notice_.clear();
    if (p.tracks[slot].kind != TRACK_DRUM) routing_pads_ = false;
    if (p.tracks[slot].kind == TRACK_DRUM && play_focus_ == PlayFocus::ScaleRoot)
        play_focus_ = PlayFocus::Velocity;
    selected_ = p.tracks[slot].id;
    engine_focus_ = {};
    plugin_group_.clear();
    plugin_symbol_.clear();
    plugin_category_.reset();
    native_category_.reset();
    auto_chooser_.reset();
    plugin_page_ = plugin_cell_ = 0;
    engine_notice_.clear();
    if (page_ == Screen::Eng) second_pane_ = false;
    step_ = chain_ = parameter_ = lane_ = field_ = 0;
    pattern_bank_ = -1;
    seq_focus_ = SeqFocus::Grid;
    prop_target_ = p.tracks[slot].kind == TRACK_DRUM ? PropTarget::Velocity : PropTarget::Gate;
    range_ = {};
}
void TrackViewModel::run_with_loading(const std::string& title, const std::string& initial_status,
                                      const std::function<void(const PolyphonicSession::LoadProgress&)>& body) {
    LoadingState saved = loading_;
    loading_ = {};
    loading_.active = true;
    loading_.title = title;
    loading_.status = initial_status;
    loading_.hint = "Please wait...";
    loading_.progress = 0.05f;
    loading_.screen = body_screen();
    app_.inspect_polyphonic([&](const auto& s) {
        if (!s.tracks) return;
        const auto& settings = s.seq.project;
        const int chosen = lab_track_find(&settings, selected_);
        const int slot = chosen < 0 ? settings.order[0] : chosen;
        const int position = lab_track_position(&settings, slot) + 1;
        loading_.track_label = std::string(position < 10 ? "T-0" : "T-") + std::to_string(position) + " " + settings.tracks[slot].name;
        loading_.bpm = settings.bpm;
        loading_.playing = s.playing();
    });
    auto last_paint = std::chrono::steady_clock::now() - std::chrono::milliseconds(100);
    std::string last_status;
    auto present = [&](const std::string& status, float progress) {
        loading_.status = status;
        loading_.progress = progress;
        if (!progress_presenter_) return;
        const auto now = std::chrono::steady_clock::now();
        if (status != last_status || progress >= 0.99f || now - last_paint >= std::chrono::milliseconds(33)) {
            last_status = status;
            last_paint = now;
            progress_presenter_(status, progress);
        }
    };
    present(initial_status, 0.05f);
    struct Guard {
        LoadingState& slot;
        LoadingState restore;
        ~Guard() { slot = std::move(restore); }
    } guard{loading_, std::move(saved)};
    body(present);
}

void TrackViewModel::ensure_lv2_catalog() {
    if (instrument::lv2_catalog_ready()) return;
    run_with_loading("SCANNING LV2", "Scanning LV2...", [](const PolyphonicSession::LoadProgress& present) {
        instrument::ScopedLv2Progress scoped([&](const std::string& msg, float frac) { present(msg, frac); });
        (void)instrument::lv2_catalog();
    });
}

bool TrackViewModel::install(LabProject& settings, TrackProject p, std::string name, bool clean,
                             ProgressPresenter startup_progress) {
    std::string missing_pcm;
    for (const auto& part : p.parts) if (part.pcm) {
        for (int lane = 0; lane < PCM_PADS; ++lane) {
            const auto& pad = part.pcm->pads[lane];
            if (!pad.path.empty() && !pad.audio && missing_pcm.empty())
                missing_pcm = "MISSING pad " + std::to_string(lane + 1) + " " + pad.path;
        }
    }
    bool installed = false;
    auto before_commit = [this] {
        if (pad_job_) pad_job_->cancel->store(true);
        pending_pad_.reset();
        release_all();
        sample_stage_.reset();
    };
    if (startup_progress) {
        auto mapped = [&](const std::string& msg, float frac) {
            startup_progress(msg, 0.78f + 0.20f * std::clamp(frac, 0.0f, 1.0f));
        };
        installed = app_.install_track_project(settings, std::move(p), mapped, nullptr, before_commit);
    } else {
        const std::string title = name.empty() ? "LOADING PROJECT" : "LOADING " + name;
        run_with_loading(title, "Preparing project...", [&](const PolyphonicSession::LoadProgress& present) {
            installed = app_.install_track_project(settings, std::move(p), present, nullptr, before_commit);
        });
    }
    if (!installed) { status_ = "Cannot prepare track project"; return false; }
    select(settings, settings.order[0]);
    page_ = Screen::Seq;
    previous_screen_ = Screen::Tracks;
    overdub_ = second_pane_ = false;
    play_focus_ = PlayFocus::Keys;
    app_.with_polyphonic([this](auto& s) { s.set_dub(false); s.set_dub_length(length_); });
    pattern_bank_ = -1;
    seq_focus_ = SeqFocus::Grid;
    performance_snapshot_.reset();
    auto_lanes_.clear();
    last_control_lanes_.clear();
    mute_gestures_ = {};
    range_ = {};
    scope_ = app::Scope::None;
    step_ = chain_ = section_ = parameter_ = lane_ = field_ = 0;
    song_scroll_ = 0;
    song_header_focus_ = false;
    song_header_field_ = 0;
    song_notice_.clear();
    help_.visible = false;
    dialog_ = {};
    browser_ = Browser::None;
    close_fx_overlay();
    fx_page_ = fx_slot_ = fx_parameter_ = 0;
    routing_pads_ = false;
    fx_parameter_focus_ = false;
    fx_notice_.clear();
    active_file_.clear();
    active_file_stamp_.reset();
    active_portable_ = false;
    name_ = std::move(name);
    app_.with_polyphonic([&](auto& s) {
        s.history.reset(s, clean);
        take_serial_ = s.take_serial;
    });
    status_ = name_.empty() ? "Track project ready" : "Opened " + name_;
    std::fprintf(stderr, "Tracks %s\n", status_.c_str());
    if (!missing_pcm.empty()) status_ = missing_pcm;
    return true;
}
void TrackViewModel::example(bool dense, bool blank, bool mc101, bool sparse_long,
                             ProgressPresenter startup_progress) {
    LabProject settings{};
    TrackProject project;
    if (blank) {
        lab_project_init(&settings);
        project = track_project_blank(settings);
    } else project = track_project_example(settings, dense, sparse_long);
    if (mc101) {
        const uint8_t input[] = {63, 73, 68, 75, 72, 70, 82, 84};
        for (unsigned i = 0; i < std::size(input); ++i) project.parts[LAB_DRUM].drum_input[i] = input[i] + 1;
        const int lead = lab_track_add(&settings, ENGINE_AMY, "MC Lead", -1);
        if (lead >= 0) {
            settings.tracks[lead].channel = 3;
            project.add(lead, settings.tracks[lead]);
        }
    }
    install(settings, std::move(project), {}, true, std::move(startup_progress));
}

void TrackViewModel::mixed_example() {
    LabProject settings{};
    auto project = track_project_example(settings, false, true);
    constexpr const char* bass = "urn:50m30n3:plugins:SO-404";
    constexpr const char* piano = "urn:50m30n3:plugins:SO-kl5";
    const auto midi_patch = instrument_descriptor(ENGINE_MIDI)->patches[0].id;
    const auto setup = [&](int slot, const char* uri, int channel, int pan, int level) {
        auto& part = project.parts[slot];
        if (!project.assign(part.owner, {TrackType::Plugin, uri}, true)) return false;
        auto& track = settings.tracks[slot];
        track.engine = ENGINE_MIDI;
        track.patch = midi_patch;
        track.voices = 0;
        track.send_channel = track.channel = channel;
        track.pan = pan;
        track.level = level;
        const uint8_t cc[] = {1, 7, 10, 74};
        std::copy_n(cc, LAB_MIDI_CCS, track.send_cc);
        std::fill_n(settings.synth_base[slot], AMY_LEGACY_PARAMS, 0);
        std::fill_n(settings.synth_edits[slot], AMY_PARAMS, 0);
        settings.synth_controls[slot] = {};
        return true;
    };
    if (!setup(0, bass, 1, -15, 55)) return;
    auto& bass_part = project.parts[0];
    bass_part.plugin_controls = {{"cutoff", 0.38f, 0}};
    bass_part.patterns.front().point(0, 0, .28f);
    bass_part.patterns.front().point(32, 0, .58f);
    const int lead = lab_track_add(&settings, ENGINE_MIDI, "LV2 Piano", -1);
    if (lead < 0) return;
    project.add(lead, settings.tracks[lead]);
    if (!setup(lead, piano, 3, 34, 24)) return;
    auto& part = project.parts[lead];
    auto& pattern = part.patterns.front();
    pattern.resize(21, false);
    pattern.toggle(0, 72, 100, LAB_STEP * 2);
    pattern.toggle(7, 75, 82, LAB_STEP * 2);
    pattern.toggle(14, 79, 94, LAB_STEP * 3);
    settings.tracks[1].pan = 16;
    settings.tracks[1].level = 40;
    settings.tracks[LAB_DRUM].level = 70;
    settings.tracks[LAB_DRUM].channel = 4;
    const uint8_t input[] = {63, 73, 68, 75, 72, 70, 82, 84};
    for (unsigned i = 0; i < std::size(input); ++i) project.parts[LAB_DRUM].drum_input[i] = input[i] + 1;
    project.section_assignment(0, {part.owner, SectionMode::Pattern, part.launch});
    project.section_assignment(1, {part.owner, SectionMode::Continue});
    project.parts[1].patterns.front().toggle(900, 72, 105, LAB_STEP);
    install(settings, std::move(project), {}, true);
}

void TrackViewModel::browser_action(std::string_view key, bool discard) {
    const auto& list = instrument::lv2_instruments();
    if (list.empty()) return;
    plugin_index_ = std::clamp(plugin_index_, 0, int(list.size()) - 1);
    if (key == "capture_mode" && browser_ == Browser::Add) { new_quantized_ = !new_quantized_; return; }
    if (key == "a" || key == "d") {
        plugin_index_ = wrap(plugin_index_ + (key == "a" ? -1 : 1), list.size());
        detail_offset_ = 0;
        return;
    }
    if (key == "f") {
        const auto& plugin = list[plugin_index_];
        const auto& details = plugin.unavailable.empty() ? plugin.uri : plugin.unavailable;
        detail_offset_ = size_t(detail_offset_ + 42) < details.size() ? detail_offset_ + 42 : 0;
        return;
    }
    if (key != "enter") return;
    const auto& choice = list[plugin_index_];
    if (!choice.unavailable.empty()) { status_ = choice.unavailable; return; }
    app_.prepare_audio_transition();
    app_.with_polyphonic([&](auto& s) {
        std::string error;
        int slot = lab_track_find(&s.seq.project, selected_);
        if (browser_ == Browser::Add) {
            slot = s.add_plugin(choice.uri, error);
            if (slot < 0) { status_ = std::move(error); return; }
            s.capture_mode(s.seq.project.tracks[slot].id, 0, new_quantized_);
            s.history.describe("Add LV2 track");
        } else return;
        for (auto& held : held_)
            if (held.track == s.seq.project.tracks[slot].id) held = {};
        select(s.seq.project, slot);
        s.select_encoder_track(slot);
        if (browser_ == Browser::Add && page_ == Screen::Tracks) {
            if (tracks_filter_ != TrackFilter::All && tracks_filter_ != TrackFilter::Plugin)
                tracks_filter_ = TrackFilter::All;
        } else {
            page_ = Screen::Eng;
            second_pane_ = false;
        }
        browser_ = Browser::None;
        status_ = choice.name;
    });
}

void TrackViewModel::save(const std::string& name, std::optional<FileStamp> replace) {
    LabProject settings{};
    TrackProject project;
    uint64_t revision = 0;
    std::string failure;
    std::array<std::optional<PolyphonicSession::FxCapture>, LAB_TRACKS> effects;
    app_.with_polyphonic([&](auto& s) {
        if (s.track_transport.pending_take() || s.track_transport.taking() || s.sample_pending()) {
            failure = "Finish the take or sample load before saving";
            return;
        }
        settings = s.seq.project;
        project = *s.tracks;
        revision = s.history.token();
        for (int track = 0; track < LAB_TRACKS; ++track) {
            if (!s.capture_plugin_state(track, project.parts[track].plugin_state, failure)) return;
            effects[track] = s.fx_capture(track, 0, instrument::kTrackFxSlots);
        }
    });
    if (!failure.empty()) {
        status_ = std::move(failure);
        setup_notice_ = SetupNotice{status_, SetupNotice::Error};
        return;
    }
    for (int track = 0; track < LAB_TRACKS; ++track) {
        if (effects[track] && !effects[track]->save(failure, &project.parts[track].fx_slots)) {
            status_ = std::move(failure);
            setup_notice_ = SetupNotice{status_, SetupNotice::Error};
            return;
        }
    }
    if (!project.valid(settings)) {
        status_ = file_notice_ = "Plugin state exceeds project limits";
        setup_notice_ = SetupNotice{status_, SetupNotice::Error};
        return;
    }
    std::error_code error;
    std::filesystem::create_directories(folder_, error);
    if (error || !lab_file_name(name.c_str())) {
        status_ = file_notice_ = "Invalid save name or folder";
        setup_notice_ = SetupNotice{status_, SetupNotice::Error};
        return;
    }
    const auto path = folder_ / (name + model::kProjectExtension);
    if (replace && !file_unchanged({path, replace})) return;
    if (auto problem = track_file_save(path, settings, project, bool(replace), portable_save_)) {
        status_ = file_notice_ = problem;
        setup_notice_ = SetupNotice{status_, SetupNotice::Error};
        return;
    }
    active_file_ = path;
    active_file_stamp_ = file_stamp(path);
    name_ = name;
    app_.with_polyphonic([&](auto& s) {
        if (s.history.token() == revision) s.cache_plugin_states(project);
        s.history.mark_saved(revision);
    });
    prompt_ = Prompt::None;
    active_portable_ = portable_save_;
    status_ = file_notice_ = "Saved " + name;
    setup_notice_ = SetupNotice{status_, SetupNotice::Success};
    if (page_ == Screen::Files && file_tab_ == FileTab::Projects) refresh_files();
    std::fprintf(stderr, "Tracks %s\n", status_.c_str());
}
void TrackViewModel::name_key(int key) {
    if (key == '\t' && (prompt_ == Prompt::Synth || prompt_ == Prompt::Drum || prompt_ == Prompt::Pcm || prompt_ == Prompt::Midi)) {
        new_quantized_ = !new_quantized_;
        return;
    }
    text_cursor_ = std::min(text_cursor_, typed_.size());
    if (key == 27) {
        if (prompt_ == Prompt::Patch) patches_.accept = {};
        prompt_ = Prompt::None;
        text_cursor_ = std::string::npos;
        return;
    }
    if (key == LV_KEY_LEFT) { if (text_cursor_) --text_cursor_; return; }
    if (key == LV_KEY_RIGHT) { if (text_cursor_ < typed_.size()) ++text_cursor_; return; }
    if (key == '\b') { if (text_cursor_) typed_.erase(--text_cursor_, 1); return; }
    if (key == LV_KEY_DEL) { if (text_cursor_ < typed_.size()) typed_.erase(text_cursor_, 1); return; }
    if (prompt_ == Prompt::Bar || prompt_ == Prompt::PlayVelocity) {
        if (key == '\n') {
            int value = 0;
            for (char digit : typed_) value = value * 10 + digit - '0';
            if (prompt_ == Prompt::PlayVelocity) {
                if (value < 1 || value > 127) {
                    typed_.clear();
                    text_cursor_ = 0;
                    return;
                }
                velocity_ = value;
                accent_ = false;
                prompt_ = Prompt::None;
                return;
            }
            const int bar = value;
            app_.inspect_polyphonic([&](const auto& s) {
                const auto* part = s.tracks ? s.tracks->find(selected_) : nullptr;
                const auto* pattern = part ? part->find(part->selected) : nullptr;
                if (!pattern || bar < 1 || bar > (pattern->steps + 15) / 16) {
                    typed_.clear();
                    text_cursor_ = 0;
                    return;
                }
                step_ = (bar - 1) * 16;
                follow_ = false;
                prompt_ = Prompt::None;
                seq_focus_ = SeqFocus::Grid;
            });
        } else if (key >= '0' && key <= '9' && typed_.size() < 3)
            typed_.insert(text_cursor_++, 1, char(key));
        return;
    }
    if (prompt_ == Prompt::SeqParam) {
        if (key == '\n') {
            if (typed_.empty() && prop_target_ != PropTarget::Slide) {
                prompt_ = Prompt::None;
                return;
            }
            if (apply_seq_param_text(typed_)) {
                prompt_ = Prompt::None;
            } else {
                typed_.clear();
                text_cursor_ = 0;
            }
        } else if (key >= 32 && key < 127 && typed_.size() < 12) {
            typed_.insert(text_cursor_++, 1, char(key));
        }
        return;
    }
    if (prompt_ == Prompt::Patch) {
        if (key == '\n') {
            auto accept = std::move(patches_.accept);
            prompt_ = Prompt::None;
            if (accept) accept(typed_);
        } else if (key >= 32 && key < 127 && typed_.size() < (patches_.path_prompt ? 4095u : 48u)) {
            typed_.insert(text_cursor_++, 1, char(key));
        }
        return;
    }
    if (key != '\n') {
        if (prompt_ == Prompt::Sample) {
            status_.clear();
            if (key >= 32 && key < 127 && typed_.size() < 4095) typed_.insert(text_cursor_++, 1, char(key));
            return;
        }
        const bool file_prompt = prompt_ == Prompt::Open || prompt_ == Prompt::Save || prompt_ == Prompt::RenameFile || prompt_ == Prompt::DuplicateFile;
        if (key > 0 && key < 128 && typed_.size() < (file_prompt ? 20u : 12u) &&
            (std::isalnum(key) || key == ' ' || key == '_' || key == '-'))
            typed_.insert(text_cursor_++, 1, static_cast<char>(key));
        return;
    }
    text_cursor_ = std::string::npos;
    if (prompt_ == Prompt::Sample) {
        std::string error;
        int target_slot = -1;
        const TrackId target_owner = selected_;
        app_.with_polyphonic([&](auto& s) {
            const int slot = lab_track_find(&s.seq.project, target_owner);
            if (slot < 0) return;
            if (!s.can_load_sample(slot, error)) return;
            target_slot = slot;
        });
        if (target_slot < 0) {
            if (!error.empty()) status_ = std::move(error);
            return;
        }
        // Read and validate the WAV completely outside the audio render mutex.
        std::vector<uint8_t> bytes;
        if (!PolyphonicSession::read_sample_wav(typed_, bytes, error)) {
            status_ = std::move(error);
            return;
        }
        PolyphonicSession::SampleStage stage;
        bool begun = false;
        app_.with_polyphonic([&](auto& s) {
            const int slot = lab_track_find(&s.seq.project, target_owner);
            if (slot < 0) { error = "LV2 instrument unavailable"; return; }
            target_slot = slot;
            begun = s.begin_sample_stage(slot, typed_, std::move(bytes), stage, error);
        });
        if (!begun) {
            status_ = std::move(error);
            return;
        }
        // Prepare the staged LV2 sampler instance completely outside Pattern::mutex_.
        if (!stage.prepare(error)) {
            app_.with_polyphonic([&](auto& s) { s.abort_sample_stage(target_slot, {}); });
            status_ = std::move(error);
            return;
        }
        sample_stage_ = std::move(stage);
        prompt_ = Prompt::None;
        status_ = "Sample load queued";
        return;
    }
    if (prompt_ == Prompt::RenameFile) { rename_file(); return; }
    if (prompt_ == Prompt::DuplicateFile) { duplicate_file(); return; }
    if (prompt_ == Prompt::Open || prompt_ == Prompt::Save) {
        if (prompt_ == Prompt::Save) request_save(typed_, page_ == Screen::Files);
        else open_file(typed_);
        return;
    }
    if (prompt_ == Prompt::PadName) {
        prompt_ = Prompt::None;
        app_.with_polyphonic([&](auto& s) {
            const int slot = lab_track_find(&s.seq.project, selected_);
            if (slot < 0 || s.seq.project.tracks[slot].engine != ENGINE_PCM) return;
            auto& kit = s.tracks->parts[slot].pcm;
            const int lane = instrument_voice(&s.descriptor(slot), engine_focus_.voice);
            if (!kit || unsigned(lane) >= PCM_PADS) return;
            const auto first = typed_.find_first_not_of(' ');
            const auto name = first == typed_.npos ? std::string{} :
                typed_.substr(first, typed_.find_last_not_of(' ') - first + 1);
            if (kit->pads[lane].name == name) return;
            auto next = std::make_shared<instrument::PcmKit>(*kit);
            next->pads[lane].name = name;
            apply_pad(s, slot, lane, std::move(next));
        });
        return;
    }
    if (!track_name_valid(typed_)) { status_ = "Enter a valid name"; return; }
    app_.with_polyphonic([&](auto& s) {
        auto& p = *s.tracks;
        auto* part = p.find(selected_);
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (!part || slot < 0) return;
        const bool pattern_prompt = prompt_ == Prompt::Pattern || prompt_ == Prompt::Duplicate || prompt_ == Prompt::RenamePattern;
        if (s.sample_pending() || (pattern_prompt ? prompt_ != Prompt::Pattern && s.track_transport.protects(part->selected) :
                s.playing() || s.track_transport.taking() || s.track_transport.pending_take())) {
            status_ = "Target busy";
            return;
        }
        if (prompt_ == Prompt::Pattern || prompt_ == Prompt::Duplicate) {
            if (!p.create(selected_, typed_, 16, prompt_ == Prompt::Duplicate ? part->selected : 0)) {
                status_ = "Pattern bank full";
                return;
            }
            pattern_bank_ = -1;
            s.history.describe(prompt_ == Prompt::Duplicate ? "Duplicate pattern" : "Create pattern");
            step_ = 0;
        } else if (prompt_ == Prompt::RenamePattern) {
            p.rename(selected_, part->selected, typed_);
            s.history.describe("Rename pattern");
        } else if (prompt_ == Prompt::RenameTrack) {
            s.rename_track(selected_, typed_);
            s.history.describe("Rename track");
        } else if (prompt_ == Prompt::RenameSection) {
            if (section_ < 0 || section_ >= int(p.sections.size())) {
                status_ = "No section selected";
                return;
            }
            p.sections[section_].name = typed_;
            s.history.describe("Rename song section");
            song_notice_.clear();
        } else if (prompt_ == Prompt::Audio) {
            const int added = s.add_audio_track(typed_.c_str());
            if (added < 0) { status_ = "Track limit reached"; return; }
            s.history.describe("Create audio track");
            select(s.seq.project, added);
            s.select_encoder_track(added);
            audio_eng_focus_ = 0;
            audio_eng_notice_.clear();
            if (page_ == Screen::Tracks) {
                if (tracks_filter_ != TrackFilter::All && tracks_filter_ != TrackFilter::Audio)
                    tracks_filter_ = TrackFilter::All;
                tracks_notice_ = "Added audio track";
            } else {
                show(Screen::Eng);
            }
        } else {
            const EngineId engine = prompt_ == Prompt::Pcm ? ENGINE_PCM :
                prompt_ == Prompt::Drum ? ENGINE_6W6 : prompt_ == Prompt::Midi ? ENGINE_MIDI : ENGINE_AMY;
            const int added = s.add_track(engine, typed_.c_str());
            if (added < 0) { status_ = "Track or instrument budget exceeded"; return; }
            s.capture_mode(s.seq.project.tracks[added].id, 0, new_quantized_);
            s.history.describe("Create track");
            select(s.seq.project, added);
            s.select_encoder_track(added);
            if (page_ == Screen::Tracks) {
                const auto added_type = s.tracks->parts[added].engine.type;
                const bool matches = tracks_filter_ == TrackFilter::All ||
                    (tracks_filter_ == TrackFilter::Drums && added_type == TrackType::Drums) ||
                    (tracks_filter_ == TrackFilter::Synth && added_type == TrackType::Synth) ||
                    (tracks_filter_ == TrackFilter::Midi && added_type == TrackType::Midi) ||
                    (tracks_filter_ == TrackFilter::Audio && added_type == TrackType::Audio);
                if (!matches) tracks_filter_ = TrackFilter::All;
                tracks_notice_ = "Added track";
            } else {
                show(Screen::Eng);
            }
        }
        ++s.seq.revision;
        prompt_ = Prompt::None;
    });
}

void TrackViewModel::action(std::string_view key, bool shift) {
    if (pad_job_ && (key == "esc" || key == "escape" || key == "undo" || key == "redo")) {
        pending_pad_.reset();
        pad_job_->cancel->store(true);
        if (key == "esc" || key == "escape") { engine_notice_ = "Cancelled"; return; }
    }
    if (confirming()) return;
    const bool monitor_take = midi_monitor_.visible && key == "take";
    if (key == "help") { toggle_help(); return; }
    if (help_.visible) return;
    if (!monitor_take && browsing() && !((browser_ == Browser::LearnManager || browser_ == Browser::I2cDevices || browser_ == Browser::PatchManager) && (key == "undo" || key == "redo" || key == "save"))) {
        browser_action(key, false);
        return;
    }
    if (key == "files") { show(Screen::Files); return; }
    if (key == "automation") { show(Screen::Auto); return; }
    if (key == "sequencer") { show(Screen::Seq); return; }
    if (key == "controls") { show(Screen::RouteFx); return; }
    if (key == "mixer") { show(Screen::Mixer); return; }
    if (key == "patterns") { show(Screen::Pat); return; }
    if (key == "song") { show(Screen::Song); return; }
    if (key == "save") {
        portable_save_ = active_portable_;
        if (name_.empty()) save_prompt(); else request_save(name_, false);
        return;
    }
    if (key == "play") { app_.toggle_playback(); return; }
    if (page_ == Screen::Files) {
        if (key == "3") { load_file(); return; }
        if (key == "1" || key == "2") { save_prompt(key == "1"); return; }
        if (key == "v") { discard_or("Open mixed example", [this] { mixed_example(); }); return; }
        if (key == "g" || key == "t" || key == "d" || key == "n" || key == "i" || key == "l") {
            discard_or("Replace project", [this, key = key.front()] { example(key == 'd', key == 'n', key == 'i', key == 'l'); });
            return;
        }
    }
    if (key == "enter" && page_ == Screen::Song) {
        if (!app_.start_polyphonic_entry(section_)) status_ = "Stop and enable Song mode";
        return;
    }
    if (page_ == Screen::Seq && (key == "3" || key == "4")) {
        change_octave(key == "3" ? -1 : 1);
        return;
    }
    app_.with_polyphonic([&](auto& s) {
        auto& settings = s.seq.project;
        auto& p = *s.tracks;
        int slot = lab_track_find(&settings, selected_);
        if (slot < 0) { slot = settings.order[0]; select(settings, slot); }
        if (key == "undo" || key == "redo") {
            if (s.history.restore(s, key == "redo", status_) && !s.playing()) {
                const int restored = lab_track_find(&s.seq.project, selected_);
                const int next = restored < 0 ? s.seq.project.order[0] : restored;
                const bool keep_pad = page_ == Screen::Eng && restored >= 0 &&
                    s.seq.project.tracks[restored].engine == ENGINE_PCM;
                const auto focus = engine_focus_;
                select(s.seq.project, next);
                if (keep_pad) engine_focus_ = focus;
                s.select_encoder_track(next);
                section_ = s.tracks->sections.empty() ? 0 : std::clamp(section_, 0, int(s.tracks->sections.size()) - 1);
                song_scroll_ = std::clamp(song_scroll_, 0, std::max(0, int(s.tracks->sections.size()) - SongView::kVisibleRows));
                fx_parameter_ = 0;
            }
            if (page_ == Screen::RouteFx) fx_notice_ = status_;
            if (browser_ == Browser::LearnManager) learn_manager_.notice = status_;
            if (browser_ == Browser::PatchManager) patches_.notice = status_;
            return;
        }
        const bool selection = page_ == Screen::Seq || page_ == Screen::Mixer || page_ == Screen::Tracks;
        const bool configuration = page_ == Screen::Eng || page_ == Screen::RouteFx;
        if (key == "copy") {
            if (selection || configuration || page_ == Screen::Pat)
                typed_clipboard_.copy(s, slot, selection ? ClipboardKind::Track :
                    configuration ? ClipboardKind::Configuration : ClipboardKind::Pattern, status_);
            else status_ = "Copy from Steps, Patterns or track settings";
            return;
        }
        if (key == "paste") {
            const bool pattern_clip = typed_clipboard_.kind() == ClipboardKind::Pattern;
            if (typed_clipboard_.kind() != ClipboardKind::Empty &&
                !(pattern_clip ? page_ == Screen::Pat : selection)) {
                status_ = pattern_clip ? "Paste Pattern on Patterns" : "Paste Track or Configuration on Steps";
                return;
            }
            TrackId pasted = 0;
            if (typed_clipboard_.paste(s, slot, pasted, status_)) {
                s.history.describe(status_);
                select(s.seq.project, lab_track_find(&s.seq.project, pasted));
            }
            return;
        }
        auto& track = settings.tracks[slot];
        auto& part = p.parts[slot];
        s.select_encoder_track(slot);
        if (key == "write_automation") { s.set_write(!s.writing()); status_ = s.parameter_status(); return; }
        if (key == "resume_automation") { s.resume_automation(); status_ = s.parameter_status(); return; }
        auto& pattern = *part.find(part.selected);
        if (key == "audition_at") {
            if (s.start_track_at(slot, pattern.id, step_))
                status_ = "Audition from step " + std::to_string(step_ + 1);
            else status_ = "Stop in Pattern mode with MIDI sync off";
            return;
        }
        const int delta = key == "8" ? 1 : key == "7" ? -1 : 0;
        const int direction = key == "d" ? 1 : key == "a" ? -1 : 0;
        auto dirty = [&] { ++s.seq.revision; };
        auto receive = [&] {
            for (int i = 1; i <= 16; ++i) {
                const int channel = wrap(track.channel - 1 + i * delta, 16) + 1;
                if (std::none_of(std::begin(settings.tracks), std::end(settings.tracks), [&](const auto& other) {
                    return other.id && other.id != track.id && other.channel == channel;
                })) { s.change_channel(slot, channel); break; }
            }
        };
        auto prompt = [&](Prompt next, std::string name = {}) {
            prompt_ = next;
            typed_ = std::move(name);
            if (next == Prompt::Synth || next == Prompt::Drum || next == Prompt::Pcm || next == Prompt::Midi) new_quantized_ = false;
        };
        const bool editing = !s.playing() && !s.track_transport.taking() &&
                             !s.track_transport.pending_take() && !s.sample_pending();
        const bool pattern_editing = !s.sample_pending() && !s.track_transport.protects(pattern.id);
        const auto refresh_pattern = [&](bool notes = true) {
            if (s.playing() && s.track_transport.cursor(slot).active == pattern.id)
                s.track_transport.refresh(p, settings, slot, notes);
        };
        const auto destructive = [&](std::string title, std::string target, std::string detail) {
            if (confirmed_) return true;
            ask(std::move(title), std::move(target), std::move(detail),
                [this, key = std::string(key), shift] {
                    confirmed_ = true;
                    action(key, shift);
                    confirmed_ = false;
                });
            dialog_.scope_label = page_name(page_);
            return false;
        };
        const std::string category = page_name(page_);
        const std::string gesture = delta ? category + "/" + std::to_string(track.id) + "/" +
            std::to_string(pattern.id) + "/" + std::to_string(step_) + "/" + std::to_string(field_) +
            "/" + std::to_string(parameter_) + "/" + std::to_string(chain_) + "/" + std::to_string(section_) : "";
        s.history.describe(delta ? "Adjust " + category : "Edit " + category, gesture);
        if (key == "capture_mode") {
            const auto id = page_ == Screen::Pat && !shift ? pattern.id : 0;
            if (s.capture_mode(selected_, id, !(id ? pattern.quantized : part.quantized)))
                status_ = (id ? pattern.quantized : part.quantized) ? "Quantized capture" : "Unquantized capture";
            return;
        }
        if (key == "swing_down" || key == "swing_up") {
            const int old = track.swing ? track.swing : settings.swing;
            const int next = lab_clamp(old + (key == "swing_up" ? 1 : -1), 50, 75);
            if (next != old) { track.swing = next; s.history.describe("Track swing", "swing"); dirty(); }
            status_ = "Swing " + std::to_string(next) + "%";
            return;
        }
        if (key == "next_track" || key == "prev_track" || key == "next_bank" || key == "prev_bank" ||
            key == "1" || key == "2" || key == "6") {
            int position = lab_track_position(&settings, slot);
            if (key == "next_track" || key == "prev_track")
                position = wrap(position + (key == "next_track" ? 1 : -1), settings.track_count);
            else if (key == "next_bank" || key == "prev_bank") {
                const int bank = std::clamp(position / 8 + (key == "next_bank" ? 1 : -1), 0,
                                            (settings.track_count - 1) / 8);
                if (bank == position / 8) return;
                position = std::min(bank * 8 + position % 8, int(settings.track_count) - 1);
            } else position = key == "1" ? 0 : key == "2" ? 1 : 2;
            if (position < settings.track_count) {
                const int target = settings.order[position];
                select(settings, target);
                s.select_encoder_track(target);
            }
            return;
        }
        if (key == "tempo_up" || key == "tempo_down") {
            lab_tempo(&s.seq, lab_clamp(settings.bpm + (key == "tempo_up" ? 1 : -1) * (shift ? 10 : 1), 40, 240));
            return;
        }
        if (key == "take") {
            if (p.song && !s.track_transport.taking()) { status_ = "Use Pattern mode for a replacement take"; return; }
            if (!s.track_transport.taking() && !s.track_transport.pending_take() &&
                (!pattern.notes.empty() || !pattern.points.empty())) {
                const auto owner = track.id;
                const auto id = pattern.id;
                ask("Record replacement take", std::string(track.name) + " / " + pattern.name,
                    std::to_string(pattern.notes.size()) + " notes and " +
                    std::to_string(pattern.points.size()) + " automation points",
                    [this, owner, id] {
                        app_.with_polyphonic([&](auto& session) { arm_take(session, owner, id); });
                    });
                dialog_.scope_label = "Entire pattern";
            } else {
                arm_take(s, track.id, part.selected);
            }
            return;
        }
        if (key == "9") { s.panic(); return; }
        if (key == "mute" || key == "solo") {
            if (key == "mute") track.mute ^= 1; else track.solo ^= 1;
            for (int t = 0; t < LAB_TRACKS; ++t)
                if (!lab_sequence_audible(&settings, t)) s.track_transport.silence(p, t);
            dirty();
            return;
        }
        if (page_ == Screen::Seq || page_ == Screen::Auto) {
            if (direction || key == "s" || key == "home" || key == "end" || key == "jump_back" || key == "jump_forward") {
                const int page_steps = (page_ == Screen::Seq && part.engine.type != TrackType::Drums &&
                                        part.voice == VoiceMode::Poly) ? poly_zoom_steps(poly_zoom_) : 16;
                if (key == "s" && (shift ? step_ < page_steps : step_ / page_steps >= (pattern.steps - 1) / page_steps)) return;
                const int move = key == "s" ? (shift ? -page_steps : page_steps) : key == "jump_back" ? -128 :
                    key == "jump_forward" ? 128 : key == "home" ? -track_steps_max : key == "end" ? track_steps_max : direction;
                step_ = lab_clamp(step_ + move, 0, pattern.steps - 1);
                return;
            }
            if (page_ == Screen::Seq) {
                if (key == "f") { field_ = (field_ + 1) % 2; return; }
                if (delta) {
                    if (field_) {
                        length_ = lab_clamp(length_ + delta * LAB_STEP / 4, LAB_STEP / 4, LAB_BAR);
                        s.set_dub_length(length_);
                    }
                    else velocity_ = lab_clamp(velocity_ + delta * 4, 1, 127);
                    return;
                }
                if (key == "h") {
                    clipboard_.clear();
                    const unsigned first = unsigned(step_ / 16) * LAB_BAR;
                    for (auto n : pattern.notes) if (n.start >= first && n.start < first + LAB_BAR) {
                        n.start -= first;
                        clipboard_.push_back(n);
                    }
                    status_ = "Copied bar";
                    return;
                }
                if (!pattern_editing) { status_ = "Pattern busy"; return; }
                if (key == "j") {
                    const unsigned first = unsigned(step_ / 16) * LAB_BAR;
                    const auto count = pattern_counts(pattern, {first, first + LAB_BAR, true, false});
                    if (count.notes && !destructive("Replace bar", pattern.name + " bar " + std::to_string(step_ / 16 + 1),
                        std::to_string(count.notes) + " notes replaced")) return;
                    auto candidate = pattern;
                    if (candidate.paste_bar(step_ / 16, clipboard_) &&
                        candidate.notes.size() <= p.content_room() + pattern.notes.size()) { pattern = std::move(candidate); refresh_pattern(); dirty(); }
                    else status_ = "Paste exceeds note capacity";
                } else if (key == "rotate_back" || key == "rotate_forward") {
                    pattern.rotate(key == "rotate_back" ? -1 : 1); refresh_pattern(); dirty();
                }
            } else {
                const int address = auto_address(s, slot);
                if (address < 0) return;
                const bool cc = track_cc_parameter(address);
                const int index = cc ? address - track_cc_base : s.control_index(slot, address);
                if (!pattern_editing) { status_ = "Pattern busy"; return; }
                if (key == "enter" || key == "h" || key == "backspace" || delta) {
                    float value = cc ? 0 : s.control_base(slot, index);
                    uint32_t tick = unsigned(step_) * LAB_STEP;
                    bool exists = false;
                    for (auto point : pattern.points)
                        if (point.tick / LAB_STEP == unsigned(step_) && point.parameter == address && point.tick >= tick) {
                            tick = point.tick;
                            value = point.value;
                            exists = true;
                        }
                    const bool remove = key == "backspace" || (key == "enter" && exists);
                    if (key == "backspace" && exists && !destructive("Delete automation point",
                        cc ? "CC" + std::to_string(index) : s.control_name(slot, index),
                        pattern.name + " step " + std::to_string(step_ + 1))) return;
                    const int amount = delta * (shift ? 10 : 1);
                    if (amount) value = cc ? std::clamp(value + amount, 0.f, 127.f) :
                        s.control_adjust(slot, index, value, amount);
                    const auto replacement = remove ? std::nullopt : std::optional<float>(value);
                    s.history.describe(remove ? "Delete automation point" : "Edit automation",
                        amount ? gesture + "/" + std::to_string(address) : "");
                    if (!cc) {
                        if (!s.pattern_control(slot, pattern.id, step_, index, replacement))
                            status_ = "Point unchanged or capacity reached";
                    } else if ((!remove && !exists && !p.content_room()) || !pattern.point_at(tick, address, replacement))
                        status_ = "Point unchanged or capacity reached";
                    else { refresh_pattern(); dirty(); }
                }
            }
            return;
        }
        if (page_ == Screen::Pat && !second_pane_) {
            if (key == "clear" || key == "clear_notes" || key == "clear_automation" || key == "quantize") {
                confirm_pattern(selected_, pattern, key == "quantize" ? PatternAction::Quantize : PatternAction::Clear,
                                key == "clear_notes" ? 1 : key == "clear_automation" ? 2 : 0);
                return;
            }
            if (key == "double") { s.edit_track_pattern(selected_, pattern.id, PatternAction::Double, status_); return; }
            if (key == "halve") { confirm_pattern(selected_, pattern, PatternAction::Halve); return; }
            if (direction || key == "pattern_up" || key == "pattern_down") {
                const auto pos = std::find_if(part.patterns.begin(), part.patterns.end(), [&](const auto& v) { return v.id == part.selected; });
                const int amount = direction ? direction : key == "pattern_up" ? -4 : 4;
                const int next = wrap(int(pos - part.patterns.begin()) + amount, part.patterns.size());
                part.selected = part.patterns[next].id;
                pattern_bank_ = next / 8;
                step_ = 0;
                return;
            }
            if (key == "enter" || key == "x") {
                if (s.playing()) {
                    if (!s.track_transport.queue(p, slot, key == "enter" ? part.selected : 0)) status_ = "No active pattern";
                } else if (key == "enter" && (part.launch != part.selected || part.use_chain)) {
                    part.launch = part.selected;
                    part.use_chain = false;
                    s.history.describe("Change launch pattern");
                    dirty();
                }
                return;
            }
            if (key == "n" && !s.sample_pending()) prompt(Prompt::Pattern);
            else if (key == "j" && pattern_editing) prompt(Prompt::Duplicate);
            else if (key == "r" && pattern_editing) prompt(Prompt::RenamePattern, pattern.name);

            else if (key == "k" || key == "l") {
                if (editing && p.move(selected_, pattern.id, key == "k" ? -1 : 1)) { pattern_bank_ = -1; dirty(); }
            } else if (key == "backspace") {
                if (!editing) { status_ = "Stop before deleting a pattern"; return; }
                if (part.patterns.size() < 2) { status_ = "Keep at least one pattern"; return; }
                if (!destructive("Delete pattern", pattern.name,
                    std::to_string(pattern.notes.size()) + " notes, " + std::to_string(pattern.points.size()) +
                    " points and references lost")) return;
                if (p.remove(selected_, pattern.id)) { step_ = 0; s.history.describe("Delete pattern"); dirty(); }
            } else if (delta || key == "b") {
                if (!pattern_editing) { status_ = "Pattern busy"; return; }
                const int size = key == "b" ? step_ + 1 : lab_clamp(pattern.steps + delta * (shift ? 16 : 1), 1, track_steps_max);
                if (key == "b" && size < pattern.steps) { confirm_pattern(selected_, pattern, PatternAction::Trim, size); return; }
                if (size == pattern.steps) return;
                if (pattern.resize(size, false)) { step_ = std::min(step_, size - 1); refresh_pattern(); dirty(); }
                else status_ = "Trim would remove notes or points";
            }
            return;
        }
        if (page_ == Screen::Pat && second_pane_) {
            if (!part.chain.empty() && direction) chain_ = wrap(chain_ + direction, part.chain.size());
            if (direction) return;
            if (!editing) { status_ = "Stop before editing chains"; return; }
            chain_ = std::min(chain_, std::max(0, int(part.chain.size()) - 1));
            if (key == "h") {
                if (p.chain_entry(selected_, part.chain.size(), {part.selected, 1})) { chain_ = part.chain.size() - 1; dirty(); }
                return;
            }
            if (part.chain.empty()) { status_ = "H adds the selected pattern"; return; }
            auto& entry = part.chain[chain_];
            if (delta) { entry.repeats = lab_clamp(entry.repeats + delta, 1, LAB_REPEATS); dirty(); }
            else if (key == "g" && entry.pattern != part.selected) {
                if (!destructive("Replace chain reference", "Entry " + std::to_string(chain_ + 1),
                    part.find(entry.pattern)->name + " becomes " + pattern.name)) return;
                entry.pattern = part.selected;
                s.history.describe("Replace chain reference");
                dirty();
            }
            else if (key == "enter") { part.use_chain = !part.use_chain; dirty(); }
            else if (key == "k" || key == "l") {
                const int next = chain_ + (key == "k" ? -1 : 1);
                if (next >= 0 && next < int(part.chain.size())) { std::swap(entry, part.chain[next]); chain_ = next; dirty(); }
            } else if (key == "backspace") {
                if (part.chain.size() == 1 && std::any_of(p.sections.begin(), p.sections.end(), [&](const auto& section) {
                    return std::any_of(section.assignments.begin(), section.assignments.end(), [&](auto a) {
                        return a.track == selected_ && a.mode == SectionMode::Chain;
                    });
                })) { status_ = "Song still uses this chain"; return; }
                if (!destructive("Delete chain entry", part.find(entry.pattern)->name,
                    "Removes this entry and its repeats")) return;
                s.history.describe("Delete chain entry");
                part.chain.erase(part.chain.begin() + chain_);
                chain_ = std::max(0, chain_ - 1);
                if (part.chain.empty()) part.use_chain = false;
                dirty();
            }
            return;
        }
        if (!editing && page_ != Screen::RouteFx && page_ != Screen::Mixer) {
            status_ = "Stop before editing settings"; return;
        }
        if (page_ == Screen::Song) {
            if (key == "p") { p.song = !p.song; dirty(); }
            else if (key == "y") { p.loop = !p.loop; dirty(); }
            else if (key == "h" && p.sections.size() < LAB_ENTRIES) {
                p.sections.push_back({"Section " + std::to_string(p.sections.size() + 1), 64, 1, {}});
                section_ = p.sections.size() - 1;
                dirty();
            } else if (!p.sections.empty()) {
                if (direction) section_ = wrap(section_ + direction, p.sections.size());
                auto& section = p.sections[section_];
                if (key == "f") field_ = !field_;
                if (delta) {
                    if (field_) section.repeats = lab_clamp(section.repeats + delta, 1, LAB_REPEATS);
                    else section.steps = lab_clamp(section.steps + delta * (shift ? 16 : 1), 1, track_steps_max);
                    dirty();
                }
                if (key == "g") {
                    auto mode = SectionMode::Stop;
                    for (const auto& a : section.assignments) if (a.track == selected_) mode = a.mode;
                    mode = static_cast<SectionMode>((int(mode) + 1) % 4);
                    if (mode == SectionMode::Chain && part.chain.empty()) mode = SectionMode::Continue;
                    if (p.section_assignment(section_, {selected_, mode, part.selected})) dirty();
                }
                if (key == "b") {
                    const auto assigned = std::find_if(section.assignments.begin(), section.assignments.end(),
                        [&](auto a) { return a.track == selected_; });
                    if (assigned != section.assignments.end()) {
                        if (assigned->mode == SectionMode::Pattern && assigned->pattern == part.selected) return;
                        if (assigned->mode != SectionMode::Stop && !destructive("Replace section assignment",
                            section.name + " / " + track.name, "Restart " + pattern.name + " in this section")) return;
                    }
                    if (p.section_assignment(section_, {selected_, SectionMode::Pattern, part.selected})) {
                        s.history.describe("Assign section pattern");
                        dirty();
                    }
                }
                if (key == "backspace") {
                    if (!destructive("Delete song section", section.name,
                        std::to_string(section.assignments.size()) + " track assignments removed")) return;
                    s.history.describe("Delete song section");
                    p.sections.erase(p.sections.begin() + section_);
                    section_ = std::max(0, section_ - 1);
                    dirty();
                }
            }
            return;
        }
        if (page_ == Screen::RouteFx && !second_pane_) {
            const auto count = s.control_count(slot);
            if (!count) return;
            if (direction) {
                for (unsigned i = 0; i < count; ++i) {
                    parameter_ = wrap(parameter_ + direction, count);
                    if (s.control_available(slot, parameter_)) break;
                }
            }
            if (key == "k" || key == "l") {
                s.change_bank(slot, key == "l" ? 1 : -1);
                parameter_ = s.is_plugin(slot) ? int(s.bank(slot) * LAB_ENCODERS) :
                    std::max(0, lab_encoder_parameter(&settings, slot, 0));
                parameter_ = std::min(parameter_, int(count) - 1);
            }
            if (!s.control_available(slot, parameter_)) return;
            if (key == "h") s.learn_cc(slot, parameter_);
            if (key == "backspace" && s.control_cc(slot, parameter_) &&
                destructive("Clear CC binding", s.control_name(slot, parameter_), "MIDI learn assignment removed"))
                s.clear_cc(slot, parameter_);
            if (key == "r" && destructive("Reset control base", s.control_name(slot, parameter_), "Stored control base replaced"))
                s.reset_parameters(slot, parameter_);
            if (delta) s.set_control(slot, parameter_, s.control_adjust(slot, parameter_,
                s.control_value(slot, parameter_), delta * (shift ? 10 : 1)));
            return;
        }
        if (page_ == Screen::Mixer) {
            if (key == "f") field_ = (field_ + 1) % 3;
            if (delta && field_ == 0) lab_level(&s.seq, slot, lab_clamp(track.level + delta * 5, 0, 100));
            if (delta && field_ == 1) { track.pan = lab_clamp(track.pan + delta * 5, -50, 50); dirty(); }
            if (delta && field_ == 2) {
                track.swing = lab_clamp((track.swing ? track.swing : settings.swing) + delta, 50, 75);
                lab_swing(&s.seq);
                dirty();
            }
            return;
        }
        if (page_ != Screen::Eng && page_ != Screen::Tracks && page_ != Screen::RouteFx) return;
        if (key == "p") {
            if (!editing || s.track_transport.pending_take()) { status_ = "Stop before changing instruments"; return; }
            browser_ = Browser::Add;
            new_quantized_ = false;
            detail_offset_ = 0;
            return;
        }
        if (s.is_plugin(slot) && key == "u") {
            const auto* plugin = instrument::lv2_plugin(part.engine.plugin_uri);
            if (plugin && !plugin->file_property.empty()) prompt(Prompt::Sample);
            else status_ = "This instrument has no file input";
            return;
        }
        if (s.is_plugin(slot) && key == "z") {
            std::string error;
            if (!destructive("Reset LV2 state", track.name, "Stored plugin state and control bases reset")) return;
            s.history.describe("Reset LV2 state");
            status_ = s.reset_plugin_state(slot, error) ? "LV2 state reset or recovered" : error;
            return;
        }
        if (key == "n") prompt(Prompt::Synth);
        else if (key == "d") prompt(Prompt::Drum);
        else if (key == "m") prompt(Prompt::Midi);
        else if (key == "r") prompt(Prompt::RenameTrack, track.name);
        else if (key == "k" || key == "l") { s.move_track(selected_, key == "k" ? -1 : 1); }
        else if (key == "backspace") {
            const int position = lab_track_position(&settings, slot);
            if (!destructive("Delete track", track.name, std::to_string(part.patterns.size()) +
                " patterns, routing and references lost")) return;
            if (s.delete_track(slot)) {
                s.history.describe("Delete track");
                const int next = settings.order[std::min(position, int(settings.track_count) - 1)];
                select(settings, next);
                show(Screen::Tracks);
            }
        } else if (key == "v" && track.kind != TRACK_DRUM) {
            s.set_voice_mode(selected_, part.voice == VoiceMode::Mono ? VoiceMode::Poly : VoiceMode::Mono);
        } else if (key == "x") {
            const auto next = part.engine.type == TrackType::Synth ? ENGINE_6W6 :
                    part.engine.type == TrackType::Drums ? ENGINE_MIDI : ENGINE_AMY;
            if (s.is_plugin(slot) && !destructive("Replace track instrument", track.name,
                "LV2 state and incompatible automation removed")) return;
            if (s.change_track_type(slot, next, confirmed_)) {
                field_ = 0;
                status_ = "Track type changed";
            } else {
                if (!confirmed_) destructive("Replace track instrument", track.name, "Incompatible notes or points removed");
                else status_ = "Track type change unavailable";
            }
        } else if (key == "f" || key == "previous_field") field_ = wrap(field_ + (key == "f" ? 1 : -1), s.is_plugin(slot) ? 1 : 5);
        else if (delta) {
            if (s.is_plugin(slot) || field_ == 0) receive();
            else if (field_ == 1) lab_level(&s.seq, slot, lab_clamp(track.level + delta * 5, 0, 100));
            else if (field_ == 2) { track.pan = lab_clamp(track.pan + delta * 5, -50, 50); dirty(); }
            else if (track.engine == ENGINE_AMY && field_ == 3) {
                if (!lab_change_voices(&s.seq, slot, lab_clamp(delta > 0 ? track.voices * 2 : track.voices / 2, 1, 8)))
                    status_ = "Voice or oscillator budget exceeded";
            } else if (track.kind == TRACK_DRUM && field_ == 4) {
                const auto kit = drum_engine(wrap(drum_index(track.engine) + delta, DRUM_KITS));
                if (!s.change_track_type(slot, kit, confirmed_)) {
                    if (!confirmed_) destructive("Replace drum kit", track.name, "Incompatible notes or points removed");
                    else status_ = "Kit change unavailable";
                }
            } else if (track.engine == ENGINE_AMY && field_ == 4) {
                const auto& d = s.descriptor(slot);
                const auto* patch = std::find_if(d.patches, d.patches + d.patch_count, [&](auto v) { return v.id == track.patch; });
                const int next = d.patches[wrap(int(patch - d.patches) + delta, d.patch_count)].id;
                if (!s.change_track_patch(slot, next, confirmed_)) {
                    if (!confirmed_) destructive("Replace synth patch", track.name, "Incompatible automation may be removed");
                    else status_ = "Patch or voice budget exceeded";
                }
            }
        }
    });
}

void TrackViewModel::arm_take(PolyphonicSession& session, TrackId owner, PatternId id) {
    const int slot = lab_track_find(&session.seq.project, owner);
    if (slot < 0 || !session.tracks->parts[slot].find(id)) { status_ = "Pattern no longer exists"; return; }
    if (session.arm_track_take(slot, id, count_in_bars_ * unsigned(LAB_BAR))) {
        status_ = session.track_transport.taking() ?
            (count_in_bars_ ? "TAKE armed with count-in" : "TAKE armed") : "Take cancelled";
    }
}

bool TrackViewModel::shift_step_entry_ready() const {
    if (help_.visible || browsing() || confirming() || naming() ||
        tools_chooser_ || copy_settings_dialog_ || scale_picker_ ||
        file_picker_ || midi_import_ || midi_monitor_.visible || about_open_)
        return false;
    return body_screen() == Screen::Seq && page_ != Screen::Play;
}

void TrackViewModel::set_shift_active(bool active) {
    shift_active_ = active;
    const TrackId step_track = (active && shift_step_entry_ready()) ? selected_ : TrackId{0};
    app_.with_polyphonic([step_track](auto& s) {
        s.set_shift_step_entry(step_track);
    });
}

void TrackViewModel::enter_step_note(PolyphonicSession& s, int slot, int pitch, int velocity, bool from_midi) {
    if (!s.tracks || slot < 0 || pitch < 0 || pitch > 127) return;
    auto& part = s.tracks->parts[slot];
    if (part.engine.type == TrackType::Audio) return;
    auto& pattern = *part.find(part.selected);
    const bool transport = s.playing();
    const auto& cursor = s.track_transport.cursor(slot);
    const bool active = cursor.active == pattern.id;
    const bool live_dub = transport && overdub_ && active;
    if (live_dub || s.sample_pending() || s.track_transport.protects(pattern.id)) return;
    if (!s.tracks->content_room()) { status_ = "Project content capacity reached"; return; }
    const auto& d = s.descriptor(slot);
    if (d.kind == TRACK_DRUM && d.voice_count) {
        for (unsigned i = 0; i < d.voice_count; ++i) {
            if (d.voices[i].note == pitch) { lane_ = int(i); break; }
        }
    }
    // Shift/MIDI step entry always uses the actual played pitch (never sticky pitch);
    // MIDI entry also preserves the actual incoming velocity.
    cursor_pitch_ = pitch;
    last_shift_pitch_ = pitch;
    last_shift_track_ = selected_;
    const bool sticky_on = sticky_params_ != StickyParamsMode::Off;
    const int note_vel = from_midi
        ? std::clamp(velocity, 1, 127)
        : (sticky_on ? velocity : (accent_ ? 118 : kDefaultVelocity));
    const int duration = (d.kind == TRACK_DRUM && !part.pcm_active) ? 1 : (sticky_on ? length_ : kDefaultGate);
    const bool existed = std::any_of(pattern.notes.begin(), pattern.notes.end(), [&](const auto& n) {
        return n.start / LAB_STEP == unsigned(step_) && n.pitch == pitch;
    });
    if (!pattern.toggle(step_, pitch, note_vel, duration)) {
        status_ = "Note capacity reached";
        return;
    }
    if (!existed && sticky_on && (micro_ > 0 || probability_ != 100)) {
        const auto it = std::find_if(pattern.notes.begin(), pattern.notes.end(), [&](const auto& n) {
            return n.start / LAB_STEP == unsigned(step_) && n.pitch == pitch;
        });
        if (it != pattern.notes.end()) {
            const uint32_t first = unsigned(step_) * LAB_STEP;
            const uint32_t room = pattern.duration() > first + it->duration ? pattern.duration() - first - it->duration : 0;
            const uint32_t clamped_micro = std::min<uint32_t>(unsigned(std::max(0, micro_)), std::min<uint32_t>(room, LAB_STEP - 1));
            it->start = first + clamped_micro;
            it->probability = uint8_t(std::clamp(probability_, 0, 100));
            pattern.prepare();
        }
    }
    s.history.describe("Edit notes");
    ++s.seq.revision;
    if (transport && active) s.track_transport.refresh(*s.tracks, s.seq.project, slot);
    if (!chord_stack_) {
        const bool gate_follow = app_.external_settings().seq.step_entry_mode == StepEntryMode::Gate;
        const int advance = gate_follow
            ? std::max(1, int((uint32_t(duration) + LAB_STEP - 1) / LAB_STEP))
            : 1;
        step_ = std::min(step_ + advance, pattern.steps - 1);
    }
}

void TrackViewModel::process_shift_midi_notes() {
    std::vector<PolyphonicSession::ShiftMidiNote> notes;
    app_.with_polyphonic([&](auto& s) {
        s.set_shift_step_entry((shift_active_ && shift_step_entry_ready()) ? selected_ : TrackId{0});
        notes = s.drain_shift_midi_notes();
        if (notes.empty() || !shift_active_ || !shift_step_entry_ready()) return;
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot < 0) return;
        for (const auto& n : notes) enter_step_note(s, slot, n.pitch, n.velocity, true);
    });
}

void TrackViewModel::note(int token, int key_index) {
    if (help_.visible || (browsing() && browser_ != Browser::PatchManager) || confirming() || naming() || tools_chooser_ || copy_settings_dialog_ || scale_picker_ ||
        unsigned(key_index) >= musical_keys.size()) return;
    const auto key = musical_keys[key_index];
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot < 0) return;
        if (browser_ == Browser::PatchManager &&
            (selected_ != patches_.owner || s.patch_engine_id(slot) != patches_.engine || s.playing())) return;
        const auto& d = s.descriptor(slot);
        if (d.kind == TRACK_DRUM && unsigned(key.lane()) >= d.voice_count) return;
        const auto& keyboard = s.tracks->keyboard;
        const int pitch = d.kind == TRACK_DRUM ? d.voices[key.lane()].note :
            musical_pitch(key, keyboard.octave, keyboard.scale, keyboard.root);
        if (pitch < 0) return;
        const int velocity = musical_velocity();
        auto& part = s.tracks->parts[slot];
        auto& pattern = *part.find(part.selected);
        const bool transport = s.playing();
        const auto& cursor = s.track_transport.cursor(slot);
        const bool active = cursor.active == pattern.id;
        const bool live_dub = transport && overdub_ && active;
        const auto body = body_screen();
        if (part.engine.type == TrackType::Audio) return;
        const bool engine_audition = body == Screen::Eng && part.engine.type != TrackType::Midi;
        const bool play = page_ == Screen::Play;
        if (play || engine_audition || !transport || active) {
            auto h = std::find_if(held_.begin(), held_.end(), [token](const auto& held) { return held.token == token; });
            if (h != held_.end() && h->down) return;
            if (h == held_.end())
                h = std::find_if(held_.begin(), held_.end(), [](const auto& held) { return !held.token; });
            if (h == held_.end()) return;
            const int key_slot = int(h - held_.begin());
            if (h->token) release_key(s, key_slot);
            *h = {token, pitch, key_index, selected_, play, true};
            s.keys_for_track(selected_, pitch, velocity, key_slot, play);
        }
        if (browser_ == Browser::PatchManager || play || live_dub || body != Screen::Seq) return;
        enter_step_note(s, slot, pitch, velocity, false);
    });
}
void TrackViewModel::release_key(PolyphonicSession& session, int key_slot) {
    auto& held = held_[key_slot];
    session.keys_for_track(held.track, held.pitch, 0, key_slot);
    held = {};
}

void TrackViewModel::release(int token) {
    for (int key_slot = 0; key_slot < int(held_.size()); ++key_slot) {
        auto& held = held_[key_slot];
        if (held.token != token || !held.down) continue;
        if (held.play && play_latch_) {
            held.down = false;
            app_.with_polyphonic([&](auto& s) { s.release_keyboard_capture(held.track, held.pitch, key_slot); });
        }
        else app_.with_polyphonic([&](auto& s) { release_key(s, key_slot); });
        return;
    }
}

void TrackViewModel::release_play_keys(bool only_latched) {
    play_latch_ = false;
    app_.with_polyphonic([&](auto& s) {
        for (int key_slot = 0; key_slot < int(held_.size()); ++key_slot) {
            const auto& held = held_[key_slot];
            if (held.play && (!only_latched || !held.down)) release_key(s, key_slot);
        }
    });
}

void TrackViewModel::release_all() {
    held_ = {};
    play_latch_ = false;
    app_.with_polyphonic([](auto& s) { s.release_keyboard(); });
}

void TrackViewModel::process_ui_control_events() {
    std::vector<PolyphonicSession::UiControlEvent> events;
    app_.with_polyphonic([&](auto& s) {
        events = s.drain_ui_control_events();
    });
    if (events.empty()) return;
    using Op = model::ParsedControlPath::Op;
    for (const auto& ev : events) {
        const auto parsed = model::parse_control_path(ev.path.data());
        if (!parsed) continue;
        switch (parsed.op) {
            case Op::PlayVelocity:
                velocity_ = lab_clamp(1 + int(std::lround(ev.value * 126.0f)), 1, 127);
                break;
            case Op::SeqPitch:
                apply_seq_control(model::PropTarget::Pitch, ev.is_relative, ev.delta, ev.fine, ev.value);
                break;
            case Op::SeqVelocity:
                apply_seq_control(model::PropTarget::Velocity, ev.is_relative, ev.delta, ev.fine, ev.value);
                break;
            case Op::SeqGate:
                apply_seq_control(model::PropTarget::Gate, ev.is_relative, ev.delta, ev.fine, ev.value);
                break;
            case Op::SeqMicro:
                apply_seq_control(model::PropTarget::Micro, ev.is_relative, ev.delta, ev.fine, ev.value);
                break;
            case Op::SeqProb:
                apply_seq_control(model::PropTarget::Probability, ev.is_relative, ev.delta, ev.fine, ev.value);
                break;
            case Op::SeqScope: {
                const auto ctx = input_context();
                if (ctx.confirming || ctx.naming || ctx.overlay || ctx.files || ctx.time_drawer || ctx.playing_keys)
                    break;
                const auto next = static_cast<app::Scope>((int(scope_) + 1) % 4);
                scope_ = next;
                range_ = {};
                break;
            }
            case Op::NavCursorX:
            case Op::NavCursorY: {
                const bool is_x = parsed.op == Op::NavCursorX;
                int steps = 0;
                if (ev.is_relative) {
                    steps = std::clamp(int(ev.delta), -8, 8);
                } else {
                    const int cur = std::clamp(int(std::lround(ev.value * 127.0f)), 0, 127);
                    auto& prev = is_x ? last_cc_cursor_x_ : last_cc_cursor_y_;
                    if (prev) {
                        const int diff = cur - *prev;
                        if (diff != 0) steps = diff > 0 ? 1 : -1;
                    }
                    prev = cur;
                }
                const auto ctx = input_context();
                const auto steer_act = (scope_ == app::Scope::None || ctx.overlay || ctx.confirming ||
                                        ctx.naming || ctx.playing_keys || ctx.files)
                    ? app::InputAction::Steer : app::InputAction::ScopeEdit;
                const int key = steps > 0 ? (is_x ? 'c' : 'x') : (is_x ? 'z' : 'f');
                for (int i = 0; i < std::abs(steps); ++i)
                    dispatch_input({steer_act, key});
                break;
            }
            case Op::NavUp:
            case Op::NavDown:
            case Op::NavLeft:
            case Op::NavRight: {
                const auto ctx = input_context();
                const auto steer_act = (scope_ == app::Scope::None || ctx.overlay || ctx.confirming ||
                                        ctx.naming || ctx.playing_keys || ctx.files)
                    ? app::InputAction::Steer : app::InputAction::ScopeEdit;
                const int key = parsed.op == Op::NavUp ? 'f' : parsed.op == Op::NavDown ? 'x'
                              : parsed.op == Op::NavLeft ? 'z' : 'c';
                dispatch_input({steer_act, key});
                break;
            }
            case Op::NavOk: {
                const auto ctx = input_context();
                if (ctx.confirming) dispatch_input({app::InputAction::Confirm, '\n'});
                else if (ctx.overlay || ctx.control_chooser || browser_ != Browser::None ||
                         page_ == Screen::Tracks || page_ == Screen::Mixer || page_ == Screen::Setup)
                    dispatch_input({app::InputAction::Steer, '\n'});
                else
                    dispatch_input({app::InputAction::Edit, '\n'});
                break;
            }
            case Op::NavBack: {
                const auto ctx = input_context();
                if (ctx.confirming) dispatch_input({app::InputAction::Confirm, 27});
                else if (ctx.naming) dispatch_input({app::InputAction::Text, 27});
                else dispatch_input({app::InputAction::Unwind, 0});
                break;
            }
            case Op::TransportPlay:
                app_.toggle_playback();
                break;
            case Op::TransportStop:
                if (app_.is_playing()) app_.toggle_playback();
                break;
            case Op::TransportDub:
                overdub_ = !overdub_;
                app_.with_polyphonic([this](auto& s) { s.set_dub(overdub_); s.set_dub_length(length_); });
                status_ = overdub_ ? "DUB armed" : "DUB off";
                break;
            case Op::TransportTake:
                action("take");
                break;
            case Op::TransportWavRec:
                if (app_.recording_active()) app_.stop_recording();
                else {
                    bool stopped_monitor = false;
                    app_.inspect_polyphonic([&](const auto& s) {
                        stopped_monitor = s.tracks && !s.tracks->song && s.metronome() == MetronomeMode::Always;
                    });
                    if (!(app_.is_playing() || stopped_monitor ? app_.start_recording() : app_.capture_song()))
                        status_ = "Start transport or select Song mode before WAV recording";
                }
                break;
            case Op::TransportTapTempo:
                performance({app::InputAction::TapTempo, static_cast<int>(lv_tick_get())});
                break;
            case Op::PerfSnapCapture:
                performance_snapshot(false);
                break;
            case Op::PerfSnapRecall:
                performance_snapshot(true);
                break;
            case Op::SongSectionLaunch:
                if (!app_.start_polyphonic_entry(parsed.index))
                    status_ = "Stop and enable Song mode";
                break;
            case Op::NavTrackPrev:
                action("prev_track");
                break;
            case Op::NavTrackNext:
                action("next_track");
                break;
            case Op::TrackSelect:
                app_.with_polyphonic([&](auto& s) {
                    const int slot = lab_track_find(&s.seq.project, parsed.track_id);
                    if (slot >= 0) {
                        select(s.seq.project, slot);
                        s.select_encoder_track(slot);
                    }
                });
                break;
            case Op::NavScreen:
                if (led_picker_.visible) {
                    led_picker_.visible = false;
                    app_.with_polyphonic([](auto& s) { s.clear_i2c_led_preview(); });
                }
                source_picker_.visible = false;
                help_.visible = false;
                if (parsed.index == -1) {
                    midi_monitor_.visible = false;
                    open_learn_manager();
                } else if (parsed.index == -2) {
                    browser_ = Browser::None;
                    midi_monitor_.visible = true;
                } else if (parsed.index == -3) {
                    midi_monitor_.visible = false;
                    open_patch_manager();
                } else if (parsed.index >= 0 && parsed.index <= int(Screen::Setup)) {
                    browser_ = Browser::None;
                    midi_monitor_.visible = false;
                    show(static_cast<Screen>(parsed.index));
                }
                break;
            case Op::ScriptHook:
                status_ = "Script hook: " + std::string(parsed.script_name) + " (engine pending)";
                break;
            default:
                break;
        }
    }
}

void TrackViewModel::refresh() {
    poll_pad();
    process_shift_midi_notes();
    process_ui_control_events();
    update_midi_monitor();
    refresh_patch_midi();
    if (page_ == Screen::Files) {
        if (file_tab_ == FileTab::Wav && files_recording_busy_ != app_.recording_busy()) refresh_files();
        if (!audition_failed_ && app_.wav_audition().failed()) {
            audition_failed_ = true;
            file_notice_ = "Could not audition WAV";
        }
    }
    if (sample_stage_) {
        // Poll worker completion and save/verify WAV bytes completely outside Pattern::mutex_.
        const auto state = sample_stage_->poll();
        if (state != PolyphonicSession::SampleStage::Poll::Pending) {
            auto finished = std::move(*sample_stage_);
            sample_stage_.reset();
            PolyphonicSession::RetiredResources retired;
            app_.with_polyphonic([&](auto& s) {
                s.commit_sample_stage(finished, retired);
            });
            // `retired` (outgoing Lv2Instance teardown + asset_dir cleanup) and `finished`
            // destruct here outside Pattern::mutex_.
        }
    }
    PolyphonicSession::LearnConflict pending_conflict{};
    bool has_conflict = false;
    std::string conflict_target;
    int conflict_eff_channel = 1;
    app_.with_polyphonic([&](auto& s) {
        if (!s.tracks) return;
        const uint32_t clips = s.meters().clip_count;
        if (clips > last_master_clip_count_) {
            master_clip_latch_until_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
        } else if (clips < last_master_clip_count_) {
            master_clip_latch_until_ = {};
        }
        last_master_clip_count_ = clips;
        if (take_serial_ != s.take_serial) {
            take_serial_ = s.take_serial;
            status_ = "Recorded take";
        }
        if (!confirming() && s.learn_conflict(pending_conflict)) {
            has_conflict = true;
            const int cslot = lab_track_find(&s.seq.project, pending_conflict.track);
            const int cindex = cslot >= 0 ? s.control_index(cslot, pending_conflict.address) : -1;
            conflict_eff_channel = pending_conflict.channel ? pending_conflict.channel :
                (cslot >= 0 ? s.seq.project.tracks[cslot].channel : 1);
            const std::string src_desc = pending_conflict.source_kind == CcRouteSource::I2cEncoder
                ? ("8ENC " + (pending_conflict.source[0] ? std::string(pending_conflict.source.data()) : std::string("ANY")) +
                   " D" + std::to_string(pending_conflict.cc + 1))
                : ("CH" + std::to_string(conflict_eff_channel) + " CC" + std::to_string(pending_conflict.cc));
            conflict_target = src_desc + " -> " +
                (cslot >= 0 ? std::string(s.seq.project.tracks[cslot].name) : "Track") + " / " +
                (cindex >= 0 ? s.control_name(cslot, cindex) : "Control");
        }
        const auto body = body_screen();
        if (body != Screen::Seq && body != Screen::Auto) return;
        const auto& settings = s.seq.project;
        const int selected = lab_track_find(&settings, selected_);
        const int slot = selected < 0 ? settings.order[0] : selected;
        const auto& part = s.tracks->parts[slot];
        const auto& pattern = *part.find(part.selected);
        const auto& cursor = s.track_transport.cursor(slot);
        if (follow_ && cursor.active == pattern.id && cursor.step >= 0) step_ = cursor.step;
        step_ = std::clamp(step_, 0, pattern.steps - 1);
        if (auto_chooser_ && (auto_chooser_->owner != selected_ ||
            auto_chooser_->pattern != part.selected)) auto_chooser_.reset();
    });
    if (has_conflict && !confirming()) {
        ask(pending_conflict.source_kind == CcRouteSource::I2cEncoder ? "8ENC dial already assigned" : "CC already assigned",
            conflict_target, "", [this] {
            const bool replace = dialog_.field == 1;
            app_.with_polyphonic([this, replace](auto& s) {
                s.resolve_learn_conflict(replace);
                status_ = s.parameter_status();
                if (page_ == Screen::RouteFx) fx_notice_ = status_;
                if (page_ == Screen::Eng) engine_notice_ = status_;
                if (browser_ == Browser::LearnManager) learn_manager_.notice = status_;
            });
        });
        dialog_.learn_conflict = true;
        dialog_.conflict_cross_track = pending_conflict.cross_track;
        dialog_.field = 0;
        dialog_.conflict_cc = pending_conflict.cc;
        dialog_.conflict_channel = conflict_eff_channel;
        dialog_.conflict_others = pending_conflict.others;
    }
}

void TrackViewModel::set_device_status(const platform::DeviceStatus& status, bool battery_low) {
    device_status_ = status;
    battery_low_ = battery_low;
}

void TrackViewModel::setup_sync_draft() {
    setup_draft_ = app_.external_settings();
    setup_draft_loaded_ = true;
}

bool TrackViewModel::setup_dirty() const {
    if (app_.theme_selection() != app_.saved_theme_selection()) return true;
    const auto& saved = app_.saved_external_settings();
    const auto& draft = setup_draft_loaded_ ? setup_draft_ : app_.external_settings();
    return draft.usb_audio != saved.usb_audio ||
           draft.audio_sink != saved.audio_sink ||
           draft.midi_in != saved.midi_in ||
           draft.source != saved.source ||
           draft.midi_out != saved.midi_out ||
           draft.destination != saved.destination ||
           draft.encoder != saved.encoder ||
           draft.encoder_bus != saved.encoder_bus ||
           draft.midi_learn_all_channels != saved.midi_learn_all_channels ||
           draft.seq != saved.seq;
}

void TrackViewModel::seq_settings_view(TrackView& v) const {
    auto& out = v.seq_settings;
    out.visible = true;
    out.focus = std::clamp(seq_settings_row_, 0, SeqSettingsView::kRowCount - 1);
    out.dirty = setup_dirty();
    out.notice = seq_settings_notice_;
    const auto& draft = (setup_draft_loaded_ ? setup_draft_ : app_.external_settings()).seq;
    const auto& saved = app_.saved_external_settings().seq;
    const auto fmt_gate = [](int div) {
        return div <= 1 ? std::string("1 step") : ("1/" + std::to_string(div));
    };
    const auto fmt_micro = [](int ticks) {
        const double pct = double(ticks) * 100.0 / double(LAB_STEP);
        char buf[32];
        if (std::abs(pct - std::round(pct)) < 0.05)
            std::snprintf(buf, sizeof buf, "%d ticks (%.0f%%)", ticks, pct);
        else
            std::snprintf(buf, sizeof buf, "%d ticks (%.2f%%)", ticks, pct);
        return std::string(buf);
    };
    out.rows[0] = {"Normal Gate Change", fmt_gate(draft.gate_normal_div),
                   draft.gate_normal_div != saved.gate_normal_div, out.focus == 0};
    out.rows[1] = {"Fine Gate Change", fmt_gate(draft.gate_fine_div),
                   draft.gate_fine_div != saved.gate_fine_div, out.focus == 1};
    out.rows[2] = {"Normal u-timing Change", fmt_micro(draft.micro_normal_ticks),
                   draft.micro_normal_ticks != saved.micro_normal_ticks, out.focus == 2};
    out.rows[3] = {"Fine u-timing Change", fmt_micro(draft.micro_fine_ticks),
                   draft.micro_fine_ticks != saved.micro_fine_ticks, out.focus == 3};
    out.rows[4] = {"Step Seq Entry",
                   draft.step_entry_mode == model::StepEntryMode::Gate ? "Gate Length" : "Step Length",
                   draft.step_entry_mode != saved.step_entry_mode, out.focus == 4};
}

void TrackViewModel::setup_view(TrackView& v, const PolyphonicSession& session) const {
    auto& s = v.setup;
    s.visible = true;
    s.about = about_open_;
    s.focus = std::clamp(setup_row_, 0, SetupView::kRowCount - 1);
    s.first = std::clamp(s.focus - (SetupView::kVisibleRows - 1), 0, SetupView::kRowCount - SetupView::kVisibleRows);
    s.dirty = setup_dirty();
    const auto& draft = setup_draft_loaded_ ? setup_draft_ : app_.external_settings();
    const auto& saved = app_.saved_external_settings();
    const auto ext = app_.external_status();
    int total_cc_routes = 0;
    if (session.tracks) {
        for (int i = 0; i < session.seq.project.track_count; ++i)
            total_cc_routes += int(session.tracks->parts[session.seq.project.order[i]].cc_routes.count);
        total_cc_routes += int(session.tracks->i2c_midi_routes.count);
        total_cc_routes += int(session.tracks->control_bindings.count);
    }
    const auto compact_name = [](const std::string& val, const char* fallback) -> std::string {
        if (val.empty()) return fallback;
        if (val.size() <= 19) return val;
        if (val.rfind("alsa:hw:CARD=", 0) == 0) return val.substr(13);
        return val.substr(val.size() - 19);
    };
    const auto theme_sel = app_.theme_selection();
    const std::string theme_val = theme_sel == model::ThemeSelection::Default
        ? "Default"
        : (app_.theme_fallback() ? "User (Default)" : "User");
    s.rows[0] = {"THEME", theme_val,
                 theme_sel == model::ThemeSelection::User && !app_.theme_fallback(),
                 theme_sel != app_.saved_theme_selection()};
    s.rows[1] = {"USB AUD", draft.usb_audio ? "On" : "Off", draft.usb_audio,
                 draft.usb_audio != saved.usb_audio};
    s.rows[2] = {"SINK", compact_name(draft.audio_sink, "Default"), !draft.audio_sink.empty(),
                 draft.audio_sink != saved.audio_sink};
    s.rows[3] = {"MIDI IN", draft.midi_in ? "On" : "Off", draft.midi_in,
                 draft.midi_in != saved.midi_in};
    s.rows[4] = {"SOURCE", compact_name(draft.source, "Auto"), !draft.source.empty(),
                 draft.source != saved.source};
    s.rows[5] = {"MIDI OUT", draft.midi_out ? "On" : "Off", draft.midi_out,
                 draft.midi_out != saved.midi_out};
    s.rows[6] = {"DEST", compact_name(draft.destination, "Auto"), !draft.destination.empty(),
                 draft.destination != saved.destination};
    std::string i2c_summary = "Off";
    if (draft.encoder) {
        if (!ext.i2c_encoders.empty() || !ext.i2c_cardkbs.empty()) {
            i2c_summary = ext.i2c_hub_detected ? "HUB " : "";
            if (!ext.i2c_encoders.empty())
                i2c_summary += std::to_string(ext.i2c_encoders.size()) + "x8E";
            if (!ext.i2c_cardkbs.empty())
                i2c_summary += (!ext.i2c_encoders.empty() ? "+KB" : "CardKB");
        } else if (ext.i2c_hub_detected) {
            i2c_summary = "HUB (empty)";
        } else {
            i2c_summary = "Wait";
        }
    }
    s.rows[7] = {"I2C DEV", i2c_summary, draft.encoder,
                 draft.encoder != saved.encoder};
    s.rows[8] = {"I2C BUS", compact_name(draft.encoder_bus, "/dev/i2c-1"), !draft.encoder_bus.empty(),
                 draft.encoder_bus != saved.encoder_bus};
    s.rows[9] = {"LRN CH", draft.midi_learn_all_channels ? "All Ch" : "Track Ch",
                 draft.midi_learn_all_channels,
                 draft.midi_learn_all_channels != saved.midi_learn_all_channels};
    s.rows[10] = {"MAP MGR", "Ctrl+M (" + std::to_string(total_cc_routes) + ")", total_cc_routes > 0, false};
    const std::string seq_sum = (draft.seq.gate_normal_div <= 1 ? "1" : ("1/" + std::to_string(draft.seq.gate_normal_div))) +
        " " + (draft.seq.step_entry_mode == model::StepEntryMode::Gate ? "Gate" : "Step");
    s.rows[SetupView::kSeqSettings] = {"SEQ SET", seq_sum, draft.seq != model::SeqSettings{}, draft.seq != saved.seq};

    s.rows[SetupView::kMidiLog] = {"MIDI LOG", "Enter to open"};
    s.rows[SetupView::kAbout] = {"ABOUT", "Enter to open"};

    if (device_status_.battery_present && device_status_.battery_percent >= 0) {
        s.diag_battery = std::to_string(device_status_.battery_percent) + "%" +
            (device_status_.battery_charging ? " CHG" : (battery_low_ ? " LOW!" : " BAT"));
    } else {
        s.diag_battery = "-- (N/A)";
    }
    if (device_status_.cpu_temp_c > 0 && device_status_.load_avg_1m >= 0.0f) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%dC %.2f", device_status_.cpu_temp_c, device_status_.load_avg_1m);
        s.diag_cpu = buf;
    } else if (device_status_.cpu_temp_c > 0) {
        s.diag_cpu = std::to_string(device_status_.cpu_temp_c) + "C";
    } else if (device_status_.load_avg_1m >= 0.0f) {
        char buf[24];
        std::snprintf(buf, sizeof buf, "L %.2f", device_status_.load_avg_1m);
        s.diag_cpu = buf;
    } else {
        s.diag_cpu = "--";
    }
    const auto pstate = app_.playback_state();
    const char* st = pstate == platform::PlaybackState::Playing ? "RUN" :
                     pstate == platform::PlaybackState::Opening ? "OPEN" :
                     pstate == platform::PlaybackState::Error ? "ERR" : "STOP";
    s.diag_audio = std::string(st) + (app_.external_audio_connected() ? " USB" : " DEF");
    if (ext.input && ext.output) s.diag_midi = "IN+OUT(" + std::to_string(ext.midi_ports.size()) + ")";
    else if (ext.input) s.diag_midi = "IN(" + std::to_string(ext.midi_ports.size()) + ")";
    else if (ext.output) s.diag_midi = "OUT(" + std::to_string(ext.midi_ports.size()) + ")";
    else s.diag_midi = std::to_string(ext.midi_ports.size()) + " PORTS";
    s.diag_encoder = ext.encoder ? (ext.i2c_hub_detected ? "HUB+OK" : "LINKED")
                                 : (ext.i2c_hub_detected ? "HUB" : (draft.encoder ? "WAIT" : "OFF"));
    s.cpu_cores = device_status_.cpu_core_percent;
}

TrackView TrackViewModel::snapshot() {
    TrackView v;
    v.battery = {device_status_.battery_present, device_status_.battery_charging,
                 battery_low_, device_status_.battery_percent};
    if (loading_.active) {
        v.screen = loading_.screen;
        v.track_label = loading_.track_label;
        v.bpm = loading_.bpm;
        v.playing = loading_.playing;
        v.modal.kind = ModalKind::Loading;
        v.modal.title = loading_.title;
        v.modal.target = loading_.status;
        v.modal.hint = loading_.hint;
        v.modal.progress = loading_.progress;
        v.input_overlay = true;
        return v;
    }
    if (midi_monitor_.visible) midi_monitor_view(v);
    if (help_.visible) help_view(v);
    v.recording_master = app_.recording_master();
    if (!help_.visible && body_screen() == Screen::Files) files_view(v);
    if (!help_.visible && !confirming()) file_overlay_view(v.file_overlay);
    v.input_overlay = about_open_ || browsing() || help_.visible || fx_destination_ >= 0 || plugin_category_ || native_category_ ||
        auto_chooser_ || tracks_add_choice_ || tools_chooser_ || copy_settings_dialog_ || scale_picker_ || file_picker_ || midi_import_;
    v.time_drawer = page_ == Screen::TimeDrawer;
    v.play_drawer = page_ == Screen::Play;
    v.screen = body_screen();
    v.velocity = velocity_;
    v.accent = accent_;
    v.chord_stack = chord_stack_;
    v.step_entry_gate = app_.external_settings().seq.step_entry_mode == model::StepEntryMode::Gate;
    v.shift_compact = shift_compact_;
    v.launch_quantize = launch_quantize_;
    v.scope = scope_;
    v.follow = follow_;
    v.overdub = overdub_;
    v.second_pane = second_pane_;
    v.seq_focus = seq_focus_;
    v.status = status_;
    v.seq_notice = seq_notice_;
    if (copy_settings_dialog_) {
        const auto& dlg = *copy_settings_dialog_;
        auto& popup = v.tools_chooser;
        const std::array<std::string, 8> labels{
            std::string(dlg.draft.pitch ? "[x] " : "[ ] ") + "Pitch",
            std::string(dlg.draft.gate ? "[x] " : "[ ] ") + "Gate",
            std::string(dlg.draft.velocity ? "[x] " : "[ ] ") + "Velocity",
            std::string(dlg.draft.probability ? "[x] " : "[ ] ") + "Probability",
            std::string(dlg.draft.micro ? "[x] " : "[ ] ") + "Micro-timing",
            "All",
            "OK",
            "Cancel",
        };
        popup.title = "COPY SETTINGS";
        popup.total = int(labels.size());
        popup.focus = dlg.row;
        popup.first = std::clamp(popup.focus - 3, 0, std::max(0, popup.total - int(popup.names.size())));
        for (int i = 0; i < int(popup.names.size()) && popup.first + i < popup.total; ++i)
            popup.names[i] = labels[popup.first + i];
    } else if (tools_chooser_) {
        const auto& chooser = *tools_chooser_;
        auto& popup = v.tools_chooser;
        popup.title = chooser.title;
        popup.total = int(chooser.items.size());
        popup.focus = chooser.row;
        popup.first = std::clamp(popup.focus - 3, 0, std::max(0, popup.total - int(popup.names.size())));
        for (int i = 0; i < int(popup.names.size()) && popup.first + i < popup.total; ++i)
            popup.names[i] = chooser.items[popup.first + i].label;
    }
    if (scope_ != app::Scope::None) {
        constexpr const char* scopes[] = {"", "Beat", "Bar", "Pattern"};
        v.status = std::string("Scope: ") + scopes[static_cast<unsigned>(scope_)];
        if (range_.end) v.status += " " + musical_position(range_.first) + " - " + musical_position(range_.end);
    }
    const auto populate_master_meter = [&](const PolyphonicSession& s) {
        const auto meters = s.meters();
        v.master_meter.left = meters.master_left;
        v.master_meter.right = meters.master_right;
        v.master_meter.clip_latched = master_clip_latch_until_ > std::chrono::steady_clock::now();
    };
    if (browser_ == Browser::PatchManager) {
        app_.inspect_polyphonic(populate_master_meter);
        patch_manager_view(v);
        if (confirming()) dialog_view(v);
        return v;
    }
    if (browser_ == Browser::LearnManager) {
        app_.inspect_polyphonic(populate_master_meter);
        learn_manager_view(v);
        if (confirming()) dialog_view(v);
        return v;
    }
    if (browser_ == Browser::I2cDevices) {
        app_.inspect_polyphonic(populate_master_meter);
        i2c_devices_view(v);
        if (confirming()) dialog_view(v);
        return v;
    }
    if (browser_ == Browser::SeqSettings) {
        app_.inspect_polyphonic(populate_master_meter);
        seq_settings_view(v);
        if (confirming()) dialog_view(v);
        return v;
    }
    if (browser_ == Browser::EngBrowser) {
        app_.inspect_polyphonic(populate_master_meter);
        eng_browser_view(v);
        if (confirming()) dialog_view(v);
        return v;
    }
    if (browser_ == Browser::NativeVoice && !confirming()) {
        app_.inspect_polyphonic(populate_master_meter);
        native_picker_view(v);
        return v;
    }
    if (browsing() && browser_ != Browser::Fx && browser_ != Browser::Macro && !confirming()) {
        app_.inspect_polyphonic(populate_master_meter);
        const auto& list = instrument::lv2_instruments();
        v.title = "Add LV2 track";
        if (list.empty()) {
            v.rows[2] = "No installed LV2 instruments";
            v.rows[6] = "Esc returns";
            return v;
        }
        v.list_first = plugin_index_;
        v.list_total = int(list.size());
        const auto& item = list[plugin_index_];
        v.rows[0] = std::to_string(plugin_index_ + 1) + "/" + std::to_string(list.size()) + " " + item.classification;
        v.rows[1] = item.name;
        v.rows[2] = item.unavailable.empty() ? "Ready to load" : "Unavailable";
        const auto& detail = item.unavailable.empty() ? item.uri : item.unavailable;
        v.rows[3] = detail.substr(std::min(size_t(detail_offset_), detail.size()), 42);
        if (detail.size() > size_t(detail_offset_) + 42) v.rows[4] = detail.substr(detail_offset_ + 42, 42);
        v.rows[5] = std::string(new_quantized_ ? "Quantized" : "Unquantized") +
            "  Ctrl+Shift+G capture  F/X browse";
        v.rows[6] = "Enter select   Esc returns";
        return v;
    }
    std::optional<SequenceStepValues> sequence_step;
    app_.inspect_polyphonic([&](const auto& s) {
        populate_master_meter(s);
        if (!s.tracks) return;
        const auto& p = *s.tracks;
        v.octave = p.keyboard.octave;
        const auto& settings = s.seq.project;
        const int chosen = lab_track_find(&settings, selected_);
        const int slot = chosen < 0 ? settings.order[0] : chosen;
        const auto& part = p.parts[slot];
        const auto& track = settings.tracks[slot];
        const auto& pattern = *part.find(part.selected);
        const auto& cursor = s.track_transport.cursor(slot);
        const int position = lab_track_position(&settings, slot) + 1;
        v.track_label = std::string(position < 10 ? "T-0" : "T-") + std::to_string(position) + " " + track.name;
        v.playing = s.playing();
        v.song = p.song;
        v.dirty = s.history.dirty() || s.sample_pending();
        v.taking = s.track_transport.taking() || s.track_transport.pending_take();
        v.count_beats = s.track_transport.count_beats();
        v.bpm = settings.bpm;
        v.type = part.engine.type;
        v.mode = v.type == TrackType::Drums ? SeqViewMode::Drum :
            part.voice == VoiceMode::Mono ? SeqViewMode::Mono : SeqViewMode::Poly;
        if (v.play_drawer || shift_active_) play_view(v, s, slot);
        const auto pattern_tag = [&](PatternId id) -> std::string {
            for (size_t i = 0; i < part.patterns.size(); ++i) if (part.patterns[i].id == id)
                return std::string(1, char('A' + i / 8)) + std::to_string(i % 8 + 1);
            return {};
        };
        v.playing_pattern = pattern_tag(cursor.active);
        v.editing_pattern = pattern_tag(pattern.id);
        v.queued_pattern = pattern_tag(cursor.queued);
        const auto eff_iq = effective_input_quantize(*s.tracks, slot);
        if (v.screen == Screen::Seq) {
            const int cur_step = std::clamp(step_, 0, std::max(0, pattern.steps - 1)) + 1;
            const std::string zoom_pfx = (v.mode == SeqViewMode::Poly && poly_zoom_ != PolyZoom::Normal)
                ? (std::string(poly_zoom_label(poly_zoom_)) + " ") : std::string{};
            v.context = zoom_pfx + std::to_string(cur_step) + "/" + std::to_string(pattern.steps) +
                (zoom_pfx.empty() ? " steps" : "st");
        } else {
            v.context = std::to_string(pattern.steps) + "st" + (pattern.steps % 16 ? " ODD" : "") +
                (eff_iq != InputQuantize::Off ? input_quantize_tag(eff_iq) : (pattern.quantized ? " Q16" : " FREE"));
        }
        if (v.screen == Screen::Auto || v.screen == Screen::Seq) {
            const int page_steps = (v.screen == Screen::Seq && v.mode == SeqViewMode::Poly)
                ? poly_zoom_steps(poly_zoom_) : 16;
            const int total_bars = (pattern.steps + 15) / 16;
            v.pager = std::string(v.screen == Screen::Seq ? "BAR " : "B") +
                std::to_string(step_ / 16 + 1) + "/" + std::to_string(total_bars);
            v.page_back = step_ >= page_steps;
            v.page_forward = step_ / page_steps < (pattern.steps - 1) / page_steps;
        }
        if (v.screen == Screen::Mixer) {
            v.page_back = (position - 1) / 8 > 0;
            v.page_forward = (position - 1) / 8 < (settings.track_count - 1) / 8;
        }
        if (v.screen == Screen::RouteFx) {
            v.page_back = fx_page_ > 0;
            v.page_forward = fx_page_ < 2;
            v.context = fx_page_ == 0 ? "FX Slots" : fx_page_ == 1 ? "Macros / 8Enc" : "MIDI I/O";
            v.pager = "PG " + std::to_string(fx_page_ + 1) + "/3";
        }
        v.title = std::to_string(lab_track_position(&settings, slot) + 1) + "/" +
                  std::to_string(settings.track_count) + " " + track.name + "  " + page_name(page_);
        v.rows[0] = "Edit " + pattern.name + " (" + std::to_string(pattern.steps) + ")  " +
                    (s.playing() ? "PLAY" : "STOP") + (s.history.dirty() || s.sample_pending() ? " *" : "");
        v.rows[1] = "Play " + (cursor.pattern ? cursor.pattern->name + " @" + std::to_string(cursor.step + 1) : "-") +
                    (cursor.queued ? " > " + part.find(cursor.queued)->name : "") +
                    (s.track_transport.taking() ? " REC" : s.track_transport.pending_take() ? " TAKE QUEUED" : "");
        v.track_count = settings.track_count;
        v.pattern_count = int(part.patterns.size());
        for (int i = 0; i < settings.track_count; ++i) {
            v.muted[i] = settings.tracks[settings.order[i]].mute != 0;
            v.soloed[i] = settings.tracks[settings.order[i]].solo != 0;
        }
        if (v.time_drawer) {
            const auto launch = launch_quantize_ == LaunchQuantize::Imm ? "IMM" :
                launch_quantize_ == LaunchQuantize::Beat ? "1 BEAT" : "1 BAR";
            constexpr const char* metro[]{"OFF", "REC", "ON", "CNT IN", "ALWAYS"};
            constexpr const char* count[]{"OFF", "1 BAR", "2 BARS"};
            v.time_focus = time_field_;
            v.time_mode_blocked = time_mode_blocked_ && (v.taking || v.playing);
            v.time_fields = {std::to_string(settings.bpm) + ".0", std::to_string(settings.swing) + "%",
                track.swing ? std::to_string(track.swing) + "%" : "INH",
                metro[int(s.metronome())], count[count_in_bars_], launch,
                input_quantize_label(s.tracks->input_quantize),
                track_input_quantize_label(part.input_quantize),
                s.tracks->song ? "SONG" : "PAT"};
        }
        if (naming()) {
            v.modal.kind = ModalKind::Text;
            if (prompt_ == Prompt::SeqParam) {
                const bool drum = v.mode == SeqViewMode::Drum;
                switch (prop_target_) {
                    case PropTarget::Gate:
                        v.modal.title = "Set gate (steps)";
                        v.modal.hint = "e.g. 0.5, 1.25, 4   Esc cancels";
                        break;
                    case PropTarget::Velocity:
                        v.modal.title = "Set velocity (1-127)";
                        v.modal.hint = "Enter applies   Esc cancels";
                        break;
                    case PropTarget::Micro:
                        v.modal.title = "Set micro-timing (0-99%)";
                        v.modal.hint = "Percent of step   Esc cancels";
                        break;
                    case PropTarget::Probability:
                        v.modal.title = "Set probability (0-100%)";
                        v.modal.hint = "Percent chance   Esc cancels";
                        break;
                    case PropTarget::Pitch:
                    case PropTarget::Octave:
                        v.modal.title = drum ? "Select drum lane" : "Set pitch (note or 0-127)";
                        v.modal.hint = drum ? "Lane # or name prefix   Esc cancels"
                                            : "e.g. C4, F#3, Bb2, 60   Esc cancels";
                        break;
                    case PropTarget::Slide:
                        v.modal.title = "Set slide (on/off)";
                        v.modal.hint = "on/off or Enter to toggle   Esc cancels";
                        break;
                    default:
                        v.modal.title = "Set parameter";
                        v.modal.hint = "Enter applies   Esc cancels";
                        break;
                }
            } else {
                v.modal.title = prompt_ == Prompt::Bar ? "Go to bar (1-" + std::to_string((pattern.steps + 15) / 16) + ")" :
                    prompt_ == Prompt::PlayVelocity ? "PLAY velocity (1-127)" :
                    prompt_ == Prompt::PadName ? "Lane name (12 chars)" :
                    prompt_ == Prompt::Sample ? "Sample file path" :
                    prompt_ == Prompt::RenameSection ? "Rename section" :
                    prompt_ == Prompt::RenameFile ? "Rename " + rename_target_.path.filename().string() :
                    prompt_ == Prompt::DuplicateFile ? "Duplicate " + rename_target_.path.filename().string() :
                    prompt_ == Prompt::Open ? "Open project by name" :
                    prompt_ == Prompt::Save ? (portable_save_ ? "Save Portable .0tr" : "Save project as .0tr") : "Enter name";
            }
            const auto caret = std::min(text_cursor_, typed_.size());
            v.modal.target = typed_;
            v.modal.target.insert(caret, 1, '_');
            v.modal.target = v.modal.target.substr(caret > 38 ? caret - 38 : 0, 40);
            if (prompt_ == Prompt::Bar) v.modal.hint = "Enter jumps to the first step";
            if (prompt_ == Prompt::PlayVelocity) v.modal.hint = "Enter sets velocity   Esc cancels";
            if (prompt_ == Prompt::PadName) v.modal.hint = "Blank uses sample name";
            if (prompt_ == Prompt::Sample) v.modal.hint = status_;
            if (prompt_ == Prompt::Open || prompt_ == Prompt::Save || prompt_ == Prompt::RenameFile || prompt_ == Prompt::DuplicateFile)
                v.modal.hint = file_notice_;
            if (prompt_ == Prompt::Synth || prompt_ == Prompt::Drum || prompt_ == Prompt::Pcm || prompt_ == Prompt::Midi)
                v.modal.hint = new_quantized_ ? "TAB: Q16" : "TAB: FREE";
        }
        if (v.screen == Screen::Eng) {
            if (v.type == TrackType::Midi) routing_view(v, s, slot);
            else if (v.type == TrackType::Audio) audio_eng_view(v, s, slot);
            else engine_view(v, s, slot);
            return;
        }
        switch (v.screen) {
            case Screen::Seq:
                v.body_ready = true;
                sequence_step = sequence_view(v, s, slot);
                break;
            case Screen::Auto:
                v.body_ready = true;
                automation_view(v, s, slot);
                break;
            case Screen::Mixer:
                v.body_ready = true;
                mixer_view(v, s, slot);
                v.rows[2] = std::string(mixer_prop_ == PropTarget::Level ? "> " : "  ") + "Level " + std::to_string(track.level);
                v.rows[3] = std::string(mixer_prop_ == PropTarget::Pan ? "> " : "  ") + "Pan " + std::to_string(track.pan);
                v.rows[4] = "Bank " + std::to_string(v.mixer.bank + 1) + "/" + std::to_string(v.mixer.banks);
                v.rows[5] = "Z/C strip  F/X PAN/LVL  Tab Master";
                break;
            case Screen::Pat:
                v.body_ready = true;
                pattern_bank_view(v, s, slot);
                break;
            case Screen::Tracks:
                v.body_ready = true;
                tracks_view(v, s, slot);
                break;
            case Screen::Song:
                v.body_ready = true;
                song_view(v, s, slot);
                v.rows[2] = std::string(p.song ? "Song" : "Pattern") + " mode  " + (p.loop ? "Loop" : "Once") +
                            (s.track_transport.section() >= 0 ? "   Playing " + std::to_string(s.track_transport.section() + 1) : "");
                if (!p.sections.empty()) {
                    const int index = std::clamp(section_, 0, int(p.sections.size()) - 1);
                    const auto& section = p.sections[index];
                    v.rows[3] = std::to_string(index + 1) + "/" + std::to_string(p.sections.size()) + " " + section.name +
                                "  " + std::to_string(section.steps) + " steps x" + std::to_string(section.repeats);
                    v.rows[4] = "Track: Stop";
                    for (auto a : section.assignments) if (a.track == track.id)
                        v.rows[4] = std::string("Track: ") + assignment_name(a.mode) +
                            (a.pattern ? " " + part.find(a.pattern)->name : "");
                }
                v.rows[5] = "F/X section  Z/C track  3/9 bank  Tab header";
                v.rows[6] = "4 +SCT  5 ASN  6 MOD  7 LOP  8 WAV";
                break;
            case Screen::Setup:
                setup_view(v, s);
                break;
            case Screen::Files:
                break;
            case Screen::RouteFx: {
                if (fx_page_ == 0) { fx_view(v, s, slot); break; }
                if (fx_page_ == 1) { macro_view(v, s, slot); break; }
                routing_view(v, s, slot);
                break;
            }
            default: {
                const auto& d = s.descriptor(slot);
                v.rows[2] = std::string(d.name) + "  " + (d.kind == TRACK_DRUM ? "Multi-lane" :
                    part.voice == VoiceMode::Mono ? "Mono retrigger" : "Poly") +
                    (track.mute ? " M" : "") + (track.solo ? " S" : "");
                if (part.engine.type == TrackType::Plugin) {
                    const auto* plugin = instrument::lv2_plugin(part.engine.plugin_uri);
                    v.rows[2] = plugin ? plugin->name : part.engine.plugin_uri;
                    v.rows[3] = "RX " + std::to_string(track.channel) + (part.voice == VoiceMode::Mono ? "  Mono retrigger" : "  Poly") +
                        (s.plugin_error(slot).empty() ? "" : "  Unavailable");
                    if (!s.plugin_error(slot).empty()) v.status = s.plugin_error(slot);
                    v.rows[4] = v.screen == Screen::RouteFx ? "K/B/N/M RX" : "K/B/N/M RX   5 Voice";
                    if (v.screen != Screen::RouteFx) {
                        v.rows[5] = "4 Assign   7 Sample file";
                        v.rows[6] = "8 Routing";
                    }
                    break;
                }
                const auto* patch = track.kind == TRACK_DRUM ? nullptr : lab_patch(track.patch);
                const std::string info[] = {"Receive channel " + std::to_string(track.channel), "Level " + std::to_string(track.level),
                    "Pan " + std::to_string(track.pan), "Voices " + std::to_string(track.voices), patch ? patch->name : d.name};
                v.rows[3] = info[field_ % 5];
                v.rows[4] = "F/X field   K/B/N/M value";
                if (v.screen != Screen::RouteFx) {
                    v.rows[5] = "P add LV2  B assign LV2  X type";
                    v.rows[6] = "Backspace deletes track";
                }
                break;
            }
        }
    });
    if (sequence_step) format_sequence_step(v, *sequence_step, prop_target_);
    if (confirming()) dialog_view(v);
    return v;
}
}
