#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/quantize.h"

static Part make(const int *ticks, int n) {
    Part p;
    memset(&p, 0, sizeof p);
    p.length = 100000;
    for (int i = 0; i < n; i++) part_add_note(&p, (Note){ticks[i], 100, (uint8_t)(60 + i), 90, 0});
    return p;
}
static void drop(Part *p) { free(p->notes); free(p->events); }

static void test_values(void) {
    char name[16];
    CHECK(note_value_ticks((NoteValue){4, 0, 0}, 480) == 480);
    CHECK(note_value_ticks((NoteValue){16, 0, 0}, 480) == 120);
    CHECK(note_value_ticks((NoteValue){1, 0, 0}, 480) == 1920);
    CHECK(note_value_ticks((NoteValue){8, 1, 0}, 480) == 160);       /* an eighth triplet */
    CHECK(note_value_ticks((NoteValue){4, 0, 1}, 480) == 720);       /* a dotted quarter */
    CHECK(note_value_ticks((NoteValue){16, 0, 0}, 96) == 24);        /* other resolutions scale */
    CHECK(note_value_ticks((NoteValue){16, 0, 0}, 960) == 240);
    CHECK(note_value_ticks((NoteValue){64, 0, 0}, 4) == 1);          /* never below one tick */
    CHECK(note_value_ticks((NoteValue){0, 0, 0}, 480) == 120);       /* an unset value is a sixteenth */
    note_value_name((NoteValue){16, 0, 0}, name, sizeof name);
    CHECK(strcmp(name, "1/16") == 0);
    note_value_name((NoteValue){8, 1, 0}, name, sizeof name);
    CHECK(strcmp(name, "1/8T") == 0);
    note_value_name((NoteValue){4, 0, 1}, name, sizeof name);
    CHECK(strcmp(name, "1/4.") == 0);
    CHECK(NOTE_DIVISIONS[0] == 1 && NOTE_DIVISIONS[NOTE_VALUE_COUNT - 1] == 64);
}

static void test_note_on(void) {
    int t[] = {0, 5, 118, 241, 500, 480 + 59, 61};
    Part p = make(t, 7);
    CHECK(quantize_note_on(&p, 120, NULL, 0) == 6);                  /* the one already on a line does not count */
    CHECK(p.notes[0].tick == 0 && p.notes[1].tick == 0 && p.notes[2].tick == 120 && p.notes[3].tick == 240);
    CHECK(p.notes[4].tick == 480 && p.notes[5].tick == 480 && p.notes[6].tick == 120);   /* 539 -> 480, 61 -> 120 */
    CHECK(p.notes[0].length == 100);                                 /* lengths are left alone */
    drop(&p);

    /* a subset: only the listed notes */
    int t2[] = {5, 118, 241};
    Part q = make(t2, 3);
    int only[] = {1};
    CHECK(quantize_note_on(&q, 120, only, 1) == 1 && q.notes[0].tick == 5 && q.notes[1].tick == 120 && q.notes[2].tick == 241);
    int bad[] = {-1, 99, 2};                                         /* indices out of range are skipped */
    CHECK(quantize_note_on(&q, 120, bad, 3) == 1 && q.notes[2].tick == 240);
    CHECK(quantize_note_on(&q, 0, NULL, 0) == 0);                    /* no grid: nothing */
    CHECK(quantize_note_on(&q, 120, NULL, 0) == 1 && q.notes[0].tick == 0);   /* already tidy ones are not "changed" */
    CHECK(quantize_note_on(&q, 120, NULL, 0) == 0);
    drop(&q);

    /* never before the start of the part */
    Part r = make((int[]){3}, 1);
    CHECK(quantize_note_on(&r, 120, NULL, 0) == 1 && r.notes[0].tick == 0);
    drop(&r);
}

