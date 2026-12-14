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

/* -- ranges, count-in and the looping dispatcher --------------------------------------- */

static void test_range_and_precount(void) {
    /* a note that starts inside the range and ends outside it is released at the range's end */
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "t", 0);
    Part *p = track_add_part(t, 0, 4000, "p");
    part_add_note(p, (Note){100, 900, 60, 90, 0});         /* 100..1000 */
    part_add_note(p, (Note){600, 100, 64, 90, 3});         /* 600..700, inside */
    part_add_note(p, (Note){1200, 100, 67, 90, 0});        /* after the range */
    Schedule sc;
    CHECK(schedule_build_range(&s, 0, 800, &sc));
    int ons = 0, offs = 0, forced = 0;
    for (int i = 0; i < sc.n; i++) {
        if ((sc.items[i].msg.b[0] & 0xF0) == 0x90) ons++;
        if ((sc.items[i].msg.b[0] & 0xF0) == 0x80) offs++;
        if (sc.items[i].msg.b[1] == 60 && (sc.items[i].msg.b[0] & 0xF0) == 0x80) {
            forced = 1;
            CHECK(near(sc.items[i].seconds, 800 * 60.0 / (120.0 * 480)));    /* at the end of the range */
        }
    }
    CHECK(ons == 2 && offs == 2 && forced);                /* 60 forced off; 64 closed itself; 67 not played */
    schedule_free(&sc);

    /* unbounded: the same as schedule_build, and nothing is forced */
    Schedule a, b;
    CHECK(schedule_build_range(&s, 0, -1, &a) && schedule_build(&s, 0, &b) && a.n == b.n && a.n == 6);
    schedule_free(&a);
    schedule_free(&b);

    /* the range starts mid-note: that note's release is still sent (harmless) and nothing hangs */
    CHECK(schedule_build_range(&s, 300, 800, &sc));
    int hanging = 0;
    for (int i = 0; i < sc.n; i++) if ((sc.items[i].msg.b[0] & 0xF0) == 0x90) hanging++;
    CHECK(hanging == 1);                                   /* only the note starting at 600 */
    schedule_free(&sc);
    CHECK(schedule_build_range(&s, 0, 0, &sc) && sc.n == 0);   /* an empty range */
    schedule_free(&sc);

    /* count-in: 2 bars = 8 beats of 0.5 s ending at the start, accent on beats 1 and 5 */
    Schedule pre = {0};
    double pre_roll = -1;
    CHECK(schedule_add_precount(&pre, &s, 0, 2, &pre_roll));
    CHECK(pre.n == 8 && near(pre_roll, 4.0));
    CHECK(near(pre.items[0].seconds, -4.0) && near(pre.items[7].seconds, -0.5));
    CHECK(pre.items[0].msg.b[1] == 76 && pre.items[1].msg.b[1] == 77 && pre.items[4].msg.b[1] == 76);
    CHECK(pre.items[0].msg.b[0] == 0x99);
    schedule_shift(&pre, pre_roll);
    CHECK(near(pre.items[0].seconds, 0.0) && near(pre.items[7].seconds, 3.5));
    schedule_free(&pre);
    CHECK(schedule_add_precount(&pre, &s, 0, 0, &pre_roll) && pre.n == 0 && pre_roll == 0.0);
    song_free(&s);

    /* the count-in follows the tempo in force at the start tick */
    Song fast = make_song(240.0);
    CHECK(schedule_add_precount(&pre, &fast, 0, 1, &pre_roll) && near(pre_roll, 1.0));
    schedule_free(&pre);
    song_add_tempo(&fast, 960, 60.0);
    CHECK(near(song_bpm_at(&fast, 0), 240.0) && near(song_bpm_at(&fast, 959), 240.0) && near(song_bpm_at(&fast, 960), 60.0));
    CHECK(schedule_add_precount(&pre, &fast, 960, 1, &pre_roll) && near(pre_roll, 4.0));
    schedule_free(&pre);
    song_free(&fast);
}

