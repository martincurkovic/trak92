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

int main(void) {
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
