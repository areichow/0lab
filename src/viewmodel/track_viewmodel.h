// SPDX-License-Identifier: MIT
#pragma once
#include "base_viewmodel.h"
#include "confirmation.h"
#include "device_status.h"
#include "track_view.h"
#include "../app/input_router.h"
#include "polyphonic/track_file.h"
#include "polyphonic/midi_import.h"
#include <chrono>
#include <future>
#include <string_view>
#include <functional>
#include <utility>
#include <set>
#include <unordered_map>

namespace viewmodel {

struct SequenceStepValues;

class TrackViewModel {
public:
    using ProgressPresenter = std::function<void(const std::string& status, float progress)>;
    explicit TrackViewModel(BaseViewModel&);
    bool open(bool blank = false, ProgressPresenter startup_progress = {});
    void set_progress_presenter(ProgressPresenter presenter) { progress_presenter_ = std::move(presenter); }
    void set_device_status(const platform::DeviceStatus& status, bool battery_low);
    bool browsing() const { return browser_ != Browser::None; }
    bool mode();
    void discard_or(std::string operation, std::function<void()>);
    bool confirming() const { return bool(dialog_.accept); }
    void confirm_key(std::string_view);
    const std::string& copy_text();
    void paste_text(std::string_view = {});
    bool naming() const { return prompt_ != Prompt::None; }
    void name_key(int);
    void set_dx7_factory(std::filesystem::path folder) { dx7_factory_ = std::move(folder); }
    void set_help_file(std::filesystem::path file) { help_.path = std::move(file); help_.loaded = false; }
    void set_file_templates(std::filesystem::path folder) { template_folder_ = std::move(folder); }
    void action(std::string_view, bool shift = false);
    app::InputContext input_context();
    void input(app::InputCommand);
    model::PatternId playing_pattern();
    model::PatternId editing_pattern();
    model::Screen screen() const { return page_; }
    app::Scope scope() const { return scope_; }
    model::SeqViewMode seq_view_mode();
    model::PropTarget prop_target() const { return page_ == model::Screen::Mixer ? mixer_prop_ : prop_target_; }
    model::LaunchQuantize launch_quantize() const { return launch_quantize_; }
    void note(int token, int key_index);
    void release(int key);
    void release_all();
    void set_shift_active(bool active);
    struct SetupNotice {
        enum Tone { Success, Warning, Error };
        std::string text;
        Tone tone;
    };
    std::optional<SetupNotice> take_setup_notice() { return std::exchange(setup_notice_, std::nullopt); }
    TrackView snapshot();
    void refresh();
private:
    enum class Browser { None, Add, EngBrowser, NativeVoice, Fx, Macro, LearnManager, I2cDevices, SeqSettings, PatchManager };
    enum class Prompt { None, Bar, PlayVelocity, SeqParam, Open, Save, RenameFile, DuplicateFile, Pattern, Duplicate, RenamePattern, PadName, RenameTrack, RenameSection, Synth, Drum, Pcm, Midi, Audio, Sample, Patch };
    bool install(LabProject&, model::TrackProject, std::string name, bool clean,
                 ProgressPresenter startup_progress = {});
    void example(bool dense, bool blank = false, bool mc101 = false, bool sparse_long = false,
                 ProgressPresenter startup_progress = {});
    void ensure_lv2_catalog();
    void run_with_loading(const std::string& title, const std::string& initial_status,
                          const std::function<void(const model::PolyphonicSession::LoadProgress&)>& body);
    void mixed_example();
    void browser_action(std::string_view, bool);
    void ask(std::string title, std::string target, std::string detail, std::function<void()>);
    void confirm_pattern(model::TrackId, const model::TrackPattern&, model::PatternAction, int value = 0);
    void delete_seq(bool options = false);
    void dialog_view(TrackView&) const;
    struct FileStamp {
        uintmax_t device, inode, bytes;
        std::filesystem::file_time_type modified;
        bool operator==(const FileStamp& other) const {
            return device == other.device && inode == other.inode &&
                   bytes == other.bytes && modified == other.modified;
        }
    };
    static std::optional<FileStamp> file_stamp(const std::filesystem::path&);
    struct FileEntry {
        std::filesystem::path path;
        std::optional<FileStamp> stamp;
    };
    enum class FileTab { Projects, Templates, Wav, Midi };
    void save(const std::string&, std::optional<FileStamp>);
    void request_save(const std::string&, bool confirm_existing);
    void save_prompt(bool portable = false);
    void open_file(const std::string&);
    void open_entry(FileEntry, bool from_template);
    void refresh_files();
    void inspect_file();
    void select_file_tab(FileTab);
    void files_softkey(int);
    bool files_input(app::InputCommand);
    void files_view(TrackView&);
    void load_file();
    void audition_file(const FileEntry&);
    void file_name_prompt(bool duplicate);
    void rename_file();
    void duplicate_file();
    enum class FileKind { Unsupported, Project, Wav, Midi, Bundle };
    static FileKind file_kind(const std::filesystem::path&);
    struct FilePicker {
        struct Entry { std::filesystem::path path; std::string label; bool directory; std::optional<FileStamp> stamp; };
        std::filesystem::path directory;
        std::vector<Entry> entries;
        std::function<bool(const std::filesystem::path&)> eligible;
        std::function<void(const FileEntry&)> accept;
        int row = 0, first = 0;
        bool hide_ineligible = false;
    };
    void open_file_picker(std::function<bool(const std::filesystem::path&)>,
                          std::function<void(const FileEntry&)>,
                          bool hide_ineligible = false);
    bool browse_directory(const std::filesystem::path&, const std::filesystem::path& select = {});
    bool file_overlay_input(app::InputCommand);
    void file_overlay_view(FileOverlayView&) const;
    void start_midi_import(const FileEntry&);
    void midi_import_input(app::InputCommand);
    void midi_import_view(FileOverlayView&) const;
    void prepare_midi_import();
    void commit_midi_import();
    void delete_file();
    bool file_unchanged(const FileEntry&);
    const FileEntry* selected_file() const;
    void open_patch_manager();
    void refresh_patch_list();
    void refresh_patch_midi();
    bool patch_manager_input(app::InputCommand);
    void patch_manager_view(TrackView&) const;
    void patch_prompt(std::string title, std::string initial, bool path, std::function<void(std::string)>);
    void load_dx7_file(const std::filesystem::path&);
    void recall_patch(const model::PatchPreset&, const std::string& factory_uri = {});
    bool apply_library_patch(model::TrackId, const model::PatchPreset&, const std::string& factory_uri,
                             bool replace, std::string& error);
    struct LibraryEntry { std::string name, detail, uri; int rom = -1; FileEntry file; };
    struct LibraryEngine {
        std::string id, name, family;
        EngineId native = ENGINE_MIDI;
        std::vector<LibraryEntry> user;
    };
    std::vector<LibraryEngine> patch_engines(bool user_only) const;
    std::vector<LibraryEntry> user_patches(const std::string& engine) const;
    static int drum_items(int category);
    static constexpr std::array<const char*, 2> factory_kits{"CR-78", "DR-110"};
    std::optional<LibraryEntry> pcm_preset_entry(int row) const;
    void select_patch_engine();
    void recall_eng_library_patch(const LibraryEngine&, const LibraryEntry&);

