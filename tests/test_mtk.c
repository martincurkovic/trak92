#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/bars.h"
#include "core/drummap.h"
#include "core/mtk.h"
#include "core/swing.h"
#include "core/playparams.h"
#include "core/smf.h"

/* A set with only the five transforms (the rest off), for tests that do not care about the patch. */
static PlayParams pp5(int transpose, int velocity, int compression, int length, int delay) {
    PlayParams p;
    memset(&p, 0, sizeof p);
    p.transpose = transpose; p.velocity = velocity; p.compression = compression; p.length = length; p.delay = delay;
    return p;
}

/* A song that uses everything the format has to carry, including what an SMF cannot. */
static Song make_song(void) {
    Song s;
    song_init(&s, 960);
    s.tempos[0].bpm = 97.25;
    song_add_tempo(&s, 3840, 133.5);
    s.tempos[0].ramp = 1;                                         /* the first glides to the second */
    Track *a = song_add_track(&s, "Lead", 3);
    a->solo = 1;
    snprintf(a->port, sizeof a->port, "IAC Driver Bus 1");
    snprintf(a->input, sizeof a->input, "Keystation 49");
    a->swing = 66;
    a->swing_grid = SWING_8;
    a->latency_ms = -37;
    Part *p = track_add_part(a, 960, 7680, "Verse");
    p->loop_len = 1920;
    p->mute = 1;
    p->play = pp5(-5, 20, 150, 50, -96);
    p->play.program = 41;
    p->filter = (PartFilter){PF_POLY | PF_PROGRAM, {2, 0, 65, 128}};
    p->play.volume = 1;                                          /* volume 0: a real value, stored as 1 */
    a->play = pp5(7, 0, 0, 200, 240);
    a->play.bank = 16384;
    a->play.program = 128;
    part_add_note(p, (Note){0, 480, 60, 100, 3});
    part_add_note(p, (Note){480, 240, 67, 1, 3});
    part_add_event(p, (Event){100, 3, {0xB3, 7, 99}});
    part_add_event(p, (Event){200, 2, {0xC3, 12, 0}});
    Part *q = track_add_part(a, 10000, 480, "Empty");
    (void)q;
    Track *b = song_add_track(&s, "Drums", 9);
    b->mute = 1;
    part_add_note(track_add_part(b, 0, 1920, "Beat"), (Note){0, 100, 36, 127, 9});
    song_add_track(&s, "", 15);                                  /* no name, no parts */
    Track *folder = song_add_track(&s, "Group", 0);              /* a closed folder with a track inside it */
    folder->folder = 1;
    folder->collapsed = 1;
    song_add_track(&s, "Inside", 5)->depth = 1;
    a->duck = (DuckSettings){65, DUCK_TRACK, DUCK_GRID_8, 1, 36 + 1, DUCK_SMOOTH, DUCK_REL_2, 1, 90};          /* the pad ducks to the drums' kick */
    b = &s.tracks[1];
    b->drum = 1;
    drum_map_add(&s.drum_map, 36, 60, 9, "Kick");
    drum_map_add(&s.drum_map, 38, 62, -1, "Snare");
    drum_map_add(&s.drum_map, 127, 0, 15, "");
    song_set_signature(&s, 4, 3, 4);                             /* the time signatures: 4/4, then 3/4, then 6/8 */
    song_set_signature(&s, 8, 6, 8);
    Track *vox = song_add_track(&s, "Vox", 0);                   /* an audio track: mono, quieter, panned, never monitored, on input 3 and output 4 */
    vox->audio = 1; vox->audio_mono = 1; vox->audio_invert = 1; vox->duck.amount = 60; vox->duck.source = DUCK_GRID; vox->duck.grid = DUCK_GRID_8; vox->duck.shape = DUCK_SMOOTH; vox->volume = -35; vox->pan = 20; vox->monitor = 2; vox->audio_in = 3; vox->audio_out = 4;
    Part *take = track_add_part(vox, 1920, 3840, "take");
    snprintf(take->file, sizeof take->file, "Audio/take-001.wav");
    take->file_offset_us = 1234567;
    take->loop_len = 960;
    return s;
}

/* Notes field by field: the struct has a padding byte, whose value is whatever the compiler left (gcc and clang differ), so memcmp is not a comparison of notes. */
static int same_notes(const Note *a, const Note *b, int n) {
    for (int i = 0; i < n; i++) if (a[i].tick != b[i].tick || a[i].length != b[i].length || a[i].pitch != b[i].pitch || a[i].velocity != b[i].velocity || a[i].channel != b[i].channel) return 0;
    return 1;
}

static int same_song(const Song *a, const Song *b) {
    if (a->ppqn != b->ppqn || a->ntempos != b->ntempos || a->ntracks != b->ntracks) return 0;
    if (a->drum_map.n != b->drum_map.n || a->nsigs != b->nsigs) return 0;
    for (int i = 0; i < a->nsigs; i++)
        if (a->sigs[i].bar != b->sigs[i].bar || a->sigs[i].num != b->sigs[i].num || a->sigs[i].den != b->sigs[i].den) return 0;
    for (int i = 0; i < a->drum_map.n; i++) {
        const DrumSound *x = &a->drum_map.sound[i], *y = &b->drum_map.sound[i];
        if (x->in != y->in || x->out != y->out || x->channel != y->channel || strcmp(x->name, y->name)) return 0;
    }
    for (int i = 0; i < a->ntempos; i++)
        if (a->tempos[i].tick != b->tempos[i].tick || a->tempos[i].bpm != b->tempos[i].bpm || a->tempos[i].ramp != b->tempos[i].ramp) return 0;
    for (int t = 0; t < a->ntracks; t++) {
        const Track *x = &a->tracks[t], *y = &b->tracks[t];
        if (strcmp(x->name, y->name) || x->channel != y->channel || x->mute != y->mute || x->solo != y->solo) return 0;
        if (x->drum != y->drum || memcmp(&x->play, &y->play, sizeof x->play) || strcmp(x->port, y->port) || strcmp(x->input, y->input) || x->folder != y->folder || x->depth != y->depth || x->collapsed != y->collapsed || x->swing != y->swing || x->swing_grid != y->swing_grid || x->audio != y->audio || x->audio_mono != y->audio_mono || x->audio_invert != y->audio_invert || x->volume != y->volume || x->pan != y->pan || x->monitor != y->monitor || x->audio_in != y->audio_in || x->audio_out != y->audio_out || x->latency_ms != y->latency_ms || memcmp(&x->duck, &y->duck, sizeof x->duck)) return 0;
        for (int k = 0; k < AUTO_PARAMS; k++) {
            if (x->nautom[k] != y->nautom[k]) return 0;
            if (x->nautom[k] && memcmp(x->autom[k], y->autom[k], (size_t)x->nautom[k] * sizeof *x->autom[k])) return 0;
        }
        if (x->nparts != y->nparts) return 0;
        for (int i = 0; i < x->nparts; i++) {
            const Part *p = &x->parts[i], *q = &y->parts[i];
            if (strcmp(p->name, q->name) || p->start != q->start || p->length != q->length) return 0;
            if (strcmp(p->file, q->file) != 0 || p->file_offset_us != q->file_offset_us || p->gain != q->gain || p->fade_in_us != q->fade_in_us || p->fade_out_us != q->fade_out_us || p->fade_in_curve != q->fade_in_curve || p->fade_out_curve != q->fade_out_curve) return 0;
            if (p->loop_len != q->loop_len || p->mute != q->mute || memcmp(&p->play, &q->play, sizeof p->play) || memcmp(&p->filter, &q->filter, sizeof p->filter)) return 0;
            if (p->nnotes != q->nnotes || p->nevents != q->nevents) return 0;
            if (!same_notes(p->notes, q->notes, p->nnotes)) return 0;
            if (p->nhead_notes != q->nhead_notes || p->nhead_events != q->nhead_events) return 0;
            if (!same_notes(p->head_notes, q->head_notes, p->nhead_notes)) return 0;
            if (p->nhead_events && memcmp(p->head_events, q->head_events, (size_t)p->nhead_events * sizeof *p->head_events)) return 0;
            for (int k = 0; k < p->nevents; k++) {
                const Event *e = &p->events[k], *f = &q->events[k];
                if (e->tick != f->tick || e->len != f->len || memcmp(e->b, f->b, e->len)) return 0;
            }
        }
    }
    return 1;
}

static void be32(uint8_t *out, uint32_t v) {
    out[0] = (uint8_t)(v >> 24); out[1] = (uint8_t)(v >> 16); out[2] = (uint8_t)(v >> 8); out[3] = (uint8_t)v;
}

