#include "smf.h"

#include "bars.h"
#include "drummap.h"
#include "fileio.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Ticks are kept well below INT_MAX so arithmetic on them cannot overflow. */
#define TICK_LIMIT (INT_MAX / 4)

/* -- variable-length quantities ------------------------------------------- */

int smf_read_vlq(const uint8_t *buf, size_t size, size_t *pos, uint32_t *value) {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {            /* the spec allows at most four bytes */
        if (*pos >= size) return 0;
        uint8_t byte = buf[(*pos)++];
        v = (v << 7) | (byte & 0x7F);
        if (!(byte & 0x80)) { *value = v; return 1; }
    }
    return 0;
}

size_t smf_write_vlq(uint32_t value, uint8_t out[5]) {
    uint8_t tmp[5];
    int n = 0;
    tmp[n++] = value & 0x7F;
    value >>= 7;
    while (value) {
        tmp[n++] = (uint8_t)((value & 0x7F) | 0x80);
        value >>= 7;
    }
    for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    return (size_t)n;
}

static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }
static uint32_t be16(const uint8_t *p) { return (uint32_t)((p[0] << 8) | p[1]); }

/* -- reading -------------------------------------------------------------- */

typedef struct {
    char name[NAME_MAX_LEN];
    Note *notes; int nnotes, cnotes;
    Event *events; int nevents, cevents;
    int end;
} TrackData;

static void track_data_free(TrackData *t) {
    free(t->notes);
    free(t->events);
    memset(t, 0, sizeof *t);
}

static int push_note(TrackData *t, Note n) {
    if (t->nnotes == t->cnotes) {
        int cap = t->cnotes ? t->cnotes * 2 : 16;
        Note *p = realloc(t->notes, (size_t)cap * sizeof *p);
        if (!p) return 0;
        t->notes = p;
        t->cnotes = cap;
    }
    t->notes[t->nnotes++] = n;
    return 1;
}

static int push_event(TrackData *t, Event e) {
    if (t->nevents == t->cevents) {
        int cap = t->cevents ? t->cevents * 2 : 16;
        Event *p = realloc(t->events, (size_t)cap * sizeof *p);
        if (!p) return 0;
        t->events = p;
        t->cevents = cap;
    }
    t->events[t->nevents++] = e;
    return 1;
}

typedef struct {
    int32_t start[16][128];     /* tick a note began, or -1 */
    uint8_t velocity[16][128];
} Held;

static int close_note(TrackData *t, Held *h, int channel, int pitch, int when) {
    int32_t started = h->start[channel][pitch];
    if (started < 0) return 1;
    h->start[channel][pitch] = -1;
    int length = when - started;
    if (length < 1) length = 1;
    return push_note(t, (Note){started, length, (uint8_t)pitch, h->velocity[channel][pitch], (uint8_t)channel});
}

#define FAIL(msg) do { *err = (msg); return 0; } while (0)

/* Time signature events as they are met, in whatever track and order: they are applied once the whole file is read. */
typedef struct { int tick, seq, num, den; } SigEvent;
typedef struct { SigEvent *v; int n, cap; } SigList;

static int push_sig(SigList *l, int tick, int num, int den) {
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 8;
        SigEvent *p = realloc(l->v, (size_t)cap * sizeof *p);
        if (!p) return 0;
        l->v = p;
        l->cap = cap;
    }
    l->v[l->n] = (SigEvent){tick, l->n, num, den};
    l->n++;
    return 1;
}

static int cmp_sig(const void *a, const void *b) {
    const SigEvent *x = a, *y = b;
    if (x->tick != y->tick) return x->tick < y->tick ? -1 : 1;
    return (x->seq > y->seq) - (x->seq < y->seq);
}

