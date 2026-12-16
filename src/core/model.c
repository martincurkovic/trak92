#include "model.h"

#include "autocurve.h"
#include "duck.h"
#include "swing.h"

#include "drummap.h"
#include "playparams.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* -- growable arrays ------------------------------------------------------- */

static int grow(void **ptr, int *cap, int need, size_t size) {
    if (need <= *cap) return 1;
    int next = *cap ? *cap * 2 : 8;
    while (next < need) next *= 2;
    void *p = realloc(*ptr, (size_t)next * size);
    if (!p) return 0;
    *ptr = p;
    *cap = next;
    return 1;
}

static void copy_name(char *dst, const char *src) {
    size_t n = src ? strlen(src) : 0;
    if (n >= NAME_MAX_LEN) n = NAME_MAX_LEN - 1;
    if (n) memcpy(dst, src, n);
    dst[n] = 0;
}

/* -- song ------------------------------------------------------------------ */

int song_init(Song *s, int ppqn) {
    memset(s, 0, sizeof *s);
    s->ppqn = ppqn > 0 ? ppqn : DEFAULT_PPQN;
    return song_add_tempo(s, 0, DEFAULT_BPM);
}

void part_free(Part *p) {
    free(p->events);
    free(p->notes);
    free(p->head_events);
    free(p->head_notes);
    memset(p, 0, sizeof *p);
}

void track_free(Track *t) {
    for (int i = 0; i < t->nparts; i++) part_free(&t->parts[i]);
    free(t->parts);
    for (int k = 0; k < AUTO_PARAMS; k++) free(t->autom[k]);
    memset(t, 0, sizeof *t);
}

void song_free(Song *s) {
    for (int i = 0; i < s->ntracks; i++) track_free(&s->tracks[i]);
    free(s->tracks);
    free(s->tempos);
    memset(s, 0, sizeof *s);
}

int part_add_head_note(Part *p, Note n) {
    if (!grow((void **)&p->head_notes, &p->chead_notes, p->nhead_notes + 1, sizeof *p->head_notes)) return 0;
    p->head_notes[p->nhead_notes++] = n;
    return 1;
}

int part_add_head_event(Part *p, Event e) {
    if (!grow((void **)&p->head_events, &p->chead_events, p->nhead_events + 1, sizeof *p->head_events)) return 0;
    p->head_events[p->nhead_events++] = e;
    return 1;
}

int part_clone(Part *dst, const Part *src) {
    *dst = *src;
    dst->events = NULL; dst->cevents = dst->nevents = 0;
    dst->notes = NULL;  dst->cnotes = dst->nnotes = 0;
    dst->head_events = NULL; dst->chead_events = dst->nhead_events = 0;
    dst->head_notes = NULL;  dst->chead_notes = dst->nhead_notes = 0;
    if (src->nevents) {
        dst->events = malloc((size_t)src->nevents * sizeof *dst->events);
        if (!dst->events) return 0;
        memcpy(dst->events, src->events, (size_t)src->nevents * sizeof *dst->events);
        dst->nevents = dst->cevents = src->nevents;
    }
    if (src->nnotes) {
        dst->notes = malloc((size_t)src->nnotes * sizeof *dst->notes);
        if (!dst->notes) { free(dst->events); dst->events = NULL; return 0; }
        memcpy(dst->notes, src->notes, (size_t)src->nnotes * sizeof *dst->notes);
        dst->nnotes = dst->cnotes = src->nnotes;
    }
    if (src->nhead_events) {
        dst->head_events = malloc((size_t)src->nhead_events * sizeof *dst->head_events);
        if (!dst->head_events) { part_free(dst); return 0; }
        memcpy(dst->head_events, src->head_events, (size_t)src->nhead_events * sizeof *dst->head_events);
        dst->nhead_events = dst->chead_events = src->nhead_events;
    }
    if (src->nhead_notes) {
        dst->head_notes = malloc((size_t)src->nhead_notes * sizeof *dst->head_notes);
        if (!dst->head_notes) { part_free(dst); return 0; }
        memcpy(dst->head_notes, src->head_notes, (size_t)src->nhead_notes * sizeof *dst->head_notes);
        dst->nhead_notes = dst->chead_notes = src->nhead_notes;
    }
    return 1;
}

