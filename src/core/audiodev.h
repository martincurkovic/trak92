/* The audio device: the one platform-specific part of audio playback (CoreAudio on macOS, in audiodev_macos.c), kept thin. It opens an output device, runs the
 * AudioEngine's render on the device's real-time thread, and tells it when each buffer will be heard, as a clock_now() time, so the engine can start a song at an
 * instant shared with the MIDI dispatcher. The engine runs at the device's own sample rate, whatever it is. Output only so far; the input side (recording and monitoring)
 * joins it in the same unit. See AUDIO_PLAN.md. */
#ifndef CORE_AUDIODEV_H
#define CORE_AUDIODEV_H

#include "audioengine.h"

typedef struct AudioDev AudioDev;

#define AUDIODEV_NAME 128
#define AUDIODEV_FRAMES_MIN 32
#define AUDIODEV_FRAMES_MAX 4096

/* The output devices there are, read afresh each call: how many, and one's name (index 0..count-1; 0 if there is no such device). */
int       audiodev_output_count(void);
int       audiodev_output_name(int index, char *out, int size);

/* Open an output device by name ("" or NULL: the system's default) with a buffer of about `frames` frames (0: 256; held to a power of two in range). If the named device
 * is not there or will not open, the default is tried; NULL only if nothing opens. The device runs at once and plays silence until its engine is given a plan and told to play. */
AudioDev *audiodev_open(const char *output, int frames);
void      audiodev_close(AudioDev *d);                    /* stops the device, then frees the engine. NULL is fine */

AudioEngine *audiodev_engine(AudioDev *d);                /* owned by the device */
const char *audiodev_name(const AudioDev *d);             /* the device in use, by the name the system gives it */
int       audiodev_as_asked(const AudioDev *d);           /* 0 if the device asked for was not there (or would not open) and the default is in use instead */
int       audiodev_rate(const AudioDev *d);
int       audiodev_frames(const AudioDev *d);             /* the buffer the device granted */
int       audiodev_input_channels(const AudioDev *d);     /* how many input channels the device has, which are open for monitoring (0: it has none, or they would not open) */
int       audiodev_input_latency_frames(const AudioDev *d);   /* from the microphone to the engine's buffer: the device's input latency, its safety offset and the buffer; 0 with no input */
int       audiodev_latency_frames(const AudioDev *d);     /* from the engine's buffer to the speaker: device latency, safety offset and the buffer itself */
unsigned long audiodev_callbacks(const AudioDev *d);      /* how many buffers have been rendered (a watcher, and the tests') */

#endif
