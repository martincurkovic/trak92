#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/duck.h"
#include "core/mixer.h"

static void p32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void p16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

/* A float32 WAV in memory holding `frames` frames of `channels` samples. */
static uint8_t *make(size_t *size, int channels, int rate, int frames, const float *samples) {
    size_t data = (size_t)frames * (size_t)channels * 4, total = 44 + data;
    uint8_t *b = calloc(1, total);
    memcpy(b, "RIFF", 4); p32(b + 4, (uint32_t)(total - 8)); memcpy(b + 8, "WAVEfmt ", 8); p32(b + 16, 16);
    p16(b + 20, 3); p16(b + 22, (uint32_t)channels); p32(b + 24, (uint32_t)rate); p32(b + 28, (uint32_t)(rate * channels * 4));
    p16(b + 32, (uint32_t)(channels * 4)); p16(b + 34, 32); memcpy(b + 36, "data", 4); p32(b + 40, (uint32_t)data);
    memcpy(b + 44, samples, data);
    *size = total;
    return b;
}

static int near_f(float a, float b, float tol) { return fabsf(a - b) <= tol; }

static MixRegion region(const Wav *w, int64_t start, int64_t length) {
    return (MixRegion){w, start, length, 0, 0, 0, 1.0f, 0, 0, 0, 0, 0};
}

static void test_pan(void) {
    const float h = 0.70710678f;
    PanMatrix m = pan_matrix(1, 1.0f, 0.0f);
    CHECK(near_f(m.ll, h, 1e-6f) && near_f(m.rl, h, 1e-6f) && m.lr == 0 && m.rr == 0);                      /* mono: -3 dB each side at the centre */
    m = pan_matrix(1, 1.0f, -1.0f);
    CHECK(near_f(m.ll, 1.0f, 1e-6f) && near_f(m.rl, 0.0f, 1e-6f));
    m = pan_matrix(1, 1.0f, 1.0f);
    CHECK(near_f(m.ll, 0.0f, 1e-6f) && near_f(m.rl, 1.0f, 1e-6f));
    m = pan_matrix(1, 0.5f, 0.0f);
    CHECK(near_f(m.ll, 0.5f * h, 1e-6f));                                                                  /* gain folded in */
    for (float pan = -1.0f; pan <= 1.0f; pan += 0.125f) {                                                 /* constant power */
        m = pan_matrix(1, 1.0f, pan);
        CHECK(near_f(m.ll * m.ll + m.rl * m.rl, 1.0f, 1e-5f));
    }
    m = pan_matrix(2, 1.0f, 0.0f);
    CHECK(m.ll == 1.0f && m.rr == 1.0f && m.lr == 0 && m.rl == 0);                                        /* stereo: unity at the centre */
    m = pan_matrix(2, 1.0f, 0.5f);
    CHECK(near_f(m.ll, h, 1e-6f) && m.rr == 1.0f);                                                         /* a balance to the right: the left, the far side, turned down */
    m = pan_matrix(2, 2.0f, -1.0f);
    CHECK(m.ll == 2.0f && near_f(m.rr, 0.0f, 1e-6f));
    m = pan_matrix(1, 1.0f, 7.0f);
    CHECK(near_f(m.rl, 1.0f, 1e-6f));                                                                      /* out of range is held to the edge */
}

static void test_basics(void) {
    float mono[100], stereo[200];
    for (int i = 0; i < 100; i++) { mono[i] = 0.5f; stereo[2 * i] = 1.0f; stereo[2 * i + 1] = -0.5f; }
    size_t sm, ss;
    uint8_t *bm = make(&sm, 1, 44100, 100, mono), *bs = make(&ss, 2, 44100, 100, stereo);
    Wav *wm = wav_open_memory(bm, sm, NULL), *ws = wav_open_memory(bs, ss, NULL);

    /* a region plays only between its start and its length, and the track's gain and pan apply */
    MixRegion r = region(wm, 10, 20);
    MixTrack t = {&r, 1, 0.5f, 0.0f, 0, 0, 0};
    float out[2 * 60];
    memset(out, 0, sizeof out);
    mix_tracks(&t, 1, 44100, 0, 60, out);
    CHECK(out[2 * 9] == 0.0f && out[2 * 9 + 1] == 0.0f && out[2 * 30] == 0.0f && out[2 * 59] == 0.0f);
    CHECK(near_f(out[2 * 10], 0.5f * 0.5f * 0.70710678f, 1e-6f) && near_f(out[2 * 10 + 1], out[2 * 10], 1e-7f) && near_f(out[2 * 29], out[2 * 10], 1e-7f));
    int count = 0;
    for (int f = 0; f < 60; f++) count += out[2 * f] != 0.0f;
    CHECK(count == 20);

    /* it adds to what is there; muted tracks and empty ones add nothing; a region with no file or no length is skipped */
    mix_tracks(&t, 1, 44100, 0, 60, out);
    CHECK(near_f(out[2 * 10], 2 * 0.5f * 0.5f * 0.70710678f, 1e-6f));
    memset(out, 0, sizeof out);
    t.mute = 1;
    mix_tracks(&t, 1, 44100, 0, 60, out);
    CHECK(out[2 * 10] == 0.0f);
    MixRegion none[3] = {{NULL, 0, 50, 0, 0, 0, 1, 0, 0, 0, 0, 0}, region(wm, 0, 0), region(wm, 0, -5)};
    MixTrack tn = {none, 3, 1.0f, 0.0f, 0, 0, 0};
    MixTrack empty = {NULL, 0, 1.0f, 0.0f, 0, 0, 0};
    MixTrack both[2] = {tn, empty};
    mix_tracks(both, 2, 44100, 0, 60, out);
    CHECK(out[0] == 0.0f && out[2 * 10] == 0.0f);

    /* a stereo file keeps its sides (and a balance turns the far one down), and the start of a render may fall inside a region */
    MixRegion rs = region(ws, 0, 100);
    MixTrack ts = {&rs, 1, 1.0f, 0.0f, 0, 0, 0};
    memset(out, 0, sizeof out);
    mix_tracks(&ts, 1, 44100, 40, 10, out);
    CHECK(near_f(out[0], 1.0f, 1e-7f) && near_f(out[1], -0.5f, 1e-7f) && near_f(out[18], 1.0f, 1e-7f));
    ts.pan = 1.0f;
    memset(out, 0, sizeof out);
    mix_tracks(&ts, 1, 44100, 0, 4, out);
    CHECK(near_f(out[0], 0.0f, 1e-6f) && near_f(out[1], -0.5f, 1e-7f));                                   /* hard right: the left side is gone */

    /* the region's own gain multiplies the track's; two tracks sum */
    MixRegion loud = region(wm, 0, 100);
    loud.gain = 2.0f;
    MixTrack pair[2] = {{&loud, 1, 0.5f, -1.0f, 0, 0, 0}, {&loud, 1, 1.0f, -1.0f, 0, 0, 0}};
    memset(out, 0, sizeof out);
    mix_tracks(pair, 2, 44100, 0, 4, out);
    CHECK(near_f(out[0], 0.5f * 2.0f * 0.5f + 1.0f * 2.0f * 0.5f, 1e-6f));                                  /* track gain * region gain * sample, summed: 0.5 + 1.0 */
    wav_close(wm); wav_close(ws); free(bm); free(bs);
}

