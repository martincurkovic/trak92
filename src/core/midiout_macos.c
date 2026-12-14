#include "midiout.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreMIDI/CoreMIDI.h>
#include <ctype.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* macOS 11 added the protocol (event list) API; before that there is only the packet list one, which still works. The newer one is
 * used where it exists, the older one on macOS 10.13 to 10.15 (or when a test forces it, so that path is exercised on a new Mac). */
static int g_force_legacy;
void midiout_force_legacy(int on) { g_force_legacy = on; }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

struct MidiOut {
    MIDIClientRef client;
    MIDIEndpointRef source;         /* virtual mode */
    MIDIPortRef port;               /* port mode */
    MIDIEndpointRef dest;
    int is_virtual;
    pthread_mutex_t lock;           /* one sender at a time: the dispatcher or the UI (panic) */
    atomic_ulong sent;              /* messages handed to CoreMIDI so far, for the activity light */
};

/* CoreMIDI sometimes refuses a new client for a while (-304: the system MIDI
 * server is unreachable; it is started on demand and exits when idle). Seen in
 * testing, cause not pinned down, and it cleared by itself. A short retry covers a
 * server that is mid-restart; anything longer would freeze the window at start-up,
 * so after that we give up and report the status code. */
#define MIDI_RETRIES 20
static int g_last_error;
int midiout_last_error(void) { return g_last_error; }

static void retry_pause(void) {
    struct timespec ts = {0, 100 * 1000 * 1000};
    nanosleep(&ts, NULL);
}

static CFStringRef cfstr(const char *s) { return CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8); }

static OSStatus create_source(MidiOut *m, CFStringRef name) {
    if (!g_force_legacy) {
        if (__builtin_available(macOS 11.0, *)) return MIDISourceCreateWithProtocol(m->client, name, kMIDIProtocol_1_0, &m->source);
    }
    return MIDISourceCreate(m->client, name, &m->source);
}

MidiOut *midiout_open_virtual(const char *name) {
    MidiOut *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    CFStringRef n = cfstr(name);
    OSStatus b = -1;
    for (int attempt = 0; attempt < MIDI_RETRIES && b != noErr; attempt++) {
        if (attempt) retry_pause();
        OSStatus a = MIDIClientCreate(n, NULL, NULL, &m->client);
        b = a == noErr ? create_source(m, n) : a;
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
    pthread_mutex_init(&m->lock, NULL);
    return m;
}

static void destination_name(MIDIEndpointRef e, char *out, size_t size) {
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

void midiout_print_destinations(void) {
    ItemCount n = MIDIGetNumberOfDestinations();
    for (ItemCount i = 0; i < n; i++) {
        char name[256];
        destination_name(MIDIGetDestination(i), name, sizeof name);
        printf("%s\n", name);
    }
}

int midiout_list(char names[][MIDI_NAME_MAX], int max) {
    ItemCount n = MIDIGetNumberOfDestinations();
    for (ItemCount i = 0; i < n && (int)i < max; i++) destination_name(MIDIGetDestination(i), names[i], MIDI_NAME_MAX);
    return (int)n;
}

MidiOut *midiout_open_port(const char *match) {
    MIDIEndpointRef dest = 0;
    ItemCount n = MIDIGetNumberOfDestinations();
    for (int exact = 1; exact >= 0 && !dest; exact--)             /* a name that is exactly right wins over one that merely contains it */
        for (ItemCount i = 0; i < n && !dest; i++) {
            char name[256];
            MIDIEndpointRef e = MIDIGetDestination(i);
            destination_name(e, name, sizeof name);
            if (exact ? strcmp(name, match) == 0 : contains_nocase(name, match)) dest = e;
        }
    if (!dest) return NULL;
    MidiOut *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    CFStringRef n1 = cfstr("Miditrak");
    OSStatus b = -1;
    for (int attempt = 0; attempt < MIDI_RETRIES && b != noErr; attempt++) {
        if (attempt) retry_pause();
        OSStatus a = MIDIClientCreate(n1, NULL, NULL, &m->client);
        b = a == noErr ? MIDIOutputPortCreate(m->client, n1, &m->port) : a;
        if (b != noErr && a == noErr) { MIDIClientDispose(m->client); m->client = 0; }
    }
    CFRelease(n1);
    if (b != noErr) {
        g_last_error = (int)b;
        if (m->client) MIDIClientDispose(m->client);
        free(m);
        return NULL;
    }
    m->dest = dest;
    pthread_mutex_init(&m->lock, NULL);
    return m;
}

static void send_legacy(MidiOut *m, const uint8_t *msg, int len) {
    Byte buffer[128];
    MIDIPacketList *list = (MIDIPacketList *)buffer;
    MIDIPacket *packet = MIDIPacketListInit(list);
    packet = MIDIPacketListAdd(list, sizeof buffer, packet, 0, (ByteCount)len, msg);
    if (!packet) return;
    pthread_mutex_lock(&m->lock);
    if (m->is_virtual) MIDIReceived(m->source, list);
    else MIDISend(m->port, m->dest, list);
    pthread_mutex_unlock(&m->lock);
}

unsigned long midiout_count(const MidiOut *m) { return m ? atomic_load(&((MidiOut *)m)->sent) : 0; }

void midiout_send(MidiOut *m, const uint8_t *msg, int len) {
    if (!m || len < 1 || len > 3) return;
    if (len == 1 && msg[0] < 0xF8) return;                       /* one byte is only a real-time message (clock, start, stop...) */
    atomic_fetch_add(&m->sent, 1);
    if (g_force_legacy) { send_legacy(m, msg, len); return; }
    if (__builtin_available(macOS 11.0, *)) {
    /* MIDI 1.0 channel voice message in a Universal MIDI Packet: type 2, group 0. System messages (clock, start, stop, song position)
     * are type 1. */
    uint32_t word = (msg[0] >= 0xF0 ? 0x10000000u : 0x20000000u) | ((uint32_t)msg[0] << 16) | ((uint32_t)(len > 1 ? msg[1] : 0) << 8) |
                    (len == 3 ? msg[2] : 0u);
    _Alignas(8) uint8_t buffer[256];
    MIDIEventList *list = (MIDIEventList *)buffer;
    MIDIEventPacket *packet = MIDIEventListInit(list, kMIDIProtocol_1_0);
    packet = MIDIEventListAdd(list, sizeof buffer, packet, 0, 1, &word);
    if (!packet) return;

    pthread_mutex_lock(&m->lock);
    if (m->is_virtual) MIDIReceivedEventList(m->source, list);
    else MIDISendEventList(m->port, m->dest, list);
    pthread_mutex_unlock(&m->lock);
    return;
    }
    send_legacy(m, msg, len);
}

void midiout_close(MidiOut *m) {
    if (!m) return;
    if (m->is_virtual) MIDIEndpointDispose(m->source);
    else MIDIPortDispose(m->port);
    MIDIClientDispose(m->client);
    pthread_mutex_destroy(&m->lock);
    free(m);
}

void midiout_sink(void *ud, const uint8_t *msg, int len) { midiout_send(ud, msg, len); }

#pragma clang diagnostic pop
