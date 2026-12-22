#include "midiin.h"

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include "atomic_compat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "alsaseq.h"

/* MIDI input on Linux: the ALSA sequencer. A "virtual" input is a writable port of ours that other programs send to; a named one is that port subscribed to a source. A thread of ours waits for
 * events and does what the macOS callback does: timestamps each message and pushes it into the Inbox, and echoes it to the thru sink. Events are stamped by the sequencer's own real-time queue as it
 * receives them, so a late wake-up of the thread does not blur the timing; the queue's time is mapped onto clock_now() once, when the queue starts. */

struct MidiIn {
    snd_seq_t *seq;
    int port;
    int queue;                      /* the real-time queue that stamps what arrives (-1: none: the arrival time is the time the thread saw it) */
    double base;                    /* clock_now() when the queue's time was zero */
    pthread_t thread;
    int started;
    atomic_int running;
    atomic_int src;                 /* what its messages are marked with in the inbox (midiin_set_source) */
    int sync;                       /* a clock input: system real-time messages only (see midiin_open_port_sync) */
    Inbox *inbox;
    _Atomic(SinkFn) thru;
    void *_Atomic thru_ud;
    atomic_ulong received;          /* messages that arrived so far, for the activity light */
};

static int g_last_error;
int midiin_last_error(void) { return g_last_error; }
void midiin_force_legacy(int on) { (void)on; }                   /* (there is only one API here) */

static void deliver(MidiIn *m, double t, const uint8_t *msg, int len) {
    atomic_fetch_add(&m->received, 1);
    inbox_push_from(m->inbox, atomic_load(&m->src), t, msg, len);
    SinkFn thru = atomic_load(&m->thru);
    if (thru) thru(atomic_load(&m->thru_ud), msg, len);
}

static void deliver_clock(MidiIn *m, double t, uint8_t status, uint8_t d1, uint8_t d2) {
    uint8_t msg[3] = {status, d1, d2};
    atomic_fetch_add(&m->received, 1);
    inbox_push_from(m->inbox, atomic_load(&m->src), t, msg, status == 0xF2 ? 3 : 2);
}

/* When the event arrived, on clock_now()'s clock. */
static double arrival_time(const MidiIn *m, const snd_seq_event_t *ev) {
    double now = clock_now();
    if (m->queue < 0 || (ev->flags & SND_SEQ_TIME_STAMP_MASK) != SND_SEQ_TIME_STAMP_REAL) return now;
    double t = m->base + (double)ev->time.time.tv_sec + (double)ev->time.time.tv_nsec * 1e-9;
    return t <= now && now - t < 1.0 ? t : now;                    /* ignore absurd stamps */
}

