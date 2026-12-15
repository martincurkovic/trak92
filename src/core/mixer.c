#include "mixer.h"

#include <math.h>
#include <string.h>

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
        int fading = r->fade > 0;
        if (fading)
            for (int i = 0; i < n; i++) {
                int64_t k = f + i - r->start;
                float e = 1.0f, in = (float)(k + 1) / (float)r->fade, outv = (float)(r->length - k) / (float)r->fade;
                if (in < e) e = in;
                if (outv < e) e = outv;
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

void mix_tracks(const MixTrack *tracks, int ntracks, int rate, int64_t at, int frames, float *out) {
    for (int t = 0; t < ntracks; t++) {
        const MixTrack *tr = &tracks[t];
        if (tr->mute) continue;
        for (int i = 0; i < tr->nregions; i++) {
            const MixRegion *r = &tr->regions[i];
            if (!r->wav || r->length <= 0) continue;
            int64_t from = r->start > at ? r->start : at, to = r->start + r->length < at + frames ? r->start + r->length : at + frames;
            if (to <= from) continue;
            int c = wav_channels(r->wav);
            PanMatrix m = pan_matrix(tr->mono ? 1 : c, tr->gain * r->gain, tr->pan);
            if (tr->mono && c > 1) { m.lr = m.ll = m.ll * 0.5f; m.rr = m.rl = m.rl * 0.5f; }          /* the stereo file's two channels, averaged into the mono pan */
            mix_region(r, &m, rate, at, from, to, out);
        }
    }
}

void mix_monitor(const float *in, int channels, int frames, float gain, float pan, float *out) {
    PanMatrix m = pan_matrix(channels, gain, pan);
    add_matrix(out, in, channels, frames, m, NULL);
}
