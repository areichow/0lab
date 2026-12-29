// SPDX-License-Identifier: MIT
#include "input_router.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace app {
namespace {
constexpr int esc = platform::kKeyEscape, enter = platform::kKeyEnter;
constexpr int backspace = platform::kKeyBackspace, del = platform::kKeyDelete;
constexpr uint32_t quit_ms = 700, take_ms = 450, one_shot_ms = 300, double_tap_ms = 350;
constexpr uint32_t mute_ms = 350, go_pause_ms = 600;
constexpr std::string_view screens = "pqaerltiswou";
constexpr std::array places{Screen::Pat, Screen::Seq, Screen::Auto, Screen::Eng, Screen::RouteFx,
                            Screen::Play, Screen::Tracks, Screen::Mixer, Screen::Song,
                            Screen::TimeDrawer, Screen::Files, Screen::Setup};

int index(std::string_view keys, int key) {
    if (key < 0 || key > 127) return -1;
    const auto position = keys.find(static_cast<char>(key));
    return position == keys.npos ? -1 : static_cast<int>(position);
}
bool digit(char key) { return key >= '0' && key <= '9'; }
int number(std::string_view& text) {
    int value = 0;
    while (!text.empty() && digit(text.front())) {
        value = value * 10 + text.front() - '0';
        text.remove_prefix(1);
    }
    return value;
}
}

InputRouter::InputRouter(Sink sink) : sink_(std::move(sink)) {}

void InputRouter::emit(InputAction action, int value, int argument) {
    sink_({action, value, argument});
}

void InputRouter::set_scope(Scope scope) {
    scope_ = scope;
    emit(InputAction::ScopeChanged, static_cast<int>(scope_));
}

void InputRouter::release_mutes(uint32_t now, int token, bool restore) {
    for (auto& mute : mutes_) {
        if (!mute.token || (token && mute.token != token)) continue;
        InputCommand command{mute.action, mute.target, mute.solo};
        command.token = mute.token;
        command.mute_phase = restore || mute.mode == 2 || now - mute.down_ms >= mute_ms
            ? MutePhase::Restore : MutePhase::Finish;
        sink_(command);
        mute = {};
    }
}

void InputRouter::clear() {
    release_mutes(0, 0, true);
    notes_ = {};
    alt_mode_ = AltMode::Off;
    alt_down_ms_.reset();
    alt_pressed_ = alt_unlock_on_release_ = false;
    shift_down_ = shift_suppressed_until_release_ = sym_down_ = fn_down_ = false;
    esc_down_ms_.reset();
    rec_down_ms_.reset();
    go_active_ = false;
    go_places_ = false;
    go_buffer_.clear();
    set_scope(Scope::None);
}

void InputRouter::unwind(InputContext context) {
    if (context.overlay) emit(InputAction::Unwind);
    else if (alt_mode_ != AltMode::Off) {
        release_mutes(0, 0, true);
        alt_mode_ = AltMode::Off;
        alt_down_ms_.reset();
    } else if (context.playing_keys && !go_active_) {
        shift_suppressed_until_release_ = shift_down_;
        emit(InputAction::Unwind);
    } else if (shift_down_ && !shift_suppressed_until_release_) shift_suppressed_until_release_ = true;
    else if (go_active_) { go_active_ = false; go_buffer_.clear(); }
    else if (context.time_drawer) emit(InputAction::Unwind);
    else if (scope_ != Scope::None) set_scope(Scope::None);
    else emit(InputAction::Unwind);
}

