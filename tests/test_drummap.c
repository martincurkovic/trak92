#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/drummap.h"
#include "core/drums.h"
#include "core/smf.h"

/* Two tracks with the same two notes: track 0 is a Drum Track, track 1 an ordinary one. */
static Song make_song(void) {
    Song s;
    song_init(&s, 480);
    for (int t = 0; t < 2; t++) {
        Track *tr = song_add_track(&s, t ? "Bass" : "Drums", t ? 0 : 9);
        Part *p = track_add_part(tr, 0, 1920, "p");
        part_add_note(p, (Note){0, 100, 36, 100, 9});
        part_add_note(p, (Note){480, 100, 38, 90, 9});
        part_add_event(p, (Event){10, 3, {0xA9, 36, 50}});          /* aftertouch on the kick */
        part_add_event(p, (Event){20, 3, {0xB9, 36, 7}});           /* a controller whose number is 36: not a note */
    }
    s.tracks[0].drum = 1;
    return s;
}

static void test_map(void) {
    DrumMap m;
    drum_map_standard(&m);
    CHECK(m.n == DRUMS_COUNT && m.sound[0].in == DRUMS_FIRST && m.sound[0].out == DRUMS_FIRST && m.sound[0].channel == -1);
    CHECK(strcmp(m.sound[0].name, "Kick") == 0 && strcmp(m.sound[2].name, "Snare") == 0);
    CHECK(drum_map_find(&m, 38) == 2 && drum_map_find(&m, 10) == -1);

    memset(&m, 0, sizeof m);
    CHECK(drum_map_add(&m, 36, 60, 9, "Bass drum") == 0 && drum_map_add(&m, 38, 62, -1, "Snare") == 1);
    CHECK(drum_map_add(&m, 36, 61, -1, "again") == -1 && m.n == 2);                 /* an input note has one sound */
    CHECK(drum_map_add(&m, 128, 0, -1, "x") == -1 && drum_map_add(&m, 1, 128, -1, "x") == -1);
    CHECK(drum_map_add(&m, 1, 1, 16, "x") == -1 && drum_map_add(&m, 1, 1, -2, "x") == -1 && m.n == 2);
    CHECK(drum_map_add(&m, 1, 1, 15, "a name much longer than a sound has room for") == 2);
    CHECK(strlen(m.sound[2].name) == DRUM_NAME_MAX - 1);
    drum_map_name(&m, 2, "Short");
    CHECK(strcmp(m.sound[2].name, "Short") == 0);
    drum_map_name(&m, 9, "nothing");                                                /* no such sound: ignored */

    CHECK(drum_map_aim(&m, 0, 70, 3) && m.sound[0].out == 70 && m.sound[0].channel == 3 && m.sound[0].in == 36);
    CHECK(!drum_map_aim(&m, 0, 200, 3) && !drum_map_aim(&m, 0, 70, 16) && !drum_map_aim(&m, 5, 70, 0));
    CHECK(m.sound[0].out == 70 && m.sound[0].channel == 3);                         /* a refused change changes nothing */

    for (int i = 3; i < DRUM_MAP_MAX; i++) CHECK(drum_map_add(&m, 61 + i, 61 + i, -1, "") == i);     /* inputs 64-124 are free */
    CHECK(m.n == DRUM_MAP_MAX && drum_map_add(&m, 127, 127, -1, "") == -1);         /* full */
}

static void test_apply(void) {
    DrumMap m = {0};
    drum_map_add(&m, 36, 60, 2, "Kick");           /* note 60 on channel 3 */
    drum_map_add(&m, 38, 62, -1, "Snare");         /* note 62, wherever it was */

    Event on = {0, 3, {0x99, 36, 100}};
    CHECK(drum_map_apply(&m, &on) && on.b[0] == 0x92 && on.b[1] == 60 && on.b[2] == 100);
    Event off = {0, 3, {0x89, 36, 0}};
    CHECK(drum_map_apply(&m, &off) && off.b[0] == 0x82 && off.b[1] == 60);
    Event touch = {0, 3, {0xA9, 38, 33}};
    CHECK(drum_map_apply(&m, &touch) && touch.b[0] == 0xA9 && touch.b[1] == 62 && touch.b[2] == 33);   /* the channel is kept */
    Event other = {0, 3, {0x99, 50, 100}};                                           /* no sound for it: as it is */
    CHECK(!drum_map_apply(&m, &other) && other.b[0] == 0x99 && other.b[1] == 50);
    Event cc = {0, 3, {0xB9, 36, 100}}, pc = {0, 2, {0xC9, 36, 0}}, bend = {0, 3, {0xE9, 36, 0}};
    CHECK(!drum_map_apply(&m, &cc) && cc.b[1] == 36);                                /* a controller number is not a note */
    CHECK(!drum_map_apply(&m, &pc) && pc.b[1] == 36 && !drum_map_apply(&m, &bend) && bend.b[1] == 36);
}

static int count_pitch(const Part *p, int pitch) {
    int n = 0;
    for (int i = 0; i < p->nnotes; i++) n += p->notes[i].pitch == pitch;
    return n;
}

