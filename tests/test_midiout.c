/* CoreMIDI loopback: our virtual output feeds an input port in the same process,
 * so the bytes that leave the engine are the bytes we check. macOS only. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreMIDI/CoreMIDI.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "check.h"
#include "coremidi_probe.h"
#include "core/midiout.h"
#include "core/player.h"

#define MAX_RX 256
static uint8_t g_rx[MAX_RX][3];
static int g_rx_len[MAX_RX];
static double g_rx_time[MAX_RX];
static volatile int g_rx_n;

static void sleep_ms(int ms) {
    struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

static void on_events(const MIDIEventList *list) {
    const MIDIEventPacket *pk = &list->packet[0];
    for (UInt32 i = 0; i < list->numPackets; i++) {
        for (UInt32 w = 0; w < pk->wordCount; w++) {
            uint32_t word = pk->words[w];
            if ((word >> 28) != 2 || g_rx_n >= MAX_RX) continue;        /* MIDI 1.0 channel voice */
            int status = (word >> 16) & 0xFF;
            int two = (status & 0xF0) == 0xC0 || (status & 0xF0) == 0xD0;
            g_rx[g_rx_n][0] = (uint8_t)status;
            g_rx[g_rx_n][1] = (uint8_t)((word >> 8) & 0xFF);
            g_rx[g_rx_n][2] = (uint8_t)(word & 0xFF);
            g_rx_len[g_rx_n] = two ? 2 : 3;
            g_rx_time[g_rx_n] = clock_now();
            g_rx_n++;
        }
        pk = MIDIEventPacketNext(pk);
    }
}

static int wait_for(int count) {
    for (int i = 0; i < 400 && g_rx_n < count; i++) sleep_ms(5);
    return g_rx_n >= count;
}

int main(void) {
    if (!coremidi_works(20)) return 0;
    MidiOut *out = midiout_open_virtual("miditrak-test-loopback");
    CHECK(out != NULL);
    if (!out) return finish();

    MIDIClientRef client;
    MIDIPortRef in;
    CHECK(MIDIClientCreate(CFSTR("miditrak-test-client"), NULL, NULL, &client) == noErr);
    CHECK(MIDIInputPortCreateWithProtocol(client, CFSTR("in"), kMIDIProtocol_1_0, &in,
          ^(const MIDIEventList *list, void *src) { (void)src; on_events(list); }) == noErr);

    /* find our own virtual source among the system's sources */
    MIDIEndpointRef source = 0;
    for (ItemCount i = 0; i < MIDIGetNumberOfSources(); i++) {
        MIDIEndpointRef e = MIDIGetSource(i);
        CFStringRef name = NULL;
        char buf[128] = "";
        if (MIDIObjectGetStringProperty(e, kMIDIPropertyName, &name) == noErr && name) {
            CFStringGetCString(name, buf, sizeof buf, kCFStringEncodingUTF8);
            CFRelease(name);
        }
        if (strcmp(buf, "miditrak-test-loopback") == 0) source = e;
    }
    CHECK(source != 0);
    if (!source) return finish();
    CHECK(MIDIPortConnectSource(in, source, NULL) == noErr);
    sleep_ms(50);

    /* the exact bytes arrive: 3-byte messages and 2-byte ones */
    const uint8_t on[3] = {0x93, 60, 100}, off[3] = {0x83, 60, 0}, pc[2] = {0xC5, 12}, bend[3] = {0xE0, 0x00, 0x40};
    midiout_send(out, on, 3);
    midiout_send(out, off, 3);
    midiout_send(out, pc, 2);
    midiout_send(out, bend, 3);
    CHECK(wait_for(4));
    CHECK(g_rx_n == 4);
    CHECK(g_rx_len[0] == 3 && memcmp(g_rx[0], on, 3) == 0);
    CHECK(g_rx_len[1] == 3 && memcmp(g_rx[1], off, 3) == 0);
    CHECK(g_rx_len[2] == 2 && g_rx[2][0] == 0xC5 && g_rx[2][1] == 12);
    CHECK(g_rx_len[3] == 3 && memcmp(g_rx[3], bend, 3) == 0);

    /* nonsense lengths are ignored, not sent */
    int before = g_rx_n;
    const uint8_t junk[4] = {0x90, 1, 2, 3};
    midiout_send(out, junk, 4);
    midiout_send(out, junk, 1);
    midiout_send(NULL, on, 3);
    sleep_ms(50);
    CHECK(g_rx_n == before);

    /* the whole path: a song through the Player out of CoreMIDI, in order and on time */
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "t", 0);
    Part *p = track_add_part(t, 0, 960, "p");
    part_add_note(p, (Note){0, 240, 60, 100, 0});       /* 0.25 s long at 120 bpm */
    part_add_note(p, (Note){480, 240, 64, 100, 0});     /* starts at 0.5 s */
    Player pl;
    player_init(&pl, midiout_sink, out);
    g_rx_n = 0;
    double t0 = clock_now();
    CHECK(player_play(&pl, &s, 0));
    sleep_ms(1100);
    player_stop(&pl, &s, 1);

    /* 4 note messages, then the panic burst (32 controllers) */
    CHECK(wait_for(4 + 32));
    CHECK(g_rx[0][0] == 0x90 && g_rx[0][1] == 60);
    CHECK(g_rx[1][0] == 0x80 && g_rx[1][1] == 60);
    CHECK(g_rx[2][0] == 0x90 && g_rx[2][1] == 64);
    CHECK(g_rx[3][0] == 0x80 && g_rx[3][1] == 64);
    double offs[4] = {0.0, 0.25, 0.5, 0.75};
    double worst = 0;
    for (int i = 0; i < 4; i++) {
        double err = (g_rx_time[i] - t0) - offs[i];
        if (err < 0) err = -err;
        if (err > worst) worst = err;
    }
    printf("  end to end (player -> CoreMIDI -> input callback): worst timing error %.2f ms\n", worst * 1000);
    CHECK(worst < 0.020);
    int controllers = 0;
    for (int i = 4; i < g_rx_n; i++) if ((g_rx[i][0] & 0xF0) == 0xB0) controllers++;
    CHECK(controllers == 32);

    player_free(&pl);
    song_free(&s);
    MIDIPortDispose(in);
    MIDIClientDispose(client);
    midiout_close(out);
    return finish();
}
