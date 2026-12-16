#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/model.h"

static int near(double a, double b) { return fabs(a - b) < 1e-9; }

static Song make_song(void) {
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "Lead", 0);
    Part *p = track_add_part(t, 960, 1920, "Lead");
    part_add_note(p, (Note){0, 480, 60, 100, 0});
    part_add_note(p, (Note){480, 480, 62, 90, 0});     /* starts exactly where 60 ends */
    part_add_event(p, (Event){240, 3, {0xB0, 7, 100}});
    return s;
}

/* A tempo ramp glides in a straight line to the next change: the time it takes is a logarithm, and ticks and seconds still convert both ways. */
static void test_tempo_ramp(void) {
    Song t;
    song_init(&t, 480);
    t.tempos[0].bpm = 120;
    CHECK(song_add_tempo(&t, 1920, 240));
    CHECK(song_set_tempo_ramp(&t, 0, 1) && t.tempos[0].ramp == 1);
    CHECK(!song_set_tempo_ramp(&t, 1, 1) && !song_set_tempo_ramp(&t, -1, 1) && !song_set_tempo_ramp(&t, 5, 1));   /* the last cannot ramp; nor can a missing one */
    double k = (240.0 - 120.0) / 1920;
    double expect = 60.0 / 480 * log(240.0 / 120.0) / k;                                                     /* about 1.386 s (a jump would take 2 s at 120, 1 s at 240) */
    CHECK(near(song_seconds_at(&t, 1920), expect) && expect > 1.0 && expect < 2.0);
    CHECK(near(song_seconds_at(&t, 2400), expect + 480 * 60.0 / (240 * 480)));                               /* and after it, the new tempo */
    CHECK(near(song_bpm_at(&t, 0), 120) && near(song_bpm_at(&t, 960), 180) && near(song_bpm_at(&t, 1920), 240) && near(song_bpm_at(&t, 3000), 240));
    int round = 1, rising = 1;
    double before = -1;
    for (int tick = 0; tick <= 3000; tick += 37) {
        double seconds = song_seconds_at(&t, tick);
        if (fabs(song_tick_at(&t, seconds) - tick) > 1e-6) round = 0;
        if (seconds <= before) rising = 0;
        before = seconds;
    }
    CHECK(round && rising);
    CHECK(song_seconds_at(&t, 960) < 960 * 60.0 / (120 * 480) && song_seconds_at(&t, 960) > 960 * 60.0 / (180 * 480));   /* between what 120 and 180 would take: it is speeding up */

    /* slowing down works the same; a ramp between equal tempos is just that tempo; a ramp with no span is a jump */
    t.tempos[1].bpm = 60;
    CHECK(near(song_seconds_at(&t, 1920), 60.0 / 480 * log(60.0 / 120.0) / ((60.0 - 120.0) / 1920)) && near(song_tick_at(&t, song_seconds_at(&t, 1500)), 1500));
    t.tempos[1].bpm = 120;
    CHECK(near(song_seconds_at(&t, 1000), 1000 * 60.0 / (120 * 480)) && near(song_bpm_at(&t, 1000), 120));
    t.tempos[1].bpm = 240;
    song_free(&t);
    song_init(&t, 480);
    song_add_tempo(&t, 960, 240);
    song_add_tempo(&t, 960, 90);                                                                             /* two changes at one tick: no span to glide over */
    t.tempos[1].ramp = 1;
    CHECK(song_seconds_at(&t, 960) == 960 * 60.0 / (120 * 480) && !isnan(song_seconds_at(&t, 2000)) && !isnan(song_tick_at(&t, 3.0)));
    song_free(&t);
}

static int near_d(double a, double b) { return a - b < 1e-6 && b - a < 1e-6; }

