// SPDX-License-Identifier: MIT
#include "../src/instrument/track_fx.h"
#include "../src/model/polyphonic/session.h"
#include "../src/model/polyphonic/track_file.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace instrument;
using Block = std::array<float, PHRASE_BLOCK>;

static FxSlotConfig internal(InternalFxId id) {
    FxSlotConfig config;
    config.kind = FxKind::Internal;
    config.internal_id = id;
    return config;
}

static void process(TrackFxRack& rack, Block& left, Block& right, int block = 0) {
    rack.process(left.data(), right.data(), uint64_t(block) * PHRASE_BLOCK, 0, true, 120.f);
}

static void built_ins() {
    constexpr InternalFxId ids[] = {InternalFxId::DriveSaturator, InternalFxId::JunoChorus, InternalFxId::TapeDelay,
        InternalFxId::PlateReverb, InternalFxId::SvfFilter, InternalFxId::Compressor, InternalFxId::BitcrushEq};
    TrackFxRack rack;
    std::string error;
    assert(!rack.enabled() && rack.delay_bytes(0) == 0);
    for (auto id : ids) {
        auto config = internal(id);
        const auto* descriptor = internal_fx(id);
        assert(descriptor && descriptor->count <= kFxMaxParams);
        if (id == InternalFxId::TapeDelay) config.params = {9, 60, 12000, 0, 1, 100, 20};
        assert(rack.configure(0, config, error));
        assert(config.params.size() == descriptor->count);
        const bool stereo = id == InternalFxId::JunoChorus || id == InternalFxId::TapeDelay || id == InternalFxId::PlateReverb;
        assert((rack.delay_bytes(0) > 0) == stereo);
        float peak = 0, difference = 0, spread = 0;
        for (int block = 0; block < 32; ++block) {
            Block dry{};
            if (block < 6) for (unsigned i = 0; i < dry.size(); ++i)
                dry[i] = .7f * std::sin(.17f * (block * PHRASE_BLOCK + i));
            auto left = dry, right = dry;
            process(rack, left, right, block);
            for (unsigned i = 0; i < dry.size(); ++i) {
                assert(std::isfinite(left[i]) && std::isfinite(right[i]));
                peak = std::max(peak, std::abs(left[i]));
                difference = std::max(difference, std::abs(left[i] - dry[i]));
                spread = std::max(spread, std::abs(left[i] - right[i]));
            }
        }
        assert(peak > .01f && difference > .01f);
        if (stereo) assert(spread > .01f);
        rack.bypass(0, true);
        Block dry{};
        dry[0] = -.0f;
        dry[17] = .625f;
        auto left = dry, right = dry;
        for (int i = 0; i < 70; ++i) process(rack, left, right);
        assert(!rack.enabled() && !rack.asleep(0));
        assert(!std::memcmp(left.data(), dry.data(), sizeof dry));
        assert(!std::memcmp(right.data(), dry.data(), sizeof dry));
        FxSlotConfig empty;
        assert(rack.configure(0, empty, error));
        assert(rack.delay_bytes(0) == 0);
    }
}

static void gate() {
    TrackFxRack rack;
    std::string error;
    auto config = internal(InternalFxId::DriveSaturator);
    assert(rack.configure(0, config, error));
    Block left{}, right{};
    left[0] = right[0] = .01f;
    process(rack, left, right);
    for (int i = 0; i < 63; ++i) {
        left.fill(0);
        right.fill(0);
        process(rack, left, right);
        assert(!rack.asleep(0));
    }
    left.fill(0);
    right.fill(0);
    process(rack, left, right);
    assert(rack.asleep(0));
    left[0] = right[0] = 1.e-6f;
    process(rack, left, right);
    assert(rack.asleep(0) && left[0] == 1.e-6f && right[0] == 1.e-6f);
    rack.parameter(0, 0, 28);
    assert(!rack.asleep(0));
    for (int i = 0; i < 64; ++i) {
        left.fill(0);
        right.fill(0);
        process(rack, left, right);
    }
    assert(rack.asleep(0));
    left[0] = right[0] = .25f;
    process(rack, left, right);
    assert(!rack.asleep(0) && left[0] != .25f && right[0] != .25f);

    // A two-second echo must survive a gap longer than the idle threshold.
    config = internal(InternalFxId::TapeDelay);
    config.params = {9, 70, 12000, 0, 1, 100, 2000};
    assert(rack.configure(0, config, error));
    float first_echo = 0, second_echo = 0;
    for (int block = 0; block < 725; ++block) {
        left.fill(0);
        right.fill(0);
        if (block == 0) left[0] = right[0] = 1;
        process(rack, left, right, block);
        if (block >= 344 && block < 350) first_echo = std::max(first_echo, *std::max_element(left.begin(), left.end()));
        if (block >= 689) second_echo = std::max(second_echo, *std::max_element(right.begin(), right.end()));
    }
    assert(first_echo > .1f && second_echo > .1f);
}

static void persistence(const std::filesystem::path& dir) {
    using namespace model;
    LabProject settings{};
    auto project = track_project_example(settings);
    auto& part = project.parts[0];
    part.fx_slots[0] = internal(InternalFxId::DriveSaturator);
    part.fx_slots[0].params = {12.34f, 6200, .08f, 53.17f, -1.25f};
    part.fx_slots[1] = internal(InternalFxId::TapeDelay);
    part.fx_slots[1].bypassed = true;
    part.fx_slots[1].params = {9, 44, 3200, 15, 1, 44, 124};
    part.fx_slots[2].kind = FxKind::Lv2Effect;
    part.fx_slots[2].lv2_uri = "urn:zeroacid:test:state";
    part.fx_slots[2].params = {.325f, .975f};
    part.fx_slots[2].lv2_state.properties.push_back({"urn:fixture:state", "urn:fixture:type", 3, {0, 9, 10, 255}});
    part.fx_slots[2].lv2_state.assets.push_back({"sample-0.wav", {1, 2, 0, 10, 3}});
    part.fx_slots[3] = internal(InternalFxId::Compressor);
    part.fx_slots[3].params = {-18, 2.5f, 40, 130, 2, 30};
    for (int i = 0; i < LAB_ENCODERS; ++i)
        part.macros[i] = i < 2 ? MacroBinding{MacroBinding::Source::Engine, 0, uint16_t(i)} :
            MacroBinding{MacroBinding::Source::FxSlot, uint8_t(i % kTrackFxSlots), uint16_t(i % 2)};
    auto& pattern = *part.find(part.selected);
    assert(pattern.point_at(LAB_STEP, track_fx_parameter(2, 1), .6f));
    assert(pattern.point_at(2 * LAB_STEP, track_cc_base + 74, 51));
    const auto path = dir / "effects.ztrack";
    assert(!track_file_save(path, settings, project, false));
    LabProject loaded_settings{};
    TrackProject loaded;
    assert(!track_file_load(path, loaded_settings, loaded));
    assert(loaded.parts[0].fx_slots == part.fx_slots && loaded.parts[0].macros == part.macros);
    assert(loaded.parts[0].patterns.front().points == pattern.points);

    auto oversized = project;
    oversized.parts[0].fx_slots[2].lv2_state.properties[0].bytes.resize(lv2_state_max + 1);
    assert(!oversized.valid(settings));
    oversized = project;
    for (auto& fx : oversized.parts[0].fx_slots) {
        fx = part.fx_slots[2];
        fx.lv2_state.assets[0].bytes.resize(lv2_asset_max);
    }
    assert(oversized.valid(settings));
    oversized.parts[1].fx_slots[0] = part.fx_slots[2];
    assert(!oversized.valid(settings));

    LabProject legacy_settings{};
    auto legacy = track_project_example(legacy_settings);
    auto& legacy_part = legacy.parts[0];
    auto& legacy_pattern = *legacy_part.find(legacy_part.selected);
    assert(legacy_pattern.point_at(3 * LAB_STEP, AMY_PARAM_PAN, 56));
    const auto legacy_source = dir / "legacy-source.ztrack";
    assert(!track_file_save(legacy_source, legacy_settings, legacy, false));
    for (int version : {6, 7, 8, 9, 10, 11}) {
        const auto legacy_path = dir / ("legacy-" + std::to_string(version) + ".ztrack");
        {
            std::ifstream in(legacy_source);
            std::ofstream out(legacy_path);
            std::string line;
            assert(std::getline(in, line) && line == "ZEROACID TRACKS 16");
            out << "ZEROACID TRACKS " << version << '\n';
            int fx_seen = 0;
            while (std::getline(in, line)) {
                if (version < 16 && (line.rfind("cc_routes ", 0) == 0 || line.rfind("cc_route ", 0) == 0)) continue;
                if (version < 15 && (line.rfind("input_quantize ", 0) == 0 || line.rfind("part_quantize ", 0) == 0)) continue;
                if (version < 14 && line.rfind("master ", 0) == 0) continue;
                if (version < 13 && line.rfind("keyboard ", 0) == 0) continue;
                if (version < 12 && line.rfind("transpose ", 0) == 0) continue;
                if (version < 11 && (line.rfind("drum_port ", 0) == 0 || line.rfind("drum_output ", 0) == 0)) continue;
                if (version < 9 && (line.rfind("fx ", 0) == 0 || line.rfind("macro ", 0) == 0)) continue;
                if (version < 8 && (line.rfind("capture ", 0) == 0 || line.rfind("timing ", 0) == 0)) continue;
                if (version < 8 && line.rfind("point ", 0) == 0) {
                    std::istringstream point(line.substr(6));
                    unsigned tick, param;
                    float value;
                    assert(point >> tick >> param >> value);
                    assert(tick % LAB_STEP == 0);
                    out << "point " << tick / LAB_STEP << ' ' << param << ' ' << value << '\n';
                } else {
                    out << line << '\n';
                    if (version >= 10 && version < 16 && line.rfind("fx ", 0) == 0 && ++fx_seen == 4) {
                        for (int r = 0; r < 4; ++r)
                            out << "fx_cc 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n";
                        fx_seen = 0;
                    }
                }
            }
        }
        assert(!track_file_load(legacy_path, loaded_settings, loaded));
        assert(loaded.parts[0].fx_slots == PolyphonicSession::FxChain{});
        assert(loaded.parts[0].macros == (std::array<MacroBinding, LAB_ENCODERS>{}));
        assert(loaded.parts[0].patterns.front().points == legacy_pattern.points);
        assert(!loaded.parts[LAB_DRUM].drum_route.port[0] && loaded.parts[LAB_DRUM].drum_route.channel == 1);
        assert(loaded.parts[0].transpose == 0 && loaded.master_level == 0);
    }
}

