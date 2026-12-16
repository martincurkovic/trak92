#include "mtk.h"
#include "arrangement.h"
#include "swing.h"                                      /* SWING_MIN, SWING_MAX */

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "bars.h"
#include "drummap.h"
#include "fileio.h"
#include "playparams.h"
#include "smf.h"

/* Ticks are kept well below INT_MAX so arithmetic on them cannot overflow (the same bound as the SMF reader). */
#define TICK_LIMIT (INT_MAX / 4)
#define MAX_PPQN 32767                       /* what an SMF header can say, so Export always works */

#define NOTE_BYTES 11
#define EVENT_BYTES 8
#define TEMPO_BYTES 12

/* -- writing --------------------------------------------------------------- */

typedef struct { uint8_t *p; size_t n, cap; int bad; } Buf;

static void put(Buf *b, const void *src, size_t n) {
    if (b->bad) return;
    if (b->n + n > b->cap) {
        size_t cap = b->cap ? b->cap : 1024;
        while (cap < b->n + n) cap *= 2;
        uint8_t *p = realloc(b->p, cap);
        if (!p) { b->bad = 1; return; }
        b->p = p;
        b->cap = cap;
    }
    memcpy(b->p + b->n, src, n);
    b->n += n;
}

static void put8(Buf *b, int v) { uint8_t x = (uint8_t)v; put(b, &x, 1); }
static void put16(Buf *b, uint32_t v) { put8(b, (int)(v >> 8)); put8(b, (int)(v & 0xFF)); }
static void put32(Buf *b, uint32_t v) { put16(b, v >> 16); put16(b, v & 0xFFFF); }
static void put_i32(Buf *b, int v) { put32(b, (uint32_t)v); }
static void put_f64(Buf *b, double v) {
    uint64_t bits;
    memcpy(&bits, &v, sizeof bits);
    put32(b, (uint32_t)(bits >> 32));
    put32(b, (uint32_t)(bits & 0xFFFFFFFFu));
}

static void put_string(Buf *b, const char *s) {
    size_t n = strnlen(s, NAME_MAX_LEN - 1);
    put8(b, (int)n);
    put(b, s, n);
}

/* A chunk is its tag and a length filled in once the body is written; it returns where that length sits. */
static size_t begin(Buf *b, const char *tag) {
    put(b, tag, 4);
    size_t at = b->n;
    put32(b, 0);
    return at;
}

static void end(Buf *b, size_t at) {
    if (b->bad) return;
    uint32_t len = (uint32_t)(b->n - at - 4);
    b->p[at] = (uint8_t)(len >> 24);
    b->p[at + 1] = (uint8_t)(len >> 16);
    b->p[at + 2] = (uint8_t)(len >> 8);
    b->p[at + 3] = (uint8_t)len;
}

static void write_play(Buf *b, const char *tag, const PlayParams *p) {
    if (playparams_neutral(p)) return;
    size_t at = begin(b, tag);
    put_i32(b, p->transpose);
    put_i32(b, p->velocity);
    put_i32(b, p->compression);
    put_i32(b, p->length);
    put_i32(b, p->delay);
    put_i32(b, p->bank);
    put_i32(b, p->program);
    put_i32(b, p->volume);
    put_i32(b, p->pan);
    end(b, at);
}

static void write_filter(Buf *b, const PartFilter *f) {
    if (part_filter_neutral(f)) return;
    size_t at = begin(b, "PFLT");
    put8(b, f->kinds);
    for (int i = 0; i < 4; i++) put8(b, f->ctl[i]);
    end(b, at);
}

