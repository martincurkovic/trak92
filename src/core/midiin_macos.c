#include "midiin.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreMIDI/CoreMIDI.h>
#include <ctype.h>
#include <mach/mach_time.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The protocol (event list) API is macOS 11 and later; before that, the packet list one, which still works. See midiout_macos.c. */
static int g_force_legacy;
void midiin_force_legacy(int on) { g_force_legacy = on; }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

struct MidiIn {
    MIDIClientRef client;
    MIDIPortRef port;               /* port mode */
    MIDIEndpointRef endpoint;       /* virtual mode: our destination */
    int is_virtual;
    atomic_int src;                 /* what its messages are marked with in the inbox (midiin_set_source) */
    int sync;                       /* a clock input: system real-time messages only (see midiin_open_port_sync) */
    Inbox *inbox;
    _Atomic(SinkFn) thru;
    void *_Atomic thru_ud;
    atomic_ulong received;          /* messages that arrived so far, for the activity light */
};

/* The packet's host-time stamp, converted to our clock: when the player actually
 * played, not when the callback got round to running. */
static double arrival_time(MIDITimeStamp stamp) {
    static mach_timebase_info_data_t tb;
    if (tb.denom == 0) mach_timebase_info(&tb);
    double now = clock_now();
    uint64_t host = mach_absolute_time();
    if (stamp == 0 || stamp > host) return now;
    double age = (double)(host - stamp) * (double)tb.numer / (double)tb.denom * 1e-9;
    return age < 1.0 ? now - age : now;          /* ignore absurd stamps */
}

/* The same for an old-style packet: its bytes hold whole channel messages (CoreMIDI does not send running status), and anything
 * else (system messages, clock, sysex) is skipped. */
static void deliver(MidiIn *m, double t, uint8_t status, uint8_t d1, uint8_t d2, int len) {
    uint8_t msg[3] = {status, d1, d2};
    atomic_fetch_add(&m->received, 1);
    inbox_push_from(m->inbox, atomic_load(&m->src), t, msg, len);
    SinkFn thru = atomic_load(&m->thru);
    if (thru) thru(atomic_load(&m->thru_ud), msg, len);
}

/* A clock message into the inbox: real-time ones as two bytes, the Song Position Pointer as three. */
static void deliver_clock(MidiIn *m, double t, uint8_t status, uint8_t d1, uint8_t d2) {
    uint8_t msg[3] = {status, d1, d2};
    atomic_fetch_add(&m->received, 1);
    inbox_push_from(m->inbox, atomic_load(&m->src), t, msg, status == 0xF2 ? 3 : 2);
}
static int clock_status(uint8_t s) { return s == 0xF8 || s == 0xFA || s == 0xFB || s == 0xFC || s == 0xF2; }

static void handle_packets(MidiIn *m, const MIDIPacketList *list) {
    const MIDIPacket *pk = &list->packet[0];
    for (UInt32 i = 0; i < list->numPackets; i++) {
        double t = arrival_time(pk->timeStamp);
        for (UInt16 b = 0; b < pk->length;) {
            uint8_t status = pk->data[b];
            if (m->sync) {                                  /* a clock input hears the clock and nothing else */
                if (status == 0xF2 && b + 2 < pk->length) { deliver_clock(m, t, status, (uint8_t)(pk->data[b + 1] & 0x7F), (uint8_t)(pk->data[b + 2] & 0x7F)); b = (UInt16)(b + 3); continue; }
                if (clock_status(status) && status != 0xF2) deliver_clock(m, t, status, 0, 0);
                b++;
                continue;
            }
            if (status < 0x80 || status >= 0xF0) { b++; continue; }
            int two = (status & 0xF0) == 0xC0 || (status & 0xF0) == 0xD0, len = two ? 2 : 3;
            if (b + len > pk->length) break;
            deliver(m, t, status, (uint8_t)(pk->data[b + 1] & 0x7F), two ? 0 : (uint8_t)(pk->data[b + 2] & 0x7F), len);
            b = (UInt16)(b + len);
        }
        pk = MIDIPacketNext(pk);
    }
}

