/* Live swing: a track plays its notes with every second step of a grid pushed later, as the song plays. The notes stay where they were put: the editors
 * show the straight grid, and only the schedule (what plays) is swung. Commit Swing writes it into the notes. A track has a grid (1/8, 1/16 or 1/32 note;
 * off) and an amount: 50 percent is straight, 66 the triplet feel, SWING_MAX the most.
 *
 * Time within each pair of steps is stretched, not just nudged: the first step grows so the second begins `amount` percent of the way through the pair,
 * and the second shrinks to end where it did, so a note on any line, or between lines, moves smoothly and notes that end on the pair line still do. The
 * pairs start at the bar line, so a bar of an odd number of steps leaves its last step alone. See DUCK_PLAN.md's sibling notes in NOTES.md. No SDL. */
#ifndef CORE_SWING_H
#define CORE_SWING_H

#include "model.h"

#define SWING_MIN 50
#define SWING_MAX 74

enum { SWING_OFF, SWING_8, SWING_16, SWING_32, SWING_GRIDS };          /* a track's swing grid (Track.swing_grid): off is zero */

const char *swing_grid_name(int grid);                                  /* "Off", "1/8"... */
int  swing_grid_ticks(const Song *s, int grid);                         /* one step in ticks, 0 for off */
/* 1 if the track swings: a grid, and an amount above straight. */
int  swing_active(const Track *t);
/* Where a tick plays when the grid is swung by `amount` (never earlier than `tick`). */
int  swing_warp(const Song *s, int grid, int amount, int tick);
/* The same for track `track` of the song (the tick itself if it does not swing). */
int  swing_track_tick(const Song *s, int track, int tick);

/* Commit Swing: write the track's swing into its notes and events (parts are flattened first, so a looped part's repeats move too), then the
 * track no longer swings. A note's start and end both move, so its length follows. Returns how many notes and events moved, or -1 on
 * out-of-memory (the track is then as it was). */
int  swing_commit(Song *s, int track);

#endif