static void write_part(Buf *b, const Part *p) {
    size_t part = begin(b, "PART");
    size_t at = begin(b, "PINF");
    put_i32(b, p->start);
    put_i32(b, p->length);
    put_i32(b, p->loop_len);
    put8(b, p->mute ? 1 : 0);
    put_string(b, p->name);
    end(b, at);
    if (p->file[0]) {                                              /* an audio region: its file (by name, relative to the project) and where in it it begins */
        at = begin(b, "PAUD");
        size_t n = strnlen(p->file, AUDIO_FILE_MAX - 1);
        put8(b, (int)n);
        put(b, p->file, n);
        uint64_t us = p->file_offset_us < 0 ? 0 : (uint64_t)p->file_offset_us;
        put32(b, (uint32_t)(us >> 32));
        put32(b, (uint32_t)(us & 0xFFFFFFFFu));
        put_i32(b, p->gain);                                       /* (appended: the clip's own gain) */
        put_i32(b, p->fade_in_us < 0 ? 0 : p->fade_in_us > FADE_MAX_US ? FADE_MAX_US : p->fade_in_us);          /* (appended after it: the fades and their curves) */
        put_i32(b, p->fade_out_us < 0 ? 0 : p->fade_out_us > FADE_MAX_US ? FADE_MAX_US : p->fade_out_us);
        put8(b, p->fade_in_curve < 0 || p->fade_in_curve >= FADE_CURVES ? 0 : p->fade_in_curve);
        put8(b, p->fade_out_curve < 0 || p->fade_out_curve >= FADE_CURVES ? 0 : p->fade_out_curve);
        end(b, at);
    }
    write_play(b, "PPLY", &p->play);
    write_filter(b, &p->filter);
    if (p->nnotes) {
        at = begin(b, "NOTE");
        for (int i = 0; i < p->nnotes; i++) {
            const Note *n = &p->notes[i];
            put_i32(b, n->tick);
            put_i32(b, n->length);
            put8(b, n->pitch);
            put8(b, n->velocity);
            put8(b, n->channel);
        }
        end(b, at);
    }
    if (p->nevents) {
        at = begin(b, "EVNT");
        for (int i = 0; i < p->nevents; i++) {
            const Event *e = &p->events[i];
            put_i32(b, e->tick);
            put8(b, e->len);
            put(b, e->b, 3);
        }
        end(b, at);
    }
    if (p->nhead_notes) {                                          /* what a start trim cut off, kept so that dragging the start back brings it again (ticks before the start: negative) */
        at = begin(b, "PHDN");
        for (int i = 0; i < p->nhead_notes; i++) {
            const Note *n = &p->head_notes[i];
            put_i32(b, n->tick);
            put_i32(b, n->length);
            put8(b, n->pitch);
            put8(b, n->velocity);
            put8(b, n->channel);
        }
        end(b, at);
    }
    if (p->nhead_events) {
        at = begin(b, "PHDE");
        for (int i = 0; i < p->nhead_events; i++) {
            const Event *e = &p->head_events[i];
            put_i32(b, e->tick);
            put8(b, e->len);
            put(b, e->b, 3);
        }
        end(b, at);
    }
    end(b, part);
}

