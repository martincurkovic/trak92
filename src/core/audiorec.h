/* Recording audio to disk without the audio thread ever touching the disk: the audio callback copies each buffer of input into a lock-free ring (audiorec_push), and a writer thread of its own drains
 * the ring into a 24-bit WAV file (core/wav.c). If the disk cannot keep up and the ring fills, the frames that did not fit are counted, not waited for. No SDL, no device. See NOTES.md (the audio entries). */
#ifndef CORE_AUDIOREC_H
#define CORE_AUDIOREC_H

#include <stdint.h>

typedef struct AudioRec AudioRec;

/* Open `path` for writing (1 or 2 channels at `rate`) and start the writer. The ring holds about `ring_seconds` of audio (at least a quarter of a second). NULL on failure, with the reason in *err if given. */
AudioRec *audiorec_open(const char *path, int channels, int rate, double ring_seconds, const char **err);

/* The audio thread's calls: add `frames` frames (interleaved, `channels` wide) / silence of that length. Never blocks, never allocates. */
void      audiorec_push(AudioRec *r, const float *interleaved, int frames);
void      audiorec_push_silence(AudioRec *r, int frames);

int64_t   audiorec_frames(const AudioRec *r);       /* frames accepted so far (silence included) */
int64_t   audiorec_dropped(const AudioRec *r);      /* frames that did not fit in the ring, so are not in the file */
int       audiorec_channels(const AudioRec *r);
int       audiorec_rate(const AudioRec *r);

/* Let the writer drain what is left, finish the file (its header made true), stop the writer and free the recorder. 1 if all went to disk (*frames_written then the length of the file in frames, if given); 0 if the
 * file could not be finished. The recorder is gone either way. NULL is fine (returns 0). */
int       audiorec_close(AudioRec *r, int64_t *frames_written);

#endif
