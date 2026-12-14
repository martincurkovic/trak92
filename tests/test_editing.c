#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/drums.h"
#include "core/editing.h"
#include "core/eventlist.h"

static Song make_song(Part **part) {
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "t", 0);
    Part *p = track_add_part(t, 0, 3840, "p");
    part_add_note(p, (Note){100, 200, 60, 100, 0});
    part_add_note(p, (Note){1000, 200, 64, 100, 0});
    *part = p;
    return s;
}

static void test_editing(void) {
    Part *p;
    Song s = make_song(&p);

    /* snap rounds to the nearest grid line; exact halves go to the even line */
    CHECK(editing_snap(0, 120) == 0 && editing_snap(59, 120) == 0);
    CHECK(editing_snap(61, 120) == 120 && editing_snap(180, 120) == 240);
    CHECK(editing_snap(60, 120) == 0 && editing_snap(300, 120) == 240);     /* ties to even */
    CHECK(editing_snap(-61, 120) == -120);

    /* note_at: a half-open window, latest start wins */
    CHECK(editing_note_at(p, 150, 60) == 0);
    CHECK(editing_note_at(p, 300, 60) == -1);               /* exactly at the end */
    CHECK(editing_note_at(p, 150, 61) == -1);
    CHECK(editing_note_at(p, 100, 60) == 0);                /* exactly at the start */
    part_add_note(p, (Note){150, 200, 60, 100, 0});
    CHECK(editing_note_at(p, 160, 60) == 2);                /* overlapping: the later one */
    editing_remove_note(p, 2);

    /* insert clamps; remove shifts the rest down and refuses a bad index */
    int i = editing_insert_note(p, -50, 200, 0, 100, 0);
    CHECK(i == 2 && p->notes[i].tick == 0 && p->notes[i].pitch == 127 && p->notes[i].length == 1);
    CHECK(editing_remove_note(p, 0) && p->nnotes == 2 && p->notes[0].pitch == 64);
    CHECK(!editing_remove_note(p, 5) && !editing_remove_note(p, -1) && p->nnotes == 2);
    song_free(&s);

    /* transpose clamps at the edges; a subset leaves the others alone */
    s = make_song(&p);
    CHECK(editing_transpose(p, 100, NULL, 0) == 2);
    CHECK(p->notes[0].pitch == 127 && p->notes[1].pitch == 127);
    CHECK(editing_transpose(p, 5, NULL, 0) == 0);           /* already at the top: nothing changed */
    editing_transpose(p, -100, NULL, 0);
    CHECK(p->notes[0].pitch == 27 && p->notes[1].pitch == 27);
    int only1[] = {1};
    CHECK(editing_transpose(p, 3, only1, 1) == 1 && p->notes[0].pitch == 27 && p->notes[1].pitch == 30);
    int bad[] = {-1, 9};
    CHECK(editing_transpose(p, 3, bad, 2) == 0);            /* out-of-range indices are skipped */
    song_free(&s);

    /* nudge does not go negative */
    s = make_song(&p);
    int first[] = {0};
    editing_nudge(p, -240, first, 1);
    CHECK(p->notes[0].tick == 0);
    CHECK(editing_nudge(p, 120, NULL, 0) == 2 && p->notes[0].tick == 120 && p->notes[1].tick == 1120);
    song_free(&s);
}

