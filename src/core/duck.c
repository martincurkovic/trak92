#include "duck.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "bars.h"
#include "drummap.h"
#include "swing.h"

static const double RELEASE_BEATS[DUCK_RELEASES] = {1.0, 0.5, 0.25, 2.0, 4.0};      /* in quarter notes */
static const int GRID_DIV[DUCK_GRIDS] = {4, 8, 16};

int duck_cc(const DuckSettings *d) { return d->cc11 ? 11 : 7; }
int duck_base(const DuckSettings *d) {
    if (d->base >= 1 && d->base <= 127) return d->base;
    return d->cc11 ? 127 : 100;
}

const char *duck_shape_name(int shape) {
    static const char *const names[DUCK_SHAPES] = {"Pump", "Hard", "Smooth", "Slow"};
    return shape >= 0 && shape < DUCK_SHAPES ? names[shape] : "";
}
const char *duck_grid_name(int grid) {
    static const char *const names[DUCK_GRIDS] = {"1/4", "1/8", "1/16"};
    return grid >= 0 && grid < DUCK_GRIDS ? names[grid] : "";
}
const char *duck_release_name(int release) {
    static const char *const names[DUCK_RELEASES] = {"1/4", "1/8", "1/16", "1/2", "1"};
    return release >= 0 && release < DUCK_RELEASES ? names[release] : "";
}

int duck_active(const Song *s, int track) {
    if (track < 0 || track >= s->ntracks) return 0;
    const DuckSettings *d = &s->tracks[track].duck;
    if (d->amount <= 0) return 0;
    if (d->source == DUCK_GRID) return 1;
    return d->source == DUCK_TRACK && d->track >= 0 && d->track < s->ntracks && d->track != track;
}

int duck_release_ticks(const Song *s, const DuckSettings *d) {
    int r = d->release >= 0 && d->release < DUCK_RELEASES ? d->release : 0;
    double beats = RELEASE_BEATS[r] * (d->shape == DUCK_SLOW ? 2.0 : 1.0);
    int ticks = (int)lround(beats * s->ppqn);
    return ticks < 1 ? 1 : ticks;
}

double duck_envelope(int shape, double x) {
    if (x <= 0) return 1.0;
    if (x >= 1) return 0.0;
    switch (shape) {
    case DUCK_HARD: case DUCK_SLOW: return 1.0 - x;
    case DUCK_SMOOTH: return 0.5 * (1.0 + cos(M_PI * x));
    default: {                                                       /* the pump: falls away fast, then eases */
        double tail = exp(-4.0);
        return (exp(-4.0 * x) - tail) / (1.0 - tail);
    }
    }
}

double duck_level(const DuckSettings *d, int release_ticks, const int *trig, int n, double tick) {
    int lo = 0, hi = n;                                             /* the first trigger after tick */
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (trig[mid] <= tick) lo = mid + 1; else hi = mid;
    }
    double deepest = 0.0;
    for (int i = lo - 1; i >= 0 && tick - trig[i] < release_ticks; i--) {
        double e = duck_envelope(d->shape, (tick - trig[i]) / release_ticks);
        if (e > deepest) deepest = e;
    }
    int amount = d->amount < 0 ? 0 : d->amount > 100 ? 100 : d->amount;
    return 1.0 - amount / 100.0 * deepest;
}

static int cmp_int(const void *a, const void *b) {
    int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}

static int unique_sorted(int *v, int n) {
    qsort(v, (size_t)n, sizeof *v, cmp_int);
    int k = 0;
    for (int i = 0; i < n; i++) if (k == 0 || v[i] != v[k - 1]) v[k++] = v[i];
    return k;
}

int duck_triggers(const Song *s, int track, int **out, int *n) {
    *out = NULL;
    *n = 0;
    if (!duck_active(s, track)) return 1;
    const DuckSettings *d = &s->tracks[track].duck;
    int cap = 256, k = 0;
    int *v = malloc((size_t)cap * sizeof *v);
    if (!v) return 0;
#define ADD(t) do { if (k == cap) { cap *= 2; int *g = realloc(v, (size_t)cap * sizeof *v); if (!g) { free(v); return 0; } v = g; } v[k++] = (t); } while (0)
    if (d->source == DUCK_GRID) {
        int len = song_length_ticks(s);
        int div = GRID_DIV[d->grid >= 0 && d->grid < DUCK_GRIDS ? d->grid : 0];
        int step = s->ppqn * 4 / div;
        if (step < 1) step = 1;
        for (int bar = 0;; bar++) {
            int start = song_bar_start(s, bar), end = start + song_bar_ticks(s, bar);
            if (start >= len || end <= start) break;
            for (int t = start; t < end && t < len; t += step) ADD(t);
        }
    } else {
        const Track *src = &s->tracks[d->track];
        for (int j = 0; j < src->nparts; j++) {                       /* a muted track or part still triggers: that is a sidechain */
            Event *msgs;
            int count;
            if (!song_part_messages(s, d->track, j, &msgs, &count)) { free(v); return 0; }
            for (int m = 0; m < count; m++) {
                Event e = msgs[m];
                if (e.len < 3 || (e.b[0] & 0xF0) != 0x90 || e.b[2] == 0) continue;
                if (src->drum) drum_map_apply(&s->drum_map, &e);        /* the pitch it is played with */
                if (d->pitch > 0 && e.b[1] != d->pitch - 1) continue;
                ADD(swing_track_tick(s, d->track, src->parts[j].start + msgs[m].tick));     /* when it is heard */
            }
            free(msgs);
        }
    }
#undef ADD
    *n = unique_sorted(v, k);
    if (*n == 0) { free(v); v = NULL; }
    *out = v;
    return 1;
}