static void handle(MidiIn *m, const snd_seq_event_t *ev) {
    double t = arrival_time(m, ev);
    if (m->sync) {                                                 /* a clock input hears the clock and nothing else */
        switch (ev->type) {
        case SND_SEQ_EVENT_CLOCK: deliver_clock(m, t, 0xF8, 0, 0); break;
        case SND_SEQ_EVENT_START: deliver_clock(m, t, 0xFA, 0, 0); break;
        case SND_SEQ_EVENT_CONTINUE: deliver_clock(m, t, 0xFB, 0, 0); break;
        case SND_SEQ_EVENT_STOP: deliver_clock(m, t, 0xFC, 0, 0); break;
        case SND_SEQ_EVENT_SONGPOS: deliver_clock(m, t, 0xF2, (uint8_t)(ev->data.control.value & 0x7F), (uint8_t)((ev->data.control.value >> 7) & 0x7F)); break;
        default: break;
        }
        return;
    }
    uint8_t msg[3];
    int len = 3, ch = ev->data.note.channel & 0x0F;
    switch (ev->type) {                                            /* channel voice only: no clock, no sysex */
    case SND_SEQ_EVENT_NOTEON: msg[0] = (uint8_t)(0x90 | ch); msg[1] = ev->data.note.note & 0x7F; msg[2] = ev->data.note.velocity & 0x7F; break;
    case SND_SEQ_EVENT_NOTEOFF: msg[0] = (uint8_t)(0x80 | ch); msg[1] = ev->data.note.note & 0x7F; msg[2] = ev->data.note.velocity & 0x7F; break;
    case SND_SEQ_EVENT_KEYPRESS: msg[0] = (uint8_t)(0xA0 | ch); msg[1] = ev->data.note.note & 0x7F; msg[2] = ev->data.note.velocity & 0x7F; break;
    case SND_SEQ_EVENT_CONTROLLER: msg[0] = (uint8_t)(0xB0 | (ev->data.control.channel & 0x0F)); msg[1] = (uint8_t)(ev->data.control.param & 0x7F); msg[2] = (uint8_t)(ev->data.control.value & 0x7F); break;
    case SND_SEQ_EVENT_PGMCHANGE: msg[0] = (uint8_t)(0xC0 | (ev->data.control.channel & 0x0F)); msg[1] = (uint8_t)(ev->data.control.value & 0x7F); msg[2] = 0; len = 2; break;
    case SND_SEQ_EVENT_CHANPRESS: msg[0] = (uint8_t)(0xD0 | (ev->data.control.channel & 0x0F)); msg[1] = (uint8_t)(ev->data.control.value & 0x7F); msg[2] = 0; len = 2; break;
    case SND_SEQ_EVENT_PITCHBEND: {
        int v = ev->data.control.value + 8192;
        if (v < 0) v = 0;
        if (v > 16383) v = 16383;
        msg[0] = (uint8_t)(0xE0 | (ev->data.control.channel & 0x0F)); msg[1] = (uint8_t)(v & 0x7F); msg[2] = (uint8_t)(v >> 7);
        break;
    }
    default: return;
    }
    deliver(m, t, msg, len);
}

static void *listen_thread(void *arg) {
    MidiIn *m = arg;
    int npfd = snd_seq_poll_descriptors_count(m->seq, POLLIN);
    struct pollfd *pfd = calloc((size_t)(npfd > 0 ? npfd : 1), sizeof *pfd);
    if (!pfd) return NULL;
    snd_seq_poll_descriptors(m->seq, pfd, (unsigned)npfd, POLLIN);
    while (atomic_load(&m->running)) {
        if (poll(pfd, (nfds_t)npfd, 100) <= 0) continue;                         /* (a timeout, so that close is noticed) */
        snd_seq_event_t *ev;
        while (atomic_load(&m->running) && snd_seq_event_input(m->seq, &ev) >= 0) {
            handle(m, ev);
            if (snd_seq_event_input_pending(m->seq, 0) <= 0) break;
        }
    }
    free(pfd);
    return NULL;
}

/* Start the real-time queue that stamps what arrives on the port; if any of it fails the thread's own clock is used. */
static void start_queue(MidiIn *m) {
    m->queue = snd_seq_alloc_queue(m->seq);
    if (m->queue < 0) return;
    snd_seq_port_info_t *pi;
    snd_seq_port_info_alloca(&pi);
    if (snd_seq_get_port_info(m->seq, m->port, pi) < 0) goto fail;
    snd_seq_port_info_set_timestamping(pi, 1);
    snd_seq_port_info_set_timestamp_real(pi, 1);
    snd_seq_port_info_set_timestamp_queue(pi, m->queue);
    if (snd_seq_set_port_info(m->seq, m->port, pi) < 0) goto fail;
    if (snd_seq_start_queue(m->seq, m->queue, NULL) < 0) goto fail;
    snd_seq_drain_output(m->seq);
    snd_seq_queue_status_t *qs;
    snd_seq_queue_status_alloca(&qs);
    if (snd_seq_get_queue_status(m->seq, m->queue, qs) < 0) goto fail;
    const snd_seq_real_time_t *rt = snd_seq_queue_status_get_real_time(qs);
    m->base = clock_now() - ((double)rt->tv_sec + (double)rt->tv_nsec * 1e-9);
    return;
fail:
    snd_seq_free_queue(m->seq, m->queue);
    m->queue = -1;
}

