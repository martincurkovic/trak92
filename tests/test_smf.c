#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/bars.h"
#include "core/smf.h"
#include "core/arrangement.h"

static Song make_song(void) {
    Song s;
    song_init(&s, 480);
    s.tempos[0].bpm = 90.0;
    Track *t = song_add_track(&s, "Lead", 0);
    Part *p = track_add_part(t, 0, 1920, "Lead");
    part_add_note(p, (Note){0, 480, 60, 100, 0});
    part_add_note(p, (Note){960, 480, 67, 90, 0});
    part_add_event(p, (Event){1920, 3, {0xB0, 7, 100}});
    return s;
}

static void be(uint8_t *out, uint32_t v, int bytes) {
    for (int i = 0; i < bytes; i++) out[i] = (uint8_t)(v >> (8 * (bytes - 1 - i)));
}

/* A one-track file around a raw track body. */
static uint8_t *file_with(const uint8_t *body, size_t len, size_t *size) {
    uint8_t *f = malloc(22 + len);
    memcpy(f, "MThd", 4); be(f + 4, 6, 4); be(f + 8, 0, 2); be(f + 10, 1, 2); be(f + 12, 480, 2);
    memcpy(f + 14, "MTrk", 4); be(f + 18, (uint32_t)len, 4);
    memcpy(f + 22, body, len);
    *size = 22 + len;
    return f;
}

static void test_vlq(void) {
    static const uint32_t values[] = {0, 1, 127, 128, 300, 8192, 0x0FFFFFFF};
    for (size_t i = 0; i < sizeof values / sizeof *values; i++) {
        uint8_t buf[5];
        size_t n = smf_write_vlq(values[i], buf), pos = 0;
        uint32_t back = 0;
        CHECK(smf_read_vlq(buf, n, &pos, &back) && back == values[i] && pos == n);
    }
    uint8_t forever[] = {0x80, 0x80, 0x80, 0x80, 0x01};     /* five bytes: not allowed */
    size_t pos = 0;
    uint32_t v;
    CHECK(!smf_read_vlq(forever, sizeof forever, &pos, &v));
    uint8_t cut[] = {0x81};
    pos = 0;
    CHECK(!smf_read_vlq(cut, 1, &pos, &v));
}

static void test_roundtrip(void) {
    Song s = make_song();
    size_t size;
    uint8_t *data = smf_write(&s, &size);
    CHECK(data != NULL);
    Song again;
    const char *err = NULL;
    CHECK(smf_read(data, size, &again, &err));
    const Part *p = &again.tracks[0].parts[0];
    CHECK(again.ppqn == 480);
    CHECK(again.ntempos == 1 && again.tempos[0].bpm > 89.99 && again.tempos[0].bpm < 90.01);
    CHECK(strcmp(again.tracks[0].name, "Lead") == 0);
    CHECK(p->nnotes == 2);
    CHECK(p->notes[0].tick == 0 && p->notes[0].length == 480 && p->notes[0].pitch == 60 && p->notes[0].velocity == 100);
    CHECK(p->notes[1].tick == 960 && p->notes[1].length == 480 && p->notes[1].pitch == 67 && p->notes[1].velocity == 90);
    CHECK(p->nevents == 1 && p->events[0].tick == 1920 && p->events[0].b[0] == 0xB0 && p->events[0].b[1] == 7 && p->events[0].b[2] == 100);
    song_free(&again);

    /* a folder is only grouping: it has no track in the file, and the tracks inside it are all there */
    int before = s.ntracks;
    Track *folder = song_add_track(&s, "Group", 0);
    folder->folder = 1;
    Track *inside = song_add_track(&s, "Inside", 2);
    inside->depth = 1;
    part_add_note(track_add_part(inside, 0, 480, "i"), (Note){0, 240, 62, 90, 2});         /* (the reader drops a track with nothing in it) */
    uint8_t *with_folder = smf_write(&s, &size);
    Song reread;
    const char *ferr = NULL;
    CHECK(with_folder && smf_read(with_folder, size, &reread, &ferr) && reread.ntracks == before + 1);
    CHECK(strcmp(reread.tracks[before].name, "Inside") == 0 && !reread.tracks[before].folder && reread.tracks[before].depth == 0);
    song_free(&reread);
    free(with_folder);
    with_folder = smf_write_format0(&s, &size);
    CHECK(with_folder && smf_read(with_folder, size, &reread, &ferr) && reread.ntracks >= 1);
    song_free(&reread);
    free(with_folder);
    arr_delete_track(&s, before);                                       /* (the folder takes the track inside it away too) */
    CHECK(s.ntracks == before);

    /* a part's offset survives: it is baked into the absolute ticks */
    s.tracks[0].parts[0].start = 1920;
    free(data);
    data = smf_write(&s, &size);
    CHECK(smf_read(data, size, &again, &err));
    CHECK(again.tracks[0].parts[0].notes[0].tick == 1920 && again.tracks[0].parts[0].notes[1].tick == 2880);
    song_free(&again);
    free(data);
    song_free(&s);
}