static void test_offsets_loops_fades(void) {
    float ramp[40];
    for (int i = 0; i < 40; i++) ramp[i] = (float)i / 100.0f;
    size_t size;
    uint8_t *b = make(&size, 1, 44100, 40, ramp);
    Wav *w = wav_open_memory(b, size, NULL);
    float out[2 * 100];

    /* offset: the region begins at file frame 10 */
    MixRegion r = region(w, 5, 20);
    r.offset = 10;
    MixTrack t = {&r, 1, 1.0f, -1.0f, 0, 0, 0};                                                                  /* hard left: out_l = the sample */
    memset(out, 0, sizeof out);
    mix_tracks(&t, 1, 44100, 0, 40, out);
    CHECK(near_f(out[2 * 5], ramp[10], 1e-7f) && near_f(out[2 * 6], ramp[11], 1e-7f) && near_f(out[2 * 24], ramp[29], 1e-7f) && out[2 * 25] == 0.0f);

    /* it plays out when the file does (not looping), even if the region is longer */
    r = region(w, 0, 100);
    r.offset = 35;
    memset(out, 0, sizeof out);
    mix_tracks(&t, 1, 44100, 0, 100, out);
    CHECK(near_f(out[2 * 4], ramp[39], 1e-7f) && out[2 * 5] == 0.0f && out[2 * 50] == 0.0f);

    /* loop: four frames of the file repeat from the offset, until the region ends */
    r = region(w, 3, 30);
    r.offset = 8; r.content = 4; r.loop = 1;
    memset(out, 0, sizeof out);
    mix_tracks(&t, 1, 44100, 0, 50, out);
    int ok = 1;
    for (int k = 0; k < 30; k++) if (!near_f(out[2 * (3 + k)], ramp[8 + k % 4], 1e-7f)) ok = 0;
    CHECK(ok && out[2 * 2] == 0.0f && out[2 * 33] == 0.0f);
    r.content = 0;                                                                                          /* the rest of the file repeats: 8..39, 32 frames */
    r.length = 70;
    memset(out, 0, sizeof out);
    mix_tracks(&t, 1, 44100, 0, 100, out);
    ok = 1;
    for (int k = 0; k < 70; k++) if (!near_f(out[2 * (3 + k)], ramp[8 + k % 32], 1e-7f)) ok = 0;
    CHECK(ok);
    r.content = 1000;                                                                                       /* more than the file has: the whole file, not beyond it */
    memset(out, 0, sizeof out);
    mix_tracks(&t, 1, 44100, 0, 100, out);
    CHECK(near_f(out[2 * (3 + 32)], ramp[8], 1e-7f));

    /* fades at the ends: a constant file climbs over `fade` frames and falls over `fade` frames */
    float one[100];
    for (int i = 0; i < 100; i++) one[i] = 1.0f;
    uint8_t *b1 = make(&size, 1, 44100, 100, one);
    Wav *w1 = wav_open_memory(b1, size, NULL);
    MixRegion f = region(w1, 10, 40);
    f.fade = 4;
    MixTrack tf = {&f, 1, 1.0f, -1.0f, 0, 0, 0};
    memset(out, 0, sizeof out);
    mix_tracks(&tf, 1, 44100, 0, 60, out);
    CHECK(near_f(out[2 * 10], 0.25f, 1e-6f) && near_f(out[2 * 11], 0.5f, 1e-6f) && near_f(out[2 * 12], 0.75f, 1e-6f) && near_f(out[2 * 13], 1.0f, 1e-6f) && near_f(out[2 * 30], 1.0f, 1e-6f));
    CHECK(near_f(out[2 * 46], 1.0f, 1e-6f) && near_f(out[2 * 47], 0.75f, 1e-6f) && near_f(out[2 * 48], 0.5f, 1e-6f) && near_f(out[2 * 49], 0.25f, 1e-6f) && out[2 * 50] == 0.0f);
    f.length = 3;                                                                                           /* a region shorter than its fades: never above either slope */
    memset(out, 0, sizeof out);
    mix_tracks(&tf, 1, 44100, 0, 60, out);
    CHECK(out[2 * 10] <= 0.25f + 1e-6f && out[2 * 11] <= 0.5f + 1e-6f && out[2 * 12] <= 0.25f + 1e-6f && out[2 * 13] == 0.0f);
    wav_close(w); wav_close(w1); free(b); free(b1);
}

