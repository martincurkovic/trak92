#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/smf.h"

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

/* Corrupt a valid file in thousands of ways. Whatever happens, no crash, and
 * under AddressSanitizer no out-of-bounds read: only a clean error or a song. */
static void test_fuzz(void) {
    Song base = make_song();
    Track *t = song_add_track(&base, "Bass", 1);
    Part *p = track_add_part(t, 0, 960, "Bass");
    for (int i = 0; i < 20; i++) part_add_note(p, (Note){i * 40, 30, (uint8_t)(36 + i), 100, 1});
    song_add_tempo(&base, 960, 140.0);
    size_t size;
    uint8_t *good = smf_write(&base, &size);
    song_free(&base);

    uint32_t seed = 12345;
    int parsed = 0, rejected = 0;
    for (int round = 0; round < 20000; round++) {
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
    free(good);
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

int main(void) {
    test_vlq();
    test_roundtrip();
    test_note_off_without_note_on();
    test_running_status_and_held_notes();
    test_rejects_bad_files();
    test_fuzz();
    test_files();
    return finish();
}