static void test_note_off_without_note_on(void) {
    const uint8_t body[] = {0x00, 0x80, 0x3C, 0x40, 0x00, 0xFF, 0x2F, 0x00};
    size_t size;
    uint8_t *f = file_with(body, sizeof body, &size);
    Song s;
    const char *err;
    CHECK(smf_read(f, size, &s, &err));
    CHECK(s.ntracks == 1 && s.tracks[0].parts[0].nnotes == 0);
    CHECK(s.tracks[0].parts[0].nevents == 1 && s.tracks[0].parts[0].events[0].b[0] == 0x80);
    song_free(&s);
    free(f);
}

static void test_running_status_and_held_notes(void) {
    /* note on 60, running-status note on 64, then end of track with both still held */
    const uint8_t body[] = {0x00, 0x90, 60, 100,  0x10, 64, 90,  0x20, 0xFF, 0x2F, 0x00};
    size_t size;
    uint8_t *f = file_with(body, sizeof body, &size);
    Song s;
    const char *err;
    CHECK(smf_read(f, size, &s, &err));
    const Part *p = &s.tracks[0].parts[0];
    CHECK(p->nnotes == 2);
    int found60 = 0, found64 = 0;
    for (int i = 0; i < p->nnotes; i++) {
        if (p->notes[i].pitch == 60) { found60 = 1; CHECK(p->notes[i].tick == 0 && p->notes[i].length == 0x30); }
        if (p->notes[i].pitch == 64) { found64 = 1; CHECK(p->notes[i].tick == 0x10 && p->notes[i].length == 0x20); }
    }
    CHECK(found60 && found64);
    song_free(&s);
    free(f);
}

static void test_rejects_bad_files(void) {
    Song s;
    const char *err = NULL;
    CHECK(!smf_read((const uint8_t *)"", 0, &s, &err) && err);
    CHECK(!smf_read((const uint8_t *)"RIFFxxxxxxxxxxxxxxxx", 20, &s, &err));

    uint8_t smpte[14] = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1, 0, 0, 0xE7, 0x28};
    CHECK(!smf_read(smpte, sizeof smpte, &s, &err) && strstr(err, "SMPTE"));

    uint8_t zero[14] = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1, 0, 0, 0, 0};
    CHECK(!smf_read(zero, sizeof zero, &s, &err));

    /* header claims a track that is not there */
    uint8_t missing[14] = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1, 0, 1, 0x01, 0xE0};
    CHECK(!smf_read(missing, sizeof missing, &s, &err));

    /* a header length that points past the end of the file */
    uint8_t huge[14] = {'M', 'T', 'h', 'd', 0xFF, 0xFF, 0xFF, 0xFF, 0, 1, 0, 0, 0x01, 0xE0};
    CHECK(!smf_read(huge, sizeof huge, &s, &err));

    /* running status with nothing before it, a truncated message, a runaway meta length */
    static const uint8_t bodies[][8] = {
        {0x00, 0x3C, 0x40, 0, 0, 0, 0, 0},
        {0x00, 0x90, 0x3C, 0, 0, 0, 0, 0},
        {0x00, 0xFF, 0x03, 0x7F, 0x41, 0, 0, 0},
        {0x00, 0xF0, 0x7F, 0x01, 0, 0, 0, 0},
    };
    static const size_t lens[] = {3, 3, 5, 4};
    for (int i = 0; i < 4; i++) {
        size_t size;
        uint8_t *f = file_with(bodies[i], lens[i], &size);
        CHECK(!smf_read(f, size, &s, &err));
        free(f);
    }
}

