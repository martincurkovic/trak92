/* Note-level operations on a Part. They mutate in place; the caller snapshots the
 * song first (history_push), so undo is a copy rather than a command log.
 *
 * Notes are addressed by index into part->notes. An index is only good until the
 * notes are next added to or removed from, which is why editors re-validate theirs. */
#ifndef CORE_EDITING_H
#define CORE_EDITING_H

#include "model.h"

#define EDIT_GRID 120            /* ticks: a sixteenth at 480 ppqn */

int editing_clamp_pitch(int pitch);
/* Round to the nearest grid line; exact halves go to the even line (so 60 -> 0,
 * 180 -> 240), as Python's round() did. */
int editing_snap(int tick, int grid);
/* The note covering this tick and pitch, latest-starting wins; -1 if none. The
 * window is half-open: [tick, end). */
int editing_note_at(const Part *p, int tick, int pitch);
/* Appends a note (tick >= 0, length >= 1, pitch clamped). Returns its index, or -1 on out-of-memory. */
int editing_insert_note(Part *p, int tick, int pitch, int length, int velocity, int channel);
/* Removes notes[index]; the notes after it move down. 0 if out of range. */
int editing_remove_note(Part *p, int index);

/* Apply to the listed notes, or to every note if indices is NULL. Return how many changed. */
int editing_transpose(Part *p, int semitones, const int *indices, int n);
int editing_nudge(Part *p, int ticks, const int *indices, int n);
/* Snap every note start to the grid (and, if lengths, lengths to at least one grid step). */
int editing_quantize(Part *p, int grid, int lengths);

#endif