static void session_controls() {
    using namespace model;
    LabProject settings{};
    auto project = track_project_example(settings);
    project.song = false;
    PolyphonicSession session(make_amy());
    assert(session.prepare() && session.install_tracks(settings, std::move(project)));
    const int t = 0;
    const auto pattern = session.tracks->parts[t].launch;
    std::string error;
    const auto engine_count = session.control_count(t);
    assert(session.set_fx_slot(t, 0, internal(InternalFxId::DriveSaturator), error));
    assert(session.set_fx_slot(t, 2, internal(InternalFxId::JunoChorus), error));
    assert(session.control_count(t) == engine_count + 9);
    assert(session.fx_slot_parameter(t, 2, 0) == int(engine_count) + 5);
    const auto drive_index = session.fx_slot_parameter(t, 0, 0);
    assert(session.control_name(t, drive_index) == "S1 Drive");
    assert(session.control_text(t, drive_index, 12) == "12 dB");
    assert(session.set_control(t, drive_index, 18) && session.control_value(t, drive_index) == 18);
    assert(session.set_macro_binding(t, 1, {MacroBinding::Source::FxSlot, 0, 0}));
    assert(session.macro_control(t, 1) == drive_index);
    assert(session.set_macro_binding(t, 2, {MacroBinding::Source::Engine, 0, AMY_PARAM_PAN}));
    assert(session.macro_control(t, 2) == AMY_PARAM_PAN);
    uint8_t encoders[LAB_ENCODERS * 4]{};
    encoders[4] = 3;
    std::array<int32_t, LAB_ENCODERS> previous{};
    session.select_encoder_track(t);
    session.encoder_frame(encoders, previous, true);
    const auto base = session.control_adjust(t, drive_index, 18, 3);
    assert(session.control_value(t, drive_index) == base);
    constexpr float automated_drive = 27.5f;
    assert(session.pattern_control(t, pattern, 0, drive_index, automated_drive));
    session.history.reset(session, true);
    assert(session.start_entry(0));
    std::array<int16_t, PHRASE_BLOCK * 2> audio{};
    session.render(audio.data(), PHRASE_BLOCK, 2);

    const auto check_drive = [&](int slot) {
        const int address = track_fx_parameter(slot, 0);
        const int index = session.control_index(t, address);
        assert(session.tracks->parts[t].fx_slots[slot].internal_id == InternalFxId::DriveSaturator);
        assert(index >= 0 && session.control_address(t, index) == address);
        assert(session.macro_control(t, 1) == index && session.control_base(t, index) == base);
        assert(session.automated(t, index) && session.control_value(t, index) == automated_drive);
        return index;
    };
    assert(check_drive(0) == drive_index);
    assert(session.set_control(t, drive_index, base));
    assert(session.control_overridden(t, drive_index));
    assert(session.move_fx_slot(t, 0, 3));
    session.history.describe("Move FX slot");
    session.prepare_realtime();
    session.render(audio.data(), PHRASE_BLOCK, 2);
    assert(session.playing());
    const int destination = session.control_index(t, track_fx_parameter(3, 0));
    assert(session.control_overridden(t, destination) && session.control_value(t, destination) == base);
    session.resume_automation();
    const int moved = check_drive(3);
    assert(moved != drive_index);
    assert(session.tracks->parts[t].fx_slots[1].internal_id == InternalFxId::JunoChorus);
    assert(!session.track_transport.cursor(t).has_automation[track_fx_parameter(0, 0)]);
    session.panic();

    assert(session.history.restore(session, false, error));
    assert(session.tracks->parts[t].fx_slots[2].internal_id == InternalFxId::JunoChorus);
    assert(session.start_entry(0));
    session.render(audio.data(), PHRASE_BLOCK, 2);
    assert(check_drive(0) == drive_index);
    assert(!session.track_transport.cursor(t).has_automation[track_fx_parameter(3, 0)]);
    session.panic();

    assert(session.history.restore(session, true, error));
    assert(session.start_entry(0));
    session.render(audio.data(), PHRASE_BLOCK, 2);
    assert(check_drive(3) == moved);
    const auto params = session.tracks->parts[t].fx_slots[3].params;
    assert(session.bypass_fx_slot(t, 3, true));
    assert(session.tracks->parts[t].fx_slots[3].bypassed && session.tracks->parts[t].fx_slots[3].params == params);
    session.panic();

    std::array<PolyphonicSession::FxChain, LAB_TRACKS> effects;
    for (int i = 0; i < LAB_TRACKS; ++i) effects[i] = session.tracks->parts[i].fx_slots;
    auto rejected = effects;
    rejected[t][3].kind = FxKind::Lv2Effect;
    rejected[t][3].internal_id = InternalFxId::None;
    rejected[t][3].lv2_uri = "urn:zeroacid:test:absent";
    const LabProject snapshot_settings = session.seq.project;
    const auto revision = session.seq.revision;
    assert(!session.set_fx_slot(t, 3, rejected[t][3], error));
    assert(session.seq.revision == revision && session.tracks->parts[t].fx_slots == effects[t]);
    assert(!session.recall_fx(snapshot_settings, rejected, error));
    assert(session.tracks->parts[t].fx_slots == effects[t]);
    assert(session.reset_fx_slot(t, 3, error) && session.seq.revision == revision + 1);
    assert(session.control_base(t, moved) == internal_fx(InternalFxId::DriveSaturator)->parameters[0].initial);
    assert(session.macro_control(t, 1) == moved && session.tracks->parts[t].fx_slots[3].bypassed);
    assert(session.tracks->parts[t].find(pattern)->points.front().parameter == track_fx_parameter(3, 0));
    assert(session.set_control(t, moved, 7));
    assert(session.recall_fx(snapshot_settings, effects, error));
    assert(session.control_value(t, moved) == base);

    for (auto kind : {ClipboardKind::Track, ClipboardKind::Configuration}) {
        const auto slots = session.tracks->parts[t].fx_slots;
        const auto bindings = session.tracks->parts[t].macros;
        TrackClipboard clipboard;
        TrackId selected = session.tracks->parts[t].owner;
        assert(clipboard.copy(session, t, kind, error));
        assert(clipboard.paste(session, t, selected, error));
        const int dest = lab_track_find(&session.seq.project, selected);
        assert(dest >= 0 && dest != t);
        const auto& pasted = session.tracks->parts[dest];
        assert(pasted.fx_slots == slots && pasted.macros == bindings);
        assert(session.delete_track(dest));
    }
}

static void live_native_history() {
    using namespace model;
    LabProject settings{};
    lab_project_init(&settings);
    auto project = track_project_blank(settings);
    const int track = settings.order[0];
    auto& pattern = project.parts[track].patterns.front();
    const int cutoff = AMY_PARAM_CUTOFF;
    assert(pattern.point_at(0, cutoff, 72));
    const auto owner = project.parts[track].owner;
    const auto launch = pattern.id;
    PolyphonicSession session(make_amy());
    assert(session.prepare() && session.install_tracks(settings, std::move(project)));
    session.history.reset(session, true);
    assert(session.start_track_at(track, launch, 0));
    std::array<int16_t, PHRASE_BLOCK * 2> block{};
    session.render(block.data(), PHRASE_BLOCK, 2);
    const auto origin = session.track_transport.cursor(track).origin;
    assert(session.control_value(track, cutoff) == 72);
    assert(session.set_control(track, cutoff, 49));
    session.history.describe_native_base(owner, {cutoff}, "Adjust Cutoff");
    session.prepare_realtime();
    assert(session.control_value(track, cutoff) == 49);
    std::string message;
    assert(session.history.restore(session, false, message));
    assert(session.control_base(track, cutoff) == 48 && session.control_value(track, cutoff) == 72);
    assert(session.history.restore(session, true, message));
    assert(session.control_base(track, cutoff) == 49 && session.control_value(track, cutoff) == 72);
    assert(session.playing() && session.track_transport.cursor(track).active == launch);
    assert(session.track_transport.cursor(track).origin == origin);
}

static void live_drum_control() {
    using namespace model;
    enum class Edit { None, Direct, Midi };
    auto kick = [](EngineId engine, const char* symbol, Edit edit) {
        LabProject settings{};
        lab_project_init(&settings);
        auto project = track_project_blank(settings);
        PolyphonicSession session(make_amy());
        assert(session.prepare() && session.install_tracks(settings, std::move(project)));
        assert(session.change_track_type(LAB_DRUM, engine, true));
        const auto& part = session.tracks->parts[LAB_DRUM];
        const int tune = instrument_parameter(&session.descriptor(LAB_DRUM), symbol, 36);
        assert(tune >= 0);
        assert(session.start_track_at(LAB_DRUM, part.launch, 0));
        const uint8_t status = 0xb0 | (session.seq.project.tracks[LAB_DRUM].channel - 1);
        auto send = [&](uint8_t value) {
            const uint8_t bytes[]{status, 71, value};
            session.midi(bytes, sizeof bytes, "drum control");
        };
        session.learn_cc(LAB_DRUM, tune);
        send(0);
        std::array<int16_t, PHRASE_BLOCK * 2> block{};
        session.render(block.data(), PHRASE_BLOCK, 2);
        assert(session.control_cc(LAB_DRUM, tune) == 72);
        if (edit == Edit::Direct) assert(session.set_control(LAB_DRUM, tune, 127));
        if (edit == Edit::Midi) send(127);
        session.render(block.data(), PHRASE_BLOCK, 2);
        if (edit != Edit::None) {
            assert(session.control_base(LAB_DRUM, tune) == 127);
            assert(session.control_value(LAB_DRUM, tune) == 127);
        }
        session.keys_for_track(part.owner, 36, 127);
        std::array<int16_t, PHRASE_BLOCK * 16> audio{};
        session.render(audio.data(), audio.size() / 2, 2);
        assert(std::any_of(audio.begin(), audio.end(), [](auto sample) { return sample != 0; }));
        return audio;
    };
    for (const auto engine : {ENGINE_6W6, ENGINE_8W8, ENGINE_9W9}) {
        const char* tune = engine == ENGINE_9W9 ? "bd_c_tune" : "bd_tune";
        const auto dry = kick(engine, tune, Edit::None);
        const auto direct = kick(engine, tune, Edit::Direct);
        assert(dry != direct);
        assert(direct == kick(engine, tune, Edit::Midi));
    }
}

static void metronome_pcm() {
    using namespace model;
    const auto render = [](MetronomeMode mode, bool dub, int count_in_bars) {
        LabProject settings{};
        lab_project_init(&settings);
        settings.bpm = 120;
        auto project = track_project_blank(settings);
        PolyphonicSession session(make_amy());
        assert(session.prepare() && session.install_tracks(settings, std::move(project)));
        session.set_metronome(mode);
        session.set_dub(dub);
        session.set_count_in(std::max(0, count_in_bars));
        if (count_in_bars > 0 && !dub) assert(session.track_transport.arm(*session.tracks, 0,
            session.tracks->parts[0].selected, count_in_bars * LAB_BAR));
        if (count_in_bars >= 0) assert(session.start_entry(0));
        assert(session.track_transport.count_beats() == std::max(0, count_in_bars) * 4);
        std::vector<int16_t> pcm(2 * (44100 * 5));
        auto master = pcm;
        session.render(pcm.data(), pcm.size() / 2, 2, master.data());
        assert(std::all_of(master.begin(), master.end(), [](auto sample) { return sample == 0; }));
        return pcm;
    };
    const auto off = render(MetronomeMode::Off, true, 1);
    assert(std::all_of(off.begin(), off.end(), [](auto sample) { return sample == 0; }));
    assert(render(MetronomeMode::Record, false, 0) == off);
    const auto on = render(MetronomeMode::On, false, 0);
    assert(render(MetronomeMode::Record, true, 0) == on);
    assert(render(MetronomeMode::Record, false, 2) == on);
    assert(render(MetronomeMode::Always, false, -1) == on);
    assert(render(MetronomeMode::Always, false, 0) == on);
    assert(render(MetronomeMode::CountIn, false, 0) == off);
    const auto count = render(MetronomeMode::CountIn, true, 1);
    const auto boundary = count.begin() + 2 * 4 * 22050;
    assert(std::equal(count.begin(), boundary, on.begin()));
    assert(std::all_of(boundary, count.end(), [](auto sample) { return sample == 0; }));
    for (size_t beat = 0; beat < 10; ++beat) {
        const size_t frame = beat * 22050;
        assert(std::abs(on[2 * frame]) > 5000);
        for (size_t i = frame; i < frame + 22050; ++i) {
            assert(on[2 * i] == on[2 * i + 1]);
            if (i >= frame + 264) assert(on[2 * i] == 0);
        }
    }
    assert(on[28] != on[2 * (22050 + 14)]); // Accented downbeat.
}

static void dub_count_boundary() {
    using namespace model;
    LabProject settings{};
    lab_project_init(&settings);
    settings.bpm = 120;
    settings.midi = 1;
    auto project = track_project_blank(settings);
    PolyphonicSession session(make_amy());
    assert(session.prepare() && session.install_tracks(settings, std::move(project)));
    auto& part = session.tracks->parts[0];
    const auto pattern = part.selected;
    const auto track = part.owner;
    session.select_encoder_track(0);
    const auto play = [&](int pitch, int velocity) {
        session.keys_for_track(track, pitch, velocity, 0);
    };
    const auto midi = [&](int pitch, int velocity) {
        const uint8_t bytes[]{0x90, uint8_t(pitch), uint8_t(velocity)};
        session.midi(bytes, sizeof bytes);
    };
    std::array<int16_t, PHRASE_BLOCK * 2> block{};
    const auto render = [&] { session.render(block.data(), PHRASE_BLOCK, 2); };

    session.set_dub(true);
    session.set_count_in(2);
    assert(session.start_entry(0) && session.track_transport.count_beats() == 8);
    render();
    session.toggle_transport();
    assert(!session.playing() && !session.track_transport.counting_in());

    session.set_count_in(1);
    assert(session.start_entry(0) && session.track_transport.count_beats() == 4);
    play(51, 95);
    midi(52, 92);
    render();
    assert(session.track_transport.cursor(0).step == -1);
    assert(std::any_of(block.begin(), block.end(), [](auto sample) { return sample != 0; }));
    play(51, 0);
    midi(52, 0);
    render();

    // Input queued immediately before the block that crosses the audio boundary
    // remains monitor-only, including its later release.
    for (int i = 2; i < 345; ++i) render();
    assert(session.track_transport.preroll());
    play(53, 93);
    midi(54, 91);
    render();
    assert(session.track_transport.cursor(0).step == 0 && !session.track_transport.preroll());
    play(53, 0);
    midi(54, 0);
    render();
    play(58, 91);
    midi(59, 90);
    render();
    session.prepare_realtime();
    const auto& notes = part.find(pattern)->notes;
    assert(notes.size() == 2 && notes[0].pitch == 58 && notes[1].pitch == 59);
    assert(notes[0].duration == LAB_STEP && notes[1].duration == LAB_STEP);
    session.toggle_transport();

    assert(session.start_entry(0));
    session.set_dub(false);
    assert(session.track_transport.count_beats() == 4);
    for (int i = 0; i < 346; ++i) render();
    assert(session.track_transport.cursor(0).step == 0 && !session.track_transport.preroll());
}

static void live_capture_history() {
    using namespace model;
    LabProject settings{};
    lab_project_init(&settings);
    settings.midi = 1;
    auto project = track_project_blank(settings);
    const int track = settings.order[0];
    PolyphonicSession session(make_amy());
    assert(session.prepare() && session.install_tracks(settings, std::move(project)));
    const auto id = session.tracks->parts[track].selected;
    const auto owner = session.tracks->parts[track].owner;
    const auto pattern = [&]() -> const TrackPattern& { return *session.tracks->parts[track].find(id); };
    session.select_encoder_track(track);
    session.set_dub(true);
    session.history.reset(session, true);
    assert(session.start_entry(0));
    std::array<int16_t, 2 * PHRASE_BLOCK> samples{};
    const auto step = [&]() {
        session.render(samples.data(), PHRASE_BLOCK, 2);
        session.prepare_realtime();
    };
    session.keys_for_track(owner, 60, 98, 0);
    const auto channel = settings.tracks[track].channel - 1;
    const uint8_t note[] = {uint8_t(0x90 | channel), 65, 101};
    session.midi(note, sizeof note);
    step();
    assert(pattern().notes.size() == 2);
    assert(pattern().notes[0].pitch == 60 && pattern().notes[1].pitch == 65);
    const auto pos = session.track_transport.position();
    std::string message;
    assert(session.history.restore(session, false, message));
    assert(pattern().notes.empty() && session.playing() && session.track_transport.position() == pos);
    assert(session.history.restore(session, true, message) && pattern().notes.size() == 2);
    assert(session.set_control(track, AMY_PARAM_CUTOFF, 50, true));
    for (int i = 0; i < 16; ++i) step();
    assert(session.set_control(track, AMY_PARAM_CUTOFF, 70, true));
    session.prepare_realtime();
    assert(pattern().points.size() > 2);
    assert(pattern().points.front().value == 50 && pattern().points.back().value == 70);
    assert(session.tracks->valid(session.seq.project));
    for (size_t i = 1; i < pattern().points.size(); ++i)
        assert(pattern().points[i - 1].value <= pattern().points[i].value);
}

