/* CoreMIDI loopback for input: our virtual output feeds a MidiIn in the same
 * process. Checks the bytes, the timestamps, thru, and the virtual destination. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreMIDI/CoreMIDI.h>
#include <stdatomic.h>
#include <string.h>
#include <time.h>

#include "check.h"
#include "coremidi_probe.h"
#include "core/inbox.h"
#include "core/midiin.h"
#include "core/midiout.h"

static void sleep_ms(int ms) {
    struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

static int drain(Inbox *q, InMsg *out, int max, int want) {
    int n = 0;
    for (int tries = 0; tries < 400 && n < want; tries++) {
        while (n < max && inbox_pop(q, &out[n])) n++;
        if (n < want) sleep_ms(5);
    }
    return n;
}

static atomic_int g_thru;
static uint8_t g_thru_last[3];
static void thru_sink(void *ud, const uint8_t *msg, int len) {
    (void)ud;
    memcpy(g_thru_last, msg, (size_t)len);
    atomic_fetch_add(&g_thru, 1);
}

/* The whole loopback, once with the CoreMIDI calls of this macOS and once with the older packet-list ones (macOS 10.13 to 10.15). */
static void run(int legacy_out, int legacy_in) {
    midiout_force_legacy(legacy_out);
    midiin_force_legacy(legacy_in);
    atomic_store(&g_thru, 0);
    static Inbox q;
    inbox_init(&q);
    MidiOut *out = midiout_open_virtual("miditrak-test-in-src");
    CHECK(out != NULL);
    if (!out) return;
    sleep_ms(50);

    CHECK(midiin_open_port("no-such-source-anywhere", &q) == NULL);

    MidiIn *in = midiin_open_port("miditrak-test-in-src", &q);
    CHECK(in != NULL);
    if (!in) return;
    sleep_ms(50);

    /* bytes survive, 2- and 3-byte alike, in order */
    const uint8_t on[3] = {0x92, 64, 90}, pc[2] = {0xC1, 7}, cc[3] = {0xB0, 1, 127};
    double before = clock_now();
    midiout_send(out, on, 3);
    midiout_send(out, pc, 2);
    midiout_send(out, cc, 3);
    InMsg m[8];
    CHECK(drain(&q, m, 8, 3) == 3);
    CHECK(m[0].len == 3 && memcmp(m[0].b, on, 3) == 0);
    CHECK(m[1].len == 2 && m[1].b[0] == 0xC1 && m[1].b[1] == 7);
    CHECK(m[2].len == 3 && memcmp(m[2].b, cc, 3) == 0);

    /* timestamps are on our clock, and close to when the message was sent */
    double after = clock_now();
    for (int i = 0; i < 3; i++) CHECK(m[i].time >= before - 0.005 && m[i].time <= after + 0.001);

    /* thru echoes what arrives, as it arrives */
    midiin_set_thru(in, thru_sink, NULL);
    midiout_send(out, on, 3);
    CHECK(drain(&q, m, 8, 1) == 1);
    for (int i = 0; i < 100 && atomic_load(&g_thru) < 1; i++) sleep_ms(5);
    CHECK(atomic_load(&g_thru) == 1 && memcmp(g_thru_last, on, 3) == 0);
    midiin_set_thru(in, NULL, NULL);
    midiout_send(out, on, 3);
    CHECK(drain(&q, m, 8, 1) == 1);
    sleep_ms(30);
    CHECK(atomic_load(&g_thru) == 1);                       /* off means off */

    /* closing stops the callbacks: later sends go nowhere, and nothing crashes */
    midiin_close(in);
    midiout_send(out, on, 3);
    sleep_ms(50);
    CHECK(!inbox_pop(&q, &m[0]));
    midiout_close(out);

    /* the virtual destination: another program (here, us) sends to it by name */
    inbox_init(&q);
    MidiIn *virt = midiin_open_virtual("miditrak-test-in-virtual", &q);
    CHECK(virt != NULL);
    MidiOut *to_virtual = midiout_open_port("miditrak-test-in-virtual");
    CHECK(to_virtual != NULL);
    if (virt && to_virtual) {
        midiout_send(to_virtual, on, 3);
        CHECK(drain(&q, m, 8, 1) == 1 && memcmp(m[0].b, on, 3) == 0);
    }
    midiout_close(to_virtual);
    midiin_close(virt);
}

/* A clock input hears the clock and nothing else: Start, Continue, Stop and the timing clocks as two bytes, Song Position as three. */
static void run_sync(int legacy_out, int legacy_in) {
    midiout_force_legacy(legacy_out);
    midiin_force_legacy(legacy_in);
    static Inbox q;
    inbox_init(&q);
    MidiIn *in = midiin_open_virtual_sync("miditrak-test-sync", &q);
    CHECK(in != NULL);
    if (!in) return;
    midiin_set_source(in, 7);                                          /* what it delivers is marked with that source */
    MidiOut *out = midiout_open_port("miditrak-test-sync");
    CHECK(out != NULL);
    if (!out) { midiin_close(in); return; }
    sleep_ms(50);
    const uint8_t note[3] = {0x90, 60, 100}, cc[3] = {0xB0, 1, 20}, spp[3] = {0xF2, 8, 1};
    const uint8_t start[1] = {0xFA}, tick[1] = {0xF8}, cont[1] = {0xFB}, stop[1] = {0xFC};
    double before = clock_now();
    midiout_send(out, note, 3);                                        /* neither of these reaches it */
    midiout_send(out, cc, 3);
    midiout_send(out, spp, 3);
    midiout_send(out, start, 1);
    midiout_send(out, tick, 1);
    midiout_send(out, tick, 1);
    midiout_send(out, cont, 1);
    midiout_send(out, stop, 1);
    InMsg got[16];
    int n = drain(&q, got, 16, 6);
    sleep_ms(50);
    InMsg more;
    CHECK(!inbox_pop(&q, &more));                                      /* and nothing else came */
    CHECK(n == 6);
    if (n == 6) {
        CHECK(got[0].len == 3 && got[0].b[0] == 0xF2 && got[0].b[1] == 8 && got[0].b[2] == 1 && got[0].src == 7 && got[5].src == 7);
        CHECK(got[1].len == 2 && got[1].b[0] == 0xFA);
        CHECK(got[2].len == 2 && got[2].b[0] == 0xF8 && got[3].b[0] == 0xF8);
        CHECK(got[4].b[0] == 0xFB && got[5].b[0] == 0xFC);
        CHECK(got[0].time >= before - 0.01 && got[5].time < before + 1.0);
        CHECK(midiin_count(in) == 6);
    }
    midiout_close(out);
    midiin_close(in);
}

int main(void) {
    if (!coremidi_works(20)) return 0;
    run_sync(0, 0);
    run_sync(1, 1);
    run_sync(1, 0);
    run_sync(0, 1);
    run(0, 0);
    run(1, 1);                                               /* the old calls at both ends */
    run(1, 0);                                               /* and mixed: the two APIs share one MIDI server */
    run(0, 1);
    midiout_force_legacy(0);
    midiin_force_legacy(0);
    return finish();
}
