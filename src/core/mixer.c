#include "mixer.h"

#include <math.h>
#include <string.h>

#include "autocurve.h"
#include "duck.h"                                      /* duck_envelope: the shape of a dip */

#define CHUNK 256

PanMatrix pan_matrix(int channels, float gain, float pan) {
    PanMatrix m = {0, 0, 0, 0};
    if (pan < -1.0f) pan = -1.0f;
    if (pan > 1.0f) pan = 1.0f;
    if (channels == 1) {
        double angle = (pan + 1.0) * M_PI / 4.0;
        m.ll = gain * (float)cos(angle);
        m.rl = gain * (float)sin(angle);
    } else {
        m.ll = gain * (pan <= 0 ? 1.0f : (float)cos(pan * M_PI / 2.0));
        m.rr = gain * (pan >= 0 ? 1.0f : (float)cos(-pan * M_PI / 2.0));
    }
    return m;
}

static void add_matrix(float *out, const float *src, int src_channels, int n, PanMatrix m, const float *envelope) {
    for (int i = 0; i < n; i++) {
        float s0 = src[i * src_channels], s1 = src_channels > 1 ? src[i * src_channels + 1] : 0.0f, e = envelope ? envelope[i] : 1.0f;
        out[i * 2] += e * (m.ll * s0 + m.lr * s1);
        out[i * 2 + 1] += e * (m.rl * s0 + m.rr * s1);
    }
}

/* How loud a fade is x of the way through it (0 to 1): a straight line, the quarter of a sine that keeps two overlapping regions' power constant when one fades in as
 * the other fades out, a quick rise that eases (fast), a slow start that quickens (slow), or smooth at both ends (S-curve). */
float mix_fade_shape(int curve, float x) {
    if (x <= 0.0f) return 0.0f;
    if (x >= 1.0f) return 1.0f;
    switch (curve) {
    case 1: return sinf(x * (float)M_PI * 0.5f);
    case 2: return 1.0f - (1.0f - x) * (1.0f - x);
    case 3: return x * x;
    case 4: return 0.5f - 0.5f * cosf(x * (float)M_PI);
    default: return x;
    }
}

/* One region over the engine frames [from, to) (already inside the region), into out, which starts at engine frame `base`. */
static void mix_region(const MixRegion *r, const PanMatrix *m, int rate, int64_t base, int64_t from, int64_t to, float *out) {
    int c = wav_channels(r->wav);
    int64_t file_frames = wav_frames(r->wav) - r->offset;
    if (file_frames <= 0) return;
    int64_t content = r->loop ? (r->content > 0 && r->content <= file_frames ? r->content : file_frames) : file_frames;
    double ratio = (double)wav_rate(r->wav) / (double)rate;
    float src[CHUNK * 2], env[CHUNK];
    for (int64_t f = from; f < to;) {
        int n = (int)(to - f < CHUNK ? to - f : CHUNK);
        int fading = r->fade > 0 || r->fade_in > 0 || r->fade_out > 0;
        if (fading)
            for (int i = 0; i < n; i++) {
                int64_t k = f + i - r->start;
                float e = 1.0f;
                if (r->fade > 0) {
                    float in = (float)(k + 1) / (float)r->fade, outv = (float)(r->length - k) / (float)r->fade;
                    if (in < e) e = in;
                    if (outv < e) e = outv;
                }
                if (r->fade_in > 0 && k < r->fade_in) e *= mix_fade_shape(r->curve_in, ((float)k + 0.5f) / (float)r->fade_in);
                if (r->fade_out > 0 && r->length - k <= r->fade_out) e *= mix_fade_shape(r->curve_out, ((float)(r->length - k) - 0.5f) / (float)r->fade_out);
                env[i] = e;
            }
        if (ratio == 1.0) {
            int64_t p = f - r->start;
            if (r->loop) p %= content;
            int done = 0;
            while (done < n) {                                               /* split where the loop wraps */
                int m_frames = (int)(r->loop && content - p < n - done ? content - p : n - done);
                wav_read(r->wav, r->offset + p, m_frames, src + done * c);
                done += m_frames;
                p = r->loop ? (p + m_frames) % content : p + m_frames;
            }
        } else {
            for (int i = 0; i < n; i++) {
                double pos = (double)(f + i - r->start) * ratio;
                if (r->loop) pos = fmod(pos, (double)content);
                int64_t i0 = (int64_t)floor(pos), i1 = i0 + 1;
                float frac = (float)(pos - (double)i0), a[2], b[2];
                if (r->loop && i1 >= content) i1 = 0;
                wav_read(r->wav, r->offset + i0, 1, a);
                wav_read(r->wav, r->offset + i1, 1, b);
                for (int k = 0; k < c; k++) src[i * c + k] = a[k] + (b[k] - a[k]) * frac;
            }
        }
        add_matrix(out + (f - base) * 2, src, c, n, *m, fading ? env : NULL);
        f += n;
    }
}

