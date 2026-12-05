// SPDX-License-Identifier: MIT
#include "amy_driver.h"
#include "../model/polyphonic/project.h"
#include "amy.h"
#include <stdio.h>

void amy_driver_start(void)
{
    amy_config_t config = amy_default_config();
    config.features.reverb = config.features.chorus = config.features.echo = 0;
    config.platform.multithread = config.platform.multicore = 0;
    config.max_oscs = LAB_OSCS;
    config.max_voices = 16;
    config.max_synths = 4;
    config.max_buses = 1;
    amy_start(config);
}

void amy_driver_stop(void) { amy_stop(); }

void amy_driver_patch(int track, int id)
{
    char message[48];
    snprintf(message, sizeof message, "i%div%dK%dZ", track, LAB_VOICES, id);
    amy_add_message(message);
}

void amy_driver_note(int track, int pitch, int velocity)
{
    char message[48];
    snprintf(message, sizeof message, "i%dn%dl%.5fZ", track, pitch, velocity / 127.);
    amy_add_message(message);
}

void amy_driver_release(int track)
{
    char message[24];
    snprintf(message, sizeof message, "i%dl0Z", track);
    amy_add_message(message);
}

void amy_driver_level(int track, int level)
{
    char message[48];
    snprintf(message, sizeof message, "i%diV%.2fZ", track, level / 100.);
    amy_add_message(message);
}

const int16_t *amy_driver_render(void) { return amy_simple_fill_buffer(); }
