/* The drum map (the handbook's chapter 11.5): every sound of a Drum Track has an input note (the pitch its notes are
 * stored with, and its row in Drum Edit), an output note and a channel (what is sent), and a name.
 *
 * It is applied when the song is played or written to a MIDI file, never to the stored notes, so a sound can be
 * re-aimed at another instrument by changing its output note alone. Only tracks with Track.drum go through it, and
 * a note whose pitch has no sound in the map is sent as it is. */
#ifndef CORE_DRUMMAP_H
#define CORE_DRUMMAP_H

#include "model.h"

/* The General MIDI kit the empty Drum Edit shows (DRUMS_COUNT sounds from DRUMS_FIRST), each sent as itself. */
void drum_map_standard(DrumMap *m);
/* The sound whose input note is `in`, or -1. */
int  drum_map_find(const DrumMap *m, int in);
/* Add a sound: its index, or -1 if the map is full, `in` already has a sound, or a number is out of range
 * (notes 0-127, channel -1 or 0-15). The name is cut to fit. */
int  drum_map_add(DrumMap *m, int in, int out, int channel, const char *name);
void drum_map_name(DrumMap *m, int index, const char *name);
/* Aim a sound at `out` on `channel` (-1 keeps the note's own). 0 if a number is out of range. */
int  drum_map_aim(DrumMap *m, int index, int out, int channel);

/* The note or aftertouch message `e` after the map: pitch and channel replaced if its pitch has a sound. Anything
 * else is left alone. 1 if it changed. */
int  drum_map_apply(const DrumMap *m, Event *e);

/* Give sound `index` a new input note, and move the notes (and the note messages) of the song's Drum Tracks that
 * used the old one, so nothing is orphaned. 0, changing nothing, if another sound already has `new_in` or it is out
 * of range. */
int  drum_retarget_input(Song *s, int index, int new_in);

/* Turn a Drum Track into an ordinary track: its parts are written out with what they play (use_output) or with the
 * input notes they were recorded with, and the Drum flag is cleared. 0 on out-of-memory (the song is then as it was). */
int  drum_track_to_midi(Song *s, int track, int use_output);

#endif