void InputRouter::alt_transition(const platform::KeyboardEvent& event) {
    if (event.repeat || event.released == !alt_pressed_) return;
    alt_pressed_ = !event.released;
    if (!event.released) {
        alt_unlock_on_release_ = alt_mode_ == AltMode::Locked;
        if (alt_mode_ == AltMode::OneShot && alt_down_ms_ &&
            event.timestamp_ms - *alt_down_ms_ < double_tap_ms) alt_mode_ = AltMode::Locked;
        else if (!alt_unlock_on_release_) alt_mode_ = AltMode::Held;
        alt_down_ms_ = event.timestamp_ms;
        alt_used_ = false;
        return;
    }
    release_mutes(event.timestamp_ms);
    if (alt_unlock_on_release_ && !alt_used_ && alt_down_ms_ &&
        event.timestamp_ms - *alt_down_ms_ < one_shot_ms) alt_mode_ = AltMode::Off;
    else if (alt_mode_ == AltMode::Held)
        alt_mode_ = !alt_used_ && alt_down_ms_ && event.timestamp_ms - *alt_down_ms_ < one_shot_ms
            ? AltMode::OneShot : AltMode::Off;
}

void InputRouter::alt_key(int key, int token, const platform::KeyboardEvent& event, InputContext context) {
    const int music = model::musical_key(key);
    const int pad = music < 0 ? -1 : model::musical_keys[music].lane();
    const int track = index("12345678", key);
    const int bank = index("zxcv", key);
    const bool drums = context.drums && !kit_macros_;
    const bool track_mute = track >= 0 && !pattern_queue_;
    const bool pad_mute = drums && pad >= 0;
    alt_used_ = true;
    if (event.repeat && (track >= 0 || pad_mute)) return;
    if (track_mute || pad_mute) {
        const auto action = track_mute ? InputAction::TrackMute : InputAction::PadMute;
        const int target = track_mute ? mute_bank_ * 8 + track : pad;
        const bool solo = (event.shift && !shift_suppressed_until_release_) || (track_mute && solo_);
        const int mode = momentary_ ? 2 : 0;
        InputCommand command{action, target, solo};
        if (alt_pressed_ || mode == 2) {
            if (std::any_of(mutes_.begin(), mutes_.end(), [token](auto m) { return m.token == token; })) return;
            const auto first = std::find_if(mutes_.begin(), mutes_.end(), [](auto m) { return !m.token; });
            if (first == mutes_.end()) return;
            *first = {token, action, target, mode, event.timestamp_ms, solo};
            command.token = token;
            command.mute_phase = MutePhase::Begin;
        }
        sink_(command);
    } else if (!event.repeat || key == 'b' || key == 'm' || (!drums && pad >= 0 && !(key == 's' && event.shift) && key != 'l')) {
        if (track >= 0) emit(InputAction::PatternQueue, track + 1);
        else if (bank >= 0) mute_bank_ = bank;
        else if (key == '9') emit(InputAction::UnmuteAll);
        else if (key == 'o') { if (context.drums) kit_macros_ = !kit_macros_; else momentary_ = !momentary_; }
        else if (key == 's' && !context.drums && event.shift) solo_ = !solo_;
        else if (key == 'p') pattern_queue_ = !pattern_queue_;
        else if (key == 'l') emit(InputAction::LaunchMode);
        else if (key == 'b' || key == 'm') emit(InputAction::Tempo, key == 'b' ? -1 : 1);
        else if (key == 'n') emit(InputAction::TapTempo, static_cast<int>(event.timestamp_ms));
        else if (key == enter) emit(InputAction::CaptureSnapshot);
        else if (key == backspace || key == del) emit(InputAction::RecallSnapshot);
        else if (!drums && pad >= 0) emit(InputAction::Macro, pad % 8, pad < 8 ? -1 : 1);
        else return;
    } else return;
    if (alt_mode_ == AltMode::OneShot) alt_mode_ = AltMode::Off;
}

bool InputRouter::music_key(int key, int token, bool repeat, bool drums) {
    if (key == del) key = backspace;
    const int position = model::musical_key(key);
    if (position >= 0) {
        if (drums && model::musical_keys[position].lane() < 0) return true;
        if (repeat || std::find(notes_.begin(), notes_.end(), token) != notes_.end()) return true;
        const auto empty = std::find(notes_.begin(), notes_.end(), 0);
        if (empty != notes_.end()) {
            *empty = token;
            emit(InputAction::NoteDown, token, position);
        }
        return true;
    }
    if (index("zcxvbnm\n\b", key) < 0) return false;
    if (!repeat || key == 'z' || key == 'c') emit(InputAction::Music, key, shift_active());
    return true;
}

