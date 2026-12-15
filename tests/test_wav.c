#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "core/peaks.h"
#include "core/wav.h"

static void p32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void p16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

/* A WAV in memory: format tag (1 PCM, 3 float), bits, channels, rate, and frames of interleaved samples in [-1, 1]. extensible: the 40-byte format chunk. A LIST chunk
 * (odd length, so padded) goes before the data when `extra_chunk` is set. data_len_override: the declared data length when not 0xFFFFFFFE (which means the right one). */
static uint8_t *make_wav(size_t *size, int tag, int bits, int channels, int rate, int frames, const float *samples, int extensible, int extra_chunk, uint32_t data_len_override) {
    int bytes = bits / 8;
    size_t data_len = (size_t)frames * (size_t)channels * (size_t)bytes;
    size_t fmt_len = extensible ? 40 : 16, extra = extra_chunk ? 8 + 5 + 1 : 0;
    size_t total = 12 + 8 + fmt_len + extra + 8 + data_len;
    uint8_t *b = calloc(1, total + 8);
    memcpy(b, "RIFF", 4);
    p32(b + 4, (uint32_t)(total - 8));
    memcpy(b + 8, "WAVE", 4);
    size_t at = 12;
    memcpy(b + at, "fmt ", 4);
    p32(b + at + 4, (uint32_t)fmt_len);
    p16(b + at + 8, extensible ? 0xFFFE : (uint32_t)tag);
    p16(b + at + 10, (uint32_t)channels);
    p32(b + at + 12, (uint32_t)rate);
    p32(b + at + 16, (uint32_t)(rate * channels * bytes));
    p16(b + at + 20, (uint32_t)(channels * bytes));
    p16(b + at + 22, (uint32_t)bits);
    if (extensible) { p16(b + at + 24, 22); p16(b + at + 26, (uint32_t)bits); p32(b + at + 28, 3); p16(b + at + 32, (uint32_t)tag); }
    at += 8 + fmt_len;
    if (extra_chunk) { memcpy(b + at, "LIST", 4); p32(b + at + 4, 5); memcpy(b + at + 8, "abcde", 5); at += 8 + 6; }
    memcpy(b + at, "data", 4);
    p32(b + at + 4, data_len_override == 0xFFFFFFFEu ? (uint32_t)data_len : data_len_override);
    at += 8;
    for (int i = 0; i < frames * channels; i++) {
        float x = samples[i];
        uint8_t *p = b + at + (size_t)i * (size_t)bytes;
        if (tag == 3) { memcpy(p, &x, 4); continue; }
        double scale = bits == 16 ? 32767.0 : bits == 24 ? 8388607.0 : 2147483647.0;
        int64_t v = (int64_t)llround((double)x * scale);
        for (int k = 0; k < bytes; k++) p[k] = (uint8_t)(v >> (8 * k));
    }
    *size = total;
    return b;
}

static int near_f(float a, float b, float tol) { return fabsf(a - b) <= tol; }

static void test_formats(void) {
    const float mono[] = {0.0f, 0.5f, -0.5f, 1.0f, -1.0f, 0.25f};
    const float stereo[] = {0.1f, -0.1f, 0.5f, 0.25f, -0.75f, 0.0f};
    struct { int tag, bits, ext, extra; float tol; } cases[] = {
        {1, 16, 0, 0, 1.0f / 32000}, {1, 24, 0, 0, 1e-6f}, {1, 32, 0, 0, 1e-6f}, {3, 32, 0, 0, 0}, {1, 24, 1, 0, 1e-6f}, {3, 32, 1, 1, 0}, {1, 16, 0, 1, 1.0f / 32000},
    };
    for (unsigned c = 0; c < sizeof cases / sizeof *cases; c++) {
        size_t size;
        uint8_t *b = make_wav(&size, cases[c].tag, cases[c].bits, 1, 44100, 6, mono, cases[c].ext, cases[c].extra, 0xFFFFFFFEu);
        const char *err = NULL;
        Wav *w = wav_open_memory(b, size, &err);
        CHECK(w != NULL);
        if (w) {
            float out[6];
            CHECK(wav_channels(w) == 1 && wav_rate(w) == 44100 && wav_frames(w) == 6 && wav_read(w, 0, 6, out) == 6);
            int ok = 1;
            for (int i = 0; i < 6; i++) if (!near_f(out[i], mono[i], cases[c].tol + 1e-7f)) ok = 0;
            CHECK(ok);
            wav_close(w);
        }
        free(b);
        b = make_wav(&size, cases[c].tag, cases[c].bits, 2, 48000, 3, stereo, cases[c].ext, cases[c].extra, 0xFFFFFFFEu);
        w = wav_open_memory(b, size, &err);
        CHECK(w != NULL);
        if (w) {
            float out[6];
            CHECK(wav_channels(w) == 2 && wav_rate(w) == 48000 && wav_frames(w) == 3 && wav_read(w, 0, 3, out) == 3);
            int ok = 1;
            for (int i = 0; i < 6; i++) if (!near_f(out[i], stereo[i], cases[c].tol + 1e-7f)) ok = 0;
            CHECK(ok);
            wav_close(w);
        }
        free(b);
    }
}

