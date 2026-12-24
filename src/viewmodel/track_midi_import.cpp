// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"

namespace viewmodel {
using namespace model;

namespace {
constexpr const char* modes[]{"One Track", "Multiple Tracks", "Full Import"};
}

void TrackViewModel::start_midi_import(const FileEntry& entry) {
    app_.wav_audition().stop();
    if (!file_unchanged(entry)) return;
    auto midi = read_midi_import(entry.path, file_notice_);
    if (!midi || !file_unchanged(entry)) {
        setup_notice_ = SetupNotice{file_notice_, SetupNotice::Error};
        return;
    }

    auto& dialog = midi_import_.emplace();
    dialog.name = entry.path.filename().string();
    dialog.midi = std::move(*midi);
    dialog.included.assign(dialog.midi.sources.size(), 1);
    dialog.mapped.resize(dialog.midi.sources.size());
    app_.inspect_polyphonic([&](const auto& session) {
        const auto& settings = session.seq.project;
        for (int i = 0; i < settings.track_count; ++i) {
            const auto& track = settings.tracks[settings.order[i]];
            dialog.destinations.push_back({track.id, std::to_string(i + 1) + " " + track.name});
        }
    });
}

void TrackViewModel::prepare_midi_import() {
    auto& dialog = *midi_import_;
    auto mapped = dialog.mapped;
    const bool full = dialog.mode == MidiImportDialog::Mode::Full;
    if (dialog.mode == MidiImportDialog::Mode::One) {
        const auto destination = dialog.target ? dialog.destinations[dialog.target - 1].id : midi_import_new_track;
        for (size_t i = 0; i < mapped.size(); ++i) mapped[i] = dialog.included[i] ? destination : 0;
    }

    auto candidate = std::make_unique<MidiImportDialog::Candidate>();
    bool copied = false;
    app_.inspect_polyphonic([&](const auto& session) {
        if (!session.tracks || session.track_transport.taking() || session.track_transport.pending_take() ||
            session.sample_pending()) {
            dialog.notice = "Finish the take or sample load first";
            return;
        }
        const auto& settings = session.seq.project;
        if (full) {
            bool same_order = size_t(settings.track_count) == dialog.destinations.size();
            for (int i = 0; same_order && i < settings.track_count; ++i)
                same_order = settings.tracks[settings.order[i]].id == dialog.destinations[i].id;
            if (!same_order) { dialog.notice = "Project order changed. Reopen import."; return; }
        }
        candidate->settings = settings;
        candidate->project = *session.tracks;
        candidate->revision = session.seq.revision;
        copied = true;
    });
    if (!copied) return;
    const int before = candidate->settings.track_count;
    bool shared_gates = false;
    candidate->patterns = build_midi_import(dialog.midi, mapped, full, candidate->settings,
                                           candidate->project, dialog.notice, &shared_gates);
    if (!candidate->patterns) return;

    auto& summary = dialog.summary;
    summary.clear();
    const auto& midi = dialog.midi;
    const int appended = candidate->settings.track_count - before;
    summary.push_back(std::to_string(candidate->patterns) + " new patterns, " + std::to_string(appended) + " MIDI tracks");
    summary.push_back("Uses project tempo and 4/4 grid");
    summary.push_back("Source MIDI channels use destination routing");
    if (shared_gates) summary.push_back("Same-pitch overlaps share a playback gate");
    if (dialog.mode == MidiImportDialog::Mode::One && !dialog.target)
        summary.push_back("New MIDI track starts without an output port");
    if (midi.ignored_messages) {
        summary.push_back("Omit " + std::to_string(midi.ignored_messages) + " non-note MIDI messages");
        summary.push_back("CC, program, bend, pressure and SysEx");
    }
    if (midi.ignored_metadata)
        summary.push_back("Omit " + std::to_string(midi.ignored_metadata) + " other metadata items");
    if (midi.rounded_times) summary.push_back("Round " + std::to_string(midi.rounded_times) + " times to project ticks");
    if (midi.tempos.empty()) summary.push_back("Source tempo default: 120 BPM");
    if (midi.meters.empty()) summary.push_back("Source meter default: 4/4");
    dialog.candidate = std::move(candidate);
    dialog.mapping_row = dialog.row;
    dialog.mapping_first = dialog.first;
    dialog.stage = MidiImportDialog::Stage::Review;
    dialog.row = dialog.first = 0;
    dialog.notice.clear();
}

void TrackViewModel::commit_midi_import() {
    auto& dialog = *midi_import_;
    auto& candidate = *dialog.candidate;
    bool committed = false;
    app_.with_polyphonic([&](auto& session) {
        if (session.seq.revision != candidate.revision || session.track_transport.taking() ||
            session.track_transport.pending_take() || session.sample_pending()) {
            dialog.notice = "Project changed. Esc to recheck mapping.";
            return;
        }
        committed = session.restore_live_project(candidate.settings, std::move(candidate.project),
                                                  dialog.notice, nullptr, true);
        if (committed) session.history.describe_midi_import();
        else {
            dialog.stage = MidiImportDialog::Stage::Mapping;
            dialog.row = dialog.mapping_row;
            dialog.first = dialog.mapping_first;
        }
    });
    if (committed) {
        status_ = file_notice_ = "Imported " + std::to_string(candidate.patterns) + " patterns";
        setup_notice_ = SetupNotice{file_notice_, SetupNotice::Success};
        midi_import_.reset();
    }
}

void TrackViewModel::midi_import_input(app::InputCommand command) {
    using app::InputAction;
    using Stage = MidiImportDialog::Stage;
    using Mode = MidiImportDialog::Mode;
    auto& dialog = *midi_import_;
    if (command.action == InputAction::Unwind) {
        if (dialog.stage != Stage::Review) midi_import_.reset();
        else {
            dialog.candidate.reset();
            dialog.stage = Stage::Mapping;
            dialog.row = dialog.mapping_row;
            dialog.first = dialog.mapping_first;
            dialog.notice.clear();
        }
        return;
    }
    if (command.action != InputAction::Steer && command.action != InputAction::PageStep) return;
    const int key = command.value;
    if (command.action == InputAction::Steer && key == '\n') {
        if (dialog.stage == Stage::Review) commit_midi_import();
        else if (dialog.stage == Stage::Mapping) prepare_midi_import();
        else {
            dialog.mode = Mode(dialog.row);
            dialog.stage = Stage::Mapping;
            dialog.row = dialog.first = 0;
        }
        return;
    }

    const bool one = dialog.mode == Mode::One;
    if (dialog.stage == Stage::Mapping && (key == 'z' || key == 'c')) {
        const int delta = key == 'z' ? -1 : 1;
        const int count = int(dialog.destinations.size());
        if (one && dialog.row == 0) dialog.target = (dialog.target + delta + count + 1) % (count + 1);
        else if (one) dialog.included[dialog.row - 1] ^= 1;
        else if (dialog.mode == Mode::Multiple) {
            auto& id = dialog.mapped[dialog.row];
            const auto match = std::find_if(dialog.destinations.begin(), dialog.destinations.end(),
                [&](const auto& track) { return track.id == id; });
            const int index = match == dialog.destinations.end() ? 0 : int(match - dialog.destinations.begin()) + 1;
            const int next = (index + delta + count + 1) % (count + 1);
            id = next ? dialog.destinations[next - 1].id : 0;
        }
        dialog.notice.clear();
        return;
    }

    const int count = dialog.stage == Stage::Mode ? 3 : dialog.stage == Stage::Review ? dialog.review_rows() :
        int(dialog.midi.sources.size()) + int(one);
    const int delta = key == 'f' ? -1 : key == 'x' ? 1 : 0;
    dialog.row = command.action == InputAction::PageStep ? command.page_target(dialog.row, count - 1, FileOverlayView::kVisibleRows) :
        std::clamp(dialog.row + delta, 0, std::max(0, count - 1));
    dialog.first = std::clamp(dialog.first, std::max(0, dialog.row - FileOverlayView::kVisibleRows + 1), dialog.row);
}

void TrackViewModel::midi_import_view(FileOverlayView& view) const {
    using Stage = MidiImportDialog::Stage;
    using Mode = MidiImportDialog::Mode;
    const auto& dialog = *midi_import_;
    const bool one = dialog.mode == Mode::One;
    view.title = dialog.stage == Stage::Mode ? "MIDI IMPORT" :
        dialog.stage == Stage::Review ? "REVIEW MIDI IMPORT" : modes[int(dialog.mode)];
    view.subtitle = dialog.name;
    view.notice = dialog.notice;
    view.first = dialog.first;
    view.focus = dialog.row - dialog.first;
    if (dialog.stage == Stage::Mode) {
        view.total = 3;
        std::copy_n(modes, view.total, view.rows.begin());
        view.hint = "F/X choose     Enter select     Esc CANCEL";
        return;
    }
    if (dialog.stage == Stage::Review) {
        view.total = dialog.review_rows();
        const auto beat = [](uint64_t tick) {
            const auto hundredths = tick * 100 / PHRASE_BEAT;
            const auto fraction = hundredths % 100;
            return " at +" + std::to_string(hundredths / 100) + "." +
                (fraction < 10 ? "0" : "") + std::to_string(fraction) + " qn";
        };
        for (int i = 0; i < FileOverlayView::kVisibleRows && view.first + i < view.total; ++i) {
            size_t index = view.first + i;
            if (index < dialog.summary.size()) {
                view.rows[i] = dialog.summary[index];
                continue;
            }
            index -= dialog.summary.size();
            if (index < dialog.midi.tempos.size()) {
                const auto& tempo = dialog.midi.tempos[index];
                const auto bpm10 = uint64_t(600000000) / tempo.micros_per_beat;
                view.rows[i] = "Tempo " + std::to_string(bpm10 / 10) + "." + std::to_string(bpm10 % 10) +
                    " BPM" + beat(tempo.tick);
            } else {
                const auto& meter = dialog.midi.meters[index - dialog.midi.tempos.size()];
                view.rows[i] = "Meter " + std::to_string(meter.numerator) + "/" +
                    std::to_string(meter.denominator) + beat(meter.tick);
            }
        }
        view.hint = "F/X details   Esc CANCEL   Enter DO IT";
        return;
    }
    view.total = int(dialog.midi.sources.size()) + int(one);
    view.hint = dialog.mode == Mode::Full ? "F/X tracks    Enter review    Esc CANCEL" :
        "F/X rows   Z/C change   Enter review   Esc";
    for (int i = 0; i < FileOverlayView::kVisibleRows && view.first + i < view.total; ++i) {
        const int row = view.first + i;
        if (one && !row) {
            view.rows[i] = dialog.target ? "To " + dialog.destinations[dialog.target - 1].label : "To New MIDI track";
            continue;
        }
        const int source = row - int(one);
        const auto& track = dialog.midi.sources[source];
        const auto label = std::to_string(source + 1) + " " +
            (track.name.empty() ? "Track" : track.name.substr(0, 14)) +
            (track.notes.empty() ? " (no notes)" : "");
        if (one) view.rows[i] = std::string(dialog.included[source] ? "[x] " : "[ ] ") + label;
        else if (dialog.mode == Mode::Full)
            view.rows[i] = (source < int(dialog.destinations.size()) ? dialog.destinations[source].label : "New MIDI") +
                           " <- " + label;
        else {
            const auto id = dialog.mapped[source];
            const auto match = std::find_if(dialog.destinations.begin(), dialog.destinations.end(),
                [&](const auto& target) { return id == target.id; });
            view.rows[i] = (match == dialog.destinations.end() ? "Skip" : match->label) + " <- " + label;
        }
    }
}

} // namespace viewmodel
