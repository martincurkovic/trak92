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
#include "atomic_compat.h"
#include <stdint.h>

#include "model.h"

/* Seconds before the due time at which the dispatcher stops sleeping and spins. Windows sleeps in whole milliseconds, and even
 * with its timer at 1 ms a sleep can end almost 2 ms later than asked, so it has to stop sleeping sooner there. */
#ifdef _WIN32
#define DISPATCH_SPIN 0.002
#else
#define DISPATCH_SPIN 0.0005
#endif
/* Seconds early to send. 0: C has no interpreter overhead to absorb. */
#define DISPATCH_EARLY 0.0

/* track: the song track a message comes from, -1 for the click, which no mute silences, or CLOCK_TRACK for MIDI clock.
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
/* The notes the song has sounding at `from_tick`: started before it, not ended. `out` is song->ntracks * 2048 bytes, one count per track, channel
 * and pitch (index track * 2048 + channel * 128 + pitch). 0 on out of memory. */
int  schedule_sounding(const Song *song, int from_tick, uint8_t *out);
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
/* MIDI clock for the gear that follows: a timing clock (0xF8) 24 times a quarter note in [start_tick, end_tick), placed through the
 * tempo map so a tempo change speeds it up as it should. With `with_start`, at its start the message that sets the receiver
 * going: Start (0xFA) when start_tick is 0, else a Song Position Pointer (0xF2, in sixteenths) and Continue (0xFB). Tagged track
 * CLOCK_TRACK: always sent to the default output, never silenced or held back. */
#define CLOCK_TRACK (-2)
int  schedule_add_clock(Schedule *s, const Song *song, int start_tick, int end_tick, int with_start);
void schedule_sort(Schedule *s);       /* stable, by seconds */
void schedule_scale(Schedule *s, double factor);   /* every time multiplied by factor */
void schedule_free(Schedule *s);

/* Monotonic seconds. The only clock the dispatcher and transport use. */
double clock_now(void);

typedef void (*SinkFn)(void *ud, const uint8_t *msg, int len);
/* Where one track's messages go, when it is not to the dispatcher's own sink: sink NULL means the default one. */
typedef struct { SinkFn sink; void *ud; } SinkRoute;

struct Delayed;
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
    double *delay;            /* per track, seconds a message waits after it is due (the others' latency less its own); see dispatcher_prepare_delays */
    int ndelay;
    double click_delay;       /* the same for the click, which belongs to no track */
    struct Delayed *pending;  /* messages held back until their time, for those delays */
    int npending;
    SinkRoute *route;         /* per track, a copy made by dispatcher_prepare_routes; NULL: everything to `sink` */
    int nroute;
    double first_len, loop_len;
    double origin;
    /* Where the thread had got to, for swapping in a new schedule (see dispatcher_progress). Written by the thread, read after it is joined. */
    int last_tick, next_tick;     /* the tick of the last message sent, and of the next one waiting (-1: none) */
    double last_time, next_time;  /* the clock_now() times they are (were) due */
    int keep_held;                /* the next start keeps the notes recorded as held (set by dispatcher_keep_held) */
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
/* Before starting: per track, how many seconds to hold each message after it is due, and the same for the click (copied; a track past n
 * has none). This is how hardware latency is made up for: the tracks whose gear is slower are sent on time, the others later. */
void dispatcher_prepare_delays(Dispatcher *d, const double *seconds, int n, double click_seconds);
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
/* For swapping the schedule of a running play: stop and wait like stop + join, but send at once what delay compensation was still holding
 * back, so nothing is lost, and keep what the thread knows (progress and held notes) until the next start. */
void dispatcher_suspend(Dispatcher *d);
/* After a suspend (or any stop): the tick and due time of the last message sent and of the next one that was waiting. A tick is -1 where there
 * is none (nothing sent yet; nothing left). */
void dispatcher_progress(const Dispatcher *d, int *last_tick, double *last_time, int *next_tick, double *next_time);
/* Notes the thread started on a track and had not ended, by channel (0-15) and pitch. */
int  dispatcher_held_count(const Dispatcher *d, int track, int channel, int pitch);
/* End such a note now, to the track's own port, and forget it. */
void dispatcher_end_held(Dispatcher *d, int track, int channel, int pitch);
/* The next start (and the prepare_mutes before it) keeps the held notes as they are, instead of beginning with none sounding: for a new
 * schedule that carries on from an old one. */
void dispatcher_keep_held(Dispatcher *d);
void dispatcher_destroy(Dispatcher *d);   /* stop, wait, and release everything it owns */
void dispatcher_join(Dispatcher *d);   /* wait for the thread and free its schedule */
int  dispatcher_running(Dispatcher *d);

#endif
