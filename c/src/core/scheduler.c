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

static void *dispatch_thread(void *arg) {
    Dispatcher *d = arg;
#ifdef __APPLE__
    /* Timing is this thread's whole job: ask for interactive priority so a busy
     * desktop does not delay it, and so it stays off the slow efficiency cores. */
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    realtime_policy();
#endif
    const Timed *items = d->schedule.items;
    int count = d->schedule.n, index = 0;
    while (index < count && !atomic_load(&d->stop_flag)) {
        double due = d->origin + items[index].seconds;
        double now = clock_now();
        if (now >= due - DISPATCH_EARLY) {
            d->sink(d->sink_ud, items[index].msg.b, items[index].msg.len);
            index++;
            continue;
        }
        double wait = due - now - DISPATCH_EARLY - DISPATCH_SPIN;
        if (wait > 0) {
            /* Sleep in short slices so stop is noticed within ~2 ms. */
            sleep_seconds(wait < 0.002 ? wait : 0.002);
        } else {
            while (clock_now() < due - DISPATCH_EARLY && !atomic_load(&d->stop_flag)) {}
        }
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
    if (d->started) return 0;                 /* join first */
    d->schedule = *schedule;
    memset(schedule, 0, sizeof *schedule);
    d->origin = origin;
    atomic_store(&d->stop_flag, 0);
    atomic_store(&d->done, 0);
    if (pthread_create(&d->thread, NULL, dispatch_thread, d) != 0) {
        schedule_free(&d->schedule);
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
}
