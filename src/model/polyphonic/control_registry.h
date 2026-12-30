// SPDX-License-Identifier: MIT
#pragma once

#include "project.h"
#include "track_screen.h"
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

namespace model {

// Unified typed control & action registry shared by MIDI CC, Unit 8Encoder dials/buttons,
// M5Stack CardKB keys, future I2C hardware modules, and the planned embedded scripting language.
enum class ControlKind : uint8_t {
    Range = 0,   // Continuous 0..127 / 0.0..1.0 parameter (dials, faders, MIDI CC)
    Toggle = 1,  // Stateful boolean toggle (buttons, keys)
    Trigger = 2, // One-shot event trigger (buttons, keys, script calls)
};

enum class ControlSourceKind : uint8_t {
    MidiCc = 0,    // Continuous: MIDI CC 0..119 (Ch 0=any or 1..16, port or "")
    I2cDial = 1,   // Continuous: Unit 8Encoder dial 0..7 (unit ID or "")
    I2cButton = 2, // Discrete:   Unit 8Encoder dial push-button 0..7 (unit ID or "")
    I2cCardKb = 3, // Discrete:   M5Stack CardKB key byte 1..255 (unit ID or "")
    MidiNote = 4,  // Discrete:   MIDI Note On 0..127 (Ch 0=any or 1..16, port or "")
    Unassigned = 5,// Placeholder created by ADD before Learn/Source selection (never fires)
};

inline constexpr bool control_source_is_discrete(ControlSourceKind k) {
    return k == ControlSourceKind::I2cButton ||
           k == ControlSourceKind::I2cCardKb ||
           k == ControlSourceKind::MidiNote;
}

inline constexpr bool control_source_is_i2c(ControlSourceKind k) {
    return k == ControlSourceKind::I2cDial ||
           k == ControlSourceKind::I2cButton ||
           k == ControlSourceKind::I2cCardKb;
}

// Strict type gate: discrete buttons/keys only bind Toggle/Trigger; continuous inputs only bind Range.
inline constexpr bool control_source_matches_kind(ControlSourceKind src, ControlKind target) {
    if (src == ControlSourceKind::Unassigned) return true;
    if (control_source_is_discrete(src))
        return target == ControlKind::Toggle || target == ControlKind::Trigger;
    return target == ControlKind::Range;
}

struct ParsedControlPath {
    enum class Op : uint8_t {
        Invalid = 0,
        // Global Range
        MasterLevel,
        TransportBpm,
        TransportSwing,
        PlayVelocity,
        // SEQ & Navigation Range
        SeqPitch,
        SeqVelocity,
        SeqGate,
        SeqMicro,
        SeqProb,
        NavCursorX,
        NavCursorY,
        // Per-track Range
        TrackLevel,
        TrackPan,
        TrackTranspose,
        // Global Toggle
        TransportPlay,
        TransportDub,
        TransportWavRec,
        SongMode,
        SongLoop,
        // Per-track Toggle
        TrackMute,
        TrackSolo,
        TrackFxBypass,
        TrackPadMute,
        // Global Trigger
        TransportStop,
        TransportTake,
        TransportPanic,
        TransportTapTempo,
        MixerUnmuteAll,
        PerfSnapCapture,
        PerfSnapRecall,
        SeqScope,
        NavTrackPrev,
        NavTrackNext,
        NavUp,
        NavDown,
        NavLeft,
        NavRight,
        NavOk,
        NavBack,
        NavScreen,
        SongSectionLaunch,
        // Per-track Trigger
        TrackPatternQueue,
        TrackSelect,
        TrackTransposeUp,
        TrackTransposeDown,
        TrackTransposeOctUp,
        TrackTransposeOctDown,
        TrackTransposeReset,
        // Scripting hook
        ScriptHook,
    };
    Op op = Op::Invalid;
    ControlKind kind = ControlKind::Trigger;
    uint32_t track_id = 0; // Stable TrackId for per-track targets
    int index = 0;         // FX slot (0..3), pad (0..15), pattern/section (0..15), Screen enum, or tool (-1=Map,-2=Log)
    std::string_view script_name{};