    void store_patch(model::PatchPreset, std::optional<FileEntry> rename = {});
    void export_patch(std::vector<model::Dx7Voice>);
    struct PatchManager {
        enum class Tab { User, Factory, Files, Midi };
        enum class Mode { List, Voices, Export };
        model::TrackId owner = 0;
        std::string engine, active_engine, label, notice, source;
        std::filesystem::path folder;
        std::vector<LibraryEntry> user, factory, files;
        std::vector<LibraryEngine> engines;
        int engine_row = 0, depth = 2;
        std::vector<model::Dx7Voice> imported, bank;
        Tab tab = Tab::User;
        Mode mode = Mode::List, export_return = Mode::List;
        int row = 0, file_row = 0;
        std::string prompt_title;
        std::function<void(std::string)> accept;
        bool path_prompt = false;
    } patches_;
    std::filesystem::path dx7_factory_;
    std::vector<model::Dx7Voice> midi_dx7_;
    std::filesystem::path template_folder_, active_file_;
    std::optional<FileStamp> active_file_stamp_;
    std::vector<FileEntry> files_;
    FileEntry rename_target_;
    std::optional<FilePicker> file_picker_;
    std::filesystem::path last_browsed_;
    struct MidiImportDialog {
        enum class Stage { Mode, Mapping, Review };
        enum class Mode { One, Multiple, Full };
        struct Destination { model::TrackId id; std::string label; };
        struct Candidate {
            LabProject settings;
            model::TrackProject project;
            unsigned revision = 0;
            int patterns = 0;
        };
        model::MidiImport midi;
        std::vector<Destination> destinations;
        std::vector<uint8_t> included;
        std::vector<model::TrackId> mapped;
        std::unique_ptr<Candidate> candidate;
        std::string name, notice;
        std::vector<std::string> summary;
        int review_rows() const { return int(summary.size() + midi.tempos.size() + midi.meters.size()); }
        Stage stage = Stage::Mode;
        Mode mode = Mode::One;
        int row = 0, first = 0, target = 0, mapping_row = 0, mapping_first = 0;
    };
    std::optional<MidiImportDialog> midi_import_;
    FileTab file_tab_ = FileTab::Projects;
    int file_row_ = 0, file_scroll_ = 0;
    bool file_tabs_focus_ = true, audition_failed_ = false, files_recording_busy_ = false;
    std::array<std::string, 3> file_detail_;
    std::string file_notice_;

