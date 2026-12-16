#include "check.h"
#include "core/history.h"

static Song make_song(int pitch) {
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "t", 0);
    Part *p = track_add_part(t, 0, 480, "p");
    part_add_note(p, (Note){0, 240, (uint8_t)pitch, 100, 0});
    return s;
}
static int pitch_of(const Song *s) { return s->tracks[0].parts[0].notes[0].pitch; }

int main(void) {
    /* undo and redo restore state */
    Song song = make_song(60);
    History h;
    history_init(&h, 0);
    CHECK(history_push(&h, &song));
    song.tracks[0].parts[0].notes[0].pitch = 72;
    CHECK(history_undo(&h, &song) && pitch_of(&song) == 60);
    CHECK(history_can_redo(&h));
    CHECK(history_redo(&h, &song) && pitch_of(&song) == 72);

    /* an empty stack is a no-op and leaves the song alone */
    History empty;
    history_init(&empty, 0);
    CHECK(!history_undo(&empty, &song) && pitch_of(&song) == 72);
    CHECK(!history_redo(&empty, &song) && pitch_of(&song) == 72);
    history_free(&empty);

    /* a memory budget: with a song too big for 64 steps, the oldest go, but the last HISTORY_KEEP always stay; a song that fits keeps them all */
    {
        Song big = make_song(60);
        for (int i = 0; i < 2000; i++) part_add_note(&big.tracks[0].parts[0], (Note){i * 10, 5, 60, 90, 0});
        CHECK(song_bytes(&big) > 2000 * sizeof(Note));
        History a, b;
        history_init(&a, 0);
        history_init(&b, 0);
        a.budget = 3 * song_bytes(&big) + 1000;                       /* room for about three */
        for (int i = 0; i < 20; i++) { CHECK(history_push(&a, &big)); CHECK(history_push(&b, &big)); }
        CHECK(a.npast == HISTORY_KEEP);                                /* held to the floor: eight, though three would fit the budget */
        CHECK(b.npast == 20);                                          /* the default budget is far more than twenty of these */
        a.budget = 1 << 30;
        for (int i = 0; i < 20; i++) CHECK(history_push(&a, &big));
        CHECK(a.npast == 28);
        CHECK(history_undo(&a, &big) && a.npast == 27);
        history_free(&a);
        history_free(&b);
        song_free(&big);
    }

    /* push clears redo and the limit drops the oldest */
    History two;
    history_init(&two, 2);
    for (int pitch = 61; pitch <= 63; pitch++) {
        history_push(&two, &song);
        song.tracks[0].parts[0].notes[0].pitch = (uint8_t)pitch;
    }
    CHECK(two.npast == 2);
    CHECK(history_undo(&two, &song));
    CHECK(history_can_redo(&two));
    history_push(&two, &song);
    CHECK(!history_can_redo(&two));

    history_free(&two);

    /* `edits` changes with every push, undo and redo, and a dropped snapshot un-counts: it is how
     * the app knows whether the song differs from the file */
    History e;
    history_init(&e, 0);
    unsigned start = e.edits;
    history_push(&e, &song);
    CHECK(e.edits == start + 1);
    history_drop_last(&e);
    CHECK(e.edits == start);
    history_drop_last(&e);                                   /* nothing to drop: no change */
    CHECK(e.edits == start);
    history_push(&e, &song);
    unsigned pushed = e.edits;
    history_undo(&e, &song);
    CHECK(e.edits != pushed);
    unsigned undone = e.edits;
    history_redo(&e, &song);
    CHECK(e.edits != undone && e.edits != pushed);
    unsigned before_noop = e.edits;
    history_redo(&e, &song);                                 /* nothing to redo: no change */
    CHECK(e.edits == before_noop);
    history_free(&e);

    history_free(&h);
    song_free(&song);
    return finish();
}