    static constexpr ParsedControlPath make(Op o, ControlKind k, uint32_t tid = 0, int idx = 0, std::string_view sn = {}) {
        return ParsedControlPath{o, k, tid, idx, sn};
    }

    explicit operator bool() const { return op != Op::Invalid; }
};

namespace detail {
inline bool parse_uint_sv(std::string_view s, uint32_t& out) {
    if (s.empty() || s.size() > 9) return false;
    uint32_t v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10u + uint32_t(c - '0');
    }
    out = v;
    return true;
}

inline bool valid_script_ident(std::string_view s) {
    if (s.empty() || s.size() > 36) return false;
    for (char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        if (!ok) return false;
    }
    return true;
}

inline bool split_dot(std::string_view s, std::string_view& head, std::string_view& tail) {
    const auto pos = s.find('.');
    if (pos == std::string_view::npos) {
        head = s;
        tail = {};
        return false;
    }
    head = s.substr(0, pos);
    tail = s.substr(pos + 1);
    return true;
}
} // namespace detail

inline ParsedControlPath parse_control_path(std::string_view path) {
    using Op = ParsedControlPath::Op;
    const auto mk = [](Op o, ControlKind k, uint32_t tid = 0, int idx = 0, std::string_view sn = {}) {
        return ParsedControlPath::make(o, k, tid, idx, sn);
    };
    if (path.empty() || path.size() >= 48) return {};

    // Global exact matches
    if (path == "master.level")         return mk(Op::MasterLevel, ControlKind::Range);
    if (path == "transport.bpm")        return mk(Op::TransportBpm, ControlKind::Range);
    if (path == "transport.swing")      return mk(Op::TransportSwing, ControlKind::Range);
    if (path == "play.velocity")        return mk(Op::PlayVelocity, ControlKind::Range);
    if (path == "seq.pitch")            return mk(Op::SeqPitch, ControlKind::Range);
    if (path == "seq.velocity")         return mk(Op::SeqVelocity, ControlKind::Range);
    if (path == "seq.gate")             return mk(Op::SeqGate, ControlKind::Range);
    if (path == "seq.micro")            return mk(Op::SeqMicro, ControlKind::Range);
    if (path == "seq.prob")             return mk(Op::SeqProb, ControlKind::Range);
    if (path == "seq.scope")            return mk(Op::SeqScope, ControlKind::Trigger);
    if (path == "nav.cursor.x")         return mk(Op::NavCursorX, ControlKind::Range);
    if (path == "nav.cursor.y")         return mk(Op::NavCursorY, ControlKind::Range);
    if (path == "transport.play")       return mk(Op::TransportPlay, ControlKind::Toggle);
    if (path == "transport.dub")        return mk(Op::TransportDub, ControlKind::Toggle);
    if (path == "transport.wav_rec")    return mk(Op::TransportWavRec, ControlKind::Toggle);
    if (path == "song.mode")            return mk(Op::SongMode, ControlKind::Toggle);
    if (path == "song.loop")            return mk(Op::SongLoop, ControlKind::Toggle);
    if (path == "transport.stop")       return mk(Op::TransportStop, ControlKind::Trigger);
    if (path == "transport.take")       return mk(Op::TransportTake, ControlKind::Trigger);
    if (path == "transport.panic")      return mk(Op::TransportPanic, ControlKind::Trigger);
    if (path == "transport.tap_tempo")  return mk(Op::TransportTapTempo, ControlKind::Trigger);
    if (path == "mixer.unmute_all")     return mk(Op::MixerUnmuteAll, ControlKind::Trigger);
    if (path == "perf.snapshot.capture")return mk(Op::PerfSnapCapture, ControlKind::Trigger);
    if (path == "perf.snapshot.recall") return mk(Op::PerfSnapRecall, ControlKind::Trigger);
    if (path == "nav.track.prev")       return mk(Op::NavTrackPrev, ControlKind::Trigger);
    if (path == "nav.track.next")       return mk(Op::NavTrackNext, ControlKind::Trigger);
    if (path == "nav.up")               return mk(Op::NavUp, ControlKind::Trigger);
    if (path == "nav.down")             return mk(Op::NavDown, ControlKind::Trigger);
    if (path == "nav.left")             return mk(Op::NavLeft, ControlKind::Trigger);
    if (path == "nav.right")            return mk(Op::NavRight, ControlKind::Trigger);
    if (path == "nav.ok")               return mk(Op::NavOk, ControlKind::Trigger);
    if (path == "nav.back")             return mk(Op::NavBack, ControlKind::Trigger);

    // nav.screen.<name>
    if (path.rfind("nav.screen.", 0) == 0) {
        const auto name = path.substr(11);
        if (name == "pat")     return mk(Op::NavScreen, ControlKind::Trigger, 0, int(Screen::Pat));
        if (name == "seq")     return mk(Op::NavScreen, ControlKind::Trigger, 0, int(Screen::Seq));
        if (name == "auto")    return mk(Op::NavScreen, ControlKind::Trigger, 0, int(Screen::Auto));
        if (name == "eng")     return mk(Op::NavScreen, ControlKind::Trigger, 0, int(Screen::Eng));
        if (name == "fx")      return mk(Op::NavScreen, ControlKind::Trigger, 0, int(Screen::RouteFx));
        if (name == "play")    return mk(Op::NavScreen, ControlKind::Trigger, 0, int(Screen::Play));
        if (name == "tracks")  return mk(Op::NavScreen, ControlKind::Trigger, 0, int(Screen::Tracks));
        if (name == "mixer")   return mk(Op::NavScreen, ControlKind::Trigger, 0, int(Screen::Mixer));
        if (name == "song")    return mk(Op::NavScreen, ControlKind::Trigger, 0, int(Screen::Song));
        if (name == "time")    return mk(Op::NavScreen, ControlKind::Trigger, 0, int(Screen::TimeDrawer));
        if (name == "files")   return mk(Op::NavScreen, ControlKind::Trigger, 0, int(Screen::Files));
        if (name == "setup")   return mk(Op::NavScreen, ControlKind::Trigger, 0, int(Screen::Setup));
        if (name == "map")     return mk(Op::NavScreen, ControlKind::Trigger, 0, -1);
        if (name == "log")     return mk(Op::NavScreen, ControlKind::Trigger, 0, -2);
        if (name == "patches") return mk(Op::NavScreen, ControlKind::Trigger, 0, -3);
        return {};
    }

    // song.section.<1..16>.launch
    if (path.rfind("song.section.", 0) == 0) {
        std::string_view num, tail;
        if (!detail::split_dot(path.substr(13), num, tail) || tail != "launch") return {};
        uint32_t idx = 0;
        if (!detail::parse_uint_sv(num, idx) || idx < 1 || idx > 16) return {};
        return mk(Op::SongSectionLaunch, ControlKind::Trigger, 0, int(idx - 1));
    }

    // script.<name>
    if (path.rfind("script.", 0) == 0) {
        const auto name = path.substr(7);
        if (!detail::valid_script_ident(name)) return {};
        return mk(Op::ScriptHook, ControlKind::Trigger, 0, 0, name);
    }

    // track.<id>.<subpath>
    if (path.rfind("track.", 0) == 0) {
        std::string_view id_sv, rest;
        if (!detail::split_dot(path.substr(6), id_sv, rest)) return {};
        uint32_t tid = 0;
        if (!detail::parse_uint_sv(id_sv, tid) || tid == 0) return {};
        if (rest == "level")              return mk(Op::TrackLevel, ControlKind::Range, tid);
        if (rest == "pan")                return mk(Op::TrackPan, ControlKind::Range, tid);
        if (rest == "transpose")          return mk(Op::TrackTranspose, ControlKind::Range, tid);
        if (rest == "transpose.up")       return mk(Op::TrackTransposeUp, ControlKind::Trigger, tid);
        if (rest == "transpose.down")     return mk(Op::TrackTransposeDown, ControlKind::Trigger, tid);
        if (rest == "transpose.oct_up")   return mk(Op::TrackTransposeOctUp, ControlKind::Trigger, tid);
        if (rest == "transpose.oct_down") return mk(Op::TrackTransposeOctDown, ControlKind::Trigger, tid);
        if (rest == "transpose.reset")    return mk(Op::TrackTransposeReset, ControlKind::Trigger, tid);
        if (rest == "mute")               return mk(Op::TrackMute, ControlKind::Toggle, tid);
        if (rest == "solo")      return mk(Op::TrackSolo, ControlKind::Toggle, tid);
        if (rest == "select")    return mk(Op::TrackSelect, ControlKind::Trigger, tid);
        if (rest.rfind("fx.", 0) == 0) {
            std::string_view slot_sv, sub;
            if (!detail::split_dot(rest.substr(3), slot_sv, sub) || sub != "bypass") return {};
            uint32_t slot = 0;
            if (!detail::parse_uint_sv(slot_sv, slot) || slot < 1 || slot > 4) return {};
            return mk(Op::TrackFxBypass, ControlKind::Toggle, tid, int(slot - 1));
        }
        if (rest.rfind("pad.", 0) == 0) {
            std::string_view pad_sv, sub;
            if (!detail::split_dot(rest.substr(4), pad_sv, sub) || sub != "mute") return {};
            uint32_t pad = 0;
            if (!detail::parse_uint_sv(pad_sv, pad) || pad < 1 || pad > 16) return {};
            return mk(Op::TrackPadMute, ControlKind::Toggle, tid, int(pad - 1));
        }
        if (rest.rfind("pattern.", 0) == 0) {
            std::string_view pat_sv, sub;
            if (!detail::split_dot(rest.substr(8), pat_sv, sub) || sub != "queue") return {};
            uint32_t pat = 0;
            if (!detail::parse_uint_sv(pat_sv, pat) || pat < 1 || pat > 16) return {};
            return mk(Op::TrackPatternQueue, ControlKind::Trigger, tid, int(pat - 1));
        }
    }
    return {};
}

