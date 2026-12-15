#include "swing.h"

#include <math.h>
#include <stdlib.h>

#include "bars.h"

const char *swing_grid_name(int grid) {
    static const char *const names[SWING_GRIDS] = {"Off", "1/8", "1/16", "1/32"};
    return grid >= 0 && grid < SWING_GRIDS ? names[grid] : "";
}

int swing_grid_ticks(const Song *s, int grid) {
    static const int denominator[SWING_GRIDS] = {0, 8, 16, 32};
    if (grid <= SWING_OFF || grid >= SWING_GRIDS) return 0;
    int t = s->ppqn * 4 / denominator[grid];
    return t < 1 ? 1 : t;
}

int swing_active(const Track *t) { return t->swing_grid > SWING_OFF && t->swing_grid < SWING_GRIDS && t->swing > SWING_MIN; }

int swing_warp(const Song *s, int grid, int amount, int tick) {
    int g = swing_grid_ticks(s, grid);
    if (g <= 0 || amount <= SWING_MIN || tick < 0) return tick;
    if (amount > SWING_MAX) amount = SWING_MAX;
    BarPos at;
    song_bar_at(s, tick, &at);
    int pos = tick - at.bar_start, pair = 2 * g;
    if (pos >= at.bar_ticks / pair * pair) return tick;                    /* the unpaired last step of a bar */
    int base = pos - pos % pair, r = pos % pair;
    double d = 2.0 * g * amount / 100.0;                                    /* where the second step begins, in the pair */
    double warped = r < g ? r * d / g : d + (r - g) * (pair - d) / g;
    return at.bar_start + base + (int)lround(warped);
}

int swing_track_tick(const Song *s, int track, int tick) {
    if (track < 0 || track >= s->ntracks || !swing_active(&s->tracks[track])) return tick;
    return swing_warp(s, s->tracks[track].swing_grid, s->tracks[track].swing, tick);
}

int swing_commit(Song *s, int track) {
    if (track < 0 || track >= s->ntracks) return 0;
    Track *t = &s->tracks[track];
    if (!swing_active(t)) return 0;
    int grid = t->swing_grid, amount = t->swing, moved = 0;
    for (int j = 0; j < t->nparts; j++)                                       /* first: anything that fails leaves the track as it was */
        if (!part_flatten(&t->parts[j])) return -1;
    for (int j = 0; j < t->nparts; j++) {
        Part *p = &t->parts[j];
        for (int i = 0; i < p->nnotes; i++) {
            Note *n = &p->notes[i];
            int on = swing_warp(s, grid, amount, p->start + n->tick), off = swing_warp(s, grid, amount, p->start + n->tick + n->length);
            int tick = on - p->start, length = off - on;
            if (tick >= p->length) tick = p->length - 1;                       /* a part plays only to its end: keep the note inside */
            if (tick < 0) tick = 0;
            if (length < 1) length = 1;
            if (tick != n->tick || length != n->length) moved++;
            n->tick = tick;
            n->length = length;
        }
        for (int i = 0; i < p->nevents; i++) {
            int tick = swing_warp(s, grid, amount, p->start + p->events[i].tick) - p->start;
            if (tick >= p->length) tick = p->length - 1;
            if (tick != p->events[i].tick) moved++;
            p->events[i].tick = tick;
        }
    }
    t->swing_grid = SWING_OFF;
    t->swing = 0;
    return moved;
}