static int has_bytes(const uint8_t *data, size_t size, const uint8_t *want, size_t n) {
    for (size_t i = 0; i + n <= size; i++) if (memcmp(data + i, want, n) == 0) return 1;
    return 0;
}

/* A track chunk around raw bytes. */
static size_t add_track(uint8_t *f, const uint8_t *body, size_t len) {
    memcpy(f, "MTrk", 4);
    be(f + 4, (uint32_t)len, 4);
    memcpy(f + 8, body, len);
    return 8 + len;
}

static void test_time_signatures(void) {
    Song s = make_song();
    song_set_signature(&s, 2, 3, 4);
    song_set_signature(&s, 6, 6, 8);
    song_add_tempo(&s, 1920, 100.0);
    for (int format0 = 0; format0 < 2; format0++) {
        size_t size;
        uint8_t *data = format0 ? smf_write_format0(&s, &size) : smf_write(&s, &size);
        static const uint8_t three_four[] = {0xFF, 0x58, 0x04, 3, 2, 24, 8}, six_eight[] = {0xFF, 0x58, 0x04, 6, 3, 24, 8};
        CHECK(data && has_bytes(data, size, three_four, sizeof three_four) && has_bytes(data, size, six_eight, sizeof six_eight));
        Song back;
        const char *err = NULL;
        CHECK(smf_read(data, size, &back, &err));
        CHECK(back.nsigs == 3 && back.sigs[0].bar == 0 && back.sigs[0].num == 4 && back.sigs[0].den == 4);   /* the opening 4/4 is written too */
        CHECK(back.sigs[1].bar == 2 && back.sigs[1].num == 3 && back.sigs[1].den == 4);
        CHECK(back.sigs[2].bar == 6 && back.sigs[2].num == 6 && back.sigs[2].den == 8);
        CHECK(song_bar_start(&back, 6) == song_bar_start(&s, 6) && back.ntempos == 2 && back.tempos[1].tick == 1920);
        song_free(&back);
        free(data);
    }
    song_free(&s);

    /* a song with none is written with none: a MIDI file's default is 4/4 anyway */
    Song plain = make_song();
    size_t size;
    uint8_t *data = smf_write(&plain, &size);
    static const uint8_t any[] = {0xFF, 0x58};
    CHECK(!has_bytes(data, size, any, sizeof any));
    Song back;
    const char *err = NULL;
    CHECK(smf_read(data, size, &back, &err) && back.nsigs == 0);
    song_free(&back);
    free(data);
    song_free(&plain);

    /* reading: an event part-way through a bar starts at that bar; unusable ones are skipped */
    uint8_t body[128];
    size_t n = 0;
    static const uint8_t first[] = {0x00, 0xFF, 0x58, 0x04, 3, 2, 24, 8};            /* tick 0: 3/4 (bars of 1440) */
    memcpy(body + n, first, sizeof first); n += sizeof first;
    static const uint8_t mid[] = {0x93, 0x40, 0xFF, 0x58, 0x04, 6, 3, 24, 8};        /* delta 2000 -> tick 2000, inside bar 1 */
    memcpy(body + n, mid, sizeof mid); n += sizeof mid;
    static const uint8_t bad_power[] = {0x00, 0xFF, 0x58, 0x04, 4, 6, 24, 8};        /* 1/64: not allowed */
    memcpy(body + n, bad_power, sizeof bad_power); n += sizeof bad_power;
    static const uint8_t bad_num[] = {0x00, 0xFF, 0x58, 0x04, 0, 2, 24, 8};
    memcpy(body + n, bad_num, sizeof bad_num); n += sizeof bad_num;
    static const uint8_t short_meta[] = {0x00, 0xFF, 0x58, 0x01, 5};                 /* too short to say anything */
    memcpy(body + n, short_meta, sizeof short_meta); n += sizeof short_meta;
    static const uint8_t eot[] = {0x00, 0xFF, 0x2F, 0x00};
    memcpy(body + n, eot, sizeof eot); n += sizeof eot;
    size_t fsize;
    uint8_t *f = file_with(body, n, &fsize);
    CHECK(smf_read(f, fsize, &back, &err));
    CHECK(back.nsigs == 2 && back.sigs[0].bar == 0 && back.sigs[0].num == 3 && back.sigs[1].bar == 1 && back.sigs[1].num == 6 && back.sigs[1].den == 8);
    song_free(&back);
    free(f);

    /* events in different tracks and not in time order still end up in order */
    uint8_t late[] = {0x00, 0xFF, 0x58, 0x04, 5, 2, 24, 8, 0x00, 0xFF, 0x2F, 0x00};   /* tick 0 of track 2: 5/4 */
    uint8_t early_body[32];
    size_t en = 0;
    static const uint8_t wait[] = {0x9E, 0x00, 0xFF, 0x58, 0x04, 7, 3, 24, 8};       /* delta 3840 */
    memcpy(early_body + en, wait, sizeof wait); en += sizeof wait;
    memcpy(early_body + en, eot, sizeof eot); en += sizeof eot;
    uint8_t two[160];
    memcpy(two, "MThd", 4); be(two + 4, 6, 4); be(two + 8, 1, 2); be(two + 10, 2, 2); be(two + 12, 480, 2);
    size_t at = 14;
    at += add_track(two + at, early_body, en);                                       /* the later event comes first in the file */
    at += add_track(two + at, late, sizeof late);
    CHECK(smf_read(two, at, &back, &err));
    CHECK(back.nsigs == 2 && back.sigs[0].bar == 0 && back.sigs[0].num == 5 && back.sigs[0].den == 4);
    CHECK(back.sigs[1].bar == 1 && back.sigs[1].num == 7 && back.sigs[1].den == 8);        /* tick 3840 in 5/4 (bars of 2400) is inside bar 1 */
    song_free(&back);
}

