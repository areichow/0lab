// SPDX-License-Identifier: MIT
#include "midi_import.h"

#include <fstream>
#include <functional>
#include <queue>
#include <unordered_map>
#include <string_view>

namespace model {
namespace {
constexpr size_t max_file_size = 16 * 1024 * 1024;
constexpr uint64_t window_ticks = uint64_t(track_steps_max) * LAB_STEP;
constexpr uint64_t max_import_ticks = window_ticks * track_patterns_max;

struct MidiReader {
    std::string_view bytes;
    bool invalid = false;

    std::string_view take(size_t size) {
        if (size > bytes.size()) { invalid = true; return {}; }
        const auto data = bytes.substr(0, size);
        bytes.remove_prefix(size);
        return data;
    }
    unsigned integer(size_t size) {
        unsigned value = 0;
        for (auto byte : take(size)) value = (value << 8) | uint8_t(byte);
        return value;
    }
    unsigned variable() {
        unsigned value = 0;
        for (int i = 0; i < 4; ++i) {
            const auto byte = integer(1);
            value = (value << 7) | (byte & 127);
            if (byte < 128) return value;
        }
        invalid = true;
        return 0;
    }
};

uint64_t project_tick(uint64_t tick, MidiImport& midi, bool count_rounding = false) {
    if (tick > (max_import_ticks * midi.division) / PHRASE_BEAT)
        return max_import_ticks + 1;
    const auto scaled = tick * PHRASE_BEAT;
    if (count_rounding && scaled % midi.division) ++midi.rounded_times;
    return (scaled + midi.division / 2) / midi.division;
}

bool read_track(MidiReader reader, MidiImport& midi, MidiImport::Source& source, size_t& note_count,
                std::string& error) {
    // MIDI pairs note on/off in source-track, channel and pitch order.
    std::unordered_map<unsigned, std::deque<size_t>> active;
    uint64_t tick = 0;
    unsigned running = 0;
    while (!reader.invalid && !reader.bytes.empty()) {
        tick += reader.variable();
        if (reader.invalid || reader.bytes.empty()) break;
        unsigned status = uint8_t(reader.bytes.front());
        if (status >= 128) {
            reader.take(1);
            running = status < 0xf0 ? status : 0;
        } else status = running;
        if (status == 0xff) {
            const auto type = reader.integer(1);
            const auto size = reader.variable();
            MidiReader data{reader.take(size)};
            if (reader.invalid) break;
            if (type == 0x2f) {
                if (size || !reader.bytes.empty()) break;
                if (!active.empty()) {
                    error = "Missing Note Off at end of track";
                    return false;
                }
                midi.end = std::max(midi.end, project_tick(tick, midi, true));
                return true;
            }
            const auto time = project_tick(tick, midi);
            if (type == 3 && source.name.empty() && size) {
                for (const auto byte : data.bytes.substr(0, 28))
                    source.name += byte >= 32 && byte <= 126 ? char(byte) : '?';
            } else if (type == 0x51) {
                const auto tempo = data.integer(3);
                if (size != 3 || !tempo) break;
                midi.tempos.push_back({time, tempo});
            } else if (type == 0x58) {
                const auto numerator = data.integer(1);
                const auto power = data.integer(1);
                if (size != 4 || !numerator || power > 31) break;
                midi.meters.push_back({time, numerator, 1u << power});
            } else ++midi.ignored_metadata;
            continue;
        }
        if (status == 0xf0 || status == 0xf7) {
            const auto size = reader.variable();
            reader.take(size);
            ++midi.ignored_messages;
            continue;
        }
        if (status < 0x80 || status >= 0xf0) break;
        const auto kind = status >> 4;
        const auto a = reader.integer(1);
        const auto b = kind == 0xc || kind == 0xd ? 0 : reader.integer(1);
        if (reader.invalid || a >= 128 || b >= 128) break;
        if (kind != 8 && kind != 9) { ++midi.ignored_messages; continue; }
        const auto key = (status & 15) * 128 + a;
        const auto time = project_tick(tick, midi, true);
        if (kind == 9 && b) {
            if (++note_count > track_content_max) { error = "MIDI note capacity exceeded"; return false; }
            active[key].push_back(source.notes.size());
            source.notes.push_back({time, 0, uint8_t(a), uint8_t(b)});
        } else {
            const auto held = active.find(key);
            if (held == active.end()) { error = "Note Off without a matching Note On"; return false; }
            source.notes[held->second.front()].end = time;
            held->second.pop_front();
            if (held->second.empty()) active.erase(held);
        }
    }
    error = "Malformed MIDI track or missing End of Track";
    return false;
}

std::string track_label(int position, const LabProject& settings) {
    return "Track " + std::to_string(position + 1) + " " + settings.tracks[settings.order[position]].name;
}
}

std::optional<MidiImport> read_midi_import(const std::filesystem::path& path, std::string& error) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size < 14 || size > std::streamoff(max_file_size)) {
        error = "Cannot read MIDI (expected 14 bytes to 16 MiB)";
        return {};
    }
    std::string bytes(static_cast<size_t>(size), '\0');
    if (!file.seekg(0).read(bytes.data(), size)) {
        error = "Could not read MIDI file";
        return {};
    }

    MidiReader file_data{bytes};
    const auto header_id = file_data.integer(4);
    const auto header_size = file_data.integer(4);
    MidiReader header{file_data.take(header_size)};
    const auto format = header.integer(2);
    const auto tracks = header.integer(2);
    MidiImport midi;
    midi.division = uint16_t(header.integer(2));
    if (header_id != 0x4d546864 || file_data.invalid || header.invalid || !tracks ||
        (format == 0 && tracks != 1)) {
        error = "Invalid Standard MIDI File header";
        return {};
    }
    if (format > 1 || !midi.division || midi.division >= 0x8000) {
        error = "MIDI requires format 0 or 1 and PPQN timing";
        return {};
    }

    size_t notes = 0;
    while (!file_data.invalid && !file_data.bytes.empty()) {
        const auto id = file_data.integer(4);
        const auto length = file_data.integer(4);
        const auto chunk = file_data.take(length);
        if (file_data.invalid) break;
        if (id != 0x4d54726b) { ++midi.ignored_metadata; continue; }
        if (midi.sources.size() >= tracks) {
            error = "MIDI contains more tracks than declared";
            return {};
        }
        auto& source = midi.sources.emplace_back();
        if (!read_track({chunk}, midi, source, notes, error)) {
            error = "Source " + std::to_string(midi.sources.size()) + ": " + error;
            return {};
        }
    }
    if (file_data.invalid || !file_data.bytes.empty() || midi.sources.size() != tracks) {
        error = "MIDI track count or chunk length mismatch";
        return {};
    }
    const auto sort_by_time = [](auto& entries) {
        std::stable_sort(entries.begin(), entries.end(), [](auto a, auto b) { return a.tick < b.tick; });
    };
    sort_by_time(midi.tempos);
    sort_by_time(midi.meters);
    return midi;
}