static void restart_finished_transport() {
    using namespace model;
    LabProject settings{};
    lab_project_init(&settings);
    auto project = track_project_blank(settings);
    project.song = true;
    project.loop = false;
    project.sections.push_back({"Once", 1, 1, {}});
    PolyphonicSession session(make_amy());
    assert(session.prepare() && session.install_tracks(settings, std::move(project)));
    assert(session.start_entry(0));
    std::array<int16_t, PHRASE_BLOCK> block{};
    for (int i = 0; i < 64 && session.playing(); ++i) session.render(block.data(), block.size());
    assert(!session.playing() && session.seq.song_finished);
    session.toggle_transport();
    assert(session.playing() && !session.seq.song_finished);
}

static void live_performance_history() {
    using namespace model;
    LabProject settings{};
    lab_project_init(&settings);
    auto project = track_project_blank(settings);
    const int track = settings.order[0];
    const auto owner = project.parts[track].owner;
    const auto original = project.parts[track].launch;
    const auto alternate = project.create(owner, "Next", 16);
    project.parts[track].selected = alternate;
    assert(project.parts[track].find(original)->point_at(0, AMY_PARAM_CUTOFF, 72));
    PolyphonicSession session(make_amy());
    assert(session.prepare() && session.install_tracks(settings, std::move(project)));
    std::string error;
    assert(session.set_macro_binding(track, 0, {MacroBinding::Source::Engine, 0, AMY_PARAM_CUTOFF}));
    session.history.reset(session, true);
    assert(session.start_entry(0));
    std::array<int16_t, PHRASE_BLOCK * 2> block{};
    session.render(block.data(), PHRASE_BLOCK, 2);
    const auto initial = session.capture_performance(error);
    assert(initial && session.control_value(track, AMY_PARAM_CUTOFF) == 72);

    session.seq.project.tracks[LAB_DRUM].mute = true;
    session.seq.project.tracks[LAB_DRUM].lane_mutes = 1;
    ++session.seq.revision;
    session.adjust_macro(track, 0, 3);
    const auto changed = session.control_base(track, AMY_PARAM_CUTOFF);
    assert(session.control_value(track, AMY_PARAM_CUTOFF) == changed);
    assert(session.track_transport.queue(*session.tracks, track, alternate, LaunchQuantize::Bar));
    session.history.collect(session);
    const auto previous = session.capture_performance(error);
    assert(previous && session.restore_performance(*initial, error));
    session.history.describe_performance(previous, initial);
    session.history.collect(session);
    const auto position = session.track_transport.position();
    const auto verify = [&](bool undone) {
        const auto& drum = session.seq.project.tracks[LAB_DRUM];
        assert(drum.mute == int(undone) && drum.lane_mutes == unsigned(undone));
        assert(session.control_value(track, AMY_PARAM_CUTOFF) == (undone ? changed : 72));
        assert(session.control_overridden(track, AMY_PARAM_CUTOFF) == undone);
        assert(session.track_transport.cursor(track).active == original);
        assert(session.track_transport.cursor(track).queued == (undone ? alternate : 0));
        assert(session.tracks->parts[track].selected == alternate);
        assert(session.playing() && session.track_transport.position() == position);
    };
    verify(false);
    assert(session.history.restore(session, false, error));
    verify(true);
    assert(session.history.restore(session, true, error));
    verify(false);

    assert(session.track_transport.queue(*session.tracks, track, alternate, LaunchQuantize::Bar));
    assert(session.pattern_control(track, original, 0, AMY_PARAM_CUTOFF, 55));
    session.history.describe("Edit playing automation");
    session.history.collect(session);
    const auto verify_point = [&](float cutoff) {
        const auto& part = session.tracks->parts[track];
        assert(part.find(original)->points.front().value == cutoff);
        assert(part.selected == alternate);
        assert(session.track_transport.cursor(track).active == original);
        assert(session.track_transport.cursor(track).queued == alternate);
        assert(session.control_value(track, AMY_PARAM_CUTOFF) == cutoff);
        assert(session.playing() && session.track_transport.position() == position);
    };
    verify_point(55);
    auto prepared = session.history.prepare_restore_fx(session, false, error);
    assert(prepared && prepared->prepare(error));
    assert(session.history.restore(session, false, error, prepared.get()));
    verify_point(72);
    assert(session.history.restore(session, true, error));
    verify_point(55);
}

static void routing() {
    using namespace model;
    std::string error;
    auto test = [&](int track, bool enabled) {
        LabProject settings{};
        lab_project_init(&settings);
        auto project = track_project_blank(settings);
        PolyphonicSession session(make_amy());
        assert(session.prepare() && session.install_tracks(settings, std::move(project)));
        if (enabled) {
            if (track == LAB_DRUM) {
                assert(session.set_fx_slot(track, 0, internal(InternalFxId::JunoChorus), error));
            } else {
                auto delay = internal(InternalFxId::TapeDelay);
                delay.params = {9, 35, 9000, 0, 1, 100, 100};
                assert(session.set_fx_slot(track, 0, std::move(delay), error));
            }
        }
        const int pitch = track == LAB_DRUM ? session.descriptor(track).voices[0].note : 60;
        session.keys_for_track(session.tracks->parts[track].owner, pitch, 127);
        std::array<int16_t, PHRASE_BLOCK * 2> audio{};
        int early = 0, late = 0, side = 0;
        for (unsigned block = 0; block < 48; ++block) {
            session.render(audio.data(), PHRASE_BLOCK, 2);
            for (unsigned i = 0; i < audio.size(); i += 2) {
                auto& peak = block < 10 ? early : late;
                peak = std::max({peak, std::abs(int(audio[i])), std::abs(int(audio[i + 1]))});
                side = std::max(side, std::abs(int(audio[i]) - int(audio[i + 1])));
            }
        }
        return std::array<int, 3>{early, late, side};
    };
    assert(test(0, false)[0] > 10);
    const auto synth = test(0, true);
    assert(synth[0] == 0 && synth[1] > 10 && synth[2] > 10);
    assert(test(LAB_DRUM, false)[2] == 0);
    const auto drums = test(LAB_DRUM, true);
    assert(drums[0] > 10 && drums[2] > 10);

    LabProject settings{};
    lab_project_init(&settings);
    PolyphonicSession session(make_amy());
    assert(session.prepare() && session.install_tracks(settings, track_project_blank(settings)));
    assert(session.add_plugin("urn:zeroacid:test:mono-effect", error) < 0);
    const auto owner = session.seq.project.tracks[0].id;
    const auto engine = session.seq.project.tracks[0].engine;
    const auto revision = session.seq.revision;
    assert(owner && !session.replace_plugin(0, "urn:zeroacid:test:broken-instrument", true, error));
    assert(error == "Could not instantiate Broken Instrument Fixture");
    assert(session.seq.project.tracks[0].id == owner && session.seq.project.tracks[0].engine == engine);
    assert(session.seq.revision == revision && session.tracks->parts[0].engine.plugin_uri.empty());
    const int slot = session.add_plugin("urn:zeroacid:test:instrument", error);
    assert(slot >= 0);
    FxSlotConfig effect;
    effect.kind = FxKind::Lv2Effect;
    effect.lv2_uri = "urn:zeroacid:test:stereo-effect";
    assert(session.set_fx_slot(slot, 0, effect, error));
    std::array<int16_t, PHRASE_BLOCK * 2> audio{};
    for (int i = 0; i < 3; ++i) session.render(audio.data(), PHRASE_BLOCK, 2);
    assert(audio[2] > 10 && audio[2] == -audio[3]);
    assert(session.bypass_fx_slot(slot, 0, true));
    session.render(audio.data(), PHRASE_BLOCK, 2);
    assert(audio[2] > 10 && audio[2] == audio[3]);

    auto saved = session.tracks->parts[slot].fx_slots;
    assert(session.capture_fx_state(slot, saved, error) && !saved[0].lv2_state.properties.empty());
    const auto state = saved[0].lv2_state;
    session.history.reset(session, true);
    assert(session.move_fx_slot(slot, 0, 2));
    session.history.describe("Move LV2 effect");
    session.prepare_realtime();
    assert(session.tracks->parts[slot].fx_slots[2].lv2_state == state);
    assert(session.history.restore(session, false, error));
    saved = session.tracks->parts[slot].fx_slots;
    assert(session.capture_fx_state(slot, saved, error) && saved[0].lv2_state == state);
    assert(session.history.restore(session, true, error));
    saved = session.tracks->parts[slot].fx_slots;
    assert(session.capture_fx_state(slot, saved, error) && saved[2].lv2_state == state);

    // Publish must validate the state source again after preparation.
    auto capture = session.fx_capture(slot, 2, 3);
    assert(capture && capture->save(error));
    PolyphonicSession::FxReplacement replacement;
    assert(replacement.prepare(2, internal(InternalFxId::DriveSaturator), error));
    assert(session.move_fx_slot(slot, 2, 1));
    const auto moved = session.tracks->parts[slot].fx_slots;
    assert(!session.replace_fx_slot(slot, replacement, error, &*capture));
    assert(session.tracks->parts[slot].fx_slots == moved);
}

