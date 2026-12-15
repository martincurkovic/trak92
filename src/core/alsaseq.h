/* Shared by midiout_linux.c and midiin_linux.c: finding the ALSA sequencer's ports (a "destination" is a port we may write to, a "source" one we may read from) and naming them
 * the way a person would. Static functions, included by both. Linux only. */
#ifndef CORE_ALSASEQ_H
#define CORE_ALSASEQ_H

#include <alsa/asoundlib.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#ifndef MIDI_NAME_MAX
#define MIDI_NAME_MAX 128
#endif
#define ALSA_PORTS_MAX 128

typedef struct { int client, port; char name[MIDI_NAME_MAX]; } AlsaPort;

/* The name shown for a port: the port's own name, or "Client Port" when the port's name does not already begin with the client's ("USB MIDI Interface MIDI 1" says it all, a lone "Port-0" does not). */
static void alsaseq_display_name(const char *client, const char *port, char *out, size_t size) {
    if (strncmp(port, client, strlen(client)) == 0) snprintf(out, size, "%s", port);
    else snprintf(out, size, "%s %s", client, port);
}

/* The ports of every client but the system's own (client 0) and `self`, that have all the capabilities in `need` (SND_SEQ_PORT_CAP_*), in the sequencer's order. Up to `max`; returns how many there are. */
static int alsaseq_ports(snd_seq_t *seq, unsigned need, int self, AlsaPort *out, int max) {
    snd_seq_client_info_t *ci;
    snd_seq_port_info_t *pi;
    snd_seq_client_info_alloca(&ci);
    snd_seq_port_info_alloca(&pi);
    int n = 0;
    snd_seq_client_info_set_client(ci, -1);
    while (snd_seq_query_next_client(seq, ci) >= 0) {
        int client = snd_seq_client_info_get_client(ci);
        if (client == 0 || client == self) continue;
        snd_seq_port_info_set_client(pi, client);
        snd_seq_port_info_set_port(pi, -1);
        while (snd_seq_query_next_port(seq, pi) >= 0) {
            unsigned caps = snd_seq_port_info_get_capability(pi);
            if ((caps & SND_SEQ_PORT_CAP_NO_EXPORT) || (caps & need) != need) continue;
            if (n < max) {
                out[n].client = client;
                out[n].port = snd_seq_port_info_get_port(pi);
                alsaseq_display_name(snd_seq_client_info_get_name(ci), snd_seq_port_info_get_name(pi), out[n].name, sizeof out[n].name);
            }
            n++;
        }
    }
    return n;
}

static int alsaseq_contains_nocase(const char *hay, const char *needle) {
    size_t n = strlen(needle);
    if (!n) return 1;
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < n && hay[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == n) return 1;
    }
    return 0;
}

/* The port whose name is `match` exactly, else the first that contains it (any case). 1 if there is one. */
static int alsaseq_find(AlsaPort *ports, int n, const char *match, AlsaPort *found) {
    if (n > ALSA_PORTS_MAX) n = ALSA_PORTS_MAX;
    for (int exact = 1; exact >= 0; exact--)
        for (int i = 0; i < n; i++)
            if (exact ? strcmp(ports[i].name, match) == 0 : alsaseq_contains_nocase(ports[i].name, match)) { *found = ports[i]; return 1; }
    return 0;
}

#endif
