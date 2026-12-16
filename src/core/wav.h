/* WAV files, for audio tracks: reading (memory-mapped, decoded as it is mixed) and writing (24-bit PCM, the format a recording is made in). No SDL, no
 * CoreAudio. See NOTES.md (the audio entries).
 *
 * Reading accepts mono and stereo files of 16, 24 and 32-bit integer PCM and 32-bit float, including WAVE_FORMAT_EXTENSIBLE, with any other chunks
 * skipped. The reader is written for hostile input (a file is data from outside): every size is checked against the file, a data chunk whose length is wrong
 * or zero (a take that was cut short before its header was finished) is taken to run to the end of the file, and nothing reads outside the mapping. */
#ifndef CORE_WAV_H
#define CORE_WAV_H

#include <stddef.h>
#include <stdint.h>

typedef enum { WAV_PCM16, WAV_PCM24, WAV_PCM32, WAV_FLOAT32 } WavFormat;

typedef struct Wav Wav;

/* Map a file. NULL if it cannot be opened or is not a WAV this program plays (*err says why, a literal). */
Wav *wav_open(const char *path, const char **err);
/* The same on bytes already in memory, which must stay where they are (and unchanged) until wav_close: for tests and the fuzzer. */
Wav *wav_open_memory(const uint8_t *data, size_t size, const char **err);
void wav_close(Wav *w);                                   /* NULL is fine */

int       wav_channels(const Wav *w);                     /* 1 or 2 */
int       wav_rate(const Wav *w);                         /* frames a second */
int64_t   wav_frames(const Wav *w);                       /* how many frames the file holds */
WavFormat wav_format(const Wav *w);

/* Read `n` frames starting at frame `start` as interleaved floats in [-1, 1] into out (n * channels of them). Frames before the start or after the end of
 * the file come out as silence. Returns how many frames came from the file. Safe to call from the audio thread: no locks, no allocation. */
int wav_read(const Wav *w, int64_t start, int n, float *out);
/* Ask the system to bring a stretch of the file into memory before it is needed (a no-op for a file not mapped). */
void wav_prefetch(const Wav *w, int64_t start, int64_t frames);

/* -- writing ----------------------------------------------------------------------------------------------------------------- */

typedef struct WavWriter WavWriter;

/* Create (or replace) a 24-bit PCM file of 1 or 2 channels. NULL if that cannot be done. The header is written at once with sizes of zero, which the reader
 * accepts, so a take that is cut short by a crash is still readable. */
WavWriter *wavw_open(const char *path, int channels, int rate, const char **err);
/* Append `frames` interleaved float frames (clipped to [-1, 1]). 0 if the disk refuses. */
int        wavw_write(WavWriter *w, const float *interleaved, int frames);
int64_t    wavw_frames(const WavWriter *w);
/* Finish the header and close. 1 if everything reached the disk. NULL is fine (returns 0). */
int        wavw_close(WavWriter *w);

#endif
