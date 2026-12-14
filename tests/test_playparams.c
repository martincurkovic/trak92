#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/drummap.h"
#include "core/mtk.h"
#include "core/playparams.h"
#include "core/smf.h"

static Part make_part(int length) {
    Part p;
    memset(&p, 0, sizeof p);
    p.length = length;
    return p;
}

static PlayEffect fx_of(int transpose, int velocity, int compression, int length, int delay) {
    return (PlayEffect){transpose, velocity, compression, length, delay};
}

/* The note-ons of a part as played, in order: tick, pitch, velocity. */
typedef struct { int tick, pitch, velocity, end; } Played;
static int played(const Part *p, const PlayEffect *fx, Played *out, int max) {
    Event *m;
    int n, k = 0;
    if (!part_messages_fx(p, fx, &m, &n)) return -1;
    for (int i = 0; i < n && k < max; i++)
        if ((m[i].b[0] & 0xF0) == 0x90 && m[i].b[2] > 0) {
            out[k] = (Played){m[i].tick, m[i].b[1], m[i].b[2], -1};
            for (int j = i + 1; j < n; j++)                         /* its note off */
                if ((m[j].b[0] & 0xF0) == 0x80 && m[j].b[1] == m[i].b[1] && m[j].tick >= m[i].tick) { out[k].end = m[j].tick; break; }
            k++;
        }
    free(m);
    return k;
}

