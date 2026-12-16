/* Waveform peaks, for drawing audio regions: the smallest and largest sample of each block of a file (the channels merged), built once when a file is
 * recorded or imported, and read back for however many pixels a region is drawn across. No SDL. See NOTES.md (the audio entries). */
#ifndef CORE_PEAKS_H
#define CORE_PEAKS_H

#include <stdint.h>

#include "wav.h"

typedef struct Peaks Peaks;

/* Read the whole file once and keep the min and max of every `block` frames (a power of two, 16 to 65536; others are rounded). NULL on out-of-memory. */
Peaks  *peaks_build(const Wav *w, int block);
void    peaks_free(Peaks *p);                           /* NULL is fine */
int64_t peaks_frames(const Peaks *p);
int     peaks_block(const Peaks *p);

/* For `ncols` columns of `frames_per_col` frames each from frame `start`: the lowest and highest sample in each, in [-1, 1] (silence, 0 and 0, outside the
 * file). Zoomed in past the block size, the file itself is read (if `w` is given) so that the picture is exact; otherwise the nearest blocks are used. */
void    peaks_columns(const Peaks *p, const Wav *w, int64_t start, double frames_per_col, int ncols, float *min, float *max);

#endif
