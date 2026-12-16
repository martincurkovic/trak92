#include "midiin.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <windows.h>
#include <mmsystem.h>

/* MIDI input on Windows: WinMM (midiIn). There are no virtual ports on Windows, so midiin_open_virtual opens the first input device instead and its clock twin fails; a named one opens that device. WinMM calls us back on a thread of
 * its own with each message and a time in milliseconds since midiInStart, which is mapped onto clock_now() once, at the start. As in the other backends the callback only timestamps the message,
 * pushes it into the Inbox and echoes it to the thru sink (midiOutShortMsg is one of the few calls a WinMM callback may make). */

struct MidiIn {
    HMIDIIN h;
    double base;                    /* clock_now() when the device's time was zero */
    atomic_int src;
    int sync;                       /* a clock input: system real-time messages only */
    Inbox *inbox;
    _Atomic(SinkFn) thru;
    void *_Atomic thru_ud;
    atomic_ulong received;
};

static int g_last_error;
int midiin_last_error(void) { return g_last_error; }
void midiin_force_legacy(int on) { (void)on; }

static int ci_contains(const char *hay, const char *needle) {
    size_t n = strlen(needle);
    if (n == 0) return 1;
    for (; *hay; hay++) if (_strnicmp(hay, needle, n) == 0) return 1;
    return 0;
}

static void CALLBACK on_midi(HMIDIIN h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2) {
    (void)h;
    if (msg != MIM_DATA && msg != MIM_MOREDATA) return;
    MidiIn *m = (MidiIn *)inst;
    uint8_t status = (uint8_t)(p1 & 0xFF), d1 = (uint8_t)((p1 >> 8) & 0xFF), d2 = (uint8_t)((p1 >> 16) & 0xFF);
    double now = clock_now(), t = m->base + (double)p2 / 1000.0;
    if (t > now || now - t > 1.0) t = now;                       /* ignore absurd stamps */
    uint8_t out[3] = {status, d1, d2};
    if (m->sync) {                                               /* a clock input hears the clock and nothing else */
        if (status != 0xF8 && status != 0xFA && status != 0xFB && status != 0xFC && status != 0xF2) return;
        atomic_fetch_add(&m->received, 1);
        inbox_push_from(m->inbox, atomic_load(&m->src), t, out, status == 0xF2 ? 3 : 2);
        return;
    }
    int len;
    switch (status & 0xF0) {                                     /* channel voice only: no clock, no sysex */
    case 0x80: case 0x90: case 0xA0: case 0xB0: case 0xE0: len = 3; break;
    case 0xC0: case 0xD0: len = 2; break;
    default: return;
    }
    atomic_fetch_add(&m->received, 1);
    inbox_push_from(m->inbox, atomic_load(&m->src), t, out, len);
    SinkFn thru = atomic_load(&m->thru);
    if (thru) thru(atomic_load(&m->thru_ud), out, len);
}

int midiin_list(char names[][MIDI_NAME_MAX], int max) {
    UINT n = midiInGetNumDevs();
    for (UINT i = 0; i < n && (int)i < max; i++) {
        MIDIINCAPSA caps;
        if (midiInGetDevCapsA(i, &caps, sizeof caps) == MMSYSERR_NOERROR) snprintf(names[i], MIDI_NAME_MAX, "%s", caps.szPname);
        else snprintf(names[i], MIDI_NAME_MAX, "MIDI input %u", i);
    }
    return (int)n;
}

void midiin_print_sources(void) {
    char names[64][MIDI_NAME_MAX];
    int n = midiin_list(names, 64);
    for (int i = 0; i < n && i < 64; i++) printf("%s\n", names[i]);
}

static MidiIn *open_id(UINT id, Inbox *inbox, int sync) {
    MidiIn *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->inbox = inbox;
    m->sync = sync;
    atomic_init(&m->src, 0);
    atomic_init(&m->received, 0);
    atomic_init(&m->thru, NULL);
    atomic_init(&m->thru_ud, NULL);
    MMRESULT r = midiInOpen(&m->h, id, (DWORD_PTR)on_midi, (DWORD_PTR)m, CALLBACK_FUNCTION);
    if (r != MMSYSERR_NOERROR) { g_last_error = (int)r; free(m); return NULL; }
    m->base = clock_now();
    midiInStart(m->h);
    return m;
}

static MidiIn *open_named(const char *match, Inbox *inbox, int sync) {
    UINT n = midiInGetNumDevs();
    for (UINT i = 0; i < n; i++) {
        MIDIINCAPSA caps;
        if (midiInGetDevCapsA(i, &caps, sizeof caps) != MMSYSERR_NOERROR) continue;
        if (ci_contains(caps.szPname, match)) return open_id(i, inbox, sync);
    }
    return NULL;
}

/* There are no virtual ports on Windows: the input the program records from by default is the first MIDI input device there is (a keyboard plugged in), as its output is the first output device. */
MidiIn *midiin_open_virtual(const char *name, Inbox *inbox) {
    (void)name;
    if (midiInGetNumDevs() == 0) { g_last_error = -1; return NULL; }
    return open_id(0, inbox, 0);
}
MidiIn *midiin_open_virtual_sync(const char *name, Inbox *inbox) { (void)name; (void)inbox; g_last_error = -1; return NULL; }
MidiIn *midiin_open_port(const char *match, Inbox *inbox) { return open_named(match, inbox, 0); }
MidiIn *midiin_open_port_sync(const char *match, Inbox *inbox) { return open_named(match, inbox, 1); }

void midiin_set_thru(MidiIn *m, SinkFn sink, void *ud) {
    if (!m) return;
    atomic_store(&m->thru, NULL);                                /* (not both at once: the callback reads them one after the other) */
    atomic_store(&m->thru_ud, ud);
    atomic_store(&m->thru, sink);
}

void midiin_set_source(MidiIn *m, int src) { if (m) atomic_store(&m->src, src); }
unsigned long midiin_count(const MidiIn *m) { return m ? atomic_load(&((MidiIn *)m)->received) : 0; }

void midiin_close(MidiIn *m) {
    if (!m) return;
    midiin_set_thru(m, NULL, NULL);
    midiInStop(m->h);
    midiInReset(m->h);
    midiInClose(m->h);
    free(m);
}
