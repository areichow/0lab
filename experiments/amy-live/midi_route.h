#ifndef AMY_MIDI_ROUTE_H
#define AMY_MIDI_ROUTE_H
#include "sequencer.h"
#include "midi_bytes.h"

void lab_midi_byte(LabSequencer *, MidiBytesParser *, uint8_t);
void lab_midi_disconnect(LabSequencer *, MidiBytesParser *);
#endif