#define LOG_MAX 256
static double g_when[LOG_MAX];
static uint8_t g_what[LOG_MAX];
static int g_logged;
static void log_sink(void *ud, const uint8_t *msg, int len) {
    (void)ud; (void)len;
    if (g_logged < LOG_MAX) { g_when[g_logged] = clock_now(); g_what[g_logged] = msg[1]; g_logged++; }
}

static Schedule make_pitches(const double *seconds, const uint8_t *pitches, int n) {
    Schedule sc = {0};
    sc.items = malloc((size_t)n * sizeof *sc.items);
    sc.n = sc.cap = n;
    for (int i = 0; i < n; i++) sc.items[i] = (Timed){seconds[i], {0, 3, {0x90, pitches[i], 100}}, i};
    return sc;
}

static void test_loop(void) {
    /* first pass: 1 at 0 s, 2 at 0.05 s (first_len 0.1 s). Loop: 10 at 0 s, 11 at 0.03 s, loop_len 0.1 s. */
    double fs[] = {0.0, 0.05}, ls[] = {0.0, 0.03};
    uint8_t fp[] = {1, 2}, lp[] = {10, 11};
    Schedule first = make_pitches(fs, fp, 2), loop = make_pitches(ls, lp, 2);
    Dispatcher d;
    dispatcher_init(&d, log_sink, NULL);
    g_logged = 0;
    double origin = clock_now() + 0.01;
    CHECK(dispatcher_start_loop(&d, &first, &loop, 0.1, 0.1, origin));
    CHECK(first.n == 0 && loop.n == 0);                    /* taken over */
    sleep_ms(460);
    CHECK(dispatcher_running(&d));                         /* a loop does not end by itself */
    dispatcher_stop(&d);
    dispatcher_join(&d);
    int n = g_logged;
    CHECK(n >= 2 + 2 * 3 && n <= 2 + 2 * 5);               /* first pass once, then ~4 passes of two */
    CHECK(g_what[0] == 1 && g_what[1] == 2);               /* the first pass is not repeated */
    for (int i = 2; i + 1 < n; i += 2) CHECK(g_what[i] == 10 && g_what[i + 1] == 11);
    /* each pass starts on the grid origin + 0.1 + k*0.1, not later and later */
    double worst = 0;
    for (int k = 0; 2 + 2 * k < n; k++) {
        double want = origin + 0.1 + 0.1 * k;
        double err = fabs(g_when[2 + 2 * k] - want);
        if (err > worst) worst = err;
    }
    CHECK(worst < 0.005);
    printf("  loop: worst pass start error %.3f ms over %d passes\n", worst * 1000, (n - 2) / 2);

    /* an empty loop still keeps time and stops promptly; loop_len 0 means no loop */
    Schedule f = {0}, l = {0};
    g_logged = 0;
    CHECK(dispatcher_start_loop(&d, &f, &l, 0.0, 0.05, clock_now()));
    sleep_ms(120);
    CHECK(dispatcher_running(&d));
    double t0 = clock_now();
    dispatcher_stop(&d);
    dispatcher_join(&d);
    CHECK(clock_now() - t0 < 0.1 && g_logged == 0);
    Schedule one = make_pitches(fs, fp, 1), none = {0};
    CHECK(dispatcher_start_loop(&d, &one, &none, 5.0, 0.0, clock_now()));
    sleep_ms(30);
    CHECK(!dispatcher_running(&d) && g_logged == 1);       /* no loop: it finishes after the first pass */
    dispatcher_join(&d);

    /* stopping during the first pass sends nothing of the loop */
    double slow[] = {0.0, 5.0};
    uint8_t sp[] = {1, 2};
    Schedule sf = make_pitches(slow, sp, 2), sl = make_pitches(ls, lp, 2);
    g_logged = 0;
    CHECK(dispatcher_start_loop(&d, &sf, &sl, 5.0, 0.1, clock_now()));
    sleep_ms(30);
    dispatcher_stop(&d);
    dispatcher_join(&d);
    CHECK(g_logged == 1 && g_what[0] == 1);
}

int main(void) {
    test_range_and_precount();
    test_loop();
    test_schedule();
    test_jitter();
    test_stop();
    return finish();
}