    void select(const LabProject&, int slot);
    BaseViewModel& app_;
    std::filesystem::path folder_;
    model::TrackId selected_ = 1;
    void show(model::Screen screen);
    void select_pattern(int track, int pattern, bool queue);
    void scope_edit(int key);
    void performance(app::InputCommand);
    void performance_snapshot(bool recall);
    bool performance_history(bool redo);
    void softkey(int key);
    void steer(int key);
    void property(int key);
    bool apply_seq_param_text(std::string_view text);
    void adjust_time(int field, int delta);
    void arm_take(model::PolyphonicSession&, model::TrackId, model::PatternId);
    void music_softkey(int key);
    void music(int key, bool shifted);
    void play_view(TrackView&, const model::PolyphonicSession&, int slot) const;
    void change_octave(int delta);
    void play_softkey(int key);
    void open_scale_picker();
    void scale_picker_input(int key);
    void open_tools_chooser(model::Screen screen);
    void tools_chooser_input(int key);
    void copy_settings_input(int key);
    void apply_seq_control(model::PropTarget target, bool is_relative, int delta, bool fine, float norm);
    std::string sticky_params_label() const;
    void double_pattern();
    void halve_pattern();
    void open_transpose_pattern();
    void step_poly_zoom(int delta);
    void release_play_keys(bool only_latched);
    void release_key(model::PolyphonicSession&, int key_slot);
    int musical_velocity() const { return accent_ && velocity_ < 100 ? 100 : velocity_; }
    void toggle_step();
    SequenceStepValues sequence_view(TrackView&, const model::PolyphonicSession&, int slot) const;
    void pattern_bank_view(TrackView&, const model::PolyphonicSession&, int slot) const;
    void automation_view(TrackView&, const model::PolyphonicSession&, int slot) const;
    void page_pattern_bank(int direction);
    void plugin_engine_view(TrackView&, const model::PolyphonicSession&, int) const;
    bool plugin_eng_input(app::InputCommand, model::PolyphonicSession&, int, bool& open_browser, bool& open_learn);
    void adjust_engine_control(model::PolyphonicSession&, int, int, int);
    bool native_eng_input(app::InputCommand);
    void open_eng_browser();
    bool eng_browser_input(app::InputCommand);
    void eng_browser_view(TrackView&) const;
    void replace_lv2(model::TrackId owner, EngineId previous_engine, int previous_patch,
                     const std::string& previous_uri, const std::string& uri, const std::string& preset_uri);
    void dispatch_input(app::InputCommand command);
    void native_picker_action(app::InputCommand);
    void native_picker_view(TrackView&);
    void engine_view(TrackView&, const model::PolyphonicSession&, int slot) const;
    void auto_from_engine();
    void open_auto_chooser();
    void step_auto_lane(int direction);
    void toggle_auto_cc();
    void auto_chooser_input(int key);
    struct AutoLane {
        int address = -1;
        std::string identity;
        bool operator==(const AutoLane& rhs) const { return address == rhs.address && identity == rhs.identity; }
    };
    struct AutoRow {
        AutoLane lane;
        std::string label;
    };
    struct AutoChooser {
        std::vector<AutoRow> rows;
        model::TrackId owner;
        model::PatternId pattern;
        int row = 0;
    };
    static std::vector<AutoRow> auto_rows(const model::PolyphonicSession&, int slot);
    static AutoLane auto_lane(const model::PolyphonicSession&, int slot, int address);
    int auto_address(const model::PolyphonicSession&, int slot) const;
    std::unordered_map<model::TrackId, AutoLane> auto_lanes_, last_control_lanes_;
    std::optional<AutoChooser> auto_chooser_;
    std::optional<int> native_category_;