static void test_each_parameter(void) {
    Part p = make_part(1920);
    part_add_note(&p, (Note){0, 480, 60, 100, 0});
    part_add_note(&p, (Note){480, 240, 64, 80, 0});
    part_add_note(&p, (Note){960, 480, 120, 100, 0});
    part_add_note(&p, (Note){1440, 480, 5, 100, 0});
    part_add_event(&p, (Event){10, 3, {0xB0, 7, 90}});
    Played pl[8];

    /* nothing set, and the neutral effect, play exactly what is stored */
    Event *raw, *neutral = NULL;
    int nraw, nneutral;
    PlayEffect none = fx_of(0, 0, 100, 100, 0);
    CHECK(part_messages(&p, &raw, &nraw) && part_messages_fx(&p, &none, &neutral, &nneutral) && nraw == nneutral);
    CHECK(memcmp(raw, neutral, (size_t)nraw * sizeof *raw) == 0);
    free(raw);
    free(neutral);

    /* transpose: every note moves; one that leaves the keyboard is not played, and controllers are not touched */
    PlayEffect up = fx_of(12, 0, 100, 100, 0);
    CHECK(played(&p, &up, pl, 8) == 3);
    CHECK(pl[0].pitch == 72 && pl[1].pitch == 76 && pl[2].pitch == 17);            /* 120 + 12 is gone */
    PlayEffect down = fx_of(-12, 0, 100, 100, 0);
    CHECK(played(&p, &down, pl, 8) == 3 && pl[0].pitch == 48 && pl[1].pitch == 52 && pl[2].pitch == 108);    /* 5 - 12 is gone */
    Event *m;
    int n;
    CHECK(part_messages_fx(&p, &up, &m, &n));
    int cc = 0;
    for (int i = 0; i < n; i++) cc += (m[i].b[0] & 0xF0) == 0xB0 && m[i].b[1] == 7 && m[i].b[2] == 90;
    CHECK(cc == 1);
    free(m);

    /* velocity: an offset, kept between 1 and 127 */
    PlayEffect louder = fx_of(0, 50, 100, 100, 0), quieter = fx_of(0, -90, 100, 100, 0);
    CHECK(played(&p, &louder, pl, 8) == 4 && pl[0].velocity == 127 && pl[1].velocity == 127);
    CHECK(played(&p, &quieter, pl, 8) == 4 && pl[0].velocity == 10 && pl[1].velocity == 1);
    /* compression: a percentage of the velocity, then the offset */
    PlayEffect half = fx_of(0, 0, 50, 100, 0), twice = fx_of(0, 0, 200, 100, 0), both = fx_of(0, 10, 50, 100, 0);
    CHECK(played(&p, &half, pl, 8) == 4 && pl[0].velocity == 50 && pl[1].velocity == 40);
    CHECK(played(&p, &twice, pl, 8) == 4 && pl[0].velocity == 127 && pl[1].velocity == 127);
    CHECK(played(&p, &both, pl, 8) == 4 && pl[0].velocity == 60 && pl[1].velocity == 50);

    /* length: a percentage of each note's, never less than a tick */
    PlayEffect shorter = fx_of(0, 0, 100, 50, 0), longer = fx_of(0, 0, 100, 200, 0), tiny = fx_of(0, 0, 100, 1, 0);
    CHECK(played(&p, &shorter, pl, 8) == 4 && pl[0].end - pl[0].tick == 240 && pl[1].end - pl[1].tick == 120);
    CHECK(played(&p, &longer, pl, 8) == 4 && pl[0].end - pl[0].tick == 960);
    CHECK(played(&p, &tiny, pl, 8) == 4 && pl[0].end - pl[0].tick == 5 && pl[1].end - pl[1].tick == 2);
    Part one = make_part(480);
    part_add_note(&one, (Note){0, 1, 60, 100, 0});
    CHECK(played(&one, &tiny, pl, 8) == 1 && pl[0].end - pl[0].tick == 1);                 /* a 1-tick note stays a tick */
    part_free(&one);
    /* a longer note cannot run past the end of its part */
    Part tail = make_part(1000);
    part_add_note(&tail, (Note){800, 100, 60, 100, 0});
    CHECK(played(&tail, &longer, pl, 8) == 1 && pl[0].end == 1000);
    part_free(&tail);

    /* delay: later or earlier, inside the part; what would leave either end is not played */
    PlayEffect later = fx_of(0, 0, 100, 100, 96);
    CHECK(played(&p, &later, pl, 8) == 4 && pl[0].tick == 96 && pl[1].tick == 576 && pl[3].tick == 1536);
    PlayEffect push = fx_of(0, 0, 100, 100, -100);
    CHECK(played(&p, &push, pl, 8) == 3 && pl[0].tick == 380 && pl[0].pitch == 64);       /* the note at 0 would start before the part */
    PlayEffect way = fx_of(0, 0, 100, 100, 600);
    CHECK(played(&p, &way, pl, 8) == 3 && pl[0].tick == 600 && pl[1].tick == 1080 && pl[2].tick == 1560);       /* 1440 + 600 is past the end */
    PlayEffect pastend = fx_of(0, 0, 100, 100, 1500);
    CHECK(played(&p, &pastend, pl, 8) == 1 && pl[0].tick == 1500);                         /* only the first still fits */
    Part edge = make_part(1000);
    part_add_note(&edge, (Note){900, 300, 60, 100, 0});
    PlayEffect small = fx_of(0, 0, 100, 100, 50);
    CHECK(played(&edge, &small, pl, 8) == 1 && pl[0].tick == 950 && pl[0].end == 1000);   /* its end is cut at the part's */
    part_free(&edge);
    CHECK(part_messages_fx(&p, &push, &m, &n));
    int ev_tick = -999;
    for (int i = 0; i < n; i++) if ((m[i].b[0] & 0xF0) == 0xB0) ev_tick = m[i].tick;
    CHECK(ev_tick == -999);                                                                 /* the controller at 10 would be at -90 */
    free(m);
    CHECK(part_messages_fx(&p, &later, &m, &n));
    for (int i = 0; i < n; i++) if ((m[i].b[0] & 0xF0) == 0xB0) ev_tick = m[i].tick;
    CHECK(ev_tick == 106);                                                                  /* events are delayed too */
    free(m);
    part_free(&p);
}

static void test_loops_and_combining(void) {
    Part p = make_part(1920);
    p.loop_len = 480;
    part_add_note(&p, (Note){0, 100, 60, 100, 0});
    part_add_note(&p, (Note){240, 100, 62, 100, 0});
    Played pl[16];
    PlayEffect none = fx_of(0, 0, 100, 100, 0);
    CHECK(played(&p, &none, pl, 16) == 8);
    PlayEffect fx = fx_of(3, 0, 100, 100, 100);
    int n = played(&p, &fx, pl, 16);
    CHECK(n == 8 && pl[0].tick == 100 && pl[0].pitch == 63 && pl[1].tick == 340 && pl[2].tick == 580);     /* every pass, shifted */
    CHECK(pl[7].tick == 1920 - 480 + 340 && pl[7].end <= 1920);
    PlayEffect late = fx_of(0, 0, 100, 100, 1700);
    n = played(&p, &late, pl, 16);
    CHECK(n == 1 && pl[0].tick == 1700);                                                 /* only what still fits: 240 + 1700 is past the end */
    part_free(&p);

    /* a track's set and a part's: transpose, velocity and delay add; compression and length multiply */
    PlayParams track = {2, 10, 50, 0, 10}, part = {3, -4, 200, 50, 5};
    PlayEffect e;
    play_effect(&track, &part, &e);
    CHECK(e.transpose == 5 && e.velocity == 6 && e.compression == 100 && e.length == 50 && e.delay == 15);
    play_effect(NULL, NULL, &e);
    CHECK(e.transpose == 0 && e.velocity == 0 && e.compression == 100 && e.length == 100 && e.delay == 0);
    PlayParams zero = {0};
    play_effect(&zero, &zero, &e);
    CHECK(e.compression == 100 && e.length == 100);                                      /* zero is "off", not zero percent */
    PlayParams slight = {0, 0, 1, 1, 0}, again = {0, 0, 1, 1, 0};
    play_effect(&slight, &again, &e);
    CHECK(e.compression == 1 && e.length == 1);                                          /* never below 1 percent */
}

