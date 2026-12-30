// SPDX-License-Identifier: MIT
#include "input_router.h"

#include <cassert>
#include <iostream>
#include <vector>

using namespace app;
using namespace platform;

struct Fixture {
    std::vector<InputCommand> commands;
    InputRouter router{[this](InputCommand command) { commands.push_back(command); }};
    InputContext context;
    void key(int key, uint32_t now = 0, bool up = false, bool repeat = false,
             bool shift = false, bool ctrl = false, uint32_t token = 0) {
        KeyboardEvent event{};
        event.key = key;
        event.timestamp_ms = now;
        event.physical_key = token;
        event.released = up;
        event.repeat = repeat;
        event.shift = shift;
        event.ctrl = ctrl;
        router.route(event, context);
    }
    void mod(ModKey key, uint32_t now, bool up = false, bool repeat = false) {
        KeyboardEvent event{};
        event.mod_key = key;
        event.timestamp_ms = now;
        event.released = up;
        event.repeat = repeat;
        router.route(event, context);
    }
    void tick(uint32_t now) { router.tick(now, context); }
    InputCommand expect(InputAction action, int value = 0) {
        assert(!commands.empty());
        const auto command = commands.front();
        if (command.action != action || command.value != value)
            std::cerr << "Expected " << int(action) << ":" << value << ", received "
                      << int(command.action) << ":" << command.value << '\n';
        assert(command.action == action);
        assert(command.value == value);
        commands.erase(commands.begin());
        return command;
    }
    void idle() { assert(commands.empty()); }
};

