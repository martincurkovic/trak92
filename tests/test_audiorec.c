#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "core/audiorec.h"
#include "core/wav.h"

static int near_f(double a, double b, double tol) { return fabs(a - b) <= tol; }

static void test_roundtrip(void) {
    const char *path = "build/test_audiorec_tmp.wav";
    const char *err = NULL;
    AudioRec *r = audiorec_open(path, 2, 44100, 1.0, &err);
    CHECK(r != NULL && audiorec_channels(r) == 2 && audiorec_rate(r) == 44100 && audiorec_frames(r) == 0);
    enum { N = 30000 };
    float *in = malloc(N * 2 * sizeof *in);
    for (int i = 0; i < N; i++) { in[2 * i] = 0.5f * sinf((float)i * 0.05f); in[2 * i + 1] = -0.25f * cosf((float)i * 0.03f); }
    int pushed = 0, sizes[] = {1, 255, 256, 700, 4096, 333};
    for (int k = 0; pushed < N; k++) {                                       /* in the odd block sizes a device might call with, with the writer running in step */
        int n = sizes[k % 6] < N - pushed ? sizes[k % 6] : N - pushed;
        audiorec_push(r, in + 2 * pushed, n);
        pushed += n;
        if (k % 5 == 0) usleep(1000);
    }
    CHECK(audiorec_frames(r) == N && audiorec_dropped(r) == 0);
    int64_t written = 0;
    CHECK(audiorec_close(r, &written) && written == N);
    Wav *w = wav_open(path, &err);
    CHECK(w && wav_frames(w) == N && wav_channels(w) == 2 && wav_rate(w) == 44100);
    if (w) {
        float *back = malloc(N * 2 * sizeof *back);
        wav_read(w, 0, N, back);
        int ok = 1;
        for (int i = 0; i < N * 2; i++) if (!near_f(back[i], in[i], 2e-7)) ok = 0;                          /* 24 bits: about 1.2e-7 a step */
        CHECK(ok);
        free(back);
        wav_close(w);
    }
    free(in);
    remove(path);
}

static void test_silence_and_mono(void) {
    const char *path = "build/test_audiorec_tmp2.wav";
    AudioRec *r = audiorec_open(path, 1, 48000, 0.5, NULL);
    CHECK(r != NULL);
    float tone[1000];
    for (int i = 0; i < 1000; i++) tone[i] = 0.9f;
    audiorec_push_silence(r, 500);
    audiorec_push(r, tone, 1000);
    audiorec_push_silence(r, 250);
    audiorec_push(r, NULL, 0);                                               /* nothing */
    int64_t written = 0;
    CHECK(audiorec_frames(r) == 1750 && audiorec_close(r, &written) && written == 1750);
    Wav *w = wav_open(path, NULL);
    CHECK(w && wav_frames(w) == 1750 && wav_channels(w) == 1);
    if (w) {
        float f[1750];
        wav_read(w, 0, 1750, f);
        CHECK(f[0] == 0.0f && f[499] == 0.0f && near_f(f[500], 0.9, 1e-6) && near_f(f[1499], 0.9, 1e-6) && f[1500] == 0.0f && f[1749] == 0.0f);
        wav_close(w);
    }
    remove(path);
}

static void test_overrun_and_failures(void) {
    const char *path = "build/test_audiorec_tmp3.wav";
    AudioRec *r = audiorec_open(path, 1, 8000, 0.25, NULL);                  /* a ring of 2000 frames */
    CHECK(r != NULL);
    static float big[50000];
    audiorec_push(r, big, 50000);                                            /* far more than fits at once: what does not is counted, not waited for */
    CHECK(audiorec_frames(r) == 50000 && audiorec_dropped(r) > 40000 && audiorec_dropped(r) < 50000);
    int64_t written = 0;
    int64_t dropped = audiorec_dropped(r);
    CHECK(audiorec_close(r, &written) && written + dropped == 50000);        /* every frame is either in the file or counted as dropped */
    remove(path);

    const char *err = NULL;
    CHECK(audiorec_open("/no/such/folder/x.wav", 1, 44100, 1.0, &err) == NULL && err != NULL);
    CHECK(audiorec_open(path, 3, 44100, 1.0, &err) == NULL && audiorec_open(path, 1, 100, 1.0, &err) == NULL);
    CHECK(audiorec_close(NULL, NULL) == 0);
}

int main(void) {
    test_roundtrip();
    test_silence_and_mono();
    test_overrun_and_failures();
    return finish();
}