#define METER_BLOCK 512
#define AUTO_SLICE 32

static double lane_at(const MixLane *lane, double frame) {                      /* straight between the points, held outside them */
    const MixAutoPoint *p = lane->points;
    int n = lane->n;
    if (frame <= (double)p[0].frame) return p[0].value;
    if (frame >= (double)p[n - 1].frame) return p[n - 1].value;
    int lo = 0, hi = n - 1;
    while (hi - lo > 1) { int mid = (lo + hi) / 2; if ((double)p[mid].frame <= frame) lo = mid; else hi = mid; }
    if (lane->smooth)
        return autocurve_at((double)p[lo].frame, p[lo].value, (double)p[hi].frame, p[hi].value, lo > 0 ? (double)p[lo - 1].frame : 0.0, lo > 0 ? p[lo - 1].value : 0.0, lo > 0,
                            hi + 1 < n ? (double)p[hi + 1].frame : 0.0, hi + 1 < n ? p[hi + 1].value : 0.0, hi + 1 < n, frame);
    double span = (double)(p[hi].frame - p[lo].frame);
    return p[lo].value + (p[hi].value - p[lo].value) * ((frame - (double)p[lo].frame) / span);
}

static double duck_level_at(const MixDuck *d, double frame) {                  /* 1 free, falling to 1 - amount where a dip is deepest */
    int lo = 0, hi = d->n;                                                      /* the first trigger after the frame */
    while (lo < hi) { int mid = (lo + hi) / 2; if ((double)d->start[mid] <= frame) lo = mid + 1; else hi = mid; }
    double deepest = 0.0;
    for (int i = lo - 1; i >= 0 && frame - (double)d->start[i] < (double)d->longest; i--) {
        double x = (frame - (double)d->start[i]) / (double)d->len[i];
        if (x >= 1.0) continue;
        double e = duck_envelope(d->shape, x);
        if (e > deepest) deepest = e;
    }
    return 1.0 - (double)d->amount * deepest;
}

static float tenths_to_gain(double tenths) { return tenths <= -600.0 ? 0.0f : (float)pow(10.0, tenths / 200.0); }

void mix_tracks_peaks(const MixTrack *tracks, int ntracks, int rate, int64_t at, int frames, float *out, float *peaks) {
    mix_tracks_auto(tracks, NULL, ntracks, rate, at, frames, out, peaks);
}

void mix_tracks_auto(const MixTrack *tracks, const MixAuto *autos, int ntracks, int rate, int64_t at, int frames, float *out, float *peaks) {
    mix_tracks_route(tracks, autos, NULL, ntracks, rate, at, frames, out, 2, peaks);
}

