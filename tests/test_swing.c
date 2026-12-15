#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/bars.h"
#include "core/swing.h"

#define PPQN 480

static Song one_track(int length) {
    Song s;
    song_init(&s, PPQN);
    Track *t = song_add_track(&s, "t", 0);
    track_add_part(t, 0, length, "p");
    return s;
}

static void test_warp(void) {
    Song s = one_track(PPQN * 16);
    int g = PPQN / 4;                                                   /* a sixteenth: 120 ticks */
    CHECK(swing_grid_ticks(&s, SWING_8) == 240 && swing_grid_ticks(&s, SWING_16) == 120 && swing_grid_ticks(&s, SWING_32) == 60 && swing_grid_ticks(&s, SWING_OFF) == 0);
    CHECK(strcmp(swing_grid_name(SWING_16), "1/16") == 0 && strcmp(swing_grid_name(SWING_OFF), "Off") == 0 && swing_grid_name(9)[0] == 0);

    /* the odd line goes to 66 percent of the pair (the even lines stay), exactly as the old quantize swing put it */
    CHECK(swing_warp(&s, SWING_16, 66, 0) == 0 && swing_warp(&s, SWING_16, 66, 240) == 240);
    CHECK(swing_warp(&s, SWING_16, 66, g) == (int)lround(2.0 * g * 66 / 100.0) && swing_warp(&s, SWING_16, 66, g) == 158);
    CHECK(swing_warp(&s, SWING_16, 66, 3 * g) == 240 + 158 && swing_warp(&s, SWING_16, 58, g) == 139);
    CHECK(swing_warp(&s, SWING_16, 50, g) == g && swing_warp(&s, SWING_16, 20, g) == g && swing_warp(&s, SWING_OFF, 66, g) == g);
    CHECK(swing_warp(&s, SWING_16, 99, g) == (int)lround(2.0 * g * SWING_MAX / 100.0));       /* held to the most */
    CHECK(swing_warp(&s, SWING_8, 66, 240) == 317 && swing_warp(&s, SWING_32, 66, 60) == 79);

    /* time between the lines stretches smoothly: never backwards, never earlier than it was, and every pair starts and ends where it did */
    int before = -1, monotone = 1, never_early = 1;
    for (int t = 0; t < PPQN * 8; t++) {
        int w = swing_warp(&s, SWING_16, 70, t);
        if (w < before) monotone = 0;
        if (w < t) never_early = 0;
        before = w;
    }
    CHECK(monotone && never_early);
    int pairs_fixed = 1;
    for (int t = 0; t < PPQN * 8; t += 240) if (swing_warp(&s, SWING_16, 70, t) != t) pairs_fixed = 0;
    CHECK(pairs_fixed);
    CHECK(swing_warp(&s, SWING_16, 70, 119) < swing_warp(&s, SWING_16, 70, 120) && swing_warp(&s, SWING_16, 70, 121) > swing_warp(&s, SWING_16, 70, 120));     /* no jump at the swung line */
    song_free(&s);
}

static void test_bars(void) {
    /* pairs start at the bar line: a 3/4 bar of eighth swing has three pairs... of steps: six eighths, three pairs; a bar of five eighths has an unpaired last */
    Song s = one_track(PPQN * 40);
    CHECK(song_set_signature(&s, 1, 5, 8));                                 /* bar 0: 4/4, then 5/8 from bar 1 */
    int bar1 = song_bar_start(&s, 1), eighth = PPQN / 2;
    CHECK(bar1 == 1920);
    CHECK(swing_warp(&s, SWING_8, 66, bar1 + eighth) == bar1 + (int)lround(2.0 * eighth * 0.66));
    CHECK(swing_warp(&s, SWING_8, 66, bar1 + 3 * eighth) == bar1 + 2 * eighth + (int)lround(2.0 * eighth * 0.66));
    CHECK(swing_warp(&s, SWING_8, 66, bar1 + 4 * eighth) == bar1 + 4 * eighth);          /* the fifth step has no partner: left alone */
    CHECK(swing_warp(&s, SWING_8, 66, bar1 + 4 * eighth + 50) == bar1 + 4 * eighth + 50);
    int bar2 = song_bar_start(&s, 2);
    CHECK(swing_warp(&s, SWING_8, 66, bar2 + eighth) == bar2 + (int)lround(2.0 * eighth * 0.66));      /* the next bar starts a new pair */
    song_free(&s);
}

static void test_track_and_active(void) {
    Song s = one_track(PPQN * 4);
    Track *t = &s.tracks[0];
    CHECK(!swing_active(t));
    t->swing = 66;                                                          /* an amount with no grid does nothing */
    CHECK(!swing_active(t) && swing_track_tick(&s, 0, 120) == 120);
    t->swing_grid = SWING_16;
    CHECK(swing_active(t) && swing_track_tick(&s, 0, 120) == 158);
    t->swing = 50;
    CHECK(!swing_active(t) && swing_track_tick(&s, 0, 120) == 120);
    t->swing = 66;
    CHECK(swing_track_tick(&s, 5, 120) == 120 && swing_track_tick(&s, -1, 120) == 120);
    song_free(&s);
}

static void test_commit(void) {
    Song s = one_track(PPQN * 4);
    Track *t = &s.tracks[0];
    Part *p = &t->parts[0];
    part_add_note(p, (Note){0, 120, 60, 100, 0});                           /* on a line: stays */
    part_add_note(p, (Note){120, 120, 62, 100, 0});                         /* the swung step: starts later, ends on the pair line, so it is shorter */
    part_add_note(p, (Note){480, 240, 64, 100, 0});
    part_add_note(p, (Note){600, 100, 65, 100, 0});                         /* off the grid, in a swung step */
    part_add_event(p, (Event){120, 3, {0xB0, 1, 50}});
    CHECK(swing_commit(&s, 0) == 0 && p->notes[1].tick == 120);                /* not swinging yet: nothing happens */
    t->swing_grid = SWING_16;
    t->swing = 66;
    int moved = swing_commit(&s, 0);
    CHECK(moved >= 3 && !swing_active(t) && t->swing == 0 && t->swing_grid == SWING_OFF);
    CHECK(p->notes[0].tick == 0 && p->notes[0].length == 158);                /* it ends on a swung line, so it is longer */
    CHECK(p->notes[1].tick == 158 && p->notes[1].length == 240 - 158);
    CHECK(p->notes[2].tick == 480 && p->notes[2].length == 240);
    CHECK(p->notes[3].tick > 600 && p->notes[3].length >= 1);
    CHECK(p->events[0].tick == 158);
    CHECK(swing_commit(&s, 0) == 0);                                        /* it no longer swings: nothing to commit */
    song_free(&s);

    /* a looped part is written out first, so its repeats move too; a note at the end of a part stays inside it */
    song_init(&s, PPQN);
    t = song_add_track(&s, "t", 0);
    p = track_add_part(t, 0, 960, "loop");
    part_add_note(p, (Note){120, 60, 60, 100, 0});
    p->loop_len = 480;
    t->swing_grid = SWING_16;
    t->swing = 66;
    CHECK(swing_commit(&s, 0) >= 2 && p->loop_len == 0 && p->nnotes == 2);
    CHECK(p->notes[0].tick == 158 && p->notes[1].tick == 480 + 158);
    song_free(&s);
}

int main(void) {
    test_warp();
    test_bars();
    test_track_and_active();
    test_commit();
    return finish();
}
