#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "check.h"
#include "core/bars.h"
#include "core/duck.h"
#include "core/swing.h"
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
    CHECK(schedule_add_clicks(&clicks, &m, 0, 1920 * 2, NULL));
    CHECK(clicks.n == 8);
    CHECK(clicks.items[0].msg.b[1] == 76 && clicks.items[0].msg.b[2] == 112);
    CHECK(clicks.items[1].msg.b[1] == 77 && clicks.items[1].msg.b[2] == 72);
    CHECK(clicks.items[4].msg.b[1] == 76);                       /* bar 2 */
    CHECK(clicks.items[0].msg.b[0] == 0x99);                     /* channel 10 */
    schedule_free(&clicks);
    CHECK(schedule_add_clicks(&clicks, &m, 700, 1920, NULL));          /* mid-beat start: next beat on */
    CHECK(clicks.items[0].msg.tick == 960);
    schedule_free(&clicks);
    song_free(&m);

    /* the metronome follows the time signature: three beats to a 3/4 bar, six eighth-note beats to a 6/8 bar, and the
     * accent is the first of each, wherever the signature changes */
    Song sg;
    song_init(&sg, 480);
    song_set_signature(&sg, 1, 3, 4);                              /* bar 0: 4/4 (4 clicks), bars 1-2: 3/4, bar 3 on: 6/8 */
    song_set_signature(&sg, 3, 6, 8);
    int bar3 = song_bar_start(&sg, 3), bar4 = song_bar_start(&sg, 4);
    CHECK(bar3 == 1920 + 2 * 1440 && bar4 == bar3 + 1440);
    CHECK(schedule_add_clicks(&clicks, &sg, 0, bar4 + 1, NULL));
    CHECK(clicks.n == 4 + 3 + 3 + 6 + 1);
    int accents = 0, expect_tick[32], k = 0;
    for (int bar = 0; bar < 4; bar++) {
        BarPos bp;
        song_bar_at(&sg, song_bar_start(&sg, bar), &bp);
        for (int beat = 0; beat < bp.num; beat++) expect_tick[k++] = bp.bar_start + beat * bp.beat_ticks;
    }
    expect_tick[k++] = bar4;
    CHECK(k == clicks.n);
    for (int i = 0; i < clicks.n && i < k; i++) {
        CHECK(clicks.items[i].msg.tick == expect_tick[i]);
        BarPos bp;
        song_bar_at(&sg, clicks.items[i].msg.tick, &bp);
        CHECK(clicks.items[i].accent == (bp.beat == 0) && clicks.items[i].msg.b[1] == (bp.beat == 0 ? 76 : 77));
        accents += clicks.items[i].accent;
    }
    CHECK(accents == 5);                                          /* the first beat of bars 0, 1, 2, 3 and 4 */
    CHECK(clicks.items[10].msg.tick == bar3 && clicks.items[11].msg.tick == bar3 + 240);   /* 6/8: eighths */
    schedule_free(&clicks);
    CHECK(schedule_add_clicks(&clicks, &sg, 1920 + 100, 1920 + 1440, NULL));      /* from mid-beat in a 3/4 bar: the next beat on */
    CHECK(clicks.items[0].msg.tick == 1920 + 480 && clicks.n == 2);
    schedule_free(&clicks);
    CHECK(schedule_add_clicks(&clicks, &sg, bar3 + 100, bar3 + 1440, NULL));      /* and in a 6/8 bar */
    CHECK(clicks.items[0].msg.tick == bar3 + 240 && clicks.n == 5);
    schedule_free(&clicks);

    /* the count-in is whole bars of the signature where the take starts, a beat being that signature's beat */
    Schedule pre3 = {0};
    double roll3 = 0;
    CHECK(schedule_add_precount(&pre3, &sg, 1920, 2, NULL, &roll3));      /* two bars of 3/4 at 120 bpm: six beats of 0.5 s */
    CHECK(pre3.n == 6 && near(roll3, 3.0));
    CHECK(pre3.items[0].msg.b[1] == 76 && pre3.items[1].msg.b[1] == 77 && pre3.items[2].msg.b[1] == 77 && pre3.items[3].msg.b[1] == 76);
    schedule_free(&pre3);
    CHECK(schedule_add_precount(&pre3, &sg, bar3, 1, NULL, &roll3));      /* one bar of 6/8: six eighths of 0.25 s */
    CHECK(pre3.n == 6 && near(roll3, 1.5) && pre3.items[0].msg.b[1] == 76 && pre3.items[3].msg.b[1] == 77);
    schedule_free(&pre3);
    song_free(&sg);

    /* merging clicks into a schedule keeps it time-ordered */
    Song both = make_song(120.0);
    CHECK(schedule_build(&both, 0, &sc) && schedule_add_clicks(&sc, &both, 0, 1920, NULL));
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

/* GitHub's macOS runners are shared virtual machines that can hold even a real-time thread for milliseconds (p99 1.7 ms and a worst of 3.4 ms measured there, against 0.007 and 0.035
 * on a real Mac), so there the bars on lateness only catch a dispatcher that is badly wrong. Everywhere else, CI included, they are tight. */
static int shared_runner(void) {
#ifdef __APPLE__
    return getenv("CI") != NULL;                              /* (GitHub Actions sets it) */
#else
    return 0;
#endif
}

static void test_jitter(void) {
    /* 600 events on a 1 ms grid. The spread matters, not the constant offset. */
    Schedule sc = {0};
    sc.items = malloc(COUNT * sizeof *sc.items);
    sc.n = sc.cap = COUNT;
    for (int i = 0; i < COUNT; i++) sc.items[i] = (Timed){i * 0.001, {0, 3, {0x90, 60, 100}}, i, -1, 0};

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
     * The bars would catch losing the priority: ordinary-priority threads measured
     * p99 0.2-7 ms here. */
    CHECK(p99 < (shared_runner() ? 0.005 : 0.0005));
    CHECK(max < (shared_runner() ? 0.020 : 0.005));
    CHECK(median > -0.001);    /* never meaningfully early */
}

static int g_sent;
static void count_sink(void *ud, const uint8_t *msg, int len) { (void)ud; (void)msg; (void)len; g_sent++; }