int main() {
    using A = InputAction;
    {
        Fixture f;
        f.key('l', 0, false, false, false, true); f.expect(A::MidiLog);
        f.context.overlay = f.context.midi_monitor = true;
        f.context.control_chooser = f.context.playing_keys = true;
        f.key(' '); f.expect(A::Transport);
        f.key('0', 10); f.key('0', 100, true); f.expect(A::Dub);
        f.key('0', 110); f.tick(600); f.expect(A::Take);
        f.key('0', 620, true); f.idle();
        f.key('8'); f.expect(A::Softkey, 8);
        f.key(kKeyEscape, 630); f.key(kKeyEscape, 690, true); f.expect(A::Unwind);
        f.key(kKeyEscape, 700); f.tick(1450); f.expect(A::QuitRequested);
        f.key(kKeyEscape, 1500, true); f.idle();
    }
    {
        Fixture f;
        f.context.overlay = f.context.about = true;
        f.key(' '); f.expect(A::Transport);
        f.key('0', 10); f.key('0', 95, true); f.expect(A::Dub);
        f.key('0', 110); f.tick(600); f.expect(A::Take);
        f.key('0', 620, true); f.idle();
        f.key('r', 630, false, false, false, true); f.expect(A::Project, 'r');
        f.key('5'); f.idle();
        f.key(kKeyEscape, 700); f.key(kKeyEscape, 740, true); f.expect(A::Unwind);
    }
    {
        Fixture f;
        for (bool overlay : {false, true}) {
            f.context.overlay = overlay;
            f.key(kKeyHome); assert(f.expect(A::PageStep, -1).page_target(9, 32, 6) == 0);
            f.key(kKeyEnd); assert(f.expect(A::PageStep, 1).page_target(9, 32, 6) == 32);
            f.key(kKeyPageDown); assert(f.expect(A::PageStep, 1).page_target(9, 32, 6) == 15);
            f.key(kKeyPageUp); assert(f.expect(A::PageStep, -1).page_target(9, 32, 6) == 3);
        }
        f.context.overlay = false;
        f.context.seq_grid = true;
        f.key(kKeyHome); f.expect(A::BarEdge, -1);
        f.key(kKeyEnd); f.expect(A::BarEdge, 1);
        f.key(kKeyPageUp); f.expect(A::PitchPage, 12);
        f.key(kKeyPageDown); f.expect(A::PitchPage, -12);
        f.key('3'); f.expect(A::PageStep, -1);
        f.key('9'); f.expect(A::PageStep, 1);
        f.mod(ModKey::Fn, 10);
        f.key('k'); f.expect(A::BarEdge, -1);
        f.key('n'); f.expect(A::BarEdge, 1);
        f.key('l'); f.expect(A::PitchPage, 12);
        f.key('m'); f.expect(A::PitchPage, -12);
        f.mod(ModKey::Fn, 20, true);
    }
    {
        Fixture f;
        f.key('p', 0, false, false, false, true); f.expect(A::Project, 'p');
        f.context.overlay = f.context.patch_manager = true;
        f.key('4'); f.expect(A::Softkey, 4);
        f.key('f'); f.expect(A::Steer, 'f');
        for (const auto& [key, screen] : std::initializer_list<std::pair<char, Screen>>{
                 {'p', Screen::Pat}, {'q', Screen::Seq}, {'a', Screen::Auto}, {'e', Screen::Eng},
                 {'r', Screen::RouteFx}, {'l', Screen::Play}, {'t', Screen::Tracks}, {'i', Screen::Mixer},
                 {'s', Screen::Song}, {'w', Screen::TimeDrawer}, {'o', Screen::Files}, {'u', Screen::Setup}}) {
            f.key(key); assert(f.expect(A::Screen).screen == screen);
        }
        f.key('q', 0, false, false, true); f.expect(A::NoteDown, 'q');
        f.key('q', 0, true); f.expect(A::NoteUp, 'q');
        f.key('t', 0, false, true); f.idle();
        f.context.confirming = true;
        f.key('q'); f.key('t'); f.idle();
        f.key('p', 0, false, false, false, true); f.idle();
        f.context.confirming = false;
        f.context.naming = true;
        f.key('q'); f.expect(A::Text, 'q');
        f.key('p', 0, false, false, false, true); f.idle();
    }
    {
        Fixture f;
        f.key('3', 0, false, false, false, true); f.idle();
        f.context.seq_grid = true;
        f.key('3', 0, false, false, false, true); f.expect(A::PitchPage, 12);
        f.key('9', 0, false, false, false, true); f.expect(A::PitchPage, -12);
        f.key(kKeyBackspace, 0, false, false, false, true); f.expect(A::ClearOptions);
        f.key('3'); f.expect(A::PageStep, -1);
        f.key('v'); f.expect(A::ScopeChanged, 1);
        f.key('3', 0, false, false, false, true); f.idle();
        f.key(kKeyBackspace, 0, false, false, false, true); f.expect(A::ClearOptions);
        f.context.confirming = f.context.clear_dialog = true;
        f.key(kKeyPageUp); f.key(kKeyHome); f.idle();
        f.context.scroll_dialog = true;
        f.key(kKeyEnd); assert(f.expect(A::PageStep, 1).page_target(1, 17, 3) == 17);
        f.context.scroll_dialog = false;
        f.key('x', 0, false, true); f.key(' '); f.idle();
        f.key('x'); f.expect(A::Confirm, 'x');
    }
    {
        Fixture f;
        f.context.overlay = true;
        f.context.control_chooser = true;
        f.key('\n', 100, false, true); f.idle();
        f.key('\n', 110); f.expect(A::Steer, '\n');
        f.key('x', 120, false, true); f.expect(A::Steer, 'x');
        f.key('7', 130); f.idle();
        f.key(kKeyTab, 132); f.expect(A::Pane);
        f.key(kKeyTab, 134, false, true); f.idle();
        f.key('3', 135); f.expect(A::PageStep, -1);
        f.key('9', 136); f.expect(A::PageStep, 1);
        f.key(' ', 137); f.expect(A::Transport);
        f.key(27, 138); f.tick(900); f.idle(); // control_chooser blocks Esc long-press quit
        f.key(27, 910, true); f.expect(A::Unwind);
        f.context.confirming = true;
        f.key(kKeyPrintScreen, 940); f.expect(A::System, kKeyPrintScreen);
    }
    {
        Fixture f;
        f.key(27, 100);
        f.key(27, 350, false, true);
        f.tick(799);
        f.idle();
        f.tick(800);
        f.expect(A::QuitRequested);
        f.context.confirming = true;
        f.key(27, 801, true);
        f.idle();
        f.key('q'); f.key('0'); f.key(' '); f.key('p'); f.key('1');
        f.key('c'); f.expect(A::Confirm, 'c');
        f.key(kKeyMute); f.expect(A::System, kKeyMute);
        f.key(kKeyMute, 900, false, true);
        f.key(kKeyVolumeDown, 900, false, true); f.expect(A::System, kKeyVolumeDown);
        f.key('\n'); f.expect(A::Confirm, '\n');
        f.key(27); f.expect(A::Confirm, 27);
        f.key(27, 1000, false, false, false, true);
        f.expect(A::ScopeChanged); f.expect(A::Panic);
        f.tick(9999); f.key(27, 9999, true); f.idle();
    }
    {
        Fixture f;
        f.mod(ModKey::Shift, 0);
        f.key('F', 1, false, false, true, false, 42);
        assert(f.expect(A::NoteDown, 42).argument == 3);
        f.key(27, 2, false, false, true);
        assert(f.router.shift_suppressed());
        f.key('E', 3, false, false, true); assert(f.expect(A::Screen).screen == Screen::Eng);
        f.key(27, 750, true, false, true);
        assert(f.router.shift_suppressed());
        f.key('F', 751, false, false, true); f.expect(A::Steer, 'f');
        f.mod(ModKey::Shift, 752, true);
        f.key('f', 753, true, false, false, false, 42); f.expect(A::NoteUp, 42);
        assert(!f.router.shift_suppressed());
        f.context.playing_keys = true;
        f.key('q'); assert(f.expect(A::NoteDown, 'q').argument == 8);
        f.key('q', 1, false, true); f.idle();
        f.key('q', 2, true); f.expect(A::NoteUp, 'q');
        f.context.naming = true;
        f.key('Q', 0, false, false, true); f.expect(A::Text, 'Q');
        f.key(20); f.expect(A::Text, 20);
        f.key('v', 0, false, false, false, true); assert(f.expect(A::Text, 'v').argument == 1);
        f.key(27); f.expect(A::Text, 27);
        f.idle();
    }
    {
        Fixture f;
        f.mod(ModKey::Alt, 0);
        f.mod(ModKey::Alt, 10, false, true);
        f.mod(ModKey::Alt, 300, true);
        assert(f.router.alt_mode() == AltMode::Off);
        f.mod(ModKey::Alt, 400); f.mod(ModKey::Alt, 699, true);
        assert(f.router.alt_mode() == AltMode::OneShot);
        f.key('1', 700); f.expect(A::TrackMute);
        assert(f.router.alt_mode() == AltMode::Off);
        f.mod(ModKey::Alt, 800); f.mod(ModKey::Alt, 810, true);
        f.mod(ModKey::Alt, 1150); f.mod(ModKey::Alt, 1160, true);
        assert(f.router.alt_mode() == AltMode::OneShot);
        f.mod(ModKey::Alt, 1499); f.mod(ModKey::Alt, 1500, true);
        assert(f.router.alt_mode() == AltMode::Locked);
        f.key('i', 1501); assert(f.expect(A::Macro, 7).argument == 1);
        f.key('s', 1501); assert(f.expect(A::Macro, 1).argument == -1);
        f.key('s', 1501, false, true); assert(f.expect(A::Macro, 1).argument == -1);
        f.key('s', 1501, false, true, true); f.idle();
        f.key(27, 1502); f.key(27, 1503, true);
        assert(f.router.alt_mode() == AltMode::Off);
        f.mod(ModKey::Alt, 1600); f.key('2', 1610); f.expect(A::TrackMute, 1);
        f.key('2', 1959, true); assert(f.expect(A::TrackMute, 1).mute_phase == MutePhase::Finish);
        f.mod(ModKey::Alt, 1960, true); f.idle();
        f.context.drums = true;
        f.mod(ModKey::Alt, 2000); f.key('i', 2010); f.expect(A::PadMute, 15);
        f.mod(ModKey::Alt, 2360, true); assert(f.expect(A::PadMute, 15).mute_phase == MutePhase::Restore);
        f.key('i', 2400, true); f.idle();
        f.mod(ModKey::Alt, 3000); f.key('p', 3010); f.key('8', 3020);
        f.expect(A::PatternQueue, 8);
        f.key('8', 3021, false, true);
        f.key('8', 3022, true); f.idle();
        f.key('o', 3030); f.key('a', 3040); assert(f.expect(A::Macro).argument == -1);
        f.key('\n', 3050); f.expect(A::CaptureSnapshot);
        f.key('\b', 3060); f.expect(A::RecallSnapshot);
        f.mod(ModKey::Alt, 3100, true); f.idle();
    }
    {
        Fixture f;
        auto go = [&](std::string_view sequence) {
            f.key('g');
            for (char key : sequence) f.key(key);
        };
        go("g"); f.expect(A::PreviousScreen);
        go("12"); f.tick(599); f.idle(); f.tick(600); f.expect(A::Go, 12);
        go("4"); assert(!f.router.go_places() && f.router.go_destination() == "T-04");
        f.key('\n'); f.expect(A::Go, 4);
        go("3"); assert(f.router.go_places() && f.router.go_destination() == "T-03");
        f.key('\n'); f.expect(A::Go, 3);
        go("3p1\n"); assert(f.expect(A::Go, 3).pattern == 1);
        go("12r"); assert(f.expect(A::Go, 12).screen == Screen::RouteFx);
        go("p4"); f.tick(1000); f.idle(); f.key('\n');
        assert(f.expect(A::Go).pattern == 4);
        go("94"); assert(f.expect(A::Screen).screen == Screen::Tracks);
        go("94"); assert(f.expect(A::Screen).screen == Screen::Pat);
        go("99999999\n"); f.idle();
        for (int level : {1, 2, 3, 0}) { f.key('v'); f.expect(A::ScopeChanged, level); }
        f.key('v'); f.expect(A::ScopeChanged, 1);
        f.key('c'); f.expect(A::ScopeEdit, 'c');
        f.key('a'); f.expect(A::ScopeEdit, 'a');
        f.key('q'); f.expect(A::ScopeEdit, '4');
        f.key('r'); f.expect(A::ScopeEdit, 'm');
        f.key('1'); f.expect(A::ScopeEdit, '1');
        f.key('2'); f.expect(A::ScopeEdit, '2');
        for (int key = '4'; key <= '8'; ++key) {
            f.key(key);
            f.expect(A::ScopeEdit, "4ydm\b"[key - '4']);
        }
        f.key(27); f.key(27, 1, true); f.expect(A::ScopeChanged);
        f.key('0', 10); f.key('0', 100, false, true); f.tick(459); f.idle();
        f.key('0', 459, true); f.expect(A::Dub);
        f.key('0', 500); f.tick(950); f.expect(A::Take); f.key('0', 951, true); f.idle();
        f.key('0', UINT32_MAX - 100); f.key('0', 349, true); f.expect(A::Take);
        KeyboardEvent reset{};
        reset.reset = true;
        f.key('v'); f.expect(A::ScopeChanged, 1);
        f.mod(ModKey::Alt, 1000);
        f.router.route(reset);
        f.expect(A::ScopeChanged); f.expect(A::Reset);
        assert(f.router.alt_mode() == AltMode::Off && f.router.scope() == Scope::None);
        f.idle();
    }
    {
        Fixture f;
        f.key('v'); f.expect(A::ScopeChanged, 1);
        f.key('w'); assert(f.expect(A::Screen).screen == Screen::TimeDrawer);
        f.context.time_drawer = true;
        for (const char key : std::string_view("fzxc")) {
            f.key(key); f.expect(A::Steer, key);
            f.key(key, 1, true); f.idle();
        }
        f.key(kKeyUp); f.expect(A::Steer, 'f');
        for (const char key : std::string_view("bmnk")) { f.key(key); f.expect(A::Property, key); }
        for (int key = '4'; key <= '8'; ++key) {
            f.key(key); f.expect(A::Softkey, key - '0');
            f.key(key, 1, false, true);
            f.key(key, 2, true);
            f.idle();
        }
        f.key(' '); f.expect(A::Transport);
        f.key(kKeyTab); f.expect(A::Pane);
        f.key('w'); assert(f.expect(A::Screen).screen == Screen::TimeDrawer);
        f.key(27, 100); f.key(27, 120, true); f.expect(A::Unwind);
        assert(f.router.scope() == Scope::Beat);
        f.mod(ModKey::Shift, 150);
        f.key('Q', 200, false, false, true, false, 40); f.expect(A::NoteDown, 40);
        f.key('Q', 201, true, false, true, false, 40); f.expect(A::NoteUp, 40);
        struct Binding { A action; char key; int value; };
        for (const auto& [action, key, value] : {
                 Binding{A::TrackStep, '!', -1}, {A::TrackStep, '@', 1},
                 {A::PageStep, '#', -1}, {A::PageStep, '(', 1},
                 {A::MusicSoftkey, '$', 4}, {A::MusicSoftkey, '%', 5},
                 {A::MusicSoftkey, '^', 6}, {A::MusicSoftkey, '&', 7}, {A::MusicSoftkey, '*', 8}}) {
            // The evdev symbol can change before release.
            f.key(key, 210, false, false, true);
            f.expect(action, value);
            f.key(key, 211, true, false, true); f.idle();
        }
        f.key(')', 300, false, false, true, false, 11);
        f.mod(ModKey::Shift, 310, true);
        f.key('0', 749, true, false, false, false, 11); f.expect(A::Dub);
        f.key(')', 800, false, false, true, false, 11);
        f.tick(1249); f.idle();
        f.tick(1250); f.expect(A::Take);
        f.key('0', 1251, true, false, false, false, 11); f.idle();
        f.mod(ModKey::Alt, 1300);
        f.context.drums = true;
        f.key('F', 1310, false, false, true, false, 33);
        const auto solo = f.expect(A::PadMute, 3);
        assert(solo.argument == 1 && solo.mute_phase == MutePhase::Begin);
        f.key('F', 1320, false, true, true, false, 33); f.idle();
        f.mod(ModKey::Alt, 1660, true);
        const auto restore = f.expect(A::PadMute, 3);
        assert(restore.argument == 1 && restore.mute_phase == MutePhase::Restore && restore.token == solo.token);
        f.key('f', 1661, true, false, false, false, 33); f.idle();
    }
    for (int layer = 0; layer < 5; ++layer) {
        Fixture f;
        if (layer == 0) f.context.time_drawer = true;
        if (layer == 1) f.mod(ModKey::Shift, 1);
        if (layer == 2) f.mod(ModKey::Alt, 1);
        if (layer == 3) f.key('g');
        if (layer == 4) f.context.confirming = true;
        f.mod(ModKey::Fn, 2);
        f.key('u', 3, false, false, layer == 1); f.expect(A::System, kKeyBrightnessDown);
        f.mod(ModKey::Fn, 4, true);
        f.key(27, 5, false, false, layer == 1, true);
        f.expect(A::ScopeChanged); f.expect(A::Panic); f.idle();
    }
    {
        Fixture f;
        f.context.confirming = true;
        f.mod(ModKey::Fn, 1);
        f.key('i', 2); f.expect(A::System, kKeyBrightnessUp);
        f.mod(ModKey::Fn, 3, true);
        f.key('i', 4); f.idle();
        f.context.confirming = false;
        f.context.overlay = true;
        f.key(27, 10); f.key(27, 50, true); f.expect(A::Unwind);
        f.context.overlay = false;
        f.key('g'); f.key(kKeyPageDown); f.key('5');
        assert(f.expect(A::Screen).screen == Screen::Mixer);
        f.mod(ModKey::Alt, 100); f.key('v', 101);
        f.key('1', 102); assert(f.expect(A::TrackMute, 24).mute_phase == MutePhase::Begin);
        f.key('1', 451, false, true); f.idle();
        f.key('1', 452, true); assert(f.expect(A::TrackMute, 24).mute_phase == MutePhase::Restore);
        f.mod(ModKey::Alt, 453, true);
        assert(f.router.alt_mode() == AltMode::Off);
        f.context.playing_keys = true;
        f.key('2'); f.expect(A::TrackStep, 1);
        f.key('4'); f.expect(A::Softkey, 4);
        f.key(' '); f.expect(A::Transport);
        f.key('g'); f.expect(A::NoteDown, 'g');
        f.key('g', 10, true); f.expect(A::NoteUp, 'g');
        f.key('t'); f.expect(A::NoteDown, 't');
        f.key('t', 11, true); f.expect(A::NoteUp, 't');
        f.key(27, 100); f.tick(900); f.idle();
        f.key(27, 901, true); f.expect(A::Unwind);
        f.idle();
    }
    for (bool play : {false, true}) for (bool drums : {false, true}) {
        Fixture f;
        f.context.playing_keys = play;
        f.context.drums = drums;
        if (!play) f.mod(ModKey::Shift, 0);
        constexpr std::string_view keys = "asdfghjkqwertyuilop";
        constexpr int semitones[]{0, 2, 4, 5, 7, 9, 11, 12, -1, 1, 3, -1, 6, 8, 10, -1, 14, 13, 15};
        for (int i = 0; i < int(keys.size()); ++i) {
            const auto mapped = model::musical_keys[model::musical_key(keys[i])];
            assert(model::chromatic_semitone(mapped, 0) == semitones[i] && mapped.lane() == (i < 16 ? i : -1));
            f.key(keys[i], 1, false, false, !play, false, 100 + i);
            if (drums && i >= 16) f.idle();
            else assert(f.expect(A::NoteDown, 100 + i).argument == i);
            f.key(keys[i], 2, false, true, !play, false, 100 + i);
            f.idle();
        }
        if (!play) f.mod(ModKey::Shift, 3, true);
        f.context.drums = !drums;
        f.context.playing_keys = false;
        f.mod(ModKey::Fn, 4);
        for (int i = int(keys.size()) - 1; i >= 0; --i) {
            f.key(keys[i], 5, true, false, false, false, 100 + i);
            if (drums && i >= 16) f.idle();
            else f.expect(A::NoteUp, 100 + i);
        }
        f.idle();
    }
    {
        using model::PlayScale;
        const auto pitch = [](char letter, int octave, PlayScale scale, int root = 0) {
            return model::musical_pitch(model::musical_keys[model::musical_key(letter)], octave, scale, root);
        };
        assert(pitch('w', 4, PlayScale::Chromatic) == 61);
        assert(pitch('a', 4, PlayScale::Chromatic, 11) == 71);
        for (const char gap : std::string_view("qri")) assert(pitch(gap, 4, PlayScale::Chromatic) == -1);
        assert(pitch('a', 4, PlayScale::Chromatic, 2) == 62);
        assert(pitch('q', 4, PlayScale::Chromatic, 2) == -1);
        assert(pitch('w', 4, PlayScale::Chromatic, 2) == 63);
        assert(pitch('e', 4, PlayScale::Chromatic, 2) == -1);
        assert(pitch('r', 4, PlayScale::Chromatic, 2) == 66);
        assert(pitch('a', 4, PlayScale::Chromatic, 6) == 67);
        assert(pitch('q', 4, PlayScale::Chromatic, 6) == 66);
        for (int root = 0; root < 12; ++root) for (const auto key : model::musical_keys) {
            const int note = pitch(key.letter, 4, PlayScale::Chromatic, root);
            if (note < 0) assert(key.upper);
            else assert(note >= 60 + root && model::black_key(note) == key.upper);
        }
        constexpr std::string_view rows = "asdfghjklqwertyuiop";
        constexpr int scales[][7]{
            {0, 2, 3, 5, 7, 8, 10}, {0, 2, 4, 5, 7, 9, 11},
            {0, 2, 4, 7, 9}, {0, 2, 3, 5, 7, 9, 10},
            {0, 1, 3, 5, 7, 8, 10}, {0, 2, 4, 6, 7, 9, 11},
            {0, 2, 4, 5, 7, 9, 10}, {0, 1, 3, 5, 6, 8, 10},
            {0, 3, 5, 7, 10}, {0, 3, 5, 6, 7, 10}, {0, 2, 3, 4, 7, 9},
            {0, 2, 3, 5, 7, 8, 11}, {0, 2, 3, 5, 7, 9, 11},
        };
        constexpr int sizes[]{7, 7, 5, 7, 7, 7, 7, 7, 5, 6, 6, 7, 7};
        static_assert(std::size(sizes) + 1 == std::size(model::play_scales));
        for (int mode = 1; mode < int(std::size(model::play_scales)); ++mode) {
            const int count = sizes[mode - 1];
            for (int root = 0; root < 12; ++root) for (int i = 0; i < int(rows.size()); ++i)
                assert(pitch(rows[i], 4, PlayScale(mode), root) ==
                       60 + root + 12 * (i / count) + scales[mode - 1][i % count]);
        }
        assert(pitch('a', -1, PlayScale::Chromatic) == 0);
        assert(pitch('g', 9, PlayScale::Chromatic) == 127);
        assert(pitch('h', 9, PlayScale::Chromatic) == -1);
        assert(pitch('p', 8, PlayScale::Dorian, 11) == -1);

        Fixture f;
        f.context.playing_keys = true;
        f.key('0', 10, false, false, true); f.key('0', 20, true); f.expect(A::Dub);
        f.key('0', 100); f.tick(550); f.expect(A::Take); f.key('0', 551, true);
        f.key('a'); f.expect(A::NoteDown, 'a');
        f.key(27, 600, false, false, false, true); f.expect(A::ScopeChanged); f.expect(A::Panic);
        f.key('a', 610, true); f.idle();
        f.key('a'); f.expect(A::NoteDown, 'a');
        KeyboardEvent reset{};
        reset.reset = true;
        f.router.route(reset, f.context); f.expect(A::ScopeChanged); f.expect(A::Reset);
        f.key('a', 620, true); f.idle();
    }
    {
        // WP 5.7 + WP 5.20: Ctrl+J / Ctrl+K zoom chords on unscoped melodic SEQ grid only,
        // Ctrl+M opens Map Manager globally without colliding with Zoom or paging.
        Fixture f;
        f.key('m', 5, false, false, false, true); f.expect(A::MapManager);
        f.key('m', 6, false, true, false, true); f.idle(); // no repeat
        f.context.seq_grid = true;
        f.key('j', 10, false, false, false, true); f.expect(A::Zoom, -1);
        f.key('k', 20, false, false, false, true); f.expect(A::Zoom, 1);
        f.key('m', 25, false, false, false, true); f.expect(A::MapManager);
        f.key('3', 30, false, false, false, true); f.expect(A::PitchPage, 12);
        f.key('9', 40, false, false, false, true); f.expect(A::PitchPage, -12);
        f.key('3', 50); f.expect(A::PageStep, -1);
        f.key('9', 60); f.expect(A::PageStep, 1);
        f.context.drums = true;
        f.key('j', 70, false, false, false, true); f.idle();
        f.key('k', 80, false, false, false, true); f.idle();
        f.key('m', 85, false, false, false, true); f.expect(A::MapManager);
        f.context.drums = false;
        f.key('v', 90); f.expect(A::ScopeChanged, int(Scope::Beat));
        f.key('j', 100, false, false, false, true); f.idle();
        f.key('k', 110, false, false, false, true); f.idle();
        f.context.overlay = true;
        f.context.utility_popover = true;
        f.key('m', 115, false, false, false, true); f.expect(A::MapManager);
        f.key('l', 116, false, false, false, true); f.expect(A::MidiLog);
        for (const auto& [k, scr] : std::initializer_list<std::pair<char, Screen>>{
                 {'q', Screen::Seq}, {'w', Screen::TimeDrawer}, {'e', Screen::Eng}, {'r', Screen::RouteFx},
                 {'t', Screen::Tracks}, {'u', Screen::Setup}, {'i', Screen::Mixer}, {'o', Screen::Files},
                 {'p', Screen::Pat}, {'a', Screen::Auto}, {'s', Screen::Song}, {'l', Screen::Play}}) {
            f.key(k, 117); assert(f.expect(A::Screen).screen == scr);
        }
        // Pressing G from a utility popover unwinds it and starts GO leader.
        f.key('g', 118); f.expect(A::Unwind);
        assert(f.router.go_active());
        f.key('e', 119); assert(f.expect(A::Go).screen == Screen::Eng);
        assert(!f.router.go_active());
        f.context.utility_popover = false;
        f.key(kKeyUp, 120); f.expect(A::Steer, 'f');
        f.key(kKeyDown, 130); f.expect(A::Steer, 'x');
        f.key(kKeyLeft, 140); f.expect(A::Steer, 'z');
        f.key(kKeyRight, 150); f.expect(A::Steer, 'c');
        f.idle();
    }
    {
        // Pattern Double/Halve hotkeys: Ctrl+D / Ctrl+H on SEQ and PAT only.
        Fixture f;
        f.key('d', 10, false, false, false, true); f.idle();
        f.key('h', 20, false, false, false, true); f.idle();
        f.context.pattern_tools = true;
        f.key('d', 30, false, false, false, true); f.expect(A::PatternTool, 'd');
        f.key('h', 40, false, false, false, true); f.expect(A::PatternTool, 'h');
        f.key('d', 50, false, true, false, true); f.idle();
        f.key('d', 55, false, false, true, true); f.idle();
        f.key('s', 60, false, false, false, true); f.expect(A::Project, 's');
        f.context.overlay = true;
        f.key('d', 70, false, false, false, true); f.idle();
        f.key('h', 80, false, false, false, true); f.idle();
        f.context.overlay = false;
        f.context.confirming = true;
        f.key('d', 90, false, false, false, true); f.idle();
        f.context.confirming = false;
        f.context.naming = true;
        f.key('h', 100, false, false, false, true); f.idle();
        f.context.naming = false;
        f.key('g', 110);
        f.key('d', 120, false, false, false, true); f.idle();
    }
    {
        Fixture f;
        f.context.pattern_tools = true;
        f.mod(ModKey::Alt, 10);
        f.key('h', 20, false, false, false, true); f.idle();
        f.mod(ModKey::Alt, 30, true);
    }
    {
        // WP 5.15: Fn+H triggers Help, Fn+J triggers PrintScreen, and Help overlay routes nav + Tier-0/1.
        Fixture f;
        f.mod(ModKey::Fn, 10);
        f.key('h', 12); f.expect(A::System, kKeyHelp);
        f.key('h', 15, true); f.idle();
        f.key('j', 20); f.expect(A::System, kKeyPrintScreen);
        f.mod(ModKey::Fn, 25, true);
        f.context.overlay = true;
        f.context.control_chooser = true;
        f.key(kKeyTab, 30); f.expect(A::Pane);
        f.key('f', 35); f.expect(A::Steer, 'f');
        f.key('x', 40); f.expect(A::Steer, 'x');
        f.key('z', 45); f.expect(A::Steer, 'z');
        f.key('c', 50); f.expect(A::Steer, 'c');
        f.key('\n', 55); f.expect(A::Steer, '\n');
        f.key('3', 60); f.expect(A::PageStep, -1);
        f.key('9', 65); f.expect(A::PageStep, 1);
        f.mod(ModKey::Fn, 70);
        f.key('a', 72); f.expect(A::System, kKeyMute);
        f.key('h', 75); f.expect(A::System, kKeyHelp);
        f.mod(ModKey::Fn, 80, true);
        f.key(27, 90, false, false, false, true);
        f.expect(A::ScopeChanged); f.expect(A::Panic);
        f.idle();
    }
    {
        // External control bindings (e.g. seq.scope) sync scope into InputRouter so Esc cancels V-mode cleanly.
        Fixture f;
        f.context.seq_grid = true;
        f.router.sync_scope(Scope::Beat);
        assert(f.router.scope() == Scope::Beat);
        f.key('c', 10); f.expect(A::ScopeEdit, 'c');
        f.key('v', 20); f.expect(A::ScopeChanged, int(Scope::Bar));
        f.key(27, 30); f.key(27, 60, true);
        f.expect(A::ScopeChanged, int(Scope::None));
        assert(f.router.scope() == Scope::None);
        f.idle();
    }
    std::cout << "Input router transitions passed\n";
}
