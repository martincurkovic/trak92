/* The metronome's own sound: a short synthesised beep through the computer's speakers, like the "Beep" in
 * Cubase's Metronome box (a separate pitch for the first beat of a bar and for the others). It uses SDL's
 * audio, so it works wherever SDL does and needs nothing from the OS beyond a default output device. This is
 * not an audio engine: it only ever plays this one beep. The MIDI click (a note sent to your synth) is
 * separate and independent.
 *
 * Two layers: BeepVoice is the synthesis, pure and tested without a sound card; Beep owns the audio device
 * and feeds it from a voice. beep_trigger may be called from any thread (the MIDI dispatcher thread does) and
 * never blocks. */
#ifndef BEEP_H
#define BEEP_H

#include <stdint.h>

#define BEEP_ACCENT_HZ 1500       /* the first beat of a bar */
#define BEEP_NORMAL_HZ 1000       /* the others */
#define BEEP_MIN_HZ 100
#define BEEP_MAX_HZ 8000
#define BEEP_MS 40                /* how long it lasts */

/* -- the synthesis (beepvoice.c): no SDL, no device ------------------------------------------------------------ */

typedef struct {
    int rate;
    double phase, step;
    int pos, len;
    int active;
} BeepVoice;

void beepvoice_init(BeepVoice *v, int sample_rate);
void beepvoice_start(BeepVoice *v, int hz);                       /* (re)start from the beginning; hz is clamped */
/* Fill `frames` mono samples, silence once the beep has ended. Returns how many frames were part of the beep. */
int  beepvoice_render(BeepVoice *v, int16_t *out, int frames);

/* -- the device (beep.c): the only part that needs SDL --------------------------------------------------------- */

typedef struct Beep Beep;

/* The buffer sizes the device can be asked for, in frames at about 44.1 kHz: a power of two. Smaller is less delay and more risk of a dropout. */
#define BEEP_FRAMES_DEFAULT 256
#define BEEP_FRAMES_MIN 32
#define BEEP_FRAMES_MAX 4096
#define BEEP_DEVICE_NAME 128

/* The output devices the system has, by the names it gives them (the list is read afresh each time; index 0..count-1). */
int   beep_device_count(void);
const char *beep_device_name(int index);                         /* NULL if there is no such device */

/* Open the default output device. NULL if there is none (a silent machine, a headless test): the caller then
 * simply has no beep. */
Beep *beep_open(void);
/* The same on a named device (NULL or "" for the default) with a buffer of `frames` (0: the usual; held to a power of two in range). If the named device
 * will not open, the default is tried; NULL only if nothing opens. */
Beep *beep_open_with(const char *device, int frames);
/* Move an open beep to another device or buffer size, keeping its pitches and the pointer. 1: as asked. 0: the device asked for would not open and the
 * default is in use instead (see beep_device). -1: nothing opens; the beep is silent until the next try. */
int   beep_reopen(Beep *b, const char *device, int frames);
const char *beep_device(const Beep *b);                          /* the named device in use, or "" for the default */
int   beep_frames(const Beep *b);                                /* the buffer size the device granted */
double beep_latency_ms(const Beep *b);                           /* what that buffer is, in milliseconds */
void  beep_close(Beep *b);                                       /* NULL is fine */
void  beep_trigger(Beep *b, int accent);
void  beep_set_pitches(Beep *b, int accent_hz, int normal_hz);
/* A SinkFn for the dispatcher: it sends the click as the canonical note 76 on the first beat of a bar and 77 on
 * the others, whatever notes the MIDI click was given, so the two pitches stay its own. */
void  beep_click_sink(void *beep, const uint8_t *msg, int len);

#endif
