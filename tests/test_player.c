#include <math.h>
#include <string.h>
#include <time.h>

#include "check.h"
#include "core/player.h"

#define MAX_LOG 512
static uint8_t g_log[MAX_LOG][3];
static int g_n;
static void log_sink(void *ud, const uint8_t *msg, int len) {
    (void)ud;
    if (g_n < MAX_LOG && len == 3) memcpy(g_log[g_n++], msg, 3);
}

static void sleep_ms(int ms) {
    struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

static Song one_note(void) {              /* one note, 0 .. 480 ticks = 0.5 s at 120 bpm */
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "t", 0);
    Part *p = track_add_part(t, 0, 480, "p");
    part_add_note(p, (Note){0, 480, 60, 100, 0});
    return s;
}

static int near(double a, double b) { return fabs(a - b) < 1e-6; }

static int count_status(int status) {
    int c = 0;
    for (int i = 0; i < g_n; i++) if (g_log[i][0] == status) c++;
    return c;
}

int main(void) {
    Song song = one_note();
    Player p;
    player_init(&p, log_sink, NULL);

    /* nothing to play: refuse, unless recording into an empty song */
    Song empty;
    song_init(&empty, 480);
    CHECK(!player_play(&p, &empty, 0));
    CHECK(!p.playing);
    song_free(&empty);

    /* play: the note starts, position follows the clock */
    g_n = 0;
    CHECK(player_play(&p, &song, 0) && p.playing);
    sleep_ms(100);
    double pos = player_position(&p, &song);
    CHECK(pos > 40 && pos < 340);                     /* 0.1 s = 96 ticks; generous for a busy box */
    CHECK(count_status(0x90) == 1 && count_status(0x80) == 0);

    /* stop keeps the position and silences every channel: 32 messages */
    player_stop(&p, &song, 0);
    CHECK(!p.playing && p.playhead > 40 && p.playhead < 400);
    int controllers = 0;
    for (int i = 0; i < g_n; i++) if ((g_log[i][0] & 0xF0) == 0xB0) controllers++;
    CHECK(controllers == 32);

    /* resuming starts from the playhead, not the top */
    double resume_from = p.playhead;
    g_n = 0;
    CHECK(player_play(&p, &song, 0));
    CHECK(p.start_tick == (int)resume_from);
    player_stop(&p, &song, 1);
    CHECK(p.playhead == 0.0);

    /* at the end of the song it stops by itself and rewinds */
    p.playhead = 0.0;
    g_n = 0;
    CHECK(player_play(&p, &song, 0));
    int stopped = 0;
    for (int i = 0; i < 100 && !stopped; i++) { sleep_ms(20); stopped = player_update(&p, &song, 0); }
    CHECK(stopped && !p.playing && p.playhead == 0.0);
    CHECK(count_status(0x80) >= 1);                    /* the note was released */

    /* recording keeps going past the end */
    p.playhead = 0.0;
    CHECK(player_play(&p, &song, 1));
    sleep_ms(650);
    CHECK(player_update(&p, &song, 1) == 0 && p.playing && p.playhead > 480);
    player_stop(&p, &song, 0);

    /* the metronome makes an empty song playable and clicks on channel 10 */
    Song quiet;
    song_init(&quiet, 480);
    p.playhead = 0.0;
    p.metronome = 1;
    g_n = 0;
    CHECK(player_play(&p, &quiet, 0));
    sleep_ms(30);
    player_stop(&p, &quiet, 1);
    CHECK(count_status(0x99) >= 1);
    song_free(&quiet);

    song_free(&song);

    /* -- count-in ------------------------------------------------------------------------------ */
    Song ci = one_note();
    Player q;
    player_init(&q, log_sink, NULL);
    q.precount_bars = 1;                              /* one bar at 120 bpm is 2 s: a short one for the test */
    ci.tempos[0].bpm = 600.0;                         /* 0.4 s */
    g_n = 0;
    CHECK(player_play(&q, &ci, 0) && q.playing);
    CHECK(near(q.pre_roll, 0.4) && player_counting_in(&q));
    sleep_ms(150);
    CHECK(player_counting_in(&q) && player_position(&q, &ci) == 0.0);       /* the song has not moved */
    CHECK(count_status(0x99) >= 1 && count_status(0x90) == 0);               /* clicks, but not the song yet */
    CHECK(player_tick_at(&q, &ci, q.origin + 0.2) < 0);                      /* a note a moment early is before the start */
    sleep_ms(450);
    CHECK(!player_counting_in(&q) && count_status(0x90) == 1);               /* the song started after the click bar */
    CHECK(count_status(0x99) == 4);                                          /* four clicks in a bar */
    double after = player_position(&q, &ci);
    CHECK(after > 300 && after < 2400);                                      /* ~0.1-0.2 s into a 600 bpm song (4800 ticks/s) */
    player_stop(&q, &ci, 1);

    /* stopping during the count-in keeps the position where it was and sends no song */
    q.playhead = 0;
    g_n = 0;
    CHECK(player_play(&q, &ci, 0));
    sleep_ms(100);
    player_stop(&q, &ci, 0);
    CHECK(q.playhead == 0.0 && count_status(0x90) == 0);
    q.precount_bars = 0;
    song_free(&ci);

    /* -- cycle ------------------------------------------------------------------------------- */
    Song cy;
    song_init(&cy, 480);
    cy.tempos[0].bpm = 120.0;                          /* 480 ticks = 0.5 s */
    Track *ct = song_add_track(&cy, "t", 0);
    Part *cp = track_add_part(ct, 0, 4800, "p");
    part_add_note(cp, (Note){480, 100, 60, 100, 0});    /* 0.5 s */
    part_add_note(cp, (Note){720, 1000, 64, 100, 0});   /* sounding at the loop end: must be released */
    Player c;
    player_init(&c, log_sink, NULL);
    c.cycle = 1;
    c.loop_start = 480;
    c.loop_end = 960;                                   /* a 0.5 s loop */
    c.playhead = 0;                                     /* outside the loop: starts at the left locator */
    g_n = 0;
    CHECK(player_play(&c, &cy, 0) && c.looping && c.start_tick == 480);
    CHECK(near(c.loop_seconds, 0.5) && near(c.first_seconds, 0.5));
    sleep_ms(1300);
    double where = player_position(&c, &cy);
    CHECK(where >= 480 && where < 960);                 /* the position stays inside the loop */
    CHECK(player_update(&c, &cy, 0) == 0 && c.playing); /* a loop never reaches the end of the song */
    CHECK(count_status(0x90) >= 4 && count_status(0x90) <= 6);   /* two notes per pass, ~2.6 passes */
    CHECK(count_status(0x80) >= count_status(0x90) - 2); /* every note is released at the loop end */
    /* ticks map through the wrap: 0.25 s into the 2nd pass is 480 + 240 */
    double second_pass = c.origin + 0.5 + 0.25;
    CHECK(fabs(player_tick_at(&c, &cy, second_pass) - 720) < 1.0);
    CHECK(fabs(player_tick_at(&c, &cy, c.origin + 0.5 * 4 + 0.1) - (480 + 96)) < 1.0);
    player_stop(&c, &cy, 0);
    CHECK(!c.playing && c.playhead >= 480 && c.playhead < 960);

    /* starting inside the loop plays on from there, then wraps */
    c.playhead = 720;
    g_n = 0;
    CHECK(player_play(&c, &cy, 0) && c.start_tick == 720);
    CHECK(near(c.first_seconds, 0.25));
    sleep_ms(120);
    CHECK(fabs(player_position(&c, &cy) - (720 + 0.12 * 960)) < 100);
    player_stop(&c, &cy, 0);

    /* a loop that is not a loop (end <= start) plays straight through, and cycling off does too */
    c.loop_end = c.loop_start;
    c.playhead = 0;
    CHECK(player_play(&c, &cy, 0) && !c.looping);
    player_stop(&c, &cy, 1);
    c.loop_end = 960;
    c.cycle = 0;
    CHECK(player_play(&c, &cy, 0) && !c.looping);
    player_stop(&c, &cy, 1);

    /* count-in and cycle together: clicks first, then the loop */
    c.cycle = 1;
    c.precount_bars = 1;
    cy.tempos[0].bpm = 600.0;
    c.playhead = 480;
    g_n = 0;
    CHECK(player_play(&c, &cy, 0) && near(c.pre_roll, 0.4));
    sleep_ms(100);
    CHECK(player_counting_in(&c) && count_status(0x90) == 0);
    player_stop(&c, &cy, 1);
    song_free(&cy);
    return finish();
}
