// SPDX-License-Identifier: MIT
#define _GNU_SOURCE
#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
int SDL_PollEvent(SDL_Event *event) {
 static int (*next)(SDL_Event *) = 0; static struct timespec start; static int sent = 0;
 if (!next) { next = dlsym(RTLD_NEXT, "SDL_PollEvent"); clock_gettime(CLOCK_MONOTONIC, &start); }
 struct timespec now; clock_gettime(CLOCK_MONOTONIC, &now);
 if (event && !sent && now.tv_sec - start.tv_sec >= 4) {
  memset(event, 0, sizeof(*event)); event->type = SDL_KEYDOWN; event->key.state = SDL_PRESSED;
  event->key.keysym.sym = SDLK_q; event->key.keysym.scancode = SDL_SCANCODE_Q; event->key.keysym.mod = KMOD_CTRL;
  sent = 1; fprintf(stderr,"fixture: ctrl-q injected\n"); return 1;
 }
 return next(event);
}