/* Automation points: in time order, one to a tick, values held to their range, straight between points; copied with a track, cloned with a song, freed with it. */
static void test_automation(void) {
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "A", 0);
    t->audio = 1;
    CHECK(auto_value_at(t->autom[AUTO_VOLUME], 0, 100, -7.0) == -7.0);                                        /* no points: the default */
    CHECK(track_auto_set(t, AUTO_VOLUME, 960, -100) == 0 && track_auto_set(t, AUTO_VOLUME, 0, 0) == 0 && track_auto_set(t, AUTO_VOLUME, 1920, -600) == 2);
    CHECK(t->nautom[AUTO_VOLUME] == 3 && t->autom[AUTO_VOLUME][0].tick == 0 && t->autom[AUTO_VOLUME][1].tick == 960 && t->autom[AUTO_VOLUME][2].tick == 1920);
    CHECK(track_auto_set(t, AUTO_VOLUME, 960, -50) == 1 && t->nautom[AUTO_VOLUME] == 3 && t->autom[AUTO_VOLUME][1].value == -50);        /* the same tick: replaced */
    CHECK(track_auto_set(t, AUTO_VOLUME, -5, 999) == 0 && t->autom[AUTO_VOLUME][0].tick == 0 && t->autom[AUTO_VOLUME][0].value == 60);   /* a tick before 0 is 0; +6 dB is the top */
    CHECK(track_auto_set(t, AUTO_PAN, 100, 5000) == 0 && t->autom[AUTO_PAN][0].value == 100 && track_auto_set(t, AUTO_PAN, 200, -5000) == 1 && t->autom[AUTO_PAN][1].value == -100);
    CHECK(auto_clamp(AUTO_VOLUME, -9999) == -600 && auto_clamp(AUTO_PAN, 77) == 77 && track_auto_set(t, 5, 0, 0) == -1);
    const AutoPoint *v = t->autom[AUTO_VOLUME];
    CHECK(near_d(auto_value_at(v, 3, 0, 0), 60) && near_d(auto_value_at(v, 3, 480, 0), 5.0) && near_d(auto_value_at(v, 3, 960, 0), -50) && near_d(auto_value_at(v, 3, 1440, 0), -325.0));
    CHECK(near_d(auto_value_at(v, 3, 5000, 0), -600) && near_d(auto_value_at(v, 3, -10, 0), 60));              /* held outside */

    /* smooth: through every point, held where the points are level, never past the two it runs between, and leaning as the first segment does at the start of a lane */
    static const AutoPoint cv[] = {{0, 0}, {480, 100}, {960, 100}, {1440, -100}};
    CHECK(near_d(auto_value_curve(cv, 4, 0, 0, 1), 0) && near_d(auto_value_curve(cv, 4, 480, 0, 1), 100) && near_d(auto_value_curve(cv, 4, 960, 0, 1), 100) && near_d(auto_value_curve(cv, 4, 1440, 0, 1), -100));
    CHECK(near_d(auto_value_curve(cv, 4, 240, 0, 1), 62.5) && near_d(auto_value_curve(cv, 4, 240, 0, 0), 50.0));        /* (it differs from the straight line) */
    CHECK(near_d(auto_value_curve(cv, 4, 720, 0, 1), 100));                                                           /* level stays level: no overshoot */
    for (int tick = 0; tick <= 1440; tick += 10) {
        double v0 = auto_value_curve(cv, 4, tick, 0, 1);
        CHECK(v0 >= -100.0001 && v0 <= 100.0001);
    }
    for (int tick = 960; tick < 1440; tick += 10) CHECK(auto_value_curve(cv, 4, tick + 10, 0, 1) <= auto_value_curve(cv, 4, tick, 0, 1) + 1e-9);    /* going down all the way */
    CHECK(near_d(auto_value_curve(cv, 4, 5000, 0, 1), -100) && near_d(auto_value_curve(cv, 4, -10, 0, 1), 0) && auto_value_curve(cv, 0, 5, 7.0, 1) == 7.0);
    CHECK(near_d(auto_value_curve(cv, 2, 240, 0, 1), 50.0 + 0.0) || auto_value_curve(cv, 2, 240, 0, 1) > 50.0);        /* two points: the first segment alone */

    Song c;
    CHECK(song_clone(&c, &s) && c.tracks[0].nautom[AUTO_VOLUME] == 3 && c.tracks[0].autom[AUTO_VOLUME] != t->autom[AUTO_VOLUME] && c.tracks[0].nautom[AUTO_PAN] == 2);
    c.tracks[0].autom[AUTO_VOLUME][1].value = 0;
    CHECK(t->autom[AUTO_VOLUME][1].value == -50);                                                             /* a copy of its own */
    song_free(&c);
    track_auto_remove(t, AUTO_VOLUME, 1);
    CHECK(t->nautom[AUTO_VOLUME] == 2 && t->autom[AUTO_VOLUME][1].tick == 1920);
    track_auto_remove(t, AUTO_VOLUME, 9);
    track_auto_remove(t, AUTO_VOLUME, -1);
    CHECK(t->nautom[AUTO_VOLUME] == 2);
    for (int i = 0; i < AUTO_MAX + 50; i++) track_auto_set(t, AUTO_PAN, 1000 + i, i % 100);
    CHECK(t->nautom[AUTO_PAN] == AUTO_MAX);                                                                    /* a lane is as long as it may be, and then says no */
    CHECK(track_auto_set(t, AUTO_PAN, 999999, 1) == -1 && track_auto_set(t, AUTO_PAN, 1000, 3) >= 0);       /* (replacing one that is there still works) */
    song_free(&s);
}