static MidiIn *create(Inbox *inbox, int sync, const char *client, const char *port_name) {
    MidiIn *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->inbox = inbox;
    m->sync = sync;
    m->queue = -1;
    atomic_init(&m->src, 0);
    atomic_init(&m->thru, (SinkFn)NULL);
    atomic_init(&m->thru_ud, NULL);
    atomic_init(&m->received, 0);
    atomic_init(&m->running, 0);
    int r = snd_seq_open(&m->seq, "default", SND_SEQ_OPEN_INPUT, 0);
    if (r < 0) { g_last_error = r; free(m); return NULL; }
    snd_seq_set_client_name(m->seq, client);
    m->port = snd_seq_create_simple_port(m->seq, port_name, SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE, SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
    if (m->port < 0) { g_last_error = m->port; snd_seq_close(m->seq); free(m); return NULL; }
    start_queue(m);
    return m;
}

static int start(MidiIn *m) {
    atomic_store(&m->running, 1);
    if (pthread_create(&m->thread, NULL, listen_thread, m) != 0) { atomic_store(&m->running, 0); return 0; }
    m->started = 1;
    return 1;
}

static void destroy(MidiIn *m) {
    if (m->started) { atomic_store(&m->running, 0); pthread_join(m->thread, NULL); }
    if (m->queue >= 0) snd_seq_free_queue(m->seq, m->queue);
    snd_seq_close(m->seq);
    free(m);
}

static MidiIn *open_virtual(const char *name, Inbox *inbox, int sync) {
    MidiIn *m = create(inbox, sync, name, name);
    if (m && !start(m)) { destroy(m); return NULL; }
    return m;
}
MidiIn *midiin_open_virtual(const char *name, Inbox *inbox) { return open_virtual(name, inbox, 0); }
MidiIn *midiin_open_virtual_sync(const char *name, Inbox *inbox) { return open_virtual(name, inbox, 1); }

static MidiIn *open_port(const char *match, Inbox *inbox, int sync) {
    MidiIn *m = create(inbox, sync, sync ? "Trak92 sync" : "Trak92 in", "in");
    if (!m) return NULL;
    AlsaPort ports[ALSA_PORTS_MAX], source;
    int n = alsaseq_ports(m->seq, SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ, snd_seq_client_id(m->seq), ports, ALSA_PORTS_MAX);
    if (!alsaseq_find(ports, n, match, &source) || snd_seq_connect_from(m->seq, m->port, source.client, source.port) < 0 || !start(m)) {
        destroy(m);
        return NULL;
    }
    return m;
}
MidiIn *midiin_open_port(const char *match, Inbox *inbox) { return open_port(match, inbox, 0); }
MidiIn *midiin_open_port_sync(const char *match, Inbox *inbox) { return open_port(match, inbox, 1); }

int midiin_list(char names[][MIDI_NAME_MAX], int max) {
    snd_seq_t *seq;
    if (snd_seq_open(&seq, "default", SND_SEQ_OPEN_INPUT, 0) < 0) return 0;
    AlsaPort ports[ALSA_PORTS_MAX];
    int n = alsaseq_ports(seq, SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ, -1, ports, ALSA_PORTS_MAX);
    for (int i = 0; i < n && i < max && i < ALSA_PORTS_MAX; i++) snprintf(names[i], MIDI_NAME_MAX, "%s", ports[i].name);
    snd_seq_close(seq);
    return n;
}

void midiin_print_sources(void) {
    char names[ALSA_PORTS_MAX][MIDI_NAME_MAX];
    int n = midiin_list(names, ALSA_PORTS_MAX);
    for (int i = 0; i < n && i < ALSA_PORTS_MAX; i++) printf("%s\n", names[i]);
}

void midiin_set_source(MidiIn *m, int src) { if (m) atomic_store(&m->src, src); }
unsigned long midiin_count(const MidiIn *m) { return m ? atomic_load(&((MidiIn *)m)->received) : 0; }

void midiin_set_thru(MidiIn *m, SinkFn sink, void *ud) {
    if (!m) return;
    atomic_store(&m->thru_ud, ud);
    atomic_store(&m->thru, sink);
}

void midiin_close(MidiIn *m) {
    if (!m) return;
    midiin_set_thru(m, NULL, NULL);
    destroy(m);                                                    /* the thread is joined before anything it touches goes away */
}
