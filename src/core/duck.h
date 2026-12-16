/* The duck: a track's level dips each time something triggers it and recovers along a curve, the way a pad pumps under a kick through a
 * sidechain compressor. Trak92 has no audio, so the duck is a controller (volume, CC 7, or expression, CC 11) sent on the track's channels
 * while it plays. It is generated from the song when the schedule is built and never stored, so it follows tempo changes, seeks, loops and live
 * edits. The design and the reasons are in NOTES.md (the duck). No SDL, no UI.
 *
 * The level is a pure function of the song position and the triggers (duck_level). The controller sent is the track's own value of that
 * controller (what its parts set, else `base`) multiplied by the level; the track's own events of that controller are replaced by that stream, never
 * changed in the song. */
#ifndef CORE_DUCK_H
#define CORE_DUCK_H

#include "model.h"

#define DUCK_MIN_GAP 0.010          /* seconds between a track's samples of a dip, alone on its port (the first and last points of a dip ignore it) */
#define DUCK_PORT_RATE 120.0        /* the controller messages a second all the ducks of one output share: a DIN cable carries about a thousand, and notes need room */
#define DUCK_STEPS 32               /* samples of a dip, at most */
#define DUCK_MIN_STEP 2             /* a sample is sent only when the value moved this much */

/* 1 if the track's duck does anything: an amount, and a source that exists (a track source is another track). */
int  duck_active(const Song *s, int track);
int  duck_cc(const DuckSettings *d);                   /* 7 or 11 */
int  duck_base(const DuckSettings *d);                 /* the level used where the track has no controller data of its own */
const char *duck_shape_name(int shape);
const char *duck_grid_name(int grid);
const char *duck_release_name(int release);
/* How long a dip lasts, in ticks (the shape can lengthen it). */
int  duck_release_ticks(const Song *s, const DuckSettings *d);

/* The dip at x (0 at the trigger, 1 at the end of the release): 1 falling to 0. */
double duck_envelope(int shape, double x);
/* The level, 1.0 (free) to 1 - amount/100 (ducked), at `tick`, given the triggers (sorted). Overlapping dips take the deeper. */
double duck_level(const DuckSettings *d, int release_ticks, const int *triggers, int n, double tick);
/* The ticks at which the track is triggered: sorted, one each. Caller frees *out. 0 on out-of-memory. */
int  duck_triggers(const Song *s, int track, int **out, int *n);

/* The controller events the duck sends for `track`, sorted by tick; `min_gap` is the least time in seconds between the samples of a dip on one channel (see duck_min_gap). `own` are the track's own played events in absolute ticks (any order): the
 * controller of the duck among them is the base the level scales. *replace says the caller must drop its own events of that controller (the
 * result carries them, scaled); it is 0, and nothing is returned, when the duck would not move anything (not active, or no triggers). Caller
 * frees *out. 0 on out-of-memory. */
int  duck_events(const Song *s, int track, const Event *own, int nown, double min_gap, Event **out, int *n, int *replace);
/* The gap between samples that keeps the ducks sharing this track's output within DUCK_PORT_RATE (never less than DUCK_MIN_GAP): the ducked tracks that
 * play to the same port divide the budget. A track that sends on several channels divides it again (duck_events does that). */
double duck_min_gap(const Song *s, int track);

/* The messages that put a track's controller `cc` back to the level it has at `tick` without the duck: its own last value there, else the duck's
 * `base`, one per channel it uses (so a stopped or switched-off duck leaves nothing quiet). Up to 16 in `out`; the number. */
int  duck_restore(const Song *s, int track, int cc, int tick, Event out[16]);

#endif
