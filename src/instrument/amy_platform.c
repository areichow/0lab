// SPDX-License-Identifier: MIT
#include "amy.h"

/* The application owns timing, audio and device I/O. */
void delay_ms(uint32_t ms) { (void)ms; }
void amy_platform_init(void) {}
void amy_platform_deinit(void) {}
void amy_update_tasks(void) {}
size_t amy_i2s_write(const uint8_t *samples, size_t size) { (void)samples; (void)size; return 0; }
int16_t *amy_render_audio(void) { return NULL; }