/* -- the controller stream -------------------------------------------------------------------------------------------------- */

typedef struct { int tick; unsigned char edge, base; } Cand;             /* edge: a trigger or the end of a dip; base: the track's own value changes */


typedef struct { int seq; Event e; } OutItem;
static int cmp_out(const void *a, const void *b) {
    const OutItem *x = a, *y = b;
    if (x->e.tick != y->e.tick) return x->e.tick < y->e.tick ? -1 : 1;
    return (x->seq > y->seq) - (x->seq < y->seq);
}


double duck_min_gap(const Song *s, int track) {
    int sharing = 0;
    for (int t = 0; t < s->ntracks; t++)
        if (duck_active(s, t) && strcmp(s->tracks[t].port, s->tracks[track].port) == 0) sharing++;
    double gap = (sharing > 0 ? sharing : 1) / DUCK_PORT_RATE;
    return gap < DUCK_MIN_GAP ? DUCK_MIN_GAP : gap;
}

int duck_events(const Song *s, int track, const Event *own, int nown, double min_gap, Event **out, int *n, int *replace) {
    *out = NULL;
    *n = 0;
    *replace = 0;
    int *trig, ntrig;
    if (!duck_active(s, track)) return 1;
    if (!duck_triggers(s, track, &trig, &ntrig)) return 0;
    if (ntrig == 0) { free(trig); return 1; }
    const DuckSettings *d = &s->tracks[track].duck;
    int cc = duck_cc(d), base0 = duck_base(d), release = duck_release_ticks(s, d);

    /* the channels the track uses, and its own values of the controller, in time order (stable: the last at a tick wins) */
    unsigned channels = 0;
    Event *base = malloc((size_t)(nown > 0 ? nown : 1) * sizeof *base);
    int nbase = 0;
    if (!base) { free(trig); return 0; }
    for (int i = 0; i < nown; i++) {
        channels |= 1u << (own[i].b[0] & 15);
        if (own[i].len >= 3 && (own[i].b[0] & 0xF0) == 0xB0 && own[i].b[1] == cc) base[nbase++] = own[i];
    }
    if (!channels) channels = 1u << (s->tracks[track].channel & 15);
    int nchannels = 0;
    for (int ch = 0; ch < 16; ch++) if (channels & (1u << ch)) nchannels++;
    double gap = (min_gap > 0 ? min_gap : DUCK_MIN_GAP) * nchannels;          /* each channel is a stream of its own on the same wire */
    for (int i = 1; i < nbase; i++)                                         /* insertion sort by tick, which keeps equal ticks in order */
        for (int j = i; j > 0 && base[j - 1].tick > base[j].tick; j--) { Event t = base[j]; base[j] = base[j - 1]; base[j - 1] = t; }

    /* the ticks worth looking at: each trigger, the end of its dip, a grid of points along the dips (global, so dips that overlap share them), and every
     * change of the track's own value. Each is a sorted run, merged here without a sort. */
    int stride = release / DUCK_STEPS;
    if (stride < 1) stride = 1;
    int ngrid = 0, gcap = 256, cursor = -1;
    int *grid = malloc((size_t)gcap * sizeof *grid);
    if (!grid) { free(base); free(trig); return 0; }
    for (int i = 0; i < ntrig; i++) {
        int from = trig[i] > cursor ? trig[i] : cursor + 1;
        int first = (from + stride - 1) / stride * stride;
        for (int t = first; t < trig[i] + release; t += stride) {
            if (ngrid == gcap) {
                gcap *= 2;
                int *g = realloc(grid, (size_t)gcap * sizeof *grid);
                if (!g) { free(grid); free(base); free(trig); return 0; }
                grid = g;
            }
            grid[ngrid++] = t;
            cursor = t;
        }
    }
    Cand *cand = malloc((size_t)(1 + nbase + ngrid + 2 * ntrig) * sizeof *cand);
    if (!cand) { free(grid); free(base); free(trig); return 0; }
    int nc = 0, gi = 0, ti = 0, ei = 0, bi0 = 0, seeded = 0;
    for (;;) {
        long tick = LONG_MAX;
        if (!seeded) tick = 0;
        if (gi < ngrid && grid[gi] < tick) tick = grid[gi];
        if (ti < ntrig && trig[ti] < tick) tick = trig[ti];
        if (ei < ntrig && trig[ei] + release < tick) tick = trig[ei] + release;
        if (bi0 < nbase && base[bi0].tick < tick) tick = base[bi0].tick;
        if (tick == LONG_MAX) break;
        Cand c = {(int)tick, 0, 0};
        if (!seeded && tick == 0) seeded = 1;
        while (gi < ngrid && grid[gi] == tick) gi++;
        while (ti < ntrig && trig[ti] == tick) { ti++; c.edge = 1; }
        while (ei < ntrig && trig[ei] + release == tick) { ei++; c.edge = 1; }
        while (bi0 < nbase && base[bi0].tick == tick) { bi0++; c.base = 1; }
        cand[nc++] = c;
    }
    free(grid);

    int cap = 64, no = 0;
    OutItem *res = malloc((size_t)cap * sizeof *res);
    if (!res) { free(cand); free(base); free(trig); return 0; }
    for (int ch = 0; ch < 16; ch++) {
        if (!(channels & (1u << ch))) continue;
        int bi = 0, last = -1, bvalue = base0;
        double last_seconds = 0;
        for (int c = 0; c < nc; c++) {
            int tick = cand[c].tick;
            while (bi < nbase && base[bi].tick <= tick) {
                if ((base[bi].b[0] & 15) == ch) bvalue = base[bi].b[2] & 127;
                bi++;
            }
            int v = (int)lround(bvalue * duck_level(d, release, trig, ntrig, tick));
            v = v < 0 ? 0 : v > 127 ? 127 : v;
            int send;
            double seconds = 0;
            if (last < 0) send = 1;                                           /* the first: where the level starts */
            else if (v == last) send = 0;
            else if (cand[c].edge || cand[c].base) send = 1;
            else if (abs(v - last) < DUCK_MIN_STEP) send = 0;
            else send = (seconds = song_seconds_at(s, tick)) - last_seconds >= gap;     /* (the tempo map is only walked for a sample that could be sent) */
            if (!send) continue;
            if (!seconds) seconds = song_seconds_at(s, tick);
            if (no == cap) {
                cap *= 2;
                OutItem *g = realloc(res, (size_t)cap * sizeof *res);
                if (!g) { free(res); free(cand); free(base); free(trig); return 0; }
                res = g;
            }
            res[no].seq = no;
            res[no].e = (Event){tick, 3, {(uint8_t)(0xB0 | ch), (uint8_t)cc, (uint8_t)v}};
            no++;
            last = v;
            last_seconds = seconds;
        }
    }
    qsort(res, (size_t)no, sizeof *res, cmp_out);
    Event *events = malloc((size_t)(no ? no : 1) * sizeof *events);
    if (!events) { free(res); free(cand); free(base); free(trig); return 0; }
    for (int i = 0; i < no; i++) events[i] = res[i].e;
    free(res);
    free(cand);
    free(base);
    free(trig);
    *out = events;
    *n = no;
    *replace = 1;
    return 1;
}

