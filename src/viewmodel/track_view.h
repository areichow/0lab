// SPDX-License-Identifier: MIT
#pragma once
#include "../app/input_router.h"
#include "polyphonic/track_project.h"
#include <algorithm>

namespace viewmodel {

struct DrumLaneView {
    std::string name;
    int pitch = 0;
    bool muted = false;
};

struct QuickControlView {
    std::string name;
    float value = 0;
};

enum class PolyZoom : uint8_t { Quarter, Half, Normal, Double, Quad };

constexpr int poly_zoom_steps(PolyZoom zoom) {
    switch (zoom) {
    case PolyZoom::Quarter: return 64;
    case PolyZoom::Half: return 32;
    case PolyZoom::Normal: return 16;
    case PolyZoom::Double: return 8;
    case PolyZoom::Quad: return 4;
    }
    return 16;
}

constexpr int poly_zoom_rows(PolyZoom zoom) {
    switch (zoom) {
    case PolyZoom::Quarter: return 36;
    case PolyZoom::Half: return 24;
    default: return 12;
    }
}

constexpr const char* poly_zoom_label(PolyZoom zoom) {
    switch (zoom) {
    case PolyZoom::Quarter: return "0.25x";
    case PolyZoom::Half: return "0.5x";
    case PolyZoom::Normal: return "1x";
    case PolyZoom::Double: return "2x";
    case PolyZoom::Quad: return "4x";
    }
    return "1x";
}

struct SequencerView {
    std::vector<model::TrackNote> notes;
    std::array<DrumLaneView, 8> drums;
    std::array<QuickControlView, 4> controls;
    model::PatternRange scope;
    uint32_t first_tick = 0;
    uint32_t visible_ticks = LAB_BAR;
    PolyZoom zoom = PolyZoom::Normal;
    int step = 0, steps = 16, pitch = 60, play_step = -1;
    int lane_first = 0, lane_count = 0, lane = 0;
    int track_transpose = 0, skipped_notes = 0;
    bool quantized = false;
    model::InputQuantize input_quantize = model::InputQuantize::Off;
    model::PropTarget active_prop = model::PropTarget::Gate;
    std::string gate_text, vel_text, micro_text, prob_text, pitch_text, slide_text, quant_text;
    std::string inspector, timing;
};

struct PatternCardView {
    std::string tag, name;
    int steps = 0;
    bool quantized = false, playing = false, editing = false, queued = false;
    bool start = false, start_chain = false, start_song = false;
};

struct PatternBankView {
    std::array<PatternCardView, 8> cards;
    std::array<std::string, 5> chain;
    int chain_focus = -1, chain_steps = 0;
    bool chain_on = false;
    int chain_first = 0, chain_total = 0;
};

struct AutomationView {
    struct Parameter { std::string name; bool authored = false; };
    struct Point { uint32_t tick; float value; };
    std::array<Parameter, 4> parameters;
    std::array<float, 16> bars{};
    std::vector<Point> points;
    std::string inspector;
    float base = 0;
    bool writing = false, override = false, valid = false;
};

struct ControlChooserView {
    static constexpr int rows = 7;
    std::array<std::string, rows> names;
    std::string title;
    int first = 0, focus = 0, total = 0;
};

struct EngBrowserView {
    static constexpr int kVisibleRows = 6;
    struct Row {
        std::string label;
        std::string badge;
        bool selected = false;
        bool current = false;
        bool available = true;
        bool has_children = false;
    };
    struct Column {
        std::string title;
        std::string position;
        std::array<Row, kVisibleRows> rows;
        int count = 0;
        bool active = false;
        int first = 0, total = 0;

