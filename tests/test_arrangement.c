#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/arrangement.h"

/* Three tracks: A has two parts (0..1000 with notes at 0, 400, 900; 2000..2500), B has one (0..1000),
 * C is empty. */
static Song make(void) {
    Song s;
    song_init(&s, 480);
    Track *a = song_add_track(&s, "A", 0), *b = song_add_track(&s, "B", 1);
    song_add_track(&s, "C", 2);
    Part *p = track_add_part(a, 0, 1000, "a1");
    part_add_note(p, (Note){0, 100, 60, 90, 0});
    part_add_note(p, (Note){400, 700, 62, 90, 0});       /* held across 1000? ends at 1100: beyond the part */
    part_add_note(p, (Note){900, 50, 64, 90, 0});
    part_add_event(p, (Event){200, 3, {0xB0, 7, 100}});
    part_add_event(p, (Event){950, 3, {0xB0, 10, 64}});
    p = track_add_part(a, 2000, 500, "a2");
    part_add_note(p, (Note){10, 20, 70, 80, 0});
    p = track_add_part(b, 0, 1000, "b1");
    part_add_note(p, (Note){0, 100, 50, 90, 1});
    return s;
}

static int total_notes(const Song *s) {
    int n = 0;
    for (int t = 0; t < s->ntracks; t++) for (int p = 0; p < s->tracks[t].nparts; p++) n += s->tracks[t].parts[p].nnotes;
    return n;
}

static void test_tracks(void) {
    Song s = make();
    CHECK(arr_ensure_tracks(&s, 2) && s.ntracks == 3);                  /* already enough */
    CHECK(arr_ensure_tracks(&s, 12) && s.ntracks == 12);
    CHECK(strcmp(s.tracks[3].name, "Track 4") == 0 && s.tracks[3].channel == 3);
    CHECK(s.tracks[9].channel != 9 && s.tracks[8].channel == 8);         /* the drum channel is skipped */
    for (int i = 3; i < s.ntracks; i++) CHECK(s.tracks[i].channel != 9);
    song_free(&s);

    s = make();
    CHECK(!arr_delete_track(&s, -1) && !arr_delete_track(&s, 3) && s.ntracks == 3);
    CHECK(arr_delete_track(&s, 0) && s.ntracks == 2 && strcmp(s.tracks[0].name, "B") == 0 && s.tracks[0].nparts == 1);
    CHECK(strcmp(s.tracks[1].name, "C") == 0);
    CHECK(arr_delete_track(&s, 1) && arr_delete_track(&s, 0) && s.ntracks == 0);
    CHECK(!arr_delete_track(&s, 0));
    song_free(&s);

    s = make();
    CHECK(arr_move_track(&s, 0, 2) == 2);                                /* A goes to the end */
    CHECK(strcmp(s.tracks[0].name, "B") == 0 && strcmp(s.tracks[1].name, "C") == 0 && strcmp(s.tracks[2].name, "A") == 0);
    CHECK(s.tracks[2].nparts == 2);
    CHECK(arr_move_track(&s, 2, 0) == 0 && strcmp(s.tracks[0].name, "A") == 0 && strcmp(s.tracks[1].name, "B") == 0);
    CHECK(arr_move_track(&s, 1, 1) == 1 && arr_move_track(&s, 5, 0) == -1 && arr_move_track(&s, 0, -1) == -1);
    song_free(&s);

    s = make();
    s.tracks[0].mute = 1;
    int before = total_notes(&s);
    CHECK(arr_duplicate_track(&s, 0) == 1 && s.ntracks == 4);
    CHECK(strcmp(s.tracks[1].name, "A copy") == 0 && s.tracks[1].nparts == 2 && s.tracks[1].mute);
    CHECK(total_notes(&s) == before + 4);
    s.tracks[1].parts[0].notes[0].pitch = 1;                             /* the copy is deep */
    CHECK(s.tracks[0].parts[0].notes[0].pitch == 60);
    CHECK(strcmp(s.tracks[2].name, "B") == 0);                           /* the rest shifted down */
    CHECK(arr_duplicate_track(&s, 9) == -1);
    song_free(&s);

    s = make();
    arr_set_track_channel(&s.tracks[0], 5);
    CHECK(s.tracks[0].channel == 5);
    CHECK(s.tracks[0].parts[0].notes[0].channel == 5 && s.tracks[0].parts[1].notes[0].channel == 5);
    CHECK(s.tracks[0].parts[0].events[0].b[0] == 0xB5 && s.tracks[0].parts[0].events[1].b[0] == 0xB5);
    CHECK(s.tracks[1].parts[0].notes[0].channel == 1);                   /* other tracks untouched */
    part_add_event(&s.tracks[0].parts[0], (Event){0, 2, {0xC3, 9, 0}});    /* program change: channel too */
    part_add_event(&s.tracks[0].parts[0], (Event){0, 3, {0xF0, 1, 2}});    /* not a channel message: left alone */
    arr_set_track_channel(&s.tracks[0], 0x1F);                           /* masked to 0-15 */
    CHECK(s.tracks[0].channel == 15 && s.tracks[0].parts[0].events[2].b[0] == 0xCF);
    CHECK(s.tracks[0].parts[0].events[3].b[0] == 0xF0);
    song_free(&s);
}

