#include <math.h>
#include <stdio.h>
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
    s.tracks[0].drum = 1;
    s.tracks[0].swing = 66;
    s.tracks[0].swing_grid = 2;
    s.tracks[0].latency_ms = 40;
    s.tracks[0].play.transpose = 3;
    snprintf(s.tracks[0].port, sizeof s.tracks[0].port, "Synth A");
    snprintf(s.tracks[0].input, sizeof s.tracks[0].input, "Keys B");
    CHECK(arr_duplicate_track(&s, 0) == 1 && s.ntracks == 4);
    CHECK(s.tracks[1].drum == 1 && s.tracks[1].swing == 66 && s.tracks[1].swing_grid == 2 && s.tracks[1].latency_ms == 40 && s.tracks[1].play.transpose == 3);
    CHECK(strcmp(s.tracks[1].port, "Synth A") == 0 && strcmp(s.tracks[1].input, "Keys B") == 0);                          /* a copy is the same kind of track, on the same output */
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

/* Crossfading regions that only touch: the earlier runs on into its file for the length, the overlap gets an equal-power crossfade; with no file left, short fades; a gap is left alone. */
static double fake_file_seconds(void *ud, const char *name) { (void)name; return *(double *)ud; }

static void test_crossfade_touching(void) {
    Song s;
    song_init(&s, 480);                                             /* 120 bpm: 960 ticks a second */
    Track *t = song_add_track(&s, "A", 0);
    t->audio = 1;
    Part *a = track_add_part(t, 0, 1920, "a"), *b;
    snprintf(a->file, sizeof a->file, "Audio/x.wav");
    b = track_add_part(t, 1920, 1920, "b");                         /* touches a's end */
    snprintf(b->file, sizeof b->file, "Audio/x.wav");
    b->fade_in_us = 5000;
    Part *c = track_add_part(t, 4800, 960, "c");                    /* a gap after b */
    snprintf(c->file, sizeof c->file, "Audio/x.wav");
    PartRef all[3] = {{0, 2}, {0, 0}, {0, 1}};                       /* (not in order) */
    double long_file = 2.5, exact = 2.0;

    CHECK(arr_crossfade_touching(&s, all, 3, 20000, fake_file_seconds, &long_file) == 1);
    a = &t->parts[0]; b = &t->parts[1];
    CHECK(a->length >= 1938 && a->length <= 1940 && a->fade_out_us == 20000 && b->fade_in_us == 20000);          /* 20 ms is 19.2 ticks */
    CHECK(a->fade_out_curve == FADE_EQUAL_POWER && b->fade_in_curve == FADE_EQUAL_POWER && b->start == 1920 && t->parts[2].start == 4800);
    CHECK(t->parts[2].fade_in_us == 0);                                                                          /* the one after the gap is untouched */

    a->length = 1920;                                                                                           /* no material left past a's end: short fades */
    a->fade_out_us = b->fade_in_us = 0;
    CHECK(arr_crossfade_touching(&s, all, 3, 20000, fake_file_seconds, &exact) == 1);
    CHECK(a->length == 1920 && a->fade_out_us == 20000 && b->fade_in_us == 20000 && a->fade_out_curve == FADE_LINEAR && b->fade_in_curve == FADE_LINEAR);

    CHECK(arr_crossfade_touching(&s, all, 1, 20000, fake_file_seconds, &long_file) == 0);                       /* one region alone has nothing to cross with */
    CHECK(arr_crossfade_touching(&s, (PartRef[]){{0, 0}, {0, 2}}, 2, 20000, fake_file_seconds, &long_file) == 0);   /* a gap */
    song_free(&s);
    Song m;
    song_init(&m, 480);
    Track *mt = song_add_track(&m, "M", 0);
    track_add_part(mt, 0, 100, "x");
    track_add_part(mt, 100, 100, "y");
    CHECK(arr_crossfade_touching(&m, (PartRef[]){{0, 0}, {0, 1}}, 2, 20000, fake_file_seconds, &long_file) == 0);    /* MIDI parts are not regions */
    song_free(&m);
}

/* The volume and pan points under an audio region go with it: moved, copied, repeated, cut and pasted, and removed when it is deleted. */
static int lane_has(const Track *t, int k, int tick, int value) {
    for (int i = 0; i < t->nautom[k]; i++) if (t->autom[k][i].tick == tick && t->autom[k][i].value == value) return 1;
    return 0;
}

static Song travel_song(void) {
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "A", 0);
    t->audio = 1;
    song_add_track(&s, "B", 1)->audio = 1;
    track_add_part(t, 1000, 2000, "r");                              /* 1000..3000 */
    track_auto_set(t, AUTO_VOLUME, 500, -100);                       /* before it */
    track_auto_set(t, AUTO_VOLUME, 1200, -50);
    track_auto_set(t, AUTO_VOLUME, 2000, -20);
    track_auto_set(t, AUTO_VOLUME, 3500, -10);                       /* after it */
    track_auto_set(t, AUTO_PAN, 1500, 40);
    return s;
}

static void test_audio_automation_travels(void) {
    Song s = travel_song();
    Track *t = &s.tracks[0];
    /* a move: the points under it go, the others stay */
    PartRef out[1];
    CHECK(arr_move_parts(&s, &(PartRef){0, 0}, 1, 5000, 0, 0, out) == 1);
    t = &s.tracks[0];
    CHECK(t->nparts == 1 && t->parts[0].start == 6000);
    CHECK(lane_has(t, AUTO_VOLUME, 6200, -50) && lane_has(t, AUTO_VOLUME, 7000, -20) && lane_has(t, AUTO_PAN, 6500, 40));
    CHECK(lane_has(t, AUTO_VOLUME, 500, -100) && lane_has(t, AUTO_VOLUME, 3500, -10) && t->nautom[AUTO_VOLUME] == 4 && t->nautom[AUTO_PAN] == 1);
    /* a copy to another track: the original's stay, the copy has its own */
    CHECK(arr_move_parts(&s, &(PartRef){0, 0}, 1, 0, 1, 1, out) == 1);
    CHECK(lane_has(&s.tracks[0], AUTO_VOLUME, 6200, -50) && lane_has(&s.tracks[1], AUTO_VOLUME, 6200, -50) && lane_has(&s.tracks[1], AUTO_VOLUME, 7000, -20) && lane_has(&s.tracks[1], AUTO_PAN, 6500, 40));
    CHECK(s.tracks[1].nautom[AUTO_VOLUME] == 2);
    /* a move onto points that are there: they are replaced, not mixed with */
    track_auto_set(&s.tracks[1], AUTO_VOLUME, 7500, -33);            /* inside where it will land */
    track_auto_set(&s.tracks[1], AUTO_VOLUME, 6000, -44);            /* at the very start of it */
    CHECK(arr_move_parts(&s, &(PartRef){0, 0}, 1, 1000, 1, 0, out) == 1);          /* from track 0, 6000..8000, to track 1 at 7000..9000 */
    CHECK(!lane_has(&s.tracks[1], AUTO_VOLUME, 7500, -33) && lane_has(&s.tracks[1], AUTO_VOLUME, 6000, -44) && lane_has(&s.tracks[1], AUTO_VOLUME, 7200, -50));
    CHECK(s.tracks[0].nautom[AUTO_VOLUME] == 2 && s.tracks[0].nautom[AUTO_PAN] == 0);   /* what was under it left the first track with it */
    song_free(&s);

    /* repeat: each copy has the automation, shifted by its length */
    s = travel_song();
    CHECK(arr_repeat_parts(&s, &(PartRef){0, 0}, 1, 2) == 2);
    t = &s.tracks[0];
    CHECK(lane_has(t, AUTO_VOLUME, 1200, -50) && lane_has(t, AUTO_VOLUME, 3200, -50) && lane_has(t, AUTO_VOLUME, 5200, -50) && lane_has(t, AUTO_PAN, 3500, 40) && lane_has(t, AUTO_PAN, 5500, 40));
    song_free(&s);

    /* delete: the region's points go, the rest stay */
    s = travel_song();
    CHECK(arr_delete_parts(&s, &(PartRef){0, 0}, 1) == 1);
    t = &s.tracks[0];
    CHECK(t->nparts == 0 && t->nautom[AUTO_VOLUME] == 2 && lane_has(t, AUTO_VOLUME, 500, -100) && lane_has(t, AUTO_VOLUME, 3500, -10) && t->nautom[AUTO_PAN] == 0);
    song_free(&s);

    /* the clipboard: copy takes the points, paste puts them where the region lands */
    s = travel_song();
    Clip clip;
    memset(&clip, 0, sizeof clip);
    CHECK(clip_copy(&clip, &s, &(PartRef){0, 0}, 1));
    PartRef placed[1];
    CHECK(clip_paste(&clip, &s, 10000, 1, placed) == 1);
    CHECK(lane_has(&s.tracks[1], AUTO_VOLUME, 10200, -50) && lane_has(&s.tracks[1], AUTO_VOLUME, 11000, -20) && lane_has(&s.tracks[1], AUTO_PAN, 10500, 40));
    CHECK(s.tracks[0].nautom[AUTO_VOLUME] == 4);                              /* (copy: the original's are still there) */
    clip_free(&clip);
    song_free(&s);

    /* a MIDI part has none of this */
    Song m;
    song_init(&m, 480);
    track_add_part(song_add_track(&m, "M", 0), 0, 480, "p");
    CHECK(arr_move_parts(&m, &(PartRef){0, 0}, 1, 960, 0, 0, out) == 1 && m.tracks[0].nautom[AUTO_VOLUME] == 0);
    song_free(&m);
}

