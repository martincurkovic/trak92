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

/* Open the default output device. NULL if there is none (a silent machine, a headless test): the caller then
 * simply has no beep. */
Beep *beep_open(void);
void  beep_close(Beep *b);                                       /* NULL is fine */
void  beep_trigger(Beep *b, int accent);
void  beep_set_pitches(Beep *b, int accent_hz, int normal_hz);
/* A SinkFn for the dispatcher: it sends the click as the canonical note 76 on the first beat of a bar and 77 on
 * the others, whatever notes the MIDI click was given, so the two pitches stay its own. */
void  beep_click_sink(void *beep, const uint8_t *msg, int len);

#endif
