#include "quantize.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "editing.h"

const int NOTE_DIVISIONS[NOTE_VALUE_COUNT] = {1, 2, 4, 8, 16, 32, 64};

int note_value_ticks(NoteValue v, int ppqn) {
    int division = v.division > 0 ? v.division : 16;
    double ticks = ppqn * 4.0 / division;
    if (v.triplet) ticks = ticks * 2.0 / 3.0;
    else if (v.dotted) ticks = ticks * 1.5;
    int rounded = (int)lround(ticks);
    return rounded < 1 ? 1 : rounded;
}

void note_value_name(NoteValue v, char *out, size_t size) {
    snprintf(out, size, "1/%d%s", v.division > 0 ? v.division : 16, v.triplet ? "T" : v.dotted ? "." : "");
}

typedef struct { int tick, index; } Start;

static int by_tick(const void *a, const void *b) {
    const Start *x = a, *y = b;
    if (x->tick != y->tick) return x->tick < y->tick ? -1 : 1;
    return (x->index > y->index) - (x->index < y->index);
}

/* The notes to work on, with their starts, sorted by start. NULL on out-of-memory. */
static Start *collect(const Part *p, const int *indices, int n, int *count) {
    int total = indices ? n : p->nnotes;
    Start *list = malloc((size_t)(total > 0 ? total : 1) * sizeof *list);
    if (!list) return NULL;
    int m = 0;
    for (int i = 0; i < total; i++) {
        int k = indices ? indices[i] : i;
        if (k < 0 || k >= p->nnotes) continue;
        list[m++] = (Start){p->notes[k].tick, k};
    }
    qsort(list, (size_t)m, sizeof *list, by_tick);
    *count = m;
    return list;
}

static int move(Part *p, int index, int tick) {
    if (tick < 0) tick = 0;
    if (p->notes[index].tick == tick) return 0;
    p->notes[index].tick = tick;
    return 1;
}

int quantize_note_on(Part *p, int grid, const int *indices, int n) {
    if (grid <= 0) return 0;
    int changed = 0;
    for (int i = 0, total = indices ? n : p->nnotes; i < total; i++) {
        int k = indices ? indices[i] : i;
        if (k >= 0 && k < p->nnotes) changed += move(p, k, editing_snap(p->notes[k].tick, grid));
    }
    return changed;
}

int quantize_lengths(Part *p, int grid, const int *indices, int n) {
    if (grid <= 0) return 0;
    int changed = 0;
    for (int i = 0, total = indices ? n : p->nnotes; i < total; i++) {
        int k = indices ? indices[i] : i;
        if (k < 0 || k >= p->nnotes) continue;
        Note *note = &p->notes[k];
        int end = editing_snap(note->tick + note->length, grid);
        if (end <= note->tick) end = (note->tick / grid + 1) * grid;
        if (end - note->tick != note->length) { note->length = end - note->tick; changed++; }
    }
    return changed;
}

int quantize_fixed_length(Part *p, int grid, const int *indices, int n) {
    if (grid <= 0) return 0;
    int changed = 0;
    for (int i = 0, total = indices ? n : p->nnotes; i < total; i++) {
        int k = indices ? indices[i] : i;
        if (k >= 0 && k < p->nnotes && p->notes[k].length != grid) { p->notes[k].length = grid; changed++; }
    }
    return changed;
}

int quantize_swing(Part *p, int grid, int swing, const int *indices, int n) {
    if (grid <= 0) return 0;
    if (swing > SWING_MAX) swing = SWING_MAX;
    if (swing <= SWING_MIN) return 0;
    int delta = (int)lround(2.0 * grid * swing / 100.0) - grid, changed = 0;
    for (int i = 0, total = indices ? n : p->nnotes; i < total; i++) {
        int k = indices ? indices[i] : i;
        if (k >= 0 && k < p->nnotes && p->notes[k].tick % (2 * grid) == grid) changed += move(p, k, p->notes[k].tick + delta);
    }
    return changed;
}

int quantize_over(Part *p, int grid, int chord, const int *indices, int n) {
    if (grid <= 0) return 0;
    int count, changed = 0;
    Start *list = collect(p, indices, n, &count);
    if (!list) return 0;
    int window = grid / 4;                                        /* a chord: starts this close to its first note */
    if (window > chord) window = chord;
    for (int i = 0; i < count;) {
        int first = list[i].tick, j = i, sum = 0;
        while (j < count && list[j].tick - first <= window) { sum += list[j].tick; j++; }
        int target = editing_snap((int)lround((double)sum / (j - i)), grid);
        for (int k = i; k < j; k++) changed += move(p, list[k].index, target);
        i = j;
    }
    free(list);
    return changed;
}

