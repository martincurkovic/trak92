#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/drummap.h"
#include "core/mtk.h"
#include "core/playparams.h"
#include "core/scheduler.h"
#include "core/smf.h"

/* A set with only the five transforms (the rest off), for tests that do not care about the patch. */
static PlayParams pp5(int transpose, int velocity, int compression, int length, int delay) {
    PlayParams p;
    memset(&p, 0, sizeof p);
    p.transpose = transpose; p.velocity = velocity; p.compression = compression; p.length = length; p.delay = delay;
    return p;
}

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
    PlayParams track = pp5(2, 10, 50, 0, 10);
    PlayParams part = pp5(3, -4, 200, 50, 5);
    PlayEffect e;
    play_effect(&track, &part, &e);
    CHECK(e.transpose == 5 && e.velocity == 6 && e.compression == 100 && e.length == 50 && e.delay == 15);
    play_effect(NULL, NULL, &e);
    CHECK(e.transpose == 0 && e.velocity == 0 && e.compression == 100 && e.length == 100 && e.delay == 0);
    PlayParams zero = {0};
    play_effect(&zero, &zero, &e);
    CHECK(e.compression == 100 && e.length == 100);                                      /* zero is "off", not zero percent */
    PlayParams slight = pp5(0, 0, 1, 1, 0);
    PlayParams again = pp5(0, 0, 1, 1, 0);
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

/* The bank, program and volume a part sends at its start. */
static void test_patch_values(void) {
    PlayParams p = {0};
    CHECK(playparam_off(PP_TRANSPOSE) == 0 && playparam_off(PP_DELAY) == 0 && playparam_off(PP_BANK) == -1 &&
          playparam_off(PP_PROGRAM) == -1 && playparam_off(PP_VOLUME) == -1);
    CHECK(strcmp(playparam_name(PP_BANK), "Bank") == 0 && strcmp(playparam_name(PP_PROGRAM), "Program") == 0 && strcmp(playparam_name(PP_VOLUME), "Volume") == 0);
    CHECK(PP_COUNT == 9 && playparam_get(&p, PP_BANK) == -1 && playparam_get(&p, PP_PROGRAM) == -1 && playparam_get(&p, PP_VOLUME) == -1);   /* off */
    CHECK(playparam_set(&p, PP_VOLUME, 0, 480) && playparam_get(&p, PP_VOLUME) == 0 && p.volume == 1 && !playparams_neutral(&p));     /* 0 is a real volume */
    CHECK(!playparam_set(&p, PP_VOLUME, 0, 480));
    CHECK(playparam_set(&p, PP_VOLUME, 500, 480) && playparam_get(&p, PP_VOLUME) == 127);
    CHECK(playparam_set(&p, PP_VOLUME, -1, 480) && playparam_get(&p, PP_VOLUME) == -1 && p.volume == 0);
    CHECK(playparam_set(&p, PP_PROGRAM, 1, 480) && p.program == 1 && playparam_get(&p, PP_PROGRAM) == 1);                    /* shown from 1 */
    CHECK(playparam_set(&p, PP_PROGRAM, 0, 480) == 0 && p.program == 1);                                                      /* 0 is brought up to 1 */
    CHECK(playparam_set(&p, PP_PROGRAM, 999, 480) && playparam_get(&p, PP_PROGRAM) == 128 && p.program == 128);
    CHECK(playparam_set(&p, PP_PROGRAM, -9, 480) && p.program == 0);
    CHECK(playparam_set(&p, PP_BANK, 0, 480) && p.bank == 1 && playparam_get(&p, PP_BANK) == 0);
    CHECK(playparam_set(&p, PP_BANK, 99999, 480) && playparam_get(&p, PP_BANK) == 16383 && p.bank == 16384);
    CHECK(playparam_set(&p, PP_BANK, -50, 480) && p.bank == 0 && playparams_neutral(&p));
    CHECK(playparam_stored_ok(PP_BANK, 16384, 480) && !playparam_stored_ok(PP_BANK, 16385, 480) && !playparam_stored_ok(PP_BANK, -1, 480));
    CHECK(playparam_stored_ok(PP_PROGRAM, 128, 480) && !playparam_stored_ok(PP_PROGRAM, 129, 480));
    CHECK(playparam_stored_ok(PP_VOLUME, 128, 480) && !playparam_stored_ok(PP_VOLUME, 129, 480) && !playparam_stored_ok(PP_VOLUME, -1, 480));
    CHECK(playparam_stored_ok(PP_TRANSPOSE, -96, 480) && !playparam_stored_ok(PP_TRANSPOSE, 97, 480) && playparam_stored_ok(PP_COMPRESSION, 0, 480));
}

