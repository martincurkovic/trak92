#include <math.h>
#include <string.h>

#include "check.h"
#include "core/clocksync.h"

static const uint8_t F8[2] = {0xF8, 0}, FA[2] = {0xFA, 0}, FB[2] = {0xFB, 0}, FC[2] = {0xFC, 0};

/* n clocks from `t0`, `period` apart, into c; returns the time of the last. Collects the first action that is not CS_NONE. */
static double clocks(ClockSync *c, double t0, double period, int n, ClockAction *first) {
    double t = t0;
    for (int i = 0; i < n; i++, t += period) {
        ClockAction a = clocksync_message(c, t, F8, 2);
        if (first && *first == CS_NONE) *first = a;
    }
    return t - period;
}

static void test_tempo(void) {
    ClockSync c;
    clocksync_init(&c, 480);
    CHECK(clocksync_bpm(&c) == 0);
    clocksync_message(&c, 1.0, F8, 2);
    CHECK(clocksync_bpm(&c) == 0);                                       /* one clock says nothing about speed */
    clocksync_message(&c, 1.0 + 60.0 / 120 / 24, F8, 2);
    CHECK(fabs(clocksync_bpm(&c) - 120.0) < 0.01);
    clocks(&c, 2.0, 60.0 / 90 / 24, 100, NULL);                           /* the master slows to 90: the estimate follows, smoothly */
    CHECK(fabs(clocksync_bpm(&c) - 90.0) < 0.5);

    /* a jittery master: clocks a millisecond early and late alternately still read near the true tempo */
    clocksync_reset(&c, 480);
    double t = 0, p = 60.0 / 100 / 24;
    for (int i = 0; i < 200; i++) { clocksync_message(&c, t + (i % 2 ? 0.001 : -0.001), F8, 2); t += p; }
    CHECK(fabs(clocksync_bpm(&c) - 100.0) < 2.0);

    /* a long gap (the master was stopped, paused or lost) is not a tempo */
    clocksync_reset(&c, 480);
    clocks(&c, 0, 0.02, 50, NULL);
    double was = clocksync_bpm(&c);
    clocksync_message(&c, 10.0, F8, 2);
    CHECK(fabs(clocksync_bpm(&c) - was) < 1e-9);
}

static void test_run(void) {
    ClockSync c;
    clocksync_init(&c, 480);
    double p = 60.0 / 120 / 24;                                          /* 120 bpm: a clock every 20.8 ms, 20 ticks */

    /* clocks before a Start are heard (they give the tempo) but start nothing */
    ClockAction a = CS_NONE;
    clocks(&c, 0, p, 30, &a);
    CHECK(a == CS_NONE && !c.running && clocksync_tick_at(&c, 0.5) == 0);

    /* Start: nothing until its first clock, which is the beginning */
    CHECK(clocksync_message(&c, 1.0, FA, 2) == CS_NONE && c.running);
    CHECK(clocksync_message(&c, 1.0 + p, F8, 2) == CS_START);
    CHECK(clocksync_start_tick(&c) == 0 && fabs(clocksync_tick_at(&c, 1.0 + p) - 0) < 1e-9);
    double last = clocks(&c, 1.0 + 2 * p, p, 48, NULL);                  /* 48 more clocks after the first: two quarter notes */
    CHECK(fabs(clocksync_tick_at(&c, last) - 48 * 20) < 1e-6);            /* 960 ticks */
    CHECK(fabs(clocksync_tick_at(&c, last + p / 2) - (48 * 20 + 10)) < 1e-6);        /* between two clocks, interpolated */
    CHECK(fabs(clocksync_tick_at(&c, last + 5 * p) - (49 * 20)) < 1e-6);              /* but no further than the next one is due */

    /* Stop, then Song Position and Continue carry on from there */
    CHECK(clocksync_message(&c, last + p, FC, 2) == CS_STOP && !c.running);
    CHECK(clocksync_message(&c, last + p + 0.01, FC, 2) == CS_NONE);                   /* a second Stop is nothing */
    uint8_t spp[3] = {0xF2, 8, 0};                                       /* 8 sixteenths = 2 quarter notes = 960 ticks */
    CHECK(clocksync_message(&c, last + 0.1, spp, 3) == CS_NONE);
    CHECK(clocksync_message(&c, last + 0.11, FB, 2) == CS_NONE && c.running);
    CHECK(clocksync_message(&c, last + 0.12, F8, 2) == CS_START && clocksync_start_tick(&c) == 960 && clocksync_tick_at(&c, last + 0.12) == 960);
    uint8_t big[3] = {0xF2, 0x7F, 0x7F};                                  /* the far end of the pointer's range */
    clocksync_message(&c, 99, big, 3);
    CHECK(c.locate_tick == 16383 * 120.0);

    /* Start goes back to the beginning, whatever Song Position said */
    clocksync_message(&c, 100, FC, 2);
    clocksync_message(&c, 100.1, FA, 2);
    CHECK(clocksync_message(&c, 100.12, F8, 2) == CS_START && clocksync_start_tick(&c) == 0);

    /* other songs' resolutions: a pulse is a 24th of a quarter note in their ticks */
    ClockSync d;
    clocksync_init(&d, 96);
    clocksync_message(&d, 0, FA, 2);
    clocksync_message(&d, 0.1, F8, 2);
    clocksync_message(&d, 0.2, F8, 2);
    CHECK(fabs(clocksync_tick_at(&d, 0.2) - 4.0) < 1e-9);                 /* 96 / 24 */
    CHECK(fabs(clocksync_bpm(&d) - 25.0) < 1e-6);                         /* 0.1 s a clock is 25 bpm */

    /* nonsense is ignored */
    CHECK(clocksync_message(&d, 1, F8, 1) == CS_NONE && clocksync_message(&d, 1, (uint8_t[]){0x90, 60, 100}, 3) == CS_NONE);
    clocksync_reset(&d, 480);
    CHECK(clocksync_bpm(&d) == 0 && !d.running);
}

int main(void) {
    test_tempo();
    test_run();
    return finish();
}
