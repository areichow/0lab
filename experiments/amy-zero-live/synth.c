#include "synth.h"
#include "../../src/instrument/amy_driver.h"

void lab_synth(void *context, LabSound sound, int track, int item, int velocity)
{
    (void)context;
    switch (sound) {
    case LAB_PATCH: amy_driver_patch(track, item, velocity); break;
    case LAB_LEVEL: amy_driver_level(track, item); break;
    case LAB_ATTACK: amy_driver_note(track, item, velocity); break;
    case LAB_RELEASE: amy_driver_note(track, item, 0); break;
    case LAB_FREE: amy_driver_unallocate(track); break;
    case LAB_PANIC: amy_driver_release(track); break;
    case LAB_PARAMETERS:
    case LAB_DRUM_RESET: break;
    }
}