static void test_resampling(void) {
    /* a linear ramp is reproduced exactly by linear interpolation: a 22050 Hz file at 44100 plays at half speed */
    float ramp[100];
    for (int i = 0; i < 100; i++) ramp[i] = (float)i / 200.0f;
    size_t size;
    uint8_t *b = make(&size, 1, 22050, 100, ramp);
    Wav *w = wav_open_memory(b, size, NULL);
    MixRegion r = region(w, 0, 150);
    MixTrack t = {&r, 1, 1.0f, -1.0f, 0, 0, 0};
    float out[2 * 200];
    memset(out, 0, sizeof out);
    mix_tracks(&t, 1, 44100, 0, 200, out);
    int ok = 1;
    for (int k = 0; k < 150; k++) if (!near_f(out[2 * k], (float)k / 2.0f / 200.0f, 1e-6f)) ok = 0;
    CHECK(ok);

    /* the other way: 48000 into 44100 reads faster; and a loop wraps in file frames, not engine frames */
    uint8_t *b2 = make(&size, 1, 48000, 100, ramp);
    Wav *w2 = wav_open_memory(b2, size, NULL);
    MixRegion r2 = region(w2, 0, 80);
    MixTrack t2 = {&r2, 1, 1.0f, -1.0f, 0, 0, 0};
    memset(out, 0, sizeof out);
    mix_tracks(&t2, 1, 44100, 0, 100, out);
    double ratio = 48000.0 / 44100.0;
    ok = 1;
    for (int k = 0; k < 80; k++) if (!near_f(out[2 * k], (float)(k * ratio / 200.0), 1e-5f)) ok = 0;
    CHECK(ok);
    r2.loop = 1; r2.content = 20; r2.length = 100;                                                         /* 20 file frames repeat: every 20/ratio engine frames */
    memset(out, 0, sizeof out);
    mix_tracks(&t2, 1, 44100, 0, 100, out);
    ok = 1;
    for (int k = 0; k < 100; k++) {
        double pos = fmod(k * ratio, 20.0);
        if (pos < 19.0 && !near_f(out[2 * k], (float)(pos / 200.0), 1e-5f)) ok = 0;                        /* (within a frame of the wrap, interpolation blends toward the first sample) */
    }
    CHECK(ok);
    wav_close(w); wav_close(w2); free(b); free(b2);
}

static void test_block_independence(void) {
    /* rendering in blocks of any size gives the same samples as one big render: the audio callback's block size is not the song's */
    float a[500], c[1200];
    for (int i = 0; i < 500; i++) a[i] = sinf((float)i * 0.07f);
    for (int i = 0; i < 600; i++) { c[2 * i] = cosf((float)i * 0.031f); c[2 * i + 1] = 0.5f * sinf((float)i * 0.011f); }
    size_t sa, sc;
    uint8_t *ba = make(&sa, 1, 44100, 500, a), *bc = make(&sc, 2, 48000, 600, c);
    Wav *wa = wav_open_memory(ba, sa, NULL), *wc = wav_open_memory(bc, sc, NULL);
    MixRegion r1[2] = {region(wa, 100, 900), region(wa, 1500, 700)}, r2[1] = {region(wc, 40, 1800)};
    r1[0].loop = 1; r1[0].content = 123; r1[0].offset = 17; r1[0].fade = 50;
    r1[1].offset = 20; r1[1].fade = 9;
    r2[0].loop = 1; r2[0].content = 300; r2[0].gain = 0.7f; r2[0].fade = 33;
    MixTrack tracks[2] = {{r1, 2, 0.9f, -0.3f, 0, 0, 0}, {r2, 1, 0.6f, 0.4f, 0, 0, 0}};
    enum { N = 2400 };
    static float whole[N * 2], pieces[N * 2];
    mix_tracks(tracks, 2, 44100, 0, N, whole);
    int sizes[] = {1, 7, 255, 256, 257, 511, 64, 333, 1000};
    int at = 0, k = 0;
    while (at < N) {
        int n = sizes[k++ % 9];
        if (n > N - at) n = N - at;
        mix_tracks(tracks, 2, 44100, at, n, pieces + at * 2);
        at += n;
    }
    int same = 1;
    for (int i = 0; i < N * 2; i++) if (!near_f(whole[i], pieces[i], 1e-6f)) same = 0;
    CHECK(same);
    int sound = 0;
    for (int i = 0; i < N * 2; i++) sound += whole[i] != 0.0f;
    CHECK(sound > 2000);                                                                                    /* (it really did play something) */
    wav_close(wa); wav_close(wc); free(ba); free(bc);
}

static void test_monitor(void) {
    float mono[4] = {1.0f, 0.5f, -1.0f, 0.0f}, stereo[8] = {1.0f, 0.0f, 0.0f, 1.0f, 0.5f, 0.5f, -1.0f, 1.0f}, out[8] = {0};
    mix_monitor(mono, 1, 4, 0.5f, 0.0f, out);
    CHECK(near_f(out[0], 0.5f * 0.70710678f, 1e-6f) && near_f(out[1], out[0], 1e-7f) && near_f(out[4], -out[0], 1e-6f));
    memset(out, 0, sizeof out);
    mix_monitor(stereo, 2, 4, 1.0f, 0.0f, out);
    CHECK(out[0] == 1.0f && out[1] == 0.0f && out[2] == 0.0f && out[3] == 1.0f && out[6] == -1.0f && out[7] == 1.0f);
    mix_monitor(stereo, 2, 4, 1.0f, 0.0f, out);                                                             /* it adds */
    CHECK(out[0] == 2.0f && out[7] == 2.0f);
    memset(out, 0, sizeof out);
    mix_monitor(mono, 1, 0, 1.0f, 0.0f, out);
    CHECK(out[0] == 0.0f);
}

