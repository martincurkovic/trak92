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
    return finish();
}