static void test_over(void) {
    /* a rolled chord (all within a hair of 120) lands on one line; so does one that straddles a half */
    int chord[] = {118, 122, 125};
    Part p = make(chord, 3);
    CHECK(quantize_over(&p, 120, 30, NULL, 0) == 3);
    CHECK(p.notes[0].tick == 120 && p.notes[1].tick == 120 && p.notes[2].tick == 120);
    drop(&p);

    int straddle[] = {55, 65};                                       /* 55 -> 0 and 65 -> 120 on their own */
    Part q = make(straddle, 2);
    CHECK(quantize_note_on(&q, 120, NULL, 0) == 2 && q.notes[0].tick == 0 && q.notes[1].tick == 120);   /* pulled apart */
    drop(&q);
    Part r = make(straddle, 2);
    CHECK(quantize_over(&r, 120, 30, NULL, 0) == 2);
    CHECK(r.notes[0].tick == 0 && r.notes[1].tick == 0);             /* Over keeps the chord together (mean 60: half to even) */
    drop(&r);

    /* separate notes are not glued: a run of sixteenths stays a run (the window is at most a quarter of the grid) */
    int run[] = {2, 118, 243, 355};
    Part s = make(run, 4);
    CHECK(quantize_over(&s, 120, 30, NULL, 0) == 4);
    CHECK(s.notes[0].tick == 0 && s.notes[1].tick == 120 && s.notes[2].tick == 240 && s.notes[3].tick == 360);
    drop(&s);

    /* the chord window shrinks with the grid and never exceeds `chord` */
    int near[] = {110, 130};                                         /* 20 apart: a chord at grid 120 with chord 30 */
    Part t = make(near, 2);
    quantize_over(&t, 120, 30, NULL, 0);
    CHECK(t.notes[0].tick == t.notes[1].tick);
    drop(&t);
    Part u = make(near, 2);
    quantize_over(&u, 120, 10, NULL, 0);                             /* a window of 10: two separate notes: 110 -> 120, 130 -> 120 */
    CHECK(u.notes[0].tick == 120 && u.notes[1].tick == 120);
    drop(&u);
    int far[] = {40, 80};                                            /* 40 apart: beyond the window: 40 -> 0, 80 -> 120 */
    Part v = make(far, 2);
    quantize_over(&v, 120, 30, NULL, 0);
    CHECK(v.notes[0].tick == 0 && v.notes[1].tick == 120);
    drop(&v);

    /* a subset; an empty part; lengths untouched */
    int sub[] = {0, 2};
    Part w = make((int[]){5, 118, 125}, 3);
    CHECK(quantize_over(&w, 120, 30, sub, 2) == 2 && w.notes[0].tick == 0 && w.notes[1].tick == 118 && w.notes[2].tick == 120);
    CHECK(w.notes[0].length == 100);
    drop(&w);
    Part e;
    memset(&e, 0, sizeof e);
    CHECK(quantize_over(&e, 120, 30, NULL, 0) == 0 && quantize_iterative(&e, 120, 50, 0, NULL, 0) == 0 && quantize_delete_doubles(&e) == 0);
    /* unsorted input is handled: grouping is by time, not by order in the part */
    int shuffled[] = {243, 2, 355, 118};
    Part x = make(shuffled, 4);
    CHECK(quantize_over(&x, 120, 30, NULL, 0) == 4);
    CHECK(x.notes[0].tick == 240 && x.notes[1].tick == 0 && x.notes[2].tick == 360 && x.notes[3].tick == 120);
    drop(&x);
}

static void test_iterative(void) {
    /* the book's example: a note 92 ticks past a quarter line goes half way, then half of that: 46, 23 */
    int t[] = {92 + 480};
    Part p = make(t, 1);
    CHECK(quantize_iterative(&p, 480, 50, 0, NULL, 0) == 1 && p.notes[0].tick == 526);
    CHECK(quantize_iterative(&p, 480, 50, 0, NULL, 0) == 1 && p.notes[0].tick == 503);
    drop(&p);

    Part q = make((int[]){100}, 1);
    CHECK(quantize_iterative(&q, 120, 100, 0, NULL, 0) == 1 && q.notes[0].tick == 120);    /* 100% is a full quantize */
    drop(&q);
    Part r = make((int[]){100}, 1);
    CHECK(quantize_iterative(&r, 120, 0, 0, NULL, 0) == 0 && r.notes[0].tick == 100);       /* 0% does nothing */
    CHECK(quantize_iterative(&r, 120, 250, 0, NULL, 0) == 1 && r.notes[0].tick == 120);     /* above 100 is 100 */
    drop(&r);

    /* Don't Quantize: notes already within `dont` of a line are left alone */
    int mix[] = {115, 100, 130};
    Part s = make(mix, 3);
    CHECK(quantize_iterative(&s, 120, 100, 10, NULL, 0) == 1);
    CHECK(s.notes[0].tick == 115 && s.notes[1].tick == 120 && s.notes[2].tick == 130 - 0 && s.notes[2].tick != 120);
    drop(&s);

    /* approaching, never overshooting: repeated 50% closes the gap to the line at 1080 */
    Part u = make((int[]){1040}, 1);
    int last = u.notes[0].tick;
    for (int i = 0; i < 5; i++) {
        quantize_iterative(&u, 120, 50, 0, NULL, 0);
        CHECK(u.notes[0].tick >= last && u.notes[0].tick <= 1080);
        last = u.notes[0].tick;
    }
    CHECK(last >= 1077);
    drop(&u);

    /* a subset */
    Part v = make((int[]){100, 100}, 2);
    int one[] = {1};
    CHECK(quantize_iterative(&v, 120, 100, 0, one, 1) == 1 && v.notes[0].tick == 100 && v.notes[1].tick == 120);
    drop(&v);
}