/* Merging one part's notes into another (Alt-drag one onto the other): at the drop position, the target growing to hold them, Replace clearing the range first. */
static void test_merge_part(void) {
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "A", 0);
    Part *a = track_add_part(t, 0, 1920, "a");
    part_add_note(a, (Note){0, 240, 60, 90, 0});
    part_add_note(a, (Note){960, 240, 62, 90, 0});
    part_add_event(a, (Event){480, 3, {0xB0, 7, 99}});
    Part *b = track_add_part(t, 4000, 3840, "b");
    part_add_note(b, (Note){100, 100, 40, 80, 0});
    part_add_note(b, (Note){1000, 100, 41, 80, 0});
    Track *au = song_add_track(&s, "Audio", 0);
    au->audio = 1;
    track_add_part(au, 0, 1920, "r");

    /* the target: the part holding the middle of where the source would land */
    CHECK(arr_merge_target(&s, (PartRef){0, 0}, 0, 4000) == 1);             /* dropped 4000 ticks on: its middle (4960) is in b */
    CHECK(arr_merge_target(&s, (PartRef){0, 0}, 0, 0) == -1);               /* where it is: only itself is there */
    CHECK(arr_merge_target(&s, (PartRef){0, 0}, 0, 20000) == -1);           /* nothing there */
    CHECK(arr_merge_target(&s, (PartRef){0, 0}, 1, 0) == -1 && arr_merge_target(&s, (PartRef){1, 0}, 0, 4000) == -1);       /* audio is not merged into or from */

    /* 4000 + 0 lands the source's start on b's start: its notes at b's 0 and 960, the event at 480; the source stays */
    CHECK(arr_merge_part(&s, (PartRef){0, 0}, 0, 1, 4000, 0));
    b = &s.tracks[0].parts[1];
    CHECK(s.tracks[0].nparts == 2 && s.tracks[0].parts[0].nnotes == 2 && b->start == 4000 && b->length == 3840 && b->nnotes == 4 && b->nevents == 1);
    int has0 = 0, has960 = 0;
    for (int i = 0; i < b->nnotes; i++) { if (b->notes[i].pitch == 60) has0 = b->notes[i].tick == 0; if (b->notes[i].pitch == 62) has960 = b->notes[i].tick == 960; }
    CHECK(has0 && has960 && b->events[0].tick == 480 && b->events[0].b[2] == 99);

    /* dropped so that it begins before the target: the target grows to the left, its own notes staying where they are in time */
    CHECK(arr_merge_part(&s, (PartRef){0, 0}, 0, 1, 3000, 0));
    b = &s.tracks[0].parts[1];
    CHECK(b->start == 3000 && b->length == 4840);
    int old_note = -1;
    for (int i = 0; i < b->nnotes; i++) if (b->notes[i].pitch == 40) old_note = b->notes[i].tick;
    CHECK(old_note == 1100);                                                /* 4000 + 100 - 3000 */

    /* Replace: what the target has where the source lands goes first */
    Song r;
    song_init(&r, 480);
    Track *rt = song_add_track(&r, "A", 0);
    Part *ra = track_add_part(rt, 0, 960, "a");
    part_add_note(ra, (Note){0, 100, 70, 90, 0});
    Part *rb = track_add_part(rt, 2000, 3000, "b");
    part_add_note(rb, (Note){100, 50, 50, 80, 0});            /* inside the range the source will cover (0..960 from 2000) */
    part_add_note(rb, (Note){2000, 50, 51, 80, 0});           /* outside it */
    CHECK(arr_merge_part(&r, (PartRef){0, 0}, 0, 1, 2000, 1));
    rb = &r.tracks[0].parts[1];
    int kept = 0, replaced = 0;
    for (int i = 0; i < rb->nnotes; i++) { if (rb->notes[i].pitch == 51) kept = 1; if (rb->notes[i].pitch == 50) replaced = 1; }
    CHECK(rb->nnotes == 2 && kept && !replaced);                             /* the new note, and the one beyond the range */

    /* a looped source is merged as it plays (its repeats made real), and bad arguments change nothing */
    Part *loop = &s.tracks[0].parts[0];
    loop->length = 3840;
    loop->loop_len = 1920;
    CHECK(arr_merge_part(&s, (PartRef){0, 0}, 0, 1, 4000, 0));
    CHECK(!arr_merge_part(&s, (PartRef){0, 0}, 0, 0, 0, 0) && !arr_merge_part(&s, (PartRef){0, 5}, 0, 1, 0, 0) && !arr_merge_part(&s, (PartRef){0, 0}, 1, 0, 0, 0));
    song_free(&r);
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

    /* an audio region keeps its length in seconds under the destination's tempo, and starts at the same tick */
    Song fast, slow = make();
    slow.tempos[0].bpm = 100.0;
    song_init(&fast, 480);
    fast.tempos[0].bpm = 150.0;
    Track *au = song_add_track(&fast, "Audio", 0);
    au->audio = 1;
    Part *ap = track_add_part(au, 960, 1920, "r");                 /* four beats at 150 bpm: 1.6 s */
    snprintf(ap->file, sizeof ap->file, "Audio/r.wav");
    ap->loop_len = 480;                                            /* a beat: 0.4 s */
    CHECK(arr_merge_song(&slow, &fast) == 1);
    const Part *ar = &slow.tracks[3].parts[0];
    CHECK(slow.tracks[3].audio && ar->start == 960 && ar->length >= 1279 && ar->length <= 1281 && ar->loop_len >= 319 && ar->loop_len <= 321);
    CHECK(strcmp(ar->file, "Audio/r.wav") == 0);
    song_free(&fast);
    song_free(&slow);

    /* merging into an empty song, and a song merged into itself, both work */
    Song empty;
    song_init(&empty, 480);
    Song base = make();
    CHECK(arr_merge_song(&empty, &base) == 3 && empty.ntracks == 3 && total_notes(&empty) == total_notes(&base));
    CHECK(arr_merge_song(&empty, &empty) == 3 && empty.ntracks == 6);       /* the source's track count is read once, up front */
    song_free(&empty);
    song_free(&base);
}

/* -- resize and loop ------------------------------------------------------------------------------------ */

static int count_status(const Event *m, int n, int status) {
    int c = 0;
    for (int i = 0; i < n; i++) if ((m[i].b[0] & 0xF0) == status) c++;
    return c;
}

