/* What the Track Info pane and the Mixer both draw and compute the same way, in one place: a level meter's ballistics and its ladder of blocks, and how a pan and a volume read. */
#ifndef MIXVIEW_H
#define MIXVIEW_H

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "chrome.h"

#define METER_FLOOR -60.0f
#define METER_FALL 30.0f              /* dB a second the bar falls at */
#define METER_HOLD_S 1.2              /* how long a peak is held before it falls too */

static inline float meter_db_of(float peak) { return peak > 1e-6f ? 20.0f * log10f(peak) : -120.0f; }

/* One channel's meter for a peak (1.0 is full scale) since the last draw, `dt` seconds after it, at time `now`: the level jumps up to a louder peak and falls 30 dB a second; the held
 * peak stays 1.2 s and then falls to the level. */
static inline void meter_follow(float *db, float *hold, double *hold_at, float peak, double now, float dt) {
    float level = meter_db_of(peak);
    *db = level > *db ? level : *db - METER_FALL * dt;
    if (*db < -120.0f) *db = -120.0f;
    if (level >= *hold) { *hold = level; *hold_at = now; }
    else if (now - *hold_at > METER_HOLD_S) {
        *hold -= METER_FALL * dt;
        if (*hold < *db) *hold = *db;
    }
}

/* One bar of a meter as a ladder of little blocks from `bottom` up to `top`: the ones at or below `level_y` are black while the level is above the floor, and one at `hold_y`. */
static inline void meter_ladder(Pen *pen, int x, int w, int top, int bottom, int level_y, int level_on, int hold_y, int hold_on) {
    for (int sy = bottom; sy >= top; sy -= 4) {
        Rect seg = rect_make(x, sy - 2, w, 3);
        int lit = level_on && level_y <= sy, held = hold_on && abs(hold_y - sy) <= 1;
        pen_fillr(pen, seg, lit || held ? BLACK : WHITE);
        if (!lit && !held) pen_frame(pen, seg, BLACK);
    }
}

/* A pan as it reads: C, L12, R40 (`centre` is the value in the middle: 0 for an audio pan, 64 for a MIDI one). */
static inline void pan_name(int v, int centre, char *out, size_t size) {
    int d = v - centre;
    if (d == 0) snprintf(out, size, "C");
    else snprintf(out, size, "%c%d", d < 0 ? 'L' : 'R', d < 0 ? -d : d);
}

/* An audio volume in tenths of a dB as it reads; -inf at the bottom. */
static inline void volume_name(int tenths, char *out, size_t size) {
    if (tenths <= -600) snprintf(out, size, "-inf dB");
    else snprintf(out, size, "%+.1f dB", tenths / 10.0);
}

#endif