static void read_proc(const MIDIPacketList *list, void *refcon, void *src) {
    (void)src;
    handle_packets(refcon, list);
}

static void handle(MidiIn *m, const MIDIEventList *list) {
    const MIDIEventPacket *pk = &list->packet[0];
    for (UInt32 i = 0; i < list->numPackets; i++) {
        double t = arrival_time(pk->timeStamp);
        for (UInt32 w = 0; w < pk->wordCount; w++) {
            uint32_t word = pk->words[w];
            if (m->sync) {                                 /* a clock input: system messages (type 1), and only the clock ones */
                if ((word >> 28) == 1) {
                    uint8_t s = (uint8_t)((word >> 16) & 0xFF);
                    if (clock_status(s)) deliver_clock(m, t, s, (uint8_t)((word >> 8) & 0x7F), (uint8_t)(word & 0x7F));
                }
                continue;
            }
            if ((word >> 28) != 2) continue;               /* channel voice only: no clock, no sysex */
            uint8_t status = (uint8_t)((word >> 16) & 0xFF);
            if (status < 0x80 || status >= 0xF0) continue;
            int two = (status & 0xF0) == 0xC0 || (status & 0xF0) == 0xD0;
            uint8_t msg[3] = {status, (uint8_t)((word >> 8) & 0x7F), (uint8_t)(word & 0x7F)};
            int len = two ? 2 : 3;
            atomic_fetch_add(&m->received, 1);
            inbox_push_from(m->inbox, atomic_load(&m->src), t, msg, len);
            SinkFn thru = atomic_load(&m->thru);
            if (thru) thru(atomic_load(&m->thru_ud), msg, len);
        }
        pk = MIDIEventPacketNext(pk);
    }
}

/* CoreMIDI sometimes refuses a new client for a while (-304: the system MIDI
 * server is unreachable; it is started on demand and exits when idle). Seen in
 * testing, cause not pinned down, and it cleared by itself. A short retry covers a
 * server that is mid-restart; anything longer would freeze the window at start-up,
 * so after that we give up and report the status code. */
#define MIDI_RETRIES 20
static int g_last_error;
int midiin_last_error(void) { return g_last_error; }

static void retry_pause(void) {
    struct timespec ts = {0, 100 * 1000 * 1000};
    nanosleep(&ts, NULL);
}

static CFStringRef cfstr(const char *s) { return CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8); }

static OSStatus create_destination(MidiIn *m, CFStringRef name) {
    if (!g_force_legacy) {
        if (__builtin_available(macOS 11.0, *))
            return MIDIDestinationCreateWithProtocol(m->client, name, kMIDIProtocol_1_0, &m->endpoint,
                       ^(const MIDIEventList *list, void *src) { (void)src; handle(m, list); });
    }
    return MIDIDestinationCreate(m->client, name, read_proc, m, &m->endpoint);
}

static OSStatus create_port(MidiIn *m, CFStringRef name) {
    if (!g_force_legacy) {
        if (__builtin_available(macOS 11.0, *))
            return MIDIInputPortCreateWithProtocol(m->client, name, kMIDIProtocol_1_0, &m->port,
                       ^(const MIDIEventList *list, void *src) { (void)src; handle(m, list); });
    }
    return MIDIInputPortCreate(m->client, name, read_proc, m, &m->port);
}

static MidiIn *open_virtual(const char *name, Inbox *inbox, int sync);
static MidiIn *open_port(const char *match, Inbox *inbox, int sync);

static MidiIn *alloc_in(Inbox *inbox) {
    MidiIn *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->inbox = inbox;
    atomic_init(&m->src, 0);
    atomic_init(&m->thru, (SinkFn)NULL);
    atomic_init(&m->thru_ud, NULL);
    return m;
}

MidiIn *midiin_open_virtual(const char *name, Inbox *inbox) { return open_virtual(name, inbox, 0); }
MidiIn *midiin_open_virtual_sync(const char *name, Inbox *inbox) { return open_virtual(name, inbox, 1); }