static void test_resize(void) {
    Song s = make();
    PartRef a1 = {0, 0}, both[] = {{0, 0}, {1, 0}};
    Event *m;
    int n;

    /* shortening hides what is past the end, without losing it */
    CHECK(arr_resize_parts(&s, &a1, 1, -500) == 1 && s.tracks[0].parts[0].length == 500 && s.tracks[0].parts[0].start == 0);
    CHECK(s.tracks[0].parts[0].nnotes == 3 && s.tracks[0].parts[0].nevents == 2);                 /* all still there */
    CHECK(part_messages(&s.tracks[0].parts[0], &m, &n) && count_status(m, n, 0x90) == 2);         /* the note at 900 is not played */
    for (int i = 0; i < n; i++) CHECK(m[i].tick <= 500);                                          /* and the one at 400 is cut off at 500 */
    free(m);
    CHECK(arr_resize_parts(&s, &a1, 1, 500) == 1 && s.tracks[0].parts[0].length == 1000);
    CHECK(part_messages(&s.tracks[0].parts[0], &m, &n) && count_status(m, n, 0x90) == 3);         /* back again */
    free(m);

    /* never below a tick, several parts at once, a no-change reports nothing */
    CHECK(arr_resize_parts(&s, both, 2, -100000) == 2);
    CHECK(s.tracks[0].parts[0].length == 1 && s.tracks[1].parts[0].length == 1);
    CHECK(arr_resize_parts(&s, both, 2, -5) == 0 && arr_resize_parts(&s, both, 2, 0) == 0);
    CHECK(arr_resize_parts(&s, both, 2, 1000) == 2 && s.tracks[0].parts[0].length == 1001);
    PartRef bad = {9, 9};
    CHECK(arr_resize_parts(&s, &bad, 1, 10) == 0 && arr_loop_parts(&s, &bad, 1, 10) == 0);
    CHECK(arr_resize_parts(&s, &a1, 1, 2000000000) == 1 && s.tracks[0].parts[0].length > 0);      /* no overflow */
    song_free(&s);
}

static void test_loop(void) {
    Song s = make();
    PartRef a1 = {0, 0};
    Part *p = &s.tracks[0].parts[0];
    Event *m;
    int n;

    /* extending by loop repeats what the part was */
    CHECK(arr_loop_parts(&s, &a1, 1, 2000) == 1 && p->length == 3000 && p->loop_len == 1000 && part_is_looped(p));
    CHECK(p->nnotes == 3 && p->nevents == 2);                                  /* nothing was copied: the part still holds one pass */
    CHECK(part_messages(p, &m, &n) && count_status(m, n, 0x90) == 9 && count_status(m, n, 0x80) == 9);
    CHECK(count_status(m, n, 0xB0) == 6);
    int starts[9], k = 0;
    for (int i = 0; i < n; i++) if ((m[i].b[0] & 0xF0) == 0x90) starts[k++] = m[i].tick;
    CHECK(k == 9 && starts[0] == 0 && starts[1] == 400 && starts[2] == 900 && starts[3] == 1000 && starts[4] == 1400 && starts[8] == 2900);
    /* the note that ran past the pattern (400 + 700 = 1100) stops where the pattern ends, in every pass */
    int ends_ok = 1, offs = 0;
    for (int i = 0; i < n; i++)
        if ((m[i].b[0] & 0xF0) == 0x80) { offs++; if (m[i].b[1] == 62 && m[i].tick % 1000 != 0) ends_ok = 0; }
    CHECK(ends_ok && offs == 9);
    for (int i = 1; i < n; i++) CHECK(m[i - 1].tick <= m[i].tick);              /* still in time order */
    free(m);

    /* the end falling mid-pattern: the last pass is cut, and notes in it are cut off */
    CHECK(arr_resize_parts(&s, &a1, 1, -1500) == 1 && p->length == 1500 && p->loop_len == 1000);
    CHECK(part_messages(p, &m, &n) && count_status(m, n, 0x90) == 5);              /* 3 in pass one; 0 and 400 of pass two (900 is past 1500? no: 1900) */
    for (int i = 0; i < n; i++) CHECK(m[i].tick <= 1500);
    CHECK(count_status(m, n, 0x80) == 5);                                           /* every note ends */
    free(m);

    /* dragging the loop handle back stops at the pattern: it never cuts into the part itself (that is the lower handle's job) */
    CHECK(arr_loop_parts(&s, &a1, 1, -600) == 1 && p->length == 1000);
    CHECK(!part_is_looped(p) && p->loop_len == 1000);                               /* one pass: the loop is not "on" any more */
    CHECK(arr_loop_parts(&s, &a1, 1, -300) == 0 && p->length == 1000);             /* and it stays there */
    CHECK(arr_loop_parts(&s, &a1, 1, -100000) == 0 && p->length == 1000);
    CHECK(part_messages(p, &m, &n) && count_status(m, n, 0x90) == 3 && count_status(m, n, 0x80) == 3);
    free(m);
    CHECK(arr_loop_parts(&s, &a1, 1, 2000) == 1 && p->length == 3000 && p->loop_len == 1000);  /* dragging it out again loops it */
    CHECK(part_messages(p, &m, &n) && count_status(m, n, 0x90) == 3 * 3);                      /* three whole passes of three notes */
    free(m);
    CHECK(arr_loop_parts(&s, &a1, 1, -1500) == 1 && p->length == 1500 && p->loop_len == 1000);   /* back to part of the second pass, no further than one */
    CHECK(arr_loop_parts(&s, &a1, 1, -1500) == 1 && p->length == 1000);

    /* the plain resize leaves a live loop alone and clears a dead one */
    CHECK(arr_loop_parts(&s, &a1, 1, 2900) == 1 && p->length == 3900 && p->loop_len == 1000);
    CHECK(arr_resize_parts(&s, &a1, 1, -3500) == 1 && p->length == 400 && p->loop_len == 1000);
    CHECK(arr_resize_parts(&s, &a1, 1, 600) == 1 && p->length == 1000 && p->loop_len == 0);     /* the dead loop was dropped, not revived */

    /* an empty part loops to nothing and a loop of a single tick is bounded */
    PartRef c = {2, 0};
    CHECK(arr_new_part(&s.tracks[2], 0, 100, "e") == 0);
    CHECK(arr_loop_parts(&s, &c, 1, 5000) == 1 && part_messages(&s.tracks[2].parts[0], &m, &n) && n == 0 && m == NULL);
    Part *tiny = track_add_part(&s.tracks[2], 20000, 1, "tiny");
    part_add_note(tiny, (Note){0, 1, 60, 90, 0});
    part_add_event(tiny, (Event){0, 3, {0xB0, 1, 1}});
    tiny->length = 1;
    PartRef tr = {2, 1};
    CHECK(arr_loop_parts(&s, &tr, 1, 3000000) == 1);
    CHECK(part_messages(tiny, &m, &n) && n > 0 && n <= 3 * 65536 + 1);           /* capped, not three million passes */
    free(m);
    song_free(&s);
}

static void test_loop_edits(void) {
    Song s = make();
    PartRef a1 = {0, 0};
    CHECK(arr_loop_parts(&s, &a1, 1, 1000) == 1);                              /* a1: 0..2000, pattern 1000 */

    /* unlooping makes real copies, exactly what was played */
    Event *before, *after;
    int nb, na;
    CHECK(part_messages(&s.tracks[0].parts[0], &before, &nb));
    CHECK(arr_unloop_parts(&s, &a1, 1) == 1);
    Part *p = &s.tracks[0].parts[0];
    CHECK(p->loop_len == 0 && p->nnotes == 6 && p->nevents == 4 && p->length == 2000);
    CHECK(part_messages(p, &after, &na) && na == nb && memcmp(before, after, (size_t)nb * sizeof *before) == 0);
    free(before);
    free(after);
    CHECK(arr_unloop_parts(&s, &a1, 1) == 0);                                  /* nothing to do the second time */
    PartRef b1 = {1, 0};
    CHECK(arr_unloop_parts(&s, &b1, 1) == 0 && s.tracks[1].parts[0].nnotes == 1);

    /* splitting a looped part cuts real notes, and the two halves play what the whole did */
    Song t = make();
    CHECK(arr_loop_parts(&t, &a1, 1, 1000) == 1);
    Event *whole;
    int nw;
    CHECK(part_messages(&t.tracks[0].parts[0], &whole, &nw));
    CHECK(arr_split_parts(&t, &a1, 1, 1500) == 1);
    CHECK(t.tracks[0].parts[0].length == 1500 && !part_is_looped(&t.tracks[0].parts[0]) && t.tracks[0].parts[0].loop_len == 0);
    CHECK(t.tracks[0].nparts == 3 && t.tracks[0].parts[2].start == 1500 && t.tracks[0].parts[2].length == 500);
    Event *left = NULL, *right = NULL;
    int nl = 0, nr = 0;
    CHECK(part_messages(&t.tracks[0].parts[0], &left, &nl) && part_messages(&t.tracks[0].parts[2], &right, &nr));
    CHECK(count_status(left, nl, 0x90) + count_status(right, nr, 0x90) == count_status(whole, nw, 0x90));
    free(whole); free(left); free(right);

    /* the part's hidden content does not leak into a glue */
    Song g = make();
    PartRef two[] = {{0, 0}, {0, 1}};
    arr_resize_parts(&g, two, 1, -500);                                        /* a1: 0..500: its note at 900 is hidden */
    CHECK(arr_glue_parts(&g, two, 2) == 1 && g.tracks[0].nparts == 1);
    Part *glued = &g.tracks[0].parts[0];
    for (int i = 0; i < glued->nnotes; i++) CHECK(glued->notes[i].tick != 900);
    CHECK(glued->nnotes == 3);                                                 /* notes at 0 and 400 (cut to 100), and a2's at 2010 */
    CHECK(glued->loop_len == 0);

    /* glue of a looped part includes its repeats */
    Song h = make();
    PartRef hh[] = {{0, 0}, {0, 1}};
    arr_loop_parts(&h, hh, 1, 1000);                                           /* a1 is now 0..2000: it overlaps nothing before a2 at 2000 */
    CHECK(arr_glue_parts(&h, hh, 2) == 1);
    CHECK(h.tracks[0].parts[0].nnotes == 7 && h.tracks[0].parts[0].loop_len == 0 && h.tracks[0].parts[0].length == 2500);

    /* copies, repeats, and clipboard keep the loop; merging into another resolution scales it */
    Song r = make();
    arr_loop_parts(&r, &a1, 1, 1000);
    CHECK(arr_repeat_parts(&r, &a1, 1, 1) == 1 && r.tracks[0].parts[2].loop_len == 1000 && r.tracks[0].parts[2].length == 2000);
    Clip clip = {0};
    CHECK(clip_copy(&clip, &r, &a1, 1) && clip_paste(&clip, &r, 6000, 2, NULL) == 1);
    CHECK(r.tracks[2].parts[0].loop_len == 1000);
    clip_free(&clip);
    Song doubled;
    song_init(&doubled, 960);
    CHECK(arr_merge_song(&doubled, &r) == 3);
    CHECK(doubled.tracks[0].parts[0].length == 4000 && doubled.tracks[0].parts[0].loop_len == 2000);
    song_free(&doubled);
    Song dup = make();
    arr_loop_parts(&dup, &a1, 1, 1000);
    CHECK(arr_duplicate_track(&dup, 0) == 1 && dup.tracks[1].parts[0].loop_len == 1000);
    Song cl;
    CHECK(song_clone(&cl, &dup) && cl.tracks[0].parts[0].loop_len == 1000);
    song_free(&cl);
    song_free(&dup);

    song_free(&s); song_free(&t); song_free(&g); song_free(&h); song_free(&r);
}