static void test_reading_edges(void) {
    float ramp[100];
    for (int i = 0; i < 100; i++) ramp[i] = (float)i / 100.0f;
    size_t size;
    uint8_t *b = make_wav(&size, 3, 32, 1, 44100, 100, ramp, 0, 0, 0xFFFFFFFEu);
    Wav *w = wav_open_memory(b, size, NULL);
    CHECK(w != NULL);
    float out[40];
    CHECK(wav_read(w, 90, 10, out) == 10 && near_f(out[0], 0.9f, 1e-6f) && near_f(out[9], 0.99f, 1e-6f));
    CHECK(wav_read(w, 95, 10, out) == 5 && near_f(out[4], 0.99f, 1e-6f) && out[5] == 0.0f && out[9] == 0.0f);          /* past the end: silence */
    CHECK(wav_read(w, -5, 10, out) == 5 && out[0] == 0.0f && out[4] == 0.0f && near_f(out[5], 0.0f, 1e-6f) && near_f(out[6], 0.01f, 1e-6f));
    CHECK(wav_read(w, 1000, 4, out) == 0 && out[3] == 0.0f && wav_read(w, 5, 0, out) == 0);
    wav_prefetch(w, 0, 100);                                                                                            /* (not mapped: nothing happens) */
    wav_close(w);
    wav_close(NULL);
    free(b);

    /* a data length of zero (a take cut short) or longer than the file runs to the end; a half frame at the end is dropped */
    b = make_wav(&size, 3, 32, 1, 44100, 100, ramp, 0, 0, 0);
    w = wav_open_memory(b, size, NULL);
    CHECK(w && wav_frames(w) == 100);
    wav_close(w);
    free(b);
    b = make_wav(&size, 3, 32, 1, 44100, 100, ramp, 0, 0, 0x7FFFFFFFu);
    w = wav_open_memory(b, size, NULL);
    CHECK(w && wav_frames(w) == 100);
    wav_close(w);
    w = wav_open_memory(b, size - 2, NULL);
    CHECK(w && wav_frames(w) == 99);
    wav_close(w);
    free(b);
}

static void test_rejects(void) {
    size_t size;
    float s[4] = {0, 0, 0, 0};
    const char *err = NULL;
    uint8_t *good = make_wav(&size, 1, 16, 1, 44100, 4, s, 0, 0, 0xFFFFFFFEu);
    CHECK(wav_open_memory(good, 0, &err) == NULL && err);
    CHECK(wav_open_memory(good, 11, &err) == NULL);
    uint8_t *b = malloc(size);
    memcpy(b, good, size);
    b[0] = 'X';
    CHECK(wav_open_memory(b, size, &err) == NULL);                                                      /* not RIFF */
    memcpy(b, good, size);
    b[20] = 7;                                                                                          /* a format this program does not play */
    CHECK(wav_open_memory(b, size, &err) == NULL);
    memcpy(b, good, size);
    b[22] = 3;                                                                                          /* three channels */
    CHECK(wav_open_memory(b, size, &err) == NULL);
    memcpy(b, good, size);
    b[22] = 0;                                                                                          /* none */
    CHECK(wav_open_memory(b, size, &err) == NULL);
    memcpy(b, good, size);
    b[24] = 0; b[25] = 0; b[26] = 0; b[27] = 0;                                                         /* a rate of zero */
    CHECK(wav_open_memory(b, size, &err) == NULL);
    memcpy(b, good, size);
    b[32] = 9;                                                                                          /* a frame size that does not fit */
    CHECK(wav_open_memory(b, size, &err) == NULL);
    memcpy(b, good, size);
    memcpy(b + 36, "junk", 4);                                                                          /* no data chunk at all */
    CHECK(wav_open_memory(b, size, &err) == NULL);
    free(b);
    free(good);
    CHECK(wav_open("/no/such/file.wav", &err) == NULL && err);
}

