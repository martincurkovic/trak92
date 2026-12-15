#include "peaks.h"

#include <math.h>
#include <stdlib.h>

struct Peaks {
    int64_t frames;
    int block;
    int64_t n;
    float *lo, *hi;
};

static int round_block(int b) {
    int n = 16;
    while (n < b && n < 65536) n *= 2;
    return n;
}

Peaks *peaks_build(const Wav *w, int block) {
    Peaks *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->frames = wav_frames(w);
    p->block = round_block(block);
    p->n = (p->frames + p->block - 1) / p->block;
    p->lo = malloc((size_t)(p->n ? p->n : 1) * sizeof *p->lo);
    p->hi = malloc((size_t)(p->n ? p->n : 1) * sizeof *p->hi);
    if (!p->lo || !p->hi) { peaks_free(p); return NULL; }
    int c = wav_channels(w);
    float chunk[4096];
    int per = 4096 / c;
    for (int64_t b = 0; b < p->n; b++) {
        float lo = 1.0f, hi = -1.0f;
        int64_t first = b * p->block, last = first + p->block < p->frames ? first + p->block : p->frames;
        for (int64_t f = first; f < last;) {
            int n = (int)(last - f < per ? last - f : per);
            wav_read(w, f, n, chunk);
            for (int i = 0; i < n * c; i++) { if (chunk[i] < lo) lo = chunk[i]; if (chunk[i] > hi) hi = chunk[i]; }
            f += n;
        }
        p->lo[b] = lo > hi ? 0.0f : lo;
        p->hi[b] = lo > hi ? 0.0f : hi;
    }
    return p;
}

void peaks_free(Peaks *p) {
    if (!p) return;
    free(p->lo);
    free(p->hi);
    free(p);
}

int64_t peaks_frames(const Peaks *p) { return p->frames; }
int peaks_block(const Peaks *p) { return p->block; }

void peaks_columns(const Peaks *p, const Wav *w, int64_t start, double fpc, int ncols, float *min, float *max) {
    int c = w ? wav_channels(w) : 1;
    for (int col = 0; col < ncols; col++) {
        double a = (double)start + col * fpc, b = a + fpc;
        int64_t first = (int64_t)floor(a), last = (int64_t)ceil(b);
        if (last <= first) last = first + 1;
        float lo = 1.0f, hi = -1.0f;
        if (last <= 0 || first >= p->frames) { min[col] = max[col] = 0.0f; continue; }
        if (first < 0) first = 0;
        if (last > p->frames) last = p->frames;
        if (w && fpc < p->block) {                                  /* zoomed in past the blocks: the samples themselves */
            float chunk[2048];
            int per = 2048 / c;
            for (int64_t f = first; f < last;) {
                int n = (int)(last - f < per ? last - f : per);
                wav_read(w, f, n, chunk);
                for (int i = 0; i < n * c; i++) { if (chunk[i] < lo) lo = chunk[i]; if (chunk[i] > hi) hi = chunk[i]; }
                f += n;
            }
        } else {
            for (int64_t blk = first / p->block; blk <= (last - 1) / p->block && blk < p->n; blk++) {
                if (p->lo[blk] < lo) lo = p->lo[blk];
                if (p->hi[blk] > hi) hi = p->hi[blk];
            }
        }
        min[col] = lo > hi ? 0.0f : lo;
        max[col] = lo > hi ? 0.0f : hi;
    }
}
