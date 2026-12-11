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
        f.context.overlay = true;
        f.key('\n', 100, false, true); f.idle();
        f.key('\n', 110); f.expect(A::Steer, '\n');
        f.key('x', 120, false, true); f.expect(A::Steer, 'x');
        f.key('7', 130); f.idle();
        f.context.confirming = true;
        f.key(kKeyPrintScreen, 140); f.expect(A::System, kKeyPrintScreen);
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
        f.idle();
    }
    std::cout << "Input router transitions passed\n";
}
