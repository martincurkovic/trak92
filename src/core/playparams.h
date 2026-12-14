/* The Inspector's play parameters as a list of five numbers: names, limits, and the commands that change a set or make
 * it permanent. What they do to what is played lives in model.c (part_messages_fx); here is only the bookkeeping. */
#ifndef CORE_PLAYPARAMS_H
#define CORE_PLAYPARAMS_H

#include "model.h"

enum { PP_TRANSPOSE, PP_VELOCITY, PP_COMPRESSION, PP_LENGTH, PP_DELAY, PP_COUNT };

const char *playparam_name(int which);                          /* "Transpose", "Velocity", ... */
int  playparam_get(const PlayParams *p, int which);
/* What a value may be: transpose +-96 semitones, velocity +-127, compression and length 0 (off) or 1-400 percent, delay
 * +-4 bars of ticks. Anything else is brought in range. */
int  playparam_clamp(int which, int value, int ppqn);
/* Set one parameter (clamped). 1 if that changed it. */
int  playparam_set(PlayParams *p, int which, int value, int ppqn);
int  playparams_neutral(const PlayParams *p);                   /* all off */

/* Freeze Play Parameters: make what the parts of track `track` play, with the track's and their own parameters, what they
 * hold, and turn the parameters off. `parts` lists the part indices to freeze (NULL: every part of the track); the track's
 * own set is turned off only when every part of the track has been frozen. All or nothing: on out-of-memory the song is
 * untouched and the result is -1. Otherwise how many things changed (parts baked, parameter sets turned off). */
int  playparams_freeze(Song *s, int track, const int *parts, int nparts);

#endif