/* A mono track mixes a stereo file down to one channel (the two averaged) and pans it as a mono source; a stereo track keeps the file's two sides. */
static void test_mono_track(void) {
    float stereo[200];
    for (int i = 0; i < 100; i++) { stereo[2 * i] = 1.0f; stereo[2 * i + 1] = 0.0f; }
    size_t ss;
    uint8_t *bs = make(&ss, 2, 44100, 100, stereo);
    Wav *ws = wav_open_memory(bs, ss, NULL);
    MixRegion r = region(ws, 0, 50);
    float out[2 * 10], half = 0.5f * 0.70710678f;
    MixTrack t = {&r, 1, 1.0f, 0.0f, 0, 1, 0};
    memset(out, 0, sizeof out);
    mix_tracks(&t, 1, 44100, 0, 10, out);
    CHECK(near_f(out[0], half, 1e-6f) && near_f(out[1], half, 1e-6f));                                    /* left only in the file, in both ears: half of it, at -3 dB */
    t.pan = 1.0f;
    memset(out, 0, sizeof out);
    mix_tracks(&t, 1, 44100, 0, 10, out);
    CHECK(near_f(out[0], 0.0f, 1e-6f) && near_f(out[1], 0.5f, 1e-6f));                                    /* hard right: all of it on the right, the two channels averaged */
    t.mono = 0;
    t.pan = 0.0f;
    memset(out, 0, sizeof out);
    mix_tracks(&t, 1, 44100, 0, 10, out);
    CHECK(near_f(out[0], 1.0f, 1e-6f) && near_f(out[1], 0.0f, 1e-6f));                                    /* a stereo track: as it is */
    wav_close(ws);
    free(bs);
}

/* Peaks: each track's loudest sample on each side after its gain and pan, and the mix itself is what mix_tracks makes. */
static void test_peaks(void) {
    float mono[3000], stereo[6000];
    for (int i = 0; i < 3000; i++) { mono[i] = i == 1500 ? 0.8f : 0.25f; stereo[2 * i] = 0.5f; stereo[2 * i + 1] = i == 1500 ? -0.9f : 0.1f; }
    size_t sm, ss;
    uint8_t *bm = make(&sm, 1, 44100, 3000, mono), *bs = make(&ss, 2, 44100, 3000, stereo);
    Wav *wm = wav_open_memory(bm, sm, NULL), *ws = wav_open_memory(bs, ss, NULL);
    MixRegion rm = region(wm, 0, 3000), rs = region(ws, 100, 2000);
    MixTrack tr[3] = {{&rm, 1, 1.0f, -1.0f, 0, 0, 0}, {&rs, 1, 0.5f, 0.0f, 0, 0, 0}, {&rm, 1, 1.0f, 0.0f, 1, 0, 0}};         /* a mono one hard left; a stereo one at half; a muted one */
    static float out[2 * 3000], plain[2 * 3000];
    float peaks[6];
    memset(out, 0, sizeof out);
    mix_tracks_peaks(tr, 3, 44100, 0, 3000, out, peaks);
    CHECK(near_f(peaks[0], 0.8f, 1e-6f) && near_f(peaks[1], 0.0f, 1e-6f));                                   /* hard left: all of it on the left, the loudest sample is 0.8 */
    CHECK(near_f(peaks[2], 0.25f, 1e-6f) && near_f(peaks[3], 0.45f, 1e-6f));                                 /* stereo at half: 0.5 * 0.5 left, 0.9 * 0.5 right */
    CHECK(peaks[4] == 0.0f && peaks[5] == 0.0f);                                                             /* muted */
    memset(plain, 0, sizeof plain);
    mix_tracks(tr, 3, 44100, 0, 3000, plain);
    int same = 1;
    for (int i = 0; i < 2 * 3000; i++) if (!near_f(out[i], plain[i], 1e-6f)) same = 0;
    CHECK(same);

    /* in odd blocks the peaks of the blocks are the peaks of the whole, and a block with nothing in it reports 0 */
    float best[2] = {0, 0};
    for (int at = 0, n = 333; at < 3000; at += n) {
        int frames = at + n > 3000 ? 3000 - at : n;
        static float blk[2 * 1000];
        memset(blk, 0, sizeof blk);
        float pk[6];
        mix_tracks_peaks(tr, 3, 44100, at, frames, blk, pk);
        if (pk[0] > best[0]) best[0] = pk[0];
        if (pk[3] > best[1]) best[1] = pk[3];
    }
    CHECK(near_f(best[0], 0.8f, 1e-6f) && near_f(best[1], 0.45f, 1e-6f));
    float quiet[6] = {9, 9, 9, 9, 9, 9};
    memset(out, 0, sizeof out);
    mix_tracks_peaks(tr, 3, 44100, 5000, 100, out, quiet);                                                   /* after everything has ended */
    CHECK(quiet[0] == 0.0f && quiet[1] == 0.0f && quiet[2] == 0.0f && quiet[3] == 0.0f);
    wav_close(wm); wav_close(ws); free(bm); free(bs);
}