static void test_delete_and_new(void) {
    Song s = make();
    CHECK(arr_new_part(&s.tracks[2], 960, 1920, "new") == 0 && s.tracks[2].nparts == 1);
    CHECK(s.tracks[2].parts[0].start == 960 && s.tracks[2].parts[0].length == 1920);
    CHECK(arr_new_part(&s.tracks[2], -50, 0, "x") == 1 && s.tracks[2].parts[1].start == 0 && s.tracks[2].parts[1].length == 1);

    PartRef refs[] = {{0, 1}, {0, 0}, {0, 1}, {1, 0}, {9, 0}, {0, 7}};   /* out of order, a duplicate and two bad ones */
    CHECK(arr_delete_parts(&s, refs, 6) == 3);
    CHECK(s.tracks[0].nparts == 0 && s.tracks[1].nparts == 0 && s.tracks[2].nparts == 2);
    CHECK(arr_delete_parts(&s, refs, 6) == 0);
    CHECK(arr_delete_parts(&s, NULL, 0) == 0);
    song_free(&s);
}

static void test_move_and_copy(void) {
    Song s = make();
    int notes = total_notes(&s);
    PartRef out[2];

    /* move a part later on its own track, and down a track */
    PartRef one[] = {{0, 0}};
    CHECK(arr_move_parts(&s, one, 1, 500, 0, 0, out) == 1);
    CHECK(s.tracks[0].nparts == 2 && s.tracks[0].parts[1].start == 500 && out[0].track == 0 && out[0].part == 1);
    CHECK(strcmp(s.tracks[0].parts[1].name, "a1") == 0 && s.tracks[0].parts[1].nnotes == 3);
    CHECK(s.tracks[0].parts[1].notes[1].tick == 400);                    /* notes are relative: untouched */
    CHECK(total_notes(&s) == notes);

    PartRef down[] = {{0, 1}};
    CHECK(arr_move_parts(&s, down, 1, 0, 2, 0, out) == 1);               /* two tracks down: C */
    CHECK(s.tracks[0].nparts == 1 && s.tracks[2].nparts == 1 && out[0].track == 2 && out[0].part == 0);
    CHECK(s.tracks[2].parts[0].start == 500);
    song_free(&s);

    /* copy leaves the original, and a copy is independent */
    s = make();
    notes = total_notes(&s);
    CHECK(arr_move_parts(&s, one, 1, 0, 2, 1, out) == 1);
    CHECK(s.tracks[0].nparts == 2 && s.tracks[2].nparts == 1 && total_notes(&s) == notes + 3);
    s.tracks[2].parts[0].notes[0].pitch = 1;
    CHECK(s.tracks[0].parts[0].notes[0].pitch == 60);
    song_free(&s);

    /* clamps: not before tick 0, not above the first track; the whole group clamps together */
    s = make();
    PartRef two[] = {{0, 1}, {1, 0}};                                    /* a2 at 2000 on A, b1 at 0 on B */
    CHECK(arr_move_parts(&s, two, 2, -5000, -5, 0, out) == 2);
    CHECK(s.ntracks == 3);
    int a2_start = -1, b1_start = -1, a2_track = -1, b1_track = -1;
    for (int i = 0; i < 2; i++) {
        const Part *p = &s.tracks[out[i].track].parts[out[i].part];
        if (strcmp(p->name, "a2") == 0) { a2_start = p->start; a2_track = out[i].track; }
        if (strcmp(p->name, "b1") == 0) { b1_start = p->start; b1_track = out[i].track; }
    }
    CHECK(b1_start == 0 && a2_start == 2000);                            /* b1 was at 0, so the whole group could not move left */
    CHECK(a2_track == 0 && b1_track == 1);                               /* A is the top track: the group could not move up either */
    song_free(&s);

    /* the group keeps its shape: moving two down one track; tracks are created below the last */
    s = make();
    CHECK(arr_move_parts(&s, two, 2, 100, 2, 0, out) == 2);
    CHECK(s.ntracks == 4 && strcmp(s.tracks[3].name, "Track 4") == 0);
    CHECK(out[0].track == 2 && out[1].track == 3);                       /* A->C, B->the new track */
    CHECK(s.tracks[out[0].track].parts[out[0].part].start == 2100 && s.tracks[out[1].track].parts[out[1].part].start == 100);
    CHECK(s.tracks[0].nparts == 1 && s.tracks[1].nparts == 0);
    song_free(&s);

    /* moving within a track keeps the order of the survivors consistent */
    s = make();
    PartRef both[] = {{0, 0}, {0, 1}};
    CHECK(arr_move_parts(&s, both, 2, 3000, 0, 0, out) == 2);
    CHECK(s.tracks[0].nparts == 2 && s.tracks[0].parts[0].start == 3000 && s.tracks[0].parts[1].start == 5000);
    CHECK(out[0].part == 0 && out[1].part == 1);
    CHECK(arr_move_parts(&s, NULL, 0, 1, 1, 0, NULL) == 0);
    PartRef bad[] = {{7, 7}};
    CHECK(arr_move_parts(&s, bad, 1, 1, 1, 0, NULL) == 0);
    song_free(&s);
}