static void test_delete_doubles(void) {
    Part p;
    memset(&p, 0, sizeof p);
    part_add_note(&p, (Note){100, 50, 60, 80, 0});
    part_add_note(&p, (Note){100, 90, 60, 80, 0});      /* a double of the first: longer */
    part_add_note(&p, (Note){100, 50, 62, 80, 0});      /* different pitch: stays */
    part_add_note(&p, (Note){100, 50, 60, 80, 1});      /* different channel: stays */
    part_add_note(&p, (Note){200, 50, 60, 80, 0});      /* different start: stays */
    part_add_note(&p, (Note){100, 70, 60, 80, 0});      /* a third copy */
    CHECK(quantize_delete_doubles(&p) == 2 && p.nnotes == 4);
    int found90 = 0;
    for (int i = 0; i < p.nnotes; i++) if (p.notes[i].pitch == 60 && p.notes[i].tick == 100 && p.notes[i].channel == 0) {
        CHECK(p.notes[i].length == 90);                 /* the longest one survived */
        found90++;
    }
    CHECK(found90 == 1);
    CHECK(quantize_delete_doubles(&p) == 0);
    /* the order of the rest is kept */
    CHECK(p.notes[0].tick == 100 && p.notes[3].tick == 200);
    drop(&p);

    Part q = make((int[]){0}, 1);
    CHECK(quantize_delete_doubles(&q) == 0);
    drop(&q);
}

static void test_swing(void) {
    int ticks[] = {0, 118, 241, 362, 485};
    Part p = make(ticks, 5);
    CHECK(quantize_note_on(&p, 120, NULL, 0) == 4);                  /* 0, 120, 240, 360, 480 */
    CHECK(quantize_swing(&p, 120, 50, NULL, 0) == 0);                /* 50% is straight: nothing moves */
    CHECK(quantize_swing(&p, 120, 66, NULL, 0) == 2);                /* the notes on the 2nd and 4th steps */
    CHECK(p.notes[0].tick == 0 && p.notes[1].tick == 158 && p.notes[2].tick == 240 && p.notes[3].tick == 398 && p.notes[4].tick == 480);
    /* lengths untouched; and quantizing again then swinging again gives the same result: it does not drift */
    CHECK(p.notes[1].length == 100);
    CHECK(quantize_note_on(&p, 120, NULL, 0) == 2 && quantize_swing(&p, 120, 66, NULL, 0) == 2);
    CHECK(p.notes[1].tick == 158 && p.notes[3].tick == 398);
    drop(&p);

    /* the limits and the selection: 75 and more are held to SWING_MAX, below 50 is straight, only the listed notes move */
    int on_grid[] = {120, 360, 600};
    Part q = make(on_grid, 3);
    int only[] = {0, 2};
    CHECK(quantize_swing(&q, 120, 40, NULL, 0) == 0);
    CHECK(quantize_swing(&q, 120, 99, only, 2) == 2);
    CHECK(q.notes[0].tick == 120 + (int)lround(2.0 * 120 * SWING_MAX / 100.0) - 120 && q.notes[1].tick == 360);
    CHECK(q.notes[0].tick - 120 < 60);                               /* less than half a step: it still quantizes back to its own line */
    CHECK(quantize_swing(&q, 0, 66, NULL, 0) == 0);                  /* no grid, no swing */
    int bad[] = {-1, 9};
    CHECK(quantize_swing(&q, 120, 66, bad, 2) == 0);
    drop(&q);

    /* off the grid or on an even line: left alone */
    int mixed[] = {0, 77, 240, 480};
    Part r = make(mixed, 4);
    CHECK(quantize_swing(&r, 120, 66, NULL, 0) == 0);
    drop(&r);
}

