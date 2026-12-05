#include "synth.h"
#include "amy.h"
#include <stdio.h>

void lab_synth(void *context, LabSound sound, int track, int item, int velocity)
{
    (void)context;
    char message[48];
    switch (sound) {
    case LAB_PATCH:
        snprintf(message, sizeof message, "i%div%dK%dZ", track, LAB_VOICES, item);
        break;
    case LAB_LEVEL:
        snprintf(message, sizeof message, "i%diV%.2fZ", track, item / 100.);
        break;
    case LAB_ATTACK:
    case LAB_RELEASE:
        snprintf(message, sizeof message, "i%dn%dl%.5fZ", track, item, velocity / 127.);
        break;
    }
    amy_add_message(message);
}