    void replace_native(model::TrackId, EngineId previous, int old_patch, const std::string& previous_uri, EngineId, int patch);
    void replace_audio(model::TrackId);
    bool audio_eng_input(app::InputCommand, model::PolyphonicSession&, int slot, bool& open_browser);
    void audio_eng_view(TrackView&, const model::PolyphonicSession&, int slot) const;
    void pick_audio_wav(model::TrackId owner, model::PatternId pattern_id);
    void render_audio_offline(model::TrackId owner, model::PatternId pattern_id);
    int audio_eng_focus_ = 0;
    int audio_eng_step_ = 1; // 0=1ms, 1=10ms, 2=100ms, 3=1s
    int audio_eng_bar_idx_ = 0; // cycles 1, 2, 4, 8 bars
    std::string audio_eng_notice_;
    struct FxTarget {
        model::TrackId owner = 0;
        int slot = 0;
        instrument::FxKind kind = instrument::FxKind::None;
        instrument::InternalFxId internal_id = instrument::InternalFxId::None;
        std::string uri;
    };
    bool routing_input(app::InputCommand);
    void routing_view(TrackView&, const model::PolyphonicSession&, int) const;
    void open_learn_manager(int initial_filter = 0);
    bool learn_manager_input(app::InputCommand);
    void learn_manager_view(TrackView&) const;
    void enter_step_note(model::PolyphonicSession& s, int slot, int pitch, int velocity, bool from_midi);
    void process_shift_midi_notes();
    bool shift_step_entry_ready() const;
    void process_ui_control_events();
    void open_i2c_devices();
    bool i2c_devices_input(app::InputCommand);
    void i2c_devices_view(TrackView&) const;
    void open_seq_settings();
    bool seq_settings_input(app::InputCommand);
    void seq_settings_view(TrackView&) const;
    void show_routing(bool pads);
    bool midi_monitor_input(app::InputCommand);
    void update_midi_monitor();
    void midi_monitor_view(TrackView&) const;
    bool setup_input(app::InputCommand);
    void setup_view(TrackView&, const model::PolyphonicSession&) const;
    void toggle_help();
    bool help_input(app::InputCommand);
    void help_view(TrackView&) const;
    void load_help_catalog();
    std::pair<std::string, std::string> detect_help_context() const;
    bool setup_dirty() const;
    void setup_sync_draft();
    bool tracks_input(app::InputCommand);
    void tracks_view(TrackView&, const model::PolyphonicSession&, int slot) const;
    bool mixer_input(app::InputCommand);
    void mixer_view(TrackView&, const model::PolyphonicSession&, int slot) const;
    bool song_input(app::InputCommand);
    void song_view(TrackView&, const model::PolyphonicSession&, int slot) const;
    void tracks_add_chooser_input(int key);
    std::vector<int> filtered_track_slots(const model::PolyphonicSession&) const;
    bool adjust_track_transpose(model::PolyphonicSession&, int slot, int delta);
    bool fx_input(app::InputCommand);
    void fx_view(TrackView&, const model::PolyphonicSession&, int track) const;
    void fx_softkey(model::PolyphonicSession&, int track, int key);
    int fx_track(const model::PolyphonicSession&, const FxTarget&) const;
    void with_fx_capture(const FxTarget&, int first, int end,
        const std::function<void(model::PolyphonicSession&, int, model::PolyphonicSession::FxCapture&)>&);
    void fx_overlay_key(int key);
    void close_fx_overlay();
    bool macro_input(app::InputCommand);
    void macro_view(TrackView&, const model::PolyphonicSession&, int track) const;
    void macro_overlay_key(int key);
    void macro_clear(model::PolyphonicSession&, int track);
    int macro_focus_ = 0;
    model::TrackId macro_owner_ = 0;
    std::vector<model::MacroBinding> macro_choices_;
    void load_fx(FxTarget, instrument::FxSlotConfig);
    enum class ChannelField { Send, Receive, Thru };
    ChannelField routing_channel_ = ChannelField::Send;
    int routing_card_ = 0, routing_pad_ = 0;
    bool routing_pads_ = false, routing_cc_ = false, routing_out_ = false;
    std::string routing_notice_;
    struct LearnManagerState {
        int channel_filter = 0; // 0 = ALL, 1..16 = CH 1..16, 17 = I2C, 18 = OUT, 19 = BTN
        int row = 0;
        int edit_field = 0; // 0 = DEPTH, 1 = OFFS, 2 = CC/DIAL, 3 = CH/UNIT, 4 = SRC/DST, 5 = SCP/DIAL, 6 = LED
        bool filter_focus = false;
        model::TrackId focus_track = 0;
        int focus_address = -1;
        uint32_t focus_i2c_midi_id = 0;
        uint32_t focus_control_id = 0;
        std::string notice;
    } learn_manager_;
    struct LedColorPickerState {
        bool visible = false;
        bool rgb_pane = false;
        bool is_auto = true;
        int preset_index = 0;
        int rgb_channel = 0;
        uint8_t r = 72;
        uint8_t g = 160;
        uint8_t b = 255;
        uint32_t auto_rgb = 0x48A0FFu;
        std::string unit;
        int dial = 0;
    } led_picker_;
    struct SourcePickerState {
        enum class Mode { RouteSource, MidiOutDest, I2cOutUnit, ControlSource, AddTarget };
        struct Item {
            model::CcRouteSource kind = model::CcRouteSource::I2cEncoder;
            model::ControlSourceKind ctl_kind = model::ControlSourceKind::Unassigned;
            std::string id;
            std::string label;
            std::string status;
            bool connected = false;
        };
        struct Category {
            std::string name;
            std::vector<Item> items;
        };
        bool visible = false;
        Mode mode = Mode::RouteSource;
        bool right_focus = true;
        int category = 0;
        int item = 0;
        int slot = 0;
        int address = -1;
        uint32_t i2c_midi_id = 0;
        uint32_t control_id = 0;
        bool control_discrete = false;
        std::string target_label;
        std::vector<Category> categories;
        // Sticky last-picked choice per mode for fast batch re-pointing across rows.
        bool has_last_route = false;
        model::CcRouteSource last_route_kind = model::CcRouteSource::I2cEncoder;
        std::string last_route_id;
        bool has_last_out_port = false;
        std::string last_out_port;
        bool has_last_out_unit = false;
        std::string last_out_unit;
        bool has_last_ctl_range = false;
        model::ControlSourceKind last_ctl_range_kind = model::ControlSourceKind::I2cDial;
        std::string last_ctl_range_id;
        bool has_last_ctl_disc = false;
        model::ControlSourceKind last_ctl_disc_kind = model::ControlSourceKind::I2cCardKb;
        std::string last_ctl_disc_id;
    } source_picker_;
    struct I2cDevicesState {
        int row = 0;
        std::string focus_id;
        std::string notice;
    } i2c_devices_;
    int fx_page_ = 0, fx_slot_ = 0, fx_parameter_ = 0, fx_destination_ = -1;
    bool fx_parameter_focus_ = false;
    FxTarget fx_target_;
    int fx_choice_ = 0;
    size_t fx_detail_offset_ = 0;
    std::string fx_notice_;
    struct EngineFocus {
        int voice = 0, page = 0, card = 0;
    } engine_focus_;
    struct PadJob {
        model::TrackId owner;
        unsigned revision;
        int lane;
        instrument::PcmState prior;
        std::shared_ptr<instrument::PcmKit> next;
        std::shared_ptr<std::atomic<bool>> cancel;
        std::future<std::string> worker;
    };
    std::optional<PadJob> pad_job_, pending_pad_;
    void apply_pad(model::PolyphonicSession&, int slot, int lane, instrument::PcmState);
    void stage_pad(PadJob);
    void poll_pad();
    bool portable_save_ = false, active_portable_ = false;
    model::TrackId native_picker_track_ = 0;
    int native_choice_ = 0;
    struct EngBrowserState {
        model::TrackId owner = 0;
        int depth = 2;     // 0=Source, 1=Category/Bank, 2=Instrument/Patch, 3=LV2 ROM Preset
        int source = 0;    // AMY, Drums, LV2, Ext MIDI, User patches
        std::vector<LibraryEngine> library;
        bool library_loaded = false;
        const LibraryEngine* saved_for(const std::string& engine) const;
        int category = 0;
        int item = 0;
        int preset = 0;    // 0=Default, 1..N=LV2 pset:Preset
        bool details_expanded = false;
        int detail_scroll = 0;
        std::string notice;
    } eng_browser_;
    std::string engine_notice_;

