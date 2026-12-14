#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "check.h"
#include "core/scheduler.h"

static int near(double a, double b) { return fabs(a - b) < 1e-9; }

static Song make_song(double bpm) {
    Song s;
    song_init(&s, 480);
    s.tempos[0].bpm = bpm;
    Track *t = song_add_track(&s, "t", 0);
    Part *p = track_add_part(t, 480, 1920, "p");
    part_add_event(p, (Event){0, 3, {0x90, 60, 100}});
    part_add_event(p, (Event){480, 3, {0x80, 60, 0}});
    return s;
}

static void sleep_ms(double ms) {
    struct timespec ts = {(time_t)(ms / 1000), (long)(fmod(ms, 1000) * 1e6)};
    nanosleep(&ts, NULL);
}

static void test_schedule(void) {
    Song s = make_song(120.0);
    Schedule sc;

    /* relative to the start tick: 480 ticks at 120 bpm / 480 ppqn is 0.5 s */
    CHECK(schedule_build(&s, 480, &sc) && sc.n == 2);
    CHECK(near(sc.items[0].seconds, 0.0) && sc.items[0].msg.b[0] == 0x90);
    CHECK(near(sc.items[1].seconds, 0.5));
    schedule_free(&sc);

    /* starting later drops what is already past */
    CHECK(schedule_build(&s, 481, &sc) && sc.n == 1);
    schedule_free(&sc);

    /* a tempo change shifts later events: 480 ticks into a 60 bpm section is 1 s */
    song_add_tempo(&s, 480, 60.0);
    CHECK(schedule_build(&s, 480, &sc) && sc.n == 2 && near(sc.items[1].seconds, 1.0));
    schedule_free(&sc);

    /* metronome: accent on the bar, plain on the beats */
    Song m;
    song_init(&m, 480);
    Schedule clicks = {0};
    CHECK(schedule_add_clicks(&clicks, &m, 0, 1920 * 2));
    CHECK(clicks.n == 8);
    CHECK(clicks.items[0].msg.b[1] == 76 && clicks.items[0].msg.b[2] == 112);
    CHECK(clicks.items[1].msg.b[1] == 77 && clicks.items[1].msg.b[2] == 72);
    CHECK(clicks.items[4].msg.b[1] == 76);                       /* bar 2 */
    CHECK(clicks.items[0].msg.b[0] == 0x99);                     /* channel 10 */
    schedule_free(&clicks);
    CHECK(schedule_add_clicks(&clicks, &m, 700, 1920));          /* mid-beat start: next beat on */
    CHECK(clicks.items[0].msg.tick == 960);
    schedule_free(&clicks);
    song_free(&m);

    /* merging clicks into a schedule keeps it time-ordered */
    Song both = make_song(120.0);
    CHECK(schedule_build(&both, 0, &sc) && schedule_add_clicks(&sc, &both, 0, 1920));
    schedule_sort(&sc);
    for (int i = 1; i < sc.n; i++) CHECK(sc.items[i - 1].seconds <= sc.items[i].seconds);
    schedule_free(&sc);
    song_free(&both);
    song_free(&s);
}

#define COUNT 600
static double g_stamps[COUNT];
static int g_n;
static void stamp_sink(void *ud, const uint8_t *msg, int len) {
    (void)ud; (void)msg; (void)len;
    if (g_n < COUNT) g_stamps[g_n++] = clock_now();
}

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static void test_jitter(void) {
    /* 600 events on a 1 ms grid. The spread matters, not the constant offset. */
    Schedule sc = {0};
    sc.items = malloc(COUNT * sizeof *sc.items);
    sc.n = sc.cap = COUNT;
    for (int i = 0; i < COUNT; i++) sc.items[i] = (Timed){i * 0.001, {0, 3, {0x90, 60, 100}}, i};

    Dispatcher d;
    dispatcher_init(&d, stamp_sink, NULL);
    g_n = 0;
    double origin = clock_now() + 0.01;
    CHECK(dispatcher_start(&d, &sc, origin));
    CHECK(sc.items == NULL);                                  /* ownership moved */
    dispatcher_join(&d);
    CHECK(g_n == COUNT);

    double err[COUNT], sorted[COUNT];
    for (int i = 0; i < COUNT; i++) err[i] = g_stamps[i] - origin - i * 0.001;
    for (int i = 0; i < COUNT; i++) sorted[i] = err[i];
    qsort(sorted, COUNT, sizeof *sorted, cmp_double);
    double median = sorted[COUNT / 2];
    for (int i = 0; i < COUNT; i++) sorted[i] = err[i] - median;
    qsort(sorted, COUNT, sizeof *sorted, cmp_double);
    double p99 = sorted[(int)(COUNT * 0.99)], max = sorted[COUNT - 1];
    printf("  jitter: offset %.3f ms, p99 %.3f ms, max %.3f ms\n", median * 1000, p99 * 1000, max * 1000);
    /* Measured on a busy desktop with the real-time policy: p99 <= 0.007 ms, max <= 0.035 ms.
     * (Python's best, on a quiet machine: 0.011 / 0.74 ms; its test allowed 3 ms.)
     * The bars leave room for a loaded CI box but would catch losing the priority:
     * ordinary-priority threads measured p99 0.2-7 ms here. */
    CHECK(p99 < 0.0005);
    CHECK(max < 0.005);
    CHECK(median > -0.001);    /* never meaningfully early */
}

static int g_sent;
static void count_sink(void *ud, const uint8_t *msg, int len) { (void)ud; (void)msg; (void)len; g_sent++; }

static void test_stop(void) {
    /* a far-future event must be cancellable quickly, and must not be sent */
    Schedule sc = {0};
    sc.items = malloc(sizeof *sc.items);
    sc.n = sc.cap = 1;
    sc.items[0] = (Timed){5.0, {0, 3, {0x90, 60, 100}}, 0};
    Dispatcher d;
    dispatcher_init(&d, count_sink, NULL);
    g_sent = 0;
    CHECK(dispatcher_start(&d, &sc, clock_now()));
    CHECK(dispatcher_running(&d));
    sleep_ms(30);
    double t0 = clock_now();
    dispatcher_stop(&d);
    dispatcher_join(&d);
    CHECK(clock_now() - t0 < 0.1);
    CHECK(g_sent == 0 && !dispatcher_running(&d));

    /* it can be started again afterwards */
    Schedule again = {0};
    again.items = malloc(sizeof *again.items);
    again.n = again.cap = 1;
    again.items[0] = (Timed){0.0, {0, 3, {0x90, 60, 100}}, 0};
    CHECK(dispatcher_start(&d, &again, clock_now()));
    dispatcher_join(&d);
    CHECK(g_sent == 1);
}

int main(void) {
    test_schedule();
    test_jitter();
    test_stop();
    return finish();
}
