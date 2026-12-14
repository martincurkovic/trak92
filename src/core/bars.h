/* Bars and beats: where a tick falls in the song's time signatures, and back. Every view that draws a bar line, labels
 * a bar or beat, or asks "which beat is this" goes through here, so the song can change signature as it goes.
 *
 * A signature is `num` beats to a bar, a beat being 1/`den` of a whole note: 4/4 has beats of ppqn ticks, 6/8 beats of
 * half that. Signatures start at bars, so changing one moves the bar lines after it and never a note. A song with
 * none is 4/4 throughout. Bars and beats are 0-based here; the screen shows them from 1. */
#ifndef CORE_BARS_H
#define CORE_BARS_H

#include "model.h"

#define SIG_MAX_NUM 32

/* 1 if `num`/`den` is a signature the program allows: 1-32 beats, a beat of a whole, half, quarter... down to a 32nd. */
int sig_valid(int num, int den);
/* How many ticks a beat of 1/`den` is (at least 1). */
int sig_beat_ticks(int ppqn, int den);

/* Where a tick is. `bar`, `beat` and `tick` are 0-based (tick is within the beat); the rest describes the bar it is in. */
typedef struct { int bar, beat, tick; int bar_start, bar_ticks, beat_ticks, num, den; } BarPos;
void song_bar_at(const Song *s, int tick, BarPos *out);       /* a negative tick is the start */
/* The tick at which bar `bar` starts, and how long it is. */
int  song_bar_start(const Song *s, int bar);
int  song_bar_ticks(const Song *s, int bar);
/* The tick of the bar line at or after / at or before `tick`. */
int  song_bar_floor(const Song *s, int tick);
/* "bar.beat.tick" from 1 (the form the transport shows), written into buf. */
void song_pos_text(const Song *s, int tick, char *buf, int size);

/* The signature that applies from `bar`: the index into sigs, or -1 when there are none (4/4). */
int  song_sig_index_at(const Song *s, int bar);
/* Make bar `bar` start a `num`/`den` bar: changes the one already there, else adds one (and the song's opening 4/4 first
 * if it had none). 0 if the signature is not valid or the list is full; the song is then as it was. */
int  song_set_signature(Song *s, int bar, int num, int den);
/* Remove the signature at `index`. Not the first (the song always starts in some signature): 0 for that or a bad index. */
int  song_remove_signature(Song *s, int index);

#endif
