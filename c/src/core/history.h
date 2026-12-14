/* Snapshot undo. Deep-copying the song on every edit is wasteful in theory and
 * cheap in practice (a few thousand events copy in well under a millisecond),
 * and it removes every class of bug that command-based undo brings. */
#ifndef CORE_HISTORY_H
#define CORE_HISTORY_H

#include "model.h"

#define HISTORY_LIMIT 64

typedef struct {
    Song *past; int npast, cpast;
    Song *future; int nfuture, cfuture;
    int limit;
    unsigned edits;     /* changes on every push, undo and redo: "has the song changed since I looked?" */
} History;

void history_init(History *h, int limit);       /* limit <= 0: HISTORY_LIMIT */
void history_free(History *h);
int  history_can_undo(const History *h);
int  history_can_redo(const History *h);
/* Record the state *before* a change. Clears redo. 1 on success. */
int  history_push(History *h, const Song *song);
/* Forget the newest snapshot (for an edit that turned out to change nothing). */
void history_drop_last(History *h);
/* Replace *song with the previous / next state, saving the current one for the
 * other direction. 0 (and *song untouched) if there is nothing to do. */
int  history_undo(History *h, Song *song);
int  history_redo(History *h, Song *song);

#endif
