/* Following another machine's MIDI clock. Pure: messages with their arrival times in, an estimate of where the master is out. No MIDI driver,
 * no song, no transport; the app feeds it from the clock input and decides what to do with what it says.
 *
 * The master sends 24 Timing Clocks (0xF8) to a quarter note, Start (0xFA) to begin at its beginning, Song Position (0xF2, in sixteenths) and
 * Continue (0xFB) to carry on from somewhere, and Stop (0xFC). The clock is the first one after Start or Continue that is the position the master
 * began at; each one after that is one 24th of a quarter note further. How fast the master goes is how far apart the clocks come. */
#ifndef CORE_CLOCKSYNC_H
#define CORE_CLOCKSYNC_H

#include <stdint.h>

typedef enum { CS_NONE, CS_START, CS_STOP } ClockAction;

typedef struct {
    int ppqn;                  /* the song's ticks to a quarter note: positions are in them */
    int running;               /* between Start / Continue and Stop */
    int waiting;               /* started, but its first clock has not come yet */
    double locate_tick;        /* where Start or Continue will begin: 0, or what a Song Position set */
    double tick;               /* the master's position at the last clock, in ticks */
    double last_time;          /* when that clock arrived (0: none yet) */
    double period;             /* seconds between clocks, smoothed (0: not known yet) */
    int pulses;                /* clocks heard */
    int samples;               /* gaps between them that went into the period */
    double start_time;         /* when the clock that began this run arrived */
} ClockSync;

void clocksync_init(ClockSync *c, int ppqn);
/* One message from the clock input (as the inbox holds it: len 2 {status, 0} or 3 {0xF2, lsb, msb}) heard at `time`. Returns what the app should do about it:
 * CS_START: the master has begun, at clocksync_start_tick() (act on the first clock, which has now arrived); CS_STOP: it has stopped. */
ClockAction clocksync_message(ClockSync *c, double time, const uint8_t *msg, int len);
/* The master's tempo in quarter notes a minute, or 0 until two clocks have been heard. */
double clocksync_bpm(const ClockSync *c);
/* Where the master is at `time`, in ticks, going on from its last clock at its present speed (never more than a clock ahead). 0 if it is not running. */
double clocksync_tick_at(const ClockSync *c, double time);
/* The tick the run that has just started began at. */
double clocksync_start_tick(const ClockSync *c);
/* Forget the speed and position (a new input, or the song's resolution changed). */
void clocksync_reset(ClockSync *c, int ppqn);

#endif
