#include "midi_route.h"

void lab_midi_byte(LabSequencer *s, MidiBytesParser *parser, uint8_t byte)
{
    MidiBytesMessage m;
    if (!s->project.midi || !midi_bytes_feed(parser, byte, &m)) return;
    int channel = (m.status & 15) + 1;
    int kind = m.status & 0xf0;
    if (kind == 0xb0 && s->midi_cc)
        s->midi_cc(s->context, channel, m.first, m.second);
    for (int t = 0; t < LAB_TRACKS; ++t) {
        if (s->project.tracks[t].channel != channel) continue;
        if (kind == 0x80 || kind == 0x90)
            lab_live(s, t, LAB_MIDI, m.first, kind == 0x90 ? m.second : 0);
        if (kind != 0xb0) continue;
        switch (m.first) {
        case 64: lab_pedal(s, t, m.second >= 64); break;
        case 120: lab_release_source(s, t, LAB_MIDI); break;
        case 121: lab_pedal(s, t, false); break;
        case 123: lab_all_notes(s, t); break;
        }
    }
}

void lab_midi_disconnect(LabSequencer *s, MidiBytesParser *parser)
{
    *parser = (MidiBytesParser){0};
    for (int t = 0; t < LAB_TRACKS; ++t) lab_release_source(s, t, LAB_MIDI);
}