static void test_mute_parts(void) {
    Song s = make();
    PartRef one = {0, 0}, both[] = {{0, 0}, {0, 1}}, other = {1, 0};
    Event *m;
    int n;
    TaggedEvent *tev;

    /* a muted part is not played, but is still there for a saved file */
    CHECK(song_events_tagged(&s, 0, &tev, &n) && n == 12);                         /* a1: 3 notes + 2 events; a2: 1 note; b1: 1 note */
    int all = n;
    free(tev);
    CHECK(arr_mute_parts(&s, &one, 1, 1) == 1 && s.tracks[0].parts[0].mute);
    CHECK(song_events_tagged(&s, 0, &tev, &n) && n == all - (3 * 2 + 2));              /* a1's messages are gone from playback */
    for (int i = 0; i < n; i++) CHECK(tev[i].e.tick >= 0);
    free(tev);
    CHECK(part_messages(&s.tracks[0].parts[0], &m, &n) && n == 3 * 2 + 2);              /* but the part itself still has them */
    free(m);
    CHECK(song_events_absolute(&s, &m, &n) && n == all - (3 * 2 + 2));
    free(m);
    CHECK(arr_mute_parts(&s, &one, 1, 1) == 0);                                          /* already muted: nothing changed */

    /* toggling: all muted unmutes, otherwise everything mutes */
    CHECK(arr_mute_parts(&s, both, 2, -1) == 1 && s.tracks[0].parts[1].mute && s.tracks[0].parts[0].mute);   /* mixed: mute the rest */
    CHECK(arr_mute_parts(&s, both, 2, -1) == 2 && !s.tracks[0].parts[0].mute && !s.tracks[0].parts[1].mute);  /* all muted: unmute */
    CHECK(arr_mute_parts(&s, &other, 1, 0) == 0);
    PartRef bad = {7, 7};
    CHECK(arr_mute_parts(&s, &bad, 1, 1) == 0 && arr_mute_parts(&s, NULL, 0, 1) == 0);

    /* copies and splits keep the mute; a glue is muted only if everything in it was */
    arr_mute_parts(&s, &one, 1, 1);
    CHECK(arr_repeat_parts(&s, &one, 1, 1) == 1 && s.tracks[0].parts[2].mute);
    CHECK(arr_split_parts(&s, &one, 1, 500) == 1 && s.tracks[0].parts[3].mute && s.tracks[0].parts[0].mute);
    Song g = make();
    arr_mute_parts(&g, &one, 1, 1);
    CHECK(arr_glue_parts(&g, both, 2) == 1 && !g.tracks[0].parts[0].mute);                 /* one was playing: the result plays */
    Song g2 = make();
    arr_mute_parts(&g2, both, 2, 1);
    CHECK(arr_glue_parts(&g2, both, 2) == 1 && g2.tracks[0].parts[0].mute);
    Song cl;
    CHECK(song_clone(&cl, &s) && cl.tracks[0].parts[0].mute);
    song_free(&cl);
    song_free(&g);
    song_free(&g2);
    song_free(&s);
}

/* Trimming a part's start: the end and what the part holds stay where they are in the song. */
static int has_note(const Part *p, int tick, int length, int pitch) {
    for (int i = 0; i < p->nnotes; i++) if (p->notes[i].tick == tick && p->notes[i].length == length && p->notes[i].pitch == pitch) return 1;
    return 0;
}
static int has_event(const Part *p, int tick) {
    for (int i = 0; i < p->nevents; i++) if (p->events[i].tick == tick) return 1;
    return 0;
}

/* Trimming the start does not throw away what it cuts: it is kept at the part's head, and dragging the start back out brings it again, a note that was cut across whole. */
static void test_trim_keeps_head(void) {
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "T", 0);
    Part *p = track_add_part(t, 1000, 2000, "p");
    part_add_note(p, (Note){100, 200, 60, 90, 0});
    part_add_note(p, (Note){600, 400, 62, 91, 3});
    part_add_note(p, (Note){1800, 100, 64, 92, 0});
    part_add_event(p, (Event){50, 3, {0xB0, 7, 100}});
    part_add_event(p, (Event){700, 3, {0xB0, 7, 90}});
    PartRef r = {0, 0};

    /* in by 800 (past the first note, across the second), and back out the same: as it was, the second note whole again */
    CHECK(arr_trim_parts(&s, &r, 1, 800) == 1);
    p = &s.tracks[0].parts[0];
    CHECK(p->start == 1800 && p->nnotes == 2 && has_note(p, 0, 200, 62) && has_note(p, 1000, 100, 64) && p->nhead_notes == 2 && p->nhead_events == 2);
    CHECK(arr_trim_parts(&s, &r, 1, -800) == 1);
    p = &s.tracks[0].parts[0];
    CHECK(p->start == 1000 && p->nnotes == 3 && has_note(p, 100, 200, 60) && has_note(p, 600, 400, 62) && has_note(p, 1800, 100, 64) && p->nhead_notes == 0 && p->nhead_events == 0);
    CHECK(has_event(p, 50) && has_event(p, 700));
    for (int i = 0; i < p->nnotes; i++) if (p->notes[i].pitch == 62) CHECK(p->notes[i].velocity == 91 && p->notes[i].channel == 3);       /* (not a flagged channel, not a second note) */

    /* in twice and out in steps: each bit of the cut comes back as the start reaches it; a note across the new start shows its tail until it is whole */
    CHECK(arr_trim_parts(&s, &r, 1, 650) == 1 && arr_trim_parts(&s, &r, 1, 100) == 1);                  /* start 1750 */
    p = &s.tracks[0].parts[0];
    CHECK(p->nnotes == 2 && has_note(p, 0, 250, 62) && p->nhead_notes == 2);
    CHECK(arr_trim_parts(&s, &r, 1, -100) == 1 && arr_trim_parts(&s, &r, 1, -300) == 1);               /* start 1350: the second note (song 1600-2000) is whole again, the first (1100-1300) is still before it */
    p = &s.tracks[0].parts[0];
    CHECK(p->start == 1350 && p->nnotes == 2 && has_note(p, 250, 400, 62) && has_note(p, 1450, 100, 64) && p->nhead_notes == 1);
    CHECK(arr_trim_parts(&s, &r, 1, -100000) == 1 && s.tracks[0].parts[0].nhead_notes == 0 && s.tracks[0].parts[0].nnotes == 3 && s.tracks[0].parts[0].start == 0);

    /* a tail that was changed in the meantime is not overwritten: only what was before the cut comes back */
    song_free(&s);
    song_init(&s, 480);
    t = song_add_track(&s, "T", 0);
    p = track_add_part(t, 0, 2000, "q");
    part_add_note(p, (Note){600, 400, 62, 91, 3});
    CHECK(arr_trim_parts(&s, &r, 1, 800) == 1);
    p = &s.tracks[0].parts[0];
    CHECK(p->nnotes == 1 && has_note(p, 0, 200, 62));
    p->notes[0].pitch = 70;                                                                               /* the tail edited */
    CHECK(arr_trim_parts(&s, &r, 1, -100000) == 1);
    p = &s.tracks[0].parts[0];
    CHECK(p->nnotes == 2 && has_note(p, 800, 200, 70) && has_note(p, 600, 200, 62));                      /* the front of the old note back as it was, the edited tail left alone */

    /* a looped part keeps its head too, a clone carries it, a split gives the right half none */
    song_free(&s);
    song_init(&s, 480);
    t = song_add_track(&s, "T", 0);
    p = track_add_part(t, 0, 1200, "l");
    part_add_note(p, (Note){0, 100, 60, 90, 0});
    part_add_note(p, (Note){300, 100, 62, 90, 0});
    p->loop_len = 600;
    CHECK(arr_trim_parts(&s, &r, 1, 200) == 1);
    p = &s.tracks[0].parts[0];
    CHECK(part_is_looped(p) && p->loop_len == 400 && p->nhead_notes == 1 && p->start == 200);
    Part copy;
    CHECK(part_clone(&copy, p) && copy.nhead_notes == 1 && copy.head_notes != p->head_notes && copy.head_notes[0].tick == p->head_notes[0].tick);
    part_free(&copy);
    CHECK(arr_split_parts(&s, &r, 1, 600) == 1);
    CHECK(s.tracks[0].parts[0].nhead_notes == 1 && s.tracks[0].parts[1].nhead_notes == 0 && s.tracks[0].parts[1].nhead_events == 0);
    song_free(&s);
}