uint8_t *mtk_write(const Song *song, const MtkMarks *marks, size_t *size) {
    Buf b = {0};
    put(&b, "MTKF", 4);
    put16(&b, MTK_VERSION);
    put16(&b, 0);

    size_t at = begin(&b, "SONG");
    put32(&b, (uint32_t)song->ppqn);
    end(&b, at);

    at = begin(&b, "TEMP");
    for (int i = 0; i < song->ntempos; i++) {
        put_i32(&b, song->tempos[i].tick);
        put_f64(&b, song->tempos[i].bpm);
    }
    end(&b, at);
    int any_ramp = 0;
    for (int i = 0; i + 1 < song->ntempos; i++) if (song->tempos[i].ramp) any_ramp = 1;
    if (any_ramp) {                                              /* appended chunk: one byte a tempo, 1 where the change glides to the next */
        at = begin(&b, "TRMP");
        for (int i = 0; i < song->ntempos; i++) put8(&b, i + 1 < song->ntempos && song->tempos[i].ramp ? 1 : 0);
        end(&b, at);
    }

    if (song->nsigs > 0) {
        at = begin(&b, "SIGN");
        for (int i = 0; i < song->nsigs; i++) {
            put_i32(&b, song->sigs[i].bar);
            put8(&b, song->sigs[i].num);
            put8(&b, song->sigs[i].den);
        }
        end(&b, at);
    }

    if (song->drum_map.n > 0) {
        at = begin(&b, "DRUM");
        for (int i = 0; i < song->drum_map.n; i++) {
            const DrumSound *d = &song->drum_map.sound[i];
            put8(&b, d->in);
            put8(&b, d->out);
            put8(&b, d->channel);
            put_string(&b, d->name);
        }
        end(&b, at);
    }

    for (int t = 0; t < song->ntracks; t++) {
        const Track *track = &song->tracks[t];
        size_t trak = begin(&b, "TRAK");
        at = begin(&b, "TINF");
        put8(&b, track->channel);
        put8(&b, (track->mute ? 1 : 0) | (track->solo ? 2 : 0) | (track->drum ? 4 : 0));
        put_string(&b, track->name);
        put_string(&b, track->port);                             /* appended: the output it plays to (empty: the default) */
        put8(&b, track->swing >= SWING_MIN && track->swing <= SWING_MAX ? track->swing : 0);   /* appended: its own swing (0: the Quantize menu's) */
        put16(&b, (uint32_t)(uint16_t)(int16_t)(track->latency_ms < -500 ? -500 : track->latency_ms > 500 ? 500 : track->latency_ms));   /* appended: its output's delay (signed: older files only had 0-500) */
        put_string(&b, track->input);                            /* appended: the input it records from (empty: the default) */
        put8(&b, (uint32_t)(track->depth < 0 ? 0 : track->depth > 32 ? 32 : track->depth));   /* appended: how deep in folders it is... */
        put8(&b, (track->folder ? 1 : 0) | (track->collapsed ? 2 : 0));                     /* ...and whether it is a folder, and a closed one */
        {                                                         /* appended: the duck, which is saved as the settings only (see duck.h) */
            const DuckSettings *d = &track->duck;
            put8(&b, (uint32_t)(d->amount < 0 ? 0 : d->amount > 100 ? 100 : d->amount));
            put8(&b, (uint32_t)(d->source < DUCK_OFF || d->source > DUCK_TRACK ? DUCK_OFF : d->source));
            put8(&b, (uint32_t)(d->grid < 0 || d->grid >= DUCK_GRIDS ? 0 : d->grid));
            put16(&b, (uint32_t)(d->track < 0 || d->track > 65535 ? 0 : d->track));
            put8(&b, (uint32_t)(d->pitch < 0 || d->pitch > 128 ? 0 : d->pitch));
            put8(&b, (uint32_t)(d->shape < 0 || d->shape >= DUCK_SHAPES ? 0 : d->shape));
            put8(&b, (uint32_t)(d->release < 0 || d->release >= DUCK_RELEASES ? 0 : d->release));
            put8(&b, d->cc11 ? 1 : 0);
            put8(&b, (uint32_t)(d->base < 0 || d->base > 127 ? 0 : d->base));
        }
        put8(&b, (uint32_t)(track->swing_grid < 0 || track->swing_grid >= SWING_GRIDS ? 0 : track->swing_grid));      /* appended: the steps its swing pushes (0: none) */
        put8(&b, (track->audio ? 1 : 0) | (track->audio_mono ? 2 : 0) | (track->audio_invert ? 4 : 0) | ((track->auto_mode > 0 && track->auto_mode < AUTO_MODES ? track->auto_mode : 0) << 3) | (track->auto_smooth ? 32 : 0));                          /* appended: an audio track, and its settings */
        put16(&b, (uint32_t)(int16_t)(track->volume < -600 ? -600 : track->volume > 60 ? 60 : track->volume));
        put8(&b, (uint32_t)((track->pan < -100 ? -100 : track->pan > 100 ? 100 : track->pan) + 100));
        put8(&b, (uint32_t)(track->monitor < 0 || track->monitor > 2 ? 0 : track->monitor));
        put8(&b, (uint32_t)(track->audio_in < 0 || track->audio_in > 255 ? 0 : track->audio_in));
        put8(&b, (uint32_t)(track->audio_out < 0 || track->audio_out > 255 ? 0 : track->audio_out));
        put16(&b, (uint32_t)(int16_t)(track->audio_delay_ms < -500 ? -500 : track->audio_delay_ms > 500 ? 500 : track->audio_delay_ms));      /* appended: an audio track's delay, in milliseconds */
        put8(&b, (uint32_t)(track->duck_threshold < 0 || track->duck_threshold > 60 ? 0 : track->duck_threshold));                          /* appended: the threshold of a duck that follows an audio track (dB below full scale; 0: the usual) */
        end(&b, at);
        write_play(&b, "TPLY", &track->play);
        for (int k = 0; k < AUTO_PARAMS; k++) {                                    /* appended: the automation of an audio track's volume and pan (points of tick and value) */
            if (!track->nautom[k]) continue;
            at = begin(&b, k == AUTO_VOLUME ? "TAUV" : "TAUP");
            for (int i = 0; i < track->nautom[k]; i++) { put_i32(&b, track->autom[k][i].tick); put_i32(&b, track->autom[k][i].value); }
            end(&b, at);
        }
        for (int p = 0; p < track->nparts; p++) write_part(&b, &track->parts[p]);
        end(&b, trak);
    }

    if (marks && marks->present) {
        at = begin(&b, "MARK");
        put_i32(&b, marks->left);
        put_i32(&b, marks->right);
        for (int i = 0; i < MTK_CUES; i++) put_i32(&b, marks->cue[i]);
        int nm = marks->nmarkers < 0 ? 0 : marks->nmarkers > MARKER_MAX ? MARKER_MAX : marks->nmarkers;
        put32(&b, (uint32_t)nm);                                 /* appended: the named markers */
        for (int i = 0; i < nm; i++) { put_i32(&b, marks->marker[i].tick); put_string(&b, marks->marker[i].name); }
        put_i32(&b, marks->song_start < 0 ? 0 : marks->song_start);       /* appended: the song start and end markers */
        put_i32(&b, marks->song_end < 0 ? 0 : marks->song_end);
        end(&b, at);
    }
    if (b.bad) { free(b.p); return NULL; }
    *size = b.n;
    return b.p;
}

/* -- reading --------------------------------------------------------------- */

typedef struct { const uint8_t *p; size_t n; } Span;

static uint32_t rd32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static int rd_i32(const uint8_t *p) { return (int)rd32(p); }

