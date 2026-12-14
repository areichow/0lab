// SPDX-License-Identifier: MIT
#define _GNU_SOURCE
#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void key_event(SDL_Event *event, Uint32 type, SDL_Keycode symbol,
                      SDL_Scancode scancode, SDL_Keymod modifiers) {
    memset(event, 0, sizeof(*event));
    event->type = type;
    event->key.state = type == SDL_KEYUP ? SDL_RELEASED : SDL_PRESSED;
    event->key.keysym.sym = symbol;
    event->key.keysym.scancode = scancode;
    event->key.keysym.mod = modifiers;
}

static int home_key(SDL_Event *event, unsigned step) {
    // Printable keys use SDL_TEXTINPUT. Ctrl chords and navigation use keydown.
    static const char *const keys[] = {
        "4", "shift", "A", "unkey", "unshift", "z", "6", "6", "n", "6", "n",
        "a", "tab", "enter", "b", "p", "n", "7", "7", "n", "tab", "5", "Fill", "enter",
        "q", "5", "esc", "2", "2", "enter", "x", "enter",
        "g", "esc", "w", "esc", "save", "Phase3", "enter", "quit", "enter"
    };
    if (step >= sizeof keys / sizeof keys[0]) return 0;
    const char *key = keys[step];
    if (!strcmp(key, "shift") || !strcmp(key, "unshift"))
        key_event(event, *key == 's' ? SDL_KEYDOWN : SDL_KEYUP, SDLK_LSHIFT, SDL_SCANCODE_LSHIFT,
                  *key == 's' ? KMOD_LSHIFT : KMOD_NONE);
    else if (!strcmp(key, "unkey")) key_event(event, SDL_KEYUP, SDLK_a, SDL_SCANCODE_A, KMOD_LSHIFT);
    else if (!strcmp(key, "enter")) key_event(event, SDL_KEYDOWN, SDLK_RETURN, SDL_SCANCODE_RETURN, KMOD_NONE);
    else if (!strcmp(key, "tab")) key_event(event, SDL_KEYDOWN, SDLK_TAB, SDL_SCANCODE_TAB, KMOD_NONE);
    else if (!strcmp(key, "esc")) key_event(event, SDL_KEYUP, SDLK_ESCAPE, SDL_SCANCODE_ESCAPE, KMOD_NONE);
    else if (!strcmp(key, "save")) key_event(event, SDL_KEYDOWN, SDLK_s, SDL_SCANCODE_S, KMOD_CTRL);
    else if (!strcmp(key, "quit")) key_event(event, SDL_KEYDOWN, SDLK_q, SDL_SCANCODE_Q, KMOD_CTRL);
    else {
        memset(event, 0, sizeof *event);
        event->type = SDL_TEXTINPUT;
        strcpy(event->text.text, key);
    }
    return 1;
}

int SDL_PollEvent(SDL_Event *event) {
    static int (*next)(SDL_Event *);
    static struct timespec start;
    static unsigned step;
    static int dirty, home;
    static long last;
    static int escape_down, text_pending;
    if (!next) {
        next = dlsym(RTLD_NEXT, "SDL_PollEvent");
        clock_gettime(CLOCK_MONOTONIC, &start);
        dirty = getenv("ZEROACID_TEST_DIRTY_QUIT") != NULL;
        home = getenv("ZEROACID_TEST_HOME") != NULL;
    }
    if (!event) return next(event);

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    const long elapsed = (now.tv_sec - start.tv_sec) * 1000 +
                         (now.tv_nsec - start.tv_nsec) / 1000000;
    if (home) {
        if (elapsed < 1500 || elapsed - last < 110) return next(event);
        if (!home_key(event, step)) return next(event);
        last = elapsed;
        if (event->type == SDL_TEXTINPUT && !text_pending) {
            const int shifted = step == 2;
            const char key = shifted ? 'a' : event->text.text[0];
            key_event(event, SDL_KEYDOWN, key, SDL_GetScancodeFromKey(key), shifted ? KMOD_LSHIFT : KMOD_NONE);
            text_pending = 1;
        } else if (event->type == SDL_KEYUP && event->key.keysym.sym == SDLK_ESCAPE && !escape_down) {
            key_event(event, SDL_KEYDOWN, SDLK_ESCAPE, SDL_SCANCODE_ESCAPE, KMOD_NONE);
            escape_down = 1;
        } else {
            escape_down = text_pending = 0;
            ++step;
        }
        return 1;
    }
    if (!dirty && step == 0 && elapsed >= 4000) {
        key_event(event, SDL_KEYDOWN, SDLK_q, SDL_SCANCODE_Q, KMOD_CTRL);
        ++step;
        fprintf(stderr, "fixture: ctrl-q injected\n");
        return 1;
    }

    static const long due[] = {4000, 4050, 4100, 4150, 4250, 5100, 5200, 5250, 5350, 5450};
    if (!dirty || step >= sizeof(due) / sizeof(due[0]) || elapsed < due[step]) return next(event);
    switch (step++) {
        case 0: key_event(event, SDL_KEYDOWN, SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, KMOD_LSHIFT); break;
        case 1: key_event(event, SDL_KEYDOWN, SDLK_a, SDL_SCANCODE_A, KMOD_LSHIFT); break;
        case 2:
            memset(event, 0, sizeof(*event));
            event->type = SDL_TEXTINPUT;
            strcpy(event->text.text, "A");
            break;
        case 3: key_event(event, SDL_KEYUP, SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, KMOD_NONE); break;
        case 4: key_event(event, SDL_KEYDOWN, SDLK_ESCAPE, SDL_SCANCODE_ESCAPE, KMOD_NONE); break;
        case 5: key_event(event, SDL_KEYUP, SDLK_ESCAPE, SDL_SCANCODE_ESCAPE, KMOD_NONE); break;
        case 6: key_event(event, SDL_KEYDOWN, SDLK_ESCAPE, SDL_SCANCODE_ESCAPE, KMOD_NONE); break;
        case 7: key_event(event, SDL_KEYUP, SDLK_ESCAPE, SDL_SCANCODE_ESCAPE, KMOD_NONE); break;
        case 8: key_event(event, SDL_KEYDOWN, SDLK_q, SDL_SCANCODE_Q, KMOD_CTRL); break;
        case 9:
            key_event(event, SDL_KEYDOWN, SDLK_RETURN, SDL_SCANCODE_RETURN, KMOD_NONE);
            fprintf(stderr, "fixture: dirty quit cancelled and retried; enter injected\n");
            break;
    }
    return 1;
}
