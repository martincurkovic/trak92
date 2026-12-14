#include "bars.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

#define TICK_CAP (INT_MAX / 2)

int sig_valid(int num, int den) {
    if (num < 1 || num > SIG_MAX_NUM) return 0;
    return den == 1 || den == 2 || den == 4 || den == 8 || den == 16 || den == 32;
}

int sig_beat_ticks(int ppqn, int den) {
    int t = den > 0 ? ppqn * 4 / den : ppqn;
    return t < 1 ? 1 : t;
}

/* The i-th signature of the song, the implied 4/4 when it has none. */
static Signature sig_at(const Song *s, int i) { return s->nsigs ? s->sigs[i] : (Signature){0, 4, 4}; }
static int sig_count(const Song *s) { return s->nsigs ? s->nsigs : 1; }
static long bar_len(const Song *s, Signature g) { return (long)g.num * sig_beat_ticks(s->ppqn, g.den); }

void song_bar_at(const Song *s, int tick, BarPos *out) {
    if (tick < 0) tick = 0;
    long start = 0;
    int n = sig_count(s);
    for (int i = 0; i < n; i++) {
        Signature g = sig_at(s, i);
        long bl = bar_len(s, g), end = LONG_MAX;
        if (i + 1 < n) end = start + (long)(sig_at(s, i + 1).bar - g.bar) * bl;
        if (tick < end || i + 1 == n) {
            long bars = (tick - start) / bl, within = (tick - start) % bl;
            int bt = sig_beat_ticks(s->ppqn, g.den);
            out->bar = g.bar + (int)bars;
            out->beat = (int)(within / bt);
            out->tick = (int)(within % bt);
            out->bar_start = (int)(start + bars * bl);
            out->bar_ticks = (int)bl;
            out->beat_ticks = bt;
            out->num = g.num;
            out->den = g.den;
            return;
        }
        start = end;
    }
}

int song_bar_start(const Song *s, int bar) {
    if (bar <= 0) return 0;
    long start = 0;
    int n = sig_count(s);
    for (int i = 0; i < n; i++) {
        Signature g = sig_at(s, i);
        long bl = bar_len(s, g);
        if (i + 1 == n || bar < sig_at(s, i + 1).bar) {
            long at = start + (long)(bar - g.bar) * bl;
            return at > TICK_CAP ? TICK_CAP : (int)at;
        }
        start += (long)(sig_at(s, i + 1).bar - g.bar) * bl;
    }
    return 0;
}

int song_bar_ticks(const Song *s, int bar) {
    int n = sig_count(s), at = 0;
    for (int i = 0; i < n && sig_at(s, i).bar <= bar; i++) at = i;
    return (int)bar_len(s, sig_at(s, at));
}

int song_bar_floor(const Song *s, int tick) {
    BarPos p;
    song_bar_at(s, tick, &p);
    return p.bar_start;
}

void song_pos_text(const Song *s, int tick, char *buf, int size) {
    BarPos p;
    song_bar_at(s, tick, &p);
    snprintf(buf, (size_t)size, "%d.%d.%d", p.bar + 1, p.beat + 1, p.tick);
}

int song_sig_index_at(const Song *s, int bar) {
    int at = -1;
    for (int i = 0; i < s->nsigs && s->sigs[i].bar <= bar; i++) at = i;
    return at;
}

int song_set_signature(Song *s, int bar, int num, int den) {
    if (!sig_valid(num, den) || bar < 0) return 0;
    if (s->nsigs == 0) s->sigs[s->nsigs++] = (Signature){0, 4, 4};              /* the opening 4/4 the song had all along */
    for (int i = 0; i < s->nsigs; i++)
        if (s->sigs[i].bar == bar) { s->sigs[i].num = num; s->sigs[i].den = den; return 1; }
    if (s->nsigs >= SIG_MAX) return 0;
    int at = s->nsigs;
    while (at > 0 && s->sigs[at - 1].bar > bar) at--;
    memmove(&s->sigs[at + 1], &s->sigs[at], (size_t)(s->nsigs - at) * sizeof *s->sigs);
    s->sigs[at] = (Signature){bar, num, den};
    s->nsigs++;
    return 1;
}

int song_remove_signature(Song *s, int index) {
    if (index < 1 || index >= s->nsigs) return 0;
    memmove(&s->sigs[index], &s->sigs[index + 1], (size_t)(s->nsigs - index - 1) * sizeof *s->sigs);
    s->nsigs--;
    return 1;
}