int song_clone(Song *dst, const Song *src) {
    memset(dst, 0, sizeof *dst);
    dst->ppqn = src->ppqn;
    dst->drum_map = src->drum_map;
    memcpy(dst->sigs, src->sigs, sizeof dst->sigs);
    dst->nsigs = src->nsigs;
    if (src->ntempos) {
        dst->tempos = malloc((size_t)src->ntempos * sizeof *dst->tempos);
        if (!dst->tempos) return 0;
        memcpy(dst->tempos, src->tempos, (size_t)src->ntempos * sizeof *dst->tempos);
        dst->ntempos = dst->ctempos = src->ntempos;
    }
    if (src->ntracks) {
        dst->tracks = calloc((size_t)src->ntracks, sizeof *dst->tracks);
        if (!dst->tracks) { song_free(dst); return 0; }
        dst->ctracks = src->ntracks;
    }
    for (int i = 0; i < src->ntracks; i++) {
        const Track *st = &src->tracks[i];
        Track *dt = &dst->tracks[i];
        dst->ntracks = i + 1;                   /* so song_free cleans up a partial clone */
        *dt = *st;
        dt->parts = NULL; dt->nparts = dt->cparts = 0;
        for (int k = 0; k < AUTO_PARAMS; k++) { dt->autom[k] = NULL; dt->nautom[k] = dt->cautom[k] = 0; }
        if (!track_auto_copy(dt, st)) { song_free(dst); return 0; }
        if (st->nparts) {
            dt->parts = calloc((size_t)st->nparts, sizeof *dt->parts);
            if (!dt->parts) { song_free(dst); return 0; }
            dt->cparts = st->nparts;
        }
        for (int j = 0; j < st->nparts; j++) {
            dt->nparts = j + 1;
            if (!part_clone(&dt->parts[j], &st->parts[j])) { song_free(dst); return 0; }
        }
    }
    return 1;
}

int auto_clamp(int param, int value) {
    int lo = param == AUTO_VOLUME ? -600 : -100, hi = param == AUTO_VOLUME ? 60 : 100;
    return value < lo ? lo : value > hi ? hi : value;
}

int track_auto_set(Track *t, int param, int tick, int value) {
    if (param < 0 || param >= AUTO_PARAMS) return -1;
    if (tick < 0) tick = 0;
    value = auto_clamp(param, value);
    int n = t->nautom[param], at = 0;
    while (at < n && t->autom[param][at].tick < tick) at++;
    if (at < n && t->autom[param][at].tick == tick) { t->autom[param][at].value = value; return at; }
    if (n >= AUTO_MAX || !grow((void **)&t->autom[param], &t->cautom[param], n + 1, sizeof *t->autom[param])) return -1;
    memmove(&t->autom[param][at + 1], &t->autom[param][at], (size_t)(n - at) * sizeof *t->autom[param]);
    t->autom[param][at] = (AutoPoint){tick, value};
    t->nautom[param]++;
    return at;
}

void track_auto_remove(Track *t, int param, int index) {
    if (param < 0 || param >= AUTO_PARAMS || index < 0 || index >= t->nautom[param]) return;
    memmove(&t->autom[param][index], &t->autom[param][index + 1], (size_t)(t->nautom[param] - index - 1) * sizeof *t->autom[param]);
    t->nautom[param]--;
}

int track_auto_copy(Track *dst, const Track *src) {
    for (int k = 0; k < AUTO_PARAMS; k++) {
        free(dst->autom[k]);
        dst->autom[k] = NULL; dst->nautom[k] = dst->cautom[k] = 0;
        if (!src->nautom[k]) continue;
        dst->autom[k] = malloc((size_t)src->nautom[k] * sizeof *dst->autom[k]);
        if (!dst->autom[k]) { for (int j = 0; j < k; j++) { free(dst->autom[j]); dst->autom[j] = NULL; dst->nautom[j] = dst->cautom[j] = 0; } return 0; }
        memcpy(dst->autom[k], src->autom[k], (size_t)src->nautom[k] * sizeof *dst->autom[k]);
        dst->nautom[k] = dst->cautom[k] = src->nautom[k];
    }
    return 1;
}

