#include "scheduler.h"
#include <math.h>

#include "bars.h"

#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
__declspec(dllimport) void *__stdcall GetCurrentThread(void);
__declspec(dllimport) int __stdcall SetThreadPriority(void *thread, int priority);
__declspec(dllimport) unsigned __stdcall timeBeginPeriod(unsigned ms);       /* winmm */
#endif
#ifdef __APPLE__
#include <Availability.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#if defined(__has_include)
#if __has_include(<pthread/qos.h>)
#include <pthread/qos.h>
#define TRAK92_HAVE_QOS 1
#endif
#endif
#endif

double clock_now(void) {
#ifdef __APPLE__
#if defined(__MAC_OS_X_VERSION_MAX_ALLOWED) && __MAC_OS_X_VERSION_MAX_ALLOWED < 101200
    static mach_timebase_info_data_t tb;
    if (tb.denom == 0) mach_timebase_info(&tb);
    return (double)mach_absolute_time() * (double)tb.numer / (double)tb.denom * 1e-9;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
#endif
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
#endif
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

static int push(Schedule *s, double seconds, Event e, int track) {
    if (s->n == s->cap) {
        int cap = s->cap ? s->cap * 2 : 256;
        Timed *p = realloc(s->items, (size_t)cap * sizeof *p);
        if (!p) return 0;
        s->items = p;
        s->cap = cap;
    }
    s->items[s->n] = (Timed){seconds, e, s->n, track, 0};
    s->n++;
    return 1;
}

int schedule_build(const Song *song, int start_tick, Schedule *out) {
    return schedule_build_range(song, start_tick, -1, out);
}

static int is_note_on(const Event *e) { return e->len >= 3 && (e->b[0] & 0xF0) == 0x90 && e->b[2] > 0; }
static int is_note_off(const Event *e) {
    return e->len >= 2 && ((e->b[0] & 0xF0) == 0x80 || ((e->b[0] & 0xF0) == 0x90 && e->len >= 3 && e->b[2] == 0));
}

/* The latest state-setting message of each kind before `from_tick`, in the order they happened (so a bank
 * select still comes before its program change). */
static int add_chase(Schedule *out, const TaggedEvent *ev, int n, int from_tick) {
    int last_cc[16][128], last_other[16][3];                     /* program change, pitch bend, channel pressure */
    memset(last_cc, -1, sizeof last_cc);
    memset(last_other, -1, sizeof last_other);
    int end = 0;
    for (int i = 0; i < n && ev[i].e.tick < from_tick; i++, end = i) {
        const Event *e = &ev[i].e;
        int ch = e->b[0] & 15;
        switch (e->b[0] & 0xF0) {
        case 0xB0: if (e->len >= 3 && e->b[1] < 120) last_cc[ch][e->b[1]] = i; break;     /* 120 and up: channel mode */
        case 0xC0: last_other[ch][0] = i; break;
        case 0xE0: last_other[ch][1] = i; break;
        case 0xD0: last_other[ch][2] = i; break;
        default: break;
        }
    }
    if (end == 0) return 1;
    char *keep = calloc((size_t)end, 1);
    if (!keep) return 0;
    for (int c = 0; c < 16; c++) {
        for (int k = 0; k < 128; k++) if (last_cc[c][k] >= 0) keep[last_cc[c][k]] = 1;
        for (int k = 0; k < 3; k++) if (last_other[c][k] >= 0) keep[last_other[c][k]] = 1;
    }
    int ok = 1;
    for (int i = 0; i < end && ok; i++)
        if (keep[i]) {
            Event e = ev[i].e;
            e.tick = from_tick;
            ok = push(out, 0.0, e, ev[i].track);
        }
    free(keep);
    return ok;
}

int schedule_sounding(const Song *song, int from_tick, uint8_t *out) {
    memset(out, 0, (size_t)song->ntracks * 2048);
    TaggedEvent *events;
    int n;
    if (!song_events_tagged(song, 0, &events, &n)) return 0;
    for (int i = 0; i < n && events[i].e.tick < from_tick; i++) {
        const Event *e = &events[i].e;
        int t = events[i].track;
        if (t < 0 || t >= song->ntracks) continue;
        uint8_t *c = &out[(size_t)t * 2048 + (e->b[0] & 15) * 128 + (e->b[1] & 127)];
        if (is_note_on(e)) { if (*c < 255) (*c)++; }
        else if (is_note_off(e) && *c) (*c)--;
    }
    free(events);
    return 1;
}

int schedule_build_range(const Song *song, int from_tick, int to_tick, Schedule *out) {
    memset(out, 0, sizeof *out);
    TaggedEvent *events;
    int n;
    if (!song_events_tagged(song, 0, &events, &n)) return 0;
    double origin = song_seconds_at(song, from_tick);
    int held[16][128], held_track[16][128];                    /* notes sounding inside the range, and whose */
    memset(held, 0, sizeof held);
    memset(held_track, 0, sizeof held_track);
    int bounded = to_tick >= 0;
    if (from_tick > 0 && !add_chase(out, events, n, from_tick)) goto fail;
    for (int i = 0; i < n; i++) {
        const Event *e = &events[i].e;
        if (e->tick < from_tick) continue;
        if (bounded && e->tick >= to_tick) break;                 /* sorted by time */
        if (!push(out, song_seconds_at(song, e->tick) - origin, *e, events[i].track)) goto fail;
        if (is_note_on(e)) { held[e->b[0] & 15][e->b[1] & 127]++; held_track[e->b[0] & 15][e->b[1] & 127] = events[i].track; }
        else if (is_note_off(e)) {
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
                    if (!push(out, end, off, held_track[c][p])) goto fail;
                }
    }
    free(events);
    return 1;
fail:
    free(events);
    schedule_free(out);
    return 0;
}

int schedule_add_precount(Schedule *s, const Song *song, int start_tick, int bars, const ClickSettings *click,
                          double *pre_roll) {
    *pre_roll = 0.0;
    if (bars <= 0) return 1;
    ClickSettings c;
    if (click) c = *click; else click_settings_init(&c);
    BarPos at;                                              /* the count-in is bars of the signature where the take starts */
    song_bar_at(song, start_tick, &at);
    int beats = bars * at.num;
    double beat = song_seconds_per_tick(song, song_bpm_at(song, start_tick)) * at.beat_ticks;
    for (int i = 0; i < beats; i++) {
        int accent = i % at.num == 0;
        Event e = {start_tick, 3, {(uint8_t)(0x90 | c.channel), (uint8_t)(accent ? c.accent_note : c.note),
                                   (uint8_t)(accent ? c.accent_velocity : c.velocity)}};
        if (!push(s, -(beats - i) * beat, e, -1)) return 0;
        s->items[s->n - 1].accent = accent;
    }
    *pre_roll = beats * beat;
    return 1;
}

void schedule_scale(Schedule *s, double factor) {
    for (int i = 0; i < s->n; i++) s->items[i].seconds *= factor;
}

void schedule_shift(Schedule *s, double seconds) {
    for (int i = 0; i < s->n; i++) s->items[i].seconds += seconds;
}

int schedule_add_clicks(Schedule *s, const Song *song, int start_tick, int end_tick, const ClickSettings *click) {
    ClickSettings c;
    if (click) c = *click; else click_settings_init(&c);
    double origin = song_seconds_at(song, start_tick);
    BarPos at;
    song_bar_at(song, start_tick, &at);
    int tick = at.bar_start + at.beat * at.beat_ticks;      /* the beat start_tick is in, to step from; the click is the next one on */
    for (; tick < end_tick; tick += at.beat_ticks) {
        song_bar_at(song, tick, &at);                       /* the bar this beat is in: its signature sets the next step */
        if (tick < start_tick) continue;
        int accent = at.beat == 0;
        Event e = {tick, 3, {(uint8_t)(0x90 | c.channel), (uint8_t)(accent ? c.accent_note : c.note),
                             (uint8_t)(accent ? c.accent_velocity : c.velocity)}};
        if (!push(s, song_seconds_at(song, tick) - origin, e, -1)) return 0;
        s->items[s->n - 1].accent = accent;
    }
    return 1;
}

int schedule_add_clock(Schedule *s, const Song *song, int start_tick, int end_tick, int with_start) {
    double origin = song_seconds_at(song, start_tick);
    double step = song->ppqn / 24.0;
    if (with_start) {
        if (start_tick <= 0) {
            if (!push(s, 0.0, (Event){start_tick, 1, {0xFA, 0, 0}}, CLOCK_TRACK)) return 0;
        } else {
            int sixteenths = (int)(start_tick / (song->ppqn / 4.0));
            if (sixteenths > 16383) sixteenths = 16383;
            if (!push(s, 0.0, (Event){start_tick, 3, {0xF2, (uint8_t)(sixteenths & 0x7F), (uint8_t)((sixteenths >> 7) & 0x7F)}}, CLOCK_TRACK)) return 0;
            if (!push(s, 0.0, (Event){start_tick, 1, {0xFB, 0, 0}}, CLOCK_TRACK)) return 0;
        }
    }
    for (long k = (long)ceil(start_tick / step - 1e-9);; k++) {
        double tick = k * step;
        if (tick >= end_tick) break;
        if (!push(s, song_seconds_at(song, tick) - origin, (Event){(int)tick, 1, {0xF8, 0, 0}}, CLOCK_TRACK)) return 0;
    }
    return 1;
}

void click_settings_init(ClickSettings *c) {
    *c = (ClickSettings){9, 76, 112, 77, 72};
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

#ifdef _WIN32
/* The dispatcher is the one thread that must wake on time: the highest priority an ordinary program may ask for, and the system timer at 1 ms (it is 15.6 ms otherwise, which would make every
 * sleep that long; the dispatcher also spins the last stretch). */
static void realtime_policy(void) {
    timeBeginPeriod(1);
    SetThreadPriority(GetCurrentThread(), 15);                /* THREAD_PRIORITY_TIME_CRITICAL */
}
#endif

/* -- silencing tracks while playing -------------------------------------------------- */

#define HELD_PER_TRACK (16 * 128)

/* d->held holds, per track, channel and pitch, the notes started and not yet ended; the same amount again
 * after it counts notes whose start was skipped, so that their ending is skipped too. */
static uint8_t *skipped_of(Dispatcher *d, uint8_t *held_entry) { return held_entry + (size_t)d->nmute * HELD_PER_TRACK; }

/* Send a message that belongs to a track: to its own port if it has one, else to the default sink. */
static void send_for(Dispatcher *d, int track, const uint8_t *msg, int len) {
    if (track >= 0 && track < d->nroute && d->route[track].sink) d->route[track].sink(d->route[track].ud, msg, len);
    else d->sink(d->sink_ud, msg, len);
}

/* Messages held back so that a track whose hardware is quick sounds together with one whose hardware is slow: each waits `delay` seconds
 * after it was due. Kept in the order they were held (so one track's stay in order) and sent from the dispatcher thread, in its wait loop. */
#define PENDING_MAX 4096
typedef struct Delayed { double due; int track; uint8_t b[3]; int len; } Delayed;

static void send_now(Dispatcher *d, int track, const uint8_t *msg, int len) {
    if (track < 0) d->sink(d->sink_ud, msg, len);              /* the MIDI click */
    else send_for(d, track, msg, len);
}

/* Send what is due (all of it, if `all`), keeping the rest in order; the due time of the next one still held, or a very large number. */
static double flush_delayed(Dispatcher *d, double now, int all) {
    double next = 1e300;
    int keep = 0;
    for (int i = 0; i < d->npending; i++) {
        Delayed *h = &d->pending[i];
        if (all || h->due <= now + DISPATCH_EARLY) send_now(d, h->track, h->b, h->len);
        else { if (h->due < next) next = h->due; d->pending[keep++] = *h; }
    }
    d->npending = keep;
    return next;
}

static void send_after_delay(Dispatcher *d, int track, const uint8_t *msg, int len) {
    double wait = track < 0 ? d->click_delay : track < d->ndelay ? d->delay[track] : 0.0;
    if (wait > 0 && d->pending && d->npending < PENDING_MAX && len <= 3) {
        Delayed *h = &d->pending[d->npending++];
        h->due = clock_now() + wait;
        h->track = track;
        h->len = len;
        memcpy(h->b, msg, (size_t)len);
        return;
    }
    send_now(d, track, msg, len);
}

/* Release everything a track has sounding. Its scheduled endings will then be skipped. */
static void release_held(Dispatcher *d, int track) {
    int keep = 0;                                              /* what the track still had waiting to be sent is dropped: its notes would hang */
    for (int i = 0; i < d->npending; i++) if (d->pending[i].track != track) d->pending[keep++] = d->pending[i];
    d->npending = keep;
    uint8_t *h = d->held + (size_t)track * HELD_PER_TRACK;
    for (int ch = 0; ch < 16; ch++)
        for (int pitch = 0; pitch < 128; pitch++) {
            uint8_t *count = &h[ch * 128 + pitch];
            if (!*count) continue;
            uint8_t off[3] = {(uint8_t)(0x80 | ch), (uint8_t)pitch, 0};
            send_for(d, track, off, 3);
            uint8_t *skip = skipped_of(d, count);
            *skip = (uint8_t)(*skip + *count > 255 ? 255 : *skip + *count);
            *count = 0;
        }
}

/* Notice tracks silenced or restored since last time; a track that has just been silenced stops sounding. */
static void sync_mutes(Dispatcher *d) {
    for (int t = 0; t < d->nmute; t++) {
        uint8_t now = atomic_load(&d->mute[t]);
        if (now == d->seen[t]) continue;
        d->seen[t] = now;
        if (now) release_held(d, t);
    }
}

/* Send one message, unless its track is silenced. A note-off is always let through for a note that was
 * started, and a silenced track's note-on is never started. */
static void send_item(Dispatcher *d, const Timed *it) {
    int t = it->track;
    if (t == CLOCK_TRACK) { d->sink(d->sink_ud, it->msg.b, it->msg.len); return; }       /* MIDI clock: the default output, on time */
    if (t < 0) {                                              /* the click: no track, so no mute applies; MIDI, beep or both */
        if (atomic_load(&d->click_midi)) send_after_delay(d, -1, it->msg.b, it->msg.len);
        if (atomic_load(&d->click_beep) && d->click_sink) {
            /* The beep hears a canonical click (note 76 on the first beat of a bar, 77 on the others),
             * whatever notes the MIDI click was given in the Metronome dialog. */
            uint8_t msg[3] = {0x99, (uint8_t)(it->accent ? 76 : 77), 100};
            d->click_sink(d->click_ud, msg, 3);
        }
        return;
    }
    if (t >= 0 && t < d->nmute) {
        sync_mutes(d);
        const Event *e = &it->msg;
        uint8_t *h = d->held + (size_t)t * HELD_PER_TRACK + (e->b[0] & 15) * 128 + (e->b[1] & 127);
        int on = e->len >= 3 && (e->b[0] & 0xF0) == 0x90 && e->b[2] > 0;
        int off = (e->b[0] & 0xF0) == 0x80 || ((e->b[0] & 0xF0) == 0x90 && e->len >= 3 && e->b[2] == 0);
        uint8_t *skip = skipped_of(d, h);
        if (off) {
            if (*h) (*h)--;
            else if (*skip) { (*skip)--; return; }             /* its start was skipped: skip its end */
            else if (d->seen[t]) return;                       /* silenced, and nothing of ours to end */
        } else if (d->seen[t]) {
            if (on && *skip < 255) (*skip)++;                  /* silenced: no new notes, no controllers */
            return;
        } else if (on && *h < 255) {
            (*h)++;
        }
    }
    send_after_delay(d, t, it->msg.b, it->msg.len);
}

/* Sleep until `due` (a clock_now value), spinning the last stretch. 0 if stopped first. */
static int wait_until(Dispatcher *d, double due) {
    for (;;) {
        if (atomic_load(&d->stop_flag)) return 0;
        double now = clock_now();
        double next = d->npending ? flush_delayed(d, now, 0) : 1e300;      /* what was held back and is due now goes first */
        if (now >= due - DISPATCH_EARLY) return 1;
        double target = next < due ? next : due;
        double wait = target - now - DISPATCH_EARLY - DISPATCH_SPIN;
        /* Sleep in short slices so stop is noticed within ~2 ms; inside the spin margin, just loop. */
        if (wait > 0) {
            if (d->nmute) sync_mutes(d);                       /* a muted track's held notes end without waiting for its next event */
            sleep_seconds(wait < 0.002 ? wait : 0.002);
        }
    }
}

/* Send every item at origin + its time. 0 if stopped first. */
static int run_pass(Dispatcher *d, const Timed *items, int count, double origin) {
    for (int i = 0; i < count; i++) {
        d->next_tick = items[i].msg.tick;                      /* what a swap needs to know if we are stopped while waiting */
        d->next_time = origin + items[i].seconds;
        if (!wait_until(d, origin + items[i].seconds)) return 0;
        send_item(d, &items[i]);
        d->last_tick = items[i].msg.tick;
        d->last_time = origin + items[i].seconds;
    }
    d->next_tick = -1;
    return 1;
}

static void *dispatch_thread(void *arg) {
    Dispatcher *d = arg;
#ifdef __APPLE__
    /* Timing is this thread's whole job: ask for interactive priority so a busy
     * desktop does not delay it, and so it stays off the slow efficiency cores. */
#ifdef TRAK92_HAVE_QOS
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
    realtime_policy();
#elif defined(_WIN32)
    realtime_policy();
#else
    struct sched_param sp = {.sched_priority = 30};                  /* as high a priority as we are allowed (the user may have no real-time rights, and then it stays an ordinary thread) */
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
#endif
    if (run_pass(d, d->schedule.items, d->schedule.n, d->origin) && d->loop_len > 0) {
        /* Each pass is timed from the origin, so a pass that ran a little late cannot push the next. */
        double pass = d->origin + d->first_len;
        while (wait_until(d, pass) && run_pass(d, d->loop.items, d->loop.n, pass)) pass += d->loop_len;
    }
    while (d->npending && !atomic_load(&d->stop_flag)) {          /* what is still held back is sent, if the play was not stopped */
        double next = flush_delayed(d, clock_now(), 0);
        if (d->npending) sleep_seconds(next - clock_now() > 0.002 ? 0.002 : 0.0005);
    }
    atomic_store(&d->done, 1);                                    /* (what is still held back stays, for dispatcher_suspend to send) */
    return NULL;
}

void dispatcher_init(Dispatcher *d, SinkFn sink, void *ud) {
    memset(d, 0, sizeof *d);
    d->sink = sink;
    d->sink_ud = ud;
    atomic_init(&d->stop_flag, 0);
    atomic_init(&d->done, 1);
    atomic_init(&d->click_midi, 1);
    atomic_init(&d->click_beep, 0);
}

void dispatcher_set_click(Dispatcher *d, SinkFn beep, void *ud) {
    d->click_sink = beep;
    d->click_ud = ud;
}

void dispatcher_set_click_mode(Dispatcher *d, int midi, int beep) {
    atomic_store(&d->click_midi, midi != 0);
    atomic_store(&d->click_beep, beep != 0);
}

int dispatcher_running(Dispatcher *d) { return d->started && !atomic_load(&d->done); }

void dispatcher_prepare_mutes(Dispatcher *d, const uint8_t *muted, int ntracks) {
    if (d->started) return;
    if (d->keep_held && d->held && d->mute && d->seen && d->nmute == ntracks && ntracks > 0) {      /* carrying on: the notes held stay recorded */
        for (int t = 0; t < ntracks; t++) { atomic_store(&d->mute[t], muted ? muted[t] != 0 : 0); d->seen[t] = muted ? muted[t] != 0 : 0; }
        return;
    }
    d->keep_held = 0;
    free((void *)d->mute); free(d->seen); free(d->held);
    d->mute = NULL; d->seen = NULL; d->held = NULL; d->nmute = 0;
    if (ntracks <= 0) return;
    d->mute = calloc((size_t)ntracks, sizeof *d->mute);
    d->seen = calloc((size_t)ntracks, 1);
    d->held = calloc((size_t)ntracks, 2 * HELD_PER_TRACK);
    if (!d->mute || !d->seen || !d->held) {
        free((void *)d->mute); free(d->seen); free(d->held);
        d->mute = NULL; d->seen = NULL; d->held = NULL;
        return;                                                /* out of memory: nothing is silenced */
    }
    d->nmute = ntracks;
    for (int t = 0; t < ntracks; t++) { atomic_init(&d->mute[t], muted ? muted[t] != 0 : 0); d->seen[t] = muted ? muted[t] != 0 : 0; }
}

void dispatcher_prepare_routes(Dispatcher *d, const SinkRoute *routes, int n) {
    if (d->started) return;
    free(d->route);
    d->route = NULL;
    d->nroute = 0;
    if (!routes || n <= 0) return;
    d->route = malloc((size_t)n * sizeof *d->route);
    if (!d->route) return;                                     /* out of memory: everything to the default */
    memcpy(d->route, routes, (size_t)n * sizeof *d->route);
    d->nroute = n;
}

void dispatcher_prepare_delays(Dispatcher *d, const double *seconds, int n, double click_seconds) {
    if (d->started) return;
    free(d->delay); free(d->pending);
    d->delay = NULL; d->pending = NULL; d->ndelay = 0; d->npending = 0; d->click_delay = 0;
    int any = click_seconds > 0;
    for (int i = 0; seconds && i < n; i++) if (seconds[i] > 0) any = 1;
    if (!any) return;
    d->pending = malloc(PENDING_MAX * sizeof *d->pending);
    if (n > 0 && seconds) d->delay = malloc((size_t)n * sizeof *d->delay);
    if (!d->pending || (n > 0 && seconds && !d->delay)) {          /* out of memory: no delays */
        free(d->delay); free(d->pending);
        d->delay = NULL; d->pending = NULL;
        return;
    }
    if (d->delay) { memcpy(d->delay, seconds, (size_t)n * sizeof *d->delay); d->ndelay = n; }
    d->click_delay = click_seconds > 0 ? click_seconds : 0;
}

void dispatcher_set_mute(Dispatcher *d, int track, int muted) {
    if (track >= 0 && track < d->nmute) atomic_store(&d->mute[track], muted != 0);
}

int dispatcher_is_muted(const Dispatcher *d, int track) {
    return track >= 0 && track < d->nmute && atomic_load(&d->mute[track]);
}

int dispatcher_start(Dispatcher *d, Schedule *schedule, double origin) {
    Schedule none = {0};
    return dispatcher_start_loop(d, schedule, &none, 0.0, 0.0, origin);
}

int dispatcher_start_loop(Dispatcher *d, Schedule *first, Schedule *loop,
                          double first_len, double loop_len, double origin) {
    if (d->started) return 0;                 /* join first */
    d->npending = 0;
    if (d->held) {
        size_t half = (size_t)d->nmute * HELD_PER_TRACK;
        if (d->keep_held) memset(d->held + half, 0, half);                       /* carrying on: the notes held stay, the skipped ones are forgotten */
        else memset(d->held, 0, half * 2);                                       /* a fresh play: nothing is sounding */
    }
    d->keep_held = 0;
    d->last_tick = d->next_tick = -1;
    d->last_time = d->next_time = 0.0;
    for (int t = 0; t < d->nmute; t++) d->seen[t] = atomic_load(&d->mute[t]);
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

void dispatcher_suspend(Dispatcher *d) {
    dispatcher_stop(d);
    dispatcher_join(d);
    if (d->npending) { flush_delayed(d, 0.0, 1); d->npending = 0; }
}

void dispatcher_progress(const Dispatcher *d, int *last_tick, double *last_time, int *next_tick, double *next_time) {
    if (last_tick) *last_tick = d->last_tick;
    if (last_time) *last_time = d->last_time;
    if (next_tick) *next_tick = d->next_tick;
    if (next_time) *next_time = d->next_time;
}

int dispatcher_held_count(const Dispatcher *d, int track, int channel, int pitch) {
    if (!d->held || track < 0 || track >= d->nmute) return 0;
    return d->held[(size_t)track * HELD_PER_TRACK + (channel & 15) * 128 + (pitch & 127)];
}

void dispatcher_end_held(Dispatcher *d, int track, int channel, int pitch) {
    if (!d->held || track < 0 || track >= d->nmute) return;
    uint8_t *count = &d->held[(size_t)track * HELD_PER_TRACK + (channel & 15) * 128 + (pitch & 127)];
    if (!*count) return;
    uint8_t off[3] = {(uint8_t)(0x80 | (channel & 15)), (uint8_t)(pitch & 127), 0};
    send_for(d, track, off, 3);
    *count = 0;
}

void dispatcher_keep_held(Dispatcher *d) { d->keep_held = 1; }

void dispatcher_destroy(Dispatcher *d) {
    dispatcher_stop(d);
    dispatcher_join(d);
    free((void *)d->mute); free(d->seen); free(d->held);
    d->mute = NULL; d->seen = NULL; d->held = NULL; d->nmute = 0;
    free(d->route);
    d->route = NULL; d->nroute = 0;
    free(d->delay); free(d->pending);
    d->delay = NULL; d->pending = NULL; d->ndelay = 0; d->npending = 0;
}

void dispatcher_join(Dispatcher *d) {
    if (!d->started) return;
    pthread_join(d->thread, NULL);
    d->started = 0;
    schedule_free(&d->schedule);
    schedule_free(&d->loop);
}
