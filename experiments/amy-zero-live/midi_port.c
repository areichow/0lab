#define _POSIX_C_SOURCE 200809L
#include "midi_port.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void lab_port_open(LabMidiPort *p, const char *override)
{
    if (p->fd >= 0) return;
    if (override) {
        p->fd = open(override, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOCTTY);
        if (p->fd >= 0) strcpy(p->label, "Test MIDI");
        return;
    }
    /* Same Linux raw MIDI nodes and ALSA card IDs used by ZeroAcid ExternalIo. */
    struct dirent **ports;
    int count = scandir("/dev/snd", &ports, NULL, alphasort);
    for (int i = 0; i < count; ++i) {
        const char *name = ports[i]->d_name;
        int card, device, used = 0;
        if (p->fd < 0 && sscanf(name, "midiC%4dD%4d%n", &card, &device, &used) == 2 &&
            !name[used] && card >= 0 && device >= 0) {
            char path[64], id[16] = "";
            snprintf(path, sizeof path, "/dev/snd/midiC%dD%d", card, device);
            p->fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (p->fd >= 0) {
                snprintf(path, sizeof path, "/proc/asound/card%d/id", card);
                FILE *f = fopen(path, "r");
                if (f) {
                    if (fscanf(f, "%15s", id) != 1) id[0] = 0;
                    fclose(f);
                }
                snprintf(p->label, sizeof p->label, "%s:%d", *id ? id : "ALSA", device);
            }
        }
        free(ports[i]);
    }
    if (count >= 0) free(ports);
}

int lab_port_read(LabMidiPort *p, uint8_t *bytes, size_t capacity)
{
    if (p->fd < 0) return 0;
    ssize_t n = read(p->fd, bytes, capacity);
    if (n > 0) return n;
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return 0;
    lab_port_close(p);
    return -1;
}

void lab_port_close(LabMidiPort *p)
{
    if (p->fd >= 0) close(p->fd);
    p->fd = -1;
    p->label[0] = 0;
}