void mix_tracks_route(const MixTrack *tracks, const MixAuto *autos, const MixRoute *routes, int ntracks, int rate, int64_t at, int frames, float *out, int out_channels, float *peaks) {
    float own[METER_BLOCK * 2];
    if (out_channels < 2) out_channels = 2;
    for (int t = 0; t < ntracks; t++) {
        const MixTrack *tr = &tracks[t];
        float pl = 0, pr = 0;
        int first = 0, single = 0;
        if (routes) {
            first = routes[t].first;
            single = routes[t].single;
            if (first < 0 || first + (single ? 1 : 2) > out_channels) { first = 0; single = 0; }
        }
        if (!tr->mute)
            for (int off = 0; off < frames; off += METER_BLOCK) {                    /* the track on its own, a block at a time, then added to the mix */
                int n = frames - off < METER_BLOCK ? frames - off : METER_BLOCK;
                int64_t base = at + off;
                memset(own, 0, (size_t)n * 2 * sizeof *own);
                int any = 0;
                for (int i = 0; i < tr->nregions; i++) {
                    const MixRegion *r = &tr->regions[i];
                    if (!r->wav || r->length <= 0) continue;
                    int64_t from = r->start > base ? r->start : base, to = r->start + r->length < base + n ? r->start + r->length : base + n;
                    if (to <= from) continue;
                    int c = wav_channels(r->wav);
                    const MixAuto *au = autos ? &autos[t] : NULL;
                    int moving = au && (au->volume.n > 0 || au->pan.n > 0 || au->duck.n > 0);
                    for (int64_t f0 = from, f1; f0 < to; f0 = f1) {                                                    /* (one slice for a track that is not automated) */
                        int64_t edge = (f0 / AUTO_SLICE + 1) * AUTO_SLICE;                                 /* (slices on a grid of the song's own frames, so that no block size changes them) */
                        f1 = moving && edge < to ? edge : to;
                        float gain = tr->gain, pan = tr->pan;
                        if (moving) {
                            double mid = (double)(f0 / AUTO_SLICE) * AUTO_SLICE + AUTO_SLICE * 0.5;                         /* the middle of the grid cell, whatever part of it this block has */
                            if (au->volume.n > 0) gain = tenths_to_gain(lane_at(&au->volume, mid));
                            if (au->pan.n > 0) pan = (float)(lane_at(&au->pan, mid) / 100.0);
                            if (au->duck.n > 0) gain *= (float)duck_level_at(&au->duck, mid);
                        }
                        if (tr->invert) gain = -gain;
                        if (single) pan = 0.0f;                                                                       /* one output: no pan */
                        PanMatrix m = pan_matrix(tr->mono ? 1 : c, gain * r->gain, pan);
                        if (tr->mono && c > 1) { m.lr = m.ll = m.ll * 0.5f; m.rr = m.rl = m.rl * 0.5f; }          /* the stereo file's two channels, averaged into the mono pan */
                        mix_region(r, &m, rate, base, f0, f1, own);
                    }
                    any = 1;
                }
                if (!any) continue;
                for (int i = 0; i < n; i++) {
                    float l = own[2 * i], r = own[2 * i + 1];
                    float *dst = &out[(size_t)(off + i) * (size_t)out_channels + (size_t)first];
                    if (single) dst[0] += (l + r) * 0.70710678f;                                                      /* (a centred mono track has l = r = 0.7071 of the signal: back to the signal) */
                    else { dst[0] += l; dst[1] += r; }
                    if (fabsf(l) > pl) pl = fabsf(l);
                    if (fabsf(r) > pr) pr = fabsf(r);
                }
            }
        if (peaks) { peaks[2 * t] = pl; peaks[2 * t + 1] = pr; }
    }
}

void mix_tracks(const MixTrack *tracks, int ntracks, int rate, int64_t at, int frames, float *out) {
    mix_tracks_peaks(tracks, ntracks, rate, at, frames, out, NULL);
}

void mix_monitor(const float *in, int channels, int frames, float gain, float pan, float *out) {
    PanMatrix m = pan_matrix(channels, gain, pan);
    add_matrix(out, in, channels, frames, m, NULL);
}