static int read_track(const uint8_t *body, size_t size, Song *song, TrackData *t, SigList *sigs, const char **err) {
    size_t pos = 0;
    int64_t tick = 0;
    int running = -1;
    Held held;
    memset(held.velocity, 0, sizeof held.velocity);
    memset(held.start, 0xFF, sizeof held.start);          /* all -1 */

    while (pos < size) {
        uint32_t delta;
        if (!smf_read_vlq(body, size, &pos, &delta)) FAIL("truncated or oversized delta time");
        tick += delta;
        if (tick > TICK_LIMIT) FAIL("track is too long");
        if (pos >= size) FAIL("truncated event");

        int status = body[pos];
        if (status < 0x80) {
            if (running < 0) FAIL("running status with no preceding status byte");
            status = running;
        } else {
            pos++;
            if (status < 0xF0) running = status;
        }

        if (status == 0xFF) {
            if (pos >= size) FAIL("truncated meta event");
            int meta = body[pos++];
            uint32_t length;
            if (!smf_read_vlq(body, size, &pos, &length)) FAIL("truncated meta length");
            if (length > size - pos) FAIL("meta event runs past the end of the track");
            const uint8_t *payload = body + pos;
            pos += length;
            if (meta == 0x2F) break;
            if (meta == 0x51 && length >= 3) {
                uint32_t us = ((uint32_t)payload[0] << 16) | (payload[1] << 8) | payload[2];
                if (us && !song_add_tempo(song, (int)tick, 60000000.0 / us)) FAIL("out of memory");
            } else if (meta == 0x58 && length >= 2) {
                int num = payload[0], power = payload[1];
                if (power <= 5 && sig_valid(num, 1 << power) && !push_sig(sigs, (int)tick, num, 1 << power)) FAIL("out of memory");
            } else if (meta == 0x03) {
                size_t n = length < NAME_MAX_LEN - 1 ? length : NAME_MAX_LEN - 1;
                memcpy(t->name, payload, n);
                t->name[n] = 0;
            }
            continue;
        }
        if (status == 0xF0 || status == 0xF7) {
            uint32_t length;
            if (!smf_read_vlq(body, size, &pos, &length)) FAIL("truncated sysex length");
            if (length > size - pos) FAIL("sysex runs past the end of the track");
            pos += length;
            continue;
        }
        if (status >= 0xF0) continue;

        int high = status & 0xF0, channel = status & 0x0F;
        int data_len = (high == 0xC0 || high == 0xD0) ? 1 : 2;
        if ((size_t)data_len > size - pos) FAIL("truncated channel message");
        uint8_t d1 = body[pos] & 0x7F, d2 = data_len == 2 ? body[pos + 1] & 0x7F : 0;
        pos += (size_t)data_len;

        if (high == 0x90 && d2 > 0) {
            if (!close_note(t, &held, channel, d1, (int)tick)) FAIL("out of memory");
            held.start[channel][d1] = (int32_t)tick;
            held.velocity[channel][d1] = d2;
        } else if (high == 0x80 || high == 0x90) {
            if (held.start[channel][d1] >= 0) {
                if (!close_note(t, &held, channel, d1, (int)tick)) FAIL("out of memory");
            } else {
                Event e = {(int)tick, 3, {(uint8_t)status, d1, d2}};
                if (!push_event(t, e)) FAIL("out of memory");
            }
        } else {
            Event e = {(int)tick, (uint8_t)(data_len + 1), {(uint8_t)status, d1, d2}};
            if (!push_event(t, e)) FAIL("out of memory");
        }
    }

    /* Anything still held down at the end of the track stops there. */
    for (int c = 0; c < 16; c++)
        for (int p = 0; p < 128; p++)
            if (!close_note(t, &held, c, p, (int)tick)) FAIL("out of memory");
    t->end = (int)tick;
    return 1;
}

/* A format 0 file keeps everything in one track. Give each channel it uses a track of its own, as
 * sequencers do on loading one. Returns 1 if it did (td's buffers are then released), 0 if the data
 * uses one channel or none and should be a single track, -1 on out-of-memory. */
static int split_by_channel(Song *song, TrackData *td, int end) {
    int present[16] = {0}, count = 0;
    for (int i = 0; i < td->nnotes; i++) present[td->notes[i].channel & 15] = 1;
    for (int i = 0; i < td->nevents; i++) present[td->events[i].b[0] & 15] = 1;
    for (int c = 0; c < 16; c++) count += present[c];
    if (count < 2) return 0;
    for (int c = 0; c < 16; c++) {
        if (!present[c]) continue;
        char name[NAME_MAX_LEN];
        if (c == 9) snprintf(name, sizeof name, "Drums");
        else snprintf(name, sizeof name, "Channel %d", c + 1);
        Track *track = song_add_track(song, name, c);
        Part *part = track ? track_add_part(track, 0, end, name) : NULL;
        if (!part) return -1;
        for (int i = 0; i < td->nnotes; i++)
            if ((td->notes[i].channel & 15) == c && !part_add_note(part, td->notes[i])) return -1;
        for (int i = 0; i < td->nevents; i++)
            if ((td->events[i].b[0] & 15) == c && !part_add_event(part, td->events[i])) return -1;
    }
    track_data_free(td);
    return 1;
}

