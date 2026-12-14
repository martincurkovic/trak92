#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "beep.h"
#include "check.h"

/* Render `frames` samples of a fresh beep at `hz`. */
static int16_t *render(int rate, int hz, int frames, int *sounding) {
    BeepVoice v;
    beepvoice_init(&v, rate);
    beepvoice_start(&v, hz);
    int16_t *out = malloc((size_t)frames * sizeof *out);
    int n = beepvoice_render(&v, out, frames);
    if (sounding) *sounding = n;
    return out;
}

/* Sign changes, ignoring exact zeros (a sample can land right on the axis). */
static int crossings(const int16_t *s, int n) {
    int c = 0, last = 0;
    for (int i = 0; i < n; i++) {
        int sign = s[i] > 0 ? 1 : s[i] < 0 ? -1 : 0;
        if (sign && last && sign != last) c++;
        if (sign) last = sign;
    }
    return c;
}

static int peak(const int16_t *s, int n) {
    int p = 0;
    for (int i = 0; i < n; i++) if (abs(s[i]) > p) p = abs(s[i]);
    return p;
}

static void test_shape(void) {
    int sounding;
    int16_t *s = render(44100, 1000, 4410, &sounding);              /* 100 ms: the beep and then silence */
    int len = 44100 * BEEP_MS / 1000;
    CHECK(sounding == len);                                         /* it lasts BEEP_MS, no more */
    CHECK(s[0] == 0);                                               /* starts at zero: no click */
    CHECK(abs(s[len - 1]) < 400);                                   /* and ends near zero (the window's last sample) */
    int tail = 0;
    for (int i = len; i < 4410; i++) tail |= s[i] != 0;
    CHECK(!tail);                                                   /* exactly silent afterwards */
    int p = peak(s, len);
    CHECK(p > 32767 / 5 && p < 32767 / 2);                          /* audible, not loud, never clipping */
    /* the window: the middle is louder than the edges */
    CHECK(peak(s + len / 2 - 40, 80) > peak(s, 120) && peak(s + len / 2 - 40, 80) > peak(s + len - 120, 120));
    free(s);

    /* idle voices are silent */
    BeepVoice v;
    beepvoice_init(&v, 44100);
    int16_t quiet[256];
    memset(quiet, 0x55, sizeof quiet);
    CHECK(beepvoice_render(&v, quiet, 256) == 0);
    int zero = 1;
    for (int i = 0; i < 256; i++) zero &= quiet[i] == 0;
    CHECK(zero);
    CHECK(beepvoice_render(&v, quiet, 0) == 0);                     /* nothing to render is fine */
}

static void test_pitch(void) {
    int sounding;
    int16_t *low = render(44100, 1000, 4410, &sounding);
    int16_t *high = render(44100, 1500, 4410, NULL);
    double seconds = sounding / 44100.0;
    int c_low = crossings(low, sounding), c_high = crossings(high, sounding);
    CHECK(abs(c_low - (int)lround(2 * 1000 * seconds)) <= 2);       /* two crossings a cycle */
    CHECK(abs(c_high - (int)lround(2 * 1500 * seconds)) <= 2);
    CHECK(c_high > c_low);                                          /* the accent is higher */
    free(low);
    free(high);

    /* other sample rates keep the same duration and pitch */
    int16_t *s48 = render(48000, 1000, 4800, &sounding);
    CHECK(sounding == 48000 * BEEP_MS / 1000 && abs(crossings(s48, sounding) - (int)lround(2 * 1000 * sounding / 48000.0)) <= 2);
    free(s48);
    int16_t *s22 = render(22050, 1000, 2205, &sounding);
    CHECK(sounding == 22050 * BEEP_MS / 1000 && peak(s22, sounding) > 32767 / 5);
    free(s22);

    /* out-of-range pitches are brought in: nothing silent, nothing aliased past the limits */
    int16_t *zero = render(44100, 0, 4410, &sounding);              /* 0 means "the normal pitch" */
    CHECK(sounding > 0 && abs(crossings(zero, sounding) - (int)lround(2 * BEEP_NORMAL_HZ * sounding / 44100.0)) <= 2);
    free(zero);
    int16_t *tiny = render(44100, 5, 4410, &sounding);
    CHECK(abs(crossings(tiny, sounding) - (int)lround(2 * BEEP_MIN_HZ * sounding / 44100.0)) <= 2);
    free(tiny);
    int16_t *huge = render(44100, 100000, 4410, &sounding);
    CHECK(abs(crossings(huge, sounding) - (int)lround(2 * BEEP_MAX_HZ * sounding / 44100.0)) <= 3 && peak(huge, sounding) < 32767);
    free(huge);
    int16_t *neg = render(44100, -400, 4410, NULL);
    CHECK(peak(neg, 4410) > 0);
    free(neg);
}

static void test_chunking_and_restart(void) {
    /* rendering in odd-sized pieces gives exactly the same samples as one call */
    int16_t *whole = render(44100, 1234, 3000, NULL);
    BeepVoice v;
    beepvoice_init(&v, 44100);
    beepvoice_start(&v, 1234);
    int16_t *pieces = malloc(3000 * sizeof *pieces);
    int at = 0, sizes[] = {1, 7, 64, 255, 1000, 3};
    for (int i = 0; at < 3000; i++) {
        int n = sizes[i % 6];
        if (at + n > 3000) n = 3000 - at;
        beepvoice_render(&v, pieces + at, n);
        at += n;
    }
    CHECK(memcmp(whole, pieces, 3000 * sizeof *whole) == 0);
    free(whole);
    free(pieces);

    /* starting again mid-beep restarts it from the beginning (a fast metronome, not an overlap) */
    beepvoice_init(&v, 44100);
    beepvoice_start(&v, 1000);
    int16_t buf[500];
    beepvoice_render(&v, buf, 500);
    beepvoice_start(&v, 1500);
    int16_t again[500];
    int n = beepvoice_render(&v, again, 500);
    CHECK(n == 500 && again[0] == 0);
    int16_t *fresh = render(44100, 1500, 500, NULL);
    CHECK(memcmp(again, fresh, sizeof again) == 0);
    free(fresh);

    /* a degenerate sample rate does not divide by zero */
    BeepVoice odd;
    beepvoice_init(&odd, 0);
    beepvoice_start(&odd, 1000);
    CHECK(beepvoice_render(&odd, buf, 500) > 0);
    beepvoice_init(&odd, 1);                                        /* one sample a second: a beep of at least two samples */
    beepvoice_start(&odd, 1000);
    beepvoice_render(&odd, buf, 10);
}

int main(void) {
    test_shape();
    test_pitch();
    test_chunking_and_restart();
    return finish();
}