static MidiIn *open_virtual(const char *name, Inbox *inbox, int sync) {
    MidiIn *m = alloc_in(inbox);
    if (!m) return NULL;
    m->sync = sync;
    CFStringRef n = cfstr(name);
    OSStatus b = -1;
    for (int attempt = 0; attempt < MIDI_RETRIES && b != noErr; attempt++) {
        if (attempt) retry_pause();
        OSStatus a = MIDIClientCreate(n, NULL, NULL, &m->client);
        b = a == noErr ? create_destination(m, n) : a;
        if (b != noErr && a == noErr) { MIDIClientDispose(m->client); m->client = 0; }
    }
    CFRelease(n);
    if (b != noErr) {
        g_last_error = (int)b;
        if (m->client) MIDIClientDispose(m->client);
        free(m);
        return NULL;
    }
    m->is_virtual = 1;
    return m;
}

static void source_name(MIDIEndpointRef e, char *out, size_t size) {
    CFStringRef s = NULL;
    out[0] = 0;
    if (MIDIObjectGetStringProperty(e, kMIDIPropertyDisplayName, &s) == noErr && s) {
        CFStringGetCString(s, out, (CFIndex)size, kCFStringEncodingUTF8);
        CFRelease(s);
    }
}

static int contains_nocase(const char *hay, const char *needle) {
    size_t n = strlen(needle);
    if (!n) return 1;
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < n && hay[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == n) return 1;
    }
    return 0;
}

void midiin_print_sources(void) {
    ItemCount n = MIDIGetNumberOfSources();
    for (ItemCount i = 0; i < n; i++) {
        char name[256];
        source_name(MIDIGetSource(i), name, sizeof name);
        printf("%s\n", name);
    }
}

int midiin_list(char names[][MIDI_NAME_MAX], int max) {
    ItemCount n = MIDIGetNumberOfSources();
    for (ItemCount i = 0; i < n && (int)i < max; i++) source_name(MIDIGetSource(i), names[i], MIDI_NAME_MAX);
    return (int)n;
}

MidiIn *midiin_open_port(const char *match, Inbox *inbox) { return open_port(match, inbox, 0); }
MidiIn *midiin_open_port_sync(const char *match, Inbox *inbox) { return open_port(match, inbox, 1); }

static MidiIn *open_port(const char *match, Inbox *inbox, int sync) {
    MIDIEndpointRef source = 0;
    ItemCount n = MIDIGetNumberOfSources();
    for (int exact = 1; exact >= 0 && !source; exact--)           /* a name that is exactly right wins over one that merely contains it */
        for (ItemCount i = 0; i < n && !source; i++) {
            char name[256];
            MIDIEndpointRef e = MIDIGetSource(i);
            source_name(e, name, sizeof name);
            if (exact ? strcmp(name, match) == 0 : contains_nocase(name, match)) source = e;
        }
    if (!source) return NULL;
    MidiIn *m = alloc_in(inbox);
    if (!m) return NULL;
    m->sync = sync;
    CFStringRef n1 = cfstr(sync ? "Miditrak sync" : "Miditrak in");
    OSStatus b = -1;
    for (int attempt = 0; attempt < MIDI_RETRIES && b != noErr; attempt++) {
        if (attempt) retry_pause();
        OSStatus a = MIDIClientCreate(n1, NULL, NULL, &m->client);
        b = a == noErr ? create_port(m, n1) : a;
        if (b == noErr) b = MIDIPortConnectSource(m->port, source, NULL);
        if (b != noErr && a == noErr) { MIDIClientDispose(m->client); m->client = 0; }
    }
    CFRelease(n1);
    if (b != noErr) {
        g_last_error = (int)b;
        if (m->client) MIDIClientDispose(m->client);   /* disposes the port with it */
        free(m);
        return NULL;
    }
    return m;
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
    /* Stop the callbacks before anything they touch goes away. */
    if (m->is_virtual) MIDIEndpointDispose(m->endpoint);
    else MIDIPortDispose(m->port);
    MIDIClientDispose(m->client);
    free(m);
}

#pragma clang diagnostic pop
