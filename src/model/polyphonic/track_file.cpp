// SPDX-License-Identifier: MIT
#include "track_file.h"
#include "../pcm_samples.h"
#include <fstream>
#include "project_file.h"
#include <cstring>
#include <cmath>
#include <limits>
#include <locale>
#include <iomanip>
#include <memory>
#include <sstream>
#include <unistd.h>

namespace model {
namespace {
constexpr char header[] = "ZEROACID TRACKS 16\n";
constexpr char control_header[] = "ZEROACID TRACKS 23\n";
constexpr char i2c_header[] = "ZEROACID TRACKS 22\n";
constexpr char pcm_header[] = "ZEROACID TRACKS 21\n";
constexpr char probability_header[] = "ZEROACID TRACKS 20\n";
constexpr char audio_header[] = "ZEROACID TRACKS 19\n";
constexpr char ties_header[] = "ZEROACID TRACKS 18\n";
constexpr char dx7_header[] = "ZEROACID TRACKS 17\n";
constexpr char input_quantize_header[] = "ZEROACID TRACKS 15\n";
constexpr char master_header[] = "ZEROACID TRACKS 14\n";
constexpr char keyboard_header[] = "ZEROACID TRACKS 13\n";
constexpr char transpose_header[] = "ZEROACID TRACKS 12\n";
constexpr char drum_out_header[] = "ZEROACID TRACKS 11\n";
constexpr char macro_header[] = "ZEROACID TRACKS 10\n";
constexpr char fx_header[] = "ZEROACID TRACKS 9\n";
constexpr char expressive_header[] = "ZEROACID TRACKS 8\n";
constexpr char lv2_header[] = "ZEROACID TRACKS 7\n";
constexpr char legacy_header[] = "ZEROACID TRACKS 6\n";

class Reader {
public:
    explicit Reader(FILE* file) : file_(file) { line_.imbue(std::locale::classic()); }
    template<class Bytes>
    bool blob(Bytes& bytes) {
        return std::fread(bytes.data(), 1, bytes.size(), file_) == bytes.size() && std::fgetc(file_) == '\n';
    }
    bool blob(std::vector<uint8_t>& bytes, size_t size) {
        bytes.resize(size);
        return blob(bytes);
    }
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
    bool read(Fields&&... fields) { return bool((line_ >> ... >> fields)); }
    bool at_end() { line_ >> std::ws; return line_.eof(); }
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

bool read_state(Reader& r, instrument::Lv2State& state, unsigned properties, unsigned assets, size_t& combined_assets) {
    if (properties > 1024 || assets > 32) return false;
    size_t property_bytes = 0;
    for (unsigned i = 0; i < properties; ++i) {
        instrument::Lv2Property property;
        unsigned size;
        if (!r.row("state") || !r.fields(std::quoted(property.key), std::quoted(property.type), property.flags, size) ||
            !size || size > instrument::lv2_state_max - property_bytes || !r.blob(property.bytes, size)) return false;
        property_bytes += size;
        state.properties.push_back(std::move(property));
    }
    size_t asset_bytes = 0;
    for (unsigned i = 0; i < assets; ++i) {
        instrument::Lv2Asset asset;
        unsigned size;
        if (!r.row("asset") || !r.fields(std::quoted(asset.name), size) ||
            !size || size > instrument::lv2_asset_max - asset_bytes ||
            size > 32 * 1024 * 1024 - combined_assets || !r.blob(asset.bytes, size)) return false;
        asset_bytes += size;
        combined_assets += size;
        state.assets.push_back(std::move(asset));
    }
    return true;
}
bool read_plugin(Reader& r, TrackPart& part, size_t& combined_assets) {
    unsigned controls, properties, assets;
    if (!r.row("plugin") || !r.fields(controls, part.plugin_bank, properties, assets) ||
        controls > track_engine_parameters_max) return false;
    for (unsigned i = 0; i < controls; ++i) {
        PluginControl control;
        float value;
        int base;
        if (!r.row("control") || !r.fields(std::quoted(control.symbol), base, value, control.cc) ||
            (base != 0 && base != 1) || !std::isfinite(value)) return false;
        if (base) control.base = value;
        part.plugin_controls.push_back(std::move(control));
    }
    return read_state(r, part.plugin_state, properties, assets, combined_assets);
}

bool read_routes(Reader& r, TrackPart& part, bool i2c_field) {
    unsigned count;
    if (!r.row("cc_routes") || !r.fields(count) || count > unsigned(cc_routes_max)) return false;
    for (unsigned i = 0; i < count; ++i) {
        unsigned address, cc, channel, scope, source_kind = 0;
        std::string source;
        CcRoute route;
        const bool ok = i2c_field
            ? (r.row("cc_route") && r.fields(address, cc, channel, scope, route.depth, route.offset, std::quoted(source), source_kind))
            : (r.row("cc_route") && r.fields(address, cc, channel, scope, route.depth, route.offset, std::quoted(source)));
        if (!ok || address >= unsigned(track_parameters_max) || cc > 255 || channel > 255 ||
            scope > unsigned(CcRouteScope::Global) || source_kind > unsigned(CcRouteSource::I2cEncoder) ||
            source.size() >= route.source.size() || source.find('\0') != source.npos) return false;
        route.address = uint16_t(address);
        route.cc = uint8_t(cc);
        route.channel = uint8_t(channel);
        route.scope = static_cast<CcRouteScope>(scope);
        route.source_kind = static_cast<CcRouteSource>(source_kind);
        std::copy(source.begin(), source.end(), route.source.begin());
        if (!valid_cc_route(route) || part.cc_routes.find(route.address) || !part.cc_routes.set(route)) return false;
    }
    return true;
}

bool read_fx(Reader& r, TrackPart& part, size_t& asset_bytes, bool macro_cc, bool routes, bool i2c_field) {
    for (auto& fx : part.fx_slots) {
        unsigned kind, id, count, properties, assets;
        if (!r.row("fx") || !r.read(kind, id, std::quoted(fx.lv2_uri), fx.bypassed, count, properties, assets) ||
            kind > unsigned(instrument::FxKind::Lv2Effect) || id > unsigned(instrument::InternalFxId::BitcrushEq) ||
            count > instrument::kFxMaxParams) return false;
        fx.kind = static_cast<instrument::FxKind>(kind);
        fx.internal_id = static_cast<instrument::InternalFxId>(id);
        fx.params.resize(count);
        for (auto& value : fx.params) if (!r.read(value) || !std::isfinite(value)) return false;
        if (!r.fields() || !read_state(r, fx.lv2_state, properties, assets, asset_bytes)) return false;
    }
    if (macro_cc && !routes) for (auto& row : part.fx_cc)
        if (!r.row("fx_cc") || !r.midi_map(row)) return false;
    for (auto& macro : part.macros) {
        unsigned source, slot, param;
        if (!r.row("macro") || !r.fields(source, slot, param) || source > unsigned(macro_cc ? MacroBinding::Source::Unmapped : MacroBinding::Source::FxSlot) ||
            slot >= instrument::kTrackFxSlots || param >= track_engine_parameters_max) return false;
        macro = {static_cast<MacroBinding::Source>(source), uint8_t(slot), uint16_t(param)};
    }
    return !routes || read_routes(r, part, i2c_field);
}

bool read_parts(FILE* file, const LabProject& settings, TrackProject& p, bool legacy, bool expressive,
                bool fx, bool macro_cc, bool drum_out, bool transpose_field, bool keyboard_field, bool master_field,
                bool input_quantize_field, bool routes_field, bool dx7_field, bool ties_field, bool audio_field, bool probability_field, bool i2c_field, bool control_field) {
    Reader r(file);
    int song, loop;
    if (!r.row("timeline") || !r.fields(p.next_pattern, song, loop) || song < 0 || song > 1 || loop < 0 || loop > 1) return false;
    p.song = song;
    p.loop = loop;
    if (keyboard_field) {
        int scale;
        if (!r.row("keyboard") || !r.fields(p.keyboard.root, scale, p.keyboard.octave)) return false;
        p.keyboard.scale = static_cast<PlayScale>(scale);
        if (!p.keyboard.valid()) return false;
    }
    if (master_field) {
        int master = 0;
        if (!r.row("master") || !r.fields(master) ||
            master < track_master_level_min || master > track_master_level_max) return false;
        p.master_level = master;
    }
    if (input_quantize_field) {
        int iq = 0;
        if (!r.row("input_quantize") || !r.fields(iq) ||
            iq < 0 || iq > int(InputQuantize::ThirtySecond)) return false;
        p.input_quantize = static_cast<InputQuantize>(iq);
    }
    size_t content = 0, asset_bytes = 0;
    for (int index = 0; index < settings.track_count; ++index) {
        const int t = settings.order[index];
        auto& part = p.parts[t];
        int type, voice, chain, patterns, entries;
        if (!r.row("part") || !r.fields(part.owner, type, voice, part.selected, part.launch, chain,
                patterns, entries, std::quoted(part.engine.plugin_uri)) ||
            part.owner != settings.tracks[t].id || type < 0 || type > (audio_field ? 4 : 3) || voice < 0 || voice > 1 ||
            chain < 0 || chain > 1 || patterns < 1 || patterns > track_patterns_max ||
            entries < 0 || entries > track_chain_max) return false;
        part.engine.type = static_cast<TrackType>(type);
        part.pcm_active = settings.tracks[t].engine == ENGINE_PCM;
        part.voice = static_cast<VoiceMode>(voice);
        part.use_chain = chain;
        if (expressive && (!r.row("capture") || !r.fields(part.quantized))) return false;
        if (transpose_field) {
            int transpose = 0;
            if (!r.row("transpose") || !r.fields(transpose) ||
                transpose < track_transpose_min || transpose > track_transpose_max) return false;
            part.transpose = static_cast<int8_t>(transpose);
        }
        if (input_quantize_field) {
            int part_iq = 0;
            if (!r.row("part_quantize") || !r.fields(part_iq) ||
                part_iq < 0 || part_iq > int(TrackInputQuantize::ThirtySecond)) return false;
            part.input_quantize = static_cast<TrackInputQuantize>(part_iq);
        }
        if (dx7_field) {
            bool has_voice = false;
            if (!r.row("dx7_voice") || !r.fields(has_voice)) return false;
            if (has_voice && !r.blob(part.dx7_voice.emplace())) return false;
        }
        if (!r.row("drum_input") || !r.midi_map(part.drum_input)) return false;
        if (drum_out) {
            std::string port;
            int channel;
            auto& route = part.drum_route;
            if (!r.row("drum_port") || !r.fields(std::quoted(port), channel) ||
                port.size() >= route.port.size() || port.find('\0') != port.npos || channel < 1 || channel > 16 ||
                !r.row("drum_output") || !r.midi_map(route.notes)) return false;
            std::copy(port.begin(), port.end(), route.port.begin());
            route.channel = channel;
        }
        if (part.engine.type == TrackType::Plugin) {
            if (!legacy && !read_plugin(r, part, asset_bytes)) return false;
            if (legacy) for (int cc = 0; cc < LAB_MIDI_CCS; ++cc)
                part.plugin_controls.push_back({"legacy_cc_" + std::to_string(cc), {}, 0});
        }
        if (fx && !read_fx(r, part, asset_bytes, macro_cc, routes_field, i2c_field)) return false;
        for (int i = 0; i < patterns; ++i) {
            TrackPattern pattern;
            int notes, points;
            if (!r.row("pattern") || !r.fields(pattern.id, pattern.steps, notes, points, std::quoted(pattern.name)) ||
                notes < 0 || notes > track_notes_max || points < 0 || points > track_points_max) return false;
            if (expressive && (!r.row("timing") || !r.fields(pattern.quantized, pattern.straight_time))) return false;
            if (ties_field && (!r.row("ties") || !r.fields(pattern.continued_from, pattern.continues_to))) return false;
            if (audio_field && part.engine.type == TrackType::Audio) {
                int loop_flag = 0;
                if (!r.row("audio") || !r.read(std::quoted(pattern.audio.path), pattern.audio.start_frame,
                        pattern.audio.end_frame, pattern.audio.loop_start, pattern.audio.loop_end, loop_flag) ||
                    (loop_flag != 0 && loop_flag != 1)) return false;
                pattern.audio.loop = loop_flag != 0;
                float sbpm = 0.0f;
                int stretch_val = 0;
                if (r.read(sbpm, stretch_val)) {
                    if (stretch_val < 0 || stretch_val > int(AudioStretchMode::Wsola) || !std::isfinite(sbpm)) return false;
                    pattern.audio.source_bpm = sbpm;
                    pattern.audio.stretch_mode = static_cast<AudioStretchMode>(stretch_val);
                }
                if (!r.fields()) return false;
            }
            content += notes + points;
            if (content > track_content_max) return false;
            for (int n = 0; n < notes; ++n) {
                TrackNote note{};
                int pitch, velocity;
                unsigned ties = 0, probability = 100;
                if (!r.row("note") || !(probability_field ? r.fields(note.start, note.duration, pitch, velocity, ties, probability) :
                    ties_field ? r.fields(note.start, note.duration, pitch, velocity, ties) :
                                            r.fields(note.start, note.duration, pitch, velocity)) ||
                    probability > 100 || ties > (TieIn | TieOut) ||
                    pitch < 0 || pitch > 127 || velocity < 1 || velocity > 127) return false;
                note.pitch = pitch;
                note.velocity = velocity;
                note.ties = uint8_t(ties);
                note.probability = uint8_t(probability);
                pattern.notes.push_back(note);
            }
            for (int n = 0; n < points; ++n) {
                uint32_t tick;
                int parameter;
                float value;
                if (!r.row("point") || !r.fields(tick, parameter, value) || tick >= unsigned(track_steps_max) * (expressive ? LAB_STEP : 1) ||
                    parameter < 0 || parameter >= (fx ? track_parameters_max : expressive ? track_cc_end : track_engine_parameters_max) || !std::isfinite(value)) return false;
                pattern.points.push_back({expressive ? tick : tick * LAB_STEP, uint16_t(parameter), value});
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
    if (i2c_field) {
        unsigned rcount = 0, ucount = 0;
        if (!r.row("i2c_midi_routes") || !r.fields(p.next_i2c_midi_route, rcount) ||
            rcount > unsigned(i2c_midi_routes_max)) return false;
        for (unsigned i = 0; i < rcount; ++i) {
            I2cMidiRoute route;
            std::string unit, port;
            unsigned dial, cc, channel;
            if (!r.row("i2c_midi_route") ||
                !r.fields(route.id, std::quoted(unit), dial, cc, channel, route.depth, route.offset, std::quoted(port)) ||
                dial > 255 || cc > 255 || channel > 255 ||
                unit.size() >= route.unit.size() || unit.find('\0') != unit.npos ||
                port.size() >= route.port.size() || port.find('\0') != port.npos) return false;
            route.dial = uint8_t(dial);
            route.cc = uint8_t(cc);
            route.channel = uint8_t(channel);
            std::copy(unit.begin(), unit.end(), route.unit.begin());
            std::copy(port.begin(), port.end(), route.port.begin());
            if (!valid_i2c_midi_route(route) || !p.i2c_midi_routes.add(route)) return false;
        }
        if (!r.row("i2c_units") || !r.fields(ucount) || ucount > unsigned(i2c_unit_prefs_max)) return false;
        for (unsigned i = 0; i < ucount; ++i) {
            std::string unit;
            unsigned step;
            if (!r.row("i2c_unit") || !r.read(std::quoted(unit), step) ||
                unit.size() >= LAB_MIDI_PORT || unit.find('\0') != unit.npos ||
                !p.i2c_unit_prefs.set(unit.c_str(), uint8_t(step))) return false;
            if (!r.at_end()) {
                for (int d = 0; d < LAB_ENCODERS; ++d) {
                    uint32_t color = 0;
                    if (!r.read(color) || !p.i2c_unit_prefs.set_color(unit.c_str(), d, color)) return false;
                }
                if (!r.fields()) return false;
            }
        }
    }
    if (control_field) {
        unsigned bcount = 0;
        if (!r.row("control_bindings") || !r.fields(p.next_control_binding, bcount) ||
            bcount > unsigned(control_bindings_max)) return false;
        for (unsigned i = 0; i < bcount; ++i) {
            ControlBinding b;
            unsigned kind = 0, ch = 0, code = 0;
            std::string src, tgt;
            if (!r.row("control_binding") ||
                !r.fields(b.id, kind, std::quoted(src), ch, code, b.depth, b.offset, std::quoted(tgt)) ||
                kind > unsigned(ControlSourceKind::Unassigned) || ch > 255 || code > 255 ||
                src.size() >= b.source.size() || src.find('\0') != src.npos ||
                tgt.size() >= b.target.size() || tgt.find('\0') != tgt.npos) return false;
            b.source_kind = static_cast<ControlSourceKind>(kind);
            b.channel = uint8_t(ch);
            b.code = uint8_t(code);
            std::copy(src.begin(), src.end(), b.source.begin());
            std::copy(tgt.begin(), tgt.end(), b.target.begin());
            if (!valid_control_binding(b) || !p.control_bindings.add(b)) return false;
        }
    }
    return r.row("end") && r.fields() && std::fgetc(file) == EOF && !std::ferror(file);
}

bool write_parts(FILE* file, const LabProject& settings, const TrackProject& p, bool dx7_field, bool ties_field, bool audio_field, bool probability_field, bool i2c_field, bool control_field) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<float>::max_digits10);
    const auto flush = [&] {
        const auto data = out.str();
        out.str("");
        return std::fwrite(data.data(), 1, data.size(), file) == data.size();
    };
    const auto blob = [&](const auto& bytes) {
        return flush() && std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size() &&
            std::fputc('\n', file) != EOF;
    };
    const auto write_state = [&](const instrument::Lv2State& state) {
        for (const auto& item : state.properties) {
            out << "state " << std::quoted(item.key) << ' ' << std::quoted(item.type) << ' '
                << item.flags << ' ' << item.bytes.size() << '\n';
            if (!blob(item.bytes)) return false;
        }
        for (const auto& item : state.assets) {
            out << "asset " << std::quoted(item.name) << ' ' << item.bytes.size() << '\n';
            if (!blob(item.bytes)) return false;
        }
        return true;
    };
    out << "timeline " << p.next_pattern << ' ' << p.song << ' ' << p.loop << '\n';
    out << "keyboard " << p.keyboard.root << ' ' << int(p.keyboard.scale) << ' ' << p.keyboard.octave << '\n';
    out << "master " << p.master_level << '\n';
    out << "input_quantize " << int(p.input_quantize) << '\n';
    for (int i = 0; i < settings.track_count; ++i) {
        const auto& part = p.parts[settings.order[i]];
        out << "part " << part.owner << ' ' << int(part.engine.type) << ' ' << int(part.voice) << ' '
            << part.selected << ' ' << part.launch << ' ' << part.use_chain << ' ' << part.patterns.size() << ' '
            << part.chain.size() << ' ' << std::quoted(part.engine.plugin_uri) << '\n';
        out << "capture " << part.quantized << '\n';
        out << "transpose " << int(part.transpose) << '\n';
        out << "part_quantize " << int(part.input_quantize) << '\n';
        if (dx7_field) {
            out << "dx7_voice " << bool(part.dx7_voice) << '\n';
            if (part.dx7_voice && !blob(*part.dx7_voice)) return false;
        }
        out << "drum_input";
        for (auto input : part.drum_input) out << ' ' << int(input);
        out << "\ndrum_port " << std::quoted(part.drum_route.port.data()) << ' ' << int(part.drum_route.channel);
        out << "\ndrum_output";
        for (auto output : part.drum_route.notes) out << ' ' << int(output);
        out << '\n';
        if (part.engine.type == TrackType::Plugin) {
            const auto& state = part.plugin_state;
            out << "plugin " << part.plugin_controls.size() << ' ' << part.plugin_bank << ' '
                << state.properties.size() << ' ' << state.assets.size() << '\n';
            for (const auto& control : part.plugin_controls)
                out << "control " << std::quoted(control.symbol) << ' ' << control.base.has_value() << ' '
                    << control.base.value_or(0) << ' ' << control.cc << '\n';
            if (!write_state(state)) return false;
        }
        for (const auto& fx : part.fx_slots) {
            out << "fx " << int(fx.kind) << ' ' << int(fx.internal_id) << ' ' << std::quoted(fx.lv2_uri) << ' '
                << fx.bypassed << ' ' << fx.params.size() << ' ' << fx.lv2_state.properties.size() << ' '
                << fx.lv2_state.assets.size();
            for (auto value : fx.params) out << ' ' << value;
            out << '\n';
            if (!write_state(fx.lv2_state)) return false;
        }
        for (const auto& macro : part.macros)
            out << "macro " << int(macro.source) << ' ' << int(macro.slot) << ' ' << macro.param << '\n';
        out << "cc_routes " << int(part.cc_routes.count) << '\n';
        for (const auto& route : part.cc_routes) {
            out << "cc_route " << route.address << ' ' << int(route.cc) << ' ' << int(route.channel) << ' '
                << int(route.scope) << ' ' << route.depth << ' ' << route.offset << ' '
                << std::quoted(route.source.data());
            if (i2c_field) out << ' ' << int(route.source_kind);
            out << '\n';
        }
        for (const auto& pattern : part.patterns) {
            out << "pattern " << pattern.id << ' ' << pattern.steps << ' ' << pattern.notes.size() << ' '
                << pattern.points.size() << ' ' << std::quoted(pattern.name) << '\n';
            out << "timing " << pattern.quantized << ' ' << pattern.straight_time << '\n';
            if (ties_field) out << "ties " << pattern.continued_from << ' ' << pattern.continues_to << '\n';
            if (audio_field && part.engine.type == TrackType::Audio) {
                out << "audio " << std::quoted(pattern.audio.path) << ' ' << pattern.audio.start_frame << ' '
                    << pattern.audio.end_frame << ' ' << pattern.audio.loop_start << ' '
                    << pattern.audio.loop_end << ' ' << int(pattern.audio.loop) << ' '
                    << pattern.audio.source_bpm << ' ' << int(pattern.audio.stretch_mode) << '\n';
            }
            for (auto n : pattern.notes) {
                out << "note " << n.start << ' ' << n.duration << ' ' << int(n.pitch) << ' ' << int(n.velocity);
                if (ties_field) out << ' ' << int(n.ties);
                if (probability_field) out << ' ' << int(n.probability);
                out << '\n';
            }
            for (auto a : pattern.points)
                out << "point " << a.tick << ' ' << int(a.parameter) << ' ' << a.value << '\n';
        }
        for (auto e : part.chain) out << "chain " << e.pattern << ' ' << e.repeats << '\n';
    }
    out << "sections " << p.sections.size() << '\n';
    for (const auto& s : p.sections) {
        out << "section " << s.steps << ' ' << s.repeats << ' ' << s.assignments.size() << ' ' << std::quoted(s.name) << '\n';
        for (auto a : s.assignments) out << "assign " << a.track << ' ' << int(a.mode) << ' ' << a.pattern << '\n';
    }
    if (i2c_field) {
        out << "i2c_midi_routes " << p.next_i2c_midi_route << ' ' << int(p.i2c_midi_routes.count) << '\n';
        for (const auto& r : p.i2c_midi_routes)
            out << "i2c_midi_route " << r.id << ' ' << std::quoted(r.unit.data()) << ' ' << int(r.dial) << ' '
                << int(r.cc) << ' ' << int(r.channel) << ' ' << r.depth << ' ' << r.offset << ' '
                << std::quoted(r.port.data()) << '\n';
        out << "i2c_units " << int(p.i2c_unit_prefs.count) << '\n';
        for (const auto& u : p.i2c_unit_prefs) {
            out << "i2c_unit " << std::quoted(u.unit.data()) << ' ' << int(u.step);
            const bool any_color = std::any_of(u.dial_colors.begin(), u.dial_colors.end(),
                                               [](uint32_t c) { return c != kI2cLedAuto; });
            if (any_color) {
                for (uint32_t c : u.dial_colors) out << ' ' << c;
            }
            out << '\n';
        }
    }
    if (control_field) {
        out << "control_bindings " << p.next_control_binding << ' ' << int(p.control_bindings.count) << '\n';
        for (const auto& b : p.control_bindings)
            out << "control_binding " << b.id << ' ' << int(b.source_kind) << ' ' << std::quoted(b.source.data()) << ' '
                << int(b.channel) << ' ' << int(b.code) << ' ' << b.depth << ' ' << b.offset << ' '
                << std::quoted(b.target.data()) << '\n';
    }
    out << "end\n";
    return flush();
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
    if (!std::fgets(first, sizeof first, file.get())) return "Empty track project";
    const bool legacy = !std::strcmp(first, legacy_header);
    const bool control_field = !std::strcmp(first, control_header);
    const bool i2c_field = control_field || !std::strcmp(first, i2c_header);
    const bool pcm_field = i2c_field || !std::strcmp(first, pcm_header);
    const bool probability_field = pcm_field || !std::strcmp(first, probability_header);
    const bool audio_field = probability_field || !std::strcmp(first, audio_header);
    const bool ties_field = audio_field || !std::strcmp(first, ties_header);
    const bool dx7_field = ties_field || !std::strcmp(first, dx7_header);
    const bool routes_field = dx7_field || !std::strcmp(first, header);
    const bool input_quantize_field = routes_field || !std::strcmp(first, input_quantize_header);
    const bool master_field = input_quantize_field || !std::strcmp(first, master_header);
    const bool keyboard_field = master_field || !std::strcmp(first, keyboard_header);
    const bool transpose_field = keyboard_field || !std::strcmp(first, transpose_header);
    const bool drum_out = transpose_field || !std::strcmp(first, drum_out_header);
    const bool macro_cc = drum_out || !std::strcmp(first, macro_header);
    const bool fx = macro_cc || !std::strcmp(first, fx_header);
    const bool expressive = fx || !std::strcmp(first, expressive_header);
    if (!legacy && !expressive && std::strcmp(first, lv2_header)) return "Expected a v6 through v23 track project";
    if (!lab_read_track_settings(file.get(), &candidate)) return "Invalid track settings";
    if (pcm_field) {
        std::ifstream assets(path, std::ios::binary);
        assets.seekg(std::ftell(file.get()));
        for (int i = 0; i < candidate.track_count; ++i) {
            const int slot = candidate.order[i];
            if (candidate.tracks[slot].kind == TRACK_DRUM &&
                !read_pcm(assets, timeline.parts[slot].pcm)) return "Invalid Sample Drums kit or WAV capacity";
        }
        if (!assets || std::fseek(file.get(), long(assets.tellg()), SEEK_SET)) return "Cannot read Sample Drums kit";
    }
    if (!read_parts(file.get(), candidate, timeline, legacy, expressive, fx, macro_cc, drum_out, transpose_field,
                    keyboard_field, master_field, input_quantize_field, routes_field, dx7_field, ties_field, audio_field, probability_field, i2c_field, control_field) ||
        (track_cc_migrate(candidate, timeline), !timeline.valid(candidate))) return "Invalid track project";
    timeline.prepare();
    if (!lab_project_copy(&settings, &candidate)) return "Out of memory";
    project = std::move(timeline);
    return nullptr;
}

const char* track_file_save(const std::filesystem::path& path, const LabProject& settings, const TrackProject& p, bool replace, bool portable) {
    if (!p.valid(settings)) return "Invalid track project";
    auto temp = (path.parent_path() / ".tracks-XXXXXX").string();
    const auto name = path.string();
    const int fd = mkstemp(temp.data());
    if (fd < 0) return "Cannot create track save";
    FILE* file = fdopen(fd, "w");
    const bool control_field = p.control_bindings.count > 0;
    const bool i2c_field = control_field || p.i2c_midi_routes.count > 0 || p.i2c_unit_prefs.count > 0 ||
        std::any_of(p.parts.begin(), p.parts.end(), [](const auto& part) {
            return std::any_of(part.cc_routes.begin(), part.cc_routes.end(), [](const auto& route) {
                return route.source_kind == CcRouteSource::I2cEncoder;
            });
        });
    const bool pcm_field = i2c_field || std::any_of(p.parts.begin(), p.parts.end(), [](const auto& part) { return bool(part.pcm); }) ||
        std::any_of(std::begin(settings.tracks), std::end(settings.tracks), [](auto& t) { return t.engine == ENGINE_PCM; });
    const bool probability_field = pcm_field || std::any_of(p.parts.begin(), p.parts.end(), [](const auto& part) {
        return std::any_of(part.patterns.begin(), part.patterns.end(), [](const auto& pattern) {
            return std::any_of(pattern.notes.begin(), pattern.notes.end(), [](auto n) { return n.probability != 100; });
        });
    });
    const bool audio_field = probability_field || std::any_of(p.parts.begin(), p.parts.end(), [](const auto& part) {
        return part.engine.type == TrackType::Audio;
    });
    const bool dx7_field = std::any_of(p.parts.begin(), p.parts.end(), [](const auto& part) { return part.dx7_voice.has_value(); });
    const bool ties_field = std::any_of(p.parts.begin(), p.parts.end(), [](const auto& part) {
        return std::any_of(part.patterns.begin(), part.patterns.end(), [](const auto& pattern) {
            return pattern.continued_from || pattern.continues_to;
        });
    });
    const char* ver_header = control_field ? control_header : i2c_field ? i2c_header : pcm_field ? pcm_header : probability_field ? probability_header : audio_field ? audio_header : ties_field ? ties_header : dx7_field ? dx7_header : header;
    bool ok = file && std::fputs(ver_header, file) >= 0 &&
        lab_write_track_settings(file, &settings);
    static thread_local std::string asset_problem;
    asset_problem.clear();
    for (int i = 0; pcm_field && ok && i < settings.track_count; ++i) {
        const int t = settings.order[i];
        if (settings.tracks[t].kind != TRACK_DRUM) continue;
        const auto& kit = p.parts[t].pcm;
        if (kit && (portable || kit->portable)) {
            for (int lane = 0; lane < PCM_PADS; ++lane) {
                const auto& pad = kit->pads[lane];
                if (pad.path.empty() || (pad.audio && (pad.original || access(pad.path.c_str(), R_OK) == 0))) continue;
                asset_problem = "MISSING " + std::string(settings.tracks[t].name) + " pad " +
                    std::to_string(lane + 1) + " " + pad.path;
                ok = false;
                break;
            }
        }
        if (ok) ok = write_pcm(file, kit, portable);
    }
    ok = ok &&
        write_parts(file, settings, p, dx7_field || ties_field || audio_field, ties_field || audio_field, audio_field, probability_field, i2c_field, control_field) &&
        !std::fflush(file) && !fsync(fd);
    if (file ? std::fclose(file) : close(fd)) ok = false;
    const char* error = nullptr;
    if (!ok) error = asset_problem.empty() ? "Could not write track project" : asset_problem.c_str();
    else if (replace ? std::rename(temp.c_str(), name.c_str()) : link(temp.c_str(), name.c_str()))
        error = "Could not install save (check for existing name)";
    unlink(temp.c_str());
    return error;
}
}