/* Corrupt a valid file in thousands of ways. Whatever happens, no crash, and
 * under AddressSanitizer no out-of-bounds read: only a clean error or a song. */
static void test_fuzz(void) {
    Song base = make_song();
    Track *t = song_add_track(&base, "Bass", 1);
    Part *p = track_add_part(t, 0, 960, "Bass");
    for (int i = 0; i < 20; i++) part_add_note(p, (Note){i * 40, 30, (uint8_t)(36 + i), 100, 1});
    song_add_tempo(&base, 960, 140.0);
    song_set_signature(&base, 1, 3, 4);                       /* so the signature parser is fuzzed too */
    song_set_signature(&base, 3, 6, 8);
    size_t size0;
    size_t size1;
    uint8_t *good1 = smf_write(&base, &size1);
    uint8_t *good0 = smf_write_format0(&base, &size0);               /* the splitting reader gets fuzzed too */
    song_free(&base);

    uint32_t seed = 12345;
    int parsed = 0, rejected = 0;
    for (int round = 0; round < 20000; round++) {
        uint8_t *good = round % 2 ? good0 : good1;
        size_t size = round % 2 ? size0 : size1;
        size_t n = size;
        uint8_t *buf = malloc(size);
        memcpy(buf, good, size);
        seed = seed * 1664525u + 1013904223u;
        int flips = 1 + (int)((seed >> 24) % 4);
        for (int k = 0; k < flips; k++) {
            seed = seed * 1664525u + 1013904223u;
            buf[(seed >> 8) % size] = (uint8_t)(seed >> 3);
        }
        if (round % 5 == 0) {                         /* truncate */
            seed = seed * 1664525u + 1013904223u;
            n = (seed >> 8) % (size + 1);
        }
        Song s;
        const char *err = NULL;
        if (smf_read(buf, n, &s, &err)) { parsed++; song_free(&s); }
        else { rejected++; CHECK(err != NULL); }
        free(buf);
    }
    CHECK(parsed > 0 && rejected > 0);
    printf("  fuzz: %d parsed, %d rejected, no crash\n", parsed, rejected);
    free(good1);
    free(good0);
}