/* Automation: a volume lane (tenths of a dB, straight between points) and a pan lane replace the track's own while they have points; the result does not depend on how the song is cut into blocks. */
static void test_automation(void) {
    float mono[4000];
    for (int i = 0; i < 4000; i++) mono[i] = 1.0f;
    size_t sm;
    uint8_t *bm = make(&sm, 1, 44100, 4000, mono);
    Wav *wm = wav_open_memory(bm, sm, NULL);
    MixRegion r = region(wm, 0, 4000);
    r.fade = 0;
    MixTrack t = {&r, 1, 0.5f, 0.0f, 0, 0, 0};
    static const MixAutoPoint vol[] = {{0, 0.0f}, {1000, -200.0f}, {2000, -200.0f}, {3000, -600.0f}};         /* 0 dB, down to -20 dB, held, then off */
    static const MixAutoPoint pan[] = {{0, -100.0f}, {2000, 100.0f}, {0}};
    MixAuto none = {{NULL, 0, 0}, {NULL, 0, 0}, {0}}, both = {{vol, 4, 0}, {pan, 2, 0}, {0}}, vol_only = {{vol, 4, 0}, {NULL, 0, 0}, {0}};
    static float out[2 * 4000], ref[2 * 4000];

    /* no automation: the track's own gain and pan, as before */
    memset(out, 0, sizeof out);
    mix_tracks_auto(&t, &none, 1, 44100, 0, 4000, out, NULL);
    CHECK(near_f(out[0], 0.5f * 0.70710678f, 1e-6f) && near_f(out[2 * 3999], out[0], 1e-6f));

    /* volume only: its value replaces the fader's 0.5 (the pan stays the track's: the centre) */
    memset(out, 0, sizeof out);
    mix_tracks_auto(&t, &vol_only, 1, 44100, 0, 4000, out, NULL);
    CHECK(near_f(out[2 * 16], 0.70710678f * powf(10.0f, -3.2f / 200.0f), 1e-4f));                         /* the first slice's middle is frame 16: 3.2 tenths of a dB down the way to -20 dB */
    CHECK(near_f(out[2 * 500] / 0.70710678f, powf(10.0f, -100.0f / 200.0f), 0.01f));                       /* half way to -20 dB: -10 dB, 0.316 */
    CHECK(near_f(out[2 * 1500] / 0.70710678f, powf(10.0f, -200.0f / 200.0f), 1e-3f));                      /* held at -20 dB */
    CHECK(out[2 * 2900] > 0.0f && out[2 * 2900] < out[2 * 1500]);                                          /* on its way down to off */
    CHECK(out[2 * 3500] == 0.0f && out[2 * 3999] == 0.0f);                                                /* off, and held off after the last point */

    /* a smooth lane: through the same points, but the curve between the first two is not the straight line (62.5 at the quarter point of 0 -> 100 above becomes -125 here at the half), and the level stretch stays level */
    MixLane smooth_vol = {vol, 4, 1};
    MixAuto smooth = {smooth_vol, {NULL, 0, 0}, {0}};
    memset(out, 0, sizeof out);
    mix_tracks_auto(&t, &smooth, 1, 44100, 0, 4000, out, NULL);
    CHECK(near_f(out[2 * 500] / 0.70710678f, powf(10.0f, -125.0f / 200.0f), 0.01f));
    CHECK(near_f(out[2 * 1500] / 0.70710678f, powf(10.0f, -200.0f / 200.0f), 1e-3f));
    CHECK(near_f(out[2 * 1000] / 0.70710678f, powf(10.0f, -200.0f / 200.0f), 0.01f));

    /* pan: hard left at the first point, hard right at the last, equal in the middle; the sum of the squares stays 1 (constant power) */
    memset(out, 0, sizeof out);
    mix_tracks_auto(&t, &both, 1, 44100, 0, 4000, out, NULL);
    CHECK(out[2 * 16 + 1] < out[2 * 16] * 0.05f);
    memset(out, 0, sizeof out);
    MixAuto pan_only = {{NULL, 0, 0}, {pan, 2, 0}, {0}};
    mix_tracks_auto(&t, &pan_only, 1, 44100, 0, 4000, out, NULL);
    CHECK(out[0] > 0.45f && out[1] < 0.01f);                                                              /* all left at the start, at the track's 0.5 */
    CHECK(near_f(out[2 * 1008], out[2 * 1008 + 1], 0.02f));                                               /* the middle of the lane */
    CHECK(out[2 * 3999] < 0.01f && out[2 * 3999 + 1] > 0.45f);                                            /* held hard right after the last point */
    for (int f = 0; f < 4000; f += 250) CHECK(near_f(out[2 * f] * out[2 * f] + out[2 * f + 1] * out[2 * f + 1], 0.25f, 0.01f));

    /* block-size independence: one render and the same in odd blocks are the same samples, with the lanes on */
    memset(ref, 0, sizeof ref);
    mix_tracks_auto(&t, &both, 1, 44100, 0, 4000, ref, NULL);
    memset(out, 0, sizeof out);
    int sizes[] = {1, 7, 31, 32, 33, 500, 513, 100}, at = 0, k = 0;
    while (at < 4000) {
        int n = sizes[k++ % 8] < 4000 - at ? sizes[(k - 1) % 8] : 4000 - at;
        mix_tracks_auto(&t, &both, 1, 44100, at, n, out + 2 * at, NULL);
        at += n;
    }
    int same = 1;
    for (int i = 0; i < 2 * 4000; i++) if (!near_f(out[i], ref[i], 1e-6f)) same = 0;
    CHECK(same);

    /* peaks follow the automated level; two tracks, one automated, are mixed separately */
    float pk[4];
    MixAuto two[2] = {both, none};
    MixTrack tt[2] = {t, t};
    memset(out, 0, sizeof out);
    mix_tracks_auto(tt, two, 2, 44100, 0, 4000, out, pk);
    CHECK(pk[0] > 0.3f && pk[2] > 0.3f && near_f(pk[3], pk[2], 1e-6f));                                    /* the plain one: the centre, 0.35 a side */
    wav_close(wm);
    free(bm);
}

