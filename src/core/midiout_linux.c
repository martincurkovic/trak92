#include "midiout.h"

#include <pthread.h>
#include "atomic_compat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "alsaseq.h"

/* MIDI output on Linux: the ALSA sequencer. A "virtual" output is a readable port of ours that other programs subscribe to (aconnect, a synth); a named one is that port connected to a
 * destination. Messages go out at once (direct events), one sender at a time. */

struct MidiOut {
    snd_seq_t *seq;
    int port;                       /* our readable port */
    snd_midi_event_t *enc;          /* raw bytes to a sequencer event */
    pthread_mutex_t lock;           /* one sender at a time: the dispatcher or the UI (panic) */
    atomic_ulong sent;              /* messages handed to ALSA so far, for the activity light */
};

static int g_last_error;
int midiout_last_error(void) { return g_last_error; }
void midiout_force_legacy(int on) { (void)on; }                  /* (there is only one API here) */

static MidiOut *open_seq(const char *port_name, const char *client_name) {
    MidiOut *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    int r = snd_seq_open(&m->seq, "default", SND_SEQ_OPEN_OUTPUT, 0);
    if (r < 0) { g_last_error = r; free(m); return NULL; }
    snd_seq_set_client_name(m->seq, client_name);
    m->port = snd_seq_create_simple_port(m->seq, port_name, SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ, SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
    if (m->port < 0 || snd_midi_event_new(32, &m->enc) < 0) {
        g_last_error = m->port < 0 ? m->port : -ENOMEM;
        snd_seq_close(m->seq);
        free(m);
        return NULL;
    }
    snd_midi_event_no_status(m->enc, 1);
    pthread_mutex_init(&m->lock, NULL);
    atomic_init(&m->sent, 0);
    return m;
}

MidiOut *midiout_open_virtual(const char *name) { return open_seq(name, name); }

int midiout_list(char names[][MIDI_NAME_MAX], int max) {
    snd_seq_t *seq;
    if (snd_seq_open(&seq, "default", SND_SEQ_OPEN_OUTPUT, 0) < 0) return 0;
    AlsaPort ports[ALSA_PORTS_MAX];
    int n = alsaseq_ports(seq, SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE, -1, ports, ALSA_PORTS_MAX);
    for (int i = 0; i < n && i < max && i < ALSA_PORTS_MAX; i++) snprintf(names[i], MIDI_NAME_MAX, "%s", ports[i].name);
    snd_seq_close(seq);
    return n;
}

void midiout_print_destinations(void) {
    char names[ALSA_PORTS_MAX][MIDI_NAME_MAX];
    int n = midiout_list(names, ALSA_PORTS_MAX);
    for (int i = 0; i < n && i < ALSA_PORTS_MAX; i++) printf("%s\n", names[i]);
}

MidiOut *midiout_open_port(const char *match) {
    MidiOut *m = open_seq("Trak92", "Trak92");
    if (!m) return NULL;
    AlsaPort ports[ALSA_PORTS_MAX], dest;
    int n = alsaseq_ports(m->seq, SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE, snd_seq_client_id(m->seq), ports, ALSA_PORTS_MAX);
    if (!alsaseq_find(ports, n, match, &dest) || snd_seq_connect_to(m->seq, m->port, dest.client, dest.port) < 0) {
        midiout_close(m);
        return NULL;
    }
    return m;
}

unsigned long midiout_count(const MidiOut *m) { return m ? atomic_load(&((MidiOut *)m)->sent) : 0; }

void midiout_send(MidiOut *m, const uint8_t *msg, int len) {
    if (!m || len < 1 || len > 3) return;
    if (len == 1 && msg[0] < 0xF8) return;                       /* one byte is only a real-time message (clock, start, stop...) */
    atomic_fetch_add(&m->sent, 1);
    snd_seq_event_t ev;
    pthread_mutex_lock(&m->lock);
    snd_seq_ev_clear(&ev);
    snd_midi_event_reset_encode(m->enc);
    long used = snd_midi_event_encode(m->enc, msg, len, &ev);
    if (used > 0 && ev.type != SND_SEQ_EVENT_NONE) {
        snd_seq_ev_set_source(&ev, (unsigned char)m->port);
        snd_seq_ev_set_subs(&ev);
        snd_seq_ev_set_direct(&ev);
        snd_seq_event_output_direct(m->seq, &ev);
    }
    pthread_mutex_unlock(&m->lock);
}

void midiout_close(MidiOut *m) {
    if (!m) return;
    snd_midi_event_free(m->enc);
    snd_seq_close(m->seq);
    pthread_mutex_destroy(&m->lock);
    free(m);
}

void midiout_sink(void *ud, const uint8_t *msg, int len) { midiout_send(ud, msg, len); }