static void test_fuzz(void) {
    float s[64];
    for (int i = 0; i < 64; i++) s[i] = sinf((float)i);
    size_t size;
    uint8_t *good = make_wav(&size, 1, 24, 2, 44100, 32, s, 1, 1, 0xFFFFFFFEu), *b = malloc(size);
    unsigned seed = 12345;
    int opened = 0, refused = 0;
    for (int round = 0; round < 20000; round++) {
        memcpy(b, good, size);
        seed = seed * 1103515245u + 12345u;
        int flips = 1 + (int)((seed >> 16) % 4);
        for (int k = 0; k < flips; k++) {
            seed = seed * 1103515245u + 12345u;
            b[(seed >> 8) % size] = (uint8_t)(seed >> 3);
        }
        seed = seed * 1103515245u + 12345u;
        size_t cut = (seed >> 8) % 8 == 0 ? (seed >> 12) % (size + 1) : size;                             /* sometimes truncated too */
        Wav *w = wav_open_memory(b, cut, NULL);
        if (!w) { refused++; continue; }
        opened++;
        float out[256];
        wav_read(w, -3, 100, out);                                                                      /* whatever it parsed, reading it stays inside the buffer (ASan checks) */
        wav_read(w, wav_frames(w) - 2, 100, out);
        wav_close(w);
    }
    printf("  fuzz: %d opened, %d refused, no crash\n", opened, refused);
    CHECK(opened > 0 && refused > 0);
    free(b);
    free(good);
}

static void test_writer(void) {
    char path[512];
    const char *dir = getenv("TMPDIR");
    snprintf(path, sizeof path, "%s/miditrak-wavtest-%d.wav", dir && dir[0] ? dir : "/tmp", (int)getpid());
    const char *err = NULL;
    CHECK(wavw_open("/no/such/dir/x.wav", 1, 44100, &err) == NULL && wavw_open(path, 3, 44100, &err) == NULL && wavw_open(path, 1, 10, &err) == NULL);
    WavWriter *w = wavw_open(path, 2, 48000, &err);
    CHECK(w != NULL);
    float block[2 * 1000];
    for (int i = 0; i < 1000; i++) { block[2 * i] = sinf((float)i * 0.05f) * 0.8f; block[2 * i + 1] = i == 500 ? 2.5f : (i == 501 ? -3.0f : cosf((float)i * 0.05f) * 0.3f); }
    CHECK(wavw_write(w, block, 1000) && wavw_write(w, block, 0) && wavw_frames(w) == 1000);
    CHECK(wavw_write(w, block, 1000) && wavw_frames(w) == 2000);
    CHECK(wavw_close(w) == 1);
    Wav *r = wav_open(path, &err);
    CHECK(r != NULL);
    if (r) {
        CHECK(wav_channels(r) == 2 && wav_rate(r) == 48000 && wav_frames(r) == 2000 && wav_format(r) == WAV_PCM24);
        float out[2 * 1000];
        CHECK(wav_read(r, 1000, 1000, out) == 1000);
        int ok = 1;
        for (int i = 0; i < 1000; i++) {
            float want_r = i == 500 ? 1.0f : (i == 501 ? -1.0f : block[2 * i + 1]);                   /* clipped, not wrapped */
            if (!near_f(out[2 * i], block[2 * i], 2e-7f) || !near_f(out[2 * i + 1], want_r, 2e-7f)) ok = 0;
        }
        CHECK(ok);
        wav_prefetch(r, 0, 2000);
        wav_prefetch(r, -50, 99999);
        wav_close(r);
    }
    /* a take that never had its header finished (the program died) still reads: the sizes are zero and the data runs to the end */
    WavWriter *crash = wavw_open(path, 1, 44100, &err);
    CHECK(crash && wavw_write(crash, block, 700));
    fflush(NULL);
    Wav *half = crash ? wav_open(path, &err) : NULL;                                                       /* (before wavw_close: the header still says zero) */
    CHECK(half != NULL && wav_frames(half) == 700);
    wav_close(half);
    CHECK(wavw_close(crash) == 1);
    r = wav_open(path, &err);
    CHECK(r && wav_frames(r) == 700 && wav_channels(r) == 1);
    wav_close(r);
    WavWriter *empty = wavw_open(path, 1, 44100, &err);                                                    /* no frames at all: a valid, empty file */
    CHECK(empty && wavw_close(empty) == 1 && wavw_close(NULL) == 0);
    r = wav_open(path, &err);
    CHECK(r && wav_frames(r) == 0);
    wav_close(r);
    unlink(path);
}