static void test_drums(void) {
    char buf[16];
    CHECK(strcmp(drums_name_for(36, buf, sizeof buf), "Kick") == 0);
    CHECK(strcmp(drums_name_for(38, buf, sizeof buf), "Snare") == 0);
    CHECK(strcmp(drums_name_for(42, buf, sizeof buf), "Closed HH") == 0);
    CHECK(strcmp(drums_name_for(51, buf, sizeof buf), "Ride") == 0);
    CHECK(strcmp(drums_name_for(35, buf, sizeof buf), "Kick 2") == 0);
    CHECK(strcmp(drums_name_for(81, buf, sizeof buf), "Tri Open") == 0);
    CHECK(strcmp(drums_name_for(12, buf, sizeof buf), "Note 12") == 0);
    CHECK(strcmp(drums_name_for(120, buf, sizeof buf), "Note 120") == 0);
    CHECK(strcmp(drums_name_for(82, buf, sizeof buf), "Note 82") == 0);
    CHECK(strcmp(drums_name_for(34, buf, sizeof buf), "Note 34") == 0);
    CHECK(DRUMS_FIRST == 36 && DRUMS_FIRST + DRUMS_COUNT - 1 == 51);       /* kick through ride */
    CHECK(strcmp(drums_name_for(DRUMS_FIRST + DRUMS_COUNT - 1, buf, sizeof buf), "Ride") == 0);
}

static Song list_song(void) {
    Song s;
    song_init(&s, 480);
    Track *a = song_add_track(&s, "A", 0), *b = song_add_track(&s, "B", 1);
    Part *first = track_add_part(a, 0, 1920, "a");
    part_add_note(first, (Note){960, 240, 60, 100, 0});
    part_add_event(first, (Event){480, 3, {0xB0, 7, 100}});
    Part *second = track_add_part(b, 1920, 1920, "b");
    part_add_note(second, (Note){120, 240, 64, 90, 1});
    return s;
}