/* A file made of the header and raw chunks, for the cases a writer would never produce. */
static uint8_t *file_of(const char *chunks, size_t len, size_t *size, int version) {
    uint8_t *f = malloc(8 + len);
    memcpy(f, "MTKF", 4);
    f[4] = (uint8_t)(version >> 8); f[5] = (uint8_t)version; f[6] = f[7] = 0;
    memcpy(f + 8, chunks, len);
    *size = 8 + len;
    return f;
}

/* A chunk as bytes: tag, length, body. */
static size_t chunk(uint8_t *out, const char *tag, const uint8_t *body, size_t n) {
    memcpy(out, tag, 4);
    be32(out + 4, (uint32_t)n);
    if (n) memcpy(out + 8, body, n);
    return 8 + n;
}

static int reads(const uint8_t *data, size_t size, Song *out, const char **err) {
    return mtk_read(data, size, out, NULL, err);
}

static void test_roundtrip(void) {
    Song s = make_song();
    MtkMarks marks = {1, 480, 5760, {960, -1, 0, -1, -1, -1, -1, -1, 1920}, 0, {{0, ""}}, 0, 0};
    size_t size;
    uint8_t *data = mtk_write(&s, &marks, &size);
    CHECK(data && memcmp(data, "MTKF", 4) == 0);
    Song back;
    MtkMarks got;
    const char *err = NULL;
    CHECK(mtk_read(data, size, &back, &got, &err));
    CHECK(same_song(&s, &back));
    CHECK(back.tracks[0].parts[0].loop_len == 1920 && back.tracks[0].parts[0].mute == 1);   /* what SMF loses */
    CHECK(back.tracks[0].solo == 1 && back.tracks[1].mute == 1);
    CHECK(back.nsigs == 3 && back.sigs[0].bar == 0 && back.sigs[1].bar == 4 && back.sigs[1].num == 3 && back.sigs[2].den == 8);
    CHECK(back.tracks[0].play.transpose == 7 && back.tracks[0].play.length == 200 && back.tracks[0].play.delay == 240);   /* play parameters */
    CHECK(back.tracks[0].parts[0].play.transpose == -5 && back.tracks[0].parts[0].play.velocity == 20 && back.tracks[0].parts[0].play.delay == -96);
    CHECK(back.tracks[0].parts[0].play.program == 41 && back.tracks[0].parts[0].play.volume == 1 && back.tracks[0].parts[0].play.bank == 0);
    CHECK(back.tracks[0].play.bank == 16384 && back.tracks[0].play.program == 128 && back.tracks[0].play.volume == 0);
    CHECK(back.tracks[0].parts[0].filter.kinds == (PF_POLY | PF_PROGRAM) && back.tracks[0].parts[0].filter.ctl[0] == 2 &&
          back.tracks[0].parts[0].filter.ctl[2] == 65 && back.tracks[0].parts[0].filter.ctl[3] == 128);
    CHECK(part_filter_neutral(&back.tracks[0].parts[1].filter));
    CHECK(playparams_neutral(&back.tracks[1].play) && playparams_neutral(&back.tracks[0].parts[1].play));
    CHECK(back.tracks[1].drum == 1 && back.tracks[0].drum == 0);               /* the Drum Track flag and the map */
    CHECK(back.drum_map.n == 3 && back.drum_map.sound[0].in == 36 && back.drum_map.sound[0].out == 60 && back.drum_map.sound[0].channel == 9);
    CHECK(strcmp(back.drum_map.sound[1].name, "Snare") == 0 && back.drum_map.sound[1].channel == -1 && back.drum_map.sound[2].channel == 15);
    CHECK(got.present && got.left == 480 && got.right == 5760);
    CHECK(memcmp(got.cue, marks.cue, sizeof marks.cue) == 0);
    song_free(&back);

    /* the reader needs no marks, and a file with none says so */
    CHECK(mtk_read(data, size, &back, NULL, &err) && same_song(&s, &back));
    song_free(&back);
    free(data);
    data = mtk_write(&s, NULL, &size);
    CHECK(mtk_read(data, size, &back, &got, &err) && !got.present && got.left == 0);
    for (int i = 0; i < MTK_CUES; i++) CHECK(got.cue[i] == -1);
    song_free(&back);
    free(data);

    Song empty;                                                   /* no tracks at all */
    song_init(&empty, 480);
    data = mtk_write(&empty, NULL, &size);
    CHECK(mtk_read(data, size, &back, NULL, &err) && same_song(&empty, &back));
    song_free(&back);
    free(data);
    song_free(&empty);
    song_free(&s);
}

static void test_names(void) {
    Song s;
    song_init(&s, 480);
    char longest[NAME_MAX_LEN];
    memset(longest, 'x', sizeof longest - 1);
    longest[sizeof longest - 1] = 0;
    song_add_track(&s, longest, 0);
    size_t size;
    uint8_t *data = mtk_write(&s, NULL, &size);
    Song back;
    const char *err;
    CHECK(mtk_read(data, size, &back, NULL, &err) && strcmp(back.tracks[0].name, longest) == 0);
    song_free(&back);
    free(data);
    song_free(&s);

    /* a name longer than the model keeps is cut, not an error and not an overflow */
    uint8_t body[2 + 1 + 200], out[400];
    body[0] = 5; body[1] = 0; body[2] = 200;
    memset(body + 3, 'n', 200);
    uint8_t song_body[4];
    be32(song_body, 480);
    size_t n = chunk(out, "SONG", song_body, 4);
    uint8_t trak[8 + sizeof body];
    size_t tn = chunk(trak, "TINF", body, sizeof body);
    uint8_t whole[8 + sizeof trak];
    size_t wn = chunk(whole, "TRAK", trak, tn);
    memcpy(out + n, whole, wn);
    uint8_t *f = file_of((const char *)out, n + wn, &size, 1);
    CHECK(reads(f, size, &back, &err) && back.ntracks == 1 && strlen(back.tracks[0].name) == NAME_MAX_LEN - 1);
    CHECK(back.tracks[0].channel == 5);
    song_free(&back);
    free(f);
}

