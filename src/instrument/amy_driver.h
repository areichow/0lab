// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef void (*amy_bus_fx_cb)(int track, float *left, float *right, uint16_t frames, void *user);
void amy_driver_set_bus_fx_hook(amy_bus_fx_cb cb, void *user);
void amy_driver_set_bus_fx_mask(uint32_t mask);
float amy_driver_take_bus_peak(int track);
void amy_driver_start(void);
void amy_driver_stop(void);
void amy_driver_set_max_cores(int cores);
int amy_driver_active_cores(void);
bool amy_driver_can_allocate(int track, int id, int voices);
bool amy_driver_patch(int track, int id, int voices);
void amy_driver_unallocate(int track);
void amy_driver_note(int track, int pitch, int velocity);
void amy_driver_release(int track);
int amy_driver_rom_value(int track, int parameter);
void amy_driver_parameter(int track, int parameter, int value);
void amy_driver_level(int track, int level);
const int16_t *amy_driver_render(void);
#ifdef __cplusplus
}
#endif
