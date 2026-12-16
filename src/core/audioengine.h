/* The audio engine, without a device: what an audio callback does. It holds the current AudioPlan, a cursor in engine frames, and a transport (play, stop, cycle, a start at a
 * given instant), and `audio_engine_render` fills a buffer. The platform layer (audio_macos.c) calls render from the device's thread; everything else is called from the UI
 * thread. No locks and no allocation in render; the plan is swapped with an atomic pointer. Times are seconds on the program's clock (clock_now), so a start can be lined up
 * with the MIDI dispatcher's. See NOTES.md (the audio entries). */
#ifndef CORE_AUDIOENGINE_H
#define CORE_AUDIOENGINE_H

#include <stdint.h>

#include "audioplan.h"
#include "audiorec.h"

typedef struct AudioEngine AudioEngine;

AudioEngine *audio_engine_new(int rate);
void         audio_engine_free(AudioEngine *e);           /* frees the plan it holds too. NULL is fine */
int          audio_engine_rate(const AudioEngine *e);

/* Give the engine a new plan (NULL: none, silence). The old one is freed here, once the callback is known to have let go of it. The engine owns the plan afterwards. */
void         audio_engine_set_plan(AudioEngine *e, AudioPlan *plan);

/* Start playing from engine frame `from` so that it sounds at `at_time` (a clock_now() value; 0 or in the past: as soon as possible, and if it is already late the cursor
 * is moved on by what has passed). With `loop` the cursor goes from loop_end back to loop_start. Takes effect at the next callback. */
void         audio_engine_play(AudioEngine *e, int64_t from, double at_time, int loop, int64_t loop_start, int64_t loop_end);
void         audio_engine_stop(AudioEngine *e);
int          audio_engine_playing(const AudioEngine *e);
/* A song track's meter: the loudest sample it has put on each side since the last time this was asked (0 and 0 if it has made no sound, or is not in the plan). The UI thread's call;
 * asking is what resets it. Track indices from 0 to AUDIO_METERS - 1. */
#define AUDIO_METERS 256
/* Live input, for monitoring and for the level of an armed track: the device has `n` input channels (0: none). A track is monitored while its flag is set (by the app, from its Monitor setting
 * and the transport): its input channels go to the output through its volume and pan, and show on its meter. Each device input channel also has a meter of its own (the raw level, before any fader). */
#define AUDIO_INPUTS 64
void         audio_engine_set_inputs(AudioEngine *e, int n);
#define AUDIO_OUTPUTS 32
/* How many interleaved channels the device's output buffer has (2 until it says: a track routed past them plays on the first two). */
void         audio_engine_set_outputs(AudioEngine *e, int n);
int          audio_engine_outputs(const AudioEngine *e);
int          audio_engine_inputs(const AudioEngine *e);
void         audio_engine_set_monitor(AudioEngine *e, int track, int on);
void         audio_engine_input_peak(AudioEngine *e, int channel, float *peak);      /* since last asked, as audio_engine_meter */
/* Recording: while a recorder is attached, the engine hands it the input channels `first_channel` to `first_channel + channels - 1` for every frame of the song it plays, from the frame the song's position begins
 * advancing (after any count-in, wherever the transport is started from) until it stops, or (looping) the first time the position goes round. A frame whose channels the device does not have is silence, so the file
 * stays the length of the take. Attach before the play request; detach after the stop; the recorder is the caller's to close. */
/* Several recorders may be attached at once (AUDIO_REC_SLOTS), each with its own channels: attach returns the slot (-1 if they are all taken). A slot takes every frame of the song from its window: by default from
 * the start, with no end; audio_engine_record_window sets the song frames [from, to) it takes (to <= 0: no end), which is how a punched take (a stretch of the song only) is made. audio_engine_record_start says at
 * which frame of the song the first frame given to a slot was (-1 if none yet), which is where its region begins. Detach lets go of all of them. */
#define AUDIO_REC_SLOTS 16
int          audio_engine_record_attach(AudioEngine *e, AudioRec *rec, int first_channel, int channels);
int          audio_engine_record_attach_window(AudioEngine *e, AudioRec *rec, int first_channel, int channels, int64_t from, int64_t to);      /* with its window in place before the callback can see the slot */
void         audio_engine_record_window(AudioEngine *e, int slot, int64_t from, int64_t to);
int64_t      audio_engine_record_start(const AudioEngine *e, int slot);
void         audio_engine_record_detach(AudioEngine *e);
/* As audio_engine_render, with the device's input for the same buffer: `in` is interleaved, `in_channels` wide (NULL, 0: none). */
void         audio_engine_render_in(AudioEngine *e, float *out, const float *in, int in_channels, int frames, double buffer_time);
/* The same into a buffer of `out_channels` interleaved channels (the device's, up to AUDIO_OUTPUTS): each audio track goes to the pair or the single channel it is routed to. render_in is this with 2. */
void         audio_engine_render_out(AudioEngine *e, float *out, int out_channels, const float *in, int in_channels, int frames, double buffer_time);
void         audio_engine_meter(AudioEngine *e, int track, float *left, float *right);
int64_t      audio_engine_position(const AudioEngine *e);  /* where the cursor is, as of the last callback */

/* The audio thread's call: fill `out` (frames * 2 interleaved floats, overwritten) for the buffer whose first frame sounds at `buffer_time`. */
void         audio_engine_render(AudioEngine *e, float *out, int frames, double buffer_time);

#endif