static void test_eventlist(void) {
    Song s = list_song();
    Row *rows;
    int n;
    CHECK(eventlist_build(&s, &rows, &n) && n == 3);
    CHECK(rows[0].tick == 480 && rows[1].tick == 960 && rows[2].tick == 2040);
    CHECK(rows[0].track == 0 && rows[1].track == 0 && rows[2].track == 1);
    CHECK(rows[0].kind == ROW_EVENT && rows[1].kind == ROW_NOTE);

    char text[32];
    eventlist_position_text(&s, 0, text, sizeof text);       CHECK(strcmp(text, "1.1.0") == 0);
    eventlist_position_text(&s, 2040, text, sizeof text);    CHECK(strcmp(text, "2.1.120") == 0);
    eventlist_position_text(&s, -5, text, sizeof text);      CHECK(strcmp(text, "1.1.0") == 0);
    eventlist_note_name(60, text, sizeof text);              CHECK(strcmp(text, "C4") == 0);
    eventlist_note_name(69, text, sizeof text);              CHECK(strcmp(text, "A4") == 0);
    eventlist_note_name(0, text, sizeof text);               CHECK(strcmp(text, "C-1") == 0);
    eventlist_note_name(61, text, sizeof text);              CHECK(strcmp(text, "C#4") == 0);

    char d[DESCRIBE_COLUMNS][DESCRIBE_WIDTH];
    eventlist_describe(&s, &rows[1], d);
    CHECK(strcmp(d[2], "Note") == 0 && strcmp(d[3], "1") == 0 && strcmp(d[4], "C4") == 0 &&
          strcmp(d[5], "100") == 0 && strcmp(d[6], "240") == 0 && strcmp(d[1], "1") == 0);
    eventlist_describe(&s, &rows[0], d);
    CHECK(strcmp(d[2], "CC 7") == 0 && strcmp(d[4], "7") == 0 && strcmp(d[5], "100") == 0 && d[6][0] == 0);
    eventlist_describe(&s, &rows[2], d);
    CHECK(strcmp(d[3], "2") == 0 && strcmp(d[1], "2") == 0);                 /* channel 2, track 2 */

    /* apply_value clamps notes; the channel column is shown 1..16 */
    CHECK(eventlist_apply_value(&s, &rows[1], FIELD_DATA1, 200) && s.tracks[0].parts[0].notes[0].pitch == 127);
    CHECK(eventlist_apply_value(&s, &rows[1], FIELD_CHANNEL, 10) && s.tracks[0].parts[0].notes[0].channel == 9);
    CHECK(eventlist_apply_value(&s, &rows[1], FIELD_CHANNEL, 99) && s.tracks[0].parts[0].notes[0].channel == 15);
    CHECK(eventlist_apply_value(&s, &rows[1], FIELD_LENGTH, 0) && s.tracks[0].parts[0].notes[0].length == 1);
    CHECK(eventlist_apply_value(&s, &rows[1], FIELD_DATA2, 0) && s.tracks[0].parts[0].notes[0].velocity == 1);

    /* ...and rewrites a controller's bytes */
    CHECK(eventlist_apply_value(&s, &rows[0], FIELD_DATA1, 74));
    CHECK(s.tracks[0].parts[0].events[0].b[1] == 74 && s.tracks[0].parts[0].events[0].b[2] == 100);
    CHECK(eventlist_apply_value(&s, &rows[0], FIELD_CHANNEL, 3) && s.tracks[0].parts[0].events[0].b[0] == 0xB2);
    CHECK(!eventlist_apply_value(&s, &rows[1], FIELD_NONE, 1));              /* read-only columns */
    CHECK(!eventlist_apply_value(&s, &rows[0], FIELD_LENGTH, 5));            /* events have no length */

    /* a two-byte message (program change) has no data2 to set */
    part_add_event(&s.tracks[0].parts[0], (Event){10, 2, {0xC0, 5, 0}});
    free(rows);
    CHECK(eventlist_build(&s, &rows, &n) && n == 4);
    CHECK(rows[0].tick == 10);
    CHECK(eventlist_apply_value(&s, &rows[0], FIELD_DATA1, 9) && !eventlist_apply_value(&s, &rows[0], FIELD_DATA2, 9));
    eventlist_describe(&s, &rows[0], d);
    CHECK(strcmp(d[2], "Prog") == 0 && strcmp(d[4], "9") == 0 && d[5][0] == 0);

    /* nudge and delete */
    CHECK(eventlist_nudge(&s, &rows[1], -480) && s.tracks[0].parts[0].events[0].tick == 0);
    CHECK(eventlist_nudge(&s, &rows[1], -9999) && s.tracks[0].parts[0].events[0].tick == 0);   /* clamps at 0 */
    CHECK(eventlist_delete(&s, &rows[2]) && s.tracks[0].parts[0].nnotes == 0);
    CHECK(!eventlist_delete(&s, &rows[2]));                                   /* already gone */

    /* rows go stale after undo replaces the song: they must refuse, not crash */
    Row stale = {7, 0, ROW_NOTE, 0, 0};
    CHECK(!eventlist_apply_value(&s, &stale, FIELD_DATA1, 1) && !eventlist_nudge(&s, &stale, 1) &&
          !eventlist_delete(&s, &stale) && eventlist_note(&s, &stale) == NULL);
    eventlist_describe(&s, &stale, d);
    CHECK(strcmp(d[0], "?") == 0);

    free(rows);
    song_free(&s);

    /* an empty song has no rows and no allocation */
    Song empty;
    song_init(&empty, 480);
    CHECK(eventlist_build(&empty, &rows, &n) && n == 0 && rows == NULL);
    song_free(&empty);
}