static Song patch_song(void) {
    Song s;
    song_init(&s, 480);
    Track *a = song_add_track(&s, "A", 2);
    Part *p0 = track_add_part(a, 0, 1920, "first");
    part_add_note(p0, (Note){0, 480, 60, 100, 2});
    part_add_note(p0, (Note){480, 480, 62, 100, 2});
    Part *p1 = track_add_part(a, 1920, 1920, "second");
    part_add_note(p1, (Note){0, 480, 64, 100, 5});                         /* a different channel */
    part_add_note(p1, (Note){480, 480, 65, 100, 7});
    track_add_part(a, 3840, 960, "blank");                                  /* no notes at all */
    return s;
}

static int count_status(const Event *m, int n, int status) {
    int k = 0;
    for (int i = 0; i < n; i++) k += (m[i].b[0] & 0xF0) == status;
    return k;
}

static void test_patch_messages(void) {
    Song s = patch_song();
    Event ev[64];
    CHECK(song_patch_events(&s, 0, 0, ev, 64) == 0 && song_patch_events(&s, 9, 0, ev, 64) == 0);                    /* nothing set */

    /* the track's values are every part's default: bank MSB, bank LSB, program, volume, in that order, on the part's channel */
    playparam_set(&s.tracks[0].play, PP_BANK, 300, 480);                    /* 300 = 2 * 128 + 44 */
    playparam_set(&s.tracks[0].play, PP_PROGRAM, 25, 480);
    playparam_set(&s.tracks[0].play, PP_VOLUME, 100, 480);
    int n = song_patch_events(&s, 0, 0, ev, 64);
    CHECK(n == 4);
    CHECK(ev[0].len == 3 && ev[0].b[0] == 0xB2 && ev[0].b[1] == 0 && ev[0].b[2] == 2);
    CHECK(ev[1].len == 3 && ev[1].b[0] == 0xB2 && ev[1].b[1] == 32 && ev[1].b[2] == 44);
    CHECK(ev[2].len == 2 && ev[2].b[0] == 0xC2 && ev[2].b[1] == 24);                                                 /* program 25 is sent as 24 */
    CHECK(ev[3].len == 3 && ev[3].b[0] == 0xB2 && ev[3].b[1] == 7 && ev[3].b[2] == 100);
    for (int i = 0; i < n; i++) CHECK(ev[i].tick == 0);

    /* a part with notes on two channels sends to each (lowest first) */
    n = song_patch_events(&s, 0, 1, ev, 64);
    CHECK(n == 8 && ev[0].b[0] == 0xB5 && ev[3].b[0] == 0xB5 && ev[4].b[0] == 0xB7 && ev[6].b[0] == 0xC7);
    /* one with no notes: the track's channel */
    n = song_patch_events(&s, 0, 2, ev, 64);
    CHECK(n == 4 && ev[0].b[0] == 0xB2);                                                                             /* the track's channel 3 */
    s.tracks[0].channel = 9;
    n = song_patch_events(&s, 0, 2, ev, 64);
    CHECK(n == 4 && ev[0].b[0] == 0xB9 && ev[2].b[0] == 0xC9);
    /* the track's own, from no part: every channel its parts use */
    n = song_patch_events(&s, 0, -1, ev, 64);
    CHECK(n == 12);

    /* a part overrides one value and not the others; a bank alone sends only its two controllers */
    playparam_set(&s.tracks[0].parts[0].play, PP_PROGRAM, 1, 480);
    playparam_set(&s.tracks[0].parts[0].play, PP_VOLUME, 0, 480);
    n = song_patch_events(&s, 0, 0, ev, 64);
    CHECK(n == 4 && ev[2].b[0] == 0xC2 && ev[2].b[1] == 0 && ev[3].b[2] == 0 && ev[1].b[2] == 44);                  /* program 1, volume 0, the track's bank */
    song_free(&s);
    s = patch_song();
    playparam_set(&s.tracks[0].parts[0].play, PP_BANK, 16383, 480);
    n = song_patch_events(&s, 0, 0, ev, 64);
    CHECK(n == 2 && ev[0].b[2] == 127 && ev[1].b[2] == 127);
    playparam_set(&s.tracks[0].parts[0].play, PP_BANK, -1, 480);
    playparam_set(&s.tracks[0].parts[0].play, PP_PROGRAM, 128, 480);
    n = song_patch_events(&s, 0, 0, ev, 64);
    CHECK(n == 1 && ev[0].len == 2 && ev[0].b[1] == 127);
    CHECK(song_patch_events(&s, 0, 0, ev, 0) == 0);                                                                  /* no room: nothing written */
    song_free(&s);
}

