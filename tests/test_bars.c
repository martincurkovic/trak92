#include <stdio.h>
#include <string.h>

#include "check.h"
#include "core/bars.h"

static Song song(int ppqn) {
    Song s;
    song_init(&s, ppqn);
    return s;
}

static void test_default_is_four_four(void) {
    Song s = song(480);
    BarPos p;
    song_bar_at(&s, 0, &p);
    CHECK(p.bar == 0 && p.beat == 0 && p.tick == 0 && p.bar_start == 0 && p.bar_ticks == 1920 && p.beat_ticks == 480 && p.num == 4 && p.den == 4);
    song_bar_at(&s, 479, &p);
    CHECK(p.bar == 0 && p.beat == 0 && p.tick == 479);
    song_bar_at(&s, 480, &p);
    CHECK(p.beat == 1 && p.tick == 0);
    song_bar_at(&s, 1919, &p);
    CHECK(p.bar == 0 && p.beat == 3 && p.tick == 479);
    song_bar_at(&s, 1920, &p);
    CHECK(p.bar == 1 && p.beat == 0 && p.tick == 0 && p.bar_start == 1920);
    song_bar_at(&s, 5760 + 960 + 5, &p);
    CHECK(p.bar == 3 && p.beat == 2 && p.tick == 5 && p.bar_start == 5760);
    song_bar_at(&s, -50, &p);                                        /* before the start is the start */
    CHECK(p.bar == 0 && p.beat == 0 && p.tick == 0);
    CHECK(song_bar_start(&s, 0) == 0 && song_bar_start(&s, 3) == 5760 && song_bar_start(&s, -4) == 0);
    CHECK(song_bar_ticks(&s, 0) == 1920 && song_bar_ticks(&s, 99) == 1920);
    CHECK(song_bar_floor(&s, 4000) == 3840 && song_bar_floor(&s, 3840) == 3840 && song_bar_floor(&s, 3839) == 1920);
    CHECK(song_sig_index_at(&s, 5) == -1 && s.nsigs == 0);

    Song zero;                                                       /* a song nothing ever initialised is 4/4 too */
    memset(&zero, 0, sizeof zero);
    zero.ppqn = 96;
    song_bar_at(&zero, 400, &p);
    CHECK(p.bar == 1 && p.beat == 0 && p.tick == 16 && p.bar_ticks == 384);

    char text[32];
    song_pos_text(&s, 0, text, sizeof text);
    CHECK(strcmp(text, "1.1.0") == 0);
    song_pos_text(&s, 1920 + 2 * 480 + 100, text, sizeof text);
    CHECK(strcmp(text, "2.3.100") == 0);
    song_free(&s);
}

static void test_other_signatures(void) {
    BarPos p;
    Song s = song(480);
    CHECK(song_set_signature(&s, 0, 3, 4));
    song_bar_at(&s, 1440, &p);
    CHECK(p.bar == 1 && p.bar_ticks == 1440 && p.num == 3);
    CHECK(song_set_signature(&s, 0, 6, 8));                         /* six eighths: beats of half a quarter */
    song_bar_at(&s, 1000, &p);
    CHECK(p.bar == 0 && p.beat == 4 && p.tick == 40 && p.beat_ticks == 240 && p.bar_ticks == 1440 && p.den == 8);
    CHECK(song_set_signature(&s, 0, 4, 1));                         /* the extremes of the beat */
    CHECK(sig_beat_ticks(480, 1) == 1920 && sig_beat_ticks(480, 2) == 960 && sig_beat_ticks(480, 32) == 60);
    CHECK(song_set_signature(&s, 0, 32, 32));
    song_bar_at(&s, 31 * 60, &p);
    CHECK(p.bar == 0 && p.beat == 31 && p.bar_ticks == 1920);
    CHECK(sig_beat_ticks(1, 32) == 1 && sig_beat_ticks(480, 0) == 480);   /* never zero */
    song_free(&s);
}

