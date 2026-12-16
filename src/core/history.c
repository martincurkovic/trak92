#include "history.h"

#include <stdlib.h>
#include <string.h>

void history_init(History *h, int limit) {
    memset(h, 0, sizeof *h);
    h->limit = limit > 0 ? limit : HISTORY_LIMIT;
    h->budget = HISTORY_BYTES;
}

static void free_stack(Song **stack, int *n, int *cap) {
    for (int i = 0; i < *n; i++) song_free(&(*stack)[i]);
    free(*stack);
    *stack = NULL;
    *n = *cap = 0;
}

void history_free(History *h) {
    free_stack(&h->past, &h->npast, &h->cpast);
    free_stack(&h->future, &h->nfuture, &h->cfuture);
}

int history_can_undo(const History *h) { return h->npast > 0; }
int history_can_redo(const History *h) { return h->nfuture > 0; }

static int push_clone(Song **stack, int *n, int *cap, const Song *song) {
    if (*n == *cap) {
        int next = *cap ? *cap * 2 : 8;
        Song *p = realloc(*stack, (size_t)next * sizeof *p);
        if (!p) return 0;
        *stack = p;
        *cap = next;
    }
    if (!song_clone(&(*stack)[*n], song)) return 0;
    (*n)++;
    return 1;
}

int history_push(History *h, const Song *song) {
    if (!push_clone(&h->past, &h->npast, &h->cpast, song)) return 0;
    if (h->npast > h->limit) {                       /* drop the oldest */
        song_free(&h->past[0]);
        memmove(&h->past[0], &h->past[1], (size_t)(h->npast - 1) * sizeof *h->past);
        h->npast--;
    }
    for (int i = 0; i < h->nfuture; i++) song_free(&h->future[i]);
    h->nfuture = 0;
    size_t total = 0;                                 /* a song so big that 64 steps of it would be too much: the oldest go until it fits, but the last few always stay */
    for (int i = 0; i < h->npast; i++) total += song_bytes(&h->past[i]);
    while (h->npast > HISTORY_KEEP && total > h->budget) {
        total -= song_bytes(&h->past[0]);
        song_free(&h->past[0]);
        memmove(&h->past[0], &h->past[1], (size_t)(h->npast - 1) * sizeof *h->past);
        h->npast--;
    }
    h->edits++;
    return 1;
}

void history_drop_last(History *h) {
    if (h->npast) { song_free(&h->past[--h->npast]); h->edits--; }
}

int history_undo(History *h, Song *song) {
    if (!h->npast) return 0;
    if (!push_clone(&h->future, &h->nfuture, &h->cfuture, song)) return 0;
    song_free(song);
    *song = h->past[--h->npast];
    h->edits++;
    return 1;
}

int history_redo(History *h, Song *song) {
    if (!h->nfuture) return 0;
    if (!push_clone(&h->past, &h->npast, &h->cpast, song)) return 0;
    song_free(song);
    *song = h->future[--h->nfuture];
    h->edits++;
    return 1;
}
