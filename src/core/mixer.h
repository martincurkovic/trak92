/* The audio mixer: pure arithmetic, no device and no threads, so every behaviour is tested by rendering to a buffer. The audio callback (audio_macos.c) calls it with
 * a snapshot of the tracks and regions; nothing here allocates, locks or touches the Song. See NOTES.md (the audio entries).
 *
 * The output is stereo, interleaved, at the engine's rate. A region plays a stretch of a WAV file: where it starts in the engine's frames, how many frames it
 * plays, which frame of the file it begins at, and (looping) how much of the file repeats. Files at another rate are resampled (linear). */
#ifndef CORE_MIXER_H
#define CORE_MIXER_H

#include <stdint.h>

#include "wav.h"

typedef struct {
    const Wav *wav;
    int64_t start;           /* the engine frame it begins at */
    int64_t length;          /* how many engine frames it plays (where it is trimmed) */
    int64_t offset;          /* the file frame it begins at */
    int64_t content;         /* looping: the file frames that repeat (0: from offset to the end of the file) */
    int loop;
    float gain;              /* linear */
    int fade;                /* engine frames of fade in and out at its ends, to avoid clicks (0 none) */
    int fade_in, fade_out;   /* the region's own fades, in engine frames from its start and back from its end (0 none), on top of the click guard */
    int curve_in, curve_out; /* their curves, as mix_fade_shape takes them: 0 linear, 1 equal power (sine), 2 fast, 3 slow, 4 S-curve (these are the FADE_ values of the model) */
} MixRegion;

typedef struct {
    const MixRegion *regions;
    int nregions;
    float gain;              /* linear, the track's volume */
    float pan;               /* -1 left .. +1 right */
    int mute;
    int mono;                /* a mono track: a stereo file is mixed down to one channel (the two halved and added) and panned as a mono source is */
    int invert;              /* the polarity is inverted: the track's gain is negative */
} MixTrack;

/* The 2x2 matrix a source goes through to the two outputs: out_l = ll * s0 + lr * s1, out_r = rl * s0 + rr * s1, with s0 and s1 the source's channels
 * (a mono source has s1 = 0 and is sent to both sides). Mono uses a constant-power pan law (-3 dB each side at the centre); stereo is a balance (the
 * far side is turned down, the near side left alone, so the centre is unity). `gain` is folded in. */
typedef struct { float ll, lr, rl, rr; } PanMatrix;
PanMatrix pan_matrix(int source_channels, float gain, float pan);

/* Add `frames` frames starting at engine frame `at` of all the tracks into `out` (frames * 2 floats; the caller clears it). `rate` is the engine's. */
void mix_tracks(const MixTrack *tracks, int ntracks, int rate, int64_t at, int frames, float *out);

/* Automation of a track, in engine frames: points of (frame, value) in time order, straight between them and held outside. A volume lane's values are tenths of a dB (-600 and below is silence), a pan lane's -100 to +100.
 * A lane with no points is not automated: the track's own gain or pan stands. While a lane is automated, its value replaces the track's. */
typedef struct { int64_t frame; float value; } MixAutoPoint;
typedef struct { const MixAutoPoint *points; int n; int smooth; } MixLane;    /* smooth: a curve through the points (core/autocurve.h) instead of straight lines */
/* A track's duck: its gain dips at each trigger and recovers along a curve (see duck.h). A trigger is a frame and the length of its dip in frames (the tempo can differ from one to the next); `start` is in order. The level at a frame
 * is 1 - amount * (the deepest of the dips under way, each the curve `shape` of how far through it the frame is). No triggers: not ducked. */
typedef struct { const int64_t *start, *len; int n; int64_t longest; float amount; int shape; } MixDuck;
typedef struct { MixLane volume, pan; MixDuck duck; } MixAuto;

/* The same, with the tracks' automation and ducks (`autos`, one for each track, or NULL for none): each region is mixed in short slices (32 frames), the gain and pan taken at the middle of each, so that a fader move is smooth. */
void mix_tracks_auto(const MixTrack *tracks, const MixAuto *autos, int ntracks, int rate, int64_t at, int frames, float *out, float *peaks);

/* Where a track's output goes among the device's output channels (the engine's buffer has `out_channels` interleaved): `first` is the 0-based channel its left side goes to (its right goes to the next), `single` sends a mono track to
 * that one channel alone, with no pan (its two sides are added). A route that does not fit the channels there are (or none: routes NULL) plays on the first two. */
typedef struct { int first; int single; } MixRoute;
void mix_tracks_route(const MixTrack *tracks, const MixAuto *autos, const MixRoute *routes, int ntracks, int rate, int64_t at, int frames, float *out, int out_channels, float *peaks);

/* The same, and for each track the loudest sample it put on each side in this call (peaks: 2 floats a track, left then right, absolute values, after its gain and pan; written for every track,
 * 0 for a silent or muted one). Each track is mixed on its own and then added, which is all that differs from mix_tracks (up to the last bit of a float). */
void mix_tracks_peaks(const MixTrack *tracks, int ntracks, int rate, int64_t at, int frames, float *out, float *peaks);

/* Add live input (interleaved, 1 or 2 channels) to `out` through a gain and pan: input monitoring. */
void mix_monitor(const float *in, int channels, int frames, float gain, float pan, float *out);

/* How loud a fade is x of the way through it (0 to 1), by curve: the same function the mixer applies and the Arrange window draws, so what is seen is what is heard.
 * A fade out is this run backwards (the level at the point `remaining` of the way to its end). Anything past the last curve is a straight line. */
float mix_fade_shape(int curve, float x);

#endif