static void test_bookkeeping(void) {
    PlayParams p = {0};
    CHECK(playparams_neutral(&p));
    CHECK(strcmp(playparam_name(PP_TRANSPOSE), "Transpose") == 0 && strcmp(playparam_name(PP_DELAY), "Delay") == 0 && playparam_name(99)[0] == 0);
    CHECK(playparam_set(&p, PP_TRANSPOSE, 7, 480) && !playparam_set(&p, PP_TRANSPOSE, 7, 480) && playparam_get(&p, PP_TRANSPOSE) == 7);
    CHECK(playparam_set(&p, PP_TRANSPOSE, 500, 480) && p.transpose == 96);               /* brought in range */
    CHECK(playparam_set(&p, PP_TRANSPOSE, -500, 480) && p.transpose == -96);
    CHECK(playparam_set(&p, PP_VELOCITY, 300, 480) && p.velocity == 127 && playparam_set(&p, PP_VELOCITY, -300, 480) && p.velocity == -127);
    CHECK(playparam_set(&p, PP_COMPRESSION, 999, 480) && p.compression == 400);
    CHECK(playparam_set(&p, PP_COMPRESSION, -5, 480) && p.compression == 0);             /* below 0 is off */
    CHECK(playparam_set(&p, PP_LENGTH, 250, 480) && p.length == 250);
    CHECK(playparam_set(&p, PP_DELAY, 99999, 480) && p.delay == 480 * 16 && playparam_set(&p, PP_DELAY, -99999, 96) && p.delay == -96 * 16);
    CHECK(!playparam_set(&p, 77, 1, 480) && playparam_get(&p, 77) == 0 && playparam_clamp(77, 5, 480) == 0);
    CHECK(!playparams_neutral(&p));
    p = (PlayParams){0};
    CHECK(playparams_neutral(&p));
}

static int same_messages(const Event *a, int na, const Event *b, int nb) {
    if (na != nb) return 0;
    for (int i = 0; i < na; i++)
        if (a[i].tick != b[i].tick || a[i].len != b[i].len || memcmp(a[i].b, b[i].b, a[i].len)) return 0;
    return 1;
}

static Song make_song(void) {
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "Lead", 0);
    Part *a = track_add_part(t, 0, 1920, "A");
    part_add_note(a, (Note){0, 480, 60, 100, 0});
    part_add_note(a, (Note){480, 240, 64, 80, 0});
    part_add_event(a, (Event){100, 3, {0xB0, 1, 50}});
    Part *b = track_add_part(t, 1920, 1920, "B");
    b->loop_len = 960;
    part_add_note(b, (Note){0, 480, 67, 90, 0});
    part_add_note(b, (Note){480, 240, 69, 70, 0});
    return s;
}

