#include "beep.h"

#include "core/atomic_compat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>


/* -- the device ----------------------------------------------------------------------------------------------- */

struct Beep {
    SDL_AudioDeviceID device;         /* 0 while none is open (between a failed reopen and the next try) */
    int channels, frames, rate;
    char name[BEEP_DEVICE_NAME];      /* the named device it is on, or "" for the default */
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

int beep_device_count(void) {
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return 0;
    int n = SDL_GetNumAudioDevices(0);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);                            /* (counted: an open beep keeps it going) */
    return n < 0 ? 0 : n;
}

const char *beep_device_name(int index) {
    static char names[64][BEEP_DEVICE_NAME];                      /* SDL's strings belong to SDL; these are copies that live on */
    if (index < 0 || index >= 64 || SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return NULL;
    const char *name = index < SDL_GetNumAudioDevices(0) ? SDL_GetAudioDeviceName(index, 0) : NULL;
    if (name) snprintf(names[index], sizeof names[index], "%s", name);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    return name ? names[index] : NULL;
}

static int round_frames(int frames) {
    if (frames <= 0) return BEEP_FRAMES_DEFAULT;
    int n = BEEP_FRAMES_MIN;
    while (n < frames && n < BEEP_FRAMES_MAX) n *= 2;               /* the next power of two, in range */
    return n;
}

/* Open one device into b (which must have none): 1 on success. */
static int open_device(Beep *b, const char *device, int frames) {
    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = 44100;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = (Uint16)round_frames(frames);                  /* 256 is about 6 ms: a tick that is not noticeably behind the MIDI */
    want.callback = callback;
    want.userdata = b;
    b->device = SDL_OpenAudioDevice(device && device[0] ? device : NULL, 0, &want, &have, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE | SDL_AUDIO_ALLOW_CHANNELS_CHANGE);
    if (b->device == 0) return 0;
    if (have.format != AUDIO_S16SYS) { SDL_CloseAudioDevice(b->device); b->device = 0; return 0; }
    b->channels = have.channels > 0 ? have.channels : 1;
    b->frames = have.samples;
    b->rate = have.freq;
    beepvoice_init(&b->voice, have.freq);
    SDL_PauseAudioDevice(b->device, 0);
    return 1;
}

Beep *beep_open_with(const char *device, int frames) {
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return NULL;
    Beep *b = calloc(1, sizeof *b);
    if (!b) { SDL_QuitSubSystem(SDL_INIT_AUDIO); return NULL; }
    atomic_init(&b->pending, 0);
    atomic_init(&b->accent_hz, BEEP_ACCENT_HZ);
    atomic_init(&b->normal_hz, BEEP_NORMAL_HZ);
    if (open_device(b, device, frames)) snprintf(b->name, sizeof b->name, "%s", device ? device : "");
    else if (device && device[0] && open_device(b, NULL, frames)) b->name[0] = 0;          /* the one asked for would not open: the default */
    else {
        free(b);
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return NULL;
    }
    return b;
}

Beep *beep_open(void) { return beep_open_with(NULL, 0); }

int beep_reopen(Beep *b, const char *device, int frames) {
    if (!b) return -1;
    if (b->device) { SDL_CloseAudioDevice(b->device); b->device = 0; }                  /* waits for the callback to finish */
    atomic_store(&b->pending, 0);
    if (open_device(b, device, frames)) { snprintf(b->name, sizeof b->name, "%s", device ? device : ""); return 1; }
    if (device && device[0] && open_device(b, NULL, frames)) { b->name[0] = 0; return 0; }
    b->name[0] = 0;
    b->frames = 0;
    return -1;
}

const char *beep_device(const Beep *b) { return b ? b->name : ""; }
int beep_frames(const Beep *b) { return b ? b->frames : 0; }
double beep_latency_ms(const Beep *b) { return b && b->rate > 0 ? 1000.0 * b->frames / b->rate : 0.0; }

void beep_close(Beep *b) {
    if (!b) return;
    if (b->device) SDL_CloseAudioDevice(b->device);               /* waits for the callback to finish */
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