static void test_repeat(void) {
    Song s = make();
    PartRef one[] = {{0, 0}};
    CHECK(arr_repeat_parts(&s, one, 1, 3) == 3 && s.tracks[0].nparts == 5);
    CHECK(s.tracks[0].parts[0].start == 0);                              /* the original keeps its index */
    CHECK(s.tracks[0].parts[2].start == 1000 && s.tracks[0].parts[3].start == 2000 && s.tracks[0].parts[4].start == 3000);
    CHECK(s.tracks[0].parts[3].nnotes == 3);
    CHECK(arr_repeat_parts(&s, one, 1, 0) == 0 && arr_repeat_parts(&s, one, 1, -2) == 0);
    PartRef two[] = {{0, 0}, {1, 0}};
    CHECK(arr_repeat_parts(&s, two, 2, 1) == 2 && s.tracks[1].nparts == 2 && s.tracks[1].parts[1].start == 1000);
    song_free(&s);
}

static void test_split(void) {
    Song s = make();
    PartRef one[] = {{0, 0}};
    CHECK(arr_split_parts(&s, one, 1, 500) == 1 && s.tracks[0].nparts == 3);
    const Part *left = &s.tracks[0].parts[0], *right = &s.tracks[0].parts[2];
    CHECK(left->start == 0 && left->length == 500 && right->start == 500 && right->length == 500);
    CHECK(strcmp(right->name, "a1") == 0);
    CHECK(left->nnotes == 2 && right->nnotes == 1);                      /* 0 and 400 stay; 900 goes */
    CHECK(left->notes[1].tick == 400 && left->notes[1].length == 700);   /* the held note keeps its length */
    CHECK(right->notes[0].tick == 400 && right->notes[0].pitch == 64);   /* 900 - 500 */
    CHECK(left->nevents == 1 && right->nevents == 1 && left->events[0].tick == 200 && right->events[0].tick == 450);
    CHECK(total_notes(&s) == 3 + 1 + 1);

    CHECK(arr_split_parts(&s, one, 1, 0) == 0 && arr_split_parts(&s, one, 1, 500) == 0);   /* not strictly inside */
    CHECK(arr_split_parts(&s, one, 1, 5000) == 0 && s.tracks[0].nparts == 3);
    PartRef both[] = {{0, 0}, {1, 0}};
    CHECK(arr_split_parts(&s, both, 2, 250) == 2 && s.tracks[0].nparts == 4 && s.tracks[1].nparts == 2);
    CHECK(s.tracks[1].parts[0].length == 250 && s.tracks[1].parts[1].start == 250 && s.tracks[1].parts[1].length == 750);
    song_free(&s);
}