/* -- format 0: reading splits by channel, writing merges ------------------------------------------ */

static const Track *find_track(const Song *s, const char *name) {
    for (int i = 0; i < s->ntracks; i++) if (strcmp(s->tracks[i].name, name) == 0) return &s->tracks[i];
    return NULL;
}

static int has_note(const Track *t, int tick, int length, int pitch, int channel) {
    for (int p = 0; p < t->nparts; p++)
        for (int i = 0; i < t->parts[p].nnotes; i++) {
            const Note *n = &t->parts[p].notes[i];
            if (t->parts[p].start + n->tick == tick && n->length == length && n->pitch == pitch && n->channel == channel) return 1;
        }
    return 0;
}

static void test_format0_read(void) {
    static const uint8_t body[] = {
        0x00, 0xFF, 0x51, 0x03, 0x07, 0xA1, 0x20,                     /* tempo: 120 bpm */
        0x00, 0xFF, 0x03, 0x04, 'S', 'o', 'n', 'g',                   /* the track's name */
        0x00, 0x90, 0x3C, 0x64,                                       /* ch 1: note on 60 */
        0x00, 0xB1, 0x07, 0x50,                                       /* ch 2: volume 80 */
        0x00, 0x91, 0x40, 0x5A,                                       /* ch 2: note on 64 */
        0x83, 0x60, 0x80, 0x3C, 0x00,                                 /* 480 later: ch 1 off */
        0x00, 0x81, 0x40, 0x00,                                       /* ch 2 off */
        0x00, 0x99, 0x24, 0x7F,                                       /* ch 10: note on 36 */
        0x60, 0x89, 0x24, 0x00,                                       /* 96 later: off */
        0x00, 0xFF, 0x2F, 0x00};
    size_t size;
    uint8_t *f = file_with(body, sizeof body, &size);
    Song s;
    const char *err = NULL;
    CHECK(smf_read(f, size, &s, &err));
    CHECK(s.ntracks == 3 && s.ntempos == 1 && s.tempos[0].bpm > 119.9 && s.tempos[0].bpm < 120.1);
    CHECK(strcmp(s.tracks[0].name, "Channel 1") == 0 && strcmp(s.tracks[1].name, "Channel 2") == 0 && strcmp(s.tracks[2].name, "Drums") == 0);
    CHECK(s.tracks[0].channel == 0 && s.tracks[1].channel == 1 && s.tracks[2].channel == 9);
    CHECK(has_note(&s.tracks[0], 0, 480, 60, 0) && has_note(&s.tracks[1], 0, 480, 64, 1) && has_note(&s.tracks[2], 480, 96, 36, 9));
    CHECK(s.tracks[0].parts[0].nnotes == 1 && s.tracks[0].parts[0].nevents == 0);
    CHECK(s.tracks[1].parts[0].nnotes == 1 && s.tracks[1].parts[0].nevents == 1 && s.tracks[1].parts[0].events[0].b[0] == 0xB1);
    CHECK(s.tracks[0].nparts == 1 && s.tracks[0].parts[0].start == 0 && s.tracks[0].parts[0].length >= 480);
    song_free(&s);

    /* the same bytes in a format 1 file are one track: only format 0 is split */
    f[9] = 1;
    CHECK(smf_read(f, size, &s, &err) && s.ntracks == 1 && strcmp(s.tracks[0].name, "Song") == 0);
    CHECK(s.tracks[0].parts[0].nnotes == 3);
    song_free(&s);
    free(f);

    /* one channel in use: a single track, named after the file's track, not split */
    static const uint8_t one[] = {
        0x00, 0xFF, 0x03, 0x04, 'S', 'o', 'l', 'o',
        0x00, 0x93, 0x3C, 0x64, 0x60, 0x83, 0x3C, 0x00,
        0x00, 0xFF, 0x2F, 0x00};
    f = file_with(one, sizeof one, &size);
    CHECK(smf_read(f, size, &s, &err) && s.ntracks == 1 && strcmp(s.tracks[0].name, "Solo") == 0 && has_note(&s.tracks[0], 0, 96, 60, 3));
    song_free(&s);
    free(f);

    /* a track with only tempo and text has no notes: no tracks at all */
    static const uint8_t conductor[] = {0x00, 0xFF, 0x51, 0x03, 0x07, 0xA1, 0x20, 0x00, 0xFF, 0x2F, 0x00};
    f = file_with(conductor, sizeof conductor, &size);
    CHECK(smf_read(f, size, &s, &err) && s.ntracks == 0 && s.ntempos == 1);
    song_free(&s);
    free(f);

    /* a note held to the end of the file, on a split track, still gets an end */
    static const uint8_t held[] = {
        0x00, 0x90, 0x3C, 0x64, 0x00, 0x91, 0x40, 0x64, 0x81, 0x00, 0xB0, 0x07, 0x40,
        0x00, 0xFF, 0x2F, 0x00};
    f = file_with(held, sizeof held, &size);
    CHECK(smf_read(f, size, &s, &err) && s.ntracks == 2 && has_note(&s.tracks[0], 0, 128, 60, 0) && has_note(&s.tracks[1], 0, 128, 64, 1));
    song_free(&s);
    free(f);
}

