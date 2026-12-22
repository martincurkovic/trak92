#include "midiout.h"

#include "portable.h"
#include <pthread.h>
#include "atomic_compat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <windows.h>
#include <mmsystem.h>

/* MIDI output on Windows: WinMM (midiOut). Windows has no virtual MIDI ports, so there is nothing for "a virtual source other programs connect to" to be: midiout_open_virtual opens the first output
 * device instead (the "Microsoft GS Wavetable Synth" on a stock Windows, so that the program makes sound out of the box). To feed another program, use a loopback driver such as loopMIDI and pick its
 * port by name. Messages are sent at once; one sender at a time. */

struct MidiOut {
    HMIDIOUT h;
    pthread_mutex_t lock;
    atomic_ulong sent;
};

static int g_last_error;
int midiout_last_error(void) { return g_last_error; }
void midiout_force_legacy(int on) { (void)on; }                  /* (there is only one API here) */

int midiout_list(char names[][MIDI_NAME_MAX], int max) {
    UINT n = midiOutGetNumDevs();
    for (UINT i = 0; i < n && (int)i < max; i++) {
        MIDIOUTCAPSA caps;
        if (midiOutGetDevCapsA(i, &caps, sizeof caps) == MMSYSERR_NOERROR) snprintf(names[i], MIDI_NAME_MAX, "%s", caps.szPname);
        else snprintf(names[i], MIDI_NAME_MAX, "MIDI output %u", i);
    }
    return (int)n;
}

void midiout_print_destinations(void) {
    char names[64][MIDI_NAME_MAX];
    int n = midiout_list(names, 64);
    for (int i = 0; i < n && i < 64; i++) printf("%s\n", names[i]);
}

static MidiOut *open_id(UINT id) {
    MidiOut *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    MMRESULT r = midiOutOpen(&m->h, id, 0, 0, CALLBACK_NULL);
    if (r != MMSYSERR_NOERROR) { g_last_error = (int)r; free(m); return NULL; }
    pthread_mutex_init(&m->lock, NULL);
    atomic_init(&m->sent, 0);
    return m;
}

MidiOut *midiout_open_virtual(const char *name) {
    (void)name;
    UINT n = midiOutGetNumDevs();
    if (n == 0) { g_last_error = -1; return NULL; }
    for (UINT i = 0; i < n; i++) {                                /* the built-in synth when there is one (device 0 may be a MIDI interface with nothing plugged into it) */
        MIDIOUTCAPSA caps;
        if (midiOutGetDevCapsA(i, &caps, sizeof caps) == MMSYSERR_NOERROR && portable_contains_nocase(caps.szPname, "GS Wavetable")) return open_id(i);
    }
    return open_id(0);
}

MidiOut *midiout_open_port(const char *match) {
    UINT n = midiOutGetNumDevs();
    for (UINT i = 0; i < n; i++) {
        MIDIOUTCAPSA caps;
        if (midiOutGetDevCapsA(i, &caps, sizeof caps) != MMSYSERR_NOERROR) continue;
        if (portable_contains_nocase(caps.szPname, match)) return open_id(i);
    }
    return NULL;
}

unsigned long midiout_count(const MidiOut *m) { return m ? atomic_load(&((MidiOut *)m)->sent) : 0; }

void midiout_send(MidiOut *m, const uint8_t *msg, int len) {
    if (!m || len < 1 || len > 3) return;
    if (len == 1 && msg[0] < 0xF8) return;                       /* one byte is only a real-time message (clock, start, stop...) */
    DWORD packed = msg[0];
    if (len > 1) packed |= (DWORD)msg[1] << 8;
    if (len > 2) packed |= (DWORD)msg[2] << 16;
    atomic_fetch_add(&m->sent, 1);
    pthread_mutex_lock(&m->lock);
    midiOutShortMsg(m->h, packed);
    pthread_mutex_unlock(&m->lock);
}

void midiout_close(MidiOut *m) {
    if (!m) return;
    midiOutReset(m->h);
    midiOutClose(m->h);
    pthread_mutex_destroy(&m->lock);
    free(m);
}

void midiout_sink(void *ud, const uint8_t *msg, int len) { midiout_send(ud, msg, len); }