static void test_peaks(void) {
    /* a mono file: 1000 frames of silence, a spike of +0.9 at 300, -0.7 at 650, then a quiet tone */
    float s[2000];
    for (int i = 0; i < 2000; i++) s[i] = 0.0f;
    s[300] = 0.9f; s[650] = -0.7f;
    for (int i = 1000; i < 2000; i++) s[i] = 0.1f * sinf((float)i);
    size_t size;
    uint8_t *b = make_wav(&size, 3, 32, 1, 44100, 2000, s, 0, 0, 0xFFFFFFFEu);
    Wav *w = wav_open_memory(b, size, NULL);
    Peaks *p = peaks_build(w, 100);
    CHECK(p != NULL && peaks_block(p) == 128 && peaks_frames(p) == 2000);                                 /* rounded up to a power of two */
    float lo[20], hi[20];
    peaks_columns(p, NULL, 0, 1000, 2, lo, hi);                                                          /* two columns of 1000 frames */
    CHECK(near_f(hi[0], 0.9f, 1e-6f) && near_f(lo[0], -0.7f, 1e-6f) && hi[1] <= 0.1f + 1e-6f && lo[1] >= -0.1f - 1e-6f && hi[1] > 0.05f);
    peaks_columns(p, NULL, 0, 128, 16, lo, hi);                                                          /* one column a block: the spike is in the third (256-383) and the fifth-sixth */
    CHECK(near_f(hi[2], 0.9f, 1e-6f) && near_f(lo[5], -0.7f, 1e-6f) && hi[0] == 0.0f && lo[0] == 0.0f);
    peaks_columns(p, w, 295, 2, 10, lo, hi);                                                             /* zoomed in past the blocks: the samples themselves */
    CHECK(near_f(hi[2], 0.9f, 1e-6f) && hi[0] == 0.0f && hi[1] == 0.0f && hi[3] == 0.0f);                /* columns of 2 frames from 295: 295-296, 297-298, 299-300 */
    peaks_columns(p, w, 1990, 4, 5, lo, hi);                                                             /* the end of the file: past it is silence */
    CHECK(hi[4] == 0.0f && lo[4] == 0.0f && (hi[0] != 0.0f || lo[0] != 0.0f));
    peaks_columns(p, w, -500, 100, 6, lo, hi);                                                           /* before the start too */
    CHECK(hi[0] == 0.0f && lo[0] == 0.0f && hi[4] == 0.0f);
    peaks_columns(p, NULL, 2000, 10, 2, lo, hi);
    CHECK(hi[0] == 0.0f && lo[1] == 0.0f);
    peaks_free(p);
    peaks_free(NULL);
    wav_close(w);
    free(b);

    /* stereo: the channels are merged, and an empty file has no peaks */
    float st[8] = {0.5f, -0.2f, 0.1f, -0.9f, 0.0f, 0.0f, 0.3f, 0.3f};
    b = make_wav(&size, 3, 32, 2, 44100, 4, st, 0, 0, 0xFFFFFFFEu);
    w = wav_open_memory(b, size, NULL);
    p = peaks_build(w, 16);
    peaks_columns(p, NULL, 0, 16, 1, lo, hi);
    CHECK(near_f(hi[0], 0.5f, 1e-6f) && near_f(lo[0], -0.9f, 1e-6f));
    peaks_free(p);
    wav_close(w);
    free(b);
    b = make_wav(&size, 3, 32, 1, 44100, 0, s, 0, 0, 0xFFFFFFFEu);
    w = wav_open_memory(b, size, NULL);
    p = peaks_build(w, 16);
    CHECK(p && peaks_frames(p) == 0);
    peaks_columns(p, w, 0, 10, 1, lo, hi);
    CHECK(hi[0] == 0.0f);
    peaks_free(p);
    wav_close(w);
    free(b);
}

int main(void) {
    test_formats();
    test_reading_edges();
    test_rejects();
    test_fuzz();
    test_writer();
    test_peaks();
    return finish();
}
