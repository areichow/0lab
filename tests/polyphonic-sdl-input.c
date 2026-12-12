// SPDX-License-Identifier: MIT
/* Desktop test input from a FIFO. Dispatch still goes through SDL and the app. */
#include <SDL.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int SDL_PollEvent(SDL_Event *event)
{
    static int (*poll_event)(SDL_Event *);
    static int input = -2;
    static char text;
    if (!poll_event) poll_event = dlsym(RTLD_NEXT, "SDL_PollEvent");
    if (!event || poll_event(event)) return event ? 1 : poll_event(NULL);
    if (text) {
        memset(event, 0, sizeof *event);
        event->type = SDL_TEXTINPUT;
        event->text.text[0] = text;
        text = 0;
        return 1;
    }
    if (input == -2) {
        const char *path = getenv("ZEROACID_TEST_SDL_PIPE");
        input = path ? open(path, O_NONBLOCK | O_RDONLY) : -1;
    }
    if (input < 0) return 0;
    struct { uint32_t key; uint16_t modifiers, state; } packet;
    if (read(input, &packet, sizeof packet) != sizeof packet) return 0;
    memset(event, 0, sizeof *event);
    if (packet.state == 3) {
        event->type = SDL_WINDOWEVENT;
        event->window.event = SDL_WINDOWEVENT_FOCUS_LOST;
        return 1;
    }
    event->type = packet.state == 1 ? SDL_KEYUP : SDL_KEYDOWN;
    event->key.repeat = packet.state == 2;
    event->key.keysym.sym = packet.key;
    event->key.keysym.scancode = SDL_GetScancodeFromKey(packet.key);
    event->key.keysym.mod = packet.modifiers;
    if (!packet.state && !(packet.modifiers & ~KMOD_SHIFT) && packet.key > ' ' && packet.key < 127)
        text = packet.key;
    return 1;
}