static void test_forward_compatibility(void) {
    Song s = make_song();
    size_t size;
    uint8_t *good = mtk_write(&s, NULL, &size);

    /* an unknown chunk at the top, between the known ones: skipped */
    uint8_t extra[8 + 3], *with = malloc(size + sizeof extra);
    size_t en = chunk(extra, "ZZZZ", (const uint8_t *)"abc", 3);
    memcpy(with, good, 20);                                       /* the header and SONG */
    memcpy(with + 20, extra, en);
    memcpy(with + 20 + en, good + 20, size - 20);
    Song back;
    const char *err;
    CHECK(reads(with, size + en, &back, &err) && same_song(&s, &back));
    song_free(&back);

    /* the same chunk appended after the last one */
    memcpy(with, good, size);
    memcpy(with + size, extra, en);
    CHECK(reads(with, size + en, &back, &err) && same_song(&s, &back));
    song_free(&back);
    free(with);

    /* a newer program's file: fields added to the end of a chunk, and an unknown chunk inside a track */
    uint8_t song_body[8], tinf[16], trak[64], tail[200];
    be32(song_body, 480);
    be32(song_body + 4, 0xDEADBEEF);                              /* a field this program has never heard of */
    size_t n = chunk(tail, "SONG", song_body, 8);
    tinf[0] = 2; tinf[1] = 1; tinf[2] = 1; tinf[3] = 'k'; tinf[4] = 0; tinf[5] = 0; tinf[6] = 0; tinf[7] = 0; tinf[8] = 0; tinf[9] = 9; tinf[10] = 9;   /* name "k", no output, no swing, no delay, no input, then new fields */
    size_t tn = chunk(trak, "TINF", tinf, 11);
    tn += chunk(trak + tn, "FUTR", (const uint8_t *)"xyz", 3);
    n += chunk(tail + n, "TRAK", trak, tn);
    uint8_t *f = file_of((const char *)tail, n, &size, 1);
    CHECK(reads(f, size, &back, &err) && back.ppqn == 480 && back.ntracks == 1);
    CHECK(strcmp(back.tracks[0].name, "k") == 0 && back.tracks[0].channel == 2 && back.tracks[0].mute == 1);
    song_free(&back);
    free(f);

    /* a track's output name: kept, a missing one (an older file) is the default, and one that runs off the end of the chunk is refused */
    tinf[0] = 2; tinf[1] = 0; tinf[2] = 1; tinf[3] = 'k'; tinf[4] = 3; tinf[5] = 'I'; tinf[6] = 'A'; tinf[7] = 'C';
    tn = chunk(trak, "TINF", tinf, 8);
    n = chunk(tail, "SONG", song_body, 8);
    n += chunk(tail + n, "TRAK", trak, tn);
    f = file_of((const char *)tail, n, &size, 1);
    CHECK(reads(f, size, &back, &err) && strcmp(back.tracks[0].port, "IAC") == 0);
    song_free(&back);
    free(f);
    tinf[4] = 0;
    tn = chunk(trak, "TINF", tinf, 5);
    n = chunk(tail, "SONG", song_body, 8);
    n += chunk(tail + n, "TRAK", trak, tn);
    f = file_of((const char *)tail, n, &size, 1);
    CHECK(reads(f, size, &back, &err) && back.tracks[0].port[0] == 0);   /* no output field at all: the default */
    song_free(&back);
    free(f);
    tinf[4] = 0; tinf[5] = 80;                                             /* a swing no one could have set */
    tn = chunk(trak, "TINF", tinf, 6);
    n = chunk(tail, "SONG", song_body, 8);
    n += chunk(tail + n, "TRAK", trak, tn);
    f = file_of((const char *)tail, n, &size, 1);
    CHECK(!reads(f, size, &back, &err));
    free(f);
    tinf[4] = 0; tinf[5] = 0; tinf[6] = 0x01; tinf[7] = 0xF5;              /* a delay of 501 ms: nobody set that */
    tn = chunk(trak, "TINF", tinf, 8);
    n = chunk(tail, "SONG", song_body, 8);
    n += chunk(tail + n, "TRAK", trak, tn);
    f = file_of((const char *)tail, n, &size, 1);
    CHECK(!reads(f, size, &back, &err));
    free(f);
    tinf[4] = 0; tinf[5] = 0; tinf[6] = 0x01; tinf[7] = 0xF4;              /* 500 is the most there is */
    tn = chunk(trak, "TINF", tinf, 8);
    n = chunk(tail, "SONG", song_body, 8);
    n += chunk(tail + n, "TRAK", trak, tn);
    f = file_of((const char *)tail, n, &size, 1);
    CHECK(reads(f, size, &back, &err) && back.tracks[0].latency_ms == 500);
    song_free(&back);
    free(f);
    tinf[6] = 0xFE; tinf[7] = 0x0C;                                        /* -500 as two bytes: the other end, a track played 500 ms later */
    tn = chunk(trak, "TINF", tinf, 8);
    n = chunk(tail, "SONG", song_body, 8);
    n += chunk(tail + n, "TRAK", trak, tn);
    f = file_of((const char *)tail, n, &size, 1);
    CHECK(reads(f, size, &back, &err) && back.tracks[0].latency_ms == -500);
    song_free(&back);
    free(f);
    tinf[6] = 0xFE; tinf[7] = 0x0B;                                        /* -501: no */
    tn = chunk(trak, "TINF", tinf, 8);
    n = chunk(tail, "SONG", song_body, 8);
    n += chunk(tail + n, "TRAK", trak, tn);
    f = file_of((const char *)tail, n, &size, 1);
    CHECK(!reads(f, size, &back, &err));
    free(f);
    tinf[6] = 0x01; tinf[7] = 0xF4;
    tinf[4] = 0; tinf[5] = 0; tinf[6] = 0; tinf[7] = 0; tinf[8] = 3; tinf[9] = 'U'; tinf[10] = 'S'; tinf[11] = 'B';     /* an input name after the rest */
    tn = chunk(trak, "TINF", tinf, 12);
    n = chunk(tail, "SONG", song_body, 8);
    n += chunk(tail + n, "TRAK", trak, tn);
    f = file_of((const char *)tail, n, &size, 1);
    CHECK(reads(f, size, &back, &err) && strcmp(back.tracks[0].input, "USB") == 0 && back.tracks[0].port[0] == 0);
    song_free(&back);
    free(f);
    tinf[8] = 40;                                                         /* an input longer than what is left */
    tn = chunk(trak, "TINF", tinf, 12);
    n = chunk(tail, "SONG", song_body, 8);
    n += chunk(tail + n, "TRAK", trak, tn);
    f = file_of((const char *)tail, n, &size, 1);
    CHECK(!reads(f, size, &back, &err));
    free(f);
    tinf[8] = 0; tinf[9] = 9; tinf[10] = 1 | 2;                           /* a first track claiming to be nine deep: held at the top; a folder, closed */
    tn = chunk(trak, "TINF", tinf, 11);
    n = chunk(tail, "SONG", song_body, 8);
    n += chunk(tail + n, "TRAK", trak, tn);
    f = file_of((const char *)tail, n, &size, 1);
    CHECK(reads(f, size, &back, &err) && back.tracks[0].depth == 0 && back.tracks[0].folder == 1 && back.tracks[0].collapsed == 1);
    song_free(&back);
    free(f);
    tinf[8] = 40; tinf[9] = 'x';
    tinf[4] = 40; tinf[5] = 'x';                                          /* a name, then an output longer than what is left */
    tn = chunk(trak, "TINF", tinf, 6);
    n = chunk(tail, "SONG", song_body, 8);
    n += chunk(tail + n, "TRAK", trak, tn);
    f = file_of((const char *)tail, n, &size, 1);
    CHECK(!reads(f, size, &back, &err));
    free(f);

    /* a newer format version cannot be read, and says why */
    f = file_of((const char *)tail, n, &size, MTK_VERSION + 1);
    CHECK(!reads(f, size, &back, &err) && strstr(err, "newer"));
    free(f);
    f = file_of((const char *)tail, n, &size, 0);
    CHECK(!reads(f, size, &back, &err));
    free(f);
    free(good);
    song_free(&s);
}

/* A song header and then what the test wants, as a whole file: the way to build files a writer would never make. */
typedef struct { uint8_t b[2048]; size_t n; } Raw;

static void raw_chunk(Raw *r, const char *tag, const uint8_t *body, size_t n) { r->n += chunk(r->b + r->n, tag, body, n); }
static void raw_song(Raw *r, uint32_t ppqn) {
    uint8_t body[4];
    be32(body, ppqn);
    raw_chunk(r, "SONG", body, 4);
}
static int raw_reads(const Raw *r, Song *out, const char **err) {
    size_t size;
    uint8_t *f = file_of((const char *)r->b, r->n, &size, 1);
    int ok = reads(f, size, out, err);
    free(f);
    return ok;
}

static void test_tempo_map_invariant(void) {
    Raw r = {{0}, 0};
    raw_song(&r, 480);
    uint8_t temp[12];
    double bpm = 140.0;
    uint64_t bits;
    memcpy(&bits, &bpm, 8);
    be32(temp, 960);
    be32(temp + 4, (uint32_t)(bits >> 32));
    be32(temp + 8, (uint32_t)bits);
    raw_chunk(&r, "TEMP", temp, 12);
    Song back;
    const char *err;
    CHECK(raw_reads(&r, &back, &err));
    CHECK(back.ntempos == 2 && back.tempos[0].tick == 0 && back.tempos[1].tick == 960 && back.tempos[1].bpm == 140.0);
    song_free(&back);

    Raw none = {{0}, 0};                                          /* no tempo chunk: the default, at tick 0 */
    raw_song(&none, 480);
    CHECK(raw_reads(&none, &back, &err) && back.ntempos == 1 && back.tempos[0].tick == 0 && back.tempos[0].bpm == DEFAULT_BPM);
    song_free(&back);
}

/* One part holding a single chunk of the given kind. */
static int part_with(const char *tag, const uint8_t *body, size_t n, const char **err) {
    Raw r = {{0}, 0};
    raw_song(&r, 480);
    uint8_t inner[512], part[600];
    size_t in = chunk(inner, tag, body, n);
    size_t pn = chunk(part, "PART", inner, in);
    raw_chunk(&r, "TRAK", part, pn);
    Song s;
    int ok = raw_reads(&r, &s, err);
    if (ok) song_free(&s);
    return ok;
}

static void note_bytes(uint8_t *out, int tick, int length, int pitch, int velocity, int channel) {
    be32(out, (uint32_t)tick);
    be32(out + 4, (uint32_t)length);
    out[8] = (uint8_t)pitch; out[9] = (uint8_t)velocity; out[10] = (uint8_t)channel;
}