static void test_trim_start(void) {
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "T", 0);
    Part *p = track_add_part(t, 1000, 2000, "p");
    part_add_note(p, (Note){100, 200, 60, 90, 0});                  /* song 1100-1300 */
    part_add_note(p, (Note){600, 400, 62, 90, 0});                  /* song 1600-2000 */
    part_add_note(p, (Note){1800, 100, 64, 90, 0});                 /* song 2800-2900 */
    part_add_event(p, (Event){50, 3, {0xB0, 7, 100}});
    part_add_event(p, (Event){700, 3, {0xB0, 7, 90}});
    PartRef r = {0, 0};

    CHECK(arr_trim_parts(&s, &r, 1, 100) == 1);                     /* later by 100: start 1100; the event at 50 is before it */
    p = &s.tracks[0].parts[0];
    CHECK(p->start == 1100 && p->length == 1900 && part_end(p) == 3000);
    CHECK(p->nnotes == 3 && p->notes[0].tick == 0 && p->notes[0].length == 200);          /* the first starts 100 in: now at 0 */
    CHECK(p->notes[1].tick == 500 && p->notes[2].tick == 1700);                           /* the others did not move in the song */
    CHECK(p->nevents == 1 && p->events[0].tick == 600);                                   /* the one before the start is gone */
    CHECK(arr_trim_parts(&s, &r, 1, -100) == 1 && s.tracks[0].parts[0].start == 1000);    /* and back: empty at the front */
    p = &s.tracks[0].parts[0];
    CHECK(p->length == 2000 && p->nnotes == 3 && p->nevents == 2);                        /* what the trim cut off is back: nothing was lost */
    CHECK(has_note(p, 100, 200, 60) && has_note(p, 600, 400, 62) && has_note(p, 1800, 100, 64) && has_event(p, 50) && has_event(p, 700));

    /* a note across the new start is shortened, one wholly before it is dropped */
    CHECK(arr_trim_parts(&s, &r, 1, 650) == 1);                     /* start 1650: the note at 1600-2000 keeps 1650-2000 */
    p = &s.tracks[0].parts[0];
    CHECK(p->start == 1650 && p->nnotes == 2 && p->notes[0].tick == 0 && p->notes[0].length == 350 && p->notes[0].pitch == 62);
    CHECK(p->notes[1].pitch == 64 && p->notes[1].tick == 1150);

    /* never before tick 0, never to nothing; no change reports nothing; bad references are ignored */
    CHECK(arr_trim_parts(&s, &r, 1, -100000) == 1 && s.tracks[0].parts[0].start == 0 && part_end(&s.tracks[0].parts[0]) == 3000);
    CHECK(arr_trim_parts(&s, &r, 1, 100000) == 1 && s.tracks[0].parts[0].length == 1 && part_end(&s.tracks[0].parts[0]) == 3000);
    CHECK(arr_trim_parts(&s, &r, 1, 0) == 0);
    PartRef bad = {9, 9};
    CHECK(arr_trim_parts(&s, &bad, 1, 10) == 0);

    /* a looped part keeps its loop: its start is the pattern's, so the pattern is that much shorter (or longer) and the end of the whole part stays where it was */
    song_free(&s);
    song_init(&s, 480);
    t = song_add_track(&s, "T", 0);
    p = track_add_part(t, 0, 1000, "l");
    part_add_note(p, (Note){0, 100, 60, 90, 0});
    part_add_note(p, (Note){200, 100, 62, 90, 0});
    part_add_note(p, (Note){500, 100, 64, 90, 0});                  /* (beyond the pattern: hidden, but kept) */
    p->loop_len = 400;
    CHECK(arr_trim_parts(&s, &r, 1, 50) == 1);
    p = &s.tracks[0].parts[0];
    CHECK(p->start == 50 && p->length == 950 && part_end(p) == 1000 && p->loop_len == 350 && part_is_looped(p));
    CHECK(p->nnotes == 3 && p->notes[0].tick == 0 && p->notes[0].length == 50 && p->notes[1].tick == 150 && p->notes[2].tick == 450);     /* the first note keeps what is after the cut */
    CHECK(arr_trim_parts(&s, &r, 1, -50) == 1 && s.tracks[0].parts[0].start == 0 && s.tracks[0].parts[0].loop_len == 400 && s.tracks[0].parts[0].length == 1000);
    CHECK(arr_trim_parts(&s, &r, 1, 100000) == 1 && s.tracks[0].parts[0].loop_len == 1 && part_is_looped(&s.tracks[0].parts[0]) && part_end(&s.tracks[0].parts[0]) == 1000);   /* the pattern keeps a tick */

    /* the seam: the pattern is longer or shorter and the end stays; pushed past the end, the end goes on with it and it is still a loop; a part that does not loop is left alone */
    p = &s.tracks[0].parts[0];
    p->loop_len = 400; p->start = 0; p->length = 1000;
    CHECK(arr_set_loop_len(&s, &r, 1, 100) == 1 && s.tracks[0].parts[0].loop_len == 500 && s.tracks[0].parts[0].length == 1000);
    CHECK(arr_set_loop_len(&s, &r, 1, -450) == 1 && s.tracks[0].parts[0].loop_len == 50 && s.tracks[0].parts[0].length == 1000);
    CHECK(arr_set_loop_len(&s, &r, 1, -5000) == 1 && s.tracks[0].parts[0].loop_len == 1);                               /* never under a tick */
    CHECK(arr_set_loop_len(&s, &r, 1, 1599) == 1 && s.tracks[0].parts[0].loop_len == 1600 && s.tracks[0].parts[0].length == 1601 && part_is_looped(&s.tracks[0].parts[0]));
    CHECK(arr_set_loop_len(&s, &r, 1, 0) == 0);
    s.tracks[0].parts[0].loop_len = 0;
    CHECK(arr_set_loop_len(&s, &r, 1, 100) == 0 && s.tracks[0].parts[0].loop_len == 0);
    PartRef nowhere = {7, 7};
    CHECK(arr_set_loop_len(&s, &nowhere, 1, 100) == 0);
    song_free(&s);
}