/* Phase invert: the track's samples are turned upside down, exactly. A duck dips the track's gain at each trigger and recovers along its curve, the same whatever the block size. */
static void test_invert_and_duck(void) {
    float mono[6000];
    for (int i = 0; i < 6000; i++) mono[i] = 0.5f;
    size_t sm;
    uint8_t *bm = make(&sm, 1, 44100, 6000, mono);
    Wav *wm = wav_open_memory(bm, sm, NULL);
    MixRegion r = region(wm, 0, 6000);
    r.fade = 0;
    MixTrack t = {0};
    t.regions = &r; t.nregions = 1; t.gain = 1.0f;
    static float out[2 * 6000], inv[2 * 6000], ref[2 * 6000];
    mix_tracks_auto(&t, NULL, 1, 44100, 0, 6000, out, NULL);
    t.invert = 1;
    mix_tracks_auto(&t, NULL, 1, 44100, 0, 6000, inv, NULL);
    int exact = 1;
    for (int i = 0; i < 2 * 6000; i++) if (inv[i] != -out[i]) exact = 0;
    CHECK(exact && out[100] > 0.3f && inv[100] < -0.3f);

    /* a duck: triggers at frames 1000 and 4000, each dip 1000 frames long, to 25% of the level; the hard shape is a straight way back */
    t.invert = 0;
    static const int64_t start[] = {1000, 4000}, len[] = {1000, 1000};
    MixAuto au = {{NULL, 0, 0}, {NULL, 0, 0}, {start, len, 2, 1000, 0.75f, DUCK_HARD}};
    memset(out, 0, sizeof out);
    mix_tracks_auto(&t, &au, 1, 44100, 0, 6000, out, NULL);
    float free_level = out[2 * 500];
    CHECK(near_f(out[2 * 500], out[2 * 3500], 1e-6f) && free_level > 0.3f);                              /* between the dips: untouched */
    CHECK(near_f(out[2 * 1000 + 2 * 16] / free_level, 0.25f + 0.75f * 0.016f, 0.03f));                     /* at the trigger: down to 25% (the slice's middle is a little into it) */
    CHECK(near_f(out[2 * 1500] / free_level, 0.25f + 0.75f * 0.5f, 0.03f));                               /* half way back */
    CHECK(near_f(out[2 * 1990] / free_level, 1.0f, 0.05f) && near_f(out[2 * 2100] / free_level, 1.0f, 1e-3f));        /* recovered by the end of the dip */
    CHECK(near_f(out[2 * 4016] / free_level, 0.25f + 0.75f * 0.016f, 0.03f));                             /* the second one is the same */
    /* the same in odd blocks, with the duck and the inversion both on */
    t.invert = 1;
    memset(ref, 0, sizeof ref);
    mix_tracks_auto(&t, &au, 1, 44100, 0, 6000, ref, NULL);
    memset(inv, 0, sizeof inv);
    int sizes[] = {1, 7, 31, 32, 33, 500, 513, 100}, at = 0, k = 0;
    while (at < 6000) {
        int n = sizes[k++ % 8] < 6000 - at ? sizes[(k - 1) % 8] : 6000 - at;
        mix_tracks_auto(&t, &au, 1, 44100, at, n, inv + 2 * at, NULL);
        at += n;
    }
    int same = 1;
    for (int i = 0; i < 2 * 6000; i++) if (!near_f(inv[i], ref[i], 1e-6f)) same = 0;
    CHECK(same && ref[2 * 1016] < 0.0f && near_f(ref[2 * 2500], -free_level, 1e-6f));
    /* a full-depth duck goes to silence at the trigger; overlapping dips take the deeper */
    static const int64_t s2[] = {500, 700}, l2[] = {1000, 1000};
    MixAuto deep = {{NULL, 0, 0}, {NULL, 0, 0}, {s2, l2, 2, 1000, 1.0f, DUCK_HARD}};
    t.invert = 0;
    memset(out, 0, sizeof out);
    mix_tracks_auto(&t, &deep, 1, 44100, 0, 6000, out, NULL);
    CHECK(fabsf(out[2 * 516]) < 0.5f * 0.05f && fabsf(out[2 * 716]) < 0.5f * 0.05f);                       /* (the second trigger drops it again) */
    CHECK(near_f(out[2 * 1000] / free_level, 0.3f, 0.04f));                          /* at frame 1000 the first dip is half way back (a 50% dip) and the second 30% through (a 70% dip): the deeper one, so the level is 30% */
    wav_close(wm);
    free(bm);
}