static void test_stop(void) {
    /* a far-future event must be cancellable quickly, and must not be sent */
    Schedule sc = {0};
    sc.items = malloc(sizeof *sc.items);
    sc.n = sc.cap = 1;
    sc.items[0] = (Timed){5.0, {0, 3, {0x90, 60, 100}}, 0, -1, 0};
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
    again.items[0] = (Timed){0.0, {0, 3, {0x90, 60, 100}}, 0, -1, 0};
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
    CHECK(schedule_add_precount(&pre, &s, 0, 2, NULL, &pre_roll));
    CHECK(pre.n == 8 && near(pre_roll, 4.0));
    CHECK(near(pre.items[0].seconds, -4.0) && near(pre.items[7].seconds, -0.5));
    CHECK(pre.items[0].msg.b[1] == 76 && pre.items[1].msg.b[1] == 77 && pre.items[4].msg.b[1] == 76);
    CHECK(pre.items[0].msg.b[0] == 0x99);
    schedule_shift(&pre, pre_roll);
    CHECK(near(pre.items[0].seconds, 0.0) && near(pre.items[7].seconds, 3.5));
    schedule_free(&pre);
    CHECK(schedule_add_precount(&pre, &s, 0, 0, NULL, &pre_roll) && pre.n == 0 && pre_roll == 0.0);
    song_free(&s);

    /* the count-in follows the tempo in force at the start tick */
    Song fast = make_song(240.0);
    CHECK(schedule_add_precount(&pre, &fast, 0, 1, NULL, &pre_roll) && near(pre_roll, 1.0));
    schedule_free(&pre);
    song_add_tempo(&fast, 960, 60.0);
    CHECK(near(song_bpm_at(&fast, 0), 240.0) && near(song_bpm_at(&fast, 959), 240.0) && near(song_bpm_at(&fast, 960), 60.0));
    CHECK(schedule_add_precount(&pre, &fast, 960, 1, NULL, &pre_roll) && near(pre_roll, 4.0));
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
    for (int i = 0; i < n; i++) sc.items[i] = (Timed){seconds[i], {0, 3, {0x90, pitches[i], 100}}, i, -1, 0};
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
    int passes = (int)((clock_now() - origin - 0.1) / 0.1) + 1;   /* 4, or more if the sleep ran long */
    CHECK(n >= 2 + 2 * 3 && n <= 2 + 2 * passes);          /* first pass once, then the loop's passes of two */
    CHECK(g_what[0] == 1 && g_what[1] == 2);               /* the first pass is not repeated */
    for (int i = 2; i + 1 < n; i += 2) CHECK(g_what[i] == 10 && g_what[i + 1] == 11);
    /* each pass starts on the grid origin + 0.1 + k*0.1, not later and later */
    double worst = 0;
    for (int k = 0; 2 + 2 * k < n; k++) {
        double want = origin + 0.1 + 0.1 * k;
        double err = fabs(g_when[2 + 2 * k] - want);
        if (err > worst) worst = err;
    }
    CHECK(worst < (shared_runner() ? 0.020 : 0.005));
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

/* -- chase events ------------------------------------------------------------------------ */

static void test_chase(void) {
    Song s;
    song_init(&s, 480);
    s.tempos[0].bpm = 120.0;                                  /* 480 ticks = 0.5 s */
    Track *a = song_add_track(&s, "a", 0), *b = song_add_track(&s, "b", 1);
    Part *p = track_add_part(a, 0, 8000, "p");
    part_add_event(p, (Event){0, 3, {0xB0, 0, 5}});           /* bank select, then program change, on channel 1 */
    part_add_event(p, (Event){0, 2, {0xC0, 11, 0}});
    part_add_event(p, (Event){100, 3, {0xB0, 7, 100}});       /* volume: set, then changed */
    part_add_event(p, (Event){900, 3, {0xB0, 7, 64}});
    part_add_event(p, (Event){200, 3, {0xB0, 64, 127}});      /* sustain down */
    part_add_event(p, (Event){300, 3, {0xE0, 0, 70}});        /* pitch bend, twice */
    part_add_event(p, (Event){950, 3, {0xE0, 1, 72}});
    part_add_event(p, (Event){400, 2, {0xD0, 33, 0}});        /* channel pressure */
    part_add_event(p, (Event){500, 3, {0xA0, 60, 50}});       /* poly pressure: never chased */
    part_add_event(p, (Event){600, 3, {0xB0, 123, 0}});       /* all notes off: channel mode, never chased */
    part_add_event(p, (Event){1500, 3, {0xB0, 10, 20}});      /* after the start: not chased, just played */
    part_add_note(p, (Note){100, 2000, 60, 90, 0});           /* a note sounding at the start: not chased */
    Part *q = track_add_part(b, 0, 8000, "q");
    part_add_event(q, (Event){50, 3, {0xB1, 7, 90}});         /* the other track, channel 2 */
    part_add_event(q, (Event){1000, 3, {0xB1, 7, 91}});       /* a later value than anything on track a, but only for channel 2 */

    Schedule sc;
    CHECK(schedule_build_range(&s, 0, -1, &sc));
    int chased = 0;
    for (int i = 0; i < sc.n; i++) if (sc.items[i].seconds == 0.0 && (sc.items[i].msg.b[0] & 0xF0) != 0x90) chased++;
    schedule_free(&sc);                                       /* from the very start there is nothing to chase */
    CHECK(chased <= 2);                                       /* (the two events that really sit at tick 0) */

    CHECK(schedule_build_range(&s, 1000, -1, &sc));
    /* the latest of each kind before tick 1000, in the order they happened, all at time zero */
    int n0 = 7;                                               /* bank select, program, volume, sustain, bend, pressure, channel 2 volume */
    CHECK(sc.n > n0 && sc.items[n0].msg.b[0] == 0xB1 && sc.items[n0].msg.b[2] == 91 && sc.items[n0].seconds == 0.0);   /* then the song: its own event at tick 1000 */
    const Timed *t = sc.items;
    CHECK(t[0].msg.b[0] == 0xB0 && t[0].msg.b[1] == 0 && t[0].msg.b[2] == 5);       /* bank select first ... */
    CHECK(t[1].msg.b[0] == 0xC0 && t[1].msg.b[1] == 11);                               /* ... then its program change */
    int vol0 = -1, sustain = 0, bend = -1, pressure = -1, vol1 = -1, mode = 0, poly = 0;
    for (int i = 0; i < n0; i++) {
        const Event *e = &t[i].msg;
        if (e->b[0] == 0xB0 && e->b[1] == 7) vol0 = e->b[2];
        if (e->b[0] == 0xB0 && e->b[1] == 64) sustain = e->b[2];
        if (e->b[0] == 0xE0) bend = e->b[2];
        if (e->b[0] == 0xD0) pressure = e->b[1];
        if (e->b[0] == 0xB1 && e->b[1] == 7) vol1 = e->b[2];
        if (e->b[0] == 0xB0 && e->b[1] == 123) mode = 1;
        if ((e->b[0] & 0xF0) == 0xA0) poly = 1;
    }
    CHECK(vol0 == 64 && sustain == 127 && bend == 72 && pressure == 33 && vol1 == 90);   /* the latest before tick 1000 */
    CHECK(!mode && !poly);
    CHECK(t[0].track == 0 && t[n0 - 1].track >= 0);                                    /* tagged with the track they came from */
    for (int i = 0; i < n0; i++) CHECK(t[i].msg.tick == 1000);
    int note_on_chased = 0;
    for (int i = 0; i < n0; i++) if ((t[i].msg.b[0] & 0xF0) == 0x90) note_on_chased = 1;
    CHECK(!note_on_chased);                                   /* a held note is not restarted */
    schedule_free(&sc);

    /* a range that starts mid-song chases too, so does each loop pass; with start at 1: nothing came before */
    CHECK(schedule_build_range(&s, 1000, 3000, &sc));
    CHECK(sc.n > 0 && sc.items[0].seconds == 0.0);
    schedule_free(&sc);
    CHECK(schedule_build_range(&s, 1, -1, &sc));
    int first_is_chase = sc.items[0].msg.b[0] == 0xB0 && sc.items[0].msg.b[1] == 0 && sc.items[0].seconds == 0.0;
    CHECK(first_is_chase);                                    /* the bank select at tick 0 is "before" tick 1 */
    schedule_free(&sc);

    /* chase follows the tempo map: item times are measured from the start */
    song_add_tempo(&s, 500, 60.0);
    CHECK(schedule_build_range(&s, 1000, -1, &sc));
    CHECK(near(sc.items[0].seconds, 0.0));
    schedule_free(&sc);
    song_free(&s);

    /* nothing to chase in a song without such messages */
    Song plain = make_song(120.0);
    CHECK(schedule_build_range(&plain, 480, -1, &sc) && sc.n == 2);
    schedule_free(&sc);
    song_free(&plain);
}

static void test_tags_and_solo(void) {
    Song s;
    song_init(&s, 480);
    Track *a = song_add_track(&s, "a", 0), *b = song_add_track(&s, "b", 1), *c = song_add_track(&s, "c", 2);
    part_add_note(track_add_part(a, 0, 960, "p"), (Note){0, 100, 60, 90, 0});
    part_add_note(track_add_part(b, 0, 960, "p"), (Note){0, 100, 64, 90, 1});
    part_add_note(track_add_part(c, 0, 960, "p"), (Note){0, 100, 67, 90, 2});
    Schedule sc;
    CHECK(schedule_build_range(&s, 0, -1, &sc) && sc.n == 6);
    int per_track[3] = {0, 0, 0};
    for (int i = 0; i < sc.n; i++) per_track[sc.items[i].track]++;
    CHECK(per_track[0] == 2 && per_track[1] == 2 && per_track[2] == 2);                 /* each message knows its track */
    s.tracks[1].mute = 1;                                    /* a muted track is still in the schedule: the dispatcher silences it */
    schedule_free(&sc);
    CHECK(schedule_build_range(&s, 0, -1, &sc) && sc.n == 6);
    schedule_free(&sc);
    CHECK(track_audible(&s, 0) && !track_audible(&s, 1) && track_audible(&s, 2));
    s.tracks[2].solo = 1;                                    /* solo: only the soloed one sounds */
    CHECK(!track_audible(&s, 0) && !track_audible(&s, 1) && track_audible(&s, 2));
    s.tracks[1].solo = 1;                                    /* a muted track stays silent even when soloed */
    CHECK(!track_audible(&s, 1) && track_audible(&s, 2));
    s.tracks[2].mute = 1;
    CHECK(!track_audible(&s, 1) && !track_audible(&s, 2) && !track_audible(&s, 0));
    CHECK(!track_audible(&s, -1) && !track_audible(&s, 3));
    Event *ev;
    int n;
    CHECK(song_events_absolute(&s, &ev, &n) && n == 0);       /* the audible-only list agrees */
    free(ev);
    s.tracks[2].mute = 0;
    CHECK(song_events_absolute(&s, &ev, &n) && n == 2 && ev[0].b[1] == 67);
    free(ev);
    TaggedEvent *tev;
    CHECK(song_events_tagged(&s, 1, &tev, &n) && n == 2 && tev[0].track == 2);
    free(tev);
    CHECK(song_events_tagged(&s, 0, &tev, &n) && n == 6);
    free(tev);
    song_free(&s);
}

/* -- silencing tracks while playing ----------------------------------------------------------- */

#define MLOG 64
static double m_when[MLOG];
static uint8_t m_msg[MLOG][3];
static int m_n;
static void mlog_sink(void *ud, const uint8_t *msg, int len) {
    (void)ud;
    if (m_n < MLOG && len == 3) { m_when[m_n] = clock_now(); memcpy(m_msg[m_n], msg, 3); m_n++; }
}
static Schedule timed_events(const double *secs, const uint8_t (*msgs)[3], const int *tracks, int n) {
    Schedule sc = {0};
    sc.items = malloc((size_t)n * sizeof *sc.items);
    sc.n = sc.cap = n;
    for (int i = 0; i < n; i++) sc.items[i] = (Timed){secs[i], {0, 3, {msgs[i][0], msgs[i][1], msgs[i][2]}}, i, tracks[i], 0};
    return sc;
}
static int count_msg(int status, int data1) {
    int c = 0;
    for (int i = 0; i < m_n; i++) if (m_msg[i][0] == status && m_msg[i][1] == data1) c++;
    return c;
}

static int wait_count(int status, int data1, int at_least, double timeout) {
    double deadline = clock_now() + timeout;
    while (count_msg(status, data1) < at_least) {
        if (clock_now() >= deadline) return 0;
        sleep_ms(1);
    }
    return 1;
}

static void test_live_mute(void) {
    /* track 0 plays 60 (0.00-0.30 s) and 62 (0.35-0.40 s); track 1 plays 70 (0.05-0.40 s); a click at 0.38 s (no track) */
    double secs[] = {0.00, 0.05, 0.30, 0.35, 0.38, 0.40, 0.40};
    uint8_t msgs[][3] = {{0x90, 60, 100}, {0x90, 70, 100}, {0x80, 60, 0}, {0x90, 62, 100}, {0x99, 76, 100}, {0x80, 62, 0}, {0x80, 70, 0}};
    int tracks[] = {0, 1, 0, 0, -1, 0, 1};
    Dispatcher d;
    dispatcher_init(&d, mlog_sink, NULL);

    /* with no mutes prepared, everything plays */
    m_n = 0;
    Schedule sc = timed_events(secs, (const uint8_t (*)[3])msgs, tracks, 7);
    CHECK(dispatcher_start(&d, &sc, clock_now() + 0.01));
    dispatcher_join(&d);
    CHECK(m_n == 7);

    /* a track silenced from the start never sounds; the click is not a track and always does */
    dispatcher_prepare_mutes(&d, (uint8_t[]){0, 1}, 2);
    CHECK(dispatcher_is_muted(&d, 1) && !dispatcher_is_muted(&d, 0));
    m_n = 0;
    sc = timed_events(secs, (const uint8_t (*)[3])msgs, tracks, 7);
    CHECK(dispatcher_start(&d, &sc, clock_now() + 0.01));
    dispatcher_join(&d);
    CHECK(count_msg(0x90, 70) == 0 && count_msg(0x80, 70) == 0);   /* nothing from track 1, no stray off either */
    CHECK(count_msg(0x90, 60) == 1 && count_msg(0x80, 60) == 1 && count_msg(0x99, 76) == 1);
    CHECK(m_n == 5);

    /* silencing a track in mid-note releases the note at once; its later events are skipped; restoring it plays on.
     * The same events with wider gaps for the live changes: 60 ends at 0.30 s, 62 starts at 0.80 s and ends at 0.90 s. */
    double live_secs[] = {0.00, 0.05, 0.30, 0.80, 0.84, 0.90, 0.90};
    dispatcher_prepare_mutes(&d, (uint8_t[]){0, 0}, 2);
    m_n = 0;
    sc = timed_events(live_secs, (const uint8_t (*)[3])msgs, tracks, 7);
    double origin = clock_now() + 0.01;
    CHECK(dispatcher_start(&d, &sc, origin));
    CHECK(wait_count(0x90, 70, 1, 2.0));                      /* 70 is sounding (since 0.05 s); 60 too */
    CHECK(count_msg(0x90, 70) == 1 && count_msg(0x80, 70) == 0);
    double before = clock_now();
    dispatcher_set_mute(&d, 1, 1);
    CHECK(wait_count(0x80, 70, 1, 2.0));                      /* released well before its scheduled end at 0.90 s */
    int released_at = -1;
    for (int i = 0; i < m_n; i++) if (m_msg[i][0] == 0x80 && m_msg[i][1] == 70) released_at = i;
    CHECK(released_at >= 0 && m_when[released_at] >= before && m_when[released_at] - before < 0.15 && m_when[released_at] < origin + 0.85);
    CHECK(wait_count(0x80, 60, 1, 2.0));
    dispatcher_set_mute(&d, 0, 1);                           /* track 0's note 60 ended at 0.30; 62 is yet to come: silenced */
    dispatcher_join(&d);
    CHECK(count_msg(0x80, 70) == 1);                         /* the scheduled off at 0.90 s did not repeat it */
    CHECK(count_msg(0x90, 62) == 0 && count_msg(0x80, 62) == 0);
    CHECK(count_msg(0x99, 76) == 1);

    /* restoring a track lets its next events through, but it does not re-trigger what it already skipped */
    dispatcher_prepare_mutes(&d, (uint8_t[]){1, 0}, 2);
    m_n = 0;
    sc = timed_events(live_secs, (const uint8_t (*)[3])msgs, tracks, 7);
    CHECK(dispatcher_start(&d, &sc, clock_now() + 0.01));
    CHECK(wait_count(0x90, 70, 1, 2.0));
    dispatcher_set_mute(&d, 0, 0);                           /* 60 (0.00) was skipped, so its off at 0.30 is too */
    dispatcher_join(&d);
    CHECK(count_msg(0x90, 60) == 0 && count_msg(0x80, 60) == 0);
    CHECK(count_msg(0x90, 62) == 1 && count_msg(0x80, 62) == 1);
    CHECK(count_msg(0x90, 70) == 1 && count_msg(0x80, 70) == 1);

    /* out-of-range tracks and calls with nothing prepared are harmless */
    dispatcher_set_mute(&d, 99, 1);
    dispatcher_set_mute(&d, -1, 1);
    CHECK(!dispatcher_is_muted(&d, 99) && !dispatcher_is_muted(&d, -1));
    dispatcher_prepare_mutes(&d, NULL, 0);
    dispatcher_set_mute(&d, 0, 1);
    CHECK(!dispatcher_is_muted(&d, 0));
    m_n = 0;
    sc = timed_events(secs, (const uint8_t (*)[3])msgs, tracks, 7);
    CHECK(dispatcher_start(&d, &sc, clock_now() + 0.01));
    dispatcher_join(&d);
    CHECK(m_n == 7);
    dispatcher_destroy(&d);
}

/* -- the click: MIDI, beep or both ------------------------------------------------------------------------ */

static int g_clicks_midi, g_clicks_beep;
static void click_midi_sink(void *ud, const uint8_t *msg, int len) { (void)ud; (void)msg; (void)len; g_clicks_midi++; }
static void click_beep_sink(void *ud, const uint8_t *msg, int len) { (void)ud; (void)msg; (void)len; g_clicks_beep++; }

static uint8_t g_midi_msg[8][3], g_beep_msg[8][3];
static int g_midi_n, g_beep_n;
static void midi_copy_sink(void *ud, const uint8_t *msg, int len) {
    (void)ud;
    if (g_midi_n < 8 && len == 3) memcpy(g_midi_msg[g_midi_n++], msg, 3);
}
static void beep_copy_sink(void *ud, const uint8_t *msg, int len) {
    (void)ud;
    if (g_beep_n < 8 && len == 3) memcpy(g_beep_msg[g_beep_n++], msg, 3);
}

/* -- the Metronome setting ----------------------------------------------------------------------------------------- */

static void test_click_settings(void) {
    ClickSettings def;
    click_settings_init(&def);
    CHECK(def.channel == 9 && def.accent_note == 76 && def.accent_velocity == 112);
    CHECK(def.note == 77 && def.velocity == 72);                   /* Cubase's own: channel 10, 76 / 77, 112 / 72 */

    Song s;
    song_init(&s, 480);
    s.tempos[0].bpm = 120.0;
    ClickSettings c = {0, 60, 100, 62, 40};                        /* channel 1, its own notes and velocities */
    Schedule sc = {0};
    CHECK(schedule_add_clicks(&sc, &s, 0, 1920 * 2, &c));
    CHECK(sc.n == 8);
    CHECK(sc.items[0].msg.b[0] == 0x90 && sc.items[0].msg.b[1] == 60 && sc.items[0].msg.b[2] == 100);
    CHECK(sc.items[0].accent && !sc.items[1].accent && sc.items[4].accent);   /* the bar's first beat is still the accent */
    CHECK(sc.items[1].msg.b[0] == 0x90 && sc.items[1].msg.b[1] == 62 && sc.items[1].msg.b[2] == 40);
    schedule_free(&sc);

    /* the count-in uses the same setting */
    double pre_roll = 0;
    CHECK(schedule_add_precount(&sc, &s, 0, 1, &c, &pre_roll));
    CHECK(sc.n == 4 && near(pre_roll, 2.0));
    CHECK(sc.items[0].msg.b[1] == 60 && sc.items[0].msg.b[2] == 100 && sc.items[0].accent);
    CHECK(sc.items[1].msg.b[1] == 62 && sc.items[1].msg.b[2] == 40 && !sc.items[1].accent);
    schedule_free(&sc);
    song_free(&s);
}

static void test_click_routing(void) {
    /* eight clicks (no track) and two notes of track 0, 20 ms apart */
    double secs[10];
    uint8_t msgs[10][3];
    int tracks[10];
    for (int i = 0; i < 8; i++) { secs[i] = i * 0.02; msgs[i][0] = 0x99; msgs[i][1] = i % 4 ? 77 : 76; msgs[i][2] = 100; tracks[i] = -1; }
    secs[8] = 0.0; msgs[8][0] = 0x90; msgs[8][1] = 60; msgs[8][2] = 100; tracks[8] = 0;
    secs[9] = 0.15; msgs[9][0] = 0x80; msgs[9][1] = 60; msgs[9][2] = 0; tracks[9] = 0;

    Dispatcher d;
    dispatcher_init(&d, click_midi_sink, NULL);
    dispatcher_set_click(&d, click_beep_sink, NULL);
    struct { int midi, beep, want_midi, want_beep; } cases[] = {
        {1, 0, 8 + 2, 0},            /* the default: everything to MIDI, nothing to the beep */
        {0, 1, 2, 8},                /* beep only: the notes still go to MIDI */
        {1, 1, 8 + 2, 8},            /* both */
        {0, 0, 2, 0}};               /* neither: the click is silent, the music is not */
    for (int c = 0; c < 4; c++) {
        dispatcher_set_click_mode(&d, cases[c].midi, cases[c].beep);
        g_clicks_midi = g_clicks_beep = 0;
        Schedule sc = timed_events(secs, (const uint8_t (*)[3])msgs, tracks, 10);
        CHECK(dispatcher_start(&d, &sc, clock_now() + 0.01));
        sleep_ms(260);
        dispatcher_join(&d);
        CHECK(g_clicks_midi == cases[c].want_midi && g_clicks_beep == cases[c].want_beep);
    }

    /* the mode can change while it plays: after two clicks the rest go to the beep. Wider apart so a loaded machine
     * still gives the test thread time to make the change before the last clicks. */
    double live_secs[10];
    for (int i = 0; i < 8; i++) live_secs[i] = i * 0.15;
    live_secs[8] = 0.0;
    live_secs[9] = 1.12;
    dispatcher_set_click_mode(&d, 1, 0);
    g_clicks_midi = g_clicks_beep = 0;
    Schedule sc = timed_events(live_secs, (const uint8_t (*)[3])msgs, tracks, 10);
    CHECK(dispatcher_start(&d, &sc, clock_now() + 0.01));
    double deadline = clock_now() + 2.0;
    while (g_clicks_midi < 2 && clock_now() < deadline) sleep_ms(1);
    CHECK(g_clicks_midi >= 2);                                     /* clicks at 0 and 0.15 s have gone to MIDI */
    dispatcher_set_click_mode(&d, 0, 1);
    dispatcher_join(&d);
    CHECK(g_clicks_beep >= 2 && g_clicks_beep <= 6 && g_clicks_midi >= 2 + 2 && g_clicks_midi + g_clicks_beep == 8 + 2);

    /* a mute does not silence the click (it has no track), and no beep sink set means nothing is lost or crashes */
    dispatcher_prepare_mutes(&d, (uint8_t[]){1}, 1);
    dispatcher_set_click_mode(&d, 1, 1);
    g_clicks_midi = g_clicks_beep = 0;
    sc = timed_events(secs, (const uint8_t (*)[3])msgs, tracks, 10);
    CHECK(dispatcher_start(&d, &sc, clock_now() + 0.01));
    sleep_ms(260);
    dispatcher_join(&d);
    CHECK(g_clicks_midi == 8 && g_clicks_beep == 8);               /* track 0's notes are muted; the clicks are not */
    dispatcher_destroy(&d);

    /* the beep hears a canonical accent / normal click, whatever notes and channel the MIDI click was given */
    Dispatcher canon;
    dispatcher_init(&canon, midi_copy_sink, NULL);
    dispatcher_set_click(&canon, beep_copy_sink, NULL);
    dispatcher_set_click_mode(&canon, 1, 1);
    g_midi_n = g_beep_n = 0;
    Schedule custom = {0};
    custom.items = malloc(2 * sizeof *custom.items);
    custom.n = custom.cap = 2;
    custom.items[0] = (Timed){0.0, {0, 3, {0x92, 60, 90}}, 0, -1, 1};
    custom.items[1] = (Timed){0.04, {0, 3, {0x92, 62, 50}}, 1, -1, 0};
    CHECK(dispatcher_start(&canon, &custom, clock_now() + 0.01));
    sleep_ms(120);
    dispatcher_join(&canon);
    CHECK(g_midi_n == 2 && g_midi_msg[0][0] == 0x92 && g_midi_msg[0][1] == 60 && g_midi_msg[1][1] == 62);
    CHECK(g_beep_n == 2 && g_beep_msg[0][0] == 0x99 && g_beep_msg[0][1] == 76);
    CHECK(g_beep_msg[1][0] == 0x99 && g_beep_msg[1][1] == 77);     /* the beep's own accent and normal notes */
    dispatcher_destroy(&canon);

    Dispatcher bare;
    dispatcher_init(&bare, click_midi_sink, NULL);
    dispatcher_set_click_mode(&bare, 0, 1);                         /* beep asked for, but no sink was ever set */
    g_clicks_midi = 0;
    sc = timed_events(secs, (const uint8_t (*)[3])msgs, tracks, 10);
    CHECK(dispatcher_start(&bare, &sc, clock_now() + 0.01));
    sleep_ms(260);
    dispatcher_join(&bare);
    CHECK(g_clicks_midi == 2);
    dispatcher_destroy(&bare);
}

/* Per-track routes: a track with its own sink plays there and not to the default one; the click and the other tracks stay on the default. */
static int r_n[3];
static uint8_t r_msg[3][64][3];
static void route_sink(void *ud, const uint8_t *msg, int len) {
    int which = (int)(intptr_t)ud;
    if (len == 3 && r_n[which] < 64) { memcpy(r_msg[which][r_n[which]], msg, 3); r_n[which]++; }
}

static void test_routes(void) {
    double secs[] = {0.00, 0.05, 0.30, 0.35, 0.38, 0.40, 0.40};
    uint8_t msgs[][3] = {{0x90, 60, 100}, {0x90, 70, 100}, {0x80, 60, 0}, {0x90, 62, 100}, {0x99, 76, 100}, {0x80, 62, 0}, {0x80, 70, 0}};
    int tracks[] = {0, 1, 0, 0, -1, 0, 1};
    Dispatcher d;
    dispatcher_init(&d, route_sink, (void *)(intptr_t)0);
    SinkRoute routes[2] = {{NULL, NULL}, {route_sink, (void *)(intptr_t)1}};       /* track 0: the default; track 1: its own */
    dispatcher_prepare_mutes(&d, (uint8_t[]){0, 0}, 2);
    dispatcher_prepare_routes(&d, routes, 2);
    memset(r_n, 0, sizeof r_n);
    Schedule sc = timed_events(secs, (const uint8_t (*)[3])msgs, tracks, 7);
    CHECK(dispatcher_start(&d, &sc, clock_now() + 0.01));
    sleep_ms(520);
    dispatcher_join(&d);
    CHECK(r_n[1] == 2 && r_msg[1][0][0] == 0x90 && r_msg[1][0][1] == 70 && r_msg[1][1][0] == 0x80);     /* track 1's note, at its port */
    CHECK(r_n[0] == 5);                                                              /* track 0's four and the click, at the default */
    for (int i = 0; i < r_n[0]; i++) CHECK(r_msg[0][i][1] != 70);
    CHECK(r_n[2] == 0);

    /* silencing the routed track in mid-note releases the note at its own port, not the default one */
    dispatcher_prepare_mutes(&d, (uint8_t[]){0, 0}, 2);
    memset(r_n, 0, sizeof r_n);
    sc = timed_events(secs, (const uint8_t (*)[3])msgs, tracks, 7);
    CHECK(dispatcher_start(&d, &sc, clock_now() + 0.01));
    sleep_ms(120);
    dispatcher_set_mute(&d, 1, 1);
    sleep_ms(450);
    dispatcher_join(&d);
    CHECK(r_n[1] == 2 && r_msg[1][1][0] == 0x80 && r_msg[1][1][1] == 70);
    for (int i = 0; i < r_n[0]; i++) CHECK(r_msg[0][i][1] != 70);

    /* routes beyond what is prepared, and none at all, mean the default */
    dispatcher_prepare_routes(&d, NULL, 0);
    dispatcher_prepare_mutes(&d, (uint8_t[]){0, 0}, 2);
    memset(r_n, 0, sizeof r_n);
    sc = timed_events(secs, (const uint8_t (*)[3])msgs, tracks, 7);
    CHECK(dispatcher_start(&d, &sc, clock_now() + 0.01));
    sleep_ms(520);
    dispatcher_join(&d);
    CHECK(r_n[0] == 7 && r_n[1] == 0);
    dispatcher_destroy(&d);
}

/* Per-track delays: a track's messages are held back by its own number of seconds, in order, the click by its own, and what a muted track
 * had waiting is dropped, not sent late. */
static void test_delays(void) {
    double secs[] = {0.00, 0.05, 0.30, 0.35, 0.38, 0.40, 0.40};
    uint8_t msgs[][3] = {{0x90, 60, 100}, {0x90, 70, 100}, {0x80, 60, 0}, {0x90, 62, 100}, {0x99, 76, 100}, {0x80, 62, 0}, {0x80, 70, 0}};
    int tracks[] = {0, 1, 0, 0, -1, 0, 1};
    Dispatcher d;
    dispatcher_init(&d, mlog_sink, NULL);
    dispatcher_prepare_mutes(&d, (uint8_t[]){0, 0}, 2);
    dispatcher_prepare_delays(&d, (double[]){0.10, 0.0}, 2, 0.20);          /* track 0 100 ms, track 1 none, the click 200 ms */
    m_n = 0;
    Schedule sc = timed_events(secs, (const uint8_t (*)[3])msgs, tracks, 7);
    double origin = clock_now() + 0.01;
    CHECK(dispatcher_start(&d, &sc, origin));
    sleep_ms(900);
    dispatcher_join(&d);
    CHECK(m_n == 7);                                                         /* nothing lost at the end: what was held is sent before it is done */
    for (int i = 0; i < m_n; i++) {
        double due = m_msg[i][1] == 70 ? (m_msg[i][0] == 0x90 ? 0.05 : 0.40) : 0;
        (void)due;
    }
    int at60 = -1, at70 = -1, atclick = -1, at62on = -1, at60off = -1;
    for (int i = 0; i < m_n; i++) {
        if (m_msg[i][0] == 0x90 && m_msg[i][1] == 60) at60 = i;
        if (m_msg[i][0] == 0x90 && m_msg[i][1] == 70) at70 = i;
        if (m_msg[i][0] == 0x99) atclick = i;
        if (m_msg[i][0] == 0x90 && m_msg[i][1] == 62) at62on = i;
        if (m_msg[i][0] == 0x80 && m_msg[i][1] == 60) at60off = i;
    }
    CHECK(m_when[at60] - origin > 0.08 && m_when[at60] - origin < 0.16);          /* track 0: 0.00 + 0.10 */
    CHECK(m_when[at70] - origin > 0.03 && m_when[at70] - origin < 0.09);          /* track 1: on time, 0.05 */
    CHECK(m_when[atclick] - origin > 0.53 && m_when[atclick] - origin < 0.65);    /* the click: 0.38 + 0.20 */
    CHECK(at60 < at60off && at60off < at62on + 1);                                /* one track's messages stay in order */
    CHECK(m_when[at60off] - origin > 0.37 && m_when[at62on] - origin > 0.43);

    /* a track silenced while it has messages waiting: they are dropped, and its note ends */
    dispatcher_prepare_mutes(&d, (uint8_t[]){0, 0}, 2);
    dispatcher_prepare_delays(&d, (double[]){0.0, 0.30}, 2, 0);
    m_n = 0;
    sc = timed_events(secs, (const uint8_t (*)[3])msgs, tracks, 7);
    CHECK(dispatcher_start(&d, &sc, clock_now() + 0.01));
    sleep_ms(150);                                                           /* 70's note-on (due at 0.05, held until 0.35) is waiting */
    dispatcher_set_mute(&d, 1, 1);
    sleep_ms(700);
    dispatcher_join(&d);
    CHECK(count_msg(0x90, 70) == 0);                                         /* never sounded: dropped */
    CHECK(count_msg(0x80, 70) <= 1);                                         /* (a note-off for a note whose start was waiting is harmless) */

    /* stopping drops what is waiting rather than sending it late */
    dispatcher_prepare_mutes(&d, (uint8_t[]){0, 0}, 2);
    dispatcher_prepare_delays(&d, (double[]){0.5, 0.5}, 2, 0);
    m_n = 0;
    sc = timed_events(secs, (const uint8_t (*)[3])msgs, tracks, 7);
    CHECK(dispatcher_start(&d, &sc, clock_now() + 0.01));
    sleep_ms(200);
    dispatcher_stop(&d);
    dispatcher_join(&d);
    int before = m_n;
    sleep_ms(500);
    CHECK(m_n == before && count_msg(0x90, 60) == 0);
    dispatcher_destroy(&d);
}

static int a_n[2];
static void any_sink(void *ud, const uint8_t *msg, int len) { (void)msg; (void)len; a_n[(int)(intptr_t)ud]++; }

/* MIDI clock: 24 a quarter note through the tempo map, with Start, or Song Position and Continue when it starts partway. */
static void test_clock(void) {
    Song s;
    song_init(&s, 480);
    s.tempos[0].bpm = 120.0;
    Schedule sc = {0};
    CHECK(schedule_add_clock(&sc, &s, 0, 1920, 1));                       /* one bar */
    CHECK(sc.n == 1 + 96);
    CHECK(sc.items[0].msg.len == 1 && sc.items[0].msg.b[0] == 0xFA && near(sc.items[0].seconds, 0.0) && sc.items[0].track == CLOCK_TRACK);
    int clocks = 0;
    for (int i = 1; i < sc.n; i++) { if (sc.items[i].msg.b[0] == 0xF8 && sc.items[i].msg.len == 1 && sc.items[i].track == CLOCK_TRACK) clocks++; }
    CHECK(clocks == 96);
    CHECK(fabs(sc.items[1].seconds - 0.0) < 1e-9 && fabs(sc.items[2].seconds - 0.5 / 24) < 1e-9 && fabs(sc.items[96].seconds - 95 * 0.5 / 24) < 1e-9);
    schedule_free(&sc);

    /* from partway: Song Position (in sixteenths: 960 ticks = 8) and Continue, then the clock from the next pulse on */
    CHECK(schedule_add_clock(&sc, &s, 960, 1920, 1));
    CHECK(sc.items[0].msg.b[0] == 0xF2 && sc.items[0].msg.len == 3 && sc.items[0].msg.b[1] == 8 && sc.items[0].msg.b[2] == 0);
    CHECK(sc.items[1].msg.b[0] == 0xFB && sc.items[2].msg.b[0] == 0xF8 && near(sc.items[2].seconds, 0.0));
    CHECK(sc.n == 2 + 48);
    schedule_free(&sc);
    CHECK(schedule_add_clock(&sc, &s, 10, 100, 0));                      /* between two pulses: the next one is 10 ticks on; and no start message */
    CHECK(sc.items[0].msg.b[0] == 0xF8 && fabs(sc.items[0].seconds - (20 - 10) * 0.5 / 480) < 1e-9);
    schedule_free(&sc);
    CHECK(schedule_add_clock(&sc, &s, 0, 0, 0) && sc.n == 0);

    /* a slower tempo from the second beat stretches the pulses */
    CHECK(song_add_tempo(&s, 480, 60.0));
    CHECK(schedule_add_clock(&sc, &s, 0, 960, 0));
    CHECK(sc.n == 48 && fabs(sc.items[24].seconds - 0.5) < 1e-9 && fabs(sc.items[25].seconds - (0.5 + 1.0 / 24)) < 1e-9);
    schedule_free(&sc);
    song_free(&s);

    /* the dispatcher sends clock to the default sink, not to a track's route, and a muted track does not silence it */
    Dispatcher d;
    dispatcher_init(&d, any_sink, (void *)(intptr_t)0);
    dispatcher_prepare_mutes(&d, (uint8_t[]){1}, 1);
    SinkRoute routes[1] = {{any_sink, (void *)(intptr_t)1}};
    dispatcher_prepare_routes(&d, routes, 1);
    memset(a_n, 0, sizeof a_n);
    Schedule c = {0};
    c.items = malloc(2 * sizeof *c.items);
    c.n = c.cap = 2;
    c.items[0] = (Timed){0.00, {0, 1, {0xF8, 0, 0}}, 0, CLOCK_TRACK, 0};
    c.items[1] = (Timed){0.02, {0, 1, {0xF8, 0, 0}}, 1, CLOCK_TRACK, 0};
    CHECK(dispatcher_start(&d, &c, clock_now() + 0.01));
    sleep_ms(150);
    dispatcher_join(&d);
    CHECK(a_n[0] == 2 && a_n[1] == 0);
    dispatcher_destroy(&d);
}

/* The notes a song has sounding at a tick, and what a stopped dispatcher says about how far it got and what it still held. */
static void test_sounding_and_progress(void) {
    Song s;
    song_init(&s, 480);
    Track *a = song_add_track(&s, "a", 0), *b = song_add_track(&s, "b", 3);
    part_add_note(track_add_part(a, 0, 4000, "pa"), (Note){0, 480, 60, 100, 0});
    part_add_note(track_add_part(b, 0, 4000, "pb"), (Note){240, 720, 62, 100, 3});
    uint8_t snd[2 * 2048];
    CHECK(schedule_sounding(&s, 300, snd));
    CHECK(snd[0 * 2048 + 0 * 128 + 60] == 1 && snd[1 * 2048 + 3 * 128 + 62] == 1);
    int total = 0;
    for (int i = 0; i < 2 * 2048; i++) total += snd[i];
    CHECK(total == 2);
    CHECK(schedule_sounding(&s, 500, snd) && snd[60] == 0 && snd[2048 + 3 * 128 + 62] == 1);   /* a has ended, b has not */
    CHECK(schedule_sounding(&s, 960, snd) && snd[2048 + 3 * 128 + 62] == 1);                    /* its off is at this very tick, still to be sent from here */
    CHECK(schedule_sounding(&s, 961, snd) && snd[2048 + 3 * 128 + 62] == 0);
    CHECK(schedule_sounding(&s, 0, snd) && snd[60] == 0);                                       /* nothing before the start */

    /* stop a dispatcher partway: progress names the last message sent and the next one waiting; the note it started is still held, and ended on request */
    Schedule sc;
    s.tempos[0].bpm = 30.0;                                               /* tick 240 is a second in: room for a sleep that runs long */
    CHECK(schedule_build(&s, 0, &sc));
    Dispatcher d;
    dispatcher_init(&d, any_sink, (void *)(intptr_t)0);
    dispatcher_prepare_mutes(&d, (uint8_t[]){0, 0}, 2);
    memset(a_n, 0, sizeof a_n);
    double t0 = clock_now();
    CHECK(dispatcher_start(&d, &sc, t0 + 0.01));
    sleep_ms(150);                                                        /* 0.14 s in: the first note (tick 0) is on, the next message is at tick 240 (1 s) */
    dispatcher_suspend(&d);
    int lt, nt;
    double ltm, ntm;
    dispatcher_progress(&d, &lt, &ltm, &nt, &ntm);
    CHECK(lt == 0 && nt == 240 && fabs(ltm - (t0 + 0.01)) < 0.005 && fabs(ntm - (t0 + 0.01 + 1.0)) < 0.005);
    CHECK(dispatcher_held_count(&d, 0, 0, 60) == 1 && dispatcher_held_count(&d, 1, 3, 62) == 0 && dispatcher_held_count(&d, 9, 0, 60) == 0);
    int sent = a_n[0];
    dispatcher_end_held(&d, 0, 0, 60);
    CHECK(a_n[0] == sent + 1 && dispatcher_held_count(&d, 0, 0, 60) == 0);
    dispatcher_end_held(&d, 0, 0, 60);                                    /* nothing held: nothing sent */
    CHECK(a_n[0] == sent + 1);
    dispatcher_destroy(&d);
    song_free(&s);
}

/* A pad (track 0, channel 0) and a kick (track 1) on every beat of two bars; the pad ducks to the kick. */
static Song duck_song(void) {
    Song s;
    song_init(&s, 480);
    Track *pad = song_add_track(&s, "pad", 0);
    Part *pp = track_add_part(pad, 0, 3840, "pad");
    part_add_note(pp, (Note){0, 3840, 60, 100, 0});
    Track *kick = song_add_track(&s, "kick", 9);
    Part *kp = track_add_part(kick, 0, 3840, "kick");
    for (int beat = 0; beat < 8; beat++) part_add_note(kp, (Note){beat * 480, 60, 36, 100, 9});
    pad->duck = (DuckSettings){50, DUCK_TRACK, 0, 1, 0, DUCK_HARD, DUCK_REL_4, 0, 0};
    return s;
}

static int cc7_value_at(const Schedule *sc, int track, double seconds) {         /* the last duck message of the track at or before the time, or -1 */
    int v = -1;
    for (int i = 0; i < sc->n; i++)
        if (sc->items[i].track == track && sc->items[i].msg.b[0] == 0xB0 && sc->items[i].msg.b[1] == 7 && sc->items[i].seconds <= seconds + 1e-9) v = sc->items[i].msg.b[2];
    return v;
}

static void test_duck(void) {
    Song s = duck_song();
    Schedule sc;
    CHECK(schedule_build(&s, 0, &sc));
    schedule_sort(&sc);
    int ccs = 0, wrong_track = 0, first_cc = -1, first_note = -1;
    for (int i = 0; i < sc.n; i++) {
        const Event *e = &sc.items[i].msg;
        if (e->b[0] == 0xB0 && e->b[1] == 7) {
            ccs++;
            if (sc.items[i].track != 0) wrong_track++;
            if (first_cc < 0) first_cc = i;
        }
        if (e->b[0] == 0x90 && sc.items[i].track == 0 && first_note < 0) first_note = i;
    }
    CHECK(ccs > 40 && wrong_track == 0);                                      /* eight dips, each of several points */
    CHECK(first_cc >= 0 && first_note >= 0 && first_cc > first_note && sc.items[first_cc].msg.b[2] == 50);       /* the dip follows the notes of its tick: a kick is not held up by it */
    CHECK(cc7_value_at(&sc, 0, 0.0) == 50 && cc7_value_at(&sc, 0, 0.5) == 50 && cc7_value_at(&sc, 0, 0.49) > 50 && cc7_value_at(&sc, 0, 0.49) <= 100);
    int silent_track = 1;
    for (int i = 0; i < sc.n; i++) if (sc.items[i].track == 1 && sc.items[i].msg.b[0] == 0xB0) silent_track = 0;
    CHECK(silent_track);                                                      /* the kick's track has no duck of its own */
    schedule_free(&sc);

    /* starting inside a dip chases the level it has there, at once */
    CHECK(schedule_build(&s, 120, &sc));
    schedule_sort(&sc);
    int chased = -1;
    for (int i = 0; i < sc.n && sc.items[i].seconds == 0.0; i++)
        if (sc.items[i].track == 0 && sc.items[i].msg.b[0] == 0xB0 && sc.items[i].msg.b[1] == 7) chased = sc.items[i].msg.b[2];
    CHECK(chased > 50 && chased < 100);                                       /* a quarter of the way up */
    schedule_free(&sc);

    /* the track's own volume is scaled, not lost; and the duck is not stored in the song */
    Part *pp = &s.tracks[0].parts[0];
    part_add_event(pp, (Event){0, 3, {0xB0, 7, 64}});
    CHECK(schedule_build(&s, 0, &sc));
    schedule_sort(&sc);
    CHECK(cc7_value_at(&sc, 0, 0.0) == 32);
    schedule_free(&sc);
    s.tracks[0].duck.amount = 0;                                              /* off: the original controller is back, exactly */
    CHECK(schedule_build(&s, 0, &sc));
    int own_cc = 0, own_value = 0;
    for (int i = 0; i < sc.n; i++) if (sc.items[i].track == 0 && sc.items[i].msg.b[0] == 0xB0) { own_cc++; own_value = sc.items[i].msg.b[2]; }
    CHECK(own_cc == 1 && own_value == 64);
    schedule_free(&sc);

    /* the song itself is untouched, and a muted track sends no duck when only the audible are asked for */
    CHECK(s.tracks[0].parts[0].nevents == 1 && s.tracks[0].parts[0].nnotes == 1);
    s.tracks[0].duck.amount = 50;
    s.tracks[0].mute = 1;
    TaggedEvent *ev;
    int n;
    CHECK(song_events_tagged(&s, 1, &ev, &n));
    int from_pad = 0;
    for (int i = 0; i < n; i++) if (ev[i].track == 0) from_pad++;
    CHECK(from_pad == 0);
    free(ev);
    song_free(&s);
}

/* Live swing: the schedule has the swung times, the song keeps its straight notes, and a note stays after its own start. */
static void test_live_swing(void) {
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "t", 0);
    Part *p = track_add_part(t, 0, 960, "p");
    for (int i = 0; i < 4; i++) part_add_note(p, (Note){i * 120, 100, (uint8_t)(60 + i), 100, 0});
    t->swing_grid = SWING_16;
    t->swing = 66;
    Schedule sc;
    CHECK(schedule_build(&s, 0, &sc));
    schedule_sort(&sc);
    double per_tick = 60.0 / 120 / 480;                                           /* 120 bpm */
    int checked = 0, ok = 1;
    for (int i = 0; i < sc.n; i++) {
        const Event *e = &sc.items[i].msg;
        if (e->b[0] != 0x90) continue;
        int index = e->b[1] - 60, warped = index % 2 ? (index / 2) * 240 + 158 : index * 120;
        if (fabs(sc.items[i].seconds - warped * per_tick) > 1e-9) ok = 0;
        checked++;
    }
    CHECK(checked == 4 && ok);
    int ends_after_starts = 1;
    for (int i = 0; i < sc.n; i++)                                                /* every note-off follows its note-on */
        if (sc.items[i].msg.b[0] == 0x80) {
            for (int j = 0; j < sc.n; j++)
                if (sc.items[j].msg.b[0] == 0x90 && sc.items[j].msg.b[1] == sc.items[i].msg.b[1] && sc.items[j].seconds >= sc.items[i].seconds) ends_after_starts = 0;
        }
    CHECK(ends_after_starts);
    schedule_free(&sc);
    CHECK(p->notes[1].tick == 120 && p->notes[3].tick == 360);                   /* what is stored does not move */

    /* a track that is not swung plays straight; a start in the middle of the song still gets the swung notes after it */
    CHECK(schedule_build(&s, 200, &sc));
    int later = 0;
    for (int i = 0; i < sc.n; i++) if (sc.items[i].msg.b[0] == 0x90) later++;
    CHECK(later == 2);                                                            /* the notes at 240 and 360 (swung to 398) are after 200 */
    schedule_free(&sc);
    t->swing_grid = SWING_OFF;
    CHECK(schedule_build(&s, 0, &sc));
    schedule_sort(&sc);
    double second = -1;
    for (int i = 0; i < sc.n; i++) if (sc.items[i].msg.b[0] == 0x90 && sc.items[i].msg.b[1] == 61) second = sc.items[i].seconds;
    CHECK(fabs(second - 120 * per_tick) < 1e-9);
    schedule_free(&sc);

    /* a duck that follows a swung track is triggered when it is heard */
    Track *pad = song_add_track(&s, "pad", 1);
    track_add_part(pad, 0, 960, "pad");
    pad->duck = (DuckSettings){60, DUCK_TRACK, 0, 0, 61 + 1, DUCK_HARD, DUCK_REL_4, 0, 0};          /* follows pitch 61: the second note */
    int *trig, n;
    CHECK(duck_triggers(&s, 1, &trig, &n) && n == 1 && trig[0] == 120);
    free(trig);
    t->swing_grid = SWING_16;
    CHECK(duck_triggers(&s, 1, &trig, &n) && n == 1 && trig[0] == 158);
    free(trig);
    song_free(&s);
}

int main(void) {
    test_live_swing();
    test_duck();
    test_sounding_and_progress();
    test_clock();
    test_delays();
    test_routes();
    test_click_settings();
    test_click_routing();
    test_chase();
    test_tags_and_solo();
    test_live_mute();
    test_range_and_precount();
    test_loop();
    test_schedule();
    test_jitter();
    test_stop();
    return finish();
}
