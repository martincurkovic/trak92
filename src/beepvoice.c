#include <math.h>
#include <string.h>

#include "beep.h"

#define LEVEL 0.30               /* of full scale: a clear beep, not a loud one */

/* A sine under a half-sine window, so it starts and ends at zero (no clicks). */

void beepvoice_init(BeepVoice *v, int sample_rate) {
    memset(v, 0, sizeof *v);
    v->rate = sample_rate > 0 ? sample_rate : 44100;
    v->len = v->rate * BEEP_MS / 1000;
    if (v->len < 2) v->len = 2;
}

void beepvoice_start(BeepVoice *v, int hz) {
    if (hz < BEEP_MIN_HZ) hz = hz <= 0 ? BEEP_NORMAL_HZ : BEEP_MIN_HZ;
    if (hz > BEEP_MAX_HZ) hz = BEEP_MAX_HZ;
    v->step = 2.0 * M_PI * hz / v->rate;
    v->phase = 0.0;
    v->pos = 0;
    v->active = 1;
}

int beepvoice_render(BeepVoice *v, int16_t *out, int frames) {
    int sounding = 0;
    for (int i = 0; i < frames; i++) {
        if (!v->active) { out[i] = 0; continue; }
        double window = sin(M_PI * (double)v->pos / (double)v->len);
        out[i] = (int16_t)lrint(window * sin(v->phase) * LEVEL * 32767.0);
        v->phase += v->step;
        if (v->phase > 2.0 * M_PI) v->phase -= 2.0 * M_PI;
        sounding++;
        if (++v->pos >= v->len) v->active = 0;
    }
    return sounding;
}