#define FAIL(msg) do { *err = (msg); return 0; } while (0)

/* The next chunk of `in`: 1 and the span advanced, 0 at the end (*ok stays 1) or on a malformed chunk (*ok = 0). */
static int next_chunk(Span *in, char tag[4], Span *body, int *ok, const char **err) {
    if (in->n == 0) return 0;
    if (in->n < 8) { *ok = 0; *err = "truncated chunk"; return 0; }
    uint32_t len = rd32(in->p + 4);
    if (len > in->n - 8) { *ok = 0; *err = "chunk runs past the end of the file"; return 0; }
    memcpy(tag, in->p, 4);
    body->p = in->p + 8;
    body->n = len;
    in->p += 8 + (size_t)len;
    in->n -= 8 + (size_t)len;
    return 1;
}

static int is(const char *tag, const char *want) { return memcmp(tag, want, 4) == 0; }

/* A length-prefixed name at body[*pos]; the file may hold a longer one than the model does. */
static int read_name(const Span *body, size_t *pos, char out[NAME_MAX_LEN]) {
    out[0] = 0;
    if (*pos >= body->n) return 1;                  /* an older writer left it out: no name */
    size_t len = body->p[(*pos)++];
    if (len > body->n - *pos) return 0;
    size_t keep = len < NAME_MAX_LEN - 1 ? len : NAME_MAX_LEN - 1;
    memcpy(out, body->p + *pos, keep);
    out[keep] = 0;
    *pos += len;
    return 1;
}

static int in_ticks(int v) { return v >= 0 && v <= TICK_LIMIT; }

/* A file name inside the project: relative, no ".." and no control characters, so a song cannot point outside its own folder. */
static int audio_name_ok(const char *s) {
    if (!s[0] || s[0] == '/' || s[0] == '\\') return 0;
    for (const char *p = s; *p; p++) {
        if ((unsigned char)*p < 32 || *p == '\\' || *p == ':') return 0;
        if (p[0] == '.' && p[1] == '.' && (p == s || p[-1] == '/') && (p[2] == '/' || p[2] == 0)) return 0;
    }
    return 1;
}

/* Play parameters: each number in the range the program allows. A shorter list (an older file) leaves the rest off. */
static int read_play(Span body, int ppqn, PlayParams *out, const char **err) {
    int v[PP_COUNT] = {0};
    for (int i = 0; i < PP_COUNT && body.n >= (size_t)(4 * (i + 1)); i++) {
        v[i] = rd_i32(body.p + 4 * i);
        if (!playparam_stored_ok(i, v[i], ppqn)) FAIL("a play parameter is out of range");
    }
    *out = (PlayParams){v[PP_TRANSPOSE], v[PP_VELOCITY], v[PP_COMPRESSION], v[PP_LENGTH], v[PP_DELAY],
                        v[PP_BANK], v[PP_PROGRAM], v[PP_VOLUME], v[PP_PAN]};
    return 1;
}