double auto_value_at(const AutoPoint *p, int n, double tick, double dflt) { return auto_value_curve(p, n, tick, dflt, 0); }

double auto_value_curve(const AutoPoint *p, int n, double tick, double dflt, int smooth) {
    if (n <= 0) return dflt;
    if (tick <= p[0].tick) return p[0].value;
    if (tick >= p[n - 1].tick) return p[n - 1].value;
    int lo = 0, hi = n - 1;                                                  /* the segment holding the tick: p[lo].tick <= tick < p[hi].tick */
    while (hi - lo > 1) { int mid = (lo + hi) / 2; if (p[mid].tick <= tick) lo = mid; else hi = mid; }
    double span = (double)(p[hi].tick - p[lo].tick);
    if (smooth)
        return autocurve_at(p[lo].tick, p[lo].value, p[hi].tick, p[hi].value, lo > 0 ? p[lo - 1].tick : 0, lo > 0 ? p[lo - 1].value : 0, lo > 0,
                            hi + 1 < n ? p[hi + 1].tick : 0, hi + 1 < n ? p[hi + 1].value : 0, hi + 1 < n, tick);
    return p[lo].value + (p[hi].value - p[lo].value) * ((tick - p[lo].tick) / span);
}

size_t song_bytes(const Song *s) {
    size_t n = sizeof *s;
    for (int t = 0; t < s->ntracks; t++) {
        const Track *tr = &s->tracks[t];
        n += sizeof *tr;
        for (int k = 0; k < AUTO_PARAMS; k++) n += (size_t)tr->cautom[k] * sizeof(AutoPoint);
        for (int p = 0; p < tr->nparts; p++) n += sizeof *tr->parts + (size_t)tr->parts[p].cnotes * sizeof(Note) + (size_t)tr->parts[p].cevents * sizeof(Event);
    }
    return n;
}

Track *song_add_track(Song *s, const char *name, int channel) {
    if (!grow((void **)&s->tracks, &s->ctracks, s->ntracks + 1, sizeof *s->tracks)) return NULL;
    Track *t = &s->tracks[s->ntracks++];
    memset(t, 0, sizeof *t);
    copy_name(t->name, name);
    t->channel = channel & 15;
    return t;
}

Part *track_add_part(Track *t, int start, int length, const char *name) {
    if (!grow((void **)&t->parts, &t->cparts, t->nparts + 1, sizeof *t->parts)) return NULL;
    Part *p = &t->parts[t->nparts++];
    memset(p, 0, sizeof *p);
    p->start = start;
    p->length = length;
    copy_name(p->name, name);
    return p;
}

int part_add_note(Part *p, Note n) {
    if (!grow((void **)&p->notes, &p->cnotes, p->nnotes + 1, sizeof *p->notes)) return 0;
    p->notes[p->nnotes++] = n;
    return 1;
}

int part_add_event(Part *p, Event e) {
    if (!grow((void **)&p->events, &p->cevents, p->nevents + 1, sizeof *p->events)) return 0;
    p->events[p->nevents++] = e;
    return 1;
}

int song_add_tempo(Song *s, int tick, double bpm) {
    if (!grow((void **)&s->tempos, &s->ctempos, s->ntempos + 1, sizeof *s->tempos)) return 0;
    /* Insert after any tempo at or before this tick: sorted, stable for equal ticks. */
    int at = s->ntempos;
    while (at > 0 && s->tempos[at - 1].tick > tick) at--;
    memmove(&s->tempos[at + 1], &s->tempos[at], (size_t)(s->ntempos - at) * sizeof *s->tempos);
    s->tempos[at] = (Tempo){tick, bpm, 0};
    s->ntempos++;
    if (s->tempos[0].tick != 0) {               /* keep the invariant: tempo at tick 0 */
        if (!grow((void **)&s->tempos, &s->ctempos, s->ntempos + 1, sizeof *s->tempos)) return 0;
        memmove(&s->tempos[1], &s->tempos[0], (size_t)s->ntempos * sizeof *s->tempos);
        s->tempos[0] = (Tempo){0, DEFAULT_BPM, 0};
        s->ntempos++;
    }
    return 1;
}