static void test_glue(void) {
    Song s = make();
    int notes = total_notes(&s);
    PartRef refs[] = {{0, 1}, {0, 0}};                                   /* any order */
    CHECK(arr_glue_parts(&s, refs, 2) == 1 && s.tracks[0].nparts == 1);
    const Part *g = &s.tracks[0].parts[0];
    CHECK(g->start == 0 && g->length == 2500 && g->nnotes == 4 && total_notes(&s) == notes);
    CHECK(strcmp(g->name, "a1") == 0);                                   /* the earliest part's name */
    int found = 0;
    for (int i = 0; i < g->nnotes; i++) if (g->notes[i].pitch == 70) { found = g->notes[i].tick == 2010; }
    CHECK(found);                                                        /* a2's note at 10 is 2010 in the whole */
    CHECK(g->nevents == 2);
    PartRef lone[] = {{0, 0}};
    CHECK(arr_glue_parts(&s, lone, 1) == 0);                             /* one part has nothing to join */
    PartRef across[] = {{0, 0}, {1, 0}};
    CHECK(arr_glue_parts(&s, across, 2) == 0 && s.tracks[0].nparts == 1 && s.tracks[1].nparts == 1);   /* never across tracks */
    song_free(&s);

    /* the parts need not touch; the result spans the gap, and starts at the earliest */
    s = make();
    s.tracks[0].parts[0].start = 600;                                    /* a1 now 600..1600; a2 2000..2500 */
    PartRef two[] = {{0, 0}, {0, 1}};
    CHECK(arr_glue_parts(&s, two, 2) == 1 && s.tracks[0].parts[0].start == 600 && s.tracks[0].parts[0].length == 1900);
    song_free(&s);

    /* three on one track and one on another in the same call */
    s = make();
    track_add_part(&s.tracks[0], 3000, 100, "a3");
    track_add_part(&s.tracks[1], 5000, 100, "b2");
    PartRef many[] = {{0, 0}, {0, 1}, {0, 2}, {1, 0}, {1, 1}};
    CHECK(arr_glue_parts(&s, many, 5) == 3 && s.tracks[0].nparts == 1 && s.tracks[1].nparts == 1);
    CHECK(s.tracks[0].parts[0].length == 3100 && s.tracks[1].parts[0].length == 5100);
    song_free(&s);
}

static void test_clipboard(void) {
    Song s = make();
    Clip clip;
    memset(&clip, 0, sizeof clip);
    PartRef refs[] = {{0, 1}, {1, 0}};                                   /* a2 (track 0, start 2000), b1 (track 1, start 0) */
    CHECK(clip_copy(&clip, &s, refs, 2) && clip.n == 2 && clip.min_track == 0 && clip.min_start == 0);
    PartRef out[2];
    int notes = total_notes(&s);

    /* paste: the earliest part lands on the tick, the first track's part on the track, the rest relative */
    CHECK(clip_paste(&clip, &s, 5000, 1, out) == 2);
    CHECK(total_notes(&s) == notes + 2);
    for (int i = 0; i < 2; i++) {
        const Part *p = &s.tracks[out[i].track].parts[out[i].part];
        if (strcmp(p->name, "a2") == 0) CHECK(out[i].track == 1 && p->start == 7000);      /* kept its offset from the earliest */
        if (strcmp(p->name, "b1") == 0) CHECK(out[i].track == 2 && p->start == 5000);
    }

    /* the clipboard is independent of the song: edits and deletes do not touch it */
    s.tracks[0].parts[1].notes[0].pitch = 1;
    PartRef kill[] = {{0, 1}};
    arr_delete_parts(&s, kill, 1);
    CHECK(clip.items[0].part.notes[0].pitch == 70 || clip.items[1].part.notes[0].pitch == 70);

    /* pasting below the last track creates tracks; pasting again is fine; a bad track is refused */
    int tracks = s.ntracks;
    CHECK(clip_paste(&clip, &s, 0, tracks, NULL) == 2 && s.ntracks == tracks + 2);
    CHECK(clip_paste(&clip, &s, 0, -1, NULL) == 0);
    Clip empty;
    memset(&empty, 0, sizeof empty);
    CHECK(clip_paste(&empty, &s, 0, 0, NULL) == 0);

    /* copying again replaces the contents; an empty selection leaves a valid empty clip */
    CHECK(clip_copy(&clip, &s, refs, 0) && clip.n == 0);
    CHECK(clip_copy(&clip, &s, (PartRef[]){{0, 0}}, 1) && clip.n == 1 && clip.min_start == 0);
    clip_free(&clip);
    clip_free(&empty);
    CHECK(clip.n == 0 && clip.items == NULL);
    song_free(&s);
}