/* Row classes, the display filter, insert, and a bend as one number. */
static void test_eventlist_kinds(void) {
    Song s = list_song();
    Part *p = &s.tracks[0].parts[0];
    part_add_event(p, (Event){10, 3, {0xE1, 0x05, 0x40}});               /* a bend: 8192 + 5 */
    part_add_event(p, (Event){20, 2, {0xD0, 33, 0}});                    /* channel pressure */
    part_add_event(p, (Event){30, 2, {0xC0, 5, 0}});                     /* program change */
    part_add_event(p, (Event){40, 3, {0xA0, 60, 20}});                   /* polyphonic pressure */
    part_add_event(p, (Event){50, 3, {0xF0, 0, 0}});                     /* something that is none of those */
    Row *rows;
    int all, n;
    CHECK(eventlist_build(&s, &rows, &all) && all == 8);
    int count[6] = {0};
    for (int i = 0; i < all; i++) {
        int c = eventlist_class(&s, &rows[i]);
        CHECK(c == LIST_NOTES || c == LIST_CONTROLLERS || c == LIST_BEND || c == LIST_PRESSURE || c == LIST_PROGRAM || c == LIST_OTHER);
        for (int b = 0; b < 6; b++) if (c == 1 << b) count[b]++;
    }
    CHECK(count[0] == 2 && count[1] == 1 && count[2] == 1 && count[3] == 2 && count[4] == 1 && count[5] == 1);
    CHECK(eventlist_class(&s, &(Row){0, 0, ROW_NOTE, 99, 0}) == 0);      /* a stale row */
    free(rows);

    CHECK(eventlist_build_filtered(&s, 0, &rows, &n) && n == all);
    free(rows);
    CHECK(eventlist_build_filtered(&s, LIST_NOTES, &rows, &n) && n == all - 2);
    for (int i = 0; i < n; i++) CHECK(eventlist_class(&s, &rows[i]) != LIST_NOTES);
    free(rows);
    CHECK(eventlist_build_filtered(&s, LIST_ALL_KINDS, &rows, &n) && n == 0 && rows == NULL);

    /* a bend reads and writes as one 14-bit number in the first data column and has no second */
    CHECK(eventlist_build_filtered(&s, LIST_ALL_KINDS & ~LIST_BEND, &rows, &n) && n == 1);
    char d[DESCRIBE_COLUMNS][DESCRIBE_WIDTH];
    eventlist_describe(&s, &rows[0], d);
    CHECK(strcmp(d[2], "Bend") == 0 && strcmp(d[4], "8197") == 0 && d[5][0] == 0);
    CHECK(eventlist_apply_value(&s, &rows[0], FIELD_DATA1, 16383) && p->events[eventlist_event(&s, &rows[0]) - p->events].b[1] == 0x7F);
    const Event *be = eventlist_event(&s, &rows[0]);
    CHECK(be->b[1] == 0x7F && be->b[2] == 0x7F);
    CHECK(eventlist_apply_value(&s, &rows[0], FIELD_DATA1, 99999) && be->b[2] == 0x7F && be->b[1] == 0x7F);   /* held to the top */
    CHECK(eventlist_apply_value(&s, &rows[0], FIELD_DATA1, 1000) && ((be->b[2] << 7) | be->b[1]) == 1000);
    CHECK(!eventlist_apply_value(&s, &rows[0], FIELD_DATA2, 5));
    free(rows);

    /* insert: the track's channel, the part's own time, and a kind that is not a note */
    int before = p->nevents;
    int at = eventlist_insert(&s, 0, 0, p->start + 100, LIST_CONTROLLERS);
    CHECK(at == before && p->events[at].tick == 100 && p->events[at].b[0] == (0xB0 | s.tracks[0].channel) && p->events[at].b[1] == 1);
    at = eventlist_insert(&s, 0, 0, p->start - 50, LIST_BEND);           /* before the part: at its start */
    CHECK(at >= 0 && p->events[at].tick == 0 && p->events[at].len == 3 && ((p->events[at].b[2] << 7) | p->events[at].b[1]) == 8192);
    at = eventlist_insert(&s, 0, 0, p->start, LIST_PRESSURE);
    CHECK(at >= 0 && p->events[at].len == 2 && (p->events[at].b[0] & 0xF0) == 0xD0);
    at = eventlist_insert(&s, 0, 0, p->start, LIST_PROGRAM);
    CHECK(at >= 0 && p->events[at].len == 2 && (p->events[at].b[0] & 0xF0) == 0xC0);
    CHECK(eventlist_insert(&s, 0, 0, 0, LIST_NOTES) == -1 && eventlist_insert(&s, 9, 0, 0, LIST_BEND) == -1 && eventlist_insert(&s, 0, 9, 0, LIST_BEND) == -1);
    song_free(&s);
}

int main(void) {
    test_eventlist_kinds();
    test_editing();
    test_drums();
    test_eventlist();
    return finish();
}