static void test_changes_along_the_song(void) {
    Song s = song(480);
    CHECK(song_set_signature(&s, 5, 6, 8));                         /* out of order on purpose */
    CHECK(song_set_signature(&s, 2, 3, 4));
    CHECK(s.nsigs == 3 && s.sigs[0].bar == 0 && s.sigs[0].num == 4 && s.sigs[0].den == 4);       /* the opening 4/4 is made */
    CHECK(s.sigs[1].bar == 2 && s.sigs[2].bar == 5);
    CHECK(song_bar_start(&s, 1) == 1920 && song_bar_start(&s, 2) == 3840);
    CHECK(song_bar_start(&s, 3) == 3840 + 1440 && song_bar_start(&s, 5) == 3840 + 3 * 1440);
    CHECK(song_bar_start(&s, 6) == 3840 + 3 * 1440 + 1440 && song_bar_start(&s, 8) == 3840 + 3 * 1440 + 3 * 1440);
    CHECK(song_bar_ticks(&s, 1) == 1920 && song_bar_ticks(&s, 2) == 1440 && song_bar_ticks(&s, 4) == 1440 && song_bar_ticks(&s, 5) == 1440);
    CHECK(song_sig_index_at(&s, 0) == 0 && song_sig_index_at(&s, 1) == 0 && song_sig_index_at(&s, 2) == 1 && song_sig_index_at(&s, 4) == 1 && song_sig_index_at(&s, 5) == 2 && song_sig_index_at(&s, 900) == 2);

    /* tick and bar are the same thing, both ways, at every tick */
    for (int tick = 0; tick < 30000; tick += 37) {
        BarPos p;
        song_bar_at(&s, tick, &p);
        CHECK(song_bar_start(&s, p.bar) == p.bar_start);
        CHECK(p.bar_start + p.beat * p.beat_ticks + p.tick == tick);
        CHECK(p.bar_start <= tick && tick < p.bar_start + p.bar_ticks && p.tick < p.beat_ticks && p.beat < p.num);
        CHECK(song_bar_start(&s, p.bar + 1) == p.bar_start + p.bar_ticks);
    }
    BarPos p;
    song_bar_at(&s, 3840 - 1, &p);
    CHECK(p.bar == 1 && p.num == 4);
    song_bar_at(&s, 3840, &p);
    CHECK(p.bar == 2 && p.num == 3 && p.bar_start == 3840);
    char text[32];
    song_pos_text(&s, 3840 + 1440 + 480 + 7, text, sizeof text);
    CHECK(strcmp(text, "4.2.7") == 0);

    /* a changed signature moves the bar lines after it, and is the only thing that does */
    int before = song_bar_start(&s, 9);
    CHECK(song_set_signature(&s, 2, 5, 4) && s.nsigs == 3);
    CHECK(song_bar_start(&s, 2) == 3840 && song_bar_start(&s, 9) == before + 3 * (2400 - 1440));   /* bars 2-4 are each 960 longer */
    CHECK(song_bar_ticks(&s, 2) == 2400 && song_bar_start(&s, 3) == 3840 + 2400);
    song_free(&s);
}

static void test_editing_the_list(void) {
    Song s = song(480);
    CHECK(!song_set_signature(&s, 0, 0, 4) && !song_set_signature(&s, 0, 33, 4) && !song_set_signature(&s, 0, 4, 3));
    CHECK(!song_set_signature(&s, 0, 4, 0) && !song_set_signature(&s, 0, 4, 64) && !song_set_signature(&s, -1, 4, 4) && s.nsigs == 0);   /* refused: the song is as it was */
    CHECK(sig_valid(1, 1) && sig_valid(32, 32) && sig_valid(7, 8) && !sig_valid(7, 5) && !sig_valid(-1, 4));

    CHECK(song_set_signature(&s, 3, 7, 8) && s.nsigs == 2);
    CHECK(song_set_signature(&s, 3, 5, 4) && s.nsigs == 2 && s.sigs[1].num == 5 && s.sigs[1].den == 4);     /* the same bar: replaced */
    CHECK(song_set_signature(&s, 0, 2, 2) && s.nsigs == 2 && s.sigs[0].num == 2);                           /* and the first one */
    CHECK(!song_remove_signature(&s, 0) && !song_remove_signature(&s, 2) && !song_remove_signature(&s, -1) && s.nsigs == 2);
    CHECK(song_remove_signature(&s, 1) && s.nsigs == 1 && s.sigs[0].bar == 0);
    CHECK(song_sig_index_at(&s, 50) == 0);

    for (int bar = 1; bar < SIG_MAX; bar++) CHECK(song_set_signature(&s, bar, 3 + bar % 4, 4));
    CHECK(s.nsigs == SIG_MAX && !song_set_signature(&s, 999, 4, 4) && s.nsigs == SIG_MAX);                   /* full */
    CHECK(song_set_signature(&s, 17, 9, 8) && s.nsigs == SIG_MAX);                                           /* but a replacement still works */
    song_free(&s);
}

static void test_clone_and_resolutions(void) {
    Song s = song(480);
    song_set_signature(&s, 4, 7, 8);
    Song c;
    CHECK(song_clone(&c, &s));
    CHECK(c.nsigs == 2 && c.sigs[1].bar == 4 && c.sigs[1].num == 7 && c.sigs[1].den == 8);
    song_set_signature(&s, 4, 3, 4);                                 /* a copy is its own */
    CHECK(c.sigs[1].num == 7);
    song_free(&c);
    song_free(&s);

    for (int ppqn = 24; ppqn <= 960; ppqn *= 2) {                    /* any usual resolution: whole bars add up */
        Song t = song(ppqn);
        song_set_signature(&t, 1, 3, 4);
        song_set_signature(&t, 3, 6, 8);
        BarPos p;
        song_bar_at(&t, song_bar_start(&t, 5), &p);
        CHECK(p.bar == 5 && p.beat == 0 && p.tick == 0);
        CHECK(song_bar_start(&t, 1) == ppqn * 4 && song_bar_start(&t, 3) == ppqn * 4 + 2 * ppqn * 3);
        song_free(&t);
    }
}

int main(void) {
    test_default_is_four_four();
    test_other_signatures();
    test_changes_along_the_song();
    test_editing_the_list();
    test_clone_and_resolutions();
    return finish();
}