double tempo_clamp(double bpm) { return bpm < TEMPO_MIN ? TEMPO_MIN : bpm > TEMPO_MAX ? TEMPO_MAX : bpm; }

int song_tempo_index_at(const Song *s, int tick) {
    int at = 0;
    for (int i = 0; i < s->ntempos && s->tempos[i].tick <= tick; i++) at = i;
    return at;
}

int song_set_tempo_ramp(Song *s, int index, int ramp) {
    if (index < 0 || index + 1 >= s->ntempos) return 0;
    s->tempos[index].ramp = ramp ? 1 : 0;
    return 1;
}

int song_set_tempo(Song *s, int tick, double bpm) {
    bpm = tempo_clamp(bpm);
    if (tick < 0) tick = 0;
    for (int i = 0; i < s->ntempos; i++)
        if (s->tempos[i].tick == tick) { s->tempos[i].bpm = bpm; return 1; }
    return song_add_tempo(s, tick, bpm);
}

int song_remove_tempo(Song *s, int index) {
    if (index < 1 || index >= s->ntempos) return 0;
    memmove(&s->tempos[index], &s->tempos[index + 1], (size_t)(s->ntempos - index - 1) * sizeof *s->tempos);
    s->ntempos--;
    return 1;
}

int song_length_ticks(const Song *s) {
    int end = 0;
    for (int i = 0; i < s->ntracks; i++)
        for (int j = 0; j < s->tracks[i].nparts; j++) {
            int e = part_end(&s->tracks[i].parts[j]);
            if (e > end) end = e;
        }
    return end;
}

/* -- messages -------------------------------------------------------------- */

typedef struct { int tick, order, seq; Event e; } Item;

static int cmp_item(const void *a, const void *b) {
    const Item *x = a, *y = b;
    if (x->tick != y->tick) return x->tick < y->tick ? -1 : 1;
    if (x->order != y->order) return x->order < y->order ? -1 : 1;
    return x->seq < y->seq ? -1 : (x->seq > y->seq);       /* stable */
}

/* What a part plays, as notes and events relative to the part: the loop repeated, and what is past the end left
 * out. Both arrays are freshly allocated (NULL when empty); the caller frees them. */
#define MAX_PASSES 65536          /* a loop of a tick in a very long part would otherwise be millions of copies */
#define MAX_PLAYED (1 << 22)

int part_filter_neutral(const PartFilter *f) {
    return !f->kinds && !f->ctl[0] && !f->ctl[1] && !f->ctl[2] && !f->ctl[3];
}

int part_filter_blocks(const PartFilter *f, const Event *e) {
    switch (e->b[0] & 0xF0) {
    case 0xA0: return (f->kinds & PF_POLY) != 0;
    case 0xD0: return (f->kinds & PF_CHANNEL) != 0;
    case 0xE0: return (f->kinds & PF_BEND) != 0;
    case 0xC0: return (f->kinds & PF_PROGRAM) != 0;
    case 0xB0:
        if (f->kinds & PF_CONTROL) return 1;
        for (int i = 0; i < 4; i++) if (f->ctl[i] && f->ctl[i] - 1 == e->b[1]) return 1;
        return 0;
    default: return 0;
    }
}

/* `filtered`: leave out what the part's filter blocks (playing and saving do; flattening and freezing must not, since the
 * filter hides data and never deletes it). */
