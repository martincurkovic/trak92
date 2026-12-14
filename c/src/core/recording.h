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
void take_free(Take *t);

#endif