static void test_rejects_bad_values(void) {
    const char *err = NULL;
    uint8_t note[11];
    note_bytes(note, 0, 100, 60, 90, 0);
    CHECK(part_with("NOTE", note, 11, &err));                     /* the control: this one is fine */
    note_bytes(note, 0, 100, 128, 90, 0);   CHECK(!part_with("NOTE", note, 11, &err) && err);
    note_bytes(note, 0, 100, 60, 128, 0);   CHECK(!part_with("NOTE", note, 11, &err));
    note_bytes(note, 0, 100, 60, 90, 16);   CHECK(!part_with("NOTE", note, 11, &err));
    note_bytes(note, -1, 100, 60, 90, 0);   CHECK(!part_with("NOTE", note, 11, &err));
    note_bytes(note, 0, 0, 60, 90, 0);      CHECK(!part_with("NOTE", note, 11, &err));
    note_bytes(note, 0, -5, 60, 90, 0);     CHECK(!part_with("NOTE", note, 11, &err));
    note_bytes(note, 0x7FFFFFF0, 100, 60, 90, 0);   CHECK(!part_with("NOTE", note, 11, &err));
    note_bytes(note, 0, 100, 60, 90, 0);
    CHECK(!part_with("NOTE", note, 10, &err));                    /* a list that is not whole records */

    uint8_t ev[8] = {0, 0, 0, 10, 3, 0xB0, 7, 100};
    CHECK(part_with("EVNT", ev, 8, &err));
    ev[4] = 4;                    CHECK(!part_with("EVNT", ev, 8, &err));      /* only 2 or 3 bytes */
    ev[4] = 3; ev[5] = 0x40;      CHECK(!part_with("EVNT", ev, 8, &err));      /* not a status byte */
    ev[5] = 0xF0;                 CHECK(!part_with("EVNT", ev, 8, &err));      /* not a channel message */
    ev[5] = 0xB0; ev[6] = 200;    CHECK(!part_with("EVNT", ev, 8, &err));      /* data byte over 127 */

    uint8_t info[14] = {0};
    be32(info, 0); be32(info + 4, 1920); be32(info + 8, 480);
    CHECK(part_with("PINF", info, 14, &err));
    be32(info + 4, 0xFFFFFFFF);   CHECK(!part_with("PINF", info, 14, &err));
    be32(info + 4, 1920); be32(info + 8, 0x80000000);   CHECK(!part_with("PINF", info, 14, &err));
    CHECK(!part_with("PINF", info, 8, &err));                     /* too short to hold a part */

    Song back;
    Raw r = {{0}, 0};
    raw_song(&r, 0);                    CHECK(!raw_reads(&r, &back, &err));    /* no ticks per quarter note */
    r.n = 0; raw_song(&r, 40000);       CHECK(!raw_reads(&r, &back, &err));    /* more than an SMF can say */
    r.n = 0;                            CHECK(!raw_reads(&r, &back, &err) && strstr(err, "header"));   /* empty */
    r.n = 0; raw_song(&r, 480); raw_song(&r, 480);   CHECK(!raw_reads(&r, &back, &err));   /* two headers */
    r.n = 0;
    raw_chunk(&r, "TRAK", NULL, 0); raw_song(&r, 480);
    CHECK(!raw_reads(&r, &back, &err));                           /* a track before the song header */

    uint8_t temp[12] = {0};                                       /* tempos: not a number, zero, absurd, negative tick */
    double bad[] = {NAN, 0.0, 1e9, -120.0, INFINITY};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        uint64_t bits;
        memcpy(&bits, &bad[i], 8);
        be32(temp + 4, (uint32_t)(bits >> 32));
        be32(temp + 8, (uint32_t)bits);
        r.n = 0; raw_song(&r, 480); raw_chunk(&r, "TEMP", temp, 12);
        CHECK(!raw_reads(&r, &back, &err));
    }
    r.n = 0; raw_song(&r, 480); raw_chunk(&r, "TEMP", temp, 7);
    CHECK(!raw_reads(&r, &back, &err));

    /* play parameters: each number must be what the program allows; an older, shorter list leaves the rest off */
    {
        static const struct { int v[8]; } bad[] = {{{97, 0, 0, 0, 0, 0, 0, 0}}, {{-97, 0, 0, 0, 0, 0, 0, 0}}, {{0, 128, 0, 0, 0, 0, 0, 0}},
                                                     {{0, -128, 0, 0, 0, 0, 0, 0}}, {{0, 0, 401, 0, 0, 0, 0, 0}}, {{0, 0, -1, 0, 0, 0, 0, 0}},
                                                     {{0, 0, 0, 401, 0, 0, 0, 0}}, {{0, 0, 0, 0, 7681, 0, 0, 0}}, {{0, 0, 0, 0, -7681, 0, 0, 0}},
                                                     {{0, 0, 0, 0, 0, 16385, 0, 0}}, {{0, 0, 0, 0, 0, -1, 0, 0}}, {{0, 0, 0, 0, 0, 0, 129, 0}},
                                                     {{0, 0, 0, 0, 0, 0, -1, 0}}, {{0, 0, 0, 0, 0, 0, 0, 129}}, {{0, 0, 0, 0, 0, 0, 0, -1}}};
        for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
            uint8_t body[32];
            for (int k = 0; k < 8; k++) be32(body + 4 * k, (uint32_t)bad[i].v[k]);
            CHECK(!part_with("PPLY", body, 32, &err));
            uint8_t trak[48];
            size_t tn = chunk(trak, "TPLY", body, 32);
            r.n = 0; raw_song(&r, 480); raw_chunk(&r, "TRAK", trak, tn);
            CHECK(!raw_reads(&r, &back, &err) && strstr(err, "play parameter"));
        }
        uint8_t ok[32] = {0};
        be32(ok, (uint32_t)96); be32(ok + 4, (uint32_t)-127); be32(ok + 8, 400); be32(ok + 12, 1); be32(ok + 16, (uint32_t)(480 * 16));
        be32(ok + 20, 16384); be32(ok + 24, 128); be32(ok + 28, 128);
        CHECK(part_with("PPLY", ok, 32, &err));                                              /* every limit is allowed */
        CHECK(part_with("PPLY", ok, 20, &err));                                              /* and an older list of five is too */
        uint8_t shorter[8];
        be32(shorter, (uint32_t)12); be32(shorter + 4, (uint32_t)-30);                    /* only transpose and velocity */
        uint8_t trak[48];
        size_t tn = chunk(trak, "TPLY", shorter, 8);
        r.n = 0; raw_song(&r, 480); raw_chunk(&r, "TRAK", trak, tn);
        size_t psize;
        uint8_t *pf = file_of((const char *)r.b, r.n, &psize, 1);
        CHECK(mtk_read(pf, psize, &back, NULL, &err) && back.ntracks == 1);
        CHECK(back.tracks[0].play.transpose == 12 && back.tracks[0].play.velocity == -30 && back.tracks[0].play.compression == 0 && back.tracks[0].play.delay == 0);
        song_free(&back);
        free(pf);
    }

    /* the part filter: kinds within the five bits, controller slots within 0-128; a short body leaves the rest empty */
    {
        uint8_t ok[5] = {PF_ALL, 1, 128, 0, 77};
        CHECK(part_with("PFLT", ok, 5, &err));
        CHECK(part_with("PFLT", ok, 1, &err) && part_with("PFLT", ok, 3, &err));
        uint8_t bad_kinds[5] = {32, 0, 0, 0, 0}, bad_slot[5] = {0, 0, 129, 0, 0}, bad_high[5] = {0xFF, 0, 0, 0, 0};
        CHECK(!part_with("PFLT", bad_kinds, 5, &err) && !part_with("PFLT", bad_slot, 5, &err) && !part_with("PFLT", bad_high, 5, &err));
        CHECK(!part_with("PFLT", ok, 0, &err));                                              /* an empty one has no kinds to read */
    }

    /* time signatures: a good list, then one at a time what is wrong with it */
    uint8_t sig[6] = {0};
    {
        uint8_t good[12] = {0, 0, 0, 0, 4, 4, 0, 0, 0, 5, 7, 8};        /* bar 0: 4/4, bar 5: 7/8 */
        size_t gsize;
        r.n = 0; raw_song(&r, 480); raw_chunk(&r, "SIGN", good, 12);
        uint8_t *gf = file_of((const char *)r.b, r.n, &gsize, 1);
        CHECK(mtk_read(gf, gsize, &back, NULL, &err) && back.nsigs == 2 && back.sigs[1].bar == 5 && back.sigs[1].num == 7);
        song_free(&back);
        free(gf);
        uint8_t reversed[12] = {0, 0, 0, 5, 7, 8, 0, 0, 0, 0, 4, 4};    /* out of order is fine: they are put in order */
        r.n = 0; raw_song(&r, 480); raw_chunk(&r, "SIGN", reversed, 12);
        gf = file_of((const char *)r.b, r.n, &gsize, 1);
        CHECK(mtk_read(gf, gsize, &back, NULL, &err) && back.nsigs == 2 && back.sigs[0].bar == 0 && back.sigs[1].bar == 5);
        song_free(&back);
        free(gf);
        uint8_t only_late[6] = {0, 0, 0, 3, 3, 4};                      /* none at bar 0: the song's opening 4/4 is implied */
        r.n = 0; raw_song(&r, 480); raw_chunk(&r, "SIGN", only_late, 6);
        gf = file_of((const char *)r.b, r.n, &gsize, 1);
        CHECK(mtk_read(gf, gsize, &back, NULL, &err) && back.nsigs == 2 && back.sigs[0].bar == 0 && back.sigs[0].num == 4);
        song_free(&back);
        free(gf);
    }
    uint8_t bad_sigs[6][6] = {{0, 0, 0, 0, 0, 4}, {0, 0, 0, 0, 33, 4}, {0, 0, 0, 0, 4, 3}, {0, 0, 0, 0, 4, 0}, {0xFF, 0xFF, 0xFF, 0xFF, 4, 4}, {0x7F, 0, 0, 0, 4, 4}};
    for (int i = 0; i < 6; i++) {
        r.n = 0; raw_song(&r, 480); raw_chunk(&r, "SIGN", bad_sigs[i], 6);
        CHECK(!raw_reads(&r, &back, &err));
    }
    sig[0] = 0;
    r.n = 0; raw_song(&r, 480); raw_chunk(&r, "SIGN", sig, 5);
    CHECK(!raw_reads(&r, &back, &err) && strstr(err, "wrong size"));      /* not whole records */
    uint8_t manysigs[6 * (SIG_MAX + 1)];
    for (int i = 0; i <= SIG_MAX; i++) {
        manysigs[6 * i] = 0; manysigs[6 * i + 1] = 0; manysigs[6 * i + 2] = (uint8_t)(i >> 8); manysigs[6 * i + 3] = (uint8_t)i;
        manysigs[6 * i + 4] = 4; manysigs[6 * i + 5] = 4;
    }
    r.n = 0; raw_song(&r, 480);
    {
        uint8_t big[6 * (SIG_MAX + 1)];
        memcpy(big, manysigs, sizeof big);
        size_t total = 8 + r.n + 8 + sizeof big;
        uint8_t *bf = malloc(total);
        memcpy(bf, "MTKF\0\1\0\0", 8);
        memcpy(bf + 8, r.b, r.n);
        size_t at = 8 + r.n;
        at += chunk(bf + at, "SIGN", big, 6 * (SIG_MAX + 1));
        CHECK(!mtk_read(bf, at, &back, NULL, &err) && strstr(err, "too many"));          /* one more than fits */
        at = 8 + r.n;
        at += chunk(bf + at, "SIGN", big, 6 * SIG_MAX);
        CHECK(mtk_read(bf, at, &back, NULL, &err) && back.nsigs == SIG_MAX);               /* exactly the cap */
        song_free(&back);
        free(bf);
    }
    r.n = 0; raw_chunk(&r, "SIGN", sig, 6); raw_song(&r, 480);
    CHECK(!raw_reads(&r, &back, &err));                                                      /* before the song header */

    /* the drum map: a sound out of range, a repeated input note, a cut-off record, too many sounds */
    uint8_t drum[40];
    int dn = 0;
    drum[dn++] = 36; drum[dn++] = 60; drum[dn++] = 9; drum[dn++] = 1; drum[dn++] = 'K';
    r.n = 0; raw_song(&r, 480); raw_chunk(&r, "DRUM", drum, (size_t)dn);
    size_t dsize;
    uint8_t *df = file_of((const char *)r.b, r.n, &dsize, 1);
    CHECK(mtk_read(df, dsize, &back, NULL, &err) && back.drum_map.n == 1 && strcmp(back.drum_map.sound[0].name, "K") == 0);
    song_free(&back);
    free(df);
    uint8_t bad_drum[5][8] = {{128, 0, 0, 0}, {36, 128, 0, 0}, {36, 36, 16, 0}, {36, 36, 0xFE, 0}, {36, 36, 0, 9, 'x'}};
    size_t bad_len[5] = {4, 4, 4, 4, 5};
    for (int i = 0; i < 5; i++) {
        r.n = 0; raw_song(&r, 480); raw_chunk(&r, "DRUM", bad_drum[i], bad_len[i]);
        CHECK(!raw_reads(&r, &back, &err));
    }
    uint8_t twice[8] = {36, 1, 0, 0, 36, 2, 0, 0};
    r.n = 0; raw_song(&r, 480); raw_chunk(&r, "DRUM", twice, 8);
    CHECK(!raw_reads(&r, &back, &err) && strstr(err, "share"));
    uint8_t cut[3] = {36, 1, 0};
    r.n = 0; raw_song(&r, 480); raw_chunk(&r, "DRUM", cut, 3);
    CHECK(!raw_reads(&r, &back, &err));
    r.n = 0; raw_chunk(&r, "DRUM", drum, (size_t)dn); raw_song(&r, 480);
    CHECK(!raw_reads(&r, &back, &err));                           /* before the song header */
    uint8_t many[4 * (DRUM_MAP_MAX + 1)];
    for (int i = 0; i <= DRUM_MAP_MAX; i++) { many[4 * i] = (uint8_t)i; many[4 * i + 1] = 0; many[4 * i + 2] = 0; many[4 * i + 3] = 0; }
    r.n = 0; raw_song(&r, 480); raw_chunk(&r, "DRUM", many, 4 * (DRUM_MAP_MAX + 1));
    CHECK(!raw_reads(&r, &back, &err) && strstr(err, "too many"));
    r.n = 0; raw_song(&r, 480); raw_chunk(&r, "DRUM", many, 4 * DRUM_MAP_MAX);
    CHECK(raw_reads(&r, &back, &err) && back.drum_map.n == DRUM_MAP_MAX);                 /* exactly the cap is fine */
    song_free(&back);

    uint8_t tinf[3] = {16, 0, 0};                                 /* a track's channel past 15 */
    uint8_t trak[16];
    size_t tn = chunk(trak, "TINF", tinf, 3);
    r.n = 0; raw_song(&r, 480); raw_chunk(&r, "TRAK", trak, tn);
    CHECK(!raw_reads(&r, &back, &err));

    uint8_t marks[8 + 36];                                        /* locators out of range, and cue points */
    memset(marks, 0, sizeof marks);
    be32(marks, 0xFFFFFFF0u);
    r.n = 0; raw_song(&r, 480); raw_chunk(&r, "MARK", marks, 8);
    CHECK(!raw_reads(&r, &back, &err));
    be32(marks, 100); be32(marks + 4, 200); be32(marks + 8, 0xFFFFFFFEu);
    r.n = 0; raw_song(&r, 480); raw_chunk(&r, "MARK", marks, 12);
    CHECK(!raw_reads(&r, &back, &err));
    be32(marks + 8, 0xFFFFFFFFu);                                 /* -1: unset, and a short list leaves the rest unset */
    r.n = 0; raw_song(&r, 480); raw_chunk(&r, "MARK", marks, 12);
    MtkMarks got;
    size_t size;
    uint8_t *f = file_of((const char *)r.b, r.n, &size, 1);
    CHECK(mtk_read(f, size, &back, &got, &err) && got.present && got.left == 100 && got.right == 200 && got.cue[0] == -1 && got.cue[8] == -1);
    song_free(&back);
    free(f);

    /* the whole file: a chunk longer than what is left, and a header cut short */
    r.n = 0; raw_song(&r, 480);
    be32(r.b + 4, 99);
    CHECK(!raw_reads(&r, &back, &err) && strstr(err, "past the end"));
    f = file_of("MT", 2, &size, 1);
    f[0] = 'M';
    CHECK(!reads(f, 4, &back, &err));
    free(f);
    CHECK(!reads((const uint8_t *)"MThd1234", 8, &back, &err) && strstr(err, "not a Trak92"));
}