int build_midi_import(const MidiImport& midi, const std::vector<TrackId>& destinations, bool full,
                      LabProject& settings, TrackProject& project, std::string& error, bool* shared_gates) {
    if (midi.end > max_import_ticks) {
        error = "MIDI span exceeds " + std::to_string(track_patterns_max) + " pattern windows";
        return 0;
    }
    const auto windows = std::max<uint64_t>(1, (midi.end + window_ticks - 1) / window_ticks);
    if (!full && destinations.size() != midi.sources.size()) {
        error = "Invalid MIDI mapping";
        return 0;
    }

    const int existing_tracks = settings.track_count;
    std::array<std::vector<const MidiImport::Note*>, LAB_TRACKS> merged;
    std::bitset<LAB_TRACKS> used;
    int new_track = -1;
    for (size_t i = 0; i < midi.sources.size(); ++i) {
        int slot = -1;
        const bool append = full && i >= size_t(existing_tracks);
        const bool use_new = !full && destinations[i] == midi_import_new_track;
        if (append || (use_new && new_track < 0)) {
            const auto name = "MIDI " + std::to_string(append ? i + 1 : size_t(existing_tracks) + 1);
            slot = lab_track_add(&settings, ENGINE_MIDI, name.c_str(), -1);
            if (slot < 0) {
                error = "External MIDI track capacity at source " + std::to_string(i + 1);
                return 0;
            }
            if (use_new) new_track = slot;
        } else if (use_new) {
            slot = new_track;
        } else {
            if (!full && !destinations[i]) continue;
            slot = full ? settings.order[i] : lab_track_find(&settings, destinations[i]);
            if (slot < 0) { error = "A mapped destination no longer exists"; return 0; }
        }
        used.set(slot);
        for (const auto& note : midi.sources[i].notes) merged[slot].push_back(&note);
    }
    if (used.none()) { error = "Choose a destination and a source track"; return 0; }
    bool overlaps = false;
    size_t room = project.content_room();
    int patterns = 0;
    for (int pos = 0; pos < settings.track_count; ++pos) {
        const int slot = settings.order[pos];
        if (!used[slot]) continue;
        auto& part = project.parts[slot];
        const bool added = pos >= existing_tracks;
        if (added) {
            part.owner = settings.tracks[slot].id;
            part.engine.type = TrackType::Midi;
        }
        const auto fail = [&](const std::string& reason) {
            error = track_label(pos, settings) + ": " + reason;
            return 0;
        };
        if (part.patterns.size() + windows > track_patterns_max) return fail("Pattern bank full");
        const auto selected = part.selected;
        const auto first = part.patterns.size();
        for (uint64_t w = 0; w < windows; ++w) {
            const auto length = std::min(window_ticks, midi.end - w * window_ticks);
            const int steps = std::max<uint64_t>(1, (length + LAB_STEP - 1) / LAB_STEP);
            const auto name = "Import " + std::to_string(first + w + 1);
            const auto id = project.create(part.owner, name, steps);
            if (!id) return fail("Cannot allocate pattern IDs");
            auto& pattern = part.patterns.back();
            pattern.quantized = false;
            pattern.straight_time = true;
            if (!w && added) part.launch = id;
        }
        part.selected = added ? part.launch : selected;

        auto& notes = merged[slot];
        std::stable_sort(notes.begin(), notes.end(), [](auto a, auto b) { return a->start < b->start; });
        std::array<uint64_t, 128> ends{};
        std::priority_queue<uint64_t, std::vector<uint64_t>, std::greater<uint64_t>> active_ends;
        const bool drums = part.engine.type == TrackType::Drums;
        for (const auto* note : notes) {
            const auto where = " at step " + std::to_string(note->start / LAB_STEP + 1);
            if (note->end <= note->start) return fail("Unrepresentable note length" + where);
            if (!drums) {
                while (!active_ends.empty() && active_ends.top() <= note->start) active_ends.pop();
                if (active_ends.size() >= track_sequence_holds_max) return fail("Too many held notes" + where);
                active_ends.push(note->end);
                overlaps |= ends[note->pitch] > note->start;
                ends[note->pitch] = std::max(ends[note->pitch], note->end);
            }
            if (drums && instrument_voice(lab_descriptor(&settings, slot), note->pitch) < 0)
                return fail("No drum lane for MIDI note " + std::to_string(note->pitch) + where);

            for (auto start = note->start; start < note->end;) {
                const auto index = start / window_ticks;
                const auto end = std::min(note->end, (index + 1) * window_ticks);
                auto& pattern = part.patterns[first + index];
                uint8_t ties = 0;
                if (start != note->start) {
                    ties |= TieIn;
                    pattern.continued_from = part.patterns[first + index - 1].id;
                }
                if (end != note->end) {
                    if (drums && !part.pcm_active) return fail("Drum note crosses split" + where);
                    ties |= TieOut;
                    pattern.continues_to = part.patterns[first + index + 1].id;
                }
                if (pattern.notes.size() >= track_notes_max || !room)
                    return fail("Note capacity in window " + std::to_string(index + 1));
                --room;
                pattern.notes.push_back({uint32_t(start % window_ticks), uint32_t(end - start), note->pitch, note->velocity, ties});
                start = end;
            }
        }
        for (size_t i = first; i < part.patterns.size(); ++i) part.patterns[i].prepare();
        patterns += int(windows);
    }
    if (!project.valid(settings)) { error = "Import exceeds project limits"; return 0; }
    if (shared_gates) *shared_gates = overlaps;
    return patterns;
}

} // namespace model