/* The fade curves: every one starts at nothing and ends at all of it, climbs all the way, and what the mixer plays is the same function (a fade out the same curve backwards). */
static void test_fade_curves(void) {
    for (int c = 0; c < 5; c++) {
        CHECK(mix_fade_shape(c, 0.0f) == 0.0f && mix_fade_shape(c, 1.0f) == 1.0f && mix_fade_shape(c, -1.0f) == 0.0f && mix_fade_shape(c, 2.0f) == 1.0f);
        int rises = 1;
        for (int k = 1; k <= 100; k++) if (mix_fade_shape(c, k / 100.0f) < mix_fade_shape(c, (k - 1) / 100.0f)) rises = 0;
        CHECK(rises);
    }
    CHECK(near_f(mix_fade_shape(0, 0.3f), 0.3f, 1e-6f) && near_f(mix_fade_shape(1, 0.5f), sinf((float)M_PI / 4.0f), 1e-6f));
    CHECK(near_f(mix_fade_shape(2, 0.5f), 0.75f, 1e-6f) && near_f(mix_fade_shape(3, 0.5f), 0.25f, 1e-6f) && near_f(mix_fade_shape(4, 0.5f), 0.5f, 1e-6f));
    CHECK(near_f(mix_fade_shape(4, 0.2f) + mix_fade_shape(4, 0.8f), 1.0f, 1e-6f));                    /* the S-curve is symmetrical about the middle */
    CHECK(mix_fade_shape(2, 0.25f) > mix_fade_shape(0, 0.25f) && mix_fade_shape(3, 0.25f) < mix_fade_shape(0, 0.25f));      /* fast is above the line, slow below it */
    CHECK(near_f(mix_fade_shape(77, 0.4f), 0.4f, 1e-6f));                                                                  /* (an unknown curve is a line) */

    float mono[3000];
    for (int i = 0; i < 3000; i++) mono[i] = 1.0f;
    size_t sm;
    uint8_t *bm = make(&sm, 1, 44100, 3000, mono);
    Wav *wm = wav_open_memory(bm, sm, NULL);
    const float c = 0.70710678f;
    for (int curve = 2; curve <= 4; curve++) {
        MixRegion r = region(wm, 0, 2000);
        r.fade = 0; r.fade_in = 500; r.fade_out = 400; r.curve_in = r.curve_out = curve;
        MixTrack t = {0};
        t.regions = &r; t.nregions = 1; t.gain = 1.0f;
        static float out[2 * 3000];
        memset(out, 0, sizeof out);
        mix_tracks(&t, 1, 44100, 0, 2000, out);
        CHECK(near_f(out[2 * 250] / c, mix_fade_shape(curve, 250.5f / 500.0f), 1e-4f));                                        /* in: the curve */
        CHECK(near_f(out[2 * 1800] / c, mix_fade_shape(curve, 199.5f / 400.0f), 1e-4f) && out[2 * 1000] / c > 0.999f);        /* out: the same curve, backwards */
    }
    wav_close(wm);
    free(bm);
}

/* A region's own fades: a linear one is a straight line over its length, an equal-power one a quarter of a sine, and an overlapping pair (the first fading out, the second in, over the overlap) keeps its power constant. */
static void test_region_fades(void) {
    float mono[4000];
    for (int i = 0; i < 4000; i++) mono[i] = 1.0f;
    size_t sm;
    uint8_t *bm = make(&sm, 1, 44100, 4000, mono);
    Wav *wm = wav_open_memory(bm, sm, NULL);
    MixRegion r = region(wm, 0, 2000);
    r.fade = 0;
    MixTrack t = {0};
    t.regions = &r; t.nregions = 1; t.gain = 1.0f;
    static float out[2 * 4000];
    const float c = 0.70710678f;                                                  /* the centre of a mono source */
    r.fade_in = 500; r.fade_out = 400;
    memset(out, 0, sizeof out);
    mix_tracks(&t, 1, 44100, 0, 2000, out);
    CHECK(near_f(out[0] / c, 0.5f / 500.0f, 1e-4f) && near_f(out[2 * 250] / c, 250.5f / 500.0f, 1e-4f) && near_f(out[2 * 499] / c, 499.5f / 500.0f, 1e-4f));      /* a straight line up, over 500 frames */
    CHECK(near_f(out[2 * 500] / c, 1.0f, 1e-6f) && near_f(out[2 * 1000] / c, 1.0f, 1e-6f));                                                                   /* and then it is all there */
    CHECK(near_f(out[2 * 1600] / c, 399.5f / 400.0f, 1e-4f) && near_f(out[2 * 1800] / c, 199.5f / 400.0f, 1e-4f) && near_f(out[2 * 1999] / c, 0.5f / 400.0f, 1e-4f));  /* and a straight line down over the last 400 */
    r.curve_in = 1;
    memset(out, 0, sizeof out);
    mix_tracks(&t, 1, 44100, 0, 2000, out);
    CHECK(near_f(out[2 * 250] / c, sinf(250.5f / 500.0f * (float)M_PI / 2.0f), 1e-4f) && near_f(out[2 * 1800] / c, 199.5f / 400.0f, 1e-4f));                  /* (the out is still linear) */
    /* two regions crossfaded over 400 frames: the gains of the two, each on its own, sum in power to 1 all through the overlap */
    MixRegion a = region(wm, 0, 2000), b = region(wm, 1600, 2000);
    a.fade = b.fade = 0;
    a.fade_out = 400; a.curve_out = 1;
    b.fade_in = 400; b.curve_in = 1;
    MixTrack ta = {0}, tb = {0};
    ta.regions = &a; ta.nregions = 1; ta.gain = 1.0f;
    tb.regions = &b; tb.nregions = 1; tb.gain = 1.0f;
    static float oa[2 * 4000], ob[2 * 4000];
    memset(oa, 0, sizeof oa); memset(ob, 0, sizeof ob);
    mix_tracks(&ta, 1, 44100, 0, 2400, oa);
    mix_tracks(&tb, 1, 44100, 0, 2400, ob);
    int constant = 1;
    for (int f = 1600; f < 2000; f++) {
        float ga = oa[2 * f] / c, gb = ob[2 * f] / c;
        if (!near_f(ga * ga + gb * gb, 1.0f, 2e-3f)) constant = 0;
    }
    CHECK(constant && oa[2 * 1500] / c > 0.999f && ob[2 * 2100] / c > 0.999f && ob[2 * 1500] == 0.0f);
    /* a fade longer than its region is the region, not past it; block independence with the fades on */
    r.fade_in = 5000; r.fade_out = 0;
    static float ref[2 * 4000];
    memset(ref, 0, sizeof ref);
    mix_tracks(&t, 1, 44100, 0, 2000, ref);
    memset(out, 0, sizeof out);
    for (int at = 0; at < 2000; at += 333) mix_tracks(&t, 1, 44100, at, 2000 - at < 333 ? 2000 - at : 333, out + 2 * at);
    int same = 1;
    for (int i = 0; i < 2 * 2000; i++) if (!near_f(out[i], ref[i], 1e-6f)) same = 0;
    CHECK(same && ref[2 * 1999] > ref[2 * 1000] && ref[2 * 1999] < 1.0f * c);
    wav_close(wm);
    free(bm);
}

