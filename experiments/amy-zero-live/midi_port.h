#ifndef AMY_MIDI_PORT_H
#define AMY_MIDI_PORT_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int fd;
    char label[24];
} LabMidiPort;

void lab_port_open(LabMidiPort *, const char *override);
int lab_port_read(LabMidiPort *, uint8_t *bytes, size_t capacity);
void lab_port_close(LabMidiPort *);
#endif