static int played_content(const Part *p, const PlayEffect *fx, int filtered, Note **notes, int *nn, Event **evs, int *ne) {
    *notes = NULL; *evs = NULL; *nn = *ne = 0;
    int looped = part_is_looped(p);
    int window = looped ? p->loop_len : p->length;
    long passes = 1;
    if (looped) passes = ((long)p->length + p->loop_len - 1) / p->loop_len;
    if (passes > MAX_PASSES) passes = MAX_PASSES;
    long per_pass = (long)p->nnotes + p->nevents;
    if (per_pass == 0 || p->length < 0) return 1;
    if (passes * per_pass > MAX_PLAYED) passes = MAX_PLAYED / per_pass > 0 ? MAX_PLAYED / per_pass : 1;

    Note *nv = p->nnotes ? malloc((size_t)(passes * p->nnotes) * sizeof *nv) : NULL;
    Event *ev = p->nevents ? malloc((size_t)(passes * p->nevents) * sizeof *ev) : NULL;
    if ((p->nnotes && !nv) || (p->nevents && !ev)) { free(nv); free(ev); return 0; }
    int cn = 0, ce = 0;
    for (long pass = 0; pass < passes; pass++) {
        long offset = looped ? pass * p->loop_len : 0;
        /* Inside a loop an event at the window's end belongs to the next pass; at the part's end it still plays. */
        long reach = looped ? (offset + window < p->length ? window : p->length - offset) : p->length;
        int inclusive = !looped;
        for (int i = 0; i < p->nnotes; i++) {
            Note n = p->notes[i];
            if (n.tick >= reach) continue;                          /* a note starting at the end would be heard for no time */
            if (note_end(&n) > reach) n.length = (int)(reach - n.tick);
            n.tick += (int)offset;
            nv[cn++] = n;
        }
        for (int i = 0; i < p->nevents; i++) {
            if (inclusive ? p->events[i].tick > reach : p->events[i].tick >= reach) continue;
            if (filtered && part_filter_blocks(&p->filter, &p->events[i])) continue;
            ev[ce] = p->events[i];
            ev[ce++].tick += (int)offset;
        }
    }
    if (fx) {
        int kn = 0, ke = 0;
        for (int i = 0; i < cn; i++) {
            Note n = nv[i];
            if (fx->length != 100) {                                    /* length first, as a share of the note */
                long scaled = ((long)n.length * fx->length + 50) / 100;
                n.length = scaled < 1 ? 1 : scaled > INT_MAX / 4 ? INT_MAX / 4 : (int)scaled;
            }
            long v = n.velocity;
            if (fx->compression != 100) v = (v * fx->compression + 50) / 100;
            v += fx->velocity;
            n.velocity = (uint8_t)(v < 1 ? 1 : v > 127 ? 127 : v);
            int pitch = n.pitch + fx->transpose;
            if (pitch < 0 || pitch > 127) continue;                     /* moved off the keyboard: not played */
            n.pitch = (uint8_t)pitch;
            long tick = (long)n.tick + fx->delay;
            if (tick < 0 || tick >= p->length) continue;                /* notes stay inside their part */
            n.tick = (int)tick;
            if (note_end(&n) > p->length) n.length = p->length - n.tick;
            nv[kn++] = n;
        }
        for (int i = 0; i < ce; i++) {
            long tick = (long)ev[i].tick + fx->delay;
            if (tick < 0 || tick > p->length) continue;
            ev[ke] = ev[i];
            ev[ke++].tick = (int)tick;
        }
        cn = kn;
        ce = ke;
    }
    *notes = nv; *nn = cn; *evs = ev; *ne = ce;
    return 1;
}

int part_flatten(Part *p) { return part_bake(p, NULL); }

int part_bake(Part *p, const PlayEffect *fx) {
    Note *notes; Event *evs; int nn, ne;
    if (!played_content(p, fx, 0, &notes, &nn, &evs, &ne)) return 0;
    free(p->notes); free(p->events);
    p->notes = notes; p->nnotes = p->cnotes = nn;
    p->events = evs; p->nevents = p->cevents = ne;
    p->loop_len = 0;
    return 1;
}

int part_messages(const Part *p, Event **out, int *n) { return part_messages_fx(p, NULL, out, n); }

void play_effect(const PlayParams *track, const PlayParams *part, PlayEffect *out) {
    int tc = track && track->compression ? track->compression : 100, pc = part && part->compression ? part->compression : 100;
    int tl = track && track->length ? track->length : 100, pl = part && part->length ? part->length : 100;
    out->transpose = (track ? track->transpose : 0) + (part ? part->transpose : 0);
    out->velocity = (track ? track->velocity : 0) + (part ? part->velocity : 0);
    out->delay = (track ? track->delay : 0) + (part ? part->delay : 0);
    out->compression = (int)(((long)tc * pc + 50) / 100);
    out->length = (int)(((long)tl * pl + 50) / 100);
    if (out->compression < 1) out->compression = 1;
    if (out->length < 1) out->length = 1;
}