static void test_format0_write(void) {
    Song s;
    song_init(&s, 480);
    s.tempos[0].bpm = 100.0;
    song_add_tempo(&s, 960, 140.0);
    Track *a = song_add_track(&s, "Piano", 0), *b = song_add_track(&s, "Bass", 1), *c = song_add_track(&s, "Muted", 2);
    Part *pa = track_add_part(a, 0, 3000, "p");
    part_add_note(pa, (Note){0, 480, 60, 100, 0});
    part_add_note(pa, (Note){960, 240, 64, 90, 0});
    part_add_event(pa, (Event){100, 3, {0xB0, 7, 99}});
    Part *pb = track_add_part(b, 480, 3000, "p");
    part_add_note(pb, (Note){0, 480, 36, 110, 1});
    part_add_note(pb, (Note){0, 480, 43, 110, 1});               /* a chord, and it starts with a tempo change elsewhere */
    part_add_note(track_add_part(c, 0, 960, "p"), (Note){0, 100, 70, 80, 2});
    c->mute = 1;                                                  /* mute is not stored: the track is written anyway */

    size_t size;
    uint8_t *f = smf_write_format0(&s, &size);
    CHECK(f && size > 22 && memcmp(f, "MThd", 4) == 0);
    CHECK(f[8] == 0 && f[9] == 0 && f[10] == 0 && f[11] == 1);   /* format 0, one track */
    CHECK(f[12] == 0x01 && f[13] == 0xE0);                        /* 480 ticks per quarter */
    CHECK(memcmp(f + 14, "MTrk", 4) == 0);
    size_t track_len = ((size_t)f[18] << 24) | (f[19] << 16) | (f[20] << 8) | f[21];
    CHECK(22 + track_len == size);                                /* exactly one track chunk */

    Song back;
    const char *err = NULL;
    CHECK(smf_read(f, size, &back, &err));
    CHECK(back.ntracks == 3);                                     /* split by channel again */
    CHECK(back.ntempos == 2 && back.tempos[0].bpm > 99.9 && back.tempos[0].bpm < 100.1 && back.tempos[1].tick == 960 &&
          back.tempos[1].bpm > 139.9 && back.tempos[1].bpm < 140.1);
    const Track *t0 = find_track(&back, "Channel 1"), *t1 = find_track(&back, "Channel 2"), *t2 = find_track(&back, "Channel 3");
    CHECK(t0 && t1 && t2);
    CHECK(t0 && has_note(t0, 0, 480, 60, 0) && has_note(t0, 960, 240, 64, 0));
    CHECK(t1 && has_note(t1, 480, 480, 36, 1) && has_note(t1, 480, 480, 43, 1));              /* part start folded into the ticks */
    CHECK(t2 && has_note(t2, 0, 100, 70, 2) && !back.tracks[0].mute && !back.tracks[2].mute);
    CHECK(t0 && t0->parts[0].nevents == 1 && t0->parts[0].events[0].tick == 100 && t0->parts[0].events[0].b[2] == 99);
    song_free(&back);
    free(f);

    /* two tracks on the same channel come back as one: format 0 has no track boundaries */
    b->channel = 0;
    for (int i = 0; i < pb->nnotes; i++) pb->notes[i].channel = 0;
    f = smf_write_format0(&s, &size);
    CHECK(smf_read(f, size, &back, &err) && back.ntracks == 2);
    const Track *both = find_track(&back, "Channel 1");
    CHECK(both && has_note(both, 0, 480, 60, 0) && has_note(both, 480, 480, 36, 0));
    song_free(&back);
    free(f);
    song_free(&s);

    /* an empty song, and a tempo that sits at the same tick as a note: the tempo goes first */
    Song empty;
    song_init(&empty, 96);
    f = smf_write_format0(&empty, &size);
    CHECK(f && smf_read(f, size, &back, &err) && back.ntracks == 0 && back.ppqn == 96 && back.ntempos == 1);
    song_free(&back);
    free(f);
    song_free(&empty);
    Song tied;
    song_init(&tied, 480);
    song_add_tempo(&tied, 480, 60.0);
    part_add_note(track_add_part(song_add_track(&tied, "t", 0), 0, 960, "p"), (Note){480, 100, 60, 90, 0});
    f = smf_write_format0(&tied, &size);
    CHECK(smf_read(f, size, &back, &err) && back.ntempos == 2 && back.tempos[1].tick == 480 && back.tracks[0].parts[0].notes[0].tick == 480);
    CHECK(song_seconds_at(&back, 480) == song_seconds_at(&tied, 480));
    song_free(&back);
    free(f);
    song_free(&tied);

    /* to a file, atomically; the same failures as smf_save */
    Song m = make_song();
    const char *path = "build/test_smf_format0.mid";
    CHECK(smf_save_format0(&m, path, &err));
    Song loaded;
    CHECK(smf_load(path, &loaded, &err) && loaded.ntracks == 1 && loaded.tracks[0].parts[0].nnotes == 2);
    song_free(&loaded);
    remove(path);
    CHECK(!smf_save_format0(&m, "build/no/such/dir/x.mid", &err) && err);
    song_free(&m);
}