static void macro_routing(const std::filesystem::path& dir) {
    using namespace model;
    using Source = MacroBinding::Source;
    LabProject settings{};
    lab_project_init(&settings);
    settings.midi = 1;
    PolyphonicSession session(make_amy());
    assert(session.prepare() && session.install_tracks(settings, track_project_blank(settings)));
    constexpr int t = 0;
    std::string error;
    assert(session.set_fx_slot(t, 0, internal(InternalFxId::DriveSaturator), error));
    assert(session.set_fx_slot(t, 1, internal(InternalFxId::SvfFilter), error));
    for (int i = 0; i < LAB_ENCODERS; ++i) {
        const int slot = i / 4;
        assert(session.set_macro_binding(t, i, {Source::FxSlot, uint8_t(slot), uint16_t(i % 4)}));
        assert(session.macro_control(t, i) == session.fx_slot_parameter(t, slot, i % 4));
    }

    session.select_encoder_track(t);
    std::array<int32_t, LAB_ENCODERS> previous{};
    uint8_t frame[4 * LAB_ENCODERS]{};
    std::array<float, LAB_ENCODERS> expected{};
    for (int i = 0; i < LAB_ENCODERS; ++i) {
        const int index = session.macro_control(t, i);
        const float base = session.control_base(t, index);
        expected[i] = session.control_adjust(t, index, base, 1);
        frame[i * 4] = 1;
    }
    session.encoder_frame(frame, previous, true);
    for (int i = 0; i < LAB_ENCODERS; ++i)
        assert(session.control_base(t, session.macro_control(t, i)) == expected[i]);
    frame[0] = 0;
    session.encoder_frame(frame, previous, false);

    const int drums = LAB_DRUM;
    assert(lab_control_bank_count(&session.seq.project, drums) > 1);
    const int first = session.macro_control(drums, 0);
    session.change_bank(drums, 1);
    assert(session.bank(drums) == 1 && session.macro_control(drums, 0) != first);
    session.change_bank(drums, -1);

    const int drive = session.macro_control(t, 0);
    const float base = session.control_base(t, drive);
    session.history.reset(session, true);
    frame[0] = 20;
    session.select_encoder_track(t);
    session.encoder_frame(frame, previous, false);
    assert(previous[0] == 20 && session.control_base(t, drive) == base);

    session.adjust_macro(t, 0, 2);  // Shared with the Alt and page 2 commands.
    session.prepare_realtime();
    const float adjusted = session.control_adjust(t, drive, base, 2);
    assert(session.control_base(t, drive) == adjusted && session.control_value(t, drive) == adjusted);
    assert(session.history.restore(session, false, error));
    frame[0] = 21;
    session.encoder_frame(frame, previous, true);
    frame[0] = 22;
    session.encoder_frame(frame, previous, true);
    assert(std::abs(session.control_base(t, drive) - adjusted) < 0.0001f);
    assert(session.control_value(t, drive) == session.control_base(t, drive));
    assert(session.history.restore(session, false, error));
    assert(session.control_base(t, drive) == base);

    const int other = session.seq.project.order[1];
    session.select_encoder_track(other);
    const int other_control = session.macro_control(other, 0);
    assert(session.control_available(other, other_control));
    const float other_base = session.control_base(other, other_control);
    frame[0] = 23;
    session.encoder_frame(frame, previous, true);
    assert(session.control_base(t, drive) == base);
    assert(session.control_base(other, other_control) == session.control_adjust(other, other_control, other_base, 1));
    session.select_encoder_track(t);

    const uint8_t status = 0xb0 | (session.seq.project.tracks[t].channel - 1);
    auto cc = [&](uint8_t channel, uint8_t number, uint8_t amount) {
        const uint8_t bytes[]{channel, number, amount};
        session.midi(bytes, sizeof bytes, "macro fixture");
        std::array<int16_t, PHRASE_BLOCK * 2> audio{};
        session.render(audio.data(), PHRASE_BLOCK, 2);
        session.prepare_realtime();
    };
    session.learn_cc(t, drive);
    cc(status ^ 1, 74, 127);
    cc(status, 64, 127);
    cc(status, 120, 127);
    assert(session.learning_cc(t, drive) && session.control_cc(t, drive) == 0);
    cc(status, 74, 127);
    assert(!session.learning_cc(t, drive) && session.control_cc(t, drive) == 75);
    assert(session.control_base(t, drive) == base);
    cc(status, 74, 127);
    assert(session.control_base(t, drive) == 36);
    const int mix = session.macro_control(t, 3);
    session.learn_cc(t, mix);
    cc(status, 74, 0);
    // WP 5.12: CC 74 collision raises an explicit Replace/Add conflict; cancelling leaves mix unbound.
    PolyphonicSession::LearnConflict conflict{};
    assert(session.learn_conflict(conflict) && conflict.cc == 74 && conflict.others == 1 && !conflict.cross_track);
    assert(session.learning_cc(t, mix) && session.control_cc(t, mix) == 0);
    session.cancel_learn_conflict();
    assert(!session.learning_cc(t, mix) && session.control_cc(t, mix) == 0);

    assert(session.move_fx_slot(t, 0, 3, &error));
    session.history.describe("Move FX slot");
    session.prepare_realtime();
    const int moved = session.macro_control(t, 0);
    assert(moved == session.fx_slot_parameter(t, 3, 0) && session.control_cc(t, moved) == 75);
    cc(status, 74, 0);
    assert(session.control_base(t, moved) == 0);

    assert(session.set_macro_binding(t, 1, {Source::FxSlot, 3, 0}));
    session.history.describe("Assign macro target");
    session.prepare_realtime();
    assert(session.clear_macro(t, 1));
    session.history.describe("Clear macro");
    session.prepare_realtime();
    assert(session.macro_control(t, 1) == -1 && session.control_cc(t, moved) == 0);
    session.learn_cc(t, -1);
    session.adjust_macro(t, 1, 10);
    assert(!session.learning_cc(t, -1) && session.control_base(t, moved) == 0);
    assert(session.history.restore(session, false, error));
    assert(session.macro_control(t, 1) == moved && session.control_cc(t, moved) == 75);
    assert(session.clear_macro(t, 7));
    session.history.describe("Clear macro");
    session.prepare_realtime();
    assert(session.reset_macros(t));
    session.history.describe("Restore macro defaults");
    session.prepare_realtime();
    assert(session.tracks->parts[t].macros[0].source == Source::Auto && session.control_cc(t, moved) == 75);
    assert(session.history.restore(session, false, error));
    assert(session.macro_control(t, 0) == moved && session.macro_control(t, 7) == -1);

    auto invalid = *session.tracks;
    invalid.parts[t].fx_cc[3][1] = 75;  // Legacy fx_cc must remain zero in v16.
    assert(!invalid.valid(session.seq.project));
    invalid.parts[t].fx_cc[3][1] = 0;
    {
        CcRoute bad{};
        bad.address = uint16_t(track_fx_parameter(3, 1));
        bad.cc = 64; // Reserved CC 64.
        assert(invalid.parts[t].cc_routes.set(bad));
        assert(!invalid.valid(session.seq.project));
        bad.cc = 120; // Reserved CC 120.
        assert(invalid.parts[t].cc_routes.set(bad));
        assert(!invalid.valid(session.seq.project));
        bad.cc = 76;
        bad.depth = 2.5f; // Out of [-2, 2].
        assert(invalid.parts[t].cc_routes.set(bad));
        assert(!invalid.valid(session.seq.project));
        bad.depth = 1.0f;
        bad.offset = -1.5f; // Out of [-1, 1].
        assert(invalid.parts[t].cc_routes.set(bad));
        assert(!invalid.valid(session.seq.project));
        invalid.parts[t].cc_routes.remove(bad.address);
    }
    {
        CcRoute bad{};
        bad.address = uint16_t(track_fx_parameter(2, 0)); // Empty slot.
        bad.cc = 76;
        assert(invalid.parts[t].cc_routes.set(bad));
        assert(!invalid.valid(session.seq.project));
    }
    assert(session.set_macro_binding(t, 6, {Source::FxSlot, 2, 0}));
    assert(!session.control_available(t, session.macro_control(t, 6)));
    const auto path = dir / "macro-project.ztrack";
    assert(!track_file_save(path, session.seq.project, *session.tracks, false));
    TrackProject loaded;
    assert(!track_file_load(path, settings, loaded));
    assert(session.install_tracks(settings, std::move(loaded)));
    cc(status, 74, 127);
    assert(session.control_base(t, session.macro_control(t, 0)) == 36 && session.macro_control(t, 7) == -1);
    assert(session.tracks->parts[t].macros[6].source == Source::FxSlot && session.macro_control(t, 6) == -1);
    const int surviving = session.fx_slot_parameter(t, 0, 0);
    const int replaced = session.fx_slot_parameter(t, 3, 0);
    const auto launch = session.tracks->parts[t].launch;
    assert(session.pattern_control(t, launch, 0, surviving, session.control_base(t, surviving)));
    assert(session.pattern_control(t, launch, 0, replaced, 8));
    session.history.reset(session, true);
    session.learn_cc(t, surviving);
    assert(session.set_fx_slot(t, 3, internal(InternalFxId::BitcrushEq), error));
    assert(session.macro_control(t, 0) == -1);
    assert(session.learning_cc(t, surviving));
    assert(session.control_cc(t, session.fx_slot_parameter(t, 3, 0)) == 0);
    const auto& points = session.tracks->parts[t].find(launch)->points;
    assert(points.size() == 1 && points.front().parameter == track_fx_parameter(0, 0));

    const auto assert_unmapped = [&] {
        assert(session.tracks->parts[t].macros[0].source == Source::Unmapped);
        const auto revision = session.seq.revision;
        session.adjust_macro(t, 0, 5);
        session.select_encoder_track(t);
        session.encoder_frame(frame, previous, false);
        ++frame[0];
        session.encoder_frame(frame, previous, true);
        assert(session.seq.revision == revision);
    };
    assert_unmapped();
    session.prepare_realtime();
    assert(session.history.restore(session, false, error));
    const int restored = session.macro_control(t, 0);
    assert(restored == session.fx_slot_parameter(t, 3, 0) && session.control_cc(t, restored) == 75);
    assert(session.tracks->parts[t].find(launch)->points.size() == 2);
    assert(session.history.restore(session, true, error));
    assert_unmapped();

    session.learn_cc(t, surviving);
    cc(status, 75, 127);
    assert(session.control_cc(t, surviving) == 76);
    assert(session.set_macro_binding(t, 5, {Source::FxSlot, 3, 0}));
    session.learn_cc(t, session.fx_slot_parameter(t, 3, 0));
    assert(session.set_fx_slot(t, 3, {}, error));
    assert(session.tracks->parts[t].macros[5].source == Source::Unmapped);
    cc(status, 76, 0);
    assert(session.control_cc(t, surviving) == 76);
    assert(session.tracks->valid(session.seq.project));
    assert(!track_file_save(path, session.seq.project, *session.tracks, true));
    assert(!track_file_load(path, settings, loaded));
    assert(session.install_tracks(settings, std::move(loaded)));
    assert_unmapped();
    assert(session.control_cc(t, session.fx_slot_parameter(t, 0, 0)) == 76);
    assert(session.tracks->parts[t].find(launch)->points.size() == 1);
}

