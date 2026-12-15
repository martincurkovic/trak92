#include "clocksync.h"

#include <math.h>
#include <string.h>

void clocksync_init(ClockSync *c, int ppqn) { clocksync_reset(c, ppqn); }

void clocksync_reset(ClockSync *c, int ppqn) {
    memset(c, 0, sizeof *c);
    c->ppqn = ppqn > 0 ? ppqn : 480;
}

static double per_pulse(const ClockSync *c) { return c->ppqn / 24.0; }

ClockAction clocksync_message(ClockSync *c, double time, const uint8_t *msg, int len) {
    if (len < 2) return CS_NONE;
    switch (msg[0]) {
    case 0xF2:                                                 /* Song Position: sixteenth notes */
        if (len >= 3) c->locate_tick = (double)(((msg[2] & 0x7F) << 7) | (msg[1] & 0x7F)) * c->ppqn / 4.0;
        return CS_NONE;
    case 0xFA:                                                 /* Start: from the beginning */
        c->locate_tick = 0;
        c->running = 1;
        c->waiting = 1;
        return CS_NONE;                                        /* the first clock is the moment; until it comes there is nothing to do */
    case 0xFB:
        c->running = 1;
        c->waiting = 1;
        return CS_NONE;
    case 0xFC: {
        int was = c->running;
        c->running = 0;
        c->waiting = 0;
        return was ? CS_STOP : CS_NONE;
    }
    case 0xF8: {
        double dt = c->last_time > 0 ? time - c->last_time : 0;
        if (dt > 0 && dt < 0.25) {                             /* a gap longer than that is a stop, a pause or a lost clock, not a tempo */
            c->samples++;                                      /* a plain average while the first quarter note comes in, then a slow follow */
            c->period = c->samples == 1 ? dt : c->period + (dt - c->period) * (c->samples <= 24 ? 1.0 / c->samples : 1.0 / 24);
        }
        c->last_time = time;
        c->pulses++;
        if (!c->running) return CS_NONE;
        if (c->waiting) {                                      /* this clock is where the master began */
            c->waiting = 0;
            c->tick = c->locate_tick;
            c->start_time = time;
            return CS_START;
        }
        c->tick += per_pulse(c);
        return CS_NONE;
    }
    default: return CS_NONE;
    }
}

double clocksync_bpm(const ClockSync *c) { return c->period > 0 ? 60.0 / (c->period * 24.0) : 0.0; }

double clocksync_tick_at(const ClockSync *c, double time) {
    if (!c->running || c->waiting) return 0;
    if (c->period <= 0 || time <= c->last_time) return c->tick;
    double ahead = (time - c->last_time) / c->period;
    return c->tick + (ahead > 1.0 ? 1.0 : ahead) * per_pulse(c);       /* the next clock is due within a period: no further */
}

double clocksync_start_tick(const ClockSync *c) { return c->locate_tick; }
