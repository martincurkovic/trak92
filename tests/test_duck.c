#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/bars.h"
#include "core/drummap.h"
#include "core/duck.h"
#include "core/model.h"

#define PPQN 480

static void note(Part *p, int tick, int pitch, int channel) { part_add_note(p, (Note){tick, 60, (uint8_t)pitch, 100, (uint8_t)channel}); }

/* Track 0: a pad. Track 1: a "kick" on beats 1 and 3 of a 2 bar part, with a hi-hat (pitch 42) between. */
static void make_song(Song *s) {
    song_init(s, PPQN);
    Track *pad = song_add_track(s, "Pad", 0);
    Part *pp = track_add_part(pad, 0, PPQN * 8, "pad");
    note(pp, 0, 60, 0);
    Track *drums = song_add_track(s, "Drums", 9);
    Part *dp = track_add_part(drums, 0, PPQN * 8, "beat");
    for (int beat = 0; beat < 8; beat++) {
        note(dp, beat * PPQN, beat % 2 == 0 ? 36 : 38, 9);
        note(dp, beat * PPQN + PPQN / 2, 42, 9);
    }
}

static void duck_from_track(Song *s, int amount, int pitch) {
    s->tracks[0].duck = (DuckSettings){amount, DUCK_TRACK, 0, 1, pitch, DUCK_HARD, DUCK_REL_4, 0, 0};
}

static void test_envelope_and_level(void) {
    for (int shape = 0; shape < DUCK_SHAPES; shape++) {
        CHECK(duck_envelope(shape, 0.0) == 1.0 && duck_envelope(shape, 1.0) == 0.0 && duck_envelope(shape, 1.5) == 0.0 && duck_envelope(shape, -1) == 1.0);
        double before = 1.0;
        int falling = 1;
        for (int i = 1; i <= 20; i++) {
            double e = duck_envelope(shape, i / 20.0);
            if (e > before + 1e-12) falling = 0;
            before = e;
        }
        CHECK(falling);
    }
    CHECK(fabs(duck_envelope(DUCK_HARD, 0.25) - 0.75) < 1e-12 && fabs(duck_envelope(DUCK_SMOOTH, 0.5) - 0.5) < 1e-12);
    CHECK(duck_envelope(DUCK_PUMP, 0.25) < 0.5);                                    /* the pump has recovered most of the way early */

    DuckSettings d = {50, DUCK_GRID, 0, 0, 0, DUCK_HARD, DUCK_REL_4, 0, 0};
    int trig[] = {1000, 1240, 5000};
    CHECK(duck_level(&d, 480, trig, 3, 0) == 1.0 && duck_level(&d, 480, trig, 3, 999.9) == 1.0);
    CHECK(fabs(duck_level(&d, 480, trig, 3, 1000) - 0.5) < 1e-12);                  /* exactly the dip at a trigger */
    CHECK(fabs(duck_level(&d, 480, trig, 3, 1240) - 0.5) < 1e-12);                  /* a second inside the first: the deeper of the two */
    CHECK(fabs(duck_level(&d, 480, trig, 3, 1120) - (1 - 0.5 * (1 - 120.0 / 480))) < 1e-12);
    CHECK(duck_level(&d, 480, trig, 3, 1480) < 1.0 && duck_level(&d, 480, trig, 3, 1720) == 1.0);   /* the end of the second dip: free again */
    d.amount = 100;
    CHECK(duck_level(&d, 480, trig, 3, 5000) == 0.0);                               /* to silence */
    d.amount = 0;
    CHECK(duck_level(&d, 480, trig, 3, 1000) == 1.0);
    CHECK(duck_level(&d, 480, NULL, 0, 100) == 1.0);
}