static int names_are(const Song *s, const char *want) {            /* "A B C" in track order */
    char got[200] = "";
    for (int i = 0; i < s->ntracks; i++) { if (i) strcat(got, " "); strcat(got, s->tracks[i].name); }
    return strcmp(got, want) == 0;
}
static int depths_are(const Song *s, const char *want) {           /* "0 1 1 0" */
    char got[200] = "";
    for (int i = 0; i < s->ntracks; i++) { char d[8]; snprintf(d, sizeof d, i ? " %d" : "%d", s->tracks[i].depth); strcat(got, d); }
    return strcmp(got, want) == 0;
}

static void test_parts_and_folders(void) {
    Song s = make();                                                 /* A (two parts) B (one) C */
    arr_new_folder(&s, 1);                                           /* A Folder B C */
    PartRef ref = {0, 0}, out;
    CHECK(arr_move_parts(&s, &ref, 1, 0, 1, 0, &out) == 1 && out.track == 2);                       /* dropped on the folder's row: into the track below it */
    CHECK(s.tracks[1].nparts == 0 && s.tracks[2].nparts == 2);
    PartRef down = {2, 1};
    CHECK(arr_move_parts(&s, &down, 1, 0, 1, 1, &out) == 1 && out.track == 3);                    /* an ordinary move one track down */
    arr_new_folder(&s, 4);                                           /* a folder after C... */
    PartRef last = {3, 0};
    CHECK(arr_move_parts(&s, &last, 1, 0, 1, 0, &out) == 1 && out.track >= 5 && !s.tracks[out.track].folder);       /* onto it: below it, a track made if need be */
    song_free(&s);
}

static void test_folders(void) {
    Song s = make();                                                 /* A B C */
    song_add_track(&s, "D", 3);
    song_add_track(&s, "E", 4);

    /* a folder made around a track takes it (and what is inside it) one level in */
    CHECK(arr_new_folder(&s, 1) == 1 && names_are(&s, "A Folder B C D E") && depths_are(&s, "0 0 1 0 0 0") && s.tracks[1].folder);
    CHECK(arr_parent(&s, 2) == 1 && arr_parent(&s, 1) == -1 && arr_parent(&s, 3) == -1);
    CHECK(arr_subtree_end(&s, 1) == 3 && arr_subtree_end(&s, 2) == 3 && arr_subtree_end(&s, 0) == 1);

    /* indenting: into the folder from below it (the folder is open), never deeper than the track above allows; outdenting only the last one */
    CHECK(arr_shift_depth(&s, 3, 1) && depths_are(&s, "0 0 1 1 0 0") && arr_parent(&s, 3) == 1);
    CHECK(!arr_shift_depth(&s, 4, 1) || depths_are(&s, "0 0 1 1 1 0"));
    arr_shift_depth(&s, 4, -1);                                       /* (undo that, if it went) */
    CHECK(depths_are(&s, "0 0 1 1 0 0"));
    CHECK(!arr_shift_depth(&s, 2, -1) && depths_are(&s, "0 0 1 1 0 0"));      /* B is not the last: C would hang from nothing */
    CHECK(!arr_shift_depth(&s, 0, 1) && !arr_shift_depth(&s, 0, -1));          /* the first track stays at the top */
    CHECK(arr_shift_depth(&s, 3, -1) && depths_are(&s, "0 0 1 0 0 0"));
    CHECK(!arr_shift_depth(&s, 99, 1) && !arr_shift_depth(&s, 2, 2));

    /* hiding: a collapsed folder hides what is in it, and folders inside it, however deep */
    s.tracks[1].collapsed = 1;
    CHECK(arr_visible(&s, 1) && !arr_visible(&s, 2) && arr_visible(&s, 3));
    s.tracks[1].collapsed = 0;

    /* mute and solo reach inside: a muted folder silences its tracks; a soloed one is all that sounds, and a track soloed inside lets only itself through */
    CHECK(track_audible(&s, 2) && track_audible(&s, 0));
    s.tracks[1].mute = 1;
    CHECK(!track_audible(&s, 2) && track_audible(&s, 0) && track_audible(&s, 3));
    s.tracks[1].mute = 0;
    s.tracks[1].solo = 1;
    CHECK(track_audible(&s, 2) && !track_audible(&s, 0) && !track_audible(&s, 3));
    s.tracks[1].solo = 0;
    CHECK(arr_shift_depth(&s, 3, 1));                                  /* C into the folder as well */
    s.tracks[3].solo = 1;
    CHECK(track_audible(&s, 3) && !track_audible(&s, 2) && !track_audible(&s, 0));
    s.tracks[3].solo = 0;
    CHECK(arr_shift_depth(&s, 3, -1));

    /* a folder inside a folder: depth two */
    CHECK(arr_new_folder(&s, 2) == 2 && names_are(&s, "A Folder Folder B C D E") && depths_are(&s, "0 0 1 2 0 0 0") && arr_parent(&s, 3) == 2 && arr_parent(&s, 2) == 1);
    s.tracks[1].collapsed = 1;
    CHECK(!arr_visible(&s, 2) && !arr_visible(&s, 3));
    s.tracks[1].collapsed = 0;
    s.tracks[1].mute = 1;
    CHECK(!track_audible(&s, 3));                                      /* muted through both folders */
    s.tracks[1].mute = 0;

    /* moving a folder takes what is inside it, and the depths follow where it is dropped */
    CHECK(arr_move_block(&s, 1, 7, 0) == 4 && names_are(&s, "A C D E Folder Folder B") && depths_are(&s, "0 0 0 0 0 1 2"));
    CHECK(arr_move_block(&s, 4, 0, 0) == 0 && names_are(&s, "Folder Folder B A C D E") && depths_are(&s, "0 1 2 0 0 0 0"));
    CHECK(arr_move_block(&s, 0, 2, 0) == 0 && names_are(&s, "Folder Folder B A C D E"));     /* into itself: nothing */
    CHECK(arr_move_block(&s, 3, 2, 2) == 2 && names_are(&s, "Folder Folder A B C D E") && depths_are(&s, "0 1 2 2 0 0 0"));   /* A dropped inside, after Folder */
    CHECK(arr_depth_below(&s, 1) == 2 && arr_depth_below(&s, 2) == 2 && arr_depth_below(&s, -1) == 0 && arr_depth_below(&s, 4) == 0);
    s.tracks[1].collapsed = 1;
    CHECK(arr_depth_below(&s, 1) == 1);                                /* after a closed folder: beside it */
    s.tracks[1].collapsed = 0;
    CHECK(arr_move_track(&s, 0, 6) == 3 && names_are(&s, "C D E Folder Folder A B") && depths_are(&s, "0 0 0 0 1 2 2"));   /* arr_move_track takes a folder's block too, as far down as it fits */
    song_free(&s);

    /* deleting a folder deletes what is in it; ungrouping leaves it */
    s = make();
    song_add_track(&s, "D", 3);
    arr_new_folder(&s, 1);                                             /* A Folder B C D */
    arr_shift_depth(&s, 3, 1);                                          /* A Folder B C D, B and C inside */
    CHECK(depths_are(&s, "0 0 1 1 0"));
    Song kept;
    CHECK(song_clone(&kept, &s));
    CHECK(arr_delete_track(&s, 1) && names_are(&s, "A D") && depths_are(&s, "0 0"));
    CHECK(arr_ungroup_folder(&kept, 1) && names_are(&kept, "A B C D") && depths_are(&kept, "0 0 0 0") && !arr_ungroup_folder(&kept, 1));
    song_free(&kept);

    /* duplicating a folder copies what is in it, after the original block, depths kept */
    song_free(&s);
    s = make();
    arr_new_folder(&s, 1);                                             /* A Folder B C */
    CHECK(arr_duplicate_track(&s, 1) == 3 && s.ntracks == 6);
    CHECK(names_are(&s, "A Folder B Folder copy B C") && depths_are(&s, "0 0 1 0 1 0") && s.tracks[3].folder);
    song_free(&s);
}

/* Audio regions: parts of an audio track that play a file. They stay on audio tracks, and trimming and splitting move through the file in time. */
static Song audio_song(void) {
    Song s;
    song_init(&s, 480);                                                   /* 120 bpm: 960 ticks a second */
    for (int i = 0; i < 3; i++) song_add_track(&s, i == 1 ? "Midi" : "Audio", i);
    s.tracks[0].audio = 1;
    s.tracks[2].audio = 1;
    s.tracks[0].volume = -60; s.tracks[0].pan = 35; s.tracks[0].monitor = 1; s.tracks[0].audio_mono = 1; s.tracks[0].audio_invert = 1; s.tracks[0].duck.amount = 40; s.tracks[0].audio_in = 2; s.tracks[0].audio_out = 3;
    Part *r = track_add_part(&s.tracks[0], 1920, 3840, "take");
    snprintf(r->file, sizeof r->file, "Audio/x.wav");
    part_add_note(track_add_part(&s.tracks[1], 0, 1920, "notes"), (Note){0, 100, 60, 100, 1});
    return s;
}