/* Routing: a stereo track goes to the pair it is routed to, a mono track to one channel alone (no pan, the signal as it is), anything that does not fit the buffer to the first two. */
/* A region that begins before the song (a track delayed earlier) plays from where the song starts, from the middle of its file. */
static void test_region_before_zero(void) {
    float ramp[400];
    for (int i = 0; i < 400; i++) ramp[i] = (float)i / 1000.0f;
    size_t sm;
    uint8_t *bm = make(&sm, 1, 44100, 400, ramp);
    Wav *w = wav_open_memory(bm, sm, NULL);
    MixRegion r = region(w, -100, 300);                          /* 100 frames before 0, 300 long: plays frames 0..199 of the song, frames 100..299 of the file */
    r.fade = 0;
    MixTrack t = {&r, 1, 1.0f, -1.0f, 0, 1, 0};                  /* hard left: the left channel carries the signal at full gain */
    float out[2 * 300] = {0};
    mix_tracks(&t, 1, 44100, 0, 300, out);
    CHECK(near_f(out[0], 0.100f, 1e-3f) && near_f(out[2 * 150], 0.250f, 1e-3f) && near_f(out[2 * 199], 0.299f, 1e-3f));
    CHECK(out[2 * 200] == 0.0f && out[2 * 250] == 0.0f);            /* and it is over after its length */
    wav_close(w);
    free(bm);
}

static void test_routes(void) {
    float mono[1000];
    for (int i = 0; i < 1000; i++) mono[i] = 0.5f;
    size_t sm;
    uint8_t *bm = make(&sm, 1, 44100, 1000, mono);
    Wav *wm = wav_open_memory(bm, sm, NULL);
    MixRegion r = region(wm, 0, 1000);
    r.fade = 0;
    MixTrack t = {0};
    t.regions = &r; t.nregions = 1; t.gain = 1.0f; t.mono = 1;
    static float out[4 * 1000];
    const float c = 0.70710678f;
    MixRoute to_pair2 = {2, 0}, to_one = {3, 1}, too_far = {6, 0}, one_too_far = {4, 1};
    memset(out, 0, sizeof out);
    mix_tracks_route(&t, NULL, &to_pair2, 1, 44100, 0, 1000, out, 4, NULL);
    CHECK(out[4 * 100] == 0.0f && out[4 * 100 + 1] == 0.0f && near_f(out[4 * 100 + 2], 0.5f * c, 1e-6f) && near_f(out[4 * 100 + 3], 0.5f * c, 1e-6f));      /* the second pair, centred */
    memset(out, 0, sizeof out);
    t.pan = -1.0f;                                                                                         /* a single output ignores the pan: the signal itself, on that channel alone */
    mix_tracks_route(&t, NULL, &to_one, 1, 44100, 0, 1000, out, 4, NULL);
    CHECK(near_f(out[4 * 100 + 3], 0.5f, 1e-5f) && out[4 * 100] == 0.0f && out[4 * 100 + 1] == 0.0f && out[4 * 100 + 2] == 0.0f);
    memset(out, 0, sizeof out);
    mix_tracks_route(&t, NULL, &to_pair2, 1, 44100, 0, 1000, out, 4, NULL);
    CHECK(near_f(out[4 * 100 + 2], 0.5f, 1e-5f) && out[4 * 100 + 3] < 1e-6f);                              /* a pair keeps its pan (hard left) */
    t.pan = 0.0f;
    memset(out, 0, sizeof out);
    mix_tracks_route(&t, NULL, &too_far, 1, 44100, 0, 1000, out, 4, NULL);                                 /* not on this device: the first two */
    CHECK(near_f(out[4 * 100], 0.5f * c, 1e-6f) && near_f(out[4 * 100 + 1], 0.5f * c, 1e-6f) && out[4 * 100 + 2] == 0.0f && out[4 * 100 + 3] == 0.0f);
    memset(out, 0, sizeof out);
    mix_tracks_route(&t, NULL, &one_too_far, 1, 44100, 0, 1000, out, 4, NULL);
    CHECK(near_f(out[4 * 100], 0.5f * c, 1e-6f) && out[4 * 100 + 2] == 0.0f);
    /* with two channels (or no routes) it is the stereo mix it always was, and two tracks to different places do not touch each other */
    static float st[2 * 1000], ref[2 * 1000];
    memset(st, 0, sizeof st); memset(ref, 0, sizeof ref);
    mix_tracks_route(&t, NULL, &to_pair2, 1, 44100, 0, 1000, st, 2, NULL);
    mix_tracks_auto(&t, NULL, 1, 44100, 0, 1000, ref, NULL);
    int same = 1;
    for (int i = 0; i < 2000; i++) if (st[i] != ref[i]) same = 0;
    CHECK(same);
    MixTrack both[2] = {t, t};
    MixRoute routes[2] = {{0, 0}, {2, 0}};
    float pk[4];
    memset(out, 0, sizeof out);
    mix_tracks_route(both, NULL, routes, 2, 44100, 0, 1000, out, 4, pk);
    CHECK(near_f(out[4 * 10], out[4 * 10 + 2], 1e-6f) && near_f(out[4 * 10 + 1], out[4 * 10 + 3], 1e-6f) && pk[0] > 0.3f && near_f(pk[0], pk[2], 1e-6f));
    wav_close(wm);
    free(bm);
}

int main(void) {
    test_automation();
    test_region_before_zero();
    test_invert_and_duck();
    test_region_fades();
    test_fade_curves();
    test_routes();
    test_peaks();
    test_mono_track();
    test_pan();
    test_basics();
    test_offsets_loops_fades();
    test_resampling();
    test_block_independence();
    test_monitor();
    return finish();
}