static void test_retarget(void) {
    Song s = make_song();
    drum_map_add(&s.drum_map, 36, 60, -1, "Kick");
    drum_map_add(&s.drum_map, 38, 62, -1, "Snare");
    /* the sound's input note moves: the notes follow on Drum Tracks (and the aftertouch), not on the other track */
    CHECK(drum_retarget_input(&s, 0, 41));
    CHECK(s.drum_map.sound[0].in == 41 && s.drum_map.sound[0].out == 60);
    CHECK(count_pitch(&s.tracks[0].parts[0], 36) == 0 && count_pitch(&s.tracks[0].parts[0], 41) == 1);
    CHECK(s.tracks[0].parts[0].events[0].b[1] == 41 && s.tracks[0].parts[0].events[1].b[1] == 36);
    CHECK(count_pitch(&s.tracks[1].parts[0], 36) == 1 && s.tracks[1].parts[0].events[0].b[1] == 36);
    /* refused: another sound has it, or it is out of range, or there is no such sound */
    CHECK(!drum_retarget_input(&s, 0, 38) && s.drum_map.sound[0].in == 41 && count_pitch(&s.tracks[0].parts[0], 38) == 1);
    CHECK(!drum_retarget_input(&s, 0, 128) && !drum_retarget_input(&s, 7, 50) && !drum_retarget_input(&s, -1, 50));
    CHECK(drum_retarget_input(&s, 0, 41));                                           /* to itself: nothing to do */
    song_free(&s);
}

static void test_to_midi(void) {
    Song s = make_song();
    drum_map_add(&s.drum_map, 36, 60, 2, "Kick");
    s.tracks[0].parts[0].loop_len = 960;                                             /* looped: written out as real notes */
    CHECK(drum_track_to_midi(&s, 0, 1) && !s.tracks[0].drum);
    const Part *p = &s.tracks[0].parts[0];
    CHECK(p->loop_len == 0 && count_pitch(p, 60) == 2 && count_pitch(p, 36) == 0 && count_pitch(p, 38) == 2);
    CHECK(p->notes[0].channel == 2 && (p->notes[1].pitch == 38 ? p->notes[1].channel == 9 : 1));
    song_free(&s);

    /* "In notes": the flag goes, what was recorded stays */
    s = make_song();
    drum_map_add(&s.drum_map, 36, 60, 2, "Kick");
    CHECK(drum_track_to_midi(&s, 0, 0) && !s.tracks[0].drum && count_pitch(&s.tracks[0].parts[0], 36) == 1);
    CHECK(!drum_track_to_midi(&s, 5, 1) && !drum_track_to_midi(&s, -1, 0));
    song_free(&s);
}

static void test_playing_and_export(void) {
    Song s = make_song();
    drum_map_add(&s.drum_map, 36, 60, 2, "Kick");
    TaggedEvent *ev;
    int n;
    CHECK(song_events_tagged(&s, 0, &ev, &n) && n > 0);
    int drum_kick_on = 0, bass_kick_on = 0, stored_ok = 1;
    for (int i = 0; i < n; i++) {
        int status = ev[i].e.b[0] & 0xF0;
        if (status == 0x90 && ev[i].track == 0 && ev[i].e.b[1] == 60 && (ev[i].e.b[0] & 15) == 2) drum_kick_on++;
        if (status == 0x90 && ev[i].track == 1 && ev[i].e.b[1] == 36 && (ev[i].e.b[0] & 15) == 9) bass_kick_on++;
        if (ev[i].track == 0 && status == 0xB0 && ev[i].e.b[1] != 36) stored_ok = 0;      /* the controller is untouched */
    }
    CHECK(drum_kick_on == 1 && bass_kick_on == 1 && stored_ok);                      /* only the Drum Track is mapped */
    free(ev);
    CHECK(s.tracks[0].parts[0].notes[0].pitch == 36 && s.tracks[0].parts[0].notes[0].channel == 9);   /* nothing stored changed */

    Event *abs;
    CHECK(song_events_absolute(&s, &abs, &n));
    int sixty = 0;
    for (int i = 0; i < n; i++) sixty += (abs[i].b[0] & 0xF0) == 0x90 && abs[i].b[1] == 60;
    CHECK(sixty == 1);
    free(abs);

    /* the saved MIDI file is what plays: it has no map to apply later */
    for (int format0 = 0; format0 < 2; format0++) {
        size_t size;
        uint8_t *data = format0 ? smf_write_format0(&s, &size) : smf_write(&s, &size);
        Song back;
        const char *err = NULL;
        CHECK(data && smf_read(data, size, &back, &err));
        int mapped = 0, plain = 0;
        for (int t = 0; t < back.ntracks; t++)
            for (int i = 0; i < back.tracks[t].nparts; i++)
                for (int k = 0; k < back.tracks[t].parts[i].nnotes; k++) {
                    const Note *note = &back.tracks[t].parts[i].notes[k];
                    mapped += note->pitch == 60 && note->channel == 2;
                    plain += note->pitch == 36;
                }
        CHECK(mapped == 1 && plain == 1);                                            /* the bass track's kick note is untouched */
        song_free(&back);
        free(data);
    }

    /* a copy (undo takes one) keeps the map and the flag */
    Song copy;
    CHECK(song_clone(&copy, &s));
    CHECK(copy.drum_map.n == 1 && copy.drum_map.sound[0].out == 60 && strcmp(copy.drum_map.sound[0].name, "Kick") == 0);
    CHECK(copy.tracks[0].drum == 1 && copy.tracks[1].drum == 0);
    song_free(&copy);
    song_free(&s);
}

int main(void) {
    test_map();
    test_apply();
    test_retarget();
    test_to_midi();
    test_playing_and_export();
    return finish();
}