static int read_part(Span in, Track *track, int ppqn, int *parts_left, const char **err) {
    if (*parts_left <= 0) FAIL("too many parts");
    (*parts_left)--;
    Part *part = track_add_part(track, 0, 0, "");
    if (!part) FAIL("out of memory");
    char tag[4];
    Span body;
    int ok = 1;
    while (next_chunk(&in, tag, &body, &ok, err)) {
        if (is(tag, "PINF")) {
            if (body.n < 12) FAIL("truncated part");
            part->start = rd_i32(body.p);
            part->length = rd_i32(body.p + 4);
            part->loop_len = rd_i32(body.p + 8);
            if (!in_ticks(part->start) || !in_ticks(part->length) || !in_ticks(part->loop_len)) FAIL("a part is out of range");
            size_t pos = 12;
            part->mute = 0;
            if (pos < body.n) part->mute = body.p[pos++] & 1;
            if (!read_name(&body, &pos, part->name)) FAIL("truncated part name");
        } else if (is(tag, "PAUD")) {
            if (body.n < 1) FAIL("truncated audio region");
            size_t len = body.p[0];
            if (len == 0 || len >= AUDIO_FILE_MAX || len + 9 > body.n) FAIL("an audio region's file name is out of range");
            char name[AUDIO_FILE_MAX];
            memcpy(name, body.p + 1, len);
            name[len] = 0;
            if (!audio_name_ok(name)) FAIL("an audio region's file name is not allowed");
            uint64_t us = ((uint64_t)rd32(body.p + 1 + len) << 32) | rd32(body.p + 5 + len);
            if (us > (uint64_t)1 << 50) FAIL("an audio region's position in its file is out of range");
            memcpy(part->file, name, len + 1);
            part->file_offset_us = (int64_t)us;
            part->gain = 0;
            if (body.n >= len + 13) {
                int g = rd_i32(body.p + 9 + len);
                if (g < CLIP_GAIN_MIN || g > CLIP_GAIN_MAX) FAIL("an audio region's gain is out of range");
                part->gain = g;
            }
            part->fade_in_us = part->fade_out_us = part->fade_in_curve = part->fade_out_curve = 0;
            if (body.n >= len + 22) {                                          /* appended after the gain: the fades */
                int fi = rd_i32(body.p + 13 + len), fo = rd_i32(body.p + 17 + len);
                if (fi < 0 || fi > FADE_MAX_US || fo < 0 || fo > FADE_MAX_US || body.p[21 + len] >= FADE_CURVES || (body.n >= len + 23 && body.p[22 + len] >= FADE_CURVES)) FAIL("an audio region's fade is out of range");
                part->fade_in_us = fi;
                part->fade_out_us = fo;
                part->fade_in_curve = body.p[21 + len];
                part->fade_out_curve = body.n >= len + 23 ? body.p[22 + len] : 0;
            }
        } else if (is(tag, "PFLT")) {
            if (body.n < 1) FAIL("truncated part filter");
            PartFilter f = {0};
            f.kinds = body.p[0];
            for (int i = 0; i < 4 && (size_t)(i + 2) <= body.n; i++) f.ctl[i] = body.p[1 + i];
            if (f.kinds & ~PF_ALL) FAIL("a part filter is out of range");
            for (int i = 0; i < 4; i++) if (f.ctl[i] > 128) FAIL("a part filter is out of range");
            part->filter = f;
        } else if (is(tag, "PPLY")) {
            if (!read_play(body, ppqn, &part->play, err)) return 0;
        } else if (is(tag, "NOTE")) {
            if (body.n % NOTE_BYTES) FAIL("a note list is the wrong size");
            for (size_t i = 0; i < body.n; i += NOTE_BYTES) {
                const uint8_t *r = body.p + i;
                Note n = {rd_i32(r), rd_i32(r + 4), r[8], r[9], r[10]};
                if (!in_ticks(n.tick) || n.length < 1 || n.length > TICK_LIMIT) FAIL("a note is out of range");
                if (n.pitch > 127 || n.velocity > 127 || n.channel > 15) FAIL("a note is out of range");
                if (!part_add_note(part, n)) FAIL("out of memory");
            }
        } else if (is(tag, "EVNT")) {
            if (body.n % EVENT_BYTES) FAIL("an event list is the wrong size");
            for (size_t i = 0; i < body.n; i += EVENT_BYTES) {
                const uint8_t *r = body.p + i;
                Event e = {rd_i32(r), r[4], {r[5], r[6], r[7]}};
                if (!in_ticks(e.tick) || (e.len != 2 && e.len != 3)) FAIL("an event is out of range");
                if (e.b[0] < 0x80 || e.b[0] > 0xEF || e.b[1] > 127 || e.b[2] > 127) FAIL("an event is out of range");
                if (!part_add_event(part, e)) FAIL("out of memory");
            }
        } else if (is(tag, "PHDN")) {
            if (body.n % NOTE_BYTES) FAIL("a head note list is the wrong size");
            for (size_t i = 0; i < body.n; i += NOTE_BYTES) {
                const uint8_t *r = body.p + i;
                Note n = {rd_i32(r), rd_i32(r + 4), r[8], r[9], r[10]};
                if (n.tick >= 0 || n.tick < -TICK_LIMIT || n.length < 1 || n.length > TICK_LIMIT) FAIL("a note is out of range");
                if (n.pitch > 127 || n.velocity > 127 || (n.channel & ~(0x0F | HEAD_SPLIT))) FAIL("a note is out of range");
                if (!part_add_head_note(part, n)) FAIL("out of memory");
            }
        } else if (is(tag, "PHDE")) {
            if (body.n % EVENT_BYTES) FAIL("a head event list is the wrong size");
            for (size_t i = 0; i < body.n; i += EVENT_BYTES) {
                const uint8_t *r = body.p + i;
                Event e = {rd_i32(r), r[4], {r[5], r[6], r[7]}};
                if (e.tick >= 0 || e.tick < -TICK_LIMIT || (e.len != 2 && e.len != 3)) FAIL("an event is out of range");
                if (e.b[0] < 0x80 || e.b[0] > 0xEF || e.b[1] > 127 || e.b[2] > 127) FAIL("an event is out of range");
                if (!part_add_head_event(part, e)) FAIL("out of memory");
            }
        }                                                  /* anything else: from a newer program, skipped */
    }
    if (!ok) return 0;
    return 1;
}