static void test_triggers(void) {
    Song s;
    make_song(&s);
    int *t, n;
    CHECK(duck_triggers(&s, 0, &t, &n) && n == 0 && t == NULL);                       /* nothing set: no triggers */

    duck_from_track(&s, 60, 0);
    CHECK(duck_active(&s, 0) && duck_triggers(&s, 0, &t, &n) && n == 16 && t[0] == 0 && t[1] == PPQN / 2 && t[15] == 7 * PPQN + PPQN / 2);
    free(t);
    duck_from_track(&s, 60, 36 + 1);                                                   /* only the kick: pitch 36 */
    CHECK(duck_triggers(&s, 0, &t, &n) && n == 4 && t[0] == 0 && t[1] == 2 * PPQN && t[3] == 6 * PPQN);
    free(t);
    s.tracks[1].mute = 1;                                                              /* a muted source still triggers */
    s.tracks[1].parts[0].mute = 1;
    CHECK(duck_triggers(&s, 0, &t, &n) && n == 4);
    free(t);
    s.tracks[1].parts[0].mute = 0;
    s.tracks[1].mute = 0;
    s.tracks[1].play.transpose = 2;                                                    /* the pitch it plays: 36 becomes 38 */
    CHECK(duck_triggers(&s, 0, &t, &n) && n == 0);
    s.tracks[0].duck.pitch = 38 + 1;
    CHECK(duck_triggers(&s, 0, &t, &n) && n == 4);                                     /* the kicks, played at 38 now (the snares are played at 40) */
    free(t);
    s.tracks[1].play.transpose = 0;

    /* a looped source repeats its triggers */
    s.tracks[1].parts[0].length = PPQN * 8;
    s.tracks[1].parts[0].loop_len = PPQN * 2;
    s.tracks[0].duck.pitch = 36 + 1;
    CHECK(duck_triggers(&s, 0, &t, &n) && n == 4 && t[1] == 2 * PPQN);
    free(t);
    s.tracks[1].parts[0].loop_len = 0;

    /* a drum track is triggered by the pitch the drum map plays */
    s.tracks[1].drum = 1;
    s.drum_map.n = 1;
    s.drum_map.sound[0] = (DrumSound){36, 35, -1, "Kick"};
    s.tracks[0].duck.pitch = 35 + 1;
    CHECK(duck_triggers(&s, 0, &t, &n) && n == 4);
    free(t);
    s.tracks[0].duck.pitch = 36 + 1;
    CHECK(duck_triggers(&s, 0, &t, &n) && n == 0);
    s.tracks[1].drum = 0;

    /* not active: no amount, no source, itself, a track that is not there */
    duck_from_track(&s, 0, 0);
    CHECK(!duck_active(&s, 0));
    duck_from_track(&s, 50, 0);
    s.tracks[0].duck.track = 0;
    CHECK(!duck_active(&s, 0));
    s.tracks[0].duck.track = 7;
    CHECK(!duck_active(&s, 0) && !duck_active(&s, 5) && !duck_active(&s, -1));
    s.tracks[0].duck.source = DUCK_OFF;
    CHECK(!duck_active(&s, 0));
    song_free(&s);

    /* the grid follows the signatures: bar 0 in 4/4, then 3/4 */
    song_init(&s, PPQN);
    Track *tr = song_add_track(&s, "Pad", 0);
    track_add_part(tr, 0, 1920 + 1440, "p");
    CHECK(song_set_signature(&s, 1, 3, 4));
    tr->duck = (DuckSettings){80, DUCK_GRID, DUCK_GRID_4, 0, 0, DUCK_PUMP, DUCK_REL_4, 0, 0};
    CHECK(duck_triggers(&s, 0, &t, &n) && n == 7 && t[3] == 1440 && t[4] == 1920 && t[5] == 2400 && t[6] == 2880);
    free(t);
    tr->duck.grid = DUCK_GRID_8;
    CHECK(duck_triggers(&s, 0, &t, &n) && n == 14 && t[1] == 240);
    free(t);
    tr->duck.grid = DUCK_GRID_16;
    CHECK(duck_triggers(&s, 0, &t, &n) && n == 28 && t[1] == 120);
    free(t);
    song_free(&s);
}