        void set_rows(const std::vector<Row>& all, int selected, std::string heading, bool focused) {
            title = std::move(heading);
            active = focused;
            total = int(all.size());
            selected = std::clamp(selected, 0, std::max(0, total - 1));
            position = std::to_string(total ? selected + 1 : 0) + "/" + std::to_string(total);
            first = std::clamp(selected - kVisibleRows / 2, 0, std::max(0, total - kVisibleRows));
            count = std::min(kVisibleRows, total - first);
            for (int i = 0; i < count; ++i) {
                rows[i] = all[first + i];
                rows[i].selected = first + i == selected;
            }
        }
    };
    bool visible = false;
    bool details_expanded = false;
    std::string breadcrumb;
    std::string summary_line1;
    std::string summary_line2;
    std::array<Column, 3> columns;
    std::string detail_title;
    std::string detail_family;
    std::string detail_status;
    bool detail_available = true;
    std::vector<std::string> detail_lines;
    int detail_scroll = 0;
};

struct EngineView {
    struct Control {
        int index = -1;
        std::string name, value;
        float base = 0, effective = 0;
        bool asset = false, active = true, effective_marker = true;
    };
    std::array<Control, 8> cards;
    ControlChooserView categories;
    std::string scope, previous_scope, next_scope, info, notice, patch, summary;
    int focus = -1;
    bool valid = false, scope_focus = false;
};

struct AudioEngineView {
    bool visible = false;
    std::string pattern_label;
    std::string file_name;
    std::string format_info;
    bool file_ok = false;
    bool has_file = false;
    std::string start_text;
    std::string end_text;
    std::string loop_text;
    std::string loop_start_text;
    std::string loop_end_text;
    std::string sync_text;
    std::string bpm_text;
    std::string step_label;
    bool loop_on = false;
    model::AudioStretchMode stretch_mode = model::AudioStretchMode::Free;
    int focus = 0;
    uint64_t underruns = 0;
    std::string notice;
};

struct FxRackView {
    static constexpr size_t detail_columns = 46;
    struct Slot {
        std::string name, signal, label;
        bool active = false;
    };
    struct Choice {
        std::string name, label;
        bool available = false;
    };
    std::array<Slot, instrument::kTrackFxSlots> slots;
    static constexpr int choice_rows = 5, parameter_rows = 3;
    std::array<EngineView::Control, parameter_rows> sliders;
    std::array<Choice, choice_rows> choices;
    std::string state, notice, browser_position, detail, browser_title;
    int selected = 0, focus = -1, destination = -1, choice = -1;
    bool visible = false, routing_only = false, parameter_focus = false;
    int parameter_first = 0, parameter_total = 0;
    int choice_first = 0, choice_total = 0;
};

struct RoutingView {
    struct Pad {
        std::string name;
        int input = 0, output = 0;
    };
    std::array<EngineView::Control, 8> cards;
    std::array<Pad, 16> pads;
    std::string summary, notice;
    int focus = -1;
    bool visible = false, drum_map = false, output_map = false;
};

struct ScalePickerView {
    bool visible = false;
    int column = 0; // 0 = root (left), 1 = scale (right)
    int root = 0;
    int scale = 0;
    int root_first = 0;
    int scale_first = 0;
};

enum class PlayFocus { Keys, ScaleRoot, Velocity };

struct PlayView {
    struct Key {
        std::string label;
        bool active = false, available = false, muted = false, gap = false, root = false;
    };
    std::array<Key, model::musical_keys.size()> keys;
    std::array<float, LAB_ENCODERS> levels{};
    std::string scale, root, chord;
    int velocity = 95, octave = 3;
    PlayFocus focus = PlayFocus::Keys;
    bool drums = false, latch = false, meters = true;
    ScalePickerView picker;
};

enum class ModalKind { None, EngineReset, Confirm, Clear, Quantize, Transpose, LearnConflict, Text, Loading };
struct TrackModalView {
    int first = 0, total = 0;
    ModalKind kind = ModalKind::None;
    std::string title, target, scope, loss, hint;
    std::array<std::string, 5> fields;
    int field = -1;
    float progress = 0.0f;
};

struct BatteryView {
    bool present = false;
    bool charging = false;
    bool low = false;
    int percent = -1;
};

struct MasterMeterView {
    float left = 0.0f;
    float right = 0.0f;
    bool clip_latched = false;
};

enum class TrackFilter : uint8_t { All, Drums, Synth, Plugin, Midi, Audio };

struct TracksView {
    struct Row {
        int track_number = 0;
        std::string name;
        std::string type_badge;
        std::string engine_label;
        std::string start_pattern;
        model::TrackType type = model::TrackType::Synth;
        bool mono = false;
        bool active = false;
        bool muted = false;
        bool soloed = false;
        bool selected = false;
        bool start_play_icon = false;
        bool start_queued = false;
        bool start_song = false;
        bool playing = false;
        int8_t transpose = 0;
        int skipped_notes = 0;
        int step = 0;
        int steps = 16;
        float peak = 0.0f;
    };
    static constexpr int kRowsPerPage = 6;
    std::array<Row, kRowsPerPage> rows;
    int row_count = 0;
    int total_tracks = 0;
    int filtered_tracks = 0;
    int page = 0;
    int pages = 1;
    int voices_used = 0;
    int voices_max = LAB_MAX_VOICES;
    std::string asset_summary;
    TrackFilter filter = TrackFilter::All;
    bool filter_focus = false;
    bool reorder_mode = false;
    bool visible = false;
    std::string notice;
    ControlChooserView add_chooser;
};

struct SetupView {
    struct Row {
        std::string label;
        std::string value;
        bool active = false;
        bool modified = false;
    };
    static constexpr int kSeqSettings = 11;
    static constexpr int kMidiLog = kSeqSettings + 1;
    static constexpr int kAbout = kMidiLog + 1;
    static constexpr int kRowCount = kAbout + 1;
    static constexpr int kVisibleRows = 11;
    std::array<Row, kRowCount> rows;
    int focus = 0;
    int first = 0;
    bool dirty = false;
    bool about = false;
    bool visible = false;
    std::string diag_battery;
    std::string diag_cpu;
    std::string diag_audio;
    std::string diag_midi;
    std::string diag_encoder;
    std::array<int32_t, 4> cpu_cores{-1, -1, -1, -1};
};

struct MidiMonitorView {
    static constexpr int page_size = 7;
    bool visible = false, paused = false, back = false, forward = false;
    int focus = -1, row_count = 0;
    uint64_t dropped = 0;
    std::array<int32_t, 4> cpu_cores{-1, -1, -1, -1};
    std::string direction, type, menu_title;
    std::array<std::string, 3> filters;
    std::vector<std::string> options;
    int option = 0, first_option = 0, first = 0, total = 0;
    std::array<std::array<std::string, 7>, page_size> rows;
};

struct PatchManagerView {
    bool visible = false;
    std::string heading, status, hint;
    EngBrowserView library;
    std::array<std::string, 6> rows;
    std::array<std::string_view, 5> keys;
    int focus = -1, first = 0, total = 0;
};

struct SeqSettingsView {
    struct Row {
        std::string label;
        std::string value;
        bool modified = false;
        bool selected = false;
    };
    static constexpr int kRowCount = 5;
    std::array<Row, kRowCount> rows;
    int focus = 0;
    bool dirty = false;
    bool visible = false;
    std::string notice;
};

struct I2cDevicesView {
    struct Row {
        std::string id;
        std::string port;
        std::string kind;
        std::string status;
        std::string detail;
        bool connected = false;
        bool selected = false;
        bool is_encoder = true;
        uint8_t step = 2;
    };
    static constexpr int kVisibleRows = 7;
    std::array<Row, kVisibleRows> rows;
    int row_count = 0;
    int total_rows = 0;
    int focus = 0;
    int first = 0;
    bool visible = false;
    bool enabled = false;
    bool grove_powered = false;
    bool hub_detected = false;
    uint8_t hub_address = 0;
    std::string bus;
    std::string notice;
};

struct LedColorPickerView {
    static constexpr int kVisiblePresets = 6;
    bool visible = false;
    bool rgb_pane = false;
    bool is_auto = true;
    int preset_index = 0;
    int preset_first = 0;
    int rgb_channel = 0; // 0 = R, 1 = G, 2 = B
    uint8_t r = 72;
    uint8_t g = 160;
    uint8_t b = 255;
    uint32_t auto_rgb = 0x48A0FFu;
    std::string target_label; // e.g. "DIR D1" or "H0 D2"
};

struct SourcePickerView {
    static constexpr int kVisibleCategories = 6;
    static constexpr int kVisibleItems = 6;
    struct CategoryRow {
        std::string name;
        int count = 0;
        bool selected = false;
    };
    struct ItemRow {
        std::string label;
        std::string status;
        bool connected = false;
        bool selected = false;
    };
    bool visible = false;
    bool right_focus = true;
    std::string title;
    std::string target_label;
    std::string left_header = "BUS";
    std::string right_header = "DEVICES";
    std::array<CategoryRow, kVisibleCategories> categories;
    int cat_count = 0;
    int cat_first = 0;
    int cat_total = 0;
    std::array<ItemRow, kVisibleItems> items;
    int item_count = 0;
    int item_first = 0;
    int item_total = 0;
};

struct LearnManagerView {
    struct Row {
        int channel = 1;
        int cc = 0;
        int shared_count = 1;
        bool explicit_channel = false;
        bool global_macro = false;
        bool is_i2c = false;
        bool is_midi_out = false;
        bool is_control = false;
        bool is_discrete = false;
        bool has_led = false;
        bool learning = false;
        bool selected = false;
        uint32_t led_rgb = 0;
        std::string scope_badge;
        std::string ch_text;
        std::string ctl_text;
        std::string source;
        std::string target;
        std::string depth_text;
        std::string offset_text;
        float depth = 1.0f;
        float offset = 0.0f;
    };
    static constexpr int kVisibleRows = 7;
    std::array<Row, kVisibleRows> rows;
    int row_count = 0;
    int total_rows = 0;
    int total_all = 0;
    int focus = 0;
    int first = 0;
    int channel_filter = 0; // 0 = ALL, 1..16 = CH 1..16, 17 = I2C, 18 = OUT, 19 = BTN
    int edit_field = 0;     // 0 = DEPTH, 1 = OFFS, 2 = CC/DIAL, 3 = CH/UNIT, 4 = SRC/DST, 5 = SCP/DIAL, 6 = LED COLOR
    bool filter_focus = false;
    bool learn_all_channels = false;
    bool selected_is_i2c = false;
    bool selected_has_led = false;
    uint32_t selected_led_rgb = 0;
    std::string selected_led_name;
    bool visible = false;
    std::string source_prefix = "SRC:";
    std::string selected_source;
    std::string formula;
    std::string notice;
    LedColorPickerView led_picker;
    SourcePickerView source_picker;
};

struct MixerView {
    struct Strip {
        int track_number = 0;
        std::string label;
        int level = 0;
        int pan = 0;
        float peak = 0.0f;
        bool muted = false;
        bool soloed = false;
        bool selected = false;
        bool empty = true;
        model::TrackType type = model::TrackType::Synth;
        model::SeqViewMode mode = model::SeqViewMode::Poly;
    };
    std::array<Strip, 8> strips;
    int bank = 0;
    int banks = 1;
    int focus_strip = 0;
    bool pan_focus = false;
    bool master_focus = false;
    int master_level = 0;
    float master_left = 0.0f;
    float master_right = 0.0f;
    float master_peak = 0.0f;
    uint32_t clip_count = 0;
    bool recording_wav = false;
    uint32_t wav_seconds = 0;
    bool visible = false;
};

struct SongView {
    struct Cell {
        model::SectionMode mode = model::SectionMode::Stop;
        std::string label;
        bool silent_continue = false;
        bool exists = false;
        bool focused = false;
    };
    struct Row {
        int index = 0;
        std::string name;
        int steps = 64;
        int repeats = 1;
        bool selected = false;
        bool playing = false;
        std::array<Cell, 8> cells;
    };
    static constexpr int kVisibleRows = 5;
    std::array<Row, kVisibleRows> rows;
    std::array<int, 8> track_numbers{};
    std::array<bool, 8> track_exists{};
    int row_count = 0;
    int first_row = 0;
    int total_sections = 0;
    int selected_section = 0;
    int playing_section = -1;
    int bank = 0;
    int banks = 1;
    int focus_col = 0;
    bool song_mode = false;
    bool loop = false;
    bool header_focus = false;
    int header_field = 0;
    bool visible = false;
    std::string notice;
};

struct FileOverlayView {
    static constexpr int kVisibleRows = 5;
    std::string title, subtitle, notice, hint;
    std::array<std::string, kVisibleRows> rows;
    int first = 0, total = 0, focus = 0;
};

struct FilesView {
    static constexpr int kVisibleRows = 5;
    std::array<std::string, kVisibleRows> entries;
    std::array<std::string, 3> details;
    std::string audio, midi, encoder, notice;
    int tab = 0, focus = 0, first = 0, total = 0;
    bool visible = false, tabs_focused = true, audition = false;
};

struct HelpView {
    static constexpr int kVisibleRows = 9;
    struct Row {
        std::string key;
        std::string text;
        bool section = false;
        bool selected = false;
        bool current = false;
    };
    bool visible = false;
    bool toc_focus = false;
    std::string topic_id;
    std::string section_title;
    std::string topic_title;
    std::string context_label;
    std::string position_label;
    std::array<Row, kVisibleRows> rows;
    int row_count = 0;
    int total_rows = 0;
    int first_row = 0;
    bool page_back = false;
    bool page_forward = false;
};

enum class SeqFocus { Grid, Parameter, Bar };

struct TrackView {
    int list_first = 0, list_total = 0;
    SequencerView seq;
    PatternBankView bank;
    AutomationView automation;
    ControlChooserView auto_chooser;
    ControlChooserView tools_chooser;
    EngineView engine;
    AudioEngineView audio_eng;
    EngBrowserView eng_browser;
    PlayView keyboard;
    FxRackView fx;
    RoutingView routing;
    LearnManagerView learn_manager;
    I2cDevicesView i2c_devices;
    SeqSettingsView seq_settings;
    PatchManagerView patch_manager;
    SetupView setup;
    MidiMonitorView midi_monitor;
    FilesView files;
    FileOverlayView file_overlay;
    HelpView help;
    TracksView tracks;
    MixerView mixer;
    SongView song_matrix;
    BatteryView battery;
    MasterMeterView master_meter;
    struct {
        std::array<EngineView::Control, LAB_ENCODERS> cards;
        std::array<std::string, LAB_ENCODERS> cc;
        std::string route;
        int focus = -1;
    } macros;
    TrackModalView modal;
    int track_count = 0, pattern_count = 0, time_focus = 0, count_beats = 0;
    std::array<bool, LAB_TRACKS> muted{}, soloed{};
    std::array<std::string, 9> time_fields;
    model::LaunchQuantize launch_quantize = model::LaunchQuantize::Bar;
    int octave = 3, velocity = 95, mute_bank = 0;
    bool kit_macros = false, time_drawer = false, play_drawer = false, accent = false, chord_stack = false;
    bool step_entry_gate = false, shift_compact = false;
    bool time_mode_blocked = false;
    SeqFocus seq_focus = SeqFocus::Grid;
    std::string property_name;
    model::Screen screen = model::Screen::Seq;
    model::SeqViewMode mode = model::SeqViewMode::Poly;
    model::TrackType type = model::TrackType::Synth;
    std::string title, track_label, status, seq_notice, playing_pattern, editing_pattern, queued_pattern;
    std::string context, property, pager, go_buffer, go_destination;
    std::array<std::string, 7> rows;
    int bpm = 120;
    bool confirmation = false, body_ready = false, input_overlay = false;
    bool playing = false, song = false, dirty = false, follow = false;
    bool recording_master = false, page_back = false, page_forward = false;
    bool overdub = false, taking = false, second_pane = false;
    bool shift = false, go = false, global_places = false, go_places = false, pattern_queue = false;
    app::AltMode alt = app::AltMode::Off;
    app::Scope scope = app::Scope::None;
};
}