int song_part_messages(const Song *s, int track, int part, Event **out, int *n) {
    const Track *t = &s->tracks[track];
    PlayEffect fx;
    play_effect(&t->play, &t->parts[part].play, &fx);
    if (!part_messages_fx(&t->parts[part], &fx, out, n)) return 0;
    Event patch[128];
    int np = song_patch_events(s, track, part, patch, 128);
    if (np == 0) return 1;
    /* Bank, program and volume go first, ahead of everything else at the part's start (not delayed: they set the instrument
     * up). Even a part with no notes sends them: that is how a blank part changes the patch. */
    Event *all = malloc((size_t)(np + *n) * sizeof *all);
    if (!all) { free(*out); *out = NULL; *n = 0; return 0; }
    memcpy(all, patch, (size_t)np * sizeof *all);
    if (*n) memcpy(all + np, *out, (size_t)*n * sizeof *all);
    free(*out);
    *out = all;
    *n += np;
    return 1;
}

int part_messages_fx(const Part *p, const PlayEffect *fx, Event **out, int *n) {
    Note *notes; Event *evs; int nn, ne;
    *out = NULL;
    *n = 0;
    if (!played_content(p, fx, 1, &notes, &nn, &evs, &ne)) return 0;
    int count = ne + 2 * nn;
    if (count == 0) { free(notes); free(evs); return 1; }
    Item *items = malloc((size_t)count * sizeof *items);
    Event *res = malloc((size_t)count * sizeof *res);
    if (!items || !res) { free(items); free(res); free(notes); free(evs); return 0; }

    int k = 0;
    for (int i = 0; i < ne; i++, k++)
        items[k] = (Item){evs[i].tick, 1, k, evs[i]};
    for (int i = 0; i < nn; i++) {
        const Note *nt = &notes[i];
        items[k] = (Item){nt->tick, 2, k, {nt->tick, 3, {(uint8_t)(0x90 | nt->channel), nt->pitch, nt->velocity}}};
        k++;
        int end = note_end(nt);
        items[k] = (Item){end, 0, k, {end, 3, {(uint8_t)(0x80 | nt->channel), nt->pitch, 0}}};
        k++;
    }
    free(notes);
    free(evs);
    qsort(items, (size_t)count, sizeof *items, cmp_item);
    for (int i = 0; i < count; i++) {
        res[i] = items[i].e;
        res[i].tick = items[i].tick;
    }
    free(items);
    *out = res;
    *n = count;
    return 1;
}

typedef struct { int tick, seq, track; Event e; } AbsItem;

static int cmp_abs(const void *a, const void *b) {
    const AbsItem *x = a, *y = b;
    if (x->tick != y->tick) return x->tick < y->tick ? -1 : 1;
    return x->seq < y->seq ? -1 : (x->seq > y->seq);
}

/* A track sounds unless it or a folder around it is muted; while anything is soloed, only the soloed tracks and what is inside a soloed folder do. */
int track_audible(const Song *s, int track) {
    if (track < 0 || track >= s->ntracks) return 0;
    int any_solo = 0, in_solo = s->tracks[track].solo != 0, depth = s->tracks[track].depth;
    if (s->tracks[track].mute) return 0;
    for (int i = 0; i < s->ntracks; i++) if (s->tracks[i].solo) any_solo = 1;
    for (int i = track - 1; i >= 0 && depth > 0; i--) {                       /* the folders around it: the nearest one above at each shallower depth */
        if (s->tracks[i].depth >= depth) continue;
        depth = s->tracks[i].depth;
        if (s->tracks[i].mute) return 0;
        if (s->tracks[i].solo) in_solo = 1;
    }
    return any_solo ? in_solo : 1;
}