static void test_caps(void) {
    Raw r = {{0}, 0};
    raw_song(&r, 480);
    size_t size = 0;
    size_t base = r.n;
    /* more tracks than the cap, each a bare TRAK chunk of 8 bytes */
    size_t total = base + (size_t)(MTK_MAX_TRACKS + 1) * 8 + 8;
    uint8_t *f = malloc(total);
    memcpy(f, "MTKF\0\1\0\0", 8);
    memcpy(f + 8, r.b, base);
    size_t at = 8 + base;
    for (int i = 0; i < MTK_MAX_TRACKS + 1; i++) at += chunk(f + at, "TRAK", NULL, 0);
    Song back;
    const char *err = NULL;
    CHECK(!reads(f, at, &back, &err) && strstr(err, "too many tracks"));
    CHECK(reads(f, at - 8, &back, &err) && back.ntracks == MTK_MAX_TRACKS);         /* exactly the cap is allowed */
    song_free(&back);
    free(f);
    (void)size;
}

/* Corrupt a valid file in thousands of ways. Whatever happens: no crash, no out-of-bounds read under
 * AddressSanitizer, and anything that does read is a song the rest of the program may rely on. */
static void check_invariants(const Song *s) {
    CHECK(s->ppqn > 0 && s->ntempos >= 1 && s->tempos[0].tick == 0);
    for (int i = 1; i < s->ntempos; i++) CHECK(s->tempos[i].tick >= s->tempos[i - 1].tick);
    for (int i = 0; i < s->ntempos; i++) CHECK(isfinite(s->tempos[i].bpm) && s->tempos[i].bpm > 0);
    for (int t = 0; t < s->ntracks; t++)
        for (int q = 0; q < s->tracks[t].nparts; q++) {
            const PartFilter *f = &s->tracks[t].parts[q].filter;
            CHECK((f->kinds & ~PF_ALL) == 0 && f->ctl[0] <= 128 && f->ctl[1] <= 128 && f->ctl[2] <= 128 && f->ctl[3] <= 128);
        }
    for (int t = 0; t < s->ntracks; t++) {                                     /* play parameters are always within their limits */
        const PlayParams *sets[1 + 64];
        int ns = 0;
        sets[ns++] = &s->tracks[t].play;
        for (int q = 0; q < s->tracks[t].nparts && ns < 65; q++) sets[ns++] = &s->tracks[t].parts[q].play;
        _Static_assert(sizeof(PlayParams) == PP_COUNT * sizeof(int), "the stored numbers are the parameters in order");
        for (int q = 0; q < ns; q++)
            for (int w = 0; w < PP_COUNT; w++) CHECK(playparam_stored_ok(w, ((const int *)sets[q])[w], s->ppqn));
    }
    CHECK(s->nsigs >= 0 && s->nsigs <= SIG_MAX && (s->nsigs == 0 || s->sigs[0].bar == 0));
    for (int i = 0; i < s->nsigs; i++) {
        CHECK(sig_valid(s->sigs[i].num, s->sigs[i].den) && s->sigs[i].bar >= 0);
        CHECK(i == 0 || s->sigs[i].bar > s->sigs[i - 1].bar);                      /* in order, one to a bar */
    }
    CHECK(s->drum_map.n >= 0 && s->drum_map.n <= DRUM_MAP_MAX);
    for (int i = 0; i < s->drum_map.n; i++) {
        const DrumSound *d = &s->drum_map.sound[i];
        CHECK(d->in < 128 && d->out < 128 && d->channel >= -1 && d->channel < 16 && memchr(d->name, 0, DRUM_NAME_MAX));
        CHECK(drum_map_find(&s->drum_map, d->in) == i);                          /* input notes are unique */
    }
    for (int t = 0; t < s->ntracks; t++) {
        CHECK(s->tracks[t].channel >= 0 && s->tracks[t].channel < 16);
        for (int p = 0; p < s->tracks[t].nparts; p++) {
            const Part *part = &s->tracks[t].parts[p];
            CHECK(part->start >= 0 && part->length >= 0 && part->loop_len >= 0);
            for (int k = 0; k < part->nnotes; k++)
                CHECK(part->notes[k].pitch < 128 && part->notes[k].channel < 16 && part->notes[k].length >= 1);
        }
    }
}