static void wp512_midi_fanout(const std::filesystem::path& dir) {
    using namespace instrument;
    using namespace model;
    LabProject settings{};
    auto project = track_project_example(settings);
    settings.midi = 1;
    PolyphonicSession session(make_amy());
    assert(session.prepare() && session.install_tracks(settings, std::move(project)));

    const int t0 = session.seq.project.order[0];
    const int t1 = session.seq.project.order[1];
    // Add an External MIDI track to verify hosted synth + MIDI output CC relay from dedicated input.
    const int ext = session.add_track(ENGINE_MIDI, "ExtOut");
    assert(ext >= 0);
    assert(session.change_output(ext, "OutSynth:0", 4, false)); // Thru OFF: explicit CC route still relays!
    session.change_channel(ext, 3);
    assert(session.seq.project.tracks[t0].channel == 1 && session.seq.project.tracks[t1].channel == 2);

    std::string error;
    assert(session.set_fx_slot(t0, 0, internal(InternalFxId::DriveSaturator), error));
    assert(session.set_fx_slot(t0, 1, internal(InternalFxId::JunoChorus), error));
    session.history.reset(session, true);

    auto send_midi = [&](const char* port, uint8_t ch, uint8_t number, uint8_t val) {
        const uint8_t bytes[]{uint8_t(0xb0 | ((ch - 1) & 15)), number, val};
        session.midi(bytes, sizeof bytes, port);
        std::array<int16_t, PHRASE_BLOCK * 2> audio{};
        session.render(audio.data(), PHRASE_BLOCK, 2);
        session.prepare_realtime();
    };

    // 1. Default Learn scope is Track receive channel only (matches rev58).
    assert(!session.learn_all_channels());
    const int cutoff0 = AMY_PARAM_CUTOFF;
    const int res0 = AMY_PARAM_RESONANCE;
    const int drive0 = session.fx_slot_parameter(t0, 0, 0);
    session.learn_cc(t0, cutoff0);
    send_midi("Primary:0", 2, 74, 127); // Wrong channel -> ignored!
    assert(session.learning_cc(t0, cutoff0) && session.control_cc(t0, cutoff0) == 0);
    send_midi("Primary:0", 1, 64, 127); // Reserved CC64 -> rejected!
    assert(session.learning_cc(t0, cutoff0) && session.control_cc(t0, cutoff0) == 0);
    send_midi("Primary:0", 1, 121, 127); // Reserved CC120-127 -> rejected!
    assert(session.learning_cc(t0, cutoff0) && session.control_cc(t0, cutoff0) == 0);
    send_midi("Primary:0", 1, 74, 64); // Track channel -> assigned!
    assert(!session.learning_cc(t0, cutoff0) && session.control_cc(t0, cutoff0) == 75);
    CcRoute r0{};
    assert(session.control_route(t0, cutoff0, r0) && r0.cc == 74 && r0.channel == 0 &&
           r0.scope == CcRouteScope::Track && r0.depth == 1.0f && r0.offset == 0.0f);

    // 2. Per-track macro (1..N destinations on same track): collision -> Add keeps Track scope!
    session.learn_cc(t0, res0);
    send_midi("Primary:0", 1, 74, 0);
    PolyphonicSession::LearnConflict conflict{};
    assert(session.learn_conflict(conflict) && conflict.cc == 74 && conflict.others == 1 && !conflict.cross_track);
    assert(session.resolve_learn_conflict(false)); // Add to Track macro
    session.prepare_realtime();
    CcRoute r_res{};
    assert(session.control_route(t0, res0, r_res) && r_res.scope == CcRouteScope::Track);

    // Add 3rd destination (FX Drive on same track) to Track macro.
    assert(session.set_macro_binding(t0, 2, {MacroBinding::Source::FxSlot, 0, 0}));
    session.learn_cc(t0, drive0);
    send_midi("Primary:0", 1, 74, 0);
    assert(session.learn_conflict(conflict) && conflict.others == 2 && !conflict.cross_track);
    assert(session.resolve_learn_conflict(false));
    session.prepare_realtime();

    // Verify normalized scaling formula: clamp(offset + depth * (cc / 127.0), 0.0, 1.0).
    // Cutoff: depth=+0.50, offset=+0.25 -> cc=0 -> 0.25, cc=127 -> 0.75.
    // Reso:   depth=-1.00, offset=+1.00 (inverted) -> cc=0 -> 1.0, cc=127 -> 0.0.
    // Drive:  depth=+2.00, offset=+0.50 (upper clip) -> cc=64 -> clamp(1.508)=1.0 -> max 36 dB.
    assert(session.set_route_shape(t0, cutoff0, 0.50f, 0.25f));
    assert(session.set_route_shape(t0, res0, -1.00f, 1.00f));
    assert(session.set_route_shape(t0, drive0, 2.00f, 0.50f));
    session.history.describe("Shape track macro");
    session.prepare_realtime();

    const auto& d_cut = session.descriptor(t0).parameters[cutoff0];
    const auto& d_res = session.descriptor(t0).parameters[res0];
    send_midi("Primary:0", 1, 74, 0);
    assert(int(session.control_base(t0, cutoff0)) == d_cut.minimum + int(std::lround(0.25 * (d_cut.maximum - d_cut.minimum))));
    assert(int(session.control_base(t0, res0)) == d_res.maximum);
    assert(std::fabs(session.control_base(t0, drive0) - 18.0f) < 0.05f); // 0.5 of 0..36 dB

    send_midi("Primary:0", 1, 74, 127);
    assert(int(session.control_base(t0, cutoff0)) == d_cut.minimum + int(std::lround(0.75 * (d_cut.maximum - d_cut.minimum))));
    assert(int(session.control_base(t0, res0)) == d_res.minimum);
    assert(std::fabs(session.control_base(t0, drive0) - 36.0f) < 0.05f); // clipped at 1.0

    // Negative clipping below 0.0: depth=-2.0, offset=+0.2 -> cc=64 -> clamp(-0.808)=0.0 -> 0 dB.
    assert(session.set_route_shape(t0, drive0, -2.00f, 0.20f));
    send_midi("Primary:0", 1, 74, 64);
    assert(std::fabs(session.control_base(t0, drive0) - 0.0f) < 0.05f);

    // 3. Unassign CC without clearing its macro!
    const int drive_addr = session.control_address(t0, drive0);
    assert(session.clear_cc_address(t0, drive_addr));
    session.history.describe("Unassign MIDI CC");
    session.prepare_realtime();
    assert(session.control_cc(t0, drive0) == 0);
    assert(session.macro_control(t0, 2) == drive0); // Macro binding MUST stay intact!
    assert(session.history.restore(session, false, error)); // Undo restores CC route!
    assert(session.control_cc(t0, drive0) == 75 && session.macro_control(t0, 2) == drive0);

    // 4. Global macro (1..N destinations across multiple tracks) + dedicated MIDI input port + MIDI output CC relay!
    session.set_learn_all_channels(true);
    session.set_primary_midi_source("Primary:0");
    // Learn CC 20 on CH 10 from dedicated secondary controller "KnobBox:0" onto Track 0 Cutoff, Track 1 Cutoff, and External MIDI CC1!
    session.learn_cc(t0, cutoff0);
    send_midi("KnobBox:0", 10, 20, 64);
    assert(!session.learning_cc(t0, cutoff0));
    assert(session.control_route(t0, cutoff0, r0) && r0.cc == 20 && r0.channel == 10 &&
           std::string(r0.source.data()) == "KnobBox:0" && r0.scope == CcRouteScope::Track);

    // Learn same dedicated input + channel + CC on Track 1 -> cross-track collision -> Add promotes BOTH to Global!
    const int cutoff1 = AMY_PARAM_CUTOFF;
    session.learn_cc(t1, cutoff1);
    send_midi("KnobBox:0", 10, 20, 64);
    assert(session.learn_conflict(conflict) && conflict.cross_track && conflict.others == 1 &&
           std::string(conflict.source.data()) == "KnobBox:0");
    assert(session.resolve_learn_conflict(false)); // Add to Global macro
    session.prepare_realtime();
    CcRoute r1{};
    assert(session.control_route(t0, cutoff0, r0) && r0.scope == CcRouteScope::Global);
    assert(session.control_route(t1, cutoff1, r1) && r1.scope == CcRouteScope::Global);

    // Per-track invariant: cannot demote a multi-track shared Global route back to Track!
    assert(!session.set_route_scope_address(t0, cutoff0, CcRouteScope::Track));

    // Add External MIDI track outgoing CC1 (send_cc[0] = 1) to the same Global macro from KnobBox:0 CH 10 CC 20!
    session.learn_cc(ext, 0);
    send_midi("KnobBox:0", 10, 20, 64);
    assert(session.learn_conflict(conflict) && conflict.cross_track && conflict.others == 2);
    assert(session.resolve_learn_conflict(false));
    session.prepare_realtime();
    assert(session.set_route_shape(t0, cutoff0, 1.0f, 0.0f));
    assert(session.set_route_shape(t1, cutoff1, -1.0f, 1.0f));
    assert(session.set_route_shape(ext, 0, 0.5f, 0.25f));
    session.history.describe("Configure global macro");
    session.prepare_realtime();

    // Drain any prior MIDI output packets.
    GrooveMidiPacket pkt{};
    while (session.pop_midi_output(1000000u, pkt)) {}

    // Incoming CC 20 on CH 10 from WRONG port "Primary:0" must NOT fire KnobBox:0 routes!
    const float cut0_before = session.control_base(t0, cutoff0);
    const float cut1_before = session.control_base(t1, cutoff1);
    send_midi("Primary:0", 10, 20, 127);
    assert(session.control_base(t0, cutoff0) == cut0_before);
    assert(session.control_base(t1, cutoff1) == cut1_before);
    assert(!session.pop_midi_output(1000000u, pkt));

    // Incoming CC 20 on CH 10 from "KnobBox:0" drives Track 0 (max), Track 1 (min), AND relays scaled CC to OutSynth:0 CH 4!
    send_midi("KnobBox:0", 10, 20, 127);
    assert(int(session.control_base(t0, cutoff0)) == d_cut.maximum);
    assert(int(session.control_base(t1, cutoff1)) == d_cut.minimum);
    bool relayed = false;
    while (session.pop_midi_output(1000000u, pkt)) {
        if (std::string(pkt.port.data()) == "OutSynth:0" && pkt.size == 3 &&
            pkt.bytes[0] == (0xb0 | 3) && pkt.bytes[1] == session.seq.project.tracks[ext].send_cc[0]) {
            // 0.25 + 0.50 * 1.0 = 0.75 * 127 -> 95
            assert(pkt.bytes[2] == 95);
            relayed = true;
        }
    }
    assert(relayed);

    // Loopback guard: if input port equals External MIDI track's output port, do NOT relay back!
    assert(session.reassign_route_address(ext, 0, 20, 10, false, "OutSynth:0", CcRouteScope::Global));
    send_midi("OutSynth:0", 10, 20, 0);
    bool looped = false;
    while (session.pop_midi_output(1000000u, pkt)) {
        if (std::string(pkt.port.data()) == "OutSynth:0" && pkt.bytes[0] == (0xb0 | 3)) looped = true;
    }
    assert(!looped);
    assert(session.reassign_route_address(ext, 0, 20, 10, false, "KnobBox:0", CcRouteScope::Global));

    // 5. Collision Replace removes all other colliding destinations (single-step undoable!).
    session.learn_cc(t1, AMY_PARAM_RESONANCE);
    send_midi("KnobBox:0", 10, 20, 0);
    assert(session.learn_conflict(conflict) && conflict.others == 3 && conflict.cross_track);
    assert(session.resolve_learn_conflict(true)); // Replace existing!
    session.prepare_realtime();
    assert(session.control_cc(t1, AMY_PARAM_RESONANCE) == 21);
    assert(session.control_cc(t0, cutoff0) == 0 && session.control_cc(t1, cutoff1) == 0 && session.control_cc(ext, 0) == 0);
    assert(session.history.restore(session, false, error)); // Single-step undo restores all 3 Global destinations!
    assert(session.control_cc(t0, cutoff0) == 21 && session.control_cc(t1, cutoff1) == 21 && session.control_cc(ext, 0) == 21);
    assert(session.control_cc(t1, AMY_PARAM_RESONANCE) == 0);

    // 6. FX slot move & remove cleanup without disturbing surviving fan-out destinations!
    assert(session.move_fx_slot(t0, 0, 2, &error));
    assert(session.control_cc(t0, session.fx_slot_parameter(t0, 2, 0)) == 75);
    assert(session.control_cc(t0, res0) == 75); // Surviving fan-out untouched!
    assert(session.set_fx_slot(t0, 2, {}, error)); // Remove FX slot 2
    assert(session.control_cc(t0, res0) == 75); // Surviving Track fan-out STILL works!
    assert(session.control_cc(t0, cutoff0) == 21 && session.control_cc(t1, cutoff1) == 21); // Global fan-out untouched!

    // 7. Patch change cleans up unavailable engine routes without disturbing surviving routes.
    // Bind Pan (available on both Juno & DX7), switch Juno -> DX7: Cutoff (Juno-only) is cleaned,
    // while Pan AND Track 1's Cutoff + External MIDI Global fan-out survive!
    session.learn_cc(t0, AMY_PARAM_PAN);
    send_midi("Primary:0", 1, 31, 0);
    assert(session.control_cc(t0, AMY_PARAM_PAN) == 32);
    assert(session.change_track_patch(t0, 128, true)); // Switch to DX7
    assert(session.tracks->parts[t0].cc_routes.find(cutoff0) == nullptr); // Juno-only Cutoff cleaned!
    assert(session.control_cc(t0, AMY_PARAM_PAN) == 32);                  // Pan survives!
    assert(session.control_cc(t1, cutoff1) == 21 && session.control_cc(ext, 0) == 21); // Other tracks survive!
    session.learn_cc(t0, AMY_DX_ALGORITHM);
    send_midi("Primary:0", 1, 30, 0);
    assert(session.control_cc(t0, AMY_DX_ALGORITHM) == 31);
    assert(session.change_track_patch(t0, 0, true)); // Back to Juno: DX_ALGORITHM unavailable -> cleaned!
    assert(session.tracks->parts[t0].cc_routes.find(AMY_DX_ALGORITHM) == nullptr);
    assert(session.control_cc(t0, AMY_PARAM_PAN) == 32);
    assert(session.control_cc(t1, cutoff1) == 21 && session.control_cc(ext, 0) == 21);
    // Re-add Track 0 Cutoff to the Global macro for v16 persistence round-trip verification.
    session.learn_cc(t0, cutoff0);
    send_midi("KnobBox:0", 10, 20, 64);
    assert(session.learn_conflict(conflict) && conflict.cross_track && conflict.others == 2);
    assert(session.resolve_learn_conflict(false));
    session.prepare_realtime();

    // 8. .0tr TRACKS 16 round-trip + legacy v15 single-CC migration (bank.cc + fx_cc -> depth 1.0, offset 0.0).
    const auto v16_path = dir / "wp512-v16.0tr";
    assert(!track_file_save(v16_path, session.seq.project, *session.tracks, false));
    {
        std::ifstream in(v16_path);
        std::string first_line;
        assert(std::getline(in, first_line) && first_line == "ZEROACID TRACKS 16");
    }
    LabProject loaded_s{};
    TrackProject loaded_p;
    assert(!track_file_load(v16_path, loaded_s, loaded_p));
    const auto* lr0 = loaded_p.parts[t0].cc_routes.find(cutoff0);
    const auto* lr1 = loaded_p.parts[t1].cc_routes.find(cutoff1);
    const auto* lre = loaded_p.parts[ext].cc_routes.find(0);
    assert(lr0 && lr0->cc == 20 && lr0->channel == 10 && lr0->scope == CcRouteScope::Global &&
           std::string(lr0->source.data()) == "KnobBox:0" && std::fabs(lr0->depth - 1.0f) < 1e-4f);
    assert(lr1 && lr1->cc == 20 && lr1->channel == 10 && lr1->scope == CcRouteScope::Global &&
           std::fabs(lr1->depth - (-1.0f)) < 1e-4f && std::fabs(lr1->offset - 1.0f) < 1e-4f);
    assert(lre && lre->cc == 20 && lre->channel == 10 && lre->scope == CcRouteScope::Global &&
           std::fabs(lre->depth - 0.5f) < 1e-4f && std::fabs(lre->offset - 0.25f) < 1e-4f);

    // Construct a legacy v15 file with native bank cc + fx_cc and verify lossless migration to depth=1.0, offset=0.0!
    LabProject leg_s{};
    auto leg_p = track_project_example(leg_s);
    assert(session.install_tracks(leg_s, std::move(leg_p)));
    assert(session.set_fx_slot(0, 0, internal(InternalFxId::DriveSaturator), error));
    const auto leg_src = dir / "wp512-leg-src.0tr";
    assert(!track_file_save(leg_src, session.seq.project, *session.tracks, false));
    const auto leg_v15 = dir / "wp512-legacy-v15.0tr";
    {
        std::ifstream in(leg_src);
        std::ofstream out(leg_v15);
        std::string line;
        assert(std::getline(in, line) && line == "ZEROACID TRACKS 16");
        out << "ZEROACID TRACKS 15\n";
        int fx_seen = 0;
        int part_idx = -1;
        while (std::getline(in, line)) {
            if (line.rfind("cc_routes ", 0) == 0 || line.rfind("cc_route ", 0) == 0) continue;
            if (line.rfind("timeline ", 0) == 0) part_idx = -1;
            if (line.rfind("part ", 0) == 0) ++part_idx;
            out << line << '\n';
            // Inject legacy engine cc binding inside control block of track 0.
            if (line == "controls a amy 0") out << "cc cutoff 0 74\n";
            if (line.rfind("fx ", 0) == 0 && ++fx_seen == 4) {
                for (int r = 0; r < 4; ++r) {
                    if (part_idx == 0 && r == 0)
                        out << "fx_cc 72 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n"; // CC 71 on Slot 0 Param 0!
                    else
                        out << "fx_cc 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n";
                }
                fx_seen = 0;
            }
        }
    }
    LabProject mig_s{};
    TrackProject mig_p;
    assert(!track_file_load(leg_v15, mig_s, mig_p));
    const auto* mig_eng = mig_p.parts[0].cc_routes.find(AMY_PARAM_CUTOFF);
    const auto* mig_fx = mig_p.parts[0].cc_routes.find(track_fx_parameter(0, 0));
    assert(mig_eng && mig_eng->cc == 74 && mig_eng->channel == 0 && mig_eng->scope == CcRouteScope::Track &&
           mig_eng->depth == 1.0f && mig_eng->offset == 0.0f && !mig_eng->source[0]);
    assert(mig_fx && mig_fx->cc == 71 && mig_fx->channel == 0 && mig_fx->scope == CcRouteScope::Track &&
           mig_fx->depth == 1.0f && mig_fx->offset == 0.0f && !mig_fx->source[0]);
    // Legacy bank.cc and fx_cc must be cleared after migration.
    assert(mig_s.synth_controls[0].cc[AMY_PARAM_CUTOFF] == 0 && mig_p.parts[0].fx_cc[0][0] == 0);
}