int quantize_iterative(Part *p, int grid, int strength, int dont, const int *indices, int n) {
    if (grid <= 0 || strength <= 0) return 0;
    if (strength > 100) strength = 100;
    int changed = 0;
    for (int i = 0, total = indices ? n : p->nnotes; i < total; i++) {
        int k = indices ? indices[i] : i;
        if (k < 0 || k >= p->nnotes) continue;
        int tick = p->notes[k].tick, line = editing_snap(tick, grid);
        if (abs(line - tick) <= dont) continue;
        changed += move(p, k, tick + (int)lround((double)(line - tick) * strength / 100.0));
    }
    return changed;
}

typedef struct { int channel, pitch, tick, index; } Key;

static int by_key(const void *a, const void *b) {
    const Key *x = a, *y = b;
    if (x->channel != y->channel) return x->channel < y->channel ? -1 : 1;
    if (x->pitch != y->pitch) return x->pitch < y->pitch ? -1 : 1;
    if (x->tick != y->tick) return x->tick < y->tick ? -1 : 1;
    return (x->index > y->index) - (x->index < y->index);
}

int quantize_delete_doubles(Part *p) {
    if (p->nnotes < 2) return 0;
    Key *keys = malloc((size_t)p->nnotes * sizeof *keys);
    char *drop = calloc((size_t)p->nnotes, 1);
    if (!keys || !drop) { free(keys); free(drop); return 0; }
    for (int i = 0; i < p->nnotes; i++)
        keys[i] = (Key){p->notes[i].channel, p->notes[i].pitch, p->notes[i].tick, i};
    qsort(keys, (size_t)p->nnotes, sizeof *keys, by_key);
    int removed = 0;
    for (int i = 0; i < p->nnotes;) {
        int j = i + 1, keep = keys[i].index;
        while (j < p->nnotes && keys[j].channel == keys[i].channel && keys[j].pitch == keys[i].pitch &&
               keys[j].tick == keys[i].tick) {
            int other = keys[j].index;
            if (p->notes[other].length > p->notes[keep].length) {      /* the longest survives */
                drop[keep] = 1;
                keep = other;
            } else drop[other] = 1;
            removed++;
            j++;
        }
        i = j;
    }
    if (removed) {
        int out = 0;
        for (int i = 0; i < p->nnotes; i++) if (!drop[i]) p->notes[out++] = p->notes[i];
        p->nnotes = out;
    }
    free(keys);
    free(drop);
    return removed;
}

/* -- Undo Quantize ----------------------------------------------------------------------------------------------------------------- */

void qmem_free(QuantMemory *m) {
    free(m->e);
    *m = (QuantMemory){0};
}

static int same_note(const QuantEntry *e, int tick, const Note *n) {
    return e->tick == tick && e->pitch == n->pitch && e->channel == n->channel && e->length == n->length && e->velocity == n->velocity;
}

int qmem_record(QuantMemory *m, const Part *p, const int *before) {
    int old = m->n;                                                           /* only what was remembered before this call counts as already known */
    for (int i = 0; i < p->nnotes; i++) {
        const Note *n = &p->notes[i];
        if (n->tick == before[i]) continue;
        int found = -1, twin = 0;
        for (int j = 0; j < old; j++) {
            if (same_note(&m->e[j], before[i], n)) found = j;                 /* quantized before: its origin stays the first one */
            if (m->e[j].orig == before[i] && same_note(&m->e[j], n->tick, n)) twin = 1;
        }
        if (found >= 0) { m->e[found].tick = n->tick; continue; }
        if (twin) continue;
        if (m->n == m->cap) {
            int cap = m->cap ? m->cap * 2 : 32;
            QuantEntry *e = realloc(m->e, (size_t)cap * sizeof *e);
            if (!e) return 0;
            m->e = e;
            m->cap = cap;
        }
        m->e[m->n++] = (QuantEntry){n->tick, before[i], n->length, n->pitch, n->velocity, n->channel};
    }
    return 1;
}

int qmem_restore(QuantMemory *m, Part *p, const int *indices, int n) {
    int restored = 0;
    char *used = calloc((size_t)(p->nnotes > 0 ? p->nnotes : 1), 1);
    if (!used) return 0;
    for (int j = m->n - 1; j >= 0; j--) {
        int at = -1;
        for (int i = 0, total = indices ? n : p->nnotes; i < total && at < 0; i++) {
            int k = indices ? indices[i] : i;
            if (k >= 0 && k < p->nnotes && !used[k] && same_note(&m->e[j], p->notes[k].tick, &p->notes[k])) at = k;
        }
        if (at < 0) continue;
        p->notes[at].tick = m->e[j].orig;
        used[at] = 1;
        memmove(&m->e[j], &m->e[j + 1], (size_t)(m->n - j - 1) * sizeof *m->e);
        m->n--;
        restored++;
    }
    free(used);
    return restored;
}