int song_events_tagged(const Song *s, int audible_only, TaggedEvent **out, int *n) {
    *out = NULL;
    *n = 0;
    AbsItem *items = NULL;
    int k = 0, cap = 0;
    for (int i = 0; i < s->ntracks; i++) {
        if (audible_only && !track_audible(s, i)) continue;
        int first = k;
        for (int j = 0; j < s->tracks[i].nparts; j++) {
            const Part *p = &s->tracks[i].parts[j];
            Event *msgs;
            int count;
            if (p->mute) continue;                                  /* playback only: part_messages (and so a saved file) still has it */
            if (!song_part_messages(s, i, j, &msgs, &count)) { free(items); return 0; }
            if (k + count > cap) {                                  /* a looped part can be many times its stored size */
                int want = cap ? cap : 256;
                while (want < k + count) want *= 2;
                AbsItem *grown = realloc(items, (size_t)want * sizeof *items);
                if (!grown) { free(msgs); free(items); return 0; }
                items = grown;
                cap = want;
            }
            for (int m = 0; m < count; m++, k++) {
                items[k].tick = p->start + msgs[m].tick;
                items[k].seq = k;
                items[k].track = i;
                items[k].e = msgs[m];
                items[k].e.tick = items[k].tick;
                if (s->tracks[i].drum) drum_map_apply(&s->drum_map, &items[k].e);     /* what a Drum Track plays, not what it stores */
            }
            free(msgs);
        }
        if (swing_active(&s->tracks[i]))                            /* live swing: what plays is the track's pairs of steps stretched (see swing.h); the notes stay put */
            for (int m = first; m < k; m++) items[m].tick = items[m].e.tick = swing_track_tick(s, i, items[m].tick);
        if (duck_active(s, i)) {                                    /* the duck: its controller stream takes the place of the track's own (see duck.h) */
            Event *own = malloc((size_t)(k - first + 1) * sizeof *own), *gen = NULL;
            int ngen = 0, replace = 0;
            if (!own) { free(items); return 0; }
            for (int m = first; m < k; m++) own[m - first] = items[m].e;
            int ok = duck_events(s, i, own, k - first, duck_min_gap(s, i), &gen, &ngen, &replace);
            free(own);
            if (!ok) { free(items); return 0; }
            if (replace) {
                int cc = duck_cc(&s->tracks[i].duck), keep = first;
                for (int m = first; m < k; m++) {
                    const Event *e = &items[m].e;
                    if (e->len >= 3 && (e->b[0] & 0xF0) == 0xB0 && e->b[1] == cc) continue;
                    items[keep] = items[m];
                    items[keep].seq = keep;                          /* seq keeps the order of the list: renumber after the gap */
                    keep++;
                }
                k = keep;
                if (k + ngen > cap) {
                    int want = cap ? cap : 256;
                    while (want < k + ngen) want *= 2;
                    AbsItem *grown = realloc(items, (size_t)want * sizeof *items);
                    if (!grown) { free(gen); free(items); return 0; }
                    items = grown;
                    cap = want;
                }
                for (int g = 0; g < ngen; g++, k++) {
                    items[k] = (AbsItem){gen[g].tick, INT_MAX - ngen + g, i, gen[g]};  /* after the notes of the same tick: a trigger is never held up by the controllers sent beside it */
                }
            }
            free(gen);
        }
    }
    if (k == 0) { free(items); return 1; }
    qsort(items, (size_t)k, sizeof *items, cmp_abs);
    TaggedEvent *res = malloc((size_t)k * sizeof *res);
    if (!res) { free(items); return 0; }
    for (int i = 0; i < k; i++) res[i] = (TaggedEvent){items[i].e, items[i].track};
    free(items);
    *out = res;
    *n = k;
    return 1;
}

int song_events_absolute(const Song *s, Event **out, int *n) {
    TaggedEvent *tagged;
    *out = NULL;
    if (!song_events_tagged(s, 1, &tagged, n)) return 0;
    if (*n == 0) { free(tagged); return 1; }
    Event *res = malloc((size_t)*n * sizeof *res);
    if (!res) { free(tagged); *n = 0; return 0; }
    for (int i = 0; i < *n; i++) res[i] = tagged[i].e;
    free(tagged);
    *out = res;
    return 1;
}

