#ifndef AMY_MIDI_ROUTE_H
#define AMY_MIDI_ROUTE_H
#include "sequencer.h"
#include "midi_bytes.h"

#ifdef __cplusplus
extern "C" {
#endif

void lab_midi_byte(LabSequencer *, MidiBytesParser *, uint8_t);
void lab_midi_disconnect(LabSequencer *, MidiBytesParser *);
#ifdef __cplusplus
}
#endif
#endif
