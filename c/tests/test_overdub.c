#include <string.h>

#include "check.h"
#include "core/overdub.h"

static Song make_song(int start, int length) {
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "t", 0);
    track_add_part(t, start, length, "P");
    return s;
}

static Take take_of(Note *notes, int nn, Event *events, int ne) {
    Take t = {notes, nn, events, ne};
    return t;
}

static int pitches(const Part *p, int *out) {
    for (int i = 0; i < p->nnotes; i++) out[i] = p->notes[i].pitch;
    return p->nnotes;
}

int main(void) {
    int oom;

    /* take length: the end of the last note, or one past the last event */
    Note n1[] = {{0, 480, 60, 100, 0}};
    Event e1[] = {{200, 3, {0xB0, 7, 1}}};
    CHECK(overdub_take_length(n1, 1, NULL, 0) == 480);
    CHECK(overdub_take_length(NULL, 0, e1, 1) == 201);
    CHECK(overdub_take_length(NULL, 0, NULL, 0) == 1);

    /* the innermost part wins */
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "t", 0);
    track_add_part(t, 0, 4000, "outer");
    track_add_part(t, 1000, 500, "inner");
    CHECK(strcmp(overdub_containing_part(t, 1200)->name, "inner") == 0);
    CHECK(strcmp(overdub_containing_part(t, 200)->name, "outer") == 0);
    CHECK(overdub_containing_part(t, 5000) == NULL);
    CHECK(overdub_containing_part(t, 4000) == NULL);               /* end is exclusive */
    song_free(&s);

    /* NEW keeps the take intact in a fresh part, leaving the old one alone */
    s = make_song(0, 3840);
    Note nn[] = {{0, 240, 60, 100, 0}};
    Take take = take_of(nn, 1, NULL, 0);
    Part *p = overdub_apply(&s.tracks[0], 960, &take, OD_NEW, 1200, "Rec", &oom);
    CHECK(p && !oom && p->start == 960 && p->nnotes == 1 && p->notes[0].tick == 0);
    CHECK(s.tracks[0].nparts == 2 && s.tracks[0].parts[0].nnotes == 0);
    song_free(&s);

    /* MERGE offsets notes into the part under the start */
    s = make_song(0, 3840);
    part_add_note(&s.tracks[0].parts[0], (Note){0, 120, 60, 100, 0});
    Note nm[] = {{0, 240, 64, 100, 0}};
    take = take_of(nm, 1, NULL, 0);
    p = overdub_apply(&s.tracks[0], 1920, &take, OD_MERGE, 2200, "Rec", &oom);
    int pv[8];
    CHECK(p && p->nnotes == 2 && p->notes[0].tick == 0 && p->notes[1].tick == 1920 && p->length == 3840);
    CHECK(s.tracks[0].nparts == 1);
    song_free(&s);

    /* MERGE extends a part that is too short */
    s = make_song(0, 1000);
    Note ne[] = {{0, 480, 64, 100, 0}};
    take = take_of(ne, 1, NULL, 0);
    p = overdub_apply(&s.tracks[0], 900, &take, OD_MERGE, 1400, "Rec", &oom);
    CHECK(p && p->length == 1380);
    song_free(&s);

    /* MERGE creates a part when nothing covers the start */
    s = make_song(0, 480);
    Note nc[] = {{0, 240, 60, 100, 0}};
    take = take_of(nc, 1, NULL, 0);
    p = overdub_apply(&s.tracks[0], 1920, &take, OD_MERGE, 2200, "Rec", &oom);
    CHECK(p && s.tracks[0].nparts == 2 && p->start == 1920);
    song_free(&s);

    /* a silent MERGE over empty space leaves no part behind */
    song_init(&s, 480);
    song_add_track(&s, "t", 0);
    Take empty = {0};
    CHECK(overdub_apply(&s.tracks[0], 0, &empty, OD_MERGE, 960, "Rec", &oom) == NULL && !oom);
    CHECK(s.tracks[0].nparts == 0);
    CHECK(overdub_apply(&s.tracks[0], 0, &empty, OD_REPLACE, 960, "Rec", &oom) == NULL);
    song_free(&s);

    /* REPLACE removes only notes that START inside the recorded range */
    s = make_song(0, 3840);
    part_add_note(&s.tracks[0].parts[0], (Note){0, 120, 60, 100, 0});
    part_add_note(&s.tracks[0].parts[0], (Note){480, 120, 62, 100, 0});
    part_add_note(&s.tracks[0].parts[0], (Note){1440, 120, 64, 100, 0});
    p = overdub_apply(&s.tracks[0], 400, &empty, OD_REPLACE, 1400, "Rec", &oom);
    CHECK(p && pitches(p, pv) == 2 && pv[0] == 60 && pv[1] == 64);
    song_free(&s);

    /* REPLACE leaves controllers alone */
    s = make_song(0, 3840);
    part_add_event(&s.tracks[0].parts[0], (Event){500, 3, {0xB0, 7, 90}});
    p = overdub_apply(&s.tracks[0], 400, &empty, OD_REPLACE, 1400, "Rec", &oom);
    CHECK(p && p->nevents == 1 && p->events[0].tick == 500);
    song_free(&s);

    /* REPLACE adds the take after erasing */
    s = make_song(0, 3840);
    part_add_note(&s.tracks[0].parts[0], (Note){480, 120, 62, 100, 0});
    Note nr[] = {{0, 240, 67, 100, 0}};
    take = take_of(nr, 1, NULL, 0);
    p = overdub_apply(&s.tracks[0], 400, &take, OD_REPLACE, 1000, "Rec", &oom);
    CHECK(p && p->nnotes == 1 && p->notes[0].pitch == 67 && p->notes[0].tick == 400);
    song_free(&s);

    /* the take is copied, not consumed: applying it twice works */
    s = make_song(0, 3840);
    p = overdub_apply(&s.tracks[0], 0, &take, OD_MERGE, 500, "Rec", &oom);
    p = overdub_apply(&s.tracks[0], 0, &take, OD_MERGE, 500, "Rec", &oom);
    CHECK(p->nnotes == 2 && take.nnotes == 1);
    song_free(&s);

    return finish();
}