int smf_read(const uint8_t *data, size_t size, Song *out, const char **err) {
    static const char *none;
    if (!err) err = &none;
    memset(out, 0, sizeof *out);
    if (size < 14 || memcmp(data, "MThd", 4) != 0) FAIL("not a Standard MIDI File");
    uint32_t header_len = be32(data + 4);
    uint32_t format = be16(data + 8);
    uint32_t track_count = be16(data + 10);
    uint32_t division = be16(data + 12);
    if (division & 0x8000) FAIL("SMPTE time division is not supported");
    if (division == 0) FAIL("zero ticks per quarter note");
    if (header_len > size - 8) FAIL("header runs past the end of the file");

    Song song;
    if (!song_init(&song, (int)division)) FAIL("out of memory");
    song.ntempos = 0;                    /* start empty: file tempos replace the default */

    size_t pos = 8 + (size_t)header_len;
    SigList sigs = {0};
    for (uint32_t i = 0; i < track_count; i++) {
        if (size - pos < 8 || memcmp(data + pos, "MTrk", 4) != 0) {
            free(sigs.v);
            song_free(&song);
            FAIL("expected an MTrk chunk");
        }
        size_t length = be32(data + pos + 4);
        if (length > size - pos - 8) length = size - pos - 8;      /* tolerate a short last chunk */
        const uint8_t *body = data + pos + 8;
        pos += 8 + length;

        TrackData td;
        memset(&td, 0, sizeof td);
        if (!read_track(body, length, &song, &td, &sigs, err)) {
            track_data_free(&td);
            free(sigs.v);
            song_free(&song);
            return 0;
        }
        if (td.nnotes == 0 && td.nevents == 0) {      /* a conductor track: tempo only */
            track_data_free(&td);
            continue;
        }
        int end = td.end;
        for (int k = 0; k < td.nnotes; k++) if (note_end(&td.notes[k]) > end) end = note_end(&td.notes[k]);
        for (int k = 0; k < td.nevents; k++) if (td.events[k].tick > end) end = td.events[k].tick;

        if (format == 0) {
            int split = split_by_channel(&song, &td, end);
            if (split < 0) { track_data_free(&td); free(sigs.v); song_free(&song); FAIL("out of memory"); }
            if (split > 0) continue;
        }
        Track *track = song_add_track(&song, td.name, 0);
        Part *part = track ? track_add_part(track, 0, end, td.name) : NULL;
        if (!part) { track_data_free(&td); free(sigs.v); song_free(&song); FAIL("out of memory"); }
        /* The part takes over the buffers. */
        part->notes = td.notes; part->nnotes = td.nnotes; part->cnotes = td.cnotes;
        part->events = td.events; part->nevents = td.nevents; part->cevents = td.cevents;
    }

    /* The time signatures, in time order. A bar line is where one can start, so one met part-way through a bar takes
     * effect from that bar's first beat. */
    qsort(sigs.v, (size_t)sigs.n, sizeof *sigs.v, cmp_sig);
    for (int i = 0; i < sigs.n; i++) {
        BarPos at;
        song_bar_at(&song, sigs.v[i].tick, &at);
        song_set_signature(&song, at.bar, sigs.v[i].num, sigs.v[i].den);       /* a full list just stops taking more */
    }
    free(sigs.v);
    if (song.ntempos == 0 && !song_add_tempo(&song, 0, DEFAULT_BPM)) { song_free(&song); FAIL("out of memory"); }
    if (song.tempos[0].tick != 0 && !song_add_tempo(&song, 0, DEFAULT_BPM)) { song_free(&song); FAIL("out of memory"); }
    *out = song;
    return 1;
}

/* -- writing -------------------------------------------------------------- */

typedef struct { uint8_t *p; size_t n, cap; int bad; } Buf;

