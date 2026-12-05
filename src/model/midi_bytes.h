// SPDX-License-Identifier: MIT
#ifndef ZEROACID_MIDI_BYTES_H
#define ZEROACID_MIDI_BYTES_H
#include <stdbool.h>
#include <stdint.h>

typedef struct { uint8_t status, first, second; } MidiBytesMessage;
typedef struct { uint8_t status, count, data[2]; } MidiBytesParser;

static inline bool midi_bytes_feed(MidiBytesParser *parser, uint8_t value,
                                   MidiBytesMessage *message)
{
    if (value >= 0xf8) return false; /* Real-time preserves running status. */
    if (value & 0x80) {
        parser->status = value < 0xf0 ? value : 0;
        parser->count = 0;
        return false;
    }
    if (!parser->status) return false;
    const uint8_t kind = parser->status & 0xf0;
    parser->data[parser->count++] = value;
    const int size = kind == 0xc0 || kind == 0xd0 ? 1 : 2;
    if (parser->count != size) return false;
    message->status = parser->status;
    message->first = parser->data[0];
    message->second = size == 2 ? parser->data[1] : 0;
    parser->count = 0;
    return true;
}
#endif
