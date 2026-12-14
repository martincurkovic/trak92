#include "scheduler.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#include <pthread/qos.h>
#endif

double clock_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static int cmp_timed(const void *a, const void *b) {
    const Timed *x = a, *y = b;
    if (x->seconds != y->seconds) return x->seconds < y->seconds ? -1 : 1;
    return (x->seq > y->seq) - (x->seq < y->seq);
}

void schedule_sort(Schedule *s) {
    for (int i = 0; i < s->n; i++) s->items[i].seq = i;
    qsort(s->items, (size_t)s->n, sizeof *s->items, cmp_timed);
}

void schedule_free(Schedule *s) {
    free(s->items);
    memset(s, 0, sizeof *s);
}

static int push(Schedule *s, double seconds, Event e) {
    if (s->n == s->cap) {
        int cap = s->cap ? s->cap * 2 : 256;
        Timed *p = realloc(s->items, (size_t)cap * sizeof *p);
        if (!p) return 0;
        s->items = p;
        s->cap = cap;
    }
    s->items[s->n] = (Timed){seconds, e, s->n};
    s->n++;
    return 1;
}

int schedule_build(const Song *song, int start_tick, Schedule *out) {
    memset(out, 0, sizeof *out);
    Event *events;
    int n;
    if (!song_events_absolute(song, &events, &n)) return 0;
    double origin = song_seconds_at(song, start_tick);
    for (int i = 0; i < n; i++) {
        if (events[i].tick < start_tick) continue;
        if (!push(out, song_seconds_at(song, events[i].tick) - origin, events[i])) {
            free(events);
            schedule_free(out);
            return 0;
        }
    }
    free(events);
    return 1;
}

int schedule_build_range(const Song *song, int from_tick, int to_tick, Schedule *out) {
    memset(out, 0, sizeof *out);
    Event *events;
    int n;
    if (!song_events_absolute(song, &events, &n)) return 0;
    double origin = song_seconds_at(song, from_tick);
    int held[16][128];                        /* notes sounding inside the range */
    memset(held, 0, sizeof held);
    int bounded = to_tick >= 0;
    for (int i = 0; i < n; i++) {
        const Event *e = &events[i];
        if (e->tick < from_tick) continue;
        if (bounded && e->tick >= to_tick) break;                 /* sorted by time */
        if (!push(out, song_seconds_at(song, e->tick) - origin, *e)) goto fail;
        if (e->len >= 3 && (e->b[0] & 0xF0) == 0x90 && e->b[2] > 0) held[e->b[0] & 15][e->b[1] & 127]++;
        else if (e->len >= 2 && ((e->b[0] & 0xF0) == 0x80 || ((e->b[0] & 0xF0) == 0x90 && e->len >= 3 && e->b[2] == 0))) {
            int *h = &held[e->b[0] & 15][e->b[1] & 127];
            if (*h > 0) (*h)--;
        }
    }
    if (bounded) {
        double end = song_seconds_at(song, to_tick) - origin;
        for (int c = 0; c < 16; c++)
            for (int p = 0; p < 128; p++)
                for (int k = 0; k < held[c][p]; k++) {
                    Event off = {to_tick, 3, {(uint8_t)(0x80 | c), (uint8_t)p, 0}};
                    if (!push(out, end, off)) goto fail;
                }
    }
    free(events);
    return 1;
fail:
    free(events);
    schedule_free(out);
    return 0;
}

int schedule_add_precount(Schedule *s, const Song *song, int start_tick, int bars, double *pre_roll) {
    *pre_roll = 0.0;
    if (bars <= 0) return 1;
    int beats = bars * 4;
    double beat = song_seconds_per_tick(song, song_bpm_at(song, start_tick)) * song->ppqn;
    for (int i = 0; i < beats; i++) {
        int accent = i % 4 == 0;
        Event e = {start_tick, 3, {0x99, (uint8_t)(accent ? 76 : 77), (uint8_t)(accent ? 112 : 72)}};
        if (!push(s, -(beats - i) * beat, e)) return 0;
    }
    *pre_roll = beats * beat;
    return 1;
}

void schedule_shift(Schedule *s, double seconds) {
    for (int i = 0; i < s->n; i++) s->items[i].seconds += seconds;
}

int schedule_add_clicks(Schedule *s, const Song *song, int start_tick, int end_tick) {
    int ppqn = song->ppqn;
    double origin = song_seconds_at(song, start_tick);
    for (int tick = (start_tick / ppqn) * ppqn; tick < end_tick; tick += ppqn) {
        if (tick < start_tick) continue;
        int accent = tick % (ppqn * 4) == 0;
        Event e = {tick, 3, {0x99, (uint8_t)(accent ? 76 : 77), (uint8_t)(accent ? 112 : 72)}};
        if (!push(s, song_seconds_at(song, tick) - origin, e)) return 0;
    }
    return 1;
}

/* -- dispatcher ----------------------------------------------------------- */

