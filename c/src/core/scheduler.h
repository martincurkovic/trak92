/* Turning a song into timed messages, and getting them out on time.
 *
 * Two rules, carried over from the Python prototype:
 *   - Never schedule from the UI thread: one dispatcher thread, monotonic clock.
 *   - Do not trust sleep() to land on time: sleep until shortly before the
 *     target, then spin the last stretch.
 */
#ifndef CORE_SCHEDULER_H
#define CORE_SCHEDULER_H

#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>

#include "model.h"

/* Seconds before the due time at which the dispatcher stops sleeping and spins. */
#define DISPATCH_SPIN 0.0005
/* Seconds early to send. 0: C has no interpreter overhead to absorb. */
#define DISPATCH_EARLY 0.0

typedef struct { double seconds; Event msg; int seq; } Timed;
typedef struct { Timed *items; int n, cap; } Schedule;

/* Messages from start_tick on, in seconds relative to start_tick. 1 on success. */
int  schedule_build(const Song *song, int start_tick, Schedule *out);
/* Metronome: a click on every beat in [start_tick, end_tick), accented on bar 1. */
int  schedule_add_clicks(Schedule *s, const Song *song, int start_tick, int end_tick);
void schedule_sort(Schedule *s);       /* stable, by seconds */
void schedule_free(Schedule *s);

/* Monotonic seconds. The only clock the dispatcher and transport use. */
double clock_now(void);

typedef void (*SinkFn)(void *ud, const uint8_t *msg, int len);

typedef struct Dispatcher {
    SinkFn sink;
    void *sink_ud;
    Schedule schedule;
    double origin;
    pthread_t thread;
    int started;
    atomic_int stop_flag;
    atomic_int done;
} Dispatcher;

void dispatcher_init(Dispatcher *d, SinkFn sink, void *ud);
/* Takes ownership of *schedule (it is zeroed). origin is a clock_now() value. */
int  dispatcher_start(Dispatcher *d, Schedule *schedule, double origin);
void dispatcher_stop(Dispatcher *d);   /* ask the thread to stop; does not wait */
void dispatcher_join(Dispatcher *d);   /* wait for the thread and free its schedule */
int  dispatcher_running(Dispatcher *d);

#endif