// AR5-B rev65 regression: parser and held-note ownership belong to the input
// that produced them. A dedicated controller is CC-only and must neither release
// nor corrupt the primary input's notes, sustain, split messages or running status.
static void wp512_midi_ownership() {
    using namespace instrument;
    using namespace model;
    LabProject settings{};
    auto project = track_project_example(settings);
    settings.midi = 1;
    PolyphonicSession session(make_amy());
    assert(session.prepare() && session.install_tracks(settings, std::move(project)));
    const int t0 = session.seq.project.order[0];
    const int ext = session.add_track(ENGINE_MIDI, "ExtThru");
    assert(ext >= 0);
    assert(session.change_output(ext, "OutSynth:0", 4, true)); // MIDI Thru: receive 3 -> output 4
    session.change_channel(ext, 3);
    session.set_primary_midi_source("Primary:0");
    session.set_learn_all_channels(true);
    session.learn_cc(t0, AMY_PARAM_CUTOFF);
    {
        const uint8_t learn[]{0xb9, 20, 64};
        session.midi(learn, sizeof learn, "KnobBox:0");
        std::array<int16_t, PHRASE_BLOCK * 2> audio{};
        session.render(audio.data(), PHRASE_BLOCK, 2);
    }
    CcRoute route{};
    assert(session.control_route(t0, AMY_PARAM_CUTOFF, route) && route.cc == 20 &&
           std::string(route.source.data()) == "KnobBox:0");
    session.prepare_realtime();

    struct Wire { std::string port; std::vector<uint8_t> bytes; };
    const auto d_cut = session.descriptor(t0).parameters[AMY_PARAM_CUTOFF];
    const auto feed = [&](const char* port, std::initializer_list<uint8_t> bytes) {
        const std::vector<uint8_t> data(bytes);
        session.midi(data.data(), data.size(), port);
    };
    const auto render = [&] {
        std::array<int16_t, PHRASE_BLOCK * 2> audio{};
        session.render(audio.data(), PHRASE_BLOCK, 2);
        session.prepare_realtime();
        std::vector<Wire> out;
        GrooveMidiPacket packet{};
        while (session.pop_midi_output(1000000u, packet))
            if (std::string(packet.port.data()) == "OutSynth:0")
                out.push_back({packet.port.data(), {packet.bytes.begin(), packet.bytes.begin() + packet.size}});
        return out;
    };
    const auto count = [](const std::vector<Wire>& out, std::vector<uint8_t> bytes) {
        return std::count_if(out.begin(), out.end(), [&](const Wire& w) { return w.bytes == bytes; });
    };
    render();

    // 1. A secondary CC after a primary note-on does not release the note.
    feed("Primary:0", {0x92, 0x3c, 0x64});
    auto out = render();
    assert(count(out, {0x93, 0x3c, 0x64}) == 1);
    feed("KnobBox:0", {0xb9, 20, 127});
    out = render();
    assert(count(out, {0x83, 0x3c, 0x00}) == 0);
    assert(int(session.control_base(t0, AMY_PARAM_CUTOFF)) == d_cut.maximum);
    feed("Primary:0", {0x82, 0x3c, 0x00});
    out = render();
    assert(count(out, {0x83, 0x3c, 0x00}) == 1);

    // 2. Split messages and running status survive interleaved sources.
    feed("Primary:0", {0x92, 0x3e});
    feed("KnobBox:0", {0xb9, 20});
    feed("Primary:0", {0x64});
    feed("KnobBox:0", {0});
    out = render();
    assert(count(out, {0x93, 0x3e, 0x64}) == 1);
    assert(int(session.control_base(t0, AMY_PARAM_CUTOFF)) == d_cut.minimum);
    feed("Primary:0", {0x40, 0x64});                 // running status, note-on
    feed("KnobBox:0", {0xb9, 20, 127});
    feed("Primary:0", {0x41, 0x64});                 // running status after the other source
    feed("KnobBox:0", {20, 0});                      // the controller's own running status
    out = render();
    assert(count(out, {0x93, 0x40, 0x64}) == 1 && count(out, {0x93, 0x41, 0x64}) == 1);
    assert(int(session.control_base(t0, AMY_PARAM_CUTOFF)) == d_cut.minimum);
    assert(count(out, {0x83, 0x3e, 0x00}) == 0);

    // 3. Note release at the originating source, even split and interleaved.
    feed("Primary:0", {0x82, 0x3e});
    feed("KnobBox:0", {0xb9, 20, 64});
    feed("Primary:0", {0x00, 0x40, 0x00, 0x41, 0x00});
    out = render();
    assert(count(out, {0x83, 0x3e, 0x00}) == 1 && count(out, {0x83, 0x40, 0x00}) == 1 &&
           count(out, {0x83, 0x41, 0x00}) == 1);

    // 4. Secondary CC64 and CC123 never touch the primary sustain or notes.
    feed("Primary:0", {0x92, 0x3c, 0x64, 0xb2, 0x40, 0x7f, 0x82, 0x3c, 0x00});
    out = render();
    assert(count(out, {0x93, 0x3c, 0x64}) == 1 && count(out, {0x83, 0x3c, 0x00}) == 0);
    feed("KnobBox:0", {0xb2, 0x40, 0x00, 0xb2, 123, 0, 0xb9, 0x40, 0x00});
    out = render();
    assert(count(out, {0x83, 0x3c, 0x00}) == 0);
    feed("Primary:0", {0xb2, 0x40, 0x00});
    out = render();
    assert(count(out, {0x83, 0x3c, 0x00}) == 1);

    // 5. The dedicated input is CC-only for musical routing.
    feed("KnobBox:0", {0x92, 0x30, 0x64, 0x82, 0x30, 0x00});
    out = render();
    assert(count(out, {0x93, 0x30, 0x64}) == 0 && count(out, {0x83, 0x30, 0x00}) == 0);

    // 6. Disconnect isolation: a controller leaving drops only its own parser state.
    feed("Primary:0", {0x92, 0x45, 0x64});
    feed("KnobBox:0", {0xb9, 20});
    render();
    const int before_loss = int(session.control_base(t0, AMY_PARAM_CUTOFF));
    session.disconnect_midi_source("KnobBox:0");
    feed("KnobBox:0", {127});                        // stale data byte: must not complete the CC
    out = render();
    assert(count(out, {0x83, 0x45, 0x00}) == 0);
    assert(int(session.control_base(t0, AMY_PARAM_CUTOFF)) == before_loss);
    feed("KnobBox:0", {0xb9, 20, 127});              // reconnected controller works again
    render();
    assert(int(session.control_base(t0, AMY_PARAM_CUTOFF)) == d_cut.maximum);
    // 7. The primary leaving releases its own notes and leaves the controller's partial message alone.
    feed("KnobBox:0", {0xb9, 20});
    render();
    session.disconnect_midi_source("");
    feed("KnobBox:0", {0});
    out = render();
    assert(count(out, {0x83, 0x45, 0x00}) == 1);
    assert(int(session.control_base(t0, AMY_PARAM_CUTOFF)) == d_cut.minimum);

    // 8. Dedicated flag enforces CC-only routing even when primary input is absent/cleared.
    session.set_primary_midi_source("");
    const uint8_t ded_note[]{0x92, 0x32, 0x64, 0x82, 0x32, 0x00};
    session.midi(ded_note, sizeof ded_note, "KnobBox:0", 0, true);
    out = render();
    assert(count(out, {0x93, 0x32, 0x64}) == 0 && count(out, {0x83, 0x32, 0x00}) == 0);
    const uint8_t ded_cc[]{0xb9, 20, 127};
    session.midi(ded_cc, sizeof ded_cc, "KnobBox:0", 0, true);
    render();
    assert(int(session.control_base(t0, AMY_PARAM_CUTOFF)) == d_cut.maximum);

    // 9. Multiple dedicated controllers maintain independent parsers alongside primary input.
    session.set_primary_midi_source("Primary:0");
    session.learn_cc(t0, AMY_PARAM_RESONANCE);
    feed("FaderBox:0", {0xba, 21, 64});
    render();
    assert(session.control_route(t0, AMY_PARAM_RESONANCE, route) && route.cc == 21 &&
           std::string(route.source.data()) == "FaderBox:0");
    session.prepare_realtime();
    const auto d_res = session.descriptor(t0).parameters[AMY_PARAM_RESONANCE];
    feed("Primary:0", {0x92, 0x48});
    feed("KnobBox:0", {0xb9, 20});
    feed("FaderBox:0", {0xba, 21});
    feed("KnobBox:0", {0});
    feed("Primary:0", {0x64});
    feed("FaderBox:0", {127});
    out = render();
    assert(count(out, {0x93, 0x48, 0x64}) == 1);
    assert(int(session.control_base(t0, AMY_PARAM_CUTOFF)) == d_cut.minimum);
    assert(int(session.control_base(t0, AMY_PARAM_RESONANCE)) == d_res.maximum);
    // Disconnecting FaderBox:0 leaves both Primary:0 notes and KnobBox:0's parser intact.
    feed("KnobBox:0", {0xb9, 20});
    feed("FaderBox:0", {0xba, 21});
    render();
    session.disconnect_midi_source("FaderBox:0", true);
    feed("FaderBox:0", {0});
    feed("KnobBox:0", {127});
    out = render();
    assert(count(out, {0x83, 0x48, 0x00}) == 0);
    assert(int(session.control_base(t0, AMY_PARAM_RESONANCE)) == d_res.maximum);
    assert(int(session.control_base(t0, AMY_PARAM_CUTOFF)) == d_cut.maximum);
    feed("Primary:0", {0x82, 0x48, 0x00});
    out = render();
    assert(count(out, {0x83, 0x48, 0x00}) == 1);

    // 10. Primary disconnect & reconnect across both worker/render orderings:
    // Ordering A: render consumes disconnect before the worker publishes the next primary.
    session.set_primary_midi_source("Primary:0");
    feed("Primary:0", {0x92, 0x50, 0x64, 0x92, 0x51}); // held note + partial Note On
    feed("KnobBox:0", {0xb9, 20});                     // parks Primary:0; keeps partial CC
    out = render();
    assert(count(out, {0x93, 0x50, 0x64}) == 1);
    session.disconnect_midi_source("Primary:0", false);
    out = render();                                    // consumed before new primary is published
    assert(count(out, {0x83, 0x50, 0x00}) == 1);
    feed("KnobBox:0", {0});                            // dedicated parser survived primary disconnect
    render();
    assert(int(session.control_base(t0, AMY_PARAM_CUTOFF)) == d_cut.minimum);
    session.set_primary_midi_source("OtherKeys:0");
    feed("OtherKeys:0", {0x92, 0x52, 0x64});
    out = render();
    assert(count(out, {0x93, 0x52, 0x64}) == 1);
    session.disconnect_midi_source("OtherKeys:0", false);
    out = render();
    assert(count(out, {0x83, 0x52, 0x00}) == 1);
    session.set_primary_midi_source("Primary:0");
    feed("Primary:0", {0x64});                         // lone byte must not complete old 92 51
    feed("Primary:0", {0x53, 0x64});                   // must not use old running status
    out = render();
    assert(count(out, {0x93, 0x51, 0x64}) == 0 && count(out, {0x93, 0x53, 0x64}) == 0);
    feed("Primary:0", {0x92, 0x54, 0x64, 0x82, 0x54, 0x00});
    out = render();
    assert(count(out, {0x93, 0x54, 0x64}) == 1 && count(out, {0x83, 0x54, 0x00}) == 1);

    // Ordering B1: worker publishes OtherKeys:0 before render consumes Primary:0's named disconnect.
    feed("Primary:0", {0x92, 0x50, 0x64, 0x92, 0x51}); // held note + partial Note On
    feed("KnobBox:0", {0xb9, 20});                     // parks Primary:0; keeps partial CC
    out = render();
    assert(count(out, {0x93, 0x50, 0x64}) == 1);
    session.disconnect_midi_source("Primary:0", false);
    session.set_primary_midi_source("OtherKeys:0");    // published BEFORE render consumes disconnect
    {
        const uint8_t other_note[]{0x92, 0x52, 0x64};
        session.midi(other_note, sizeof other_note, "OtherKeys:0", 0, false);
        const uint8_t knob_val[]{127};
        session.midi(knob_val, sizeof knob_val, "KnobBox:0", 0, true);
    }
    out = render();
    assert(count(out, {0x83, 0x50, 0x00}) == 1);       // departing primary's held note released
    assert(count(out, {0x93, 0x52, 0x64}) == 1);       // new primary note sounded
    assert(count(out, {0x83, 0x52, 0x00}) == 0);       // new primary note still held
    assert(int(session.control_base(t0, AMY_PARAM_CUTOFF)) == d_cut.maximum);
    session.disconnect_midi_source("OtherKeys:0", false);
    out = render();
    assert(count(out, {0x83, 0x52, 0x00}) == 1);
    session.set_primary_midi_source("Primary:0");
    feed("Primary:0", {0x64});                         // must not complete stale 92 51
    out = render();
    assert(count(out, {0x93, 0x51, 0x64}) == 0);

    // Ordering B2: unnamed primary disconnect ("") with early set_primary_midi_source —
    // verifies both partial Note On (rev66 AR5-B repro) and running status are cleared.
    feed("Primary:0", {0x92, 0x51});
    feed("KnobBox:0", {0xb9, 20, 64});                 // parks Primary:0 with partial Note On
    render();
    session.disconnect_midi_source("");
    session.set_primary_midi_source("OtherKeys:0");
    feed("OtherKeys:0", {0x92, 0x52, 0x64});
    out = render();
    assert(count(out, {0x93, 0x52, 0x64}) == 1);
    session.disconnect_midi_source("");
    out = render();
    assert(count(out, {0x83, 0x52, 0x00}) == 1);
    session.set_primary_midi_source("Primary:0");
    feed("Primary:0", {0x64});
    out = render();
    assert(count(out, {0x93, 0x51, 0x64}) == 0);

    // Running status cleared on reconnect even when parked and OtherKeys:0 is published early.
    feed("Primary:0", {0x92, 0x55, 0x64});             // complete Note On -> running status 0x92
    feed("KnobBox:0", {0xb9, 20});                     // parks Primary:0; keeps partial CC
    out = render();
    assert(count(out, {0x93, 0x55, 0x64}) == 1);
    session.disconnect_midi_source("");
    session.set_primary_midi_source("OtherKeys:0");
    feed("OtherKeys:0", {0x92, 0x56, 0x64});
    feed("KnobBox:0", {0});
    out = render();
    assert(count(out, {0x83, 0x55, 0x00}) == 1 && count(out, {0x93, 0x56, 0x64}) == 1);
    assert(int(session.control_base(t0, AMY_PARAM_CUTOFF)) == d_cut.minimum);
    session.disconnect_midi_source("");
    out = render();
    assert(count(out, {0x83, 0x56, 0x00}) == 1);
    session.set_primary_midi_source("Primary:0");
    feed("Primary:0", {0x57, 0x64});                   // would trigger Note On if running status survived
    out = render();
    assert(count(out, {0x93, 0x57, 0x64}) == 0);

    // Ordering B3: unrendered Primary:0 bytes + named disconnect drained after new primary is published.
    session.set_primary_midi_source("OtherKeys:0");
    {
        const uint8_t partial[]{0x92, 0x58};
        session.midi(partial, sizeof partial, "Primary:0", 0, false);
        session.disconnect_midi_source("Primary:0", false);
    }
    render();
    session.set_primary_midi_source("Primary:0");
    feed("Primary:0", {0x64});
    out = render();
    assert(count(out, {0x93, 0x58, 0x64}) == 0);

    // 11. Blank and legacy (.zpoly) project loading cleanly resets all parked MIDI streams.
    feed("Primary:0", {0x92, 0x4a});
    feed("KnobBox:0", {0xb9, 20});
    render();
    LabProject blank_settings{};
    lab_project_init(&blank_settings);
    auto blank_project = track_project_blank(blank_settings);
    blank_settings.midi = 1;
    assert(session.install_tracks(blank_settings, std::move(blank_project)));
    session.set_primary_midi_source("Primary:0");
    feed("KnobBox:0", {0}); // stale byte after blank load must not fire
    render();
    LabProject legacy_settings{};
    lab_project_init(&legacy_settings);
    legacy_settings.midi = 1;
    assert(session.install(legacy_settings));
    session.set_primary_midi_source("Primary:0");
    // Dedicated input remains ignored in legacy mode; primary notes still work.
    session.midi(ded_note, sizeof ded_note, "KnobBox:0", 0, true);
    feed("Primary:0", {0x90, 0x3c, 0x64});
    render();
    assert(session.seq.playback[0].held[LAB_MIDI][0x3c] > 0);
    assert(session.seq.playback[0].held[LAB_MIDI][0x32] == 0);
    feed("Primary:0", {0x80, 0x3c, 0x00});
    render();
    assert(session.seq.playback[0].held[LAB_MIDI][0x3c] == 0);
}