static void test_files(void) {
    Song s = make_song();
    const char *err = NULL;
    const char *path = "build/test_smf_tmp.mid";
    CHECK(smf_save(&s, path, &err));
    Song again;
    CHECK(smf_load(path, &again, &err) && again.ntracks == 1);
    song_free(&again);
    remove(path);
    CHECK(!smf_load("build/does-not-exist.mid", &again, &err) && err);
    CHECK(!smf_save(&s, "build/no/such/dir/x.mid", &err));
    song_free(&s);
}

/* A looped part plays many times what it holds. The writer once sized its list from what a part holds, so a loop
 * overflowed it (found under AddressSanitizer); both formats must write every repeat. */
static void test_write_looped_part(void) {
    Song s;
    song_init(&s, 480);
    Part *p = track_add_part(song_add_track(&s, "Loop", 0), 0, 1920 * 8, "p");
    p->loop_len = 1920;
    for (int i = 0; i < 4; i++) part_add_note(p, (Note){i * 480, 240, (uint8_t)(60 + i), 100, 0});
    part_add_event(p, (Event){0, 3, {0xB0, 7, 100}});
    for (int format0 = 0; format0 < 2; format0++) {
        size_t size;
        uint8_t *data = format0 ? smf_write_format0(&s, &size) : smf_write(&s, &size);
        Song back;
        const char *err = NULL;
        CHECK(data && smf_read(data, size, &back, &err));
        CHECK(back.ntracks == 1 && back.tracks[0].parts[0].nnotes == 32 && back.tracks[0].parts[0].nevents == 8);
        song_free(&back);
        free(data);
    }
    song_free(&s);
}