static void test_song_level(void) {
    Song s = make_song();
    s.tracks[0].play = (PlayParams){2, 5, 0, 50, 24};
    s.tracks[0].parts[1].play = (PlayParams){1, 0, 50, 0, 0};
    Event *m;
    int n;
    CHECK(song_part_messages(&s, 0, 0, &m, &n));
    Played first[8];
    PlayEffect e;
    play_effect(&s.tracks[0].play, &s.tracks[0].parts[0].play, &e);
    CHECK(e.transpose == 2 && e.length == 50 && e.delay == 24);
    int k = 0;
    for (int i = 0; i < n; i++) if ((m[i].b[0] & 0xF0) == 0x90) first[k++] = (Played){m[i].tick, m[i].b[1], m[i].b[2], 0};
    CHECK(k == 2 && first[0].pitch == 62 && first[0].tick == 24 && first[0].velocity == 105 && first[1].pitch == 66);
    free(m);
    /* the part's own set joins the track's */
    CHECK(song_part_messages(&s, 0, 1, &m, &n));
    k = 0;
    for (int i = 0; i < n; i++) if ((m[i].b[0] & 0xF0) == 0x90) first[k++] = (Played){m[i].tick, m[i].b[1], m[i].b[2], 0};
    CHECK(first[0].pitch == 67 + 3 && first[0].velocity == (90 * 50 + 50) / 100 + 5 && first[0].tick == 24);
    free(m);

    /* what the song plays: the tagged messages carry them, the stored notes do not change */
    TaggedEvent *tagged;
    CHECK(song_events_tagged(&s, 0, &tagged, &n));
    int found = 0;
    for (int i = 0; i < n; i++) found += (tagged[i].e.b[0] & 0xF0) == 0x90 && tagged[i].e.b[1] == 62 && tagged[i].e.tick == 24;
    CHECK(found == 1);
    free(tagged);
    CHECK(s.tracks[0].parts[0].notes[0].pitch == 60 && s.tracks[0].parts[0].notes[0].tick == 0 && s.tracks[0].parts[0].notes[0].velocity == 100);

    /* a Drum Track: the parameters first, then the map */
    s.tracks[0].drum = 1;
    drum_map_add(&s.drum_map, 62, 36, 9, "x");                       /* input 62 is what 60 + 2 becomes */
    CHECK(song_events_tagged(&s, 0, &tagged, &n));
    int mapped = 0;
    for (int i = 0; i < n; i++) mapped += (tagged[i].e.b[0] & 0xF0) == 0x90 && tagged[i].e.b[1] == 36 && (tagged[i].e.b[0] & 15) == 9;
    CHECK(mapped == 1);
    free(tagged);
    s.tracks[0].drum = 0;

    /* a saved MIDI file holds what plays (it has no parameters of its own) */
    size_t size;
    uint8_t *data = smf_write(&s, &size);
    Song back;
    const char *err;
    CHECK(data && smf_read(data, size, &back, &err));
    CHECK(back.ntracks == 1 && back.tracks[0].parts[0].nnotes == 2 + 4);                 /* both parts' notes, the loop written out */
    int has62 = 0, raw60 = 0;
    for (int i = 0; i < back.tracks[0].parts[0].nnotes; i++) { has62 += back.tracks[0].parts[0].notes[i].pitch == 62; raw60 += back.tracks[0].parts[0].notes[i].pitch == 60; }
    CHECK(has62 == 1 && raw60 == 0);
    song_free(&back);
    free(data);
    data = smf_write_format0(&s, &size);
    CHECK(data && smf_read(data, size, &back, &err));
    has62 = 0;
    for (int t = 0; t < back.ntracks; t++) for (int i = 0; i < back.tracks[t].parts[0].nnotes; i++) has62 += back.tracks[t].parts[0].notes[i].pitch == 62;
    CHECK(has62 == 1);
    song_free(&back);
    free(data);

    /* a copy (undo takes one) keeps the parameters */
    Song c;
    CHECK(song_clone(&c, &s));
    CHECK(c.tracks[0].play.transpose == 2 && c.tracks[0].parts[1].play.compression == 50 && c.tracks[0].parts[0].play.transpose == 0);
    song_free(&c);
    song_free(&s);
}

