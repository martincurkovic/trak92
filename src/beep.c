#include "beep.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>


/* -- the device ----------------------------------------------------------------------------------------------- */

struct Beep {
    SDL_AudioDeviceID device;
    int channels;
    BeepVoice voice;                  /* touched only by the audio callback */
    atomic_int pending;               /* a pitch to start, set by beep_trigger, taken by the callback; 0: none */
    atomic_int accent_hz, normal_hz;
};

static void callback(void *userdata, Uint8 *stream, int bytes) {
    Beep *b = userdata;
    int16_t *out = (int16_t *)stream;
    int frames = bytes / (int)(sizeof *out * (size_t)b->channels);
    int hz = atomic_exchange(&b->pending, 0);
    if (hz) beepvoice_start(&b->voice, hz);
    int16_t mono[2048];
    while (frames > 0) {
        int n = frames < 2048 ? frames : 2048;
        beepvoice_render(&b->voice, mono, n);
        for (int i = 0; i < n; i++)
            for (int c = 0; c < b->channels; c++) *out++ = mono[i];
        frames -= n;
    }
}

Beep *beep_open(void) {
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return NULL;
    Beep *b = calloc(1, sizeof *b);
    if (!b) return NULL;
    atomic_init(&b->pending, 0);
    atomic_init(&b->accent_hz, BEEP_ACCENT_HZ);
    atomic_init(&b->normal_hz, BEEP_NORMAL_HZ);
    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = 44100;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 256;               /* about 6 ms: a tick that is not noticeably behind the MIDI */
    want.callback = callback;
    want.userdata = b;
    b->device = SDL_OpenAudioDevice(NULL, 0, &want, &have, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE | SDL_AUDIO_ALLOW_CHANNELS_CHANGE);
    if (b->device == 0 || have.format != AUDIO_S16SYS) {
        if (b->device) SDL_CloseAudioDevice(b->device);
        free(b);
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return NULL;
    }
    b->channels = have.channels > 0 ? have.channels : 1;
    beepvoice_init(&b->voice, have.freq);
    SDL_PauseAudioDevice(b->device, 0);
    return b;
}

void beep_close(Beep *b) {
    if (!b) return;
    SDL_CloseAudioDevice(b->device);                              /* waits for the callback to finish */
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    free(b);
}

static int clamp_hz(int hz) { return hz < BEEP_MIN_HZ ? BEEP_MIN_HZ : hz > BEEP_MAX_HZ ? BEEP_MAX_HZ : hz; }

void beep_set_pitches(Beep *b, int accent_hz, int normal_hz) {
    if (!b) return;
    atomic_store(&b->accent_hz, clamp_hz(accent_hz));
    atomic_store(&b->normal_hz, clamp_hz(normal_hz));
}

void beep_trigger(Beep *b, int accent) {
    if (!b) return;
    atomic_store(&b->pending, atomic_load(accent ? &b->accent_hz : &b->normal_hz));
}

void beep_click_sink(void *beep, const uint8_t *msg, int len) {
    if (len >= 2) beep_trigger(beep, msg[1] == 76);
}