static void test_stream(void) {
    Song s;
    make_song(&s);
    Event *ev;
    int n, replace;
    CHECK(duck_events(&s, 0, NULL, 0, DUCK_MIN_GAP, &ev, &n, &replace) && n == 0 && !replace && ev == NULL);   /* off: nothing, nothing replaced */

    duck_from_track(&s, 50, 36 + 1);
    s.tracks[0].duck.release = DUCK_REL_4;
    Event own[] = {{0, 3, {0x90, 60, 100}}};
    CHECK(duck_events(&s, 0, own, 1, DUCK_MIN_GAP, &ev, &n, &replace) && replace && n > 10);
    CHECK(ev[0].tick == 0 && ev[0].len == 3 && ev[0].b[0] == 0xB0 && ev[0].b[1] == 7);
    CHECK(ev[0].b[2] == 50);                                                         /* a kick on tick 0: Level (100) dipped to half */
    int sorted = 1, in_range = 1;
    for (int i = 1; i < n; i++) {
        if (ev[i].tick < ev[i - 1].tick) sorted = 0;
        if (ev[i].b[2] > 127) in_range = 0;
    }
    CHECK(sorted && in_range);
    CHECK(ev[n - 1].b[2] == 100);                                                    /* and free again at the end */
    /* each event is the value the level gives at its tick; between samples no jump is smaller than the step, nor sooner than the gap */
    int *trig, ntrig;
    duck_triggers(&s, 0, &trig, &ntrig);
    int release = duck_release_ticks(&s, &s.tracks[0].duck), right = 1, steps_ok = 1, gaps_ok = 1;
    for (int i = 0; i < n; i++) {
        int want = (int)lround(100 * duck_level(&s.tracks[0].duck, release, trig, ntrig, ev[i].tick));
        if (ev[i].b[2] != want) right = 0;
        if (i && abs(ev[i].b[2] - ev[i - 1].b[2]) < 1) steps_ok = 0;
        int trigger_tick = 0;
        for (int j = 0; j < ntrig; j++) if (trig[j] == ev[i].tick || trig[j] + release == ev[i].tick) trigger_tick = 1;
        if (i && !trigger_tick && (abs(ev[i].b[2] - ev[i - 1].b[2]) < DUCK_MIN_STEP || song_seconds_at(&s, ev[i].tick) - song_seconds_at(&s, ev[i - 1].tick) < DUCK_MIN_GAP - 1e-9)) gaps_ok = 0;
    }
    CHECK(right && steps_ok && gaps_ok);
    free(trig);
    free(ev);

    /* the channels the track's own events use */
    Event own3[] = {{0, 3, {0x93, 60, 100}}, {10, 3, {0x83, 60, 0}}};
    CHECK(duck_events(&s, 0, own3, 2, DUCK_MIN_GAP, &ev, &n, &replace) && n > 0);
    int only3 = 1;
    for (int i = 0; i < n; i++) if ((ev[i].b[0] & 0xF0) != 0xB0 || (ev[i].b[0] & 15) != 3) only3 = 0;
    CHECK(only3);
    free(ev);

    /* expression, and a level of its own */
    s.tracks[0].duck.cc11 = 1;
    s.tracks[0].duck.base = 80;
    CHECK(duck_events(&s, 0, own, 1, DUCK_MIN_GAP, &ev, &n, &replace) && ev[0].b[1] == 11 && ev[0].b[2] == 40 && ev[n - 1].b[2] == 80);
    free(ev);

    /* the track's own volume is what the duck scales: 64 from the start, 127 from tick 2000 */
    s.tracks[0].duck.cc11 = 0;
    s.tracks[0].duck.base = 0;
    Event own_cc[] = {{0, 3, {0xB0, 7, 64}}, {2000, 3, {0xB0, 7, 127}}, {0, 3, {0x90, 60, 100}}, {100, 3, {0xB0, 10, 20}}};
    CHECK(duck_events(&s, 0, own_cc, 4, DUCK_MIN_GAP, &ev, &n, &replace) && replace);
    CHECK(ev[0].tick == 0 && ev[0].b[2] == 32);                                      /* 64 at half */
    int at_base = 0, exact = 1;
    int *trig2, n2;
    duck_triggers(&s, 0, &trig2, &n2);
    int rel = duck_release_ticks(&s, &s.tracks[0].duck);
    for (int i = 0; i < n; i++) {
        if (ev[i].b[1] != 7) exact = 0;                                              /* the pan (10) is not touched or sent */
        int base = ev[i].tick >= 2000 ? 127 : 64;
        if (ev[i].b[2] != (int)lround(base * duck_level(&s.tracks[0].duck, rel, trig2, n2, ev[i].tick))) exact = 0;
        if (ev[i].tick == 2000) at_base = 1;
    }
    CHECK(exact && at_base);                                                          /* a point exactly where the base changes */
    free(trig2);
    free(ev);

    /* only the volume of the track's own channel counts as its base */
    Event other_channel[] = {{0, 3, {0xB1, 7, 20}}, {0, 3, {0x90, 60, 100}}};
    CHECK(duck_events(&s, 0, other_channel, 2, DUCK_MIN_GAP, &ev, &n, &replace) && n > 0);
    int ch0_base = 1, ch1_base = 1;
    for (int i = 0; i < n; i++) {
        if ((ev[i].b[0] & 15) == 0 && ev[i].b[2] > 100) ch0_base = 0;
        if ((ev[i].b[0] & 15) == 1 && ev[i].b[2] > 20) ch1_base = 0;
    }
    CHECK(ch0_base && ch1_base);
    free(ev);

    /* with no triggers there is nothing to do and the track's own events stay */
    s.tracks[0].duck.pitch = 99 + 1;
    CHECK(duck_events(&s, 0, own_cc, 4, DUCK_MIN_GAP, &ev, &n, &replace) && n == 0 && !replace);

    /* tempo changes: the gap holds in seconds */
    s.tracks[0].duck.pitch = 0;
    song_add_tempo(&s, 960, 240.0);
    CHECK(duck_events(&s, 0, own, 1, DUCK_MIN_GAP, &ev, &n, &replace) && n > 0);
    int gap_ok = 1;
    for (int i = 1; i < n; i++) {
        int is_edge = 0;
        int *tt, nt;
        duck_triggers(&s, 0, &tt, &nt);
        int r2 = duck_release_ticks(&s, &s.tracks[0].duck);
        for (int j = 0; j < nt; j++) if (tt[j] == ev[i].tick || tt[j] + r2 == ev[i].tick) is_edge = 1;
        free(tt);
        if (!is_edge && song_seconds_at(&s, ev[i].tick) - song_seconds_at(&s, ev[i - 1].tick) < DUCK_MIN_GAP - 1e-9) gap_ok = 0;
    }
    CHECK(gap_ok);
    free(ev);
    song_free(&s);
}

