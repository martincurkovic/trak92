/* Controller lanes: the data a part holds besides notes, seen one kind at a time as a row of values over time (Key Edit's lane
 * under the grid). Pure: a Part in, a Part changed. Everything lives in Part.events as raw channel-voice bytes, so playback, the
 * .mtk and SMF need nothing new.
 *
 * A Lane names one kind: velocity (the notes' own, not stored as events), a continuous controller by number, pitch bend,
 * channel pressure, or program change. Events of the kind on any channel belong to the lane; a new one takes the channel it is given. */
#ifndef CORE_LANES_H
#define CORE_LANES_H

#include "model.h"

typedef enum { LANE_VELOCITY, LANE_CONTROLLER, LANE_BEND, LANE_PRESSURE, LANE_PROGRAM } LaneKind;
typedef struct { LaneKind kind; int cc; } Lane;       /* cc: the controller number (0-127), for LANE_CONTROLLER only */

#define BEND_CENTER 8192

/* The largest value: 127, or 16383 for pitch bend (centre BEND_CENTER). */
int  lane_max(Lane l);
/* 1 if the event belongs to the lane (LANE_VELOCITY has no events: always 0). */
int  lane_matches(Lane l, const Event *e);
/* The event's value (a bend's 14 bits joined). */
int  lane_value(const Event *e);
/* A new event of the lane's kind; the value is held within 0 .. lane_max. */
Event lane_event(Lane l, int channel, int tick, int value);
/* "Vel", "Bend", "Press", "Mod" (1), "Vol" (7), "Pan" (10), "Expr" (11), "Sust" (64), or "CC 21", into out (size >= 8). */
void lane_name(Lane l, char *out, size_t size);
/* A longer name for menus: "Mod Wheel (1)". */
void lane_long_name(Lane l, char *out, size_t size);

/* The lanes the Arrange page can show under a MIDI track's name (its automation view): Volume, Pan, Mod Wheel, Expression, Sustain, Pitch Bend, Channel Pressure, Reverb, Chorus.
 * lane_auto(0) is Volume, so a zeroed track shows it. */
int  lane_auto_count(void);
Lane lane_auto(int index);

/* The index of the lane's event nearest `tick` and within `slop` ticks of it, or -1. */
int  lane_find(const Part *p, Lane l, int tick, int slop);
/* Set the lane's value at `tick`: change the lane's event there if there is one (keeping its channel), else add one on `channel`.
 * Returns 1 if the part changed, 0 if nothing did (the value was already there) and -1 if out of memory. */
int  lane_set(Part *p, Lane l, int channel, int tick, int value);
/* Remove the event at `index`. Returns 1 if there was one. Indices after it shift down. */
int  lane_remove(Part *p, int index);
/* Replace the lane's events from `t0` to `t1` (inclusive) with a straight ramp from v0 to v1, one event every `step` ticks on the
 * multiples of step from t0; the first and the last always get one. Returns how many events it set or added, -1 on out of memory. */
int  lane_ramp(Part *p, Lane l, int channel, int t0, int v0, int t1, int v1, int step);

#endif