static void test_fuzz(void) {
    Song base = make_song();
    Track *t = song_add_track(&base, "Bass", 1);
    Part *p = track_add_part(t, 0, 960, "Bass");
    for (int i = 0; i < 20; i++) part_add_note(p, (Note){i * 40, 30, (uint8_t)(36 + i), 100, 1});
    song_add_tempo(&base, 960, 140.0);
    MtkMarks marks = {1, 0, 1920, {0, 480, -1, -1, -1, -1, -1, -1, -1}, 0, {{0, ""}}, 0, 0};
    size_t size;
    uint8_t *good = mtk_write(&base, &marks, &size);
    song_free(&base);

    uint32_t seed = 4242;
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
        if (round % 5 == 0) {
            seed = seed * 1664525u + 1013904223u;
            n = (seed >> 8) % (size + 1);
        }
        Song s;
        MtkMarks m;
        const char *err = NULL;
        if (mtk_read(buf, n, &s, &m, &err)) {
            parsed++;
            check_invariants(&s);
            size_t again_size;                                    /* and what it read can be written and read again */
            uint8_t *again = mtk_write(&s, &m, &again_size);
            Song s2;
            CHECK(again && mtk_read(again, again_size, &s2, NULL, &err) && same_song(&s, &s2));
            if (again) song_free(&s2);
            free(again);
            song_free(&s);
        } else {
            rejected++;
            CHECK(err != NULL);
        }
        free(buf);
    }
    CHECK(parsed > 0 && rejected > 0);
    printf("  fuzz: %d parsed, %d rejected, no crash\n", parsed, rejected);

    /* every possible truncation of a good file */
    for (size_t n = 0; n < size; n++) {
        Song s;
        const char *err = NULL;
        if (mtk_read(good, n, &s, NULL, &err)) { check_invariants(&s); song_free(&s); }
    }
    free(good);
}

static void test_files(void) {
    Song s = make_song();
    MtkMarks marks = {1, 0, 3840, {-1, -1, -1, -1, -1, -1, -1, -1, 480}, 0, {{0, ""}}, 0, 0};
    const char *err = NULL;
    const char *path = "build/test_mtk_tmp.mtk";
    CHECK(mtk_save(&s, &marks, path, &err));
    Song back;
    MtkMarks got;
    CHECK(mtk_load(path, &back, &got, &err) && same_song(&s, &back) && got.cue[8] == 480);
    song_free(&back);
    FILE *tmp = fopen("build/test_mtk_tmp.mtk.tmp", "rb");         /* the temporary copy is gone */
    CHECK(tmp == NULL);
    if (tmp) fclose(tmp);

    /* a failed save leaves the old file as it was */
    Song other;
    song_init(&other, 480);
    CHECK(!mtk_save(&other, NULL, "build/no/such/dir/x.mtk", &err) && err);
    CHECK(mtk_load(path, &back, NULL, &err) && same_song(&s, &back));
    song_free(&back);
    song_free(&other);
    CHECK(!mtk_load("build/does-not-exist.mtk", &back, NULL, &err) && err);

    /* mtk_open_any goes by what the file holds, not what it is called */
    int was_midi = -1;
    CHECK(mtk_open_any(path, &back, &got, &was_midi, &err) && was_midi == 0 && same_song(&s, &back) && got.present);
    song_free(&back);
    const char *midi = "build/test_mtk_tmp.mid";
    CHECK(smf_save(&s, midi, &err));
    CHECK(mtk_open_any(midi, &back, &got, &was_midi, &err) && was_midi == 1 && !got.present && got.cue[0] == -1);
    CHECK(back.ntracks >= 2 && back.tracks[0].parts[0].loop_len == 0);        /* what SMF holds: no loop, no mute */
    song_free(&back);
    const char *renamed = "build/test_mtk_renamed.mid";                       /* a song called .mid is still a song */
    CHECK(rename(path, renamed) == 0);
    CHECK(mtk_open_any(renamed, &back, NULL, &was_midi, &err) && was_midi == 0 && same_song(&s, &back));
    song_free(&back);
    remove(renamed);
    remove(midi);

    FILE *junk = fopen("build/test_mtk_junk.mtk", "wb");
    fputs("this is not a song", junk);
    fclose(junk);
    CHECK(!mtk_open_any("build/test_mtk_junk.mtk", &back, NULL, &was_midi, &err) && err);
    remove("build/test_mtk_junk.mtk");
    song_free(&s);
}