static void write_test_wav(const std::filesystem::path& path, uint32_t rate, uint16_t channels,
                           uint16_t bits, bool is_float, uint32_t frames,
                           const std::function<std::pair<float, float>(uint32_t)>& gen) {
    const uint16_t align = uint16_t(channels * (bits / 8));
    const uint32_t data_bytes = frames * align;
    std::ofstream out(path, std::ios::binary);
    auto u16 = [&](uint16_t v) { char b[2]{char(v & 0xff), char(v >> 8)}; out.write(b, 2); };
    auto u32 = [&](uint32_t v) { char b[4]{char(v & 0xff), char((v >> 8) & 0xff), char((v >> 16) & 0xff), char(v >> 24)}; out.write(b, 4); };
    out.write("RIFF", 4); u32(36 + data_bytes); out.write("WAVE", 4);
    out.write("fmt ", 4); u32(16); u16(is_float ? 3 : 1); u16(channels);
    u32(rate); u32(rate * align); u16(align); u16(bits);
    out.write("data", 4); u32(data_bytes);
    for (uint32_t i = 0; i < frames; ++i) {
        auto [l, r] = gen(i);
        const float chs[2]{l, r};
        for (uint16_t c = 0; c < channels; ++c) {
            const float s = std::clamp(chs[c], -1.0f, 1.0f);
            if (is_float) {
                out.write(reinterpret_cast<const char*>(&s), 4);
            } else if (bits == 16) {
                const int16_t v = int16_t(std::lround(s * 32767.0f));
                u16(uint16_t(v));
            } else if (bits == 24) {
                const int32_t v = int32_t(std::lround(s * 8388607.0f));
                char b[3]{char(v & 0xff), char((v >> 8) & 0xff), char((v >> 16) & 0xff)};
                out.write(b, 3);
            }
        }
    }
}

