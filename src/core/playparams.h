/* The Inspector's play parameters as a list of five numbers: names, limits, and the commands that change a set or make
 * it permanent. What they do to what is played lives in model.c (part_messages_fx); here is only the bookkeeping. */
#ifndef CORE_PLAYPARAMS_H
#define CORE_PLAYPARAMS_H

#include "model.h"

enum { PP_TRANSPOSE, PP_VELOCITY, PP_COMPRESSION, PP_LENGTH, PP_DELAY, PP_BANK, PP_PROGRAM, PP_VOLUME, PP_PAN, PP_COUNT };

const char *playparam_name(int which);                          /* "Transpose", "Velocity", ... */
/* A parameter's value as the Inspector shows and types it. For the first five 0 is off; for Bank (0-16383), Program (1-128, as
 * instruments number them) and Volume (0-127) off is -1, since 0 is a real value there. */
int  playparam_get(const PlayParams *p, int which);
int  playparam_off(int which);                                  /* the value that means off: 0 or -1 */
/* What a value may be: transpose +-96 semitones, velocity +-127, compression and length 0 (off) or 1-400 percent, delay
 * +-4 bars of ticks, and the ranges above (anything below them is off). Anything else is brought in range. */
int  playparam_clamp(int which, int value, int ppqn);
/* Set one parameter (clamped). 1 if that changed it. */
int  playparam_set(PlayParams *p, int which, int value, int ppqn);
int  playparams_neutral(const PlayParams *p);                   /* all off */
/* A MIDI track's Volume and Pan as the Mixer and the Track Info pane show them: the value (100 and 64 when nothing is set) and whether it is set. */
void track_midi_levels(const Track *t, int *vol, int *pan, int *vol_set, int *pan_set);
/* Is `stored` something a file may hold for that field (the stored form: for Bank, Program and Volume the number sent plus 1)? */
int  playparam_stored_ok(int which, int stored, int ppqn);

/* The Bank Select, Program Change and Volume messages part `part` of track `track` sends at its start (all at tick 0, in
 * that order, on every channel its notes use, or the track's channel when it has none). Each of the three comes from the
 * part if it sets it, else from the track; `part` -1 asks for the track's own, on the channels of all its parts' notes. Fills
 * `out` (room for `max`, 64 are always enough) and returns how many. */
int  song_patch_events(const Song *s, int track, int part, Event *out, int max);

/* Freeze Play Parameters: make what the parts of track `track` play, with the track's and their own parameters, what they
 * hold, and turn the parameters off. `parts` lists the part indices to freeze (NULL: every part of the track); the track's
 * own set is turned off only when every part of the track has been frozen. All or nothing: on out-of-memory the song is
 * untouched and the result is -1. Otherwise how many things changed (parts baked, parameter sets turned off). */
int  playparams_freeze(Song *s, int track, const int *parts, int nparts);

#endif