inline constexpr bool control_path_uses_relative_dial(ParsedControlPath::Op op) {
    using Op = ParsedControlPath::Op;
    return op == Op::TrackTranspose ||
           op == Op::SeqPitch || op == Op::SeqVelocity || op == Op::SeqGate ||
           op == Op::SeqMicro || op == Op::SeqProb ||
           op == Op::NavCursorX || op == Op::NavCursorY;
}

inline bool valid_control_path(std::string_view path) {
    return bool(parse_control_path(path));
}

inline std::string format_cardkb_key(uint8_t key) {
    if (key == 0x0D || key == 0x0A) return "ENT";
    if (key == 0x1B) return "ESC";
    if (key == 0x08 || key == 0x7F) return "BS";
    if (key == 0x09) return "TAB";
    if (key == 0x20) return "SPC";
    if (key == 0xB4) return "LT";
    if (key == 0xB5) return "UP";
    if (key == 0xB6) return "DN";
    if (key == 0xB7) return "RT";
    if (key >= 33 && key <= 126) return std::string("'") + char(key) + "'";
    char buf[8];
    std::snprintf(buf, sizeof buf, "%02X", unsigned(key));
    return buf;
}

inline std::string format_control_path_label(const LabProject& settings, std::string_view path) {
    const auto p = parse_control_path(path);
    using Op = ParsedControlPath::Op;
    const auto track_prefix = [&](uint32_t tid) -> std::string {
        const int slot = lab_track_find(&settings, tid);
        if (slot < 0) return "T?#" + std::to_string(tid) + " ";
        const int pos = lab_track_position(&settings, slot) + 1;
        return std::string(pos < 10 ? "T0" : "T") + std::to_string(pos) + " ";
    };
    switch (p.op) {
        case Op::MasterLevel:       return "Master Vol";
        case Op::TransportBpm:      return "Global BPM";
        case Op::TransportSwing:    return "Global Swing";
        case Op::PlayVelocity:      return "Play Velocity";
        case Op::SeqPitch:          return "SEQ Pitch";
        case Op::SeqVelocity:       return "SEQ Velocity";
        case Op::SeqGate:           return "SEQ Gate";
        case Op::SeqMicro:          return "SEQ Micro";
        case Op::SeqProb:           return "SEQ Prob %";
        case Op::SeqScope:          return "SEQ Scope (V)";
        case Op::NavCursorX:        return "Cursor Left/Rt";
        case Op::NavCursorY:        return "Cursor Up/Dn";
        case Op::TrackLevel:        return track_prefix(p.track_id) + "Level";
        case Op::TrackPan:          return track_prefix(p.track_id) + "Pan";
        case Op::TrackTranspose:    return track_prefix(p.track_id) + "Transpose";
        case Op::TrackTransposeUp:      return track_prefix(p.track_id) + "Trans +1st";
        case Op::TrackTransposeDown:    return track_prefix(p.track_id) + "Trans -1st";
        case Op::TrackTransposeOctUp:   return track_prefix(p.track_id) + "Trans +12st";
        case Op::TrackTransposeOctDown: return track_prefix(p.track_id) + "Trans -12st";
        case Op::TrackTransposeReset:   return track_prefix(p.track_id) + "Trans 0st";
        case Op::TransportPlay:     return "Play / Stop";
        case Op::TransportDub:      return "DUB Record";
        case Op::TransportWavRec:   return "WAV Record";
        case Op::SongMode:          return "Song Mode";
        case Op::SongLoop:          return "Song Loop";
        case Op::TrackMute:         return track_prefix(p.track_id) + "Mute";
        case Op::TrackSolo:         return track_prefix(p.track_id) + "Solo";
        case Op::TrackFxBypass:     return track_prefix(p.track_id) + "FX" + std::to_string(p.index + 1) + " Byp";
        case Op::TrackPadMute:      return track_prefix(p.track_id) + "Pad" + std::to_string(p.index + 1) + " Mute";
        case Op::TransportStop:     return "Stop";
        case Op::TransportTake:     return "TAKE Record";
        case Op::TransportPanic:    return "PANIC";
        case Op::TransportTapTempo: return "Tap Tempo";
        case Op::MixerUnmuteAll:    return "Unmute All";
        case Op::PerfSnapCapture:   return "Snap Capture";
        case Op::PerfSnapRecall:    return "Snap Recall";
        case Op::NavTrackPrev:      return "Prev Track";
        case Op::NavTrackNext:      return "Next Track";
        case Op::NavUp:             return "Cursor Up (F)";
        case Op::NavDown:           return "Cursor Down (X)";
        case Op::NavLeft:           return "Cursor Left (Z)";
        case Op::NavRight:          return "Cursor Rt (C)";
        case Op::NavOk:             return "OK / Enter";
        case Op::NavBack:           return "Back / Esc";
        case Op::NavScreen: {
            if (p.index == -1) return "Go MAP MGR";
            if (p.index == -2) return "Go MIDI LOG";
            if (p.index == -3) return "Go PATCHES";
            static constexpr const char* names[] = {
                "PAT", "SEQ", "AUTO", "ENG", "FX", "PLAY",
                "TRACKS", "MIXER", "SONG", "TIME", "FILES", "SETUP"
            };
            if (p.index >= 0 && p.index < int(std::size(names)))
                return std::string("Go ") + names[p.index];
            return "Go Screen";
        }
        case Op::SongSectionLaunch: return "Section " + std::to_string(p.index + 1);
        case Op::TrackPatternQueue: return track_prefix(p.track_id) + "Pat " + std::to_string(p.index + 1);
        case Op::TrackSelect:       return track_prefix(p.track_id) + "Select";
        case Op::ScriptHook:        return "Script:" + std::string(p.script_name);
        case Op::Invalid:           return std::string(path);
    }
    return std::string(path);
}

} // namespace model
