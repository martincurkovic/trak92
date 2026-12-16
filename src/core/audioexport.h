/* Rendering the audio tracks to a WAV file, offline: the same mixer as playback, run as fast as it will go over a stretch of the song (nothing is played, no device is needed). The MIDI tracks are not in it: they
 * are played by instruments outside the program. No SDL. See NOTES.md (the audio entries). */
#ifndef CORE_AUDIOEXPORT_H
#define CORE_AUDIOEXPORT_H

#include <stdint.h>

#include "audiofiles.h"
#include "model.h"

typedef struct {
    int64_t frames;          /* how many frames the file has */
    int64_t clipped;         /* samples that were past full scale and were cut to it */
    float peak;              /* the loudest sample of the mix before any cutting (1.0 is full scale) */
    int regions;             /* how many audio regions were in the mix */
} AudioExportResult;

/* `gain` multiplies the whole mix (1.0: as it is; 0.5 / peak brings it to half full scale): normalising is a first run with a NULL path, which measures the peak and writes nothing, and a second with the gain that
 * makes it what is wanted. A NULL `path` renders nothing to disk: result->frames, clipped (at that gain), peak and regions are as they would have been. */
/* Render the audible audio tracks of `song` (those that are not muted or silenced by a solo elsewhere, and whose output is not None) to a stereo 24-bit WAV at `rate`, from tick `from_tick` to tick
 * `to_tick` (0 or less than from_tick: to the end of the last region). Missing files are left out, as in playback. Returns 1 on success; 0 with *err set when there is nothing to export or the file could not be
 * written (a file that was begun is then removed). `progress`, if given, is called now and then with the fraction done and may return 0 to cancel (the file is then removed and err is "cancelled"). */
int audio_export(const Song *song, AudioFiles *files, int rate, int from_tick, int to_tick, double gain, const char *path, AudioExportResult *result, const char **err,
                 int (*progress)(void *ud, double fraction), void *ud);

#endif