int main(void) {
    test_automation();
    test_tempo_ramp();
    Song s = make_song();

    /* a note ending where the next starts must send its off first */
    Event *m;
    int n;
    CHECK(part_messages(&s.tracks[0].parts[0], &m, &n));
    CHECK(n == 5);
    CHECK(m[0].tick == 0 && m[0].b[0] == 0x90 && m[0].b[1] == 60);       /* on 60 */
    CHECK(m[1].tick == 240 && m[1].b[0] == 0xB0);                         /* controller */
    CHECK(m[2].tick == 480 && m[2].b[0] == 0x80 && m[2].b[1] == 60);     /* off 60 BEFORE */
    CHECK(m[3].tick == 480 && m[3].b[0] == 0x90 && m[3].b[1] == 62);     /* on 62 */
    CHECK(m[4].tick == 960 && m[4].b[0] == 0x80 && m[4].b[1] == 62);
    free(m);

    /* absolute ticks include the part's start; muted tracks are silent */
    CHECK(song_events_absolute(&s, &m, &n) && n == 5 && m[0].tick == 960 && m[4].tick == 1920);
    free(m);
    s.tracks[0].mute = 1;
    CHECK(song_events_absolute(&s, &m, &n) && n == 0 && m == NULL);
    s.tracks[0].mute = 0;

    CHECK(song_length_ticks(&s) == 960 + 1920);

    /* a clone is deep: editing the original does not touch it */
    Song c;
    CHECK(song_clone(&c, &s));
    s.tracks[0].parts[0].notes[0].pitch = 99;
    s.tracks[0].mute = 1;
    CHECK(c.tracks[0].parts[0].notes[0].pitch == 60 && c.tracks[0].mute == 0);
    CHECK(strcmp(c.tracks[0].name, "Lead") == 0 && c.ppqn == 480 && c.ntempos == 1);
    song_free(&c);
    song_free(&s);

    /* tempo map: 480 ppqn at 120 bpm is 0.5 s per beat */
    Song t;
    song_init(&t, 480);
    CHECK(near(song_seconds_at(&t, 480), 0.5));
    CHECK(near(song_tick_at(&t, 0.5), 480));

    /* tempo change at tick 480: 60 bpm after it, one second per beat */
    CHECK(song_add_tempo(&t, 480, 60.0));
    CHECK(near(song_seconds_at(&t, 480), 0.5));
    CHECK(near(song_seconds_at(&t, 960), 1.5));
    CHECK(near(song_tick_at(&t, 1.5), 960));
    for (double tick = 0; tick < 4000; tick += 137)           /* round trip */
        CHECK(near(song_tick_at(&t, song_seconds_at(&t, tick)), tick) ||
              fabs(song_tick_at(&t, song_seconds_at(&t, tick)) - tick) < 1e-6);

    /* the invariant holds however tempos arrive: sorted, tempo at tick 0 */
    Song u;
    song_init(&u, 480);
    u.ntempos = 0;
    CHECK(song_add_tempo(&u, 1000, 90.0));
    CHECK(u.ntempos == 2 && u.tempos[0].tick == 0 && near(u.tempos[0].bpm, DEFAULT_BPM));
    CHECK(song_add_tempo(&u, 500, 100.0));
    CHECK(u.tempos[1].tick == 500 && u.tempos[2].tick == 1000);

    song_free(&t);
    song_free(&u);

    /* editing the map: set, look up, remove; the first change is always there */
    Song tm;
    song_init(&tm, 480);
    CHECK(song_tempo_index_at(&tm, 0) == 0 && song_tempo_index_at(&tm, 99999) == 0);
    CHECK(song_set_tempo(&tm, 0, 100.0) && tm.ntempos == 1 && near(tm.tempos[0].bpm, 100.0));     /* changes the one at tick 0 */
    CHECK(song_set_tempo(&tm, 1920, 140.0) && song_set_tempo(&tm, 960, 80.0) && tm.ntempos == 3);
    CHECK(tm.tempos[1].tick == 960 && tm.tempos[2].tick == 1920);                                /* kept in order */
    CHECK(song_set_tempo(&tm, 960, 90.0) && tm.ntempos == 3 && near(tm.tempos[1].bpm, 90.0));    /* same tick: replaced, not doubled */
    CHECK(song_tempo_index_at(&tm, 0) == 0 && song_tempo_index_at(&tm, 959) == 0);
    CHECK(song_tempo_index_at(&tm, 960) == 1 && song_tempo_index_at(&tm, 1919) == 1);
    CHECK(song_tempo_index_at(&tm, 1920) == 2 && song_tempo_index_at(&tm, 5000) == 2);
    CHECK(song_set_tempo(&tm, 3000, 5.0) && near(tm.tempos[3].bpm, TEMPO_MIN));                   /* clamped to what the program allows */
    CHECK(song_set_tempo(&tm, 4000, 900.0) && near(tm.tempos[4].bpm, TEMPO_MAX));
    CHECK(song_set_tempo(&tm, -50, 111.0) && tm.ntempos == 5 && near(tm.tempos[0].bpm, 111.0));   /* before the start is the start */
    CHECK(near(tempo_clamp(120.0), 120.0) && near(tempo_clamp(-1), TEMPO_MIN));
    /* playback follows: ticks 0-960 at 111, 960-1920 at 90 */
    CHECK(near(song_seconds_at(&tm, 960), 960 * 60.0 / (111.0 * 480)));
    CHECK(near(song_seconds_at(&tm, 1920), 960 * 60.0 / (111.0 * 480) + 960 * 60.0 / (90.0 * 480)));
    CHECK(!song_remove_tempo(&tm, 0) && !song_remove_tempo(&tm, 5) && !song_remove_tempo(&tm, -1) && tm.ntempos == 5);
    CHECK(song_remove_tempo(&tm, 1) && tm.ntempos == 4 && tm.tempos[1].tick == 1920 && near(tm.tempos[1].bpm, 140.0));
    CHECK(song_remove_tempo(&tm, 3) && tm.ntempos == 3 && tm.tempos[2].tick == 3000);             /* the last one */
    song_free(&tm);
    return finish();
}