/* A duplicated track brings its automation, and a merged song's points are scaled to this song's resolution. */
static void test_automation_copies(void) {
    Song s = audio_song();
    track_auto_set(&s.tracks[0], AUTO_VOLUME, 100, -50);
    track_auto_set(&s.tracks[0], AUTO_VOLUME, 900, -150);
    track_auto_set(&s.tracks[0], AUTO_PAN, 480, 30);
    int dup = arr_duplicate_track(&s, 0);
    CHECK(dup >= 0 && s.tracks[dup].nautom[AUTO_VOLUME] == 2 && s.tracks[dup].nautom[AUTO_PAN] == 1 && s.tracks[dup].autom[AUTO_VOLUME] != s.tracks[0].autom[AUTO_VOLUME]);
    CHECK(s.tracks[dup].autom[AUTO_VOLUME][1].tick == 900 && s.tracks[dup].autom[AUTO_VOLUME][1].value == -150 && s.tracks[dup].autom[AUTO_PAN][0].value == 30);
    Song other = audio_song();
    song_free(&other);
    song_init(&other, 960);                                                                  /* twice the resolution: its ticks are two to ours */
    Track *ot = song_add_track(&other, "Au", 0);
    ot->audio = 1;
    track_auto_set(ot, AUTO_PAN, 1920, -20);
    int first = s.ntracks;
    CHECK(arr_merge_song(&s, &other) == 1 && s.tracks[first].nautom[AUTO_PAN] == 1 && s.tracks[first].autom[AUTO_PAN][0].tick == 960 && s.tracks[first].autom[AUTO_PAN][0].value == -20);
    arr_delete_track(&s, dup);                                                               /* removed with its track, nothing leaks (the leak check sees it) */
    song_free(&other);
    song_free(&s);
}

static void test_audio_regions(void) {
    Song s = audio_song();
    PartRef region = {0, 0}, notes = {1, 0};

    /* moves: audio to audio is fine, anywhere else is refused (and changes nothing); notes stay off audio tracks */
    CHECK(arr_move_parts(&s, &region, 1, 0, 1, 0, NULL) == 0 && s.tracks[0].nparts == 1 && s.tracks[1].nparts == 1);
    CHECK(arr_move_parts(&s, &region, 1, 0, 5, 0, NULL) == 0 && s.ntracks == 3);                 /* a track that would be made is a MIDI one */
    CHECK(arr_move_parts(&s, &notes, 1, 0, 1, 0, NULL) == 0 && s.tracks[2].nparts == 0);
    CHECK(arr_move_parts(&s, &notes, 1, 0, -1, 0, NULL) == 0);
    PartRef placed;
    CHECK(arr_move_parts(&s, &region, 1, 960, 2, 0, &placed) == 1 && s.tracks[0].nparts == 0 && s.tracks[2].nparts == 1 && placed.track == 2);
    CHECK(s.tracks[2].parts[0].start == 2880 && strcmp(s.tracks[2].parts[0].file, "Audio/x.wav") == 0);
    PartRef back = {2, 0};
    CHECK(arr_move_parts(&s, &back, 1, 0, -2, 1, NULL) == 1 && s.tracks[0].nparts == 1 && s.tracks[2].nparts == 1);             /* a copy back */
    arr_delete_parts(&s, &back, 1);
    CHECK(s.tracks[2].nparts == 0);
    PartRef copy_on = {0, 0};

    /* splitting: the right half begins further into the same file (2 s at 120 bpm is 1920 ticks) */
    s.tracks[0].parts[0].start = 1920;                                     /* (the copy back kept the move's offset: put it where it began) */
    s.tracks[0].parts[0].gain = 30;                                        /* (a clip's gain goes to both halves of a split) */
    s.tracks[0].parts[0].fade_in_us = 300000; s.tracks[0].parts[0].fade_out_us = 700000; s.tracks[0].parts[0].fade_out_curve = FADE_EQUAL_POWER;
    CHECK(arr_split_parts(&s, &copy_on, 1, 1920 + 1920) == 1 && s.tracks[0].nparts == 2);
    CHECK(s.tracks[0].parts[0].length == 1920 && s.tracks[0].parts[0].file_offset_us == 0);
    const Part *right = &s.tracks[0].parts[1];
    CHECK(right->start == 3840 && right->length == 1920 && right->file_offset_us == 2000000 && strcmp(right->file, "Audio/x.wav") == 0);
    CHECK(right->gain == 30 && s.tracks[0].parts[0].gain == 30);
    CHECK(s.tracks[0].parts[0].fade_in_us == 300000 && s.tracks[0].parts[0].fade_out_us == 0 && right->fade_in_us == 0 && right->fade_out_us == 700000 && right->fade_out_curve == FADE_EQUAL_POWER && s.tracks[0].parts[0].fade_out_curve == FADE_LINEAR);     /* the start keeps its fade in, the end its fade out */

    /* trimming the start moves into the file; it cannot go before the file's beginning */
    PartRef rr = {0, 1};
    CHECK(arr_trim_parts(&s, &rr, 1, 480) == 1 && s.tracks[0].parts[1].start == 4320 && s.tracks[0].parts[1].length == 1440 && s.tracks[0].parts[1].file_offset_us == 2500000);
    CHECK(arr_trim_parts(&s, &rr, 1, -480) == 1 && s.tracks[0].parts[1].start == 3840 && s.tracks[0].parts[1].file_offset_us == 2000000);
    CHECK(arr_trim_parts(&s, &rr, 1, -100000) == 1 && s.tracks[0].parts[1].file_offset_us == 0 && s.tracks[0].parts[1].start == 3840 - 1920);         /* back to the start of the file, no further */
    CHECK(arr_trim_parts(&s, &rr, 1, -50) == 0);

    /* a tempo change in the way: 60 bpm from tick 2000 is 480 ticks a second after it */
    song_add_tempo(&s, 2000, 60.0);
    s.tracks[0].parts[1].file_offset_us = 1000000;
    double before = song_seconds_at(&s, s.tracks[0].parts[1].start);
    CHECK(arr_trim_parts(&s, &rr, 1, 240) == 1);
    CHECK(fabs((double)s.tracks[0].parts[1].file_offset_us - (1000000.0 + (song_seconds_at(&s, s.tracks[0].parts[1].start) - before) * 1e6)) < 1.0 && s.tracks[0].parts[1].file_offset_us != 1000000);

    /* looped audio: the start moves through the file and shortens the pattern, the end stays; it cannot go before the file's start; it is not split, and audio regions are not glued */
    Part *l = &s.tracks[0].parts[0];
    l->loop_len = 480;
    PartRef lp = {0, 0};
    int lend = part_end(l);
    CHECK(arr_split_parts(&s, &lp, 1, l->start + 960) == 0 && s.tracks[0].nparts == 2);
    CHECK(arr_trim_parts(&s, &lp, 1, 100) == 1 && l->start == 2020 && part_end(l) == lend && l->loop_len == 380);
    CHECK(fabs((double)l->file_offset_us - (song_seconds_at(&s, 2020) - song_seconds_at(&s, 1920)) * 1e6) < 1.0 && l->file_offset_us > 0);          /* (through the tempo map: it is slower after tick 2000) */
    CHECK(arr_trim_parts(&s, &lp, 1, -100) == 1 && l->start == 1920 && l->loop_len == 480 && l->file_offset_us == 0);
    CHECK(arr_trim_parts(&s, &lp, 1, -100) == 0);                                                        /* the start of the file */
    CHECK(arr_set_loop_len(&s, &lp, 1, 240) == 1 && l->loop_len == 720 && part_end(l) == lend);
    l->loop_len = 480;
    l->loop_len = 0;
    PartRef both[2] = {{0, 0}, {0, 1}};
    CHECK(arr_glue_parts(&s, both, 2) == 0 && s.tracks[0].nparts == 2);

    /* a track copy and a merged song keep the audio settings and regions */
    int dup = arr_duplicate_track(&s, 0);
    CHECK(dup >= 0 && s.tracks[dup].audio && s.tracks[dup].audio_mono && s.tracks[dup].audio_invert && s.tracks[dup].duck.amount == 40 && s.tracks[dup].volume == -60 && s.tracks[dup].pan == 35 && s.tracks[dup].monitor == 1 && s.tracks[dup].audio_in == 2 && s.tracks[dup].audio_out == 3);
    CHECK(s.tracks[dup].nparts == 2 && strcmp(s.tracks[dup].parts[0].file, "Audio/x.wav") == 0);
    Song other = audio_song();
    int first = s.ntracks;
    CHECK(arr_merge_song(&s, &other) == 3 && s.tracks[first].audio && s.tracks[first].volume == -60 && s.tracks[first].parts[0].file[0] && !s.tracks[first + 1].audio);
    song_free(&other);
    song_free(&s);
}

