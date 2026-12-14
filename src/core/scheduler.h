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

/* track: the song track a message comes from, or -1 for the click, which no mute silences.
 * accent: 1 on the click's first beat of a bar, so the beep can tell the two apart whatever notes the
 * MIDI click was given. Nothing else uses it. */
typedef struct { double seconds; Event msg; int seq; int track; int accent; } Timed;
typedef struct { Timed *items; int n, cap; } Schedule;

/* The MIDI click, as the Metronome dialog types it: a channel and a note and velocity for the first beat
 * of a bar and for the others. Not song data, so it is not saved or undoable. */
typedef struct {
    int channel;                      /* 0-15 */
    int accent_note, accent_velocity; /* the first beat of a bar */
    int note, velocity;               /* the other beats */
} ClickSettings;

/* Cubase's Metronome defaults: channel 10, notes 76 / 77, velocities 112 / 72. */
void click_settings_init(ClickSettings *c);

/* Messages from start_tick on, in seconds relative to start_tick. 1 on success. */
int  schedule_build(const Song *song, int start_tick, Schedule *out);
/* Messages in [from_tick, to_tick), in seconds relative to from_tick. to_tick < 0: no end.
 * With an end, every note still sounding at it gets a note-off there, so a loop never
 * leaves a note hanging. Every track is included, silenced ones too (see dispatcher_prepare_mutes).
 *
 * Starting after the beginning of the song, the state a synth should be in is sent first, at time
 * zero ("chase"): for each channel, the latest program change, pitch bend and channel pressure before
 * from_tick, and the latest value of each controller (bank select, volume, pan, sustain ...) except the
 * channel-mode messages. Notes are never chased. */
int  schedule_build_range(const Song *song, int from_tick, int to_tick, Schedule *out);
/* A count-in: `bars` bars of click (accent on each bar's first beat) ending at start_tick, at
 * the tempo in force there. The clicks have negative seconds; *pre_roll is their length.
 * `click` is the Metronome setting, or NULL for the defaults. */
int  schedule_add_precount(Schedule *s, const Song *song, int start_tick, int bars, const ClickSettings *click,
                           double *pre_roll);
void schedule_shift(Schedule *s, double seconds);   /* add to every item's time */
/* Metronome: a click on every beat in [start_tick, end_tick), accented on bar 1.
 * `click` is the Metronome setting, or NULL for the defaults. */
int  schedule_add_clicks(Schedule *s, const Song *song, int start_tick, int end_tick, const ClickSettings *click);
void schedule_sort(Schedule *s);       /* stable, by seconds */
void schedule_free(Schedule *s);

/* Monotonic seconds. The only clock the dispatcher and transport use. */
double clock_now(void);

typedef void (*SinkFn)(void *ud, const uint8_t *msg, int len);
/* Where one track's messages go, when it is not to the dispatcher's own sink: sink NULL means the default one. */
typedef struct { SinkFn sink; void *ud; } SinkRoute;

typedef struct Dispatcher {
    SinkFn sink;
    void *sink_ud;
    Schedule schedule;
    Schedule loop;            /* repeated after `schedule`, if loop_len > 0 */
    SinkFn click_sink;        /* where the beep goes (messages with no track: the metronome and the count-in) */
    void *click_ud;
    atomic_int click_midi, click_beep;   /* which of the two the click is sent to; set from the UI thread */
    atomic_uchar *mute;       /* per track, set from the UI thread */
    uint8_t *seen;            /* the dispatcher's own copy of mute[], to notice changes */
    uint8_t *held;            /* per track, channel and pitch: notes it has started and not yet ended */
    int nmute;
    SinkRoute *route;         /* per track, a copy made by dispatcher_prepare_routes; NULL: everything to `sink` */
    int nroute;
    double first_len, loop_len;
    double origin;
    pthread_t thread;
    int started;
    atomic_int stop_flag;
    atomic_int done;
} Dispatcher;

void dispatcher_init(Dispatcher *d, SinkFn sink, void *ud);
/* Takes ownership of *schedule (it is zeroed). origin is a clock_now() value. */
int  dispatcher_start(Dispatcher *d, Schedule *schedule, double origin);
/* Before starting: which tracks are silenced (muted[t] != 0), copied. Messages tagged with a silenced track
 * are not sent, and a note a track was sounding when it is silenced is released at once. Without this
 * call nothing is silenced. */
void dispatcher_prepare_mutes(Dispatcher *d, const uint8_t *muted, int ntracks);
/* Before starting: where each track's messages go (copied; a track with sink NULL, or past n, uses the dispatcher's sink). The release of
 * a silenced track's held notes goes the same way. */
void dispatcher_prepare_routes(Dispatcher *d, const SinkRoute *routes, int n);
/* While playing: silence or restore one track. Safe from any thread. */
void dispatcher_set_mute(Dispatcher *d, int track, int muted);
int  dispatcher_is_muted(const Dispatcher *d, int track);
/* Play `first` from origin; then, first_len seconds in, play `loop` over and over, each
 * pass loop_len seconds after the last, until stopped. Both are taken over. loop_len <= 0
 * means no loop. Passes are timed from the origin, not from each other, so they do not drift. */
int  dispatcher_start_loop(Dispatcher *d, Schedule *first, Schedule *loop,
                           double first_len, double loop_len, double origin);
/* The click (metronome and count-in messages, which belong to no track) goes to the MIDI sink, to a second "beep"
 * sink, or to both: set the second sink once, and which are used any time, even while playing. Initially MIDI only. */
void dispatcher_set_click(Dispatcher *d, SinkFn beep, void *ud);
void dispatcher_set_click_mode(Dispatcher *d, int midi, int beep);
void dispatcher_stop(Dispatcher *d);   /* ask the thread to stop; does not wait */
void dispatcher_destroy(Dispatcher *d);   /* stop, wait, and release everything it owns */
void dispatcher_join(Dispatcher *d);   /* wait for the thread and free its schedule */
int  dispatcher_running(Dispatcher *d);

#endif
