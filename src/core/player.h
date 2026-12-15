/* The transport: play, stop, position. No UI, no MIDI driver: messages leave
 * through a SinkFn, so it can be tested with a fake one.
 *
 * Position while playing is computed from the clock, never counted, so it
 * cannot drift from what the dispatcher thread is doing. */
#ifndef CORE_PLAYER_H
#define CORE_PLAYER_H

#include "model.h"
#include "scheduler.h"

typedef struct Player {
    SinkFn sink;
    void *sink_ud;
    Dispatcher disp;
    uint8_t *ducked;          /* per track of the song being played: the controller its duck sends (7 or 11), 0 for none (set by player_play, for the restore) */
    int nducked;
    int *latency_ms;          /* set by player_set_latencies */
    int nlatency;
    SinkRoute *routes;        /* set by player_set_routes */
    int nroutes;
    int playing;
    int metronome;
    double rate;              /* how fast the song plays relative to its own tempo (0 or 1: as written); see player_set_rate */
    double play_rate;         /* the rate the running schedule was built with */
    int clock;                /* send MIDI clock (and Start / Continue / Stop) to the default output as the song plays; set before player_play */
    double playhead;          /* ticks; the song position when stopped */
    int song_start, song_end;  /* the song start and end markers: Stop (with a rewind) returns to the start, and the song ends at the end (0: at the end of its last part); set before player_play */
    int start_tick;
    double start_seconds;     /* song_seconds_at(start_tick) */
    double origin;            /* clock_now() when play began */

    /* Set by the caller before player_play. */
    int precount_bars;        /* bars of click before the song starts; 0 = none */
    ClickSettings click;      /* the MIDI click's channel, notes and velocities (player_init: the defaults) */
    int cycle;                /* loop between loop_start and loop_end (ticks), if loop_end > loop_start */
    int loop_start, loop_end;

    /* Worked out by player_play. */
    int looping;              /* this play really is a loop */
    double pre_roll;          /* seconds of count-in */
    double first_seconds;     /* looping: seconds from start_tick to loop_end */
    double loop_seconds;      /* looping: one pass */
    double loop_origin;       /* looping: song_seconds_at(loop_start) */

    /* Used by player_resync: the next player_play carries on from here instead of from the playhead. */
    int resume;
    int resume_tick;
    double resume_time;       /* when that tick is due, a clock_now() value */
    int resume_clock_start;   /* MIDI clock was just switched on while playing: the resync sends the position and Continue too */
} Player;

void player_init(Player *p, SinkFn sink, void *ud);
void player_free(Player *p);                 /* stops and releases the dispatcher */
/* Where the click goes: the beep sink is set once, which of MIDI and beep are used can change at any time. */
void player_set_click(Player *p, SinkFn beep, void *ud);
void player_set_click_mode(Player *p, int midi, int beep);
/* Make the playing song's mute and solo state the transport's: a track silenced now stops sounding at once,
 * without restarting anything, and one restored plays from its next event. No effect while stopped. */
void player_apply_mutes(Player *p, const Song *song);
/* Where each track plays to (copied; see dispatcher_prepare_routes), used from the next play on. Panic reaches every one of them. */
void player_set_routes(Player *p, const SinkRoute *routes, int n);
/* How long each track's hardware takes to sound, in milliseconds (copied; used from the next play on). The tracks with the slowest
 * gear are sent on time and the others held back to match, and the song position runs that long after the first message, so what
 * is heard lines up with the position, the click and anything recorded against them. */
void player_set_latencies(Player *p, const int *milliseconds, int n);
/* Change the default sink (the output), while stopped. */
void player_set_sink(Player *p, SinkFn sink, void *ud);
int  player_track_silenced(const Player *p, int track);
/* Play faster (rate > 1) or slower than the song's tempo map says, from now on and without stopping (clamped to 0.5 .. 2). The song's own
 * tempo is not changed; the schedule, the position and the click all run at the new speed. */
void player_set_rate(Player *p, const Song *song, double rate);
/* The song has been edited while playing: carry on from where it is, with the edited song. The schedule is rebuilt from the first thing not yet
 * sent, the new thread takes over at the same moment, notes sounding that the edit left alone go on and end where the edit says, and notes it
 * removed are ended at once. The song position carries on without a jump. Not during a count-in. Returns 0 (stopped, silent) if it could not. */
int  player_resync(Player *p, const Song *song);
/* Start from the playhead (from loop_start if cycling and the playhead is outside the loop),
 * after precount_bars of click. Returns 0 if there was nothing to play, unless allow_empty
 * (recording into an empty song). */
int  player_play(Player *p, const Song *song, int allow_empty);
/* Stop, silence everything, and keep the position (or rewind to zero). */
void player_stop(Player *p, const Song *song, int rewind);
double player_position(const Player *p, const Song *song);
int  player_counting_in(const Player *p);      /* playing, but still in the count-in */
/* The song tick at an earlier or later clock_now() instant, on this play's own
 * timebase. Used to place incoming MIDI: same clock as playback, so a recorded
 * note lines up with what was heard. During a count-in it is before start_tick (so a
 * note played just ahead of the beat can still be kept); when looping it wraps. */
double player_tick_at(const Player *p, const Song *song, double when);
/* Call every frame. Follows the clock; at the end of the song it stops and
 * rewinds (unless keep_going: recording goes past the end). Returns 1 if it
 * stopped. */
int  player_update(Player *p, const Song *song, int keep_going);
/* All notes off + all sound off on every channel. */
void player_panic(Player *p);

#endif