/* A duck is generated for playing and never stored: a ducked song exports the same bytes as the song without it. */
static void test_duck_not_exported(void) {
    Song s;
    song_init(&s, 480);
    Track *pad = song_add_track(&s, "Pad", 0);
    part_add_note(track_add_part(pad, 0, 1920, "pad"), (Note){0, 1920, 60, 100, 0});
    Track *kick = song_add_track(&s, "Kick", 9);
    Part *kp = track_add_part(kick, 0, 1920, "kick");
    for (int beat = 0; beat < 4; beat++) part_add_note(kp, (Note){beat * 480, 60, 36, 100, 9});
    size_t plain_size, ducked_size, plain0_size, ducked0_size;
    uint8_t *plain = smf_write(&s, &plain_size), *plain0 = smf_write_format0(&s, &plain0_size);
    pad->duck = (DuckSettings){80, DUCK_TRACK, 0, 1, 0, DUCK_PUMP, DUCK_REL_4, 0, 0};
    uint8_t *ducked = smf_write(&s, &ducked_size), *ducked0 = smf_write_format0(&s, &ducked0_size);
    CHECK(plain && ducked && plain_size == ducked_size && memcmp(plain, ducked, plain_size) == 0);
    CHECK(plain0 && ducked0 && plain0_size == ducked0_size && memcmp(plain0, ducked0, plain0_size) == 0);
    free(plain); free(ducked); free(plain0); free(ducked0);
    song_free(&s);
}

/* A file cannot glide: a tempo ramp is written as a tempo every sixteenth note, so the song takes the same time to play. */
static void test_ramp_exported(void) {
    Song s;
    song_init(&s, 480);
    s.tempos[0].bpm = 120;
    song_add_tempo(&s, 1920, 240);
    s.tempos[0].ramp = 1;
    part_add_note(track_add_part(song_add_track(&s, "t", 0), 0, 3840, "p"), (Note){3000, 120, 60, 100, 0});
    size_t size;
    uint8_t *data = smf_write(&s, &size);
    Song back;
    const char *err = NULL;
    CHECK(data && smf_read(data, size, &back, &err));
    CHECK(back.ntempos >= 16 && back.tempos[0].bpm > 119 && back.tempos[0].bpm < 125 && fabs(back.tempos[back.ntempos - 1].bpm - 240) < 0.5);
    int rising = 1;
    for (int i = 1; i < back.ntempos; i++) if (back.tempos[i].bpm < back.tempos[i - 1].bpm - 1e-9 || back.tempos[i].tick <= back.tempos[i - 1].tick) rising = 0;
    CHECK(rising && back.tempos[0].ramp == 0);
    double was = song_seconds_at(&s, 3000), now = song_seconds_at(&back, 3000);
    CHECK(fabs(was - now) / was < 0.01);                                       /* within a percent of the same time */
    song_free(&back);
    free(data);
    song_free(&s);
}

int main(void) {
    test_ramp_exported();
    test_duck_not_exported();
    test_vlq();
    test_roundtrip();
    test_note_off_without_note_on();
    test_running_status_and_held_notes();
    test_rejects_bad_files();
    test_format0_read();
    test_format0_write();
    test_fuzz();
    test_write_looped_part();
    test_time_signatures();
    test_files();
    return finish();
}
