// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void amy_driver_start(void);
void amy_driver_stop(void);
bool amy_driver_can_allocate(int track, int id, int voices);
bool amy_driver_patch(int track, int id, int voices);
void amy_driver_unallocate(int track);
void amy_driver_note(int track, int pitch, int velocity);
void amy_driver_release(int track);
void amy_driver_parameter(int track, int parameter, int value);
void amy_driver_level(int track, int level);
const int16_t *amy_driver_render(void);
#ifdef __cplusplus
}
#endif