static void test_names_and_defaults(void) {
    DuckSettings d = {0};
    CHECK(duck_cc(&d) == 7 && duck_base(&d) == 100);
    d.cc11 = 1;
    CHECK(duck_cc(&d) == 11 && duck_base(&d) == 127);
    d.base = 90;
    CHECK(duck_base(&d) == 90);
    CHECK(strcmp(duck_shape_name(DUCK_PUMP), "Pump") == 0 && strcmp(duck_grid_name(DUCK_GRID_16), "1/16") == 0 && strcmp(duck_release_name(DUCK_REL_1), "1") == 0);
    CHECK(duck_shape_name(9)[0] == 0 && duck_grid_name(-1)[0] == 0);
    Song s;
    song_init(&s, PPQN);
    DuckSettings q = {0};
    CHECK(duck_release_ticks(&s, &q) == PPQN);                                        /* the zero value is a quarter note */
    q.release = DUCK_REL_8;
    CHECK(duck_release_ticks(&s, &q) == PPQN / 2);
    q.shape = DUCK_SLOW;
    CHECK(duck_release_ticks(&s, &q) == PPQN);                                        /* slow: twice as long */
    song_free(&s);
}

static void test_budget(void) {
    Song s;
    song_init(&s, PPQN);
    for (int i = 0; i < 5; i++) {
        Track *tr = song_add_track(&s, "t", i);
        track_add_part(tr, 0, PPQN * 8, "p");
        tr->duck = (DuckSettings){60, DUCK_GRID, DUCK_GRID_8, 0, 0, DUCK_PUMP, DUCK_REL_4, 0, 0};
    }
    s.tracks[3].duck.amount = 0;                                                      /* not ducking: does not share the wire */
    snprintf(s.tracks[4].port, sizeof s.tracks[4].port, "Hardware synth");            /* its own output */
    CHECK(fabs(duck_min_gap(&s, 4) - DUCK_MIN_GAP) < 1e-12);                          /* alone on its port: the least gap */
    CHECK(fabs(duck_min_gap(&s, 0) - 3 / DUCK_PORT_RATE) < 1e-12);                    /* three ducks share the default output */
    s.tracks[1].duck.amount = 0;
    s.tracks[2].duck.amount = 0;
    CHECK(fabs(duck_min_gap(&s, 0) - DUCK_MIN_GAP) < 1e-12);                          /* alone again: 1/120 s is less than the least, which holds */

    /* wider spacing means fewer messages; two channels share the gap between them */
    s.tracks[0].duck.amount = 60;
    Event own[] = {{0, 3, {0x90, 60, 100}}}, own2[] = {{0, 3, {0x90, 60, 100}}, {0, 3, {0x91, 60, 100}}};
    Event *a, *b, *c;
    int na, nb, nc, replace;
    CHECK(duck_events(&s, 0, own, 1, DUCK_MIN_GAP, &a, &na, &replace));
    CHECK(duck_events(&s, 0, own, 1, 0.060, &b, &nb, &replace));
    CHECK(duck_events(&s, 0, own2, 2, DUCK_MIN_GAP, &c, &nc, &replace));
    CHECK(nb < na && nc > na);                                                        /* two channels send twice the messages, each at twice the gap */
    int per_channel = 0;
    for (int i = 0; i < nc; i++) if ((c[i].b[0] & 15) == 0) per_channel++;
    CHECK(per_channel < na && per_channel > na / 3);
    free(a); free(b); free(c);

    /* the message rate stays within the budget over any second of a busy duck */
    s.tracks[0].duck = (DuckSettings){100, DUCK_GRID, DUCK_GRID_16, 0, 0, DUCK_PUMP, DUCK_REL_8, 0, 0};
    CHECK(duck_events(&s, 0, own, 1, duck_min_gap(&s, 0), &a, &na, &replace));
    int worst = 0;
    for (int i = 0; i < na; i++) {
        int count = 0;
        double t0 = song_seconds_at(&s, a[i].tick);
        for (int j = i; j < na && song_seconds_at(&s, a[j].tick) < t0 + 1.0; j++) count++;
        if (count > worst) worst = count;
    }
    CHECK(worst > 0 && worst <= 120 + 40);                                             /* the first and last points of each dip are outside the budget */
    free(a);
    song_free(&s);
}

int main(void) {
    test_budget();
    test_envelope_and_level();
    test_triggers();
    test_stream();
    test_names_and_defaults();
    return finish();
}