/* A duck names its source by index; every change of the track list keeps it on the same track. Tracks "A".."E"; E ducks to C. */
static Song duck_tracks(void) {
    Song s;
    song_init(&s, 480);
    const char *names[] = {"A", "B", "C", "D", "E"};
    for (int i = 0; i < 5; i++) song_add_track(&s, names[i], i);
    s.tracks[4].duck = (DuckSettings){50, DUCK_TRACK, 0, 2, 0, 0, 0, 0, 0};
    s.tracks[0].duck = (DuckSettings){40, DUCK_GRID, 0, 3, 0, 0, 0, 0, 0};        /* a grid duck keeps a stale track field; it must not matter */
    return s;
}

static int source_name_is(const Song *s, int track, const char *name) {
    const DuckSettings *d = &s->tracks[track].duck;
    return d->source == DUCK_TRACK && d->track >= 0 && d->track < s->ntracks && strcmp(s->tracks[d->track].name, name) == 0;
}

static int find_track(const Song *s, const char *name) {
    for (int i = 0; i < s->ntracks; i++) if (strcmp(s->tracks[i].name, name) == 0) return i;
    return -1;
}

static void test_duck_sources(void) {
    Song s = duck_tracks();
    CHECK(source_name_is(&s, 4, "C"));

    arr_move_track(&s, 4, 0);                                          /* the ducked track moves: still follows C */
    CHECK(source_name_is(&s, find_track(&s, "E"), "C"));
    arr_move_track(&s, find_track(&s, "C"), 4);                        /* the source moves */
    CHECK(source_name_is(&s, find_track(&s, "E"), "C"));
    arr_move_track(&s, find_track(&s, "A"), 3);                        /* some other track moves across them */
    CHECK(source_name_is(&s, find_track(&s, "E"), "C"));
    CHECK(s.tracks[find_track(&s, "A")].duck.source == DUCK_GRID);

    int e = arr_duplicate_track(&s, find_track(&s, "B"));              /* tracks are inserted: indices after it shift */
    CHECK(e >= 0 && source_name_is(&s, find_track(&s, "E"), "C"));
    e = arr_duplicate_track(&s, find_track(&s, "E"));                  /* a copy of a ducked track follows the same source */
    CHECK(e >= 0 && source_name_is(&s, e, "C") && s.tracks[e].duck.amount == 50);

    CHECK(arr_delete_track(&s, find_track(&s, "B")));                  /* a track elsewhere goes: nothing changes */
    CHECK(source_name_is(&s, find_track(&s, "E"), "C"));
    CHECK(arr_delete_track(&s, find_track(&s, "C")));                  /* the source itself goes: off, the settings stay */
    int k = find_track(&s, "E");
    CHECK(s.tracks[k].duck.source == DUCK_OFF && s.tracks[k].duck.amount == 50);
    song_free(&s);

    /* folders move as blocks */
    s = duck_tracks();
    s.tracks[1].folder = 1;                                            /* B is a folder holding C and D */
    s.tracks[2].depth = 1;
    s.tracks[3].depth = 1;
    CHECK(source_name_is(&s, 4, "C"));
    arr_move_track(&s, 1, 4);                                         /* the folder, with C and D, to the end */
    CHECK(source_name_is(&s, find_track(&s, "E"), "C"));
    arr_move_block(&s, find_track(&s, "E"), 0, 0);                     /* the ducked track to the top of the list */
    CHECK(source_name_is(&s, find_track(&s, "E"), "C") && find_track(&s, "E") == 0);
    arr_move_block(&s, find_track(&s, "B"), 0, 0);
    CHECK(source_name_is(&s, find_track(&s, "E"), "C"));
    int folder = find_track(&s, "B");
    arr_ungroup_folder(&s, folder);                                    /* the folder row goes: other tracks keep their sources */
    CHECK(source_name_is(&s, find_track(&s, "E"), "C"));
    arr_new_folder(&s, 0);
    CHECK(source_name_is(&s, find_track(&s, "E"), "C"));
    song_free(&s);

    /* merging another song's tracks: its ducks follow its own tracks, now at the end */
    s = duck_tracks();
    Song other = duck_tracks();
    int first = s.ntracks;
    CHECK(arr_merge_song(&s, &other) == 5);
    CHECK(source_name_is(&s, first + 4, "C") && s.tracks[first + 4].duck.track == first + 2 && s.tracks[4].duck.track == 2);
    song_free(&other);
    song_free(&s);

    /* fix after load: a source out of range or the track itself is off */
    s = duck_tracks();
    s.tracks[4].duck.track = 9;
    s.tracks[0].duck = (DuckSettings){40, DUCK_TRACK, 0, 0, 0, 0, 0, 0, 0};
    arr_fix_ducks(&s);
    CHECK(s.tracks[4].duck.source == DUCK_OFF && s.tracks[0].duck.source == DUCK_OFF);
    song_free(&s);
}

/* What a replace take does to the audio under it: regions across the edges are cut, those inside go, the rest stay. */
static void test_clear_audio_range(void) {
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "Audio", 0);
    t->audio = 1;
    int starts[3] = {0, 1200, 3000}, lengths[3] = {1000, 1200, 500};
    for (int i = 0; i < 3; i++) {
        Part *p = track_add_part(t, starts[i], lengths[i], "r");
        snprintf(p->file, sizeof p->file, "Audio/x.wav");
        p->fade_out_us = 1000;
    }
    Track *midi = song_add_track(&s, "Notes", 1);
    CHECK(arr_clear_audio_range(&s, 1, 0, 100) == 0 && arr_clear_audio_range(&s, 5, 0, 100) == 0 && arr_clear_audio_range(&s, 0, 500, 500) == 0 && arr_clear_audio_range(&s, 0, 900, 100) == 0);       /* not audio, no such track, nothing between */
    (void)midi;
    CHECK(arr_clear_audio_range(&s, 0, 600, 1800) == 4);                                     /* two cuts, two pieces inside gone */
    t = &s.tracks[0];
    const Part *at0 = NULL, *at1800 = NULL, *at3000 = NULL;                                    /* (a cut piece is added at the end of the list: look them up by where they start) */
    for (int i = 0; i < t->nparts; i++) { if (t->parts[i].start == 0) at0 = &t->parts[i]; if (t->parts[i].start == 1800) at1800 = &t->parts[i]; if (t->parts[i].start == 3000) at3000 = &t->parts[i]; }
    CHECK(t->nparts == 3 && at0 && at1800 && at3000 && at0->length == 600 && at1800->length == 600 && at3000->length == 500);
    CHECK(at0 && at1800 && at0->fade_out_us == 0 && at1800->fade_out_us == 1000);               /* a cut ends the left piece plainly; the right keeps the original end's fade */
    CHECK(at0 && at1800 && at3000 && at0->file_offset_us == 0 && at1800->file_offset_us == 625000 && at3000->file_offset_us == 0);       /* 600 ticks at 120 bpm is 0.625 s further into the file */
    CHECK(arr_clear_audio_range(&s, 0, 0, 10000) == 3 && s.tracks[0].nparts == 0);           /* all of it */
    song_free(&s);
}

int main(void) {
    test_clear_audio_range();
    test_audio_regions();
    test_automation_copies();
    test_duck_sources();
    test_parts_and_folders();
    test_folders();
    test_trim_start();
    test_trim_keeps_head();
    test_tracks();
    test_delete_and_new();
    test_move_and_copy();
    test_repeat();
    test_split();
    test_glue();
    test_clipboard();
    test_crossfade_touching();
    test_audio_automation_travels();
    test_merge_part();
    test_merge_song();
    test_mute_parts();
    test_resize();
    test_loop();
    test_loop_edits();
    return finish();
}