/* Named markers ride at the end of the MARK chunk: they round-trip, older files without them are fine, hostile ones are refused. */
static void test_markers(void) {
    Song s = make_song();
    MtkMarks marks;
    memset(&marks, 0, sizeof marks);
    marks.present = 1;
    marks.left = 0;
    marks.right = 1920;
    for (int i = 0; i < MTK_CUES; i++) marks.cue[i] = -1;
    marks.nmarkers = 3;
    marks.marker[0] = (Marker){0, "Intro"};
    marks.marker[1] = (Marker){1920, "Verse 1"};
    marks.marker[2].tick = 7680;
    memset(marks.marker[2].name, 'n', NAME_MAX_LEN - 1);                     /* as long as a name goes */
    size_t size;
    uint8_t *data = mtk_write(&s, &marks, &size);
    CHECK(data != NULL);
    Song back;
    MtkMarks got;
    const char *err = NULL;
    CHECK(mtk_read(data, size, &back, &got, &err));
    CHECK(got.nmarkers == 3 && got.marker[0].tick == 0 && strcmp(got.marker[0].name, "Intro") == 0);
    CHECK(got.marker[1].tick == 1920 && strcmp(got.marker[1].name, "Verse 1") == 0);
    CHECK(got.marker[2].tick == 7680 && strlen(got.marker[2].name) == NAME_MAX_LEN - 1);
    CHECK(got.right == 1920 && got.cue[0] == -1);                         /* the older fields are where they were */
    song_free(&back);
    free(data);

    /* the song start and end ride after the markers; a file that stops before them reads as 0 and 0; a negative one is refused */
    marks.song_start = 1920; marks.song_end = 9600;
    data = mtk_write(&s, &marks, &size);
    CHECK(mtk_read(data, size, &back, &got, &err) && got.song_start == 1920 && got.song_end == 9600 && got.nmarkers == 3);
    song_free(&back);
    memset(data + size - 8, 0xFF, 4);                                         /* the MARK chunk is the last in the file: its last 8 bytes are the start and the end */
    CHECK(!mtk_read(data, size, &back, &got, &err) && err);
    free(data);
    marks.song_start = marks.song_end = 0;

    /* none: nothing is appended beyond a count of zero, and an old file (no count at all) reads as no markers */
    marks.nmarkers = 0;
    data = mtk_write(&s, &marks, &size);
    CHECK(mtk_read(data, size, &back, &got, &err) && got.nmarkers == 0);
    song_free(&back);
    free(data);
    uint8_t old[8 + 36];
    memset(old, 0, sizeof old);
    Raw r;
    r.n = 0; raw_song(&r, 480); raw_chunk(&r, "MARK", old, sizeof old);
    size_t fsize;
    uint8_t *f = file_of((const char *)r.b, r.n, &fsize, 1);
    CHECK(mtk_read(f, fsize, &back, &got, &err) && got.present && got.nmarkers == 0);
    song_free(&back);
    free(f);

    /* hostile: too many, a tick out of range, a name that runs off the end, a count with nothing after it */
    uint8_t body[8 + 36 + 4 + 5 + 4];
    memset(body, 0, sizeof body);
    be32(body + 44, 65);                                                   /* 65 markers */
    r.n = 0; raw_song(&r, 480); raw_chunk(&r, "MARK", body, 48);
    CHECK(!raw_reads(&r, &back, &err));
    be32(body + 44, 1);                                                    /* one, but its bytes are missing */
    r.n = 0; raw_song(&r, 480); raw_chunk(&r, "MARK", body, 48);
    CHECK(!raw_reads(&r, &back, &err));
    be32(body + 48, 0xFFFFFFF0u); body[52] = 0;                            /* a negative tick */
    r.n = 0; raw_song(&r, 480); raw_chunk(&r, "MARK", body, 53);
    CHECK(!raw_reads(&r, &back, &err));
    be32(body + 48, 960); body[52] = 9;                                    /* a name longer than what follows */
    r.n = 0; raw_song(&r, 480); raw_chunk(&r, "MARK", body, 53);
    CHECK(!raw_reads(&r, &back, &err));
    body[52] = 0;                                                          /* an empty name is allowed */
    r.n = 0; raw_song(&r, 480); raw_chunk(&r, "MARK", body, 53);
    CHECK(raw_reads(&r, &back, &err));
    song_free(&back);
    song_free(&s);
}

static void test_duck_file(void) {
    Song s;
    song_init(&s, 480);
    song_add_track(&s, "Pad", 0);
    song_add_track(&s, "Kick", 9);
    s.tracks[0].duck = (DuckSettings){77, DUCK_TRACK, DUCK_GRID_16, 1, 0, DUCK_HARD, DUCK_REL_8, 0, 0};
    size_t size;
    uint8_t *data = mtk_write(&s, NULL, &size);
    Song back;
    const char *err = NULL;
    CHECK(data && reads(data, size, &back, &err) && memcmp(&back.tracks[0].duck, &s.tracks[0].duck, sizeof s.tracks[0].duck) == 0);
    song_free(&back);
    CHECK(back.ntracks == 0);

    /* where the duck sits in the file: amount, source, grid, track (two bytes), pitch, shape, release, cc, level */
    const uint8_t at[] = {77, DUCK_TRACK, DUCK_GRID_16, 0, 1, 0, DUCK_HARD, DUCK_REL_8, 0, 0};
    size_t found = 0;
    for (size_t i = 0; i + sizeof at <= size && !found; i++) if (memcmp(data + i, at, sizeof at) == 0) found = i;
    CHECK(found > 0);
    if (found) {
        uint8_t *bad = malloc(size);
        for (int field = 0; field < 7; field++) {                        /* each out of range in turn: refused, not clamped or trusted */
            static const int index[] = {0, 1, 2, 5, 6, 7, 9};
            static const int value[] = {101, 3, 3, 129, 4, 5, 128};
            memcpy(bad, data, size);
            bad[found + index[field]] = (uint8_t)value[field];
            CHECK(!reads(bad, size, &back, &err));
        }
        memcpy(bad, data, size);
        bad[found + 3] = 0x12; bad[found + 4] = 0x34;                    /* a source track that is not there: the duck is off, the rest stays */
        CHECK(reads(bad, size, &back, &err) && back.tracks[0].duck.source == DUCK_OFF && back.tracks[0].duck.amount == 77);
        song_free(&back);
        memcpy(bad, data, size);
        bad[found + 3] = 0; bad[found + 4] = 0;                          /* its own track as the source: off too */
        CHECK(reads(bad, size, &back, &err) && back.tracks[0].duck.source == DUCK_OFF);
        song_free(&back);
        free(bad);
    }
    free(data);

    /* a file from before ducks has none */
    Song old;
    song_init(&old, 480);
    song_add_track(&old, "Pad", 0);
    data = mtk_write(&old, NULL, &size);
    CHECK(data && reads(data, size, &back, &err) && back.tracks[0].duck.amount == 0 && back.tracks[0].duck.source == DUCK_OFF);
    song_free(&back);
    free(data);
    song_free(&old);
    song_free(&s);
}

/* Audio regions are saved by their file's name, which must stay inside the project: a file that says otherwise is refused, not followed. */
/* What a start trim cut off (the part's head: notes and events before its start) is saved with the song, and a head that is out of range is refused. */
static void test_head(void) {
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "T", 0);
    Part *p = track_add_part(t, 960, 1000, "p");
    part_add_note(p, (Note){10, 100, 60, 90, 0});
    part_add_head_note(p, (Note){-300, 100, 62, 80, 1});
    part_add_head_note(p, (Note){-50, 200, 64, 70, 2 | HEAD_SPLIT});
    part_add_head_event(p, (Event){-120, 3, {0xB0, 7, 99}});
    size_t size;
    uint8_t *data = mtk_write(&s, NULL, &size);
    Song back;
    const char *err = NULL;
    CHECK(data && reads(data, size, &back, &err) && same_song(&s, &back));
    CHECK(back.tracks[0].parts[0].nhead_notes == 2 && back.tracks[0].parts[0].head_notes[1].tick == -50 && (back.tracks[0].parts[0].head_notes[1].channel & HEAD_SPLIT));
    CHECK(back.tracks[0].parts[0].nhead_events == 1 && back.tracks[0].parts[0].head_events[0].tick == -120);
    song_free(&back);
    /* a head tick that is not before the start, or a channel out of range, is refused */
    size_t at = 0;
    const uint8_t first[8] = {0xFF, 0xFF, 0xFE, 0xD4, 0, 0, 0, 100};         /* -300 and 100, big-endian */
    for (size_t i = 0; i + sizeof first < size && !at; i++) if (memcmp(data + i, first, sizeof first) == 0) at = i;
    CHECK(at > 0);
    if (at) {
        uint8_t *copy = malloc(size);
        memcpy(copy, data, size);
        memset(copy + at, 0, 4);                                              /* tick 0: not before the start */
        CHECK(!reads(copy, size, &back, &err));
        memcpy(copy, data, size);
        copy[at + 10] = 0x40;                                                 /* a channel byte with a bit that is neither a channel nor the flag */
        CHECK(!reads(copy, size, &back, &err));
        free(copy);
    }
    free(data);
    song_free(&s);
}

/* Automation lanes are saved with the track; a point out of range, a lane of the wrong size or one with too many points is refused. */
static void test_automation_file(void) {
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "A", 0);
    t->audio = 1;
    track_auto_set(t, AUTO_VOLUME, 0, 0);
    track_auto_set(t, AUTO_VOLUME, 960, -130);
    track_auto_set(t, AUTO_VOLUME, 2000, -600);
    track_auto_set(t, AUTO_PAN, 480, -100);
    track_auto_set(t, AUTO_PAN, 1440, 100);
    size_t size;
    uint8_t *data = mtk_write(&s, NULL, &size);
    Song back;
    const char *err = NULL;
    CHECK(data && reads(data, size, &back, &err) && same_song(&s, &back) && back.tracks[0].nautom[AUTO_VOLUME] == 3 && back.tracks[0].nautom[AUTO_PAN] == 2);
    song_free(&back);
    size_t at = 0;                                                                                          /* the volume lane: (960, -130) is "000003C0 FFFFFF7E" */
    const uint8_t pt[8] = {0, 0, 0x03, 0xC0, 0xFF, 0xFF, 0xFF, 0x7E};
    for (size_t i = 0; i + 8 < size && !at; i++) if (memcmp(data + i, pt, 8) == 0) at = i;
    CHECK(at > 0);
    if (at) {
        uint8_t *copy = malloc(size);
        memcpy(copy, data, size);
        copy[at + 4] = 0; copy[at + 5] = 0; copy[at + 6] = 0x10; copy[at + 7] = 0;                          /* a value of 4096: out of range */
        CHECK(!reads(copy, size, &back, &err));
        memcpy(copy, data, size);
        copy[at] = 0x80;                                                                                    /* a negative tick */
        CHECK(!reads(copy, size, &back, &err));
        free(copy);
    }
    free(data);
    song_free(&s);
}