static void sleep_seconds(double s) {
#ifdef __APPLE__
    /* mach_wait_until wakes on an absolute deadline with far less slack than
     * nanosleep, which the kernel is free to coalesce with other timers. */
    static mach_timebase_info_data_t tb;
    if (tb.denom == 0) mach_timebase_info(&tb);
    uint64_t ticks = (uint64_t)(s * 1e9) * tb.denom / tb.numer;
    mach_wait_until(mach_absolute_time() + ticks);
    return;
#else
    struct timespec ts;
    ts.tv_sec = (time_t)s;
    ts.tv_nsec = (long)((s - (double)ts.tv_sec) * 1e9);
    nanosleep(&ts, NULL);
#endif
}

#ifdef __APPLE__
/* Real-time scheduling, as CoreAudio's own threads use: when this thread wakes it
 * runs at once instead of queueing behind ordinary work. The budget below is
 * what the kernel will guarantee per period; it is mostly asleep, so it is cheap. */
static void realtime_policy(void) {
    mach_timebase_info_data_t tb;
    mach_timebase_info(&tb);
    uint64_t ms = 1000000ull * tb.denom / tb.numer;          /* one millisecond in mach ticks */
    thread_time_constraint_policy_data_t policy = {
        .period = (uint32_t)(2 * ms),
        .computation = (uint32_t)(ms / 2),
        .constraint = (uint32_t)(1 * ms),
        .preemptible = 1,
    };
    thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_TIME_CONSTRAINT_POLICY,
                      (thread_policy_t)&policy, THREAD_TIME_CONSTRAINT_POLICY_COUNT);
}
#endif

/* Sleep until `due` (a clock_now value), spinning the last stretch. 0 if stopped first. */
static int wait_until(Dispatcher *d, double due) {
    for (;;) {
        if (atomic_load(&d->stop_flag)) return 0;
        double now = clock_now();
        if (now >= due - DISPATCH_EARLY) return 1;
        double wait = due - now - DISPATCH_EARLY - DISPATCH_SPIN;
        /* Sleep in short slices so stop is noticed within ~2 ms; inside the spin margin, just loop. */
        if (wait > 0) sleep_seconds(wait < 0.002 ? wait : 0.002);
    }
}

/* Send every item at origin + its time. 0 if stopped first. */
static int run_pass(Dispatcher *d, const Timed *items, int count, double origin) {
    for (int i = 0; i < count; i++) {
        if (!wait_until(d, origin + items[i].seconds)) return 0;
        d->sink(d->sink_ud, items[i].msg.b, items[i].msg.len);
    }
    return 1;
}

static void *dispatch_thread(void *arg) {
    Dispatcher *d = arg;
#ifdef __APPLE__
    /* Timing is this thread's whole job: ask for interactive priority so a busy
     * desktop does not delay it, and so it stays off the slow efficiency cores. */
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    realtime_policy();
#endif
    if (run_pass(d, d->schedule.items, d->schedule.n, d->origin) && d->loop_len > 0) {
        /* Each pass is timed from the origin, so a pass that ran a little late cannot push the next. */
        double pass = d->origin + d->first_len;
        while (wait_until(d, pass) && run_pass(d, d->loop.items, d->loop.n, pass)) pass += d->loop_len;
    }
    atomic_store(&d->done, 1);
    return NULL;
}

void dispatcher_init(Dispatcher *d, SinkFn sink, void *ud) {
    memset(d, 0, sizeof *d);
    d->sink = sink;
    d->sink_ud = ud;
    atomic_init(&d->stop_flag, 0);
    atomic_init(&d->done, 1);
}

int dispatcher_running(Dispatcher *d) { return d->started && !atomic_load(&d->done); }

int dispatcher_start(Dispatcher *d, Schedule *schedule, double origin) {
    Schedule none = {0};
    return dispatcher_start_loop(d, schedule, &none, 0.0, 0.0, origin);
}

int dispatcher_start_loop(Dispatcher *d, Schedule *first, Schedule *loop,
                          double first_len, double loop_len, double origin) {
    if (d->started) return 0;                 /* join first */
    d->schedule = *first;
    d->loop = *loop;
    d->first_len = first_len;
    d->loop_len = loop_len;
    memset(first, 0, sizeof *first);
    memset(loop, 0, sizeof *loop);
    d->origin = origin;
    atomic_store(&d->stop_flag, 0);
    atomic_store(&d->done, 0);
    if (pthread_create(&d->thread, NULL, dispatch_thread, d) != 0) {
        schedule_free(&d->schedule);
        schedule_free(&d->loop);
        atomic_store(&d->done, 1);
        return 0;
    }
    d->started = 1;
    return 1;
}

void dispatcher_stop(Dispatcher *d) { atomic_store(&d->stop_flag, 1); }

void dispatcher_join(Dispatcher *d) {
    if (!d->started) return;
    pthread_join(d->thread, NULL);
    d->started = 0;
    schedule_free(&d->schedule);
    schedule_free(&d->loop);
}