static int read_track(Span in, Song *song, int *parts_left, const char **err) {
    if (song->ntracks >= MTK_MAX_TRACKS) FAIL("too many tracks");
    Track *track = song_add_track(song, "", 0);
    if (!track) FAIL("out of memory");
    char tag[4];
    Span body;
    int ok = 1;
    while (next_chunk(&in, tag, &body, &ok, err)) {
        if (is(tag, "TINF")) {
            if (body.n < 2) FAIL("truncated track");
            if (body.p[0] > 15) FAIL("a track's channel is out of range");
            track->channel = body.p[0];
            track->mute = body.p[1] & 1;
            track->solo = (body.p[1] >> 1) & 1;
            track->drum = (body.p[1] >> 2) & 1;
            size_t pos = 2;
            if (!read_name(&body, &pos, track->name)) FAIL("truncated track name");
            if (pos < body.n && !read_name(&body, &pos, track->port)) FAIL("truncated track output");
            for (char *c = track->port; *c; c++) if ((unsigned char)*c < 32) *c = ' ';
            if (pos < body.n) {
                int sw = body.p[pos++];
                if (sw != 0 && (sw < SWING_MIN || sw > SWING_MAX)) FAIL("a track's swing is out of range");
                track->swing = sw;
            }
            if (pos + 2 <= body.n) {
                int ms = (int16_t)((body.p[pos] << 8) | body.p[pos + 1]);
                pos += 2;
                if (ms > 500 || ms < -500) FAIL("a track's output delay is out of range");
                track->latency_ms = ms;
            }
            if (pos < body.n && !read_name(&body, &pos, track->input)) FAIL("truncated track input");
            for (char *c = track->input; *c; c++) if ((unsigned char)*c < 32) *c = ' ';
            if (pos + 2 <= body.n) {
                track->depth = body.p[pos] > 32 ? 32 : body.p[pos];
                track->folder = body.p[pos + 1] & 1;
                track->collapsed = (body.p[pos + 1] >> 1) & 1;
                pos += 2;
            }
            if (pos + 10 <= body.n) {
                DuckSettings *d = &track->duck;
                d->amount = body.p[pos];
                d->source = body.p[pos + 1];
                d->grid = body.p[pos + 2];
                d->track = (body.p[pos + 3] << 8) | body.p[pos + 4];
                d->pitch = body.p[pos + 5];
                d->shape = body.p[pos + 6];
                d->release = body.p[pos + 7];
                d->cc11 = body.p[pos + 8] & 1;
                d->base = body.p[pos + 9];
                if (d->amount > 100 || d->source > DUCK_TRACK || d->grid >= DUCK_GRIDS || d->pitch > 128 || d->shape >= DUCK_SHAPES || d->release >= DUCK_RELEASES || d->base > 127)
                    FAIL("a track's duck is out of range");
                pos += 10;
            }
            int has_grid = pos < body.n;
            if (has_grid) {
                if (body.p[pos] >= SWING_GRIDS) FAIL("a track's swing grid is out of range");
                track->swing_grid = body.p[pos++];
            } else if (track->swing > SWING_MIN) track->swing_grid = SWING_16;       /* a file from before live swing: the swing it had applies to sixteenths */
            if (has_grid && pos + 7 <= body.n) {                                     /* an audio track's settings */
                track->audio = body.p[pos] & 1;
                track->audio_mono = (body.p[pos] >> 1) & 1;
                track->audio_invert = (body.p[pos] >> 2) & 1;
                track->auto_mode = (body.p[pos] >> 3) & 3;
                track->auto_smooth = (body.p[pos] >> 5) & 1;
                track->volume = (int16_t)(body.p[pos + 1] << 8 | body.p[pos + 2]);
                track->pan = (int)body.p[pos + 3] - 100;
                track->monitor = body.p[pos + 4];
                track->audio_in = body.p[pos + 5];
                track->audio_out = body.p[pos + 6];
                if (track->volume < -600 || track->volume > 60 || track->pan < -100 || track->pan > 100 || track->monitor > 2) FAIL("an audio track's settings are out of range");
                pos += 7;
                if (pos + 2 <= body.n) {
                    track->audio_delay_ms = (int16_t)(body.p[pos] << 8 | body.p[pos + 1]);
                    if (track->audio_delay_ms < -500 || track->audio_delay_ms > 500) FAIL("an audio track's delay is out of range");
                    pos += 2;
                    if (pos + 1 <= body.n) {
                        track->duck_threshold = body.p[pos];
                        if (track->duck_threshold > 60) FAIL("a track's duck threshold is out of range");
                        pos += 1;
                    }
                }
            }
        } else if (is(tag, "TAUV") || is(tag, "TAUP")) {
            int k = is(tag, "TAUV") ? AUTO_VOLUME : AUTO_PAN;
            if (body.n % 8) FAIL("an automation lane is the wrong size");
            if (body.n / 8 > AUTO_MAX) FAIL("an automation lane has too many points");
            for (size_t i = 0; i < body.n; i += 8) {
                int tick = rd_i32(body.p + i), value = rd_i32(body.p + i + 4);
                if (!in_ticks(tick) || value != auto_clamp(k, value)) FAIL("an automation point is out of range");
                if (track_auto_set(track, k, tick, value) < 0) FAIL("out of memory");
            }
        } else if (is(tag, "TPLY")) {
            if (!read_play(body, song->ppqn, &track->play, err)) return 0;
        } else if (is(tag, "PART")) {
            if (!read_part(body, track, song->ppqn, parts_left, err)) return 0;
        }
    }
    return ok;
}

