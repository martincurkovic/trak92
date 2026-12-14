/* Note values (the grid) and the quantize family. Pure: a Part in, a Part changed.
 *
 * Cubase keeps two separate settings, and so do we: Snap is where the mouse puts things in the
 * editors, the Quantize value is what Q and friends move notes to. Both are a NoteValue.
 *
 * Every operation takes optional note indices (NULL = every note in the part) and returns how
 * many notes it changed, so the caller can drop an undo step for a no-op. None of them touch
 * note lengths (except Quantize Lengths and Fixed Length, which touch nothing else), and none move a note before the start of its part. */
#ifndef CORE_QUANTIZE_H
#define CORE_QUANTIZE_H

#include "model.h"

/* division: 1 whole, 2 half, 4 quarter, 8 eighth, 16, 32, 64. At most one of triplet / dotted. */
typedef struct { int division; int triplet, dotted; } NoteValue;

#define NOTE_VALUE_COUNT 7
extern const int NOTE_DIVISIONS[NOTE_VALUE_COUNT];     /* 1 2 4 8 16 32 64 */

/* The length of a note value in ticks (a quarter is ppqn; a triplet is 2/3, a dot 3/2). At least 1. */
int  note_value_ticks(NoteValue v, int ppqn);
/* "1/16", "1/8T", "1/4." into out (size >= 8). */
void note_value_name(NoteValue v, char *out, size_t size);

/* Over Quantize: every note start goes to the nearest grid line, and a chord moves as one, onto the same
 * line, so a slightly rolled chord comes out as a chord. A chord is notes starting within `chord` ticks of
 * the first (and no more than a quarter of the grid): pass about a 64th, ppqn / 16. */
int quantize_over(Part *p, int grid, int chord, const int *indices, int n);
/* Note-On Quantize: each start goes to its own nearest line. A chord can be pulled apart. */
int quantize_note_on(Part *p, int grid, const int *indices, int n);
/* Iterative Quantize: each start moves `strength` percent (0-100) of the way to its nearest line, so
 * repeating it closes in without ever quite arriving. Starts already within `dont` ticks of a line are
 * left alone ("Don't Quantize"). 100 and dont 0 is the same as Note-On Quantize. */
int quantize_iterative(Part *p, int grid, int strength, int dont, const int *indices, int n);
/* Swing: after a quantize, every note that sits on an odd line of `grid` (the second, fourth... step) is moved later so that
 * it falls `swing` percent of the way through the pair of steps it ends: 50 is straight (nothing moves), 66 is the triplet
 * feel, and the most it accepts is SWING_MAX. Notes on even lines, and notes off the grid, stay put. Returns how many moved. */
#define SWING_MIN 50
#define SWING_MAX 74
int quantize_swing(Part *p, int grid, int swing, const int *indices, int n);
/* Quantize Lengths: every note's end (start + length) goes to its nearest grid line; a note that would end at or before its own
 * start ends on the next line instead, so no note disappears. Starts stay where they are. Returns how many changed. */
int quantize_lengths(Part *p, int grid, const int *indices, int n);
/* Fixed Length: every note is exactly `grid` ticks long. Returns how many changed. */
int quantize_fixed_length(Part *p, int grid, const int *indices, int n);
/* Delete Doubles: of notes with the same pitch, channel and start, keep one (the longest). Returns
 * how many were removed. Note indices are not stable afterwards. */
int quantize_delete_doubles(Part *p);

/* Undo Quantize that outlives other edits. A QuantMemory belongs to one part and remembers, for each note a quantize moved, where it came from.
 * Notes have no identity of their own, so an entry is the note as the quantize left it (tick, pitch, channel, length, velocity) and the tick
 * it had before; restoring finds a note that still looks exactly like that and puts it back. A note edited since is not found, and is left
 * alone, which is the point: everything else can be undone without losing the rest. Not saved with the song. */
typedef struct { int tick, orig, length; uint8_t pitch, velocity, channel; } QuantEntry;
typedef struct { QuantEntry *e; int n, cap; } QuantMemory;

void qmem_free(QuantMemory *m);
/* After a quantize: `before` holds each note's tick as it was (one per note, the notes not having been added or removed). Records every
 * note that moved; a note moved again (Iterative) keeps its first origin. Returns 0 on out of memory. */
int  qmem_record(QuantMemory *m, const Part *p, const int *before);
/* Put back the notes this remembers (of the listed note indices, or every note when `indices` is NULL), forgetting each one it restores.
 * Returns how many it moved. */
int  qmem_restore(QuantMemory *m, Part *p, const int *indices, int n);

#endif