std::optional<InputCommand> InputRouter::go_command() const {
    std::string_view text(go_buffer_);
    if (text.empty()) return {};
    const bool has_track = !text.empty() && digit(text.front());
    const int track = number(text);
    if (has_track && (track < 1 || track > 32)) return {};
    InputCommand command{InputAction::Go, track};
    if (text.empty()) return command;
    const int place = index(screens, text.front());
    const char suffix = text.front();
    text.remove_prefix(1);
    if (suffix == 'p' && !text.empty() && digit(text.front())) {
        command.pattern = number(text);
        if (text.empty() && command.pattern >= 1 && command.pattern <= 32) return command;
    } else if (place >= 0 && text.empty()) {
        command.screen = places[place];
        command.argument = 1;
        return command;
    }
    return {};
}

std::string InputRouter::go_destination() const {
    const auto command = go_command();
    if (!command) return go_buffer_.empty() ? "" : "ENTER TRACK / PATTERN";
    std::string target;
    if (command->value)
        target = std::string(command->value < 10 ? "T-0" : "T-") + std::to_string(command->value);
    if (command->pattern)
        return target.empty() ? "QUEUE P" + std::to_string(command->pattern) :
            target + " EDIT P" + std::to_string(command->pattern);
    if (command->argument) {
        constexpr std::string_view names[]{"PAT", "SEQ", "AUTO", "ENG", "FX", "PLAY",
                                           "TRACKS", "MIXER", "SONG", "TIME", "FILES", "SETUP"};
        if (!target.empty()) target += " ";
        target += names[int(command->screen)];
    }
    return target;
}

void InputRouter::finish_go() {
    if (const auto command = go_command()) sink_(*command);
    go_active_ = false;
    go_places_ = false;
    go_buffer_.clear();
}

void InputRouter::leader_key(int key, uint32_t now) {
    if (key == enter) { finish_go(); return; }
    if (key == int(platform::kKeyPageUp) || key == int(platform::kKeyPageDown) || key == '<' || key == '>') {
        global_places_ = !global_places_;
        go_buffer_.clear();
        go_places_ = true;
        return;
    }
    if (go_places_ && key >= '4' && key <= '8') {
        sink_({InputAction::Screen, 0, 0, places[(global_places_ ? 6 : 0) + key - '4']});
        go_places_ = false;
        go_active_ = false;
        return;
    }
    go_places_ = false;
    if (key == backspace || key == del) {
        if (go_buffer_.empty()) go_active_ = false;
        else go_buffer_.pop_back();
        go_changed_ms_ = now;
        return;
    }
    if (key == 'g' && go_buffer_.empty()) {
        emit(InputAction::PreviousScreen);
        go_active_ = false;
        return;
    }
    // 3 and 9 are also valid track digits. Retain them until a place key or
    // the remainder of a track command resolves the two possible uses.
    const bool page_prefix = go_buffer_ == "3" || go_buffer_ == "9";
    if (page_prefix && key >= '4' && key <= '8') {
        global_places_ = !global_places_;
        sink_({InputAction::Screen, 0, 0, places[(global_places_ ? 6 : 0) + key - '4']});
        go_buffer_.clear();
        go_active_ = false;
        return;
    }
    if (go_buffer_.size() < 8 && (index("0123456789", key) >= 0 || index(screens, key) >= 0)) {
        go_buffer_.push_back(static_cast<char>(key));
        go_changed_ms_ = now;
        if (key != 'p' && index(screens, key) >= 0) finish_go();
    }
}

