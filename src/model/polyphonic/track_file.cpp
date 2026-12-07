// SPDX-License-Identifier: MIT
#include "track_file.h"
#include "project_file.h"
#include <cstring>
#include <iomanip>
#include <memory>
#include <sstream>
#include <unistd.h>

namespace model {
namespace {
constexpr char header[] = "ZEROACID TRACKS 6\n";

class Reader {
public:
    explicit Reader(FILE* file) : file_(file) {}
    bool row(const char* tag) {
        char line[1024];
        if (!std::fgets(line, sizeof line, file_) || !std::strchr(line, '\n')) return false;
        line_.clear();
        line_.str(line);
        std::string actual;
        return bool(line_ >> actual) && actual == tag;
    }
    template <size_t Size>
    bool midi_map(std::array<uint8_t, Size>& map) {
        for (auto& item : map) {
            int key;
            if (!(line_ >> key) || key < 0 || key > 128) return false;
            item = key;
        }
        line_ >> std::ws;
        return line_.eof();
    }
    template <typename... Fields>
    bool fields(Fields&&... fields) {
        if constexpr (sizeof...(fields) != 0) if (!(line_ >> ... >> fields)) return false;
        line_ >> std::ws;
        return line_.eof();
    }
private:
    FILE* file_;
    std::istringstream line_;
};

bool read_parts(FILE* file, const LabProject& settings, TrackProject& p) {
    Reader r(file);
    int song, loop;
    if (!r.row("timeline") || !r.fields(p.next_pattern, song, loop) || song < 0 || song > 1 || loop < 0 || loop > 1) return false;
    p.song = song;
    p.loop = loop;
    size_t content = 0;
    for (int index = 0; index < settings.track_count; ++index) {
        const int t = settings.order[index];
        auto& part = p.parts[t];
        int type, voice, chain, patterns, entries;
        if (!r.row("part") || !r.fields(part.owner, type, voice, part.selected, part.launch, chain,
                patterns, entries, std::quoted(part.engine.plugin_uri)) ||
            part.owner != settings.tracks[t].id || type < 0 || type > 3 || voice < 0 || voice > 1 ||
            chain < 0 || chain > 1 || patterns < 1 || patterns > track_patterns_max ||
            entries < 0 || entries > track_chain_max) return false;
        part.engine.type = static_cast<TrackType>(type);
        part.voice = static_cast<VoiceMode>(voice);
        part.use_chain = chain;
        if (!r.row("drum_input") || !r.midi_map(part.drum_input)) return false;
        for (int i = 0; i < patterns; ++i) {
            TrackPattern pattern;
            int notes, points;
            if (!r.row("pattern") || !r.fields(pattern.id, pattern.steps, notes, points, std::quoted(pattern.name)) ||
                notes < 0 || notes > track_notes_max || points < 0 || points > track_points_max) return false;
            content += notes + points;
            if (content > track_content_max) return false;
            for (int n = 0; n < notes; ++n) {
                TrackNote note{};
                int pitch, velocity;
                if (!r.row("note") || !r.fields(note.start, note.duration, pitch, velocity) ||
                    pitch < 0 || pitch > 127 || velocity < 1 || velocity > 127) return false;
                note.pitch = pitch;
                note.velocity = velocity;
                pattern.notes.push_back(note);
            }
            for (int n = 0; n < points; ++n) {
                int step, parameter, value;
                if (!r.row("point") || !r.fields(step, parameter, value) || step < 0 || step >= track_steps_max ||
                    parameter < 0 || parameter >= DRUM_CONTROLS || value < 0 || value > 127) return false;
                pattern.points.push_back({uint16_t(step), uint8_t(parameter), uint8_t(value)});
            }
            part.patterns.push_back(std::move(pattern));
        }
        for (int n = 0; n < entries; ++n) {
            ChainEntry e;
            if (!r.row("chain") || !r.fields(e.pattern, e.repeats)) return false;
            part.chain.push_back(e);
        }
    }
    int sections;
    if (!r.row("sections") || !r.fields(sections) || sections < 0 || sections > LAB_ENTRIES) return false;
    for (int i = 0; i < sections; ++i) {
        SongSection section;
        int count;
        if (!r.row("section") || !r.fields(section.steps, section.repeats, count, std::quoted(section.name)) ||
            count < 0 || count > LAB_TRACKS) return false;
        for (int n = 0; n < count; ++n) {
            SectionAssignment a{};
            int mode;
            if (!r.row("assign") || !r.fields(a.track, mode, a.pattern) || mode < 0 || mode > 3) return false;
            a.mode = static_cast<SectionMode>(mode);
            section.assignments.push_back(a);
        }
        p.sections.push_back(std::move(section));
    }
    return r.row("end") && r.fields() && std::fgetc(file) == EOF && !std::ferror(file);
}

bool write_parts(FILE* file, const LabProject& settings, const TrackProject& p) {
    std::ostringstream out;
    out << "timeline " << p.next_pattern << ' ' << p.song << ' ' << p.loop << '\n';
    for (int i = 0; i < settings.track_count; ++i) {
        const auto& part = p.parts[settings.order[i]];
        out << "part " << part.owner << ' ' << int(part.engine.type) << ' ' << int(part.voice) << ' '
            << part.selected << ' ' << part.launch << ' ' << part.use_chain << ' ' << part.patterns.size() << ' '
            << part.chain.size() << ' ' << std::quoted(part.engine.plugin_uri) << '\n';
        out << "drum_input";
        for (auto input : part.drum_input) out << ' ' << int(input);
        out << '\n';
        for (const auto& pattern : part.patterns) {
            out << "pattern " << pattern.id << ' ' << pattern.steps << ' ' << pattern.notes.size() << ' '
                << pattern.points.size() << ' ' << std::quoted(pattern.name) << '\n';
            for (auto n : pattern.notes)
                out << "note " << n.start << ' ' << n.duration << ' ' << int(n.pitch) << ' ' << int(n.velocity) << '\n';
            for (auto a : pattern.points)
                out << "point " << a.step << ' ' << int(a.parameter) << ' ' << int(a.value) << '\n';
        }
        for (auto e : part.chain) out << "chain " << e.pattern << ' ' << e.repeats << '\n';
    }
    out << "sections " << p.sections.size() << '\n';
    for (const auto& s : p.sections) {
        out << "section " << s.steps << ' ' << s.repeats << ' ' << s.assignments.size() << ' ' << std::quoted(s.name) << '\n';
        for (auto a : s.assignments) out << "assign " << a.track << ' ' << int(a.mode) << ' ' << a.pattern << '\n';
    }
    out << "end\n";
    const auto text = out.str();
    return std::fwrite(text.data(), 1, text.size(), file) == text.size();
}
}

const char* track_file_load(const std::filesystem::path& path, LabProject& settings, TrackProject& project) {
    const auto name = path.string();
    const auto close_file = [](FILE* file) { std::fclose(file); };
    std::unique_ptr<FILE, decltype(close_file)> file(std::fopen(name.c_str(), "r"), close_file);
    if (!file) return "Track project not found";
    char first[64];
    LabProject candidate{};
    TrackProject timeline;
    if (!std::fgets(first, sizeof first, file.get()) || std::strcmp(first, header)) return "Expected a v6 track project";
    if (!lab_read_track_settings(file.get(), &candidate) || !read_parts(file.get(), candidate, timeline) ||
        !timeline.valid(candidate)) return "Invalid track project";
    timeline.prepare();
    if (!lab_project_copy(&settings, &candidate)) return "Out of memory";
    project = std::move(timeline);
    return nullptr;
}

const char* track_file_save(const std::filesystem::path& path, const LabProject& settings, const TrackProject& p, bool replace) {
    if (!p.valid(settings)) return "Invalid track project";
    auto temp = (path.parent_path() / ".tracks-XXXXXX").string();
    const auto name = path.string();
    const int fd = mkstemp(temp.data());
    if (fd < 0) return "Cannot create track save";
    FILE* file = fdopen(fd, "w");
    bool ok = file && std::fputs(header, file) >= 0 && lab_write_track_settings(file, &settings) &&
        write_parts(file, settings, p) && !std::fflush(file) && !fsync(fd);
    if (file ? std::fclose(file) : close(fd)) ok = false;
    const char* error = nullptr;
    if (!ok) error = "Could not write track project";
    else if (replace ? std::rename(temp.c_str(), name.c_str()) : link(temp.c_str(), name.c_str()))
        error = "Could not install save (check for existing name)";
    unlink(temp.c_str());
    return error;
}
}