static int read_tempos(Span body, Song *song, const char **err) {
    if (body.n % TEMPO_BYTES) FAIL("the tempo list is the wrong size");
    for (size_t i = 0; i < body.n; i += TEMPO_BYTES) {
        int tick = rd_i32(body.p + i);
        uint64_t bits = ((uint64_t)rd32(body.p + i + 4) << 32) | rd32(body.p + i + 8);
        double bpm;
        memcpy(&bpm, &bits, sizeof bpm);
        if (!in_ticks(tick) || !isfinite(bpm) || bpm < 1.0 || bpm > 1000.0) FAIL("a tempo is out of range");
        if (!song_add_tempo(song, tick, bpm)) FAIL("out of memory");
    }
    return 1;
}

#define SIG_BYTES 6
#define MAX_BAR 100000                          /* far more bars than a song has; keeps the arithmetic small */

static int read_signatures(Span body, Song *song, const char **err) {
    if (body.n % SIG_BYTES) FAIL("the signature list is the wrong size");
    for (size_t i = 0; i < body.n; i += SIG_BYTES) {
        int bar = rd_i32(body.p + i), num = body.p[i + 4], den = body.p[i + 5];
        if (bar < 0 || bar > MAX_BAR || !sig_valid(num, den)) FAIL("a time signature is out of range");
        if (!song_set_signature(song, bar, num, den)) FAIL("too many time signatures");
    }
    return 1;
}

static int read_drum_map(Span body, Song *song, const char **err) {
    size_t pos = 0;
    while (pos < body.n) {
        if (body.n - pos < 4) FAIL("truncated drum map");
        int in = body.p[pos], out = body.p[pos + 1], channel = (int8_t)body.p[pos + 2];
        size_t len = body.p[pos + 3];
        pos += 4;
        if (len > body.n - pos) FAIL("truncated drum map");
        char name[DRUM_NAME_MAX];
        size_t keep = len < DRUM_NAME_MAX - 1 ? len : DRUM_NAME_MAX - 1;
        memcpy(name, body.p + pos, keep);
        name[keep] = 0;
        pos += len;
        if (in > 127 || out > 127 || channel < -1 || channel > 15) FAIL("a drum sound is out of range");
        if (drum_map_find(&song->drum_map, in) >= 0) FAIL("two drum sounds share an input note");
        if (song->drum_map.n >= DRUM_MAP_MAX) FAIL("too many drum sounds");
        drum_map_add(&song->drum_map, in, out, channel, name);
    }
    return 1;
}

static int read_marks(Span body, MtkMarks *marks, const char **err) {
    if (body.n < 8) FAIL("truncated locators");
    MtkMarks m;
    memset(&m, 0, sizeof m);
    m.present = 1;
    m.left = rd_i32(body.p);
    m.right = rd_i32(body.p + 4);
    if (!in_ticks(m.left) || !in_ticks(m.right)) FAIL("a locator is out of range");
    for (int i = 0; i < MTK_CUES; i++) {
        m.cue[i] = -1;
        if (body.n >= 8 + 4 * (size_t)(i + 1)) {
            m.cue[i] = rd_i32(body.p + 8 + 4 * i);
            if (m.cue[i] != -1 && !in_ticks(m.cue[i])) FAIL("a cue point is out of range");
        }
    }
    /* Appended fields (older files end before them): the named markers. */
    size_t at = 8 + 4 * (size_t)MTK_CUES;
    if (body.n >= at + 4) {
        uint32_t count = rd32(body.p + at);
        if (count > MARKER_MAX) FAIL("too many markers");
        at += 4;
        for (uint32_t i = 0; i < count; i++) {
            if (body.n < at + 5) FAIL("truncated marker");
            int tick = rd_i32(body.p + at);
            size_t len = body.p[at + 4];
            if (!in_ticks(tick)) FAIL("a marker is out of range");
            if (len >= NAME_MAX_LEN || body.n < at + 5 + len) FAIL("a marker name is bad");
            m.marker[m.nmarkers].tick = tick;
            memcpy(m.marker[m.nmarkers].name, body.p + at + 5, len);
            m.marker[m.nmarkers].name[len] = 0;
            for (size_t c = 0; c < len; c++) if ((unsigned char)m.marker[m.nmarkers].name[c] < 32) m.marker[m.nmarkers].name[c] = ' ';
            m.nmarkers++;
            at += 5 + len;
        }
        if (body.n >= at + 8) {                                                    /* appended after the markers: the song start and end */
            m.song_start = rd_i32(body.p + at);
            m.song_end = rd_i32(body.p + at + 4);
            if (!in_ticks(m.song_start) || !in_ticks(m.song_end)) FAIL("a song marker is out of range");
        }
    }
    if (marks) *marks = m;
    return 1;
}

