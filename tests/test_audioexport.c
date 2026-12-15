#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/audioexport.h"
#include "core/audiofiles.h"
#include "core/wav.h"

#define RATE 44100

static int near_f(double a, double b, double tol) { return fabs(a - b) <= tol; }

static const char *make_file(AudioFiles *af, const char *stem, int frames, float value, int channels, char *name) {
    char path[1400];
    af_new_name(af, stem, name, AUDIO_FILE_MAX, path, sizeof path);
    WavWriter *w = wavw_open(path, channels, RATE, NULL);
    float *buf = malloc((size_t)frames * (size_t)channels * sizeof *buf);
    for (int i = 0; i < frames * channels; i++) buf[i] = value;
    wavw_write(w, buf, frames);
    wavw_close(w);
    free(buf);
    return name;
}

static Part *add_region(Track *t, int start, int length, const char *file) {
    Part *p = track_add_part(t, start, length, "r");
    snprintf(p->file, sizeof p->file, "%s", file);
    return p;
}

static int calls;
static int stop_after(void *ud, double fraction) { (void)ud; calls++; return fraction < 0.3; }

int main(void) {
    AudioFiles *af = af_new();
    char a[AUDIO_FILE_MAX], b[AUDIO_FILE_MAX];
    make_file(af, "one", RATE, 0.25f, 1, a);                                          /* a second of 0.25, mono */
    make_file(af, "two", RATE, 0.5f, 2, b);                                           /* a second of 0.5 both sides */
    Song s;
    song_init(&s, 480);                                                              /* 120 bpm: 960 ticks a second */
    Track *ta = song_add_track(&s, "A", 0), *tb = song_add_track(&s, "B", 1);
    ta->audio = tb->audio = 1;
    ta->audio_mono = 1;
    ta->pan = -100;                                                                  /* A: hard left */
    add_region(ta, 0, 960, a);
    add_region(tb, 480, 960, b);                                                     /* B: from half a second to one and a half */
    const char *path = "build/test_audioexport_tmp.wav";
    const char *err = NULL;
    AudioExportResult r;

    /* the whole song: to the end of the last region (1.5 s) */
    CHECK(audio_export(&s, af, RATE, 0, 0, 1.0, path, &r, &err, NULL, NULL) && r.regions == 2 && r.frames == (int64_t)(1.5 * RATE) && r.clipped == 0);
    CHECK(near_f(r.peak, 0.5 + 0.25, 1e-5));                                          /* the loudest: 0.25 (hard-left mono) + 0.5 left of B, where they overlap */
    Wav *w = wav_open(path, NULL);
    CHECK(w && wav_channels(w) == 2 && wav_rate(w) == RATE && wav_frames(w) == r.frames);
    if (w) {
        float f[2];
        wav_read(w, 1000, 1, f);                                                     /* only A so far: 0.25 on the left, nothing on the right (the fade at the start is 2 ms, long over) */
        CHECK(near_f(f[0], 0.25, 2e-7) && near_f(f[1], 0.0, 2e-7));
        wav_read(w, RATE * 3 / 4, 1, f);                                             /* both: left 0.25 + 0.5, right 0.5 */
        CHECK(near_f(f[0], 0.75, 2e-7) && near_f(f[1], 0.5, 2e-7));
        wav_read(w, RATE + RATE / 4, 1, f);                                          /* B only */
        CHECK(near_f(f[0], 0.5, 2e-7) && near_f(f[1], 0.5, 2e-7));
        wav_close(w);
    }

    /* a stretch: from tick 240 (a quarter of a second) to 720 (three quarters): half a second, and what is there at the start is what was at that point of the song */
    CHECK(audio_export(&s, af, RATE, 240, 720, 1.0, path, &r, &err, NULL, NULL) && r.frames == RATE / 2);
    w = wav_open(path, NULL);
    if (w) { float f[2]; wav_read(w, 0, 1, f); CHECK(near_f(f[0], 0.25, 2e-7) && near_f(f[1], 0.0, 2e-7)); wav_read(w, RATE / 2 - 1, 1, f); CHECK(near_f(f[0], 0.75, 2e-7)); wav_close(w); }

    /* automation is in it: A's volume goes from 0 dB to -20 dB over its second; its pan sweeps from hard left to hard right */
    track_auto_set(ta, AUTO_VOLUME, 0, 0);
    track_auto_set(ta, AUTO_VOLUME, 960, -200);
    track_auto_set(ta, AUTO_PAN, 0, -100);
    track_auto_set(ta, AUTO_PAN, 960, 100);
    tb->mute = 1;
    CHECK(audio_export(&s, af, RATE, 0, 0, 1.0, path, &r, &err, NULL, NULL) && r.frames == RATE);
    w = wav_open(path, NULL);
    CHECK(w != NULL);
    if (w) {
        float f[2];
        wav_read(w, 1000, 1, f);                                                     /* the start: 0.25 nearly all on the left, a hair under 0 dB (0.2375) */
        CHECK(near_f(f[0], 0.2375, 0.004) && f[1] < 0.02);
        wav_read(w, RATE / 2, 1, f);                                                 /* half way: the centre (constant power: 0.7071 each side), -10 dB (0.316) of 0.25 */
        CHECK(near_f(f[0], 0.25 * 0.70710678 * 0.31622777, 0.004) && near_f(f[1], f[0], 0.004));
        wav_read(w, RATE - 100, 1, f);                                               /* the end: -20 dB (0.1) of 0.25, all on the right */
        CHECK(near_f(f[1], 0.025, 0.004) && f[0] < 0.003);
        wav_close(w);
    }
    track_auto_remove(ta, AUTO_VOLUME, 1); track_auto_remove(ta, AUTO_VOLUME, 0);
    track_auto_remove(ta, AUTO_PAN, 1); track_auto_remove(ta, AUTO_PAN, 0);
    tb->mute = 0;

    /* what is not heard is not in it: a muted track, a soloed other one, no output */
    ta->mute = 1;
    CHECK(audio_export(&s, af, RATE, 0, 0, 1.0, path, &r, &err, NULL, NULL) && r.regions == 1 && near_f(r.peak, 0.5, 1e-5) && r.frames == (int64_t)(1.5 * RATE));
    ta->mute = 0;
    tb->solo = 1;
    CHECK(audio_export(&s, af, RATE, 0, 0, 1.0, path, &r, &err, NULL, NULL) && r.regions == 1);
    tb->solo = 0;
    snprintf(tb->port, NAME_MAX_LEN, "%s", PORT_NONE);
    CHECK(audio_export(&s, af, RATE, 0, 0, 1.0, path, &r, &err, NULL, NULL) && r.regions == 1);
    tb->port[0] = 0;

    /* a different rate: the same song, the same length in time */
    CHECK(audio_export(&s, af, 48000, 0, 0, 1.0, path, &r, &err, NULL, NULL) && r.frames == (int64_t)(1.5 * 48000));
    w = wav_open(path, NULL);
    CHECK(w && wav_rate(w) == 48000);
    if (w) wav_close(w);

    /* too loud: cut to full scale, and counted */
    ta->volume = 60; tb->volume = 60;                                                /* +6 dB: B's 0.5 becomes about 1.0, with A's 0.25 on top at 0.5 */
    CHECK(audio_export(&s, af, RATE, 0, 0, 1.0, path, &r, &err, NULL, NULL) && r.clipped > 10000 && r.peak > 1.4f);
    w = wav_open(path, NULL);
    if (w) { float f[2]; wav_read(w, RATE * 3 / 4, 1, f); CHECK(near_f(f[0], 1.0, 2e-7)); wav_close(w); }
    ta->volume = 0; tb->volume = 0;

    /* measuring writes nothing: the peak and length it would have, and with a gain, what that gain makes of them (normalising is that measure, then 0.9999 / peak) */
    remove(path);
    CHECK(audio_export(&s, af, RATE, 0, 0, 1.0, NULL, &r, &err, NULL, NULL) && near_f(r.peak, 0.75, 1e-5) && r.frames == (int64_t)(1.5 * RATE) && r.clipped == 0);
    FILE *none = fopen(path, "rb");
    CHECK(none == NULL);
    if (none) fclose(none);
    double peak = r.peak;
    CHECK(audio_export(&s, af, RATE, 0, 0, 0.5, NULL, &r, &err, NULL, NULL) && near_f(r.peak, 0.375, 1e-5));
    CHECK(audio_export(&s, af, RATE, 0, 0, 0.9999 / peak, path, &r, &err, NULL, NULL) && near_f(r.peak, 0.9999, 1e-5) && r.clipped == 0);        /* normalised: the loudest sample is just under full scale */
    w = wav_open(path, NULL);
    if (w) {
        float f[2];
        double top = 0;
        for (int i = 0; i < (int)wav_frames(w); i += 997) { wav_read(w, i, 1, f); if (fabs(f[0]) > top) top = fabs(f[0]); if (fabs(f[1]) > top) top = fabs(f[1]); }
        CHECK(top > 0.99 && top < 1.0);
        wav_close(w);
    }
    ta->volume = 60; tb->volume = 60;                                                /* a mix that was over: normalised down to the same */
    CHECK(audio_export(&s, af, RATE, 0, 0, 1.0, NULL, &r, &err, NULL, NULL) && r.peak > 1.4f && r.clipped > 0);
    double loud = r.peak;
    CHECK(audio_export(&s, af, RATE, 0, 0, 0.9999 / loud, path, &r, &err, NULL, NULL) && r.clipped == 0 && near_f(r.peak, 0.9999, 1e-5));
    ta->volume = 0; tb->volume = 0;

    /* nothing to export, a file that cannot be made, a missing file, and cancelling: told, and no file left */
    remove(path);
    CHECK(audio_export(&s, af, RATE, 2000, 3000, 1.0, path, &r, &err, NULL, NULL) == 0 && err != NULL);       /* a stretch with nothing in it */
    FILE *f = fopen(path, "rb");
    CHECK(f == NULL);
    if (f) fclose(f);
    err = NULL;
    CHECK(audio_export(&s, af, RATE, 0, 0, 1.0, "/no/such/folder/mix.wav", &r, &err, NULL, NULL) == 0 && err != NULL);
    snprintf(ta->parts[0].file, sizeof ta->parts[0].file, "Audio/not-there.wav");
    CHECK(audio_export(&s, af, RATE, 0, 0, 1.0, path, &r, &err, NULL, NULL) && r.regions == 1);               /* the missing one is left out, as in playback */
    snprintf(ta->parts[0].file, sizeof ta->parts[0].file, "%s", a);
    CHECK(audio_export(&s, af, RATE, 0, 0, 1.0, path, &r, &err, NULL, NULL));
    remove(path);
    calls = 0;
    CHECK(audio_export(&s, af, RATE, 0, 0, 1.0, path, &r, &err, stop_after, NULL) == 0 && calls >= 1 && strcmp(err, "cancelled") == 0);
    f = fopen(path, "rb");
    CHECK(f == NULL);
    if (f) fclose(f);
    CHECK(audio_export(&s, af, RATE, 0, 0, 1.0, path, NULL, NULL, NULL, NULL));                                 /* the optional arguments may all be NULL */
    remove(path);
    song_free(&s);
    af_free(af);
    return finish();
}
