// SPDX-License-Identifier: MIT
#pragma once

#include "../platform/keyboard_event.h"
#include "../model/polyphonic/musical_keys.h"
#include "../model/polyphonic/track_screen.h"
#include <algorithm>
#include <array>
#include <functional>
#include <optional>
#include <string>

namespace app {

using model::Screen;
enum class AltMode { Off, Held, OneShot, Locked };
enum class Scope { None, Beat, Bar, Pattern };

enum class InputAction {
    System, Reset, Panic, QuitRequested, Unwind, Confirm, Text, Project,
    Screen, PreviousScreen, Go, ScopeChanged, ScopeEdit,
    TrackStep, PageStep, BarEdge, MidiLog, MapManager, PitchPage, Zoom, ClearOptions, PatternTool, Softkey, Steer, Property, Pane,
    Transport, Edit,
    NoteDown, NoteUp, Music, MusicSoftkey, Dub, Take,
    TrackMute, PadMute, UnmuteAll, Macro, PatternQueue, LaunchMode,
    Tempo, TapTempo, CaptureSnapshot, RecallSnapshot
};

enum class MutePhase { Toggle, Begin, Finish, Restore };

struct InputCommand {
    InputAction action;
    int value = 0;
    int argument = 0;
    Screen screen = Screen::Seq;
    int pattern = 0;
    int token = 0;
    MutePhase mute_phase = MutePhase::Toggle;

    // PageStep keeps the 3/9 shortcuts distinct from physical list navigation.
    enum Navigation { Shortcut, Page, Edge };
    bool list_key() const { return action == InputAction::PageStep && argument != Shortcut; }
    bool edge() const { return action == InputAction::PageStep && argument == Edge; }
    int page_target(int current, int last, int rows) const {
        last = std::max(0, last);
        if (edge()) return value < 0 ? 0 : last;
        return std::clamp(current + value * rows, 0, last);
    }
};

struct InputContext {
    bool confirming = false;
    bool naming = false;
    bool overlay = false;
    bool playing_keys = false;
    bool drums = false;
    bool time_drawer = false;
    bool seq_grid = false, pattern_tools = false, clear_dialog = false, control_chooser = false;
    bool files = false, wav_audition = false, learn_manager = false, patch_manager = false, midi_monitor = false;
    bool scroll_dialog = false;
    bool about = false;
    bool utility_popover = false;

    bool transport_overlay() const { return midi_monitor || about; }
};

class InputRouter {
public:
    using Sink = std::function<void(InputCommand)>;
    explicit InputRouter(Sink sink);
    void route(const platform::KeyboardEvent&, InputContext = {});
    void tick(uint32_t now_ms, InputContext = {});
    AltMode alt_mode() const { return alt_mode_; }
    Scope scope() const { return scope_; }
    void sync_scope(Scope scope) { scope_ = scope; }
    bool shift_suppressed() const { return shift_suppressed_until_release_; }
    bool go_active() const { return go_active_; }
    bool global_places() const {
        return global_places_ != (go_active_ && (go_buffer_ == "3" || go_buffer_ == "9"));
    }
    bool shift_active() const { return shift_down_ && !shift_suppressed_until_release_; }
    int mute_bank() const { return mute_bank_; }
    bool kit_macros() const { return kit_macros_; }
    bool pattern_queue() const { return pattern_queue_; }
    bool go_places() const { return go_places_ || go_buffer_ == "3" || go_buffer_ == "9"; }
    const std::string& go_buffer() const { return go_buffer_; }
    std::string go_destination() const;

private:
    void emit(InputAction, int value = 0, int argument = 0);
    void clear();
    void unwind(InputContext);
    void alt_transition(const platform::KeyboardEvent&);
    void alt_key(int key, int token, const platform::KeyboardEvent&, InputContext);
    bool music_key(int key, int token, bool repeat, bool drums);
    void leader_key(int key, uint32_t now);
    std::optional<InputCommand> go_command() const;
    void finish_go();
    void release_mutes(uint32_t now, int token = 0, bool restore = false);
    void set_scope(Scope);

    Sink sink_;
    AltMode alt_mode_ = AltMode::Off;
    Scope scope_ = Scope::None;
    std::optional<uint32_t> esc_down_ms_, rec_down_ms_, alt_down_ms_;
    uint32_t go_changed_ms_ = 0;
    int rec_token_ = 0;
    bool esc_can_quit_ = false, esc_quit_fired_ = false, rec_fired_ = false;
    bool esc_dismissed_shift_ = false;
    bool shift_down_ = false, shift_suppressed_until_release_ = false, sym_down_ = false, fn_down_ = false;
    bool alt_used_ = false, alt_unlock_on_release_ = false, alt_pressed_ = false;
    bool go_active_ = false, global_places_ = false, go_places_ = false;
    bool pattern_queue_ = false, kit_macros_ = false, solo_ = false, momentary_ = false;
    int mute_bank_ = 0;
    std::string go_buffer_;
    std::array<int, model::musical_keys.size()> notes_{};
    struct Mute {
        int token = 0;
        InputAction action = InputAction::TrackMute;
        int target = 0, mode = 0;
        uint32_t down_ms = 0;
        bool solo = false;
    };
    std::array<Mute, 24> mutes_{};
};

} // namespace app