int duck_restore(const Song *s, int track, int cc, int tick, Event out[16]) {
    if (track < 0 || track >= s->ntracks) return 0;
    const Track *tr = &s->tracks[track];
    int value[16], at[16];
    unsigned channels = 0;
    for (int c = 0; c < 16; c++) { value[c] = duck_base(&tr->duck); at[c] = -1; }
    for (int j = 0; j < tr->nparts; j++) {
        Event *msgs;
        int count;
        if (tr->parts[j].mute) continue;
        if (!song_part_messages(s, track, j, &msgs, &count)) return 0;
        for (int m = 0; m < count; m++) {
            const Event *e = &msgs[m];
            int ch = e->b[0] & 15, t = tr->parts[j].start + e->tick;
            channels |= 1u << ch;
            if (e->len >= 3 && (e->b[0] & 0xF0) == 0xB0 && e->b[1] == cc && t <= tick && t >= at[ch]) { value[ch] = e->b[2] & 127; at[ch] = t; }
        }
        free(msgs);
    }
    if (!channels) channels = 1u << (tr->channel & 15);
    int n = 0;
    for (int c = 0; c < 16; c++)
        if (channels & (1u << c)) out[n++] = (Event){tick, 3, {(uint8_t)(0xB0 | c), (uint8_t)cc, (uint8_t)value[c]}};
    return n;
}