static void test_freeze(void) {
    Song s = make_song();
    s.tracks[0].play = (PlayParams){2, 5, 0, 50, 24};
    s.tracks[0].parts[0].play = (PlayParams){1, -3, 0, 0, 10};
    s.tracks[0].parts[1].play = (PlayParams){-2, 0, 80, 0, 0};
    Event *before[2], *after[2];
    int nbefore[2], nafter[2];
    for (int i = 0; i < 2; i++) CHECK(song_part_messages(&s, 0, i, &before[i], &nbefore[i]));

    /* every part: what they play stays exactly the same; the parameters are gone, and loops are written out */
    int changed = playparams_freeze(&s, 0, NULL, 0);
    CHECK(changed == 3);                                                    /* two parts, and the track's own set */
    CHECK(playparams_neutral(&s.tracks[0].play) && playparams_neutral(&s.tracks[0].parts[0].play) && playparams_neutral(&s.tracks[0].parts[1].play));
    CHECK(s.tracks[0].parts[1].loop_len == 0 && s.tracks[0].parts[1].nnotes == 4);
    for (int i = 0; i < 2; i++) {
        CHECK(song_part_messages(&s, 0, i, &after[i], &nafter[i]));
        CHECK(same_messages(before[i], nbefore[i], after[i], nafter[i]));
        free(after[i]);
    }
    CHECK(s.tracks[0].parts[0].notes[0].pitch == 63 && s.tracks[0].parts[0].notes[0].tick == 34);   /* 60 + 2 + 1, 0 + 24 + 10 */
    CHECK(playparams_freeze(&s, 0, NULL, 0) == 0);                          /* again: nothing to do */
    for (int i = 0; i < 2; i++) free(before[i]);

    /* only some parts: they take their own parameters, and the track's stay for everyone */
    song_free(&s);
    s = make_song();
    s.tracks[0].play = (PlayParams){2, 0, 0, 0, 0};
    s.tracks[0].parts[0].play = (PlayParams){1, 5, 0, 0, 0};
    s.tracks[0].parts[1].play = (PlayParams){0, 0, 0, 50, 0};
    for (int i = 0; i < 2; i++) CHECK(song_part_messages(&s, 0, i, &before[i], &nbefore[i]));
    int only[] = {0};
    CHECK(playparams_freeze(&s, 0, only, 1) == 1);
    CHECK(playparams_neutral(&s.tracks[0].parts[0].play) && s.tracks[0].play.transpose == 2 && s.tracks[0].parts[1].play.length == 50);
    CHECK(s.tracks[0].parts[0].notes[0].pitch == 61 && s.tracks[0].parts[0].notes[0].velocity == 105);   /* its own 1 and 5, not the track's 2 */
    for (int i = 0; i < 2; i++) {
        CHECK(song_part_messages(&s, 0, i, &after[i], &nafter[i]));
        CHECK(same_messages(before[i], nbefore[i], after[i], nafter[i]));            /* the track's set still applies to both */
        free(after[i]);
        free(before[i]);
    }
    int both[] = {1, 0, 7, -1, 1};                                          /* repeated and bad indices are ignored */
    CHECK(playparams_freeze(&s, 0, both, 5) == 3);                          /* both parts (part 0 now takes the track's set too), and the track's own */
    CHECK(playparams_neutral(&s.tracks[0].play));
    CHECK(playparams_freeze(&s, 5, NULL, 0) == 0 && playparams_freeze(&s, -1, NULL, 0) == 0);        /* no such track */

    /* a track with no parts: Freeze just turns its set off */
    song_add_track(&s, "Empty", 1);
    s.tracks[1].play.transpose = 4;
    CHECK(playparams_freeze(&s, 1, NULL, 0) == 1 && playparams_neutral(&s.tracks[1].play));

    /* the frozen notes obey the limits as playing does: one moved off the keyboard is gone */
    Track *t = song_add_track(&s, "High", 2);
    Part *p = track_add_part(t, 0, 960, "p");
    part_add_note(p, (Note){0, 100, 120, 100, 0});
    part_add_note(p, (Note){100, 100, 60, 100, 0});
    t->play.transpose = 20;
    CHECK(playparams_freeze(&s, 2, NULL, 0) == 2);
    CHECK(s.tracks[2].parts[0].nnotes == 1 && s.tracks[2].parts[0].notes[0].pitch == 80);
    song_free(&s);
}

static void test_file(void) {
    Song s = make_song();
    s.tracks[0].play = (PlayParams){-7, 12, 150, 75, -48};
    s.tracks[0].parts[1].play = (PlayParams){96, -127, 400, 1, 7680};
    size_t size;
    uint8_t *data = mtk_write(&s, NULL, &size);
    Song back;
    const char *err = NULL;
    CHECK(data && mtk_read(data, size, &back, NULL, &err));
    CHECK(memcmp(&back.tracks[0].play, &s.tracks[0].play, sizeof(PlayParams)) == 0);
    CHECK(memcmp(&back.tracks[0].parts[1].play, &s.tracks[0].parts[1].play, sizeof(PlayParams)) == 0);
    CHECK(playparams_neutral(&back.tracks[0].parts[0].play));
    song_free(&back);
    free(data);
    song_free(&s);
}

int main(void) {
    test_each_parameter();
    test_loops_and_combining();
    test_bookkeeping();
    test_song_level();
    test_freeze();
    test_file();
    return finish();
}