void InputRouter::tick(uint32_t now, InputContext context) {
    if (esc_down_ms_ && esc_can_quit_ && !esc_quit_fired_ && !context.confirming && !context.naming &&
        now - *esc_down_ms_ >= quit_ms) {
        esc_quit_fired_ = true;
        emit(InputAction::QuitRequested);
    }
    if (rec_down_ms_ && !rec_fired_ && !context.confirming && !context.naming &&
        (!context.overlay || context.transport_overlay()) && now - *rec_down_ms_ >= take_ms) {
        rec_fired_ = true;
        emit(InputAction::Take);
    }
    if (go_active_ && !go_buffer_.empty() && alt_mode_ == AltMode::Off && !shift_active() &&
        !context.confirming && !context.naming && !context.overlay &&
        now - go_changed_ms_ >= go_pause_ms && go_buffer_.front() != 'p') finish_go();
}

void InputRouter::route(const platform::KeyboardEvent& event, InputContext context) {
    using namespace platform;
    const auto symbol = event.key == '\r' ? kKeyEnter : event.key;
    int key = symbol >= 'A' && symbol <= 'Z' ? symbol + 'a' - 'A' : symbol;
    const int shifted_digit = event.shift ? index("!@#$%^&*()", key) : -1;
    if (shifted_digit >= 0) key = "1234567890"[shifted_digit];
    const int token = event.physical_key ? event.physical_key : key;
    if (event.reset) { clear(); emit(InputAction::Reset); return; }
    if (event.released && token) {
        const auto note = std::find(notes_.begin(), notes_.end(), token);
        if (note != notes_.end()) { *note = 0; emit(InputAction::NoteUp, token); }
    }
    const int fn_nav = fn_down_ ? index("knlm", key) : -1;
    if (fn_nav >= 0) {
        constexpr uint32_t nav[]{kKeyHome, kKeyEnd, kKeyPageUp, kKeyPageDown};
        key = nav[fn_nav];
    }
    if (fn_down_ && key == 'h') key = static_cast<int>(kKeyHelp);
    if (fn_down_ && key == 'j') key = static_cast<int>(kKeyPrintScreen);
    const int fn_key = fn_down_ ? index("asdui", key) : -1;
    if (fn_key >= 0) {
        if (!event.released && (fn_key != 0 || !event.repeat)) emit(InputAction::System, kKeyMute + fn_key);
        return;
    }
    if (event.key >= kKeyMute && event.key <= kKeyBrightnessUp) {
        if (!event.released && (event.key != kKeyMute || !event.repeat)) emit(InputAction::System, key);
        return;
    }
    if (key == static_cast<int>(kKeyPrintScreen)) {
        if (!event.released && !event.repeat) emit(InputAction::System, key);
        return;
    }
    if (key == esc && event.ctrl && !event.released && !event.repeat) {
        clear();
        emit(InputAction::Panic);
        return;
    }
    if (event.mod_key != ModKey::None) {
        if (event.repeat) return;
        if (!event.released) esc_can_quit_ = false;
        if (event.mod_key == ModKey::Shift) {
            shift_down_ = !event.released || event.shift;
            if (!shift_down_) shift_suppressed_until_release_ = false;
        }
        if (event.mod_key == ModKey::Sym) sym_down_ = !event.released;
        if (event.mod_key == ModKey::Fn) fn_down_ = !event.released;
        if (event.mod_key == ModKey::Alt) {
            if (event.released && event.alt) return;
            if (alt_pressed_ || (!context.confirming && !context.naming)) alt_transition(event);
        }
        return;
    }
    shift_down_ = event.shift;
    if (!shift_down_) shift_suppressed_until_release_ = false;
    if (event.released) {
        if (token) release_mutes(event.timestamp_ms, token);
        if (key == esc && esc_down_ms_) {
            tick(event.timestamp_ms, context);
            esc_down_ms_.reset();
            if (!esc_quit_fired_ && !esc_dismissed_shift_ && !context.confirming && !context.naming)
                unwind(context);
        }
        if (rec_down_ms_ && token == rec_token_) {
            tick(event.timestamp_ms, context);
            rec_down_ms_.reset();
            if (!rec_fired_ && !context.confirming && !context.naming && (!context.overlay || context.transport_overlay())) emit(InputAction::Dub);
        }
        return;
    }
    const auto list_navigation = [&] {
        if (key == kKeyHome || key == kKeyEnd)
            emit(InputAction::PageStep, key == kKeyHome ? -1 : 1, InputCommand::Edge);
        else if (key == int(kKeyPageUp) || key == int(kKeyPageDown))
            emit(InputAction::PageStep, key == int(kKeyPageUp) ? -1 : 1, InputCommand::Page);
        else return false;
        return true;
    };
    if (context.confirming) {
        rec_down_ms_.reset();
        if (context.scroll_dialog && !event.ctrl && !event.meta && !event.alt && list_navigation()) return;
        if (!event.repeat && (key == esc || key == enter)) emit(InputAction::Confirm, key);
        else if (!event.ctrl && !event.meta && !event.alt &&
                 (!context.clear_dialog || !event.repeat) && index("fzxckbnmg78", key) >= 0)
            emit(InputAction::Confirm, key);
        return;
    }
    if (context.naming) {
        if (event.meta || event.alt) return;
        if (event.ctrl) {
            if (!event.repeat && (key == 'c' || key == 'v')) emit(InputAction::Text, key, 1);
        } else if (!event.repeat || (key != esc && key != enter && key != '\t')) {
            emit(InputAction::Text, symbol);
        }
        return;
    }
    if (key == esc) {
        if (!event.repeat && !esc_down_ms_ && !event.ctrl && !event.meta) {
            esc_down_ms_ = event.timestamp_ms;
            esc_can_quit_ = !event.alt && !event.shift && !alt_pressed_ &&
                (context.midi_monitor || (!context.control_chooser && !context.playing_keys));
            esc_quit_fired_ = false;
            esc_dismissed_shift_ = shift_active() && alt_mode_ == AltMode::Off && !context.overlay;
            if (context.wav_audition) {
                emit(InputAction::Unwind);
                esc_dismissed_shift_ = true; // The release must not unwind again.
            } else if (esc_dismissed_shift_) unwind(context);
        }
        return;
    }
    if (event.meta || sym_down_) return;
    if (key == static_cast<int>(kKeyClose) || (event.ctrl && key == 'q')) {
        if (!event.repeat) emit(InputAction::QuitRequested);
        return;
    }
    if (key == static_cast<int>(kKeyHelp)) {
        if (!event.repeat) emit(InputAction::System, key);
        return;
    }
    if (event.ctrl) {
        if (key == 'l' && !event.alt && !event.shift) {
            if (!event.repeat) emit(InputAction::MidiLog);
            return;
        }
        if (key == 'm' && !event.alt && !event.shift) {
            if (!event.repeat) emit(InputAction::MapManager);
            return;
        }
        if (!event.repeat && context.seq_grid && !context.overlay && !go_active_ &&
            !shift_active() && !event.alt && alt_mode_ == AltMode::Off) {
            if (key == backspace) { emit(InputAction::ClearOptions); return; }
            if (scope_ == Scope::None && !context.drums && (key == '3' || key == '9')) {
                emit(InputAction::PitchPage, key == '3' ? 12 : -12);
                return;
            }
            if (scope_ == Scope::None && !context.drums && (key == 'j' || key == 'k')) {
                emit(InputAction::Zoom, key == 'j' ? -1 : 1);
                return;
            }
        }
        if (!event.repeat && context.pattern_tools && !context.overlay && !go_active_ &&
            !shift_active() && !event.alt && alt_mode_ == AltMode::Off && (key == 'd' || key == 'h')) {
            emit(InputAction::PatternTool, key);
            return;
        }
        if (!event.repeat && index("sonrcxvzyp", key) >= 0)
            emit(InputAction::Project, key, key == 'o' && event.shift);
        return;
    }
    if (key == ' ') {
        if (!event.repeat) emit(InputAction::Transport);
        return;
    }
    const bool shifted_music = shift_down_ && !shift_suppressed_until_release_;
    const int place = index(screens, key);
    if (context.transport_overlay() && key == '0') {
        if (!event.repeat && !rec_down_ms_) {
            rec_down_ms_ = event.timestamp_ms;
            rec_token_ = token;
            rec_fired_ = false;
        }
        return;
    }
    if (go_active_ && !event.ctrl && !event.alt && !shifted_music) {
        if (!event.repeat) leader_key(key, event.timestamp_ms);
        return;
    }
    if (context.overlay) {
        if (list_navigation()) return;
        if ((context.patch_manager || context.utility_popover) && !shifted_music && !event.alt && !event.repeat) {
            if (place >= 0) {
                sink_({InputAction::Screen, 0, 0, places[place]});
                return;
            }
            if (key == 'g') {
                emit(InputAction::Unwind);
                go_active_ = true;
                go_places_ = false;
                go_buffer_.clear();
                return;
            }
        }
        if (key == kKeyUp) { emit(InputAction::Steer, 'f'); return; }
        if (key == kKeyDown) { emit(InputAction::Steer, 'x'); return; }
        if (key == kKeyLeft) { emit(InputAction::Steer, 'z'); return; }
        if (key == kKeyRight) { emit(InputAction::Steer, 'c'); return; }
        if (!event.repeat && (key == kKeyTab || key == kKeyBackTab)) { emit(InputAction::Pane); return; }
        if (key == '3' || key == '9') {
            emit(InputAction::PageStep, key == '3' ? -1 : 1);
            return;
        }
        if (context.patch_manager && shifted_music &&
            music_key(key, token, event.repeat, context.drums)) return;
        if (context.midi_monitor && key >= '4' && key <= '8') {
            if (!event.repeat) emit(InputAction::Softkey, key - '0');
            return;
        }
        if (context.learn_manager || context.patch_manager) {
            if (key >= '4' && key <= '8') { if (!event.repeat) emit(InputAction::Softkey, key - '0'); return; }
            if (index("kbnm", key) >= 0) { emit(InputAction::Property, key); return; }
        }
        if (index("fzxc\n\b", key) >= 0 && (!event.repeat || (key != enter && key != '\b')))
            emit(InputAction::Steer, key);
        return;
    }
    if (context.seq_grid && !go_active_ && !shifted_music && !event.alt && alt_mode_ == AltMode::Off) {
        if (key == kKeyHome || key == kKeyEnd) { emit(InputAction::BarEdge, key == kKeyHome ? -1 : 1); return; }
        if (!context.drums && (key == int(kKeyPageUp) || key == int(kKeyPageDown))) {
            emit(InputAction::PitchPage, key == int(kKeyPageUp) ? 12 : -12, 1);
            return;
        }
    }
    if (!go_active_ && !shifted_music && alt_mode_ == AltMode::Off && list_navigation()) return;
    if (key == '0' && (!go_active_ || shifted_music || context.playing_keys || alt_mode_ != AltMode::Off)) {
        if (alt_mode_ != AltMode::Off && !event.repeat) {
            alt_used_ = true;
            if (alt_mode_ == AltMode::OneShot) alt_mode_ = AltMode::Off;
        }
        if (!event.repeat && !rec_down_ms_) {
            rec_down_ms_ = event.timestamp_ms;
            rec_token_ = token;
            rec_fired_ = false;
        }
        return;
    }
    if (alt_mode_ != AltMode::Off) { alt_key(key, token, event, context); return; }
    if (shifted_music || context.playing_keys) {
        if (music_key(key, token, event.repeat, context.drums)) return;
        if (shifted_music) {
            if (key == '1' || key == '2') emit(InputAction::TrackStep, key == '1' ? -1 : 1);
            else if (key == '3' || key == '9') emit(InputAction::PageStep, key == '3' ? -1 : 1);
            else if (key >= '4' && key <= '8' && (!event.repeat || key == '7'))
                emit(InputAction::MusicSoftkey, key - '0');
            return;
        }
    }
    if (context.playing_keys) {
        if (key == '1' || key == '2') emit(InputAction::TrackStep, key == '1' ? -1 : 1);
        else if (key == '3' || key == '9' || key == kKeyPageUp || key == kKeyPageDown)
            emit(InputAction::PageStep, key == '3' || key == kKeyPageUp ? -1 : 1);
        else if (key == kKeyLeft || key == kKeyRight)
            emit(InputAction::Steer, key == kKeyLeft ? 'z' : 'c');
        else if (!event.repeat && key >= '4' && key <= '8') emit(InputAction::Softkey, key - '0');
        else if (!event.repeat && (key == kKeyTab || key == kKeyBackTab)) emit(InputAction::Pane);
        return;
    }
    if (go_active_) {
        if (!event.repeat) leader_key(key, event.timestamp_ms);
        return;
    }
    if (context.time_drawer) {
        if (key == 'w' && !event.repeat) sink_({InputAction::Screen, 0, 0, Screen::TimeDrawer});
        else if (index("fzxc", key) >= 0) emit(InputAction::Steer, key);
        else if (key == kKeyLeft) emit(InputAction::Steer, 'z');
        else if (key == kKeyRight) emit(InputAction::Steer, 'c');
        else if (key == kKeyUp) emit(InputAction::Steer, 'f');
        else if (key == kKeyDown) emit(InputAction::Steer, 'x');
        else if (index("kbnm", key) >= 0) emit(InputAction::Property, key);
        else if (!event.repeat && key >= '4' && key <= '8') emit(InputAction::Softkey, key - '0');
        else if (!event.repeat && (key == kKeyTab || key == kKeyBackTab)) emit(InputAction::Pane);
        else if (!event.repeat && key == 'g') { go_active_ = true; go_places_ = false; go_buffer_.clear(); }
        return;
    }
    if (key == 'v' && !context.files) {
        if (!event.repeat) set_scope(static_cast<Scope>((static_cast<int>(scope_) + 1) % 4));
        return;
    }
    const auto steer = scope_ == Scope::None || context.playing_keys || context.files ? InputAction::Steer : InputAction::ScopeEdit;
    if (key == kKeyLeft) { emit(steer, 'z'); return; }
    if (key == kKeyRight) { emit(steer, 'c'); return; }
    if (key == kKeyUp) { emit(steer, 'f'); return; }
    if (key == kKeyDown) { emit(steer, 'x'); return; }
    if (steer == InputAction::ScopeEdit && key >= '5' && key <= '8') {
        if (!event.repeat) emit(InputAction::ScopeEdit, "ydm\b"[key - '5']);
        return;
    }
    if (steer == InputAction::ScopeEdit && index("fzxcdyjknbm4ohaqr12", key) >= 0) {
        if (!event.repeat || index("fzxcknbmr", key) >= 0)
            emit(InputAction::ScopeEdit, key == 'q' ? '4' : key == 'r' ? 'm' : key);
        return;
    }
    if (key == 'g') {
        if (!event.repeat) { go_active_ = true; go_places_ = false; go_buffer_.clear(); }
    } else if (key == '1' || key == '2') emit(InputAction::TrackStep, key == '1' ? -1 : 1);
    else if (key == '3' || key == '9')
        emit(InputAction::PageStep, key == '3' ? -1 : 1);
    else if (key >= '4' && key <= '8') { if (!event.repeat) emit(InputAction::Softkey, key - '0'); }
    else if (index("fzxc", key) >= 0) emit(InputAction::Steer, key);
    else if (index("kbnm", key) >= 0) emit(InputAction::Property, key);
    else if (key == kKeyTab || key == kKeyBackTab) { if (!event.repeat) emit(InputAction::Pane); }
    else if (!event.repeat) {
        if (place >= 0) sink_({InputAction::Screen, 0, 0, places[place]});
        else if (index("dyj\b\177\n", key) >= 0) emit(InputAction::Edit, key);
    }
}

} // namespace app