static void test_patch_in_the_stream(void) {
    Song s = patch_song();
    playparam_set(&s.tracks[0].play, PP_PROGRAM, 10, 480);
    playparam_set(&s.tracks[0].parts[1].play, PP_PROGRAM, 20, 480);
    playparam_set(&s.tracks[0].parts[1].play, PP_VOLUME, 64, 480);
    s.tracks[0].play.delay = 100;                                        /* delay moves the notes, not the patch */

    Event *m;
    int n;
    CHECK(song_part_messages(&s, 0, 0, &m, &n));
    CHECK(m[0].b[0] == 0xC2 && m[0].b[1] == 9 && m[0].tick == 0);                                     /* first, at the part's start */
    int first_note = -1;
    for (int i = 0; i < n; i++) if ((m[i].b[0] & 0xF0) == 0x90) { first_note = m[i].tick; break; }
    CHECK(first_note == 100 && count_status(m, n, 0xC0) == 1);
    free(m);

    CHECK(song_part_messages(&s, 0, 1, &m, &n));                                                     /* a program and volume of its own, on two channels */
    CHECK(count_status(m, n, 0xC0) == 2 && m[0].b[0] == 0xC5 && m[0].b[1] == 19 && m[1].b[0] == 0xB5 && m[1].b[2] == 64);
    free(m);

    CHECK(song_part_messages(&s, 0, 2, &m, &n));                                                     /* a part with nothing in it still sends */
    CHECK(n == 1 && m[0].b[0] == 0xC2 && m[0].b[1] == 9);
    free(m);

    /* looped: once, at the part's start, not on every pass */
    s.tracks[0].parts[0].loop_len = 480;
    CHECK(song_part_messages(&s, 0, 0, &m, &n));
    CHECK(count_status(m, n, 0xC0) == 1 && count_status(m, n, 0x90) == 4);
    free(m);

    /* in what the song plays, with the right times, and from a start part-way through (chase) */
    TaggedEvent *tagged;
    CHECK(song_events_tagged(&s, 0, &tagged, &n));
    int pcs = 0, at_second = 0;
    for (int i = 0; i < n; i++) if ((tagged[i].e.b[0] & 0xF0) == 0xC0) { pcs++; at_second += tagged[i].e.tick == 1920; }
    CHECK(pcs == 1 + 2 + 1 && at_second == 2);
    free(tagged);
    Schedule sc = {0};
    CHECK(schedule_build(&s, 2400, &sc));                                                            /* inside the second part */
    int c5 = 0, v5 = 0, c2 = 0;
    for (int i = 0; i < sc.n; i++) {
        const Event *e = &sc.items[i].msg;
        if (sc.items[i].seconds > 0.0001) break;
        if (e->b[0] == 0xC5 && e->b[1] == 19) c5++;
        if (e->b[0] == 0xB5 && e->b[1] == 7 && e->b[2] == 64) v5++;
        if (e->b[0] == 0xC2) c2++;
    }
    CHECK(c5 == 1 && v5 == 1 && c2 == 1);                                                            /* the latest of each, before the first note */
    schedule_free(&sc);

    /* a muted part sends nothing, as it plays nothing */
    s.tracks[0].parts[1].mute = 1;
    CHECK(song_events_tagged(&s, 0, &tagged, &n));
    pcs = 0;
    for (int i = 0; i < n; i++) pcs += (tagged[i].e.b[0] & 0xF0) == 0xC0 && tagged[i].e.tick == 1920;
    CHECK(pcs == 0);
    free(tagged);
    s.tracks[0].parts[1].mute = 0;

    /* a MIDI file holds them */
    size_t size;
    uint8_t *data = smf_write(&s, &size);
    Song back;
    const char *err;
    CHECK(data && smf_read(data, size, &back, &err));
    int pcs_back = 0, vols = 0;
    for (int i = 0; i < back.tracks[0].parts[0].nevents; i++) {
        const Event *e = &back.tracks[0].parts[0].events[i];
        pcs_back += (e->b[0] & 0xF0) == 0xC0;
        vols += (e->b[0] & 0xF0) == 0xB0 && e->b[1] == 7;
    }
    CHECK(pcs_back == 4 && vols == 2);
    song_free(&back);
    free(data);
    song_free(&s);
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
    s.tracks[0].play = pp5(2, 5, 0, 50, 24);
    s.tracks[0].parts[1].play = pp5(1, 0, 50, 0, 0);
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
    s.tracks[0].play = pp5(2, 5, 0, 50, 24);
    s.tracks[0].parts[0].play = pp5(1, -3, 0, 0, 10);
    s.tracks[0].parts[1].play = pp5(-2, 0, 80, 0, 0);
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
    s.tracks[0].play = pp5(2, 0, 0, 0, 0);
    s.tracks[0].parts[0].play = pp5(1, 5, 0, 0, 0);
    s.tracks[0].parts[1].play = pp5(0, 0, 0, 50, 0);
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

static void test_freeze_patch(void) {
    Song s = patch_song();
    playparam_set(&s.tracks[0].play, PP_PROGRAM, 10, 480);
    playparam_set(&s.tracks[0].play, PP_VOLUME, 90, 480);
    playparam_set(&s.tracks[0].parts[1].play, PP_PROGRAM, 20, 480);
    playparam_set(&s.tracks[0].parts[1].play, PP_BANK, 5, 480);
    Event *before[3], *after[3];
    int nbefore[3], nafter[3];
    for (int i = 0; i < 3; i++) CHECK(song_part_messages(&s, 0, i, &before[i], &nbefore[i]));

    /* every part: what each sends is the same, but now it is in the part, and the settings are off */
    CHECK(playparams_freeze(&s, 0, NULL, 0) == 4);                        /* three parts and the track's set */
    CHECK(playparams_neutral(&s.tracks[0].play) && playparams_neutral(&s.tracks[0].parts[1].play));
    for (int i = 0; i < 3; i++) {
        CHECK(song_part_messages(&s, 0, i, &after[i], &nafter[i]));
        CHECK(same_messages(before[i], nbefore[i], after[i], nafter[i]));
        free(after[i]);
        free(before[i]);
    }
    CHECK(s.tracks[0].parts[2].nevents == 2 && s.tracks[0].parts[2].events[0].b[0] == 0xC2 && s.tracks[0].parts[2].events[0].b[1] == 9);   /* the blank part holds its program and volume */
    CHECK(s.tracks[0].parts[1].events[0].b[0] == 0xB5 && s.tracks[0].parts[1].events[0].b[2] == 0);                                       /* its bank first */
    song_free(&s);

    /* only some: the part's own are baked, the track's stay and still apply to all; the result is the same */
    s = patch_song();
    playparam_set(&s.tracks[0].play, PP_PROGRAM, 10, 480);
    playparam_set(&s.tracks[0].play, PP_VOLUME, 90, 480);
    playparam_set(&s.tracks[0].parts[1].play, PP_PROGRAM, 20, 480);
    for (int i = 0; i < 3; i++) CHECK(song_part_messages(&s, 0, i, &before[i], &nbefore[i]));
    int only[] = {1};
    CHECK(playparams_freeze(&s, 0, only, 1) == 1);
    CHECK(s.tracks[0].play.program == 10 && playparams_neutral(&s.tracks[0].parts[1].play));
    for (int i = 0; i < 3; i++) {
        CHECK(song_part_messages(&s, 0, i, &after[i], &nafter[i]));
        free(after[i]);
    }
    /* part 1 now sends the track's program (10) first and then its own baked one (20), so the last program it sends is 20 */
    CHECK(song_part_messages(&s, 0, 1, &after[1], &nafter[1]));
    int last_program = -1;
    for (int i = 0; i < nafter[1]; i++) if ((after[1][i].b[0] & 0xF0) == 0xC0 && after[1][i].b[0] == 0xC5) last_program = after[1][i].b[1];
    CHECK(last_program == 19);
    free(after[1]);
    for (int i = 0; i < 3; i++) free(before[i]);
    song_free(&s);
}

/* Part Info's filter: kinds of data a part does not send, though it keeps them. */
static Part filter_part(void) {
    Part p = make_part(1920);
    part_add_note(&p, (Note){0, 480, 60, 100, 0});
    part_add_event(&p, (Event){10, 3, {0xA0, 60, 30}});      /* poly aftertouch */
    part_add_event(&p, (Event){20, 2, {0xD0, 40, 0}});       /* channel pressure */
    part_add_event(&p, (Event){30, 3, {0xE0, 0, 70}});       /* pitch bend */
    part_add_event(&p, (Event){40, 2, {0xC0, 5, 0}});        /* program change */
    part_add_event(&p, (Event){50, 3, {0xB0, 1, 99}});       /* modulation */
    part_add_event(&p, (Event){60, 3, {0xB0, 64, 127}});     /* sustain */
    part_add_event(&p, (Event){70, 3, {0xB0, 7, 100}});      /* volume */
    return p;
}

static int kinds_played(const Part *p, int *mask) {
    Event *m;
    int n;
    *mask = 0;
    if (!part_messages(p, &m, &n)) return -1;
    for (int i = 0; i < n; i++) {
        int high = m[i].b[0] & 0xF0;
        if (high == 0xA0) *mask |= 1;
        if (high == 0xD0) *mask |= 2;
        if (high == 0xE0) *mask |= 4;
        if (high == 0xC0) *mask |= 8;
        if (high == 0xB0 && m[i].b[1] == 1) *mask |= 16;
        if (high == 0xB0 && m[i].b[1] == 64) *mask |= 32;
        if (high == 0xB0 && m[i].b[1] == 7) *mask |= 64;
    }
    int notes = count_status(m, n, 0x90);
    free(m);
    return notes;
}

static void test_part_filter(void) {
    Part p = filter_part();
    int mask;
    CHECK(part_filter_neutral(&p.filter) && kinds_played(&p, &mask) == 1 && mask == 127);                      /* nothing filtered: all sent */

    static const struct { int kind, gone; } each[] = {{PF_POLY, 1}, {PF_CHANNEL, 2}, {PF_BEND, 4}, {PF_PROGRAM, 8}, {PF_CONTROL, 16 | 32 | 64}};
    for (size_t i = 0; i < sizeof each / sizeof *each; i++) {                 /* each kind stops itself and nothing else */
        p.filter = (PartFilter){(unsigned char)each[i].kind, {0}};
        CHECK(kinds_played(&p, &mask) == 1 && mask == (127 & ~each[i].gone));
        CHECK(!part_filter_neutral(&p.filter));
    }
    p.filter = (PartFilter){PF_ALL, {0}};
    CHECK(kinds_played(&p, &mask) == 1 && mask == 0);                         /* everything but the note */
    p.filter = (PartFilter){0, {2, 65, 0, 0}};                                /* controllers 1 and 64, by number (stored plus one) */
    CHECK(kinds_played(&p, &mask) == 1 && mask == (127 & ~(16 | 32)));        /* volume (7) still plays */
    p.filter = (PartFilter){PF_BEND, {0, 0, 0, 8}};                           /* a controller in the last slot; and a kind with it */
    CHECK(kinds_played(&p, &mask) == 1 && mask == (127 & ~(4 | 64)));
    p.filter = (PartFilter){0, {1, 0, 0, 0}};                                 /* controller 0 (bank select) is a number too; none of these are it */
    CHECK(kinds_played(&p, &mask) == 1 && mask == 127);

    /* it hides, never deletes: the stored events are all still there, flattening and freezing keep them, a copy keeps the filter */
    p.filter = (PartFilter){PF_ALL, {0}};
    CHECK(p.nevents == 7);
    Part flat;
    CHECK(part_clone(&flat, &p) && flat.filter.kinds == PF_ALL);
    flat.loop_len = 960;
    CHECK(part_flatten(&flat) && flat.nevents == 14 && flat.filter.kinds == PF_ALL);                           /* two passes of seven */
    part_free(&flat);
    PlayEffect none = fx_of(0, 0, 100, 100, 0);
    CHECK(part_clone(&flat, &p) && part_bake(&flat, &none) && flat.nevents == 7);
    part_free(&flat);

    /* a looped part: filtered on every pass; the events still count at the end of the part */
    p.filter = (PartFilter){PF_CONTROL, {0}};
    p.loop_len = 480;
    int notes = kinds_played(&p, &mask);
    CHECK(notes == 4 && (mask & (16 | 32 | 64)) == 0 && (mask & 1));
    p.loop_len = 0;
    part_free(&p);

    /* in a song: what the transport plays and a MIDI file leave them out, the Inspector's patch is not an event of the part and stays */
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "T", 0);
    Part *q = track_add_part(t, 0, 1920, "q");
    Part src = filter_part();
    for (int i = 0; i < src.nnotes; i++) part_add_note(q, src.notes[i]);
    for (int i = 0; i < src.nevents; i++) part_add_event(q, src.events[i]);
    part_free(&src);
    q->filter = (PartFilter){PF_PROGRAM | PF_CONTROL, {0}};
    playparam_set(&q->play, PP_PROGRAM, 30, 480);
    playparam_set(&q->play, PP_VOLUME, 80, 480);
    Event *m;
    int n;
    CHECK(song_part_messages(&s, 0, 0, &m, &n));
    CHECK(count_status(m, n, 0xC0) == 1 && m[0].b[0] == 0xC0 && m[0].b[1] == 29);                               /* the Inspector's, not the stored 5 */
    int volumes = 0, others = 0;
    for (int i = 0; i < n; i++) if ((m[i].b[0] & 0xF0) == 0xB0) { if (m[i].b[1] == 7) volumes++; else others++; }
    CHECK(volumes == 1 && m[1].b[1] == 7 && m[1].b[2] == 80 && others == 0);
    CHECK(count_status(m, n, 0xA0) == 1 && count_status(m, n, 0xE0) == 1 && count_status(m, n, 0xD0) == 1);
    free(m);
    size_t size;
    uint8_t *data = smf_write(&s, &size);
    Song back;
    const char *err;
    CHECK(data && smf_read(data, size, &back, &err));
    CHECK(back.tracks[0].parts[0].nevents == 5);                                                                 /* aftertouch, pressure, bend, and the patch's program and volume */
    int pcs = 0, ccs = 0;
    for (int i = 0; i < back.tracks[0].parts[0].nevents; i++) {
        pcs += (back.tracks[0].parts[0].events[i].b[0] & 0xF0) == 0xC0;
        ccs += (back.tracks[0].parts[0].events[i].b[0] & 0xF0) == 0xB0;
    }
    CHECK(pcs == 1 && ccs == 1);                                                                                /* the patch's program and volume only */
    song_free(&back);
    free(data);

    /* Freeze does not touch the filter, and a part whose filter would hide the patch it would write is left as it is, so that it
     * goes on sending that patch */
    CHECK(playparams_freeze(&s, 0, NULL, 0) == 0);
    CHECK(s.tracks[0].parts[0].filter.kinds == (PF_PROGRAM | PF_CONTROL) && s.tracks[0].parts[0].play.program == 30);
    CHECK(song_part_messages(&s, 0, 0, &m, &n));
    CHECK(count_status(m, n, 0xC0) == 1 && m[0].b[1] == 29);
    free(m);
    s.tracks[0].parts[0].filter = (PartFilter){PF_POLY, {0}};              /* a filter that does not hide it: frozen as usual */
    CHECK(playparams_freeze(&s, 0, NULL, 0) >= 1);
    CHECK(s.tracks[0].parts[0].filter.kinds == PF_POLY && playparams_neutral(&s.tracks[0].parts[0].play));
    CHECK(song_part_messages(&s, 0, 0, &m, &n));
    CHECK(count_status(m, n, 0xC0) == 2 && count_status(m, n, 0xA0) == 0);                                  /* its program, and the stored one */
    free(m);
    song_free(&s);
}

static void test_file(void) {
    Song s = make_song();
    s.tracks[0].play = pp5(-7, 12, 150, 75, -48);
    s.tracks[0].parts[1].play = (PlayParams){96, -127, 400, 1, 7680, 16384, 128, 128, 128};
    s.tracks[0].play.bank = 1; s.tracks[0].play.program = 25; s.tracks[0].play.volume = 101;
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
    test_patch_values();
    test_patch_messages();
    test_patch_in_the_stream();
    test_song_level();
    test_freeze();
    test_freeze_patch();
    test_part_filter();
    test_file();
    return finish();
}