static void put(Buf *b, const void *src, size_t n) {
    if (b->bad) return;
    if (b->n + n > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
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
static void put_vlq(Buf *b, uint32_t v) { uint8_t t[5]; size_t n = smf_write_vlq(v, t); put(b, t, n); }

static void put_chunk(Buf *out, const Buf *body) {
    put(out, "MTrk", 4);
    put32(out, (uint32_t)body->n);
    put(out, body->p, body->n);
}

/* One message on its way out: a channel message, or (tempo > 0) the tempo change song->tempos[tempo - 1], or
 * (sig > 0) the time signature song->sigs[sig - 1]. */
typedef struct { Event e; int seq; int tempo; int sig; double bpm; } Ordered;

static int cmp_ordered(const void *a, const void *b) {
    const Ordered *x = a, *y = b;
    if (x->e.tick != y->e.tick) return x->e.tick < y->e.tick ? -1 : 1;
    return (x->seq > y->seq) - (x->seq < y->seq);       /* stable */
}

static void put_tempo(Buf *body, double bpm) {
    if (bpm <= 0) bpm = DEFAULT_BPM;
    double us = 60000000.0 / bpm;
    uint32_t micro = us < 1 ? 1 : us > 16777215.0 ? 16777215u : (uint32_t)us;
    put(body, "\xff\x51\x03", 3);
    put8(body, (int)(micro >> 16));
    put8(body, (int)((micro >> 8) & 0xFF));
    put8(body, (int)(micro & 0xFF));
}

/* The messages on their way out. A looped part plays far more than it holds, so the size is not known until
 * part_messages has expanded it: the list grows as parts are added. */
typedef struct { Ordered *v; int n, cap; } OList;

static int olist_reserve(OList *l, int extra) {
    if (l->n + extra <= l->cap) return 1;
    int cap = l->cap ? l->cap : 64;
    while (cap < l->n + extra) cap *= 2;
    Ordered *p = realloc(l->v, (size_t)cap * sizeof *p);
    if (!p) return 0;
    l->v = p;
    l->cap = cap;
    return 1;
}

/* Append every part of `track` as absolute-time messages. A Drum Track is written as what it plays: its notes go
 * through the drum map, because a MIDI file has no map to apply later. 0 on out-of-memory. */
static int collect_track(OList *l, const Song *song, const Track *track) {
    for (int p = 0; p < track->nparts; p++) {
        Event *msgs;
        int n;
        /* a MIDI file has no play parameters: it holds what plays */
        if (!song_part_messages(song, (int)(track - song->tracks), p, &msgs, &n)) return 0;
        if (!olist_reserve(l, n)) { free(msgs); return 0; }
        for (int m = 0; m < n; m++, l->n++) {
            l->v[l->n].e = msgs[m];
            l->v[l->n].e.tick = track->parts[p].start + msgs[m].tick;
            if (track->drum) drum_map_apply(&song->drum_map, &l->v[l->n].e);
            l->v[l->n].seq = l->n;
            l->v[l->n].tempo = 0;
            l->v[l->n].bpm = 0;
            l->v[l->n].sig = 0;
        }
        free(msgs);
    }
    return 1;
}

/* The tempo changes and time signatures, which belong to no track: tempos first, so they precede signatures and notes
 * at the same tick. 0 on out-of-memory. */
static int add_conductor(OList *l, const Song *song) {
    int step = song->ppqn / 4 > 0 ? song->ppqn / 4 : 1, ramp_events = 0;            /* a file cannot glide: a ramp is written as a tempo every sixteenth note */
    for (int i = 0; i + 1 < song->ntempos; i++)
        if (song->tempos[i].ramp && song->tempos[i + 1].tick > song->tempos[i].tick) ramp_events += (song->tempos[i + 1].tick - song->tempos[i].tick) / step + 1;
    if (!olist_reserve(l, song->ntempos + ramp_events + song->nsigs)) return 0;
    for (int i = 0; i < song->ntempos; i++, l->n++) {
        l->v[l->n] = (Ordered){{song->tempos[i].tick, 0, {0, 0, 0}}, l->n, i + 1, 0, song->tempos[i].bpm};
        if (i + 1 < song->ntempos && song->tempos[i].ramp && song->tempos[i + 1].tick > song->tempos[i].tick) {
            int end = song->tempos[i + 1].tick;
            for (int t = song->tempos[i].tick + step; t < end; t += step) {
                int mid = t + step / 2 < end ? t + step / 2 : t;                      /* the tempo in the middle of the step it governs */
                l->n++;
                l->v[l->n] = (Ordered){{t, 0, {0, 0, 0}}, l->n, i + 1, 0, song_bpm_at(song, mid)};
            }
        }
    }
    for (int i = 0; i < song->nsigs; i++, l->n++) {
        l->v[l->n] = (Ordered){{song_bar_start(song, song->sigs[i].bar), 0, {0, 0, 0}}, l->n, 0, i + 1, 0};
    }
    return 1;
}

static void put_signature(Buf *body, const Signature *g) {
    int power = 0;
    while ((1 << power) < g->den) power++;                 /* the denominator is stored as a power of two */
    put(body, "\xff\x58\x04", 3);
    put8(body, g->num);
    put8(body, power);
    put8(body, 24);                                        /* MIDI clocks per metronome click */
    put8(body, 8);                                         /* 32nd notes in a quarter */
}

/* Sort and write a list as one track body's events (delta times and messages). */
static void put_ordered(Buf *body, Ordered *list, int k, const Song *song) {
    qsort(list, (size_t)k, sizeof *list, cmp_ordered);
    int last = 0;
    for (int i = 0; i < k; i++) {
        int tick = list[i].e.tick < last ? last : list[i].e.tick;
        put_vlq(body, (uint32_t)(tick - last));
        last = tick;
        if (list[i].tempo) put_tempo(body, list[i].bpm);
        else if (list[i].sig) put_signature(body, &song->sigs[list[i].sig - 1]);
        else put(body, list[i].e.b, list[i].e.len);
    }
}

/* Format 1: a conductor track with the tempos, then one track per song track. Format 0: everything in one. */
static uint8_t *write_song(const Song *song, size_t *size, int format0) {
    Buf out = {0}, body = {0};
    put(&out, "MThd", 4);
    put32(&out, 6);
    put16(&out, format0 ? 0 : 1);
    int exported = 0;                                         /* a folder is only a way of grouping: it has no track of its own in a MIDI file */
    for (int t = 0; t < song->ntracks; t++) exported += !song->tracks[t].folder;
    put16(&out, format0 ? 1 : (uint32_t)exported + 1);
    put16(&out, (uint32_t)song->ppqn);

    if (format0) {
        OList all = {0};
        if (!add_conductor(&all, song)) { free(all.v); free(out.p); return NULL; }
        for (int t = 0; t < song->ntracks; t++)
            if (!collect_track(&all, song, &song->tracks[t])) { free(all.v); free(out.p); return NULL; }
        put_ordered(&body, all.v, all.n, song);
        free(all.v);
        put(&body, "\x00\xff\x2f\x00", 4);
        put_chunk(&out, &body);
        free(body.p);
        if (out.bad) { free(out.p); return NULL; }
        *size = out.n;
        return out.p;
    }

    /* Conductor track: the tempos and time signatures. */
    OList cond = {0};
    if (!add_conductor(&cond, song)) { free(cond.v); free(out.p); return NULL; }
    put_ordered(&body, cond.v, cond.n, song);
    free(cond.v);
    put(&body, "\x00\xff\x2f\x00", 4);
    put_chunk(&out, &body);

    for (int t = 0; t < song->ntracks && !out.bad; t++) {
        const Track *track = &song->tracks[t];
        if (track->folder) continue;
        free(body.p);
        body = (Buf){0};
        size_t name_len = strlen(track->name);
        if (name_len > 127) name_len = 127;
        if (name_len) {
            put(&body, "\x00\xff\x03", 3);
            put_vlq(&body, (uint32_t)name_len);
            put(&body, track->name, name_len);
        }

        /* Merge every part into one time-ordered stream (stable, so a part's own
         * offs-before-ons order survives). */
        OList merged = {0};
        if (!collect_track(&merged, song, track)) { free(merged.v); out.bad = 1; break; }
        put_ordered(&body, merged.v, merged.n, song);
        free(merged.v);
        put(&body, "\x00\xff\x2f\x00", 4);
        put_chunk(&out, &body);
    }
    free(body.p);
    if (out.bad) { free(out.p); return NULL; }
    *size = out.n;
    return out.p;
}

uint8_t *smf_write(const Song *song, size_t *size) { return write_song(song, size, 0); }
uint8_t *smf_write_format0(const Song *song, size_t *size) { return write_song(song, size, 1); }

/* -- files ---------------------------------------------------------------- */

int smf_load(const char *path, Song *out, const char **err) {
    static const char *none;
    if (!err) err = &none;
    memset(out, 0, sizeof *out);
    size_t size;
    uint8_t *data = fileio_read(path, &size, err);
    if (!data) return 0;
    int ok = smf_read(data, size, out, err);
    free(data);
    return ok;
}

int smf_save(const Song *song, const char *path, const char **err) {
    static const char *none;
    if (!err) err = &none;
    size_t size = 0;
    uint8_t *data = smf_write(song, &size);
    return fileio_save(data, size, path, err);
}

int smf_save_format0(const Song *song, const char *path, const char **err) {
    static const char *none;
    if (!err) err = &none;
    size_t size = 0;
    uint8_t *data = smf_write_format0(song, &size);
    return fileio_save(data, size, path, err);
}