/* -- tempo map ------------------------------------------------------------- */

double song_seconds_per_tick(const Song *s, double bpm) {
    if (bpm <= 0) bpm = DEFAULT_BPM;
    return 60.0 / (bpm * s->ppqn);
}

/* Does the change at i glide to the next one (and is there a span to glide over)? */
static int gliding(const Song *s, int i) {
    return i + 1 < s->ntempos && s->tempos[i].ramp && s->tempos[i + 1].tick > s->tempos[i].tick && fabs(s->tempos[i + 1].bpm - s->tempos[i].bpm) > 1e-9;
}

/* Seconds from `from` ticks to `to` ticks into change i's span. A glide changes the tempo in a straight line from this change's to the next's, so the
 * time is the integral of 60 / (bpm * ppqn) over the ticks: a logarithm. */
static double span_seconds(const Song *s, int i, double from, double to) {
    if (!gliding(s, i)) return (to - from) * song_seconds_per_tick(s, s->tempos[i].bpm);
    double b0 = s->tempos[i].bpm, k = (s->tempos[i + 1].bpm - b0) / (s->tempos[i + 1].tick - s->tempos[i].tick);
    return 60.0 / s->ppqn * log((b0 + k * to) / (b0 + k * from)) / k;
}

double song_seconds_at(const Song *s, double tick) {
    if (s->ntempos == 0) return tick * song_seconds_per_tick(s, DEFAULT_BPM);
    double seconds = 0.0, remaining = tick;
    for (int i = 0; i < s->ntempos; i++) {
        if (remaining <= 0) break;
        double span = remaining;
        if (i + 1 < s->ntempos) {
            double room = s->tempos[i + 1].tick - s->tempos[i].tick;
            if (room < span) span = room;
        }
        if (span <= 0) continue;
        seconds += span_seconds(s, i, 0, span);
        remaining -= span;
    }
    return seconds;
}

double song_bpm_at(const Song *s, int tick) {
    double bpm = DEFAULT_BPM;
    for (int i = 0; i < s->ntempos && s->tempos[i].tick <= tick; i++) {
        bpm = s->tempos[i].bpm;
        if (gliding(s, i) && tick < s->tempos[i + 1].tick)
            bpm += (s->tempos[i + 1].bpm - bpm) * (tick - s->tempos[i].tick) / (double)(s->tempos[i + 1].tick - s->tempos[i].tick);
    }
    return bpm;
}

double song_tick_at(const Song *s, double seconds) {
    if (s->ntempos == 0) return seconds / song_seconds_per_tick(s, DEFAULT_BPM);
    double elapsed = 0.0;
    for (int i = 0; i < s->ntempos; i++) {
        double rate = song_seconds_per_tick(s, s->tempos[i].bpm);
        if (i + 1 >= s->ntempos) return s->tempos[i].tick + (seconds - elapsed) / rate;
        double ticks = s->tempos[i + 1].tick - s->tempos[i].tick, span = span_seconds(s, i, 0, ticks);
        if (seconds < elapsed + span) {
            if (!gliding(s, i)) return s->tempos[i].tick + (seconds - elapsed) / rate;
            double b0 = s->tempos[i].bpm, k = (s->tempos[i + 1].bpm - b0) / ticks;       /* the inverse of span_seconds: bpm grows as exp(k t ppqn / 60) */
            return s->tempos[i].tick + (b0 * exp(k * (seconds - elapsed) * s->ppqn / 60.0) - b0) / k;
        }
        elapsed += span;
    }
    return 0.0;
}

const char *fade_curve_name(int curve) {
    static const char *const names[FADE_CURVES] = {"Linear", "Equal power", "Fast", "Slow", "S-curve"};
    return curve >= 0 && curve < FADE_CURVES ? names[curve] : names[0];
}

const char *auto_mode_name(int mode) {
    static const char *const names[AUTO_MODES] = {"Read", "Touch", "Latch", "Write"};
    return mode >= 0 && mode < AUTO_MODES ? names[mode] : names[0];
}