static void test_merge_song(void) {
    Song dst = make();                                             /* 480 ppqn, three tracks */
    dst.tempos[0].bpm = 100.0;
    Song src;
    song_init(&src, 960);                                         /* a finer resolution: its ticks are halved */
    src.tempos[0].bpm = 150.0;                                    /* ... and its tempo is ignored */
    Track *x = song_add_track(&src, "X", 4), *y = song_add_track(&src, "Y", 5);
    Part *px = track_add_part(x, 1920, 960, "px");
    part_add_note(px, (Note){0, 480, 60, 90, 4});
    part_add_note(px, (Note){101, 3, 62, 90, 4});                  /* 101 -> 50.5 -> 51; length 3 -> 1.5 -> 2 */
    part_add_event(px, (Event){200, 3, {0xB4, 7, 80}});
    y->mute = 1;
    track_add_part(y, 0, 1, "tiny");                               /* length 1 stays at least 1 */
    int notes = total_notes(&dst);

    CHECK(arr_merge_song(&dst, &src) == 2 && dst.ntracks == 5);
    CHECK(strcmp(dst.tracks[3].name, "X") == 0 && strcmp(dst.tracks[4].name, "Y") == 0 && dst.tracks[3].channel == 4);
    CHECK(dst.tracks[4].mute && !dst.tracks[3].mute);
    const Part *p = &dst.tracks[3].parts[0];
    CHECK(p->start == 960 && p->length == 480 && p->nnotes == 2 && p->nevents == 1);
    CHECK(p->notes[0].tick == 0 && p->notes[0].length == 240 && p->notes[1].tick == 51 && p->notes[1].length == 2);
    CHECK(p->events[0].tick == 100 && p->events[0].b[0] == 0xB4);
    CHECK(dst.tracks[4].parts[0].length == 1 && total_notes(&dst) == notes + 2);
    CHECK(dst.ppqn == 480 && dst.ntempos == 1 && dst.tempos[0].bpm > 99.9 && dst.tempos[0].bpm < 100.1);
    CHECK(strcmp(dst.tracks[0].name, "A") == 0 && dst.tracks[0].parts[0].nnotes == 3);        /* the existing tracks are untouched */

    /* the copy is independent of the source */
    p = &dst.tracks[3].parts[0];
    src.tracks[0].parts[0].notes[0].pitch = 1;
    CHECK(p->notes[0].pitch == 60);
    song_free(&src);
    song_free(&dst);

    /* a coarser source is scaled up; an equal one is copied as it is; an empty one adds nothing */
    Song coarse;
    song_init(&coarse, 96);
    part_add_note(track_add_part(song_add_track(&coarse, "c", 0), 96, 192, "p"), (Note){24, 48, 60, 90, 0});
    dst = make();
    CHECK(arr_merge_song(&dst, &coarse) == 1);
    CHECK(dst.tracks[3].parts[0].start == 480 && dst.tracks[3].parts[0].length == 960 &&
          dst.tracks[3].parts[0].notes[0].tick == 120 && dst.tracks[3].parts[0].notes[0].length == 240);
    Song same = make();
    CHECK(arr_merge_song(&dst, &same) == 3 && dst.ntracks == 7 && dst.tracks[4].parts[0].nnotes == 3 && dst.tracks[4].parts[0].start == 0);
    Song nothing;
    song_init(&nothing, 480);
    CHECK(arr_merge_song(&dst, &nothing) == 0 && dst.ntracks == 7);
    song_free(&nothing);
    song_free(&same);
    song_free(&coarse);
    song_free(&dst);

    /* merging into an empty song, and a song merged into itself, both work */
    Song empty;
    song_init(&empty, 480);
    Song base = make();
    CHECK(arr_merge_song(&empty, &base) == 3 && empty.ntracks == 3 && total_notes(&empty) == total_notes(&base));
    CHECK(arr_merge_song(&empty, &empty) == 3 && empty.ntracks == 6);       /* the source's track count is read once, up front */
    song_free(&empty);
    song_free(&base);
}

int main(void) {
    test_tracks();
    test_delete_and_new();
    test_move_and_copy();
    test_repeat();
    test_split();
    test_glue();
    test_clipboard();
    test_merge_song();
    return finish();
}