    model::Screen page_ = model::Screen::Seq, previous_screen_ = model::Screen::Tracks;
    model::Screen panel_underlay_ = model::Screen::Seq;
    bool panel_open() const { return page_ == model::Screen::TimeDrawer || page_ == model::Screen::Play; }
    model::Screen body_screen() const { return panel_open() ? panel_underlay_ : page_; }
    model::PropTarget prop_target_ = model::PropTarget::Gate, mixer_prop_ = model::PropTarget::Level;
    model::LaunchQuantize launch_quantize_ = model::LaunchQuantize::Bar;
    model::LaunchQuantize last_quantized_ = model::LaunchQuantize::Bar;
    int time_field_ = 0, count_in_bars_ = 0;
    bool time_mode_blocked_ = false;
    bool overdub_ = false, accent_ = false, chord_stack_ = false, follow_ = false, second_pane_ = false;
    bool shift_active_ = false, shift_compact_ = false;
    std::optional<int> last_shift_pitch_;
    model::TrackId last_shift_track_ = 0;
    int cursor_pitch_ = 60, micro_ = 0;
    size_t text_cursor_ = std::string::npos;
    std::optional<uint32_t> tap_ms_;
    app::Scope scope_ = app::Scope::None;
    model::PatternRange range_;
    struct RangeClipboard {
        std::vector<model::TrackNote> notes;
        std::vector<model::TrackPoint> points;
        uint32_t duration = 0;
    } range_clipboard_;
    struct MuteGesture {
        int token = 0;
        model::TrackId track = 0;
        int lane = -1;
        bool solo = false, original = false;
        uint32_t changed_lanes = 0;
    };
    std::array<MuteGesture, 24> mute_gestures_{};
    std::shared_ptr<const model::PerformanceState> performance_snapshot_;
    int step_ = 0, chain_ = 0, section_ = 0, parameter_ = 0, lane_ = 0, field_ = 0;
    int pattern_bank_ = -1;
    SeqFocus seq_focus_ = SeqFocus::Grid;
    enum class StickyParamsMode : uint8_t { Off = 0, Existing = 1, New = 2 };
    static constexpr int kDefaultVelocity = 95;
    static constexpr int kDefaultGate = LAB_STEP;
    static constexpr int kDefaultMicro = 0;
    static constexpr int kDefaultProbability = 100;
    StickyParamsMode sticky_params_ = StickyParamsMode::New;
    int velocity_ = kDefaultVelocity, length_ = kDefaultGate, probability_ = kDefaultProbability;
    struct CopySettings {
        bool pitch = true;
        bool gate = true;
        bool velocity = true;
        bool probability = true;
        bool micro = true;
        bool all() const { return pitch && gate && velocity && probability && micro; }
        bool any() const { return pitch || gate || velocity || probability || micro; }
        std::string summary() const {
            if (all()) return "All";
            std::string s;
            const auto add = [&](const char* name) { if (!s.empty()) s += ","; s += name; };
            if (pitch) add("Pit");
            if (gate) add("Gat");
            if (velocity) add("Vel");
            if (probability) add("Prb");
            if (micro) add("uT");
            return s.empty() ? "None" : s;
        }
    } copy_settings_;
    struct CopySettingsDialog {
        CopySettings draft;
        int row = 0; // 0..4 checkboxes, 5=All, 6=OK, 7=Cancel
    };
    std::optional<CopySettingsDialog> copy_settings_dialog_;
    std::optional<int> last_cc_cursor_x_, last_cc_cursor_y_;
    PlayFocus play_focus_ = PlayFocus::Keys;
    bool play_latch_ = false, play_meters_ = true;
    PolyZoom poly_zoom_ = PolyZoom::Normal;
    struct ScalePicker {
        int column = 1; // 0 = root (left), 1 = scale (right)
        int root = 0;
        int scale = 0;
    };
    std::optional<ScalePicker> scale_picker_;
    enum class ToolAction : uint8_t {
        Parameter, ZoomOut, ZoomIn, ZoomReset,
        Transpose, Clear, Double, Halve, Quantize, RotateLeft, RotateRight,
        StickyParams, CopySettings
    };
    struct ToolItem {
        ToolAction action;
        std::string label;
        model::PropTarget parameter = model::PropTarget::Gate;
    };
    struct ToolsChooser {
        std::string title;
        std::vector<ToolItem> items;
        model::Screen screen = model::Screen::Seq;
        int row = 0;
    };
    std::optional<ToolsChooser> tools_chooser_;
    std::string seq_notice_;
    struct HelpLine {
        std::string key;
        std::string text;
        bool section = false;
    };
    struct HelpTopic {
        int section = 0;
        std::string id;
        std::string toc_title;
        std::string title;
        std::vector<HelpLine> lines;
    };
    struct HelpTocEntry {
        bool is_section = false;
        int index = 0;
    };
    struct HelpState {
        bool visible = false;
        bool toc_focus = false;
        bool loaded = false;
        std::filesystem::path path;
        std::filesystem::file_time_type mtime{};
        std::vector<std::string> sections;
        std::vector<HelpTopic> topics;
        std::vector<HelpTocEntry> toc;
        int topic = 0;
        int toc_cursor = 0;
        int toc_scroll = 0;
        int body_scroll = 0;
        int context_topic = 0;
        std::string context_label;
    } help_;
    bool confirmed_ = false, new_quantized_ = false;
    unsigned take_serial_ = 0;
    bool clear_notes_ = true, clear_automation_ = true;
    struct Dialog : Confirmation {
        std::optional<model::PatternAction> action;
        std::string scope_label;
        std::vector<std::string> base_values;
        int base_offset = 0;
        model::TrackId track = 0;
        model::PatternId pattern = 0;
        model::PatternRange range;
        model::QuantizeOptions quantize;
        model::TransposeOptions transpose;
        uint32_t end = 0;
        int field = 0, unit = 2, grid = 2;
        bool remember_clear = false, step_clear = false;
        bool learn_conflict = false;
        bool conflict_cross_track = false;
        int conflict_cc = 0, conflict_channel = 0, conflict_others = 0;
    } dialog_;
    model::TrackClipboard typed_clipboard_;
    std::string text_clipboard_;
    Browser browser_ = Browser::None;
    std::string plugin_group_, plugin_symbol_;
    int plugin_page_ = 0, plugin_cell_ = 0;
    std::optional<int> plugin_category_;
    int plugin_index_ = 0, detail_offset_ = 0;
    Prompt prompt_ = Prompt::None;
    std::string name_, typed_, status_;
    ProgressPresenter progress_presenter_;
    struct LoadingState {
        bool active = false;
        std::string title, status, hint;
        float progress = 0.0f;
        std::string track_label;
        int bpm = 120;
        bool playing = false;
        model::Screen screen = model::Screen::Seq;
    } loading_;
    std::optional<model::PolyphonicSession::SampleStage> sample_stage_;
    platform::DeviceStatus device_status_{};
    bool battery_low_ = false;
    uint32_t last_master_clip_count_ = 0;
    std::chrono::steady_clock::time_point master_clip_latch_until_{};
    struct MidiMonitor {
        std::vector<platform::MidiMonitorEvent> history, frozen;
        struct Filters {
            std::set<std::string, std::less<>> ports; // Empty set means ALL. Empty ID denotes Sequencer.
            std::bitset<17> channels;
            std::set<std::string, std::less<>> i2c_controllers; // Empty + channels.none() means ALL.
            int direction = 0, source = 0, type = 0;
            bool matches(const platform::MidiMonitorEvent&) const;
            bool is_default() const {
                return ports.empty() && channels.none() && i2c_controllers.empty() && !direction && !source && !type;
            }
        } filters;
        struct Reset { Filters before, after; };
        std::vector<Reset> undo, redo;
        std::vector<std::string> endpoints;
        std::vector<std::string> i2c_units;
        int field = 0, menu = -1, row = 0, older = 0;
        uint64_t dropped = 0;
        bool visible = false, paused = false, filter_focus = false;
    } midi_monitor_;
    int setup_row_ = 0;
    int seq_settings_row_ = 0;
    std::string seq_settings_notice_;
    bool about_open_ = false;
    bool setup_draft_loaded_ = false;
    model::ExternalSettings setup_draft_{};
    std::optional<SetupNotice> setup_notice_;
    TrackFilter tracks_filter_ = TrackFilter::All;
    bool tracks_filter_focus_ = false;
    bool tracks_reorder_ = false;
    std::optional<int> tracks_add_choice_;
    std::string tracks_notice_;
    int song_scroll_ = 0;
    bool song_header_focus_ = false;
    int song_header_field_ = 0;
    std::string song_notice_;
    std::vector<model::TrackNote> clipboard_;
    struct Held {
        int token = 0, pitch = 0, key_index = 0;
        model::TrackId track = 0;
        bool play = false, down = false;
    };
    std::array<Held, model::musical_keys.size()> held_{};
};
}