static void test_lengths(void) {
    int t[] = {0, 100, 250, 480};
    Part p = make(t, 4);                                            /* all 100 long; ends 100, 200, 350, 580; grid 120 */
    p.notes[1].length = 130;                                        /* ends at 230 -> 240 */
    p.notes[2].length = 90;                                         /* ends at 340 -> 360 */
    p.notes[3].length = 10;                                         /* ends at 490 -> 480 would be the start: next line, 600 */
    CHECK(quantize_lengths(&p, 120, NULL, 0) == 4);
    CHECK(p.notes[0].length == 120 && p.notes[1].tick + p.notes[1].length == 240 && p.notes[2].tick + p.notes[2].length == 360);
    CHECK(p.notes[3].tick == 480 && p.notes[3].length == 120);     /* never zero or negative */
    CHECK(p.notes[1].tick == 100 && p.notes[2].tick == 250);       /* starts stay put */
    CHECK(quantize_lengths(&p, 120, NULL, 0) == 0);                /* again: nothing to do */
    int only[] = {0, 2};
    p.notes[0].length = 70; p.notes[1].length = 50;
    CHECK(quantize_lengths(&p, 120, only, 2) == 1 && p.notes[0].length == 120 && p.notes[1].length == 50);   /* note 2 was already on a line */
    CHECK(quantize_lengths(&p, 0, NULL, 0) == 0);
    drop(&p);

    int u[] = {0, 77, 300};
    Part q = make(u, 3);
    CHECK(quantize_fixed_length(&q, 60, NULL, 0) == 3);
    for (int i = 0; i < 3; i++) CHECK(q.notes[i].length == 60);
    CHECK(quantize_fixed_length(&q, 60, NULL, 0) == 0);
    int one[] = {1, 9};
    CHECK(quantize_fixed_length(&q, 90, one, 2) == 1 && q.notes[1].length == 90 && q.notes[0].length == 60);
    CHECK(q.notes[1].tick == 77);
    drop(&q);
}

static void test_undo_quantize(void) {
    int t[] = {5, 118, 241, 500};
    Part p = make(t, 4);
    int before[4];
    for (int i = 0; i < 4; i++) before[i] = p.notes[i].tick;
    CHECK(quantize_note_on(&p, 120, NULL, 0) == 4);                      /* 0, 120, 240, 480 */
    QuantMemory m = {0};
    CHECK(qmem_record(&m, &p, before) && m.n == 4);
    CHECK(qmem_record(&m, &p, before) && m.n == 4);                      /* the same again: not twice */

    /* other edits: one note changed (it no longer looks as the quantize left it), one added */
    p.notes[2].velocity = 50;
    part_add_note(&p, (Note){7, 10, 30, 90, 0});
    CHECK(qmem_restore(&m, &p, NULL, 0) == 3 && m.n == 1);
    CHECK(p.notes[0].tick == 5 && p.notes[1].tick == 118 && p.notes[3].tick == 500);
    CHECK(p.notes[2].tick == 240 && p.notes[4].tick == 7);               /* the edited note and the new one were not touched */
    CHECK(qmem_restore(&m, &p, NULL, 0) == 0);
    qmem_free(&m);
    drop(&p);

    /* a note quantized twice goes back to where it began */
    int u[] = {5, 90};
    Part q = make(u, 2);
    for (int pass = 0; pass < 2; pass++) {
        int b[2] = {q.notes[0].tick, q.notes[1].tick};
        CHECK(quantize_iterative(&q, 120, 50, 0, NULL, 0) >= 1);
        CHECK(qmem_record(&m, &q, b));
    }
    CHECK(m.n == 2 && q.notes[0].tick != 5);
    CHECK(qmem_restore(&m, &q, NULL, 0) == 2 && q.notes[0].tick == 5 && q.notes[1].tick == 90 && m.n == 0);
    qmem_free(&m);

    /* only the listed notes; and two notes that look alike both go back */
    int v[] = {5, 5, 118};
    Part r = make(v, 3);
    r.notes[1].pitch = r.notes[0].pitch;                                  /* identical twins */
    int b3[3] = {5, 5, 118};
    quantize_note_on(&r, 120, NULL, 0);
    CHECK(qmem_record(&m, &r, b3) && m.n == 3);                           /* both twins are remembered */
    int only[] = {2};
    CHECK(qmem_restore(&m, &r, only, 1) == 1 && r.notes[2].tick == 118 && r.notes[0].tick == 0);
    CHECK(qmem_restore(&m, &r, NULL, 0) == 2 && r.notes[0].tick == 5 && r.notes[1].tick == 5);
    qmem_free(&m);
    drop(&r);
    drop(&q);
}

int main(void) {
    test_undo_quantize();
    test_lengths();
    test_values();
    test_note_on();
    test_over();
    test_iterative();
    test_delete_doubles();
    test_swing();
    return finish();
}