int mtk_read(const uint8_t *data, size_t size, Song *out, MtkMarks *marks, const char **err) {
    static const char *none;
    if (!err) err = &none;
    memset(out, 0, sizeof *out);
    if (marks) {
        memset(marks, 0, sizeof *marks);
        for (int i = 0; i < MTK_CUES; i++) marks->cue[i] = -1;
    }
    if (size < 8 || memcmp(data, "MTKF", 4) != 0) FAIL("not a Trak92 song");
    unsigned version = (unsigned)((data[4] << 8) | data[5]);
    if (version == 0) FAIL("not a Trak92 song");
    if (version > MTK_VERSION) FAIL("made by a newer version of Trak92");

    Span in = {data + 8, size - 8};
    Song song;
    memset(&song, 0, sizeof song);
    int have_song = 0, parts_left = MTK_MAX_PARTS, ok = 1;
    char tag[4];
    Span body;
    while (next_chunk(&in, tag, &body, &ok, err)) {
        int good = 1;
        if (is(tag, "SONG")) {
            if (have_song) { good = 0; *err = "two song headers"; }
            else if (body.n < 4) { good = 0; *err = "truncated song header"; }
            else {
                uint32_t ppqn = rd32(body.p);
                if (ppqn == 0 || ppqn > MAX_PPQN) { good = 0; *err = "bad ticks per quarter note"; }
                else if (!song_init(&song, (int)ppqn)) { good = 0; *err = "out of memory"; }
                else { song.ntempos = 0; have_song = 1; }       /* the file's tempos replace the default */
            }
        } else if (!have_song && (is(tag, "TEMP") || is(tag, "TRAK") || is(tag, "DRUM") || is(tag, "SIGN"))) {
            good = 0;
            *err = "the song header is missing";
        } else if (is(tag, "TEMP")) good = read_tempos(body, &song, err);
        else if (is(tag, "TRMP")) { for (size_t i = 0; i < body.n && (int)i + 1 < song.ntempos; i++) song.tempos[i].ramp = body.p[i] & 1; }
        else if (is(tag, "SIGN")) good = read_signatures(body, &song, err);
        else if (is(tag, "DRUM")) good = read_drum_map(body, &song, err);
        else if (is(tag, "TRAK")) good = read_track(body, &song, &parts_left, err);
        else if (is(tag, "MARK")) good = read_marks(body, marks, err);
        if (!good) { ok = 0; break; }
    }
    if (ok && !have_song) { ok = 0; *err = "the song header is missing"; }
    if (!ok) { song_free(&song); return 0; }
    arr_fix_depths(&song);                                    /* whatever the file said about folders, they make sense now */
    arr_fix_ducks(&song);                                     /* and about which track a duck follows */
    if (song.ntempos == 0 && !song_add_tempo(&song, 0, DEFAULT_BPM)) { song_free(&song); FAIL("out of memory"); }
    *out = song;
    return 1;
}

/* -- files ----------------------------------------------------------------- */

int mtk_load(const char *path, Song *out, MtkMarks *marks, const char **err) {
    static const char *none;
    if (!err) err = &none;
    memset(out, 0, sizeof *out);
    size_t size;
    uint8_t *data = fileio_read(path, &size, err);
    if (!data) return 0;
    int ok = mtk_read(data, size, out, marks, err);
    free(data);
    return ok;
}

int mtk_save(const Song *song, const MtkMarks *marks, const char *path, const char **err) {
    static const char *none;
    if (!err) err = &none;
    size_t size = 0;
    uint8_t *data = mtk_write(song, marks, &size);
    return fileio_save(data, size, path, err);
}

int mtk_open_any(const char *path, Song *out, MtkMarks *marks, int *was_midi, const char **err) {
    static const char *none;
    if (!err) err = &none;
    memset(out, 0, sizeof *out);
    if (was_midi) *was_midi = 0;
    size_t size;
    uint8_t *data = fileio_read(path, &size, err);
    if (!data) return 0;
    int ok;
    if (size >= 4 && memcmp(data, "MThd", 4) == 0) {
        if (marks) {
            memset(marks, 0, sizeof *marks);
            for (int i = 0; i < MTK_CUES; i++) marks->cue[i] = -1;
        }
        if (was_midi) *was_midi = 1;
        ok = smf_read(data, size, out, err);
    } else {
        ok = mtk_read(data, size, out, marks, err);
    }
    free(data);
    return ok;
}
