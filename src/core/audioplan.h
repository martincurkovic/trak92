/* The audio plan: the song's audio tracks turned into what the mixer plays, at the engine's sample rate. Built on the UI thread whenever the song or the transport changes
 * and handed to the engine as one immutable object, so the audio callback never looks at the Song. Engine frames count from song time zero (frame 0 is tick 0), so a seek, a
 * cycle or a start in the middle of the song is only a different cursor into the same plan. No SDL, no device. See NOTES.md (the audio entries). */
#ifndef CORE_AUDIOPLAN_H
#define CORE_AUDIOPLAN_H

#include <stdint.h>

#include "audiofiles.h"
#include "mixer.h"
#include "model.h"

typedef struct AudioPlan AudioPlan;

/* One MixTrack for each audio track that sounds (not muted, and heard with the solos: track_audible), its regions in frames. A region whose file is missing, or that is muted or
 * empty, is left out. The files stay open in `files`, which must outlive the plan. NULL on out-of-memory. */
AudioPlan *audioplan_build(const Song *song, AudioFiles *files, int rate);
void       audioplan_free(AudioPlan *p);                  /* NULL is fine */

const MixTrack *audioplan_tracks(const AudioPlan *p, int *n);
const MixRoute *audioplan_routes(const AudioPlan *p);        /* for each of those tracks, which of the device's output channels it plays to (Track.audio_out: a pair for a stereo track, one channel for a mono one; 0 is the first two) */
const MixAuto *audioplan_autos(const AudioPlan *p);          /* for each of those tracks, its volume and pan automation in frames (the lanes with no points are not automated) */
const int  *audioplan_ids(const AudioPlan *p);              /* for each of those tracks, the index of the song track it came from (for the meters) */

/* Where each audible audio track would be monitored from, if monitoring were on: the song track, the first device input channel it listens to, how many (1 for a mono track, 2 for a stereo one), and
 * the level and pan the input goes through (the track's own). Tracks whose input is None, that are muted or not heard with the solos, or whose output is None are not listed. */
typedef struct { int track, channel, channels; float gain, pan; MixRoute route; } MonitorSource;
const MonitorSource *audioplan_monitors(const AudioPlan *p, int *n);
int         audioplan_rate(const AudioPlan *p);
int64_t     audioplan_end(const AudioPlan *p);            /* the frame the last region ends at (0 if there is none) */
int         audioplan_regions(const AudioPlan *p);

/* Song time to engine frames and back, through the tempo map. */
int64_t     audio_frame_at_tick(const Song *song, int rate, double tick);
double      audio_tick_at_frame(const Song *song, int rate, int64_t frame);

/* How long a region may be made, in ticks: an audio region that does not loop stops at the end of its file (from where in the file it begins, through the tempo map), so it can
 * be dragged out only that far. Anything else, or a file that is not there, has no limit (INT_MAX). Never less than 1. */
int         audio_part_max_length(const Song *song, AudioFiles *files, const Part *part);
/* The same limit without the looping: how much of the file is left from where the region begins in it, in ticks. A looped region's pattern (its seam) can be that long and no longer. */
int         audio_part_file_ticks(const Song *song, AudioFiles *files, const Part *part);

/* A track's volume as a linear gain: tenths of a dB, -600 and below is off. */
float       audio_gain_of(int tenths_db);
/* A clip's own gain (tenths of a dB, CLIP_GAIN_MIN to CLIP_GAIN_MAX, up to +24 dB; the bottom is silence). */
float       audio_clip_gain_of(int tenths_db);

#define AUDIO_FADE_MS 2                                   /* the little fade at a region's ends that keeps a trim from clicking */

#endif