/* A track with no input and no output (PORT_NONE) keeps it. */
static void test_no_port(void) {
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "Mute", 3);
    snprintf(t->port, sizeof t->port, "%s", PORT_NONE);
    snprintf(t->input, sizeof t->input, "%s", PORT_NONE);
    size_t size;
    uint8_t *data = mtk_write(&s, NULL, &size);
    Song back;
    const char *err = NULL;
    CHECK(data && reads(data, size, &back, &err) && strcmp(back.tracks[0].port, PORT_NONE) == 0 && strcmp(back.tracks[0].input, PORT_NONE) == 0);
    song_free(&back);
    free(data);
    song_free(&s);
}

static void test_audio_file(void) {
    Song s;
    song_init(&s, 480);
    Track *t = song_add_track(&s, "Audio", 0);
    t->audio = 1; t->volume = -600; t->pan = -100; t->auto_mode = AUTO_LATCH; t->audio_mono = 1; t->auto_smooth = 1; t->audio_delay_ms = -120; t->duck_threshold = 31;
    Part *p = track_add_part(t, 0, 480, "x");
    snprintf(p->file, sizeof p->file, "Audio/take-001.wav");
    p->file_offset_us = 5000000000LL;
    p->gain = -75;
    p->fade_in_us = 250000; p->fade_out_us = 100000; p->fade_in_curve = FADE_SLOW; p->fade_out_curve = FADE_SCURVE;
    size_t size;
    uint8_t *data = mtk_write(&s, NULL, &size);
    Song back;
    const char *err = NULL;
    CHECK(data && reads(data, size, &back, &err) && same_song(&s, &back) && back.tracks[0].volume == -600 && back.tracks[0].pan == -100 && back.tracks[0].parts[0].gain == -75 && back.tracks[0].auto_mode == AUTO_LATCH && back.tracks[0].audio_mono == 1 && back.tracks[0].audio_invert == 0 && back.tracks[0].auto_smooth == 1 && back.tracks[0].audio_delay_ms == -120 && back.tracks[0].duck_threshold == 31);
    CHECK(back.tracks[0].parts[0].fade_in_us == 250000 && back.tracks[0].parts[0].fade_out_us == 100000 && back.tracks[0].parts[0].fade_in_curve == FADE_SLOW && back.tracks[0].parts[0].fade_out_curve == FADE_SCURVE);
    song_free(&back);
    size_t at = 0, len = strlen(p->file);
    for (size_t i = 0; i + len < size && !at; i++) if (memcmp(data + i, p->file, len) == 0) at = i;
    CHECK(at > 0);
    if (at) {                                                                                              /* a gain out of range is refused */
        uint8_t *copy = malloc(size);
        memcpy(copy, data, size);
        copy[at + len + 8] = 0; copy[at + len + 9] = 0; copy[at + len + 10] = 0x10; copy[at + len + 11] = 0;       /* 4096 tenths: +409 dB */
        CHECK(!reads(copy, size, &back, &err));
        memcpy(copy, data, size);
        copy[at + len + 12] = 0xFF;                                                                        /* a negative fade in */
        CHECK(!reads(copy, size, &back, &err));
        memcpy(copy, data, size);
        copy[at + len + 16] = 0x7F;                                                                        /* a fade out longer than ten minutes */
        CHECK(!reads(copy, size, &back, &err));
        memcpy(copy, data, size);
        copy[at + len + 20] = 5;                                                                           /* a curve that is not there */
        CHECK(!reads(copy, size, &back, &err));
        free(copy);
    }
    if (at) {
        static const char *const bad[] = {"../../../etcpasswd", "/Users/a/take-0001", "Audio\\take-001.wav", "Audio/../take-01.w", "..", "Audio/take:001.wa"};
        for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
            uint8_t *copy = malloc(size);
            memcpy(copy, data, size);
            size_t n = strlen(bad[i]) < len ? strlen(bad[i]) : len;
            memset(copy + at, 'a', len);
            memcpy(copy + at, bad[i], n);
            if (strlen(bad[i]) < len) copy[at - 1] = (uint8_t)strlen(bad[i]);                              /* (the length byte before it) */
            CHECK(!reads(copy, size, &back, &err));
            free(copy);
        }
        uint8_t *copy = malloc(size);                                                                      /* a dotted name that is not a ".." segment is fine */
        memcpy(copy, data, size);
        memcpy(copy + at, "Audio/a..b/take.wa", len);
        CHECK(reads(copy, size, &back, &err) && strcmp(back.tracks[0].parts[0].file, "Audio/a..b/take.wa") == 0);
        song_free(&back);
        free(copy);
        copy = malloc(size);                                                                               /* a length byte that runs off the chunk */
        memcpy(copy, data, size);
        copy[at - 1] = 200;
        CHECK(!reads(copy, size, &back, &err));
        free(copy);
    }
    free(data);
    song_free(&s);

    /* a track chunk from before audio has no audio fields: an ordinary track */
    Song plain;
    song_init(&plain, 480);
    song_add_track(&plain, "t", 0);
    data = mtk_write(&plain, NULL, &size);
    CHECK(data && reads(data, size, &back, &err) && !back.tracks[0].audio && back.tracks[0].volume == 0 && back.tracks[0].pan == 0);
    song_free(&back);
    free(data);
    song_free(&plain);
}

static void test_swing_file(void) {
    Song s;
    song_init(&s, 480);
    song_add_track(&s, "Pad", 0);
    s.tracks[0].duck = (DuckSettings){77, DUCK_TRACK, DUCK_GRID_16, 1, 0, DUCK_HARD, DUCK_REL_8, 0, 0};       /* (a marker to find the end of the track's info) */
    s.tracks[0].swing = 62;
    s.tracks[0].swing_grid = SWING_32;
    size_t size;
    uint8_t *data = mtk_write(&s, NULL, &size);
    Song back;
    const char *err = NULL;
    CHECK(data && reads(data, size, &back, &err) && back.tracks[0].swing == 62 && back.tracks[0].swing_grid == SWING_32);
    song_free(&back);
    const uint8_t at[] = {77, DUCK_TRACK, DUCK_GRID_16, 0, 1, 0, DUCK_HARD, DUCK_REL_8, 0, 0};
    size_t found = 0;
    for (size_t i = 0; i + sizeof at < size && !found; i++) if (memcmp(data + i, at, sizeof at) == 0) found = i;
    CHECK(found > 0 && data[found + sizeof at] == SWING_32);                 /* the grid is the byte after the duck */
    if (found) {
        data[found + sizeof at] = SWING_GRIDS;                               /* out of range: refused */
        CHECK(!reads(data, size, &back, &err));
    }
    free(data);
    song_free(&s);

    /* a file from before live swing: a swing above straight swings sixteenths, 50 or none does not swing */
    uint8_t song_body[8], tinf[16], trak[64], tail[200];
    be32(song_body, 480);
    be32(song_body + 4, 0);
    tinf[0] = 2; tinf[1] = 0; tinf[2] = 1; tinf[3] = 'k'; tinf[4] = 0; tinf[5] = 66; tinf[6] = 0; tinf[7] = 0;       /* "k", no output, swing 66, no delay */
    size_t n = chunk(tail, "SONG", song_body, 8), tn = chunk(trak, "TINF", tinf, 8);
    n += chunk(tail + n, "TRAK", trak, tn);
    uint8_t *f = file_of((const char *)tail, n, &size, 1);
    CHECK(reads(f, size, &back, &err) && back.tracks[0].swing == 66 && back.tracks[0].swing_grid == SWING_16);
    song_free(&back);
    free(f);
    tinf[5] = 50;
    tn = chunk(trak, "TINF", tinf, 8);
    n = chunk(tail, "SONG", song_body, 8);
    n += chunk(tail + n, "TRAK", trak, tn);
    f = file_of((const char *)tail, n, &size, 1);
    CHECK(reads(f, size, &back, &err) && back.tracks[0].swing == 50 && back.tracks[0].swing_grid == SWING_OFF);
    song_free(&back);
    free(f);
}

int main(void) {
    test_audio_file();
    test_no_port();
    test_automation_file();
    test_head();
    test_swing_file();
    test_duck_file();
    test_roundtrip();
    test_names();
    test_forward_compatibility();
    test_tempo_map_invariant();
    test_rejects_bad_values();
    test_caps();
    test_fuzz();
    test_files();
    test_markers();
    return finish();
}
