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
    int playing;
    int metronome;
    double playhead;          /* ticks; the song position when stopped */
    int start_tick;
    double start_seconds;     /* song_seconds_at(start_tick) */
    double origin;            /* clock_now() when play began */
} Player;

void player_init(Player *p, SinkFn sink, void *ud);
/* Start from the playhead. Returns 0 if there was nothing to play, unless
 * allow_empty (recording into an empty song). */
int  player_play(Player *p, const Song *song, int allow_empty);
/* Stop, silence everything, and keep the position (or rewind to zero). */
void player_stop(Player *p, const Song *song, int rewind);
double player_position(const Player *p, const Song *song);
/* The song tick at an earlier or later clock_now() instant, on this play's own
 * timebase. Used to place incoming MIDI: same clock as playback, so a recorded
 * note lines up with what was heard. */
double player_tick_at(const Player *p, const Song *song, double when);
/* Call every frame. Follows the clock; at the end of the song it stops and
 * rewinds (unless keep_going: recording goes past the end). Returns 1 if it
 * stopped. */
int  player_update(Player *p, const Song *song, int keep_going);
/* All notes off + all sound off on every channel. */
void player_panic(Player *p);

#endif