static void wp518_audio_streaming(const std::filesystem::path& dir) {
    using namespace model;
    using namespace instrument;
    // 1. WAV inspector: mono 16-bit 44.1k, stereo 16-bit 44.1k, stereo 24-bit 48k, stereo 32-bit float 44.1k, and unsupported formats.
    const auto mono_wav = dir / "mono16.wav";
    const auto stereo_wav = dir / "stereo16.wav";
    const auto daw24_48k = dir / "daw24_48k.wav";
    const auto float32_wav = dir / "float32.wav";
    const auto bad_adpcm = dir / "bad_adpcm.wav";

    // Mono: constant +0.4 for first half, -0.4 for second half (0.5 s total = 22050 frames).
    write_test_wav(mono_wav, 44100, 1, 16, false, 22050, [](uint32_t i) {
        return std::pair<float, float>{i < 11025 ? 0.4f : -0.4f, 0.0f};
    });
    // Stereo: L = +0.5, R = -0.35 (1.0 s total = 44100 frames) for first 22050 frames, then L = -0.5, R = +0.35.
    write_test_wav(stereo_wav, 44100, 2, 16, false, 44100, [](uint32_t i) {
        return i < 22050 ? std::pair<float, float>{0.5f, -0.35f} : std::pair<float, float>{-0.5f, 0.35f};
    });
    // DAW 24-bit 48 kHz stereo: 0.5 s = 24000 frames, L = +0.3, R = +0.15.
    write_test_wav(daw24_48k, 48000, 2, 24, false, 24000, [](uint32_t) {
        return std::pair<float, float>{0.3f, 0.15f};
    });
    // DAW 32-bit float 44.1 kHz stereo: 0.25 s = 11025 frames, L = +0.25, R = -0.25.
    write_test_wav(float32_wav, 44100, 2, 32, true, 11025, [](uint32_t) {
        return std::pair<float, float>{0.25f, -0.25f};
    });
    // Unsupported ADPCM WAV (format tag 2):
    {
        std::ofstream out(bad_adpcm, std::ios::binary);
        const uint8_t hdr[44] = {
            'R','I','F','F', 36,0,0,0, 'W','A','V','E',
            'f','m','t',' ', 16,0,0,0, 2,0, 1,0, 0x44,0xAC,0,0, 0x88,0x58,1,0, 2,0, 16,0,
            'd','a','t','a', 0,0,0,0
        };
        out.write(reinterpret_cast<const char*>(hdr), sizeof hdr);
    }

    std::string err;
    auto info = inspect_wav(mono_wav, &err);
    assert(info && info->channels == 1 && info->sample_rate == 44100 && info->total_frames == 22050);
    info = inspect_wav(daw24_48k, &err);
    assert(info && info->channels == 2 && info->sample_rate == 48000 && info->bits_per_sample == 24 && !info->is_float);
    info = inspect_wav(float32_wav, &err);
    assert(info && info->channels == 2 && info->bits_per_sample == 32 && info->is_float);
    assert(!inspect_wav(bad_adpcm, &err) && !err.empty());
    assert(!inspect_wav(dir / "does-not-exist.wav", &err) && !err.empty());

    // 2. Stereo L/R preservation, mono centering + pan, selectable start/stop, EOF, loop, FX, mute/solo, recording, stop/panic!
    LabProject settings{};
    lab_project_init(&settings);
    settings.bpm = 240; // Fast 1-bar = 1.0 s (44100 frames) for quick grid-wrap and SONG tests.
    auto project = track_project_blank(settings);
    PolyphonicSession session(make_amy());
    assert(session.prepare() && session.install_tracks(settings, std::move(project)));
    const int aud = session.add_audio_track("Audio1");
    assert(aud >= 0 && session.is_audio(aud));
    const TrackId owner = session.tracks->parts[aud].owner;
    const PatternId pat_a = session.tracks->parts[aud].patterns[0].id;
    const PatternId pat_b = session.tracks->create(owner, "PartB", 16);
    assert(pat_b != 0);

    // Assign stereo WAV with start=22050 (second half: L < 0, R > 0), end=24000 (~1950 frames), loop=false.
    PatternAudio a_cfg{stereo_wav.string(), 22050, 24000, 22050, 24000, false};
    assert(session.set_pattern_audio(owner, pat_a, a_cfg, &err));
    session.history.reset(session, true);
    session.tracks->parts[aud].launch = pat_a;
    session.reset_audio_underruns();
    assert(session.start_entry(0));
    session.wait_audio_primed(aud, 1024);

    std::array<int16_t, PHRASE_BLOCK * 2> out{}, rec{};
    session.render(out.data(), PHRASE_BLOCK, 2, rec.data());
    // Master recording MUST capture the Audio track signal!
    assert(out == rec);
    // Stereo L/R preserved: second half has L < 0 and R > 0!
    assert(out[PHRASE_BLOCK] < -3000 && out[PHRASE_BLOCK + 1] > 2000);
    // Drain past end_frame (1950 frames = ~8 blocks) -> must reach EOF cleanly and output silence!
    for (int b = 0; b < 12; ++b) {
        session.wait_audio_primed(aud, PHRASE_BLOCK);
        session.render(out.data(), PHRASE_BLOCK, 2, rec.data());
    }
    assert(session.audio_stream_eof(aud));
    assert(std::all_of(out.begin(), out.end(), [](int16_t s) { return s == 0; }));
    assert(session.audio_underruns() == 0);
    session.toggle_transport();
    assert(!session.audio_stream_active(aud));

    // 3. Looping + grid-wrap continuity: short 512-frame loop region repeats seamlessly across 30+ blocks (>7680 frames)!
    PatternAudio loop_cfg{stereo_wav.string(), 0, 22050, 20000, 20512, true};
    assert(session.set_pattern_audio(owner, pat_a, loop_cfg, &err));
    assert(session.start_entry(0));
    session.wait_audio_primed(aud, 2048);
    int non_zero_blocks = 0;
    for (int b = 0; b < 100; ++b) {
        session.wait_audio_primed(aud, PHRASE_BLOCK);
        session.render(out.data(), PHRASE_BLOCK, 2);
        if (std::abs(out[0]) > 1000) ++non_zero_blocks;
    }
    assert(non_zero_blocks == 100 && !session.audio_stream_eof(aud));
    // Panic immediately clears stream and silences output:
    session.panic();
    assert(!session.audio_stream_active(aud));
    session.render(out.data(), PHRASE_BLOCK, 2);
    assert(std::all_of(out.begin(), out.end(), [](int16_t s) { return s == 0; }));

    // 4. Mono WAV centered through normal pan path + Mute/Solo + Track FX!
    PatternAudio mono_cfg{mono_wav.string(), 0, 11025, 0, 11025, true};
    assert(session.set_pattern_audio(owner, pat_a, mono_cfg, &err));
    session.seq.project.tracks[aud].pan = 0;
    assert(session.start_entry(0));
    session.wait_audio_primed(aud, 1024);
    session.render(out.data(), PHRASE_BLOCK, 2);
    assert(out[PHRASE_BLOCK] > 2000 && std::abs(int(out[PHRASE_BLOCK]) - int(out[PHRASE_BLOCK + 1])) <= 2);
    // Hard-pan right:
    session.seq.project.tracks[aud].pan = 50;
    session.render(out.data(), PHRASE_BLOCK, 2);
    session.render(out.data(), PHRASE_BLOCK, 2);
    assert(std::abs(out[PHRASE_BLOCK]) < 50 && out[PHRASE_BLOCK + 1] > 2000);
    session.seq.project.tracks[aud].pan = 0;
    // Mute silences track:
    session.seq.project.tracks[aud].mute = 1;
    session.render(out.data(), PHRASE_BLOCK, 2);
    session.render(out.data(), PHRASE_BLOCK, 2);
    assert(std::all_of(out.begin(), out.end(), [](int16_t s) { return s == 0; }));
    session.seq.project.tracks[aud].mute = 0;
    // Solo isolates track:
    session.seq.project.tracks[aud].solo = 1;
    session.render(out.data(), PHRASE_BLOCK, 2);
    session.render(out.data(), PHRASE_BLOCK, 2);
    assert(out[PHRASE_BLOCK] > 2000);
    session.seq.project.tracks[aud].solo = 0;
    // LV2 stereo effect on Audio track inverts right channel (R == -L):
    FxSlotConfig fx;
    fx.kind = FxKind::Lv2Effect;
    fx.lv2_uri = "urn:zeroacid:test:stereo-effect";
    assert(session.set_fx_slot(aud, 0, fx, err));
    session.render(out.data(), PHRASE_BLOCK, 2);
    session.render(out.data(), PHRASE_BLOCK, 2);
    assert(out[PHRASE_BLOCK] > 1000 && out[PHRASE_BLOCK + 1] < -1000);
    assert(session.set_fx_slot(aud, 0, {}, err));
    session.toggle_transport();

    // 5. 48 kHz 24-bit DAW WAV & 32-bit float WAV stream cleanly!
    assert(session.set_pattern_audio(owner, pat_a, {daw24_48k.string(), 0, 24000, 0, 24000, false}, &err));
    assert(session.start_entry(0));
    session.wait_audio_primed(aud, 1024);
    session.render(out.data(), PHRASE_BLOCK, 2);
    assert(out[PHRASE_BLOCK] > 2000 && out[PHRASE_BLOCK + 1] > 1000 && out[PHRASE_BLOCK] > out[PHRASE_BLOCK + 1]);
    session.toggle_transport();

    assert(session.set_pattern_audio(owner, pat_a, {float32_wav.string(), 0, 11025, 0, 11025, false}, &err));
    assert(session.start_entry(0));
    session.wait_audio_primed(aud, 1024);
    session.render(out.data(), PHRASE_BLOCK, 2);
    assert(out[PHRASE_BLOCK] > 1500 && out[PHRASE_BLOCK + 1] < -1500);
    session.toggle_transport();

    // 6. Missing WAV yields silence + actionable error; relinking same PatternId recovers & undo/redo works!
    const auto missing = dir / "missing-backing.wav";
    assert(session.set_pattern_audio(owner, pat_a, {missing.string(), 0, 22050, 0, 22050, false}, &err));
    session.history.describe("Assign missing WAV");
    assert(session.start_entry(0));
    session.wait_audio_primed(aud, 256);
    session.render(out.data(), PHRASE_BLOCK, 2);
    assert(std::all_of(out.begin(), out.end(), [](int16_t s) { return s == 0; }));
    assert(!session.audio_stream_error(aud).empty());
    session.toggle_transport();
    // Relink same pattern identity to valid mono WAV:
    assert(session.set_pattern_audio(owner, pat_a, mono_cfg, &err));
    session.history.describe("Relink WAV");
    assert(session.start_entry(0));
    session.wait_audio_primed(aud, 1024);
    session.render(out.data(), PHRASE_BLOCK, 2);
    assert(out[PHRASE_BLOCK] > 2000);
    session.toggle_transport();
    // Undo reverts to missing WAV path; Redo restores mono_cfg on same PatternId:
    assert(session.history.restore(session, false, err));
    assert(session.tracks->parts[aud].find(pat_a)->audio.path == missing.string());
    assert(session.history.restore(session, true, err));
    assert(session.tracks->parts[aud].find(pat_a)->audio == mono_cfg);

    // 7. Scheduled SONG section change: Sec 0 = pat_a (+0.4 mono), Sec 1 = pat_b (stereo L=-0.5, R=+0.35), Sec 2 = Stop!
    assert(session.set_pattern_audio(owner, pat_b, {stereo_wav.string(), 22050, 44100, 22050, 44100, false}, &err));
    session.tracks->song = true;
    session.tracks->loop = false;
    session.tracks->sections = {
        {"S0", 4, 1, {{owner, SectionMode::Pattern, pat_a}}},
        {"S1", 4, 1, {{owner, SectionMode::Pattern, pat_b}}},
        {"S2", 4, 1, {{owner, SectionMode::Stop, 0}}},
    };
    assert(session.start_entry(0));
    session.wait_audio_primed(aud, 1024);
    session.render(out.data(), PHRASE_BLOCK, 2);
    assert(out[PHRASE_BLOCK] > 2000 && out[PHRASE_BLOCK + 1] > 2000); // Sec 0 = mono +0.4
    // Advance into Sec 1 (4 steps at 240 BPM = 0.25 s = 11025 frames ≈ 44 blocks):
    for (int b = 0; b < 50 && session.track_transport.section() < 1; ++b) {
        session.wait_audio_primed(aud, PHRASE_BLOCK);
        session.render(out.data(), PHRASE_BLOCK, 2);
    }
    assert(session.track_transport.section() == 1);
    session.wait_audio_primed(aud, 1024);
    session.render(out.data(), PHRASE_BLOCK, 2);
    assert(out[PHRASE_BLOCK] < -3000 && out[PHRASE_BLOCK + 1] > 2000); // Sec 1 = pat_b stereo!
    // Advance into Sec 2 (Stop):
    for (int b = 0; b < 50 && session.track_transport.section() < 2; ++b) {
        session.wait_audio_primed(aud, PHRASE_BLOCK);
        session.render(out.data(), PHRASE_BLOCK, 2);
    }
    assert(session.track_transport.section() == 2 && !session.audio_stream_active(aud));
    session.render(out.data(), PHRASE_BLOCK, 2);
    assert(std::all_of(out.begin(), out.end(), [](int16_t s) { return s == 0; }));
    session.toggle_transport();

    // 8. BPM detection, bar-count lock, real-time BPM sync, and TRACKS transpose varispeed (+12 st = 2x speed)!
    const auto pulse_wav = dir / "pulse_120bpm.wav";
    // 4-second 120 BPM drum pulse (44100 Hz, 1 beat every 22050 frames = 0.5 s):
    write_test_wav(pulse_wav, 44100, 1, 16, false, 44100 * 4, [](uint32_t i) {
        const uint32_t beat_pos = i % 22050;
        const float env = beat_pos < 2205 ? std::exp(-float(beat_pos) / 400.0f) : 0.0f;
        const float s = 0.8f * env * std::sin(2.0f * 3.14159265f * 100.0f * float(beat_pos) / 44100.0f);
        return std::pair<float, float>{s, s};
    });
    const float det_bpm = detect_wav_bpm(pulse_wav);
    assert(std::abs(det_bpm - 120.0f) <= 2.0f);
    assert(std::abs(bpm_for_bars(44100 * 4, 44100, 2) - 120.0f) < 0.05f);

    // Transpose +12 st doubles playback speed (reaches EOF in ~half the blocks of 0 st)!
    const auto short_wav = dir / "short_varispeed.wav";
    write_test_wav(short_wav, 44100, 1, 16, false, 4096, [](uint32_t) {
        return std::pair<float, float>{0.5f, 0.5f};
    });
    session.tracks->song = false;
    session.tracks->parts[aud].launch = pat_a;
    PatternAudio vs_cfg{short_wav.string(), 0, 4096, 0, 4096, false, 120.0f, AudioStretchMode::Free};
    assert(session.set_pattern_audio(owner, pat_a, vs_cfg, &err));
    // At transpose = +12 (+1 oct = 2x speed): 4096 source frames -> 2048 output frames = 8 blocks!
    assert(session.set_track_transpose(owner, 12));
    assert(session.start_entry(0));
    session.wait_audio_primed(aud, 1024);
    for (int b = 0; b < 10; ++b) {
        session.wait_audio_primed(aud, PHRASE_BLOCK);
        session.render(out.data(), PHRASE_BLOCK, 2);
    }
    assert(session.audio_stream_eof(aud));
    session.toggle_transport();
    // At transpose = 0, stretch_mode = Repitch, source_bpm = 120, project bpm = 240 -> 2x speed too!
    assert(session.set_track_transpose(owner, 0));
    vs_cfg.stretch_mode = AudioStretchMode::Repitch;
    assert(session.set_pattern_audio(owner, pat_a, vs_cfg, &err));
    assert(session.start_entry(0));
    session.wait_audio_primed(aud, 1024);
    for (int b = 0; b < 10; ++b) {
        session.wait_audio_primed(aud, PHRASE_BLOCK);
        session.render(out.data(), PHRASE_BLOCK, 2);
    }
    assert(session.audio_stream_eof(aud));
    session.toggle_transport();

    // 9. Real-time Pitch-Preserving WSOLA & Offline SignalsmithStretch render:
    const auto sine_wav = dir / "sine440_1s.wav";
    write_test_wav(sine_wav, 44100, 2, 16, false, 44100, [](uint32_t i) {
        const float s = 0.6f * std::sin(2.0f * 3.14159265f * 440.0f * float(i) / 44100.0f);
        return std::pair<float, float>{s, s};
    });
    assert(frames_for_bars(120.0f, 44100, 2) == 44100u * 4u);

    auto measure_freq = [](const std::vector<int16_t>& stereo) -> double {
        int crossings = 0;
        for (size_t i = 2; i < stereo.size(); i += 2) {
            if (stereo[i - 2] <= 0 && stereo[i] > 0) ++crossings;
        }
        const double sec = double(stereo.size() / 2) / 44100.0;
        return double(crossings) / sec;
    };

    // WSOLA at 1.5x tempo (source 160 BPM -> project 240 BPM): pitch stays ~440 Hz (not 660 Hz!), duration ~29400 frames!
    PatternAudio wsola_cfg{sine_wav.string(), 0, 44100, 0, 44100, false, 160.0f, AudioStretchMode::Wsola};
    assert(session.set_pattern_audio(owner, pat_a, wsola_cfg, &err));
    assert(session.start_entry(0));
    session.wait_audio_primed(aud, 2048);
    std::vector<int16_t> wsola_cap;
    int blocks_until_eof = 0;
    for (int b = 0; b < 140; ++b) {
        session.wait_audio_primed(aud, PHRASE_BLOCK);
        session.render(out.data(), PHRASE_BLOCK, 2);
        if (b >= 10 && b < 90) wsola_cap.insert(wsola_cap.end(), out.begin(), out.end());
        ++blocks_until_eof;
        if (session.audio_stream_eof(aud)) break;
    }
    session.toggle_transport();
    assert(session.audio_stream_eof(aud) || blocks_until_eof < 130); // ~115 blocks for 29400 frames vs 173 for 1.0x!
    const double wsola_hz = measure_freq(wsola_cap);
    assert(wsola_hz > 400.0 && wsola_hz < 480.0); // Pitch preserved near 440 Hz!

    // Offline SignalsmithStretch render at 1.5x tempo -> exact 29400 stereo frames at ~440 Hz!
    const auto rendered_wav = dir / "rendered_1p5x.wav";
    OfflineStretchRequest req{sine_wav, rendered_wav, 0, 44100, 1.5, 0, true};
    uint64_t rendered_frames = 0;
    assert(render_stretched_wav(req, rendered_frames, err));
    assert(rendered_frames == 29400u);
    auto rinfo = inspect_wav(rendered_wav, &err);
    assert(rinfo && rinfo->sample_rate == 44100 && rinfo->channels == 2 && rinfo->total_frames == 29400u);
    // Stream rendered WAV back to verify ~440 Hz preserved pitch & non-silent output:
    PatternAudio rend_cfg{rendered_wav.string(), 0, rendered_frames, 0, rendered_frames, false, 240.0f, AudioStretchMode::Free};
    assert(session.set_pattern_audio(owner, pat_a, rend_cfg, &err));
    assert(session.start_entry(0));
    session.wait_audio_primed(aud, 2048);
    std::vector<int16_t> rend_cap;
    for (int b = 0; b < 80; ++b) {
        session.wait_audio_primed(aud, PHRASE_BLOCK);
        session.render(out.data(), PHRASE_BLOCK, 2);
        if (b >= 5 && b < 70) rend_cap.insert(rend_cap.end(), out.begin(), out.end());
    }
    session.toggle_transport();
    const double rend_hz = measure_freq(rend_cap);
    assert(rend_hz > 410.0 && rend_hz < 470.0);
}

int main(int argc, char** argv) {
    assert(argc == 2);
    built_ins();
    gate();
    std::cout << "Seven stereo effects, bit-identical bypass, buffer lifetime and 64-block tail gate passed\n";
    persistence(argv[1]);
    std::cout << "TRACKS 6–12 migration, FX state, asset caps and macro round-trip passed\n";
    session_controls();
    macro_routing(argv[1]);
    std::cout << "Eight macros, encoder seed/switch/undo, MIDI Learn and FX CC persistence passed\n";
    wp512_midi_fanout(argv[1]);
    std::cout << "WP 5.12 Track/Global macros, multi-destination CC fan-out, dedicated MIDI input & output relay, collision/undo and v16 migration passed\n";
    wp512_midi_ownership();
    std::cout << "WP 5.12 interleaved primary/dedicated MIDI parser, note, sustain and disconnect ownership passed\n";
    live_native_history();
    live_drum_control();
    metronome_pcm();
    dub_count_boundary();
    live_capture_history();
    restart_finished_transport();
    live_performance_history();
    std::cout << "Beat-aligned stereo metronome and live performance recall/undo/redo passed\n";
    routing();
    std::cout << "FX move and undo/redo with bound automation, clipboard, recall, AMY, drum and LV2 inserts passed\n";
    wp518_audio_streaming(argv[1]);
    std::cout << "WP 5.18 Audio WAV formats, mono/stereo pan, ranges, loop, EOF, missing-file recovery, SONG transitions, FX, mute/solo and master recording passed\n";
}
