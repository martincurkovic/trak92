/* Turning a burst of timestamped MIDI into notes and events. Pure: no port, no
 * clock, no window. The caller does the timestamp arithmetic; this only pairs
 * note-ons with note-offs. */
#ifndef CORE_RECORDING_H
#define CORE_RECORDING_H

#include "model.h"

typedef struct {
    Note *notes; int nnotes;
    Event *events; int nevents;
} Take;

/* `messages` are channel-voice messages with absolute ticks, in arrival order.
 * The take's ticks are relative to start_tick. 1 on success (free with
 * take_free), 0 on out-of-memory. */
int  recording_build(const Event *messages, int n, int start_tick, Take *out);
/* The same, for a take recorded round a loop: ticks wrap back to the loop's start, so a note
 * whose release arrives "before" its press was held across the loop end, and lasts until
 * `loop_end`. loop_end <= start_tick behaves like recording_build. */
int  recording_build_loop(const Event *messages, int n, int start_tick, int loop_end, Take *out);
/* The same for a take punched in and out: only the messages from start_tick to end_tick are kept (a note-off before the
 * start, or anything after the end, is not part of it), and a note still held at end_tick ends there, as the take does. */
int  recording_build_range(const Event *messages, int n, int start_tick, int end_tick, Take *out);
void take_free(Take *t);

#endif
