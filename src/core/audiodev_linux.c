#include "audiodev.h"

#include <alsa/asoundlib.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include "atomic_compat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "scheduler.h"                                   /* clock_now */

/* The audio device on Linux: ALSA PCM. A thread of ours renders the engine a period at a time and writes it to the playback PCM, which blocks until the card has room, so the card's clock paces it;
 * the engine is told when each period will be heard (the time now plus what is still queued). Recording is a second thread reading the capture PCM into a ring that the render thread takes a period
 * from, so the input may be on another card than the output: each has its own clock, and when the two drift apart the ring is trimmed (a small glitch) rather than allowed to grow. A device named
 * "null" is ALSA's null plug-in, which takes everything at once, so there the render thread paces itself on the clock (and does the same for any device it finds is not blocking): it is what the tests (and a machine with no card) use.
 * Written to the same interface as audiodev_macos.c (audiodev.h). */

#define PERIODS 3                                        /* periods in the playback buffer */

struct AudioDev {
    snd_pcm_t *play, *cap;
    AudioEngine *engine;
    char name[AUDIODEV_NAME], in_name[AUDIODEV_NAME];
    int rate, frames, buffer, latency, in_latency;
    int in_channels;                                     /* 0: no input side */
    int out_channels;                                    /* the playback buffer's channels: all a card has (up to AUDIO_OUTPUTS), or 2 */
    int play_fmt, cap_fmt, cap_hw_channels;
    float *in_buf;                                       /* what the render thread takes from the ring for one period */
    float *ring;                                         /* what the capture thread read: interleaved floats, a frame counted in `in_channels` */
    long ring_cap;                                       /* frames it holds */
    atomic_long ring_w, ring_r;                          /* frames written / read since the start */
    pthread_t render_thread, cap_thread;
    int render_started, cap_started;
    atomic_int running;
    int paced;                                           /* "null": nothing blocks, so the loop keeps time itself */
    int as_asked, input_as_asked;
    atomic_ulong callbacks;
};

/* -- finding devices ---------------------------------------------------------------------------------------------------------- */

static int starts_with(const char *s, const char *p) { return strncmp(s, p, strlen(p)) == 0; }

/* The PCMs worth offering: the sound server's and the system's defaults and the cards' own (plain ones, not the many plug-in routings ALSA also lists). */
static int offered(const char *name) {
    return strcmp(name, "default") == 0 || strcmp(name, "pipewire") == 0 || strcmp(name, "pulse") == 0 || starts_with(name, "sysdefault:") || starts_with(name, "plughw:");
}

/* The names of the PCMs for output (want_input 0) or input (1), in ALSA's order. Up to `max`; returns how many there are. */
static int pcm_names(int want_input, char names[][AUDIODEV_NAME], int max) {
    void **hints = NULL;
    if (snd_device_name_hint(-1, "pcm", &hints) < 0 || !hints) return 0;
    int n = 0;
    for (void **h = hints; *h; h++) {
        char *name = snd_device_name_get_hint(*h, "NAME"), *ioid = snd_device_name_get_hint(*h, "IOID");
        int fits = name && offered(name) && (!ioid || strcmp(ioid, want_input ? "Input" : "Output") == 0);
        if (fits) {                                                                    /* only the ones that open: "pulse" is a plug-in that is always installed, a sound server is not always running */
            snd_pcm_t *probe;
            if (snd_pcm_open(&probe, name, want_input ? SND_PCM_STREAM_CAPTURE : SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK) == 0) snd_pcm_close(probe);
            else fits = 0;
        }
        if (fits) {
            int dup = 0;
            for (int i = 0; i < n && i < max; i++) if (strcmp(names[i], name) == 0) dup = 1;
            if (!dup) {
                if (n < max) snprintf(names[n], AUDIODEV_NAME, "%s", name);
                n++;
            }
        }
        free(name);
        free(ioid);
    }
    snd_device_name_free_hint(hints);
    return n;
}

#define LIST_MAX 64
int audiodev_output_count(void) { char names[LIST_MAX][AUDIODEV_NAME]; int n = pcm_names(0, names, LIST_MAX); return n > LIST_MAX ? LIST_MAX : n; }
int audiodev_input_count(void) { char names[LIST_MAX][AUDIODEV_NAME]; int n = pcm_names(1, names, LIST_MAX); return n > LIST_MAX ? LIST_MAX : n; }

static int name_at(int want_input, int index, char *out, int size) {
    char names[LIST_MAX][AUDIODEV_NAME];
    int n = pcm_names(want_input, names, LIST_MAX);
    if (size > 0) out[0] = 0;
    if (index < 0 || index >= n || index >= LIST_MAX || size <= 0) return 0;
    snprintf(out, (size_t)size, "%s", names[index]);
    return 1;
}
int audiodev_output_name(int index, char *out, int size) { return name_at(0, index, out, size); }
int audiodev_input_name(int index, char *out, int size) { return name_at(1, index, out, size); }

/* -- opening a PCM ------------------------------------------------------------------------------------------------------------ */

static int power_of_two(int frames) {
    if (frames <= 0) return 256;
    if (frames < AUDIODEV_FRAMES_MIN) frames = AUDIODEV_FRAMES_MIN;
    if (frames > AUDIODEV_FRAMES_MAX) frames = AUDIODEV_FRAMES_MAX;
    int p = AUDIODEV_FRAMES_MIN;
    while (p * 2 <= frames) p *= 2;
    return p;
}

enum { FMT_FLOAT, FMT_S32, FMT_S16 };

/* Open `name` for playback or capture with interleaved samples (float if it takes them, else 32 or 16 bits), `channels` of them (0: as many as it has, up to `cap`), near `*rate` and with periods
 * near `period` frames. What it gave is put back in the arguments. 0 on success. */
static int open_pcm(snd_pcm_t **out, const char *name, snd_pcm_stream_t stream, int *channels, int cap, unsigned *rate, snd_pcm_uframes_t *period, snd_pcm_uframes_t *buffer, int *fmt) {
    snd_pcm_t *pcm;
    int r = snd_pcm_open(&pcm, name, stream, 0);
    if (r < 0) return r;
    snd_pcm_hw_params_t *hw;
    snd_pcm_hw_params_alloca(&hw);
    if ((r = snd_pcm_hw_params_any(pcm, hw)) < 0 || (r = snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED)) < 0) goto fail;
    static const snd_pcm_format_t formats[] = {SND_PCM_FORMAT_FLOAT_LE, SND_PCM_FORMAT_S32_LE, SND_PCM_FORMAT_S16_LE};
    r = -EINVAL;
    for (int i = 0; i < 3 && r < 0; i++) if ((r = snd_pcm_hw_params_set_format(pcm, hw, formats[i])) >= 0) *fmt = i;
    if (r < 0) goto fail;
    unsigned ch = (unsigned)*channels;
    if (ch == 0) {
        unsigned most = 0;
        snd_pcm_hw_params_get_channels_max(hw, &most);
        ch = most > (unsigned)cap ? (unsigned)cap : most;
        if (ch == 0) { r = -EINVAL; goto fail; }
    }
    if ((r = snd_pcm_hw_params_set_channels(pcm, hw, ch)) < 0) goto fail;
    if ((r = snd_pcm_hw_params_set_rate_near(pcm, hw, rate, 0)) < 0) goto fail;
    if ((r = snd_pcm_hw_params_set_period_size_near(pcm, hw, period, 0)) < 0) goto fail;
    unsigned periods = PERIODS;
    snd_pcm_hw_params_set_periods_near(pcm, hw, &periods, 0);
    if ((r = snd_pcm_hw_params(pcm, hw)) < 0) goto fail;
    snd_pcm_hw_params_get_period_size(hw, period, 0);
    snd_pcm_hw_params_get_buffer_size(hw, buffer);
    snd_pcm_hw_params_get_rate(hw, rate, 0);
    *channels = (int)ch;
    *out = pcm;
    return 0;
fail:
    snd_pcm_close(pcm);
    return r;
}

/* -- samples in and out ------------------------------------------------------------------------------------------------------- */

static float clip1(float x) { return x > 1.0f ? 1.0f : x < -1.0f ? -1.0f : x; }

static void to_device(const float *src, void *dst, int samples, int fmt) {
    if (fmt == FMT_FLOAT) { memcpy(dst, src, (size_t)samples * sizeof(float)); return; }
    if (fmt == FMT_S32) { int32_t *o = dst; for (int i = 0; i < samples; i++) o[i] = (int32_t)lrintf(clip1(src[i]) * 2147483520.0f); return; }
    int16_t *o = dst;
    for (int i = 0; i < samples; i++) o[i] = (int16_t)lrintf(clip1(src[i]) * 32767.0f);
}

static void from_device(const void *src, float *dst, int samples, int fmt) {
    if (fmt == FMT_FLOAT) { memcpy(dst, src, (size_t)samples * sizeof(float)); return; }
    if (fmt == FMT_S32) { const int32_t *s = src; for (int i = 0; i < samples; i++) dst[i] = (float)s[i] / 2147483648.0f; return; }
    const int16_t *s = src;
    for (int i = 0; i < samples; i++) dst[i] = (float)s[i] / 32768.0f;
}

static size_t sample_bytes(int fmt) { return fmt == FMT_S16 ? 2 : 4; }

/* -- the two threads ---------------------------------------------------------------------------------------------------------- */

static void realtime(void) {                              /* as high a priority as we are allowed (an ordinary user usually has none, and the card's own buffer carries it) */
    struct sched_param sp = {.sched_priority = 20};
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
}

static void *capture_loop(void *arg) {
    AudioDev *d = arg;
    realtime();
    int ch = d->in_channels, n = d->frames;
    float *tmp = malloc((size_t)n * (size_t)d->cap_hw_channels * sizeof *tmp);
    void *raw = malloc((size_t)n * (size_t)d->cap_hw_channels * sample_bytes(d->cap_fmt));
    if (!tmp || !raw) { free(tmp); free(raw); return NULL; }
    while (atomic_load(&d->running)) {
        snd_pcm_sframes_t got = snd_pcm_readi(d->cap, raw, (snd_pcm_uframes_t)n);
        if (got < 0) {
            if (snd_pcm_recover(d->cap, (int)got, 1) < 0) { struct timespec ts = {0, 5 * 1000 * 1000}; nanosleep(&ts, NULL); }
            continue;
        }
        from_device(raw, tmp, (int)got * d->cap_hw_channels, d->cap_fmt);
        long w = atomic_load(&d->ring_w);
        for (long f = 0; f < got; f++) {
            float *dst = &d->ring[((w + f) % d->ring_cap) * ch];
            memcpy(dst, &tmp[f * d->cap_hw_channels], (size_t)ch * sizeof *dst);
        }
        atomic_store(&d->ring_w, w + got);
    }
    free(tmp);
    free(raw);
    return NULL;
}

static void sleep_until(double t) {                       /* clock_now()'s clock is CLOCK_MONOTONIC */
    struct timespec ts = {(time_t)t, (long)((t - floor(t)) * 1e9)};
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL);
}

static void *render_loop(void *arg) {
    AudioDev *d = arg;
    realtime();
    int n = d->frames;
    int oc = d->out_channels;
    float *out = calloc((size_t)n * (size_t)oc, sizeof *out);
    void *raw = calloc((size_t)n * (size_t)oc, sample_bytes(d->play_fmt));
    double next = clock_now(), began = next;
    long done = 0;
    if (!out || !raw) { free(out); free(raw); return NULL; }
    while (atomic_load(&d->running)) {
        const float *in = NULL;
        if (d->in_channels > 0) {                                                  /* a period of what was recorded, if the capture thread has it */
            long w = atomic_load(&d->ring_w), r = atomic_load(&d->ring_r), have = w - r;
            if (have > 3L * n) { r += have - n; have = n; }                         /* the two clocks have drifted apart: skip the surplus */
            if (have >= n) {
                for (long f = 0; f < n; f++) memcpy(&d->in_buf[f * d->in_channels], &d->ring[((r + f) % d->ring_cap) * d->in_channels], (size_t)d->in_channels * sizeof *d->in_buf);
                in = d->in_buf;
                r += n;
            }
            atomic_store(&d->ring_r, r);
        }
        double when = clock_now();
        snd_pcm_sframes_t avail = snd_pcm_avail_update(d->play);
        long queued = avail >= 0 && avail <= d->buffer ? d->buffer - avail : 0;       /* what is still to play before this period does */
        when += (double)queued / (double)d->rate;
        audio_engine_render_out(d->engine, out, oc, in, in ? d->in_channels : 0, n, when);
        to_device(out, raw, n * oc, d->play_fmt);
        atomic_fetch_add(&d->callbacks, 1);
        if (d->paced) {
            next += (double)n / (double)d->rate;
            sleep_until(next);
        }
        if (!d->paced && ++done == 16 && clock_now() - began < 0.4 * (double)(16L * n) / (double)d->rate) {       /* a device that takes sixteen periods in under 40% of their time is not blocking on a clock (a null device, or a plug-in that does not): keep time ourselves */
            d->paced = 1;
            next = clock_now();
        }
        const uint8_t *p = raw;
        int left = n;
        while (left > 0 && atomic_load(&d->running)) {
            snd_pcm_sframes_t put = snd_pcm_writei(d->play, p, (snd_pcm_uframes_t)left);
            if (put < 0) {
                if (snd_pcm_recover(d->play, (int)put, 1) < 0) { struct timespec ts = {0, 2 * 1000 * 1000}; nanosleep(&ts, NULL); }
                continue;
            }
            p += (size_t)put * (size_t)oc * sample_bytes(d->play_fmt);
            left -= (int)put;
        }
    }
    snd_pcm_drop(d->play);
    free(out);
    free(raw);
    return NULL;
}

/* -- opening the device ------------------------------------------------------------------------------------------------------- */

static void shut(AudioDev *d) {
    if (d->render_started || d->cap_started) atomic_store(&d->running, 0);
    if (d->cap_started) { pthread_join(d->cap_thread, NULL); d->cap_started = 0; }
    if (d->render_started) { pthread_join(d->render_thread, NULL); d->render_started = 0; }
    if (d->play) { snd_pcm_close(d->play); d->play = NULL; }
    if (d->cap) { snd_pcm_close(d->cap); d->cap = NULL; }
    free(d->ring); d->ring = NULL;
    free(d->in_buf); d->in_buf = NULL;
    d->in_channels = 0;
}

/* The capture side: `name` for input. 1 if it opened (and the ring and the buffer are made). */
static int open_capture(AudioDev *d, const char *name, int frames) {
    int ch = 0, fmt = 0;
    unsigned rate = (unsigned)d->rate;
    snd_pcm_uframes_t period = (snd_pcm_uframes_t)frames, buffer = 0;
    if (open_pcm(&d->cap, name, SND_PCM_STREAM_CAPTURE, &ch, AUDIO_INPUTS, &rate, &period, &buffer, &fmt) < 0) { d->cap = NULL; return 0; }
    if ((int)rate != d->rate) { snd_pcm_close(d->cap); d->cap = NULL; return 0; }            /* (the engine runs at one rate: an input at another is not joined) */
    d->cap_hw_channels = ch;
    d->cap_fmt = fmt;
    d->in_channels = ch;
    d->ring_cap = 8L * (long)d->frames > 16384 ? 8L * (long)d->frames : 16384;
    d->ring = calloc((size_t)d->ring_cap * (size_t)ch, sizeof *d->ring);
    d->in_buf = calloc((size_t)d->frames * (size_t)ch, sizeof *d->in_buf);
    if (!d->ring || !d->in_buf) { free(d->ring); free(d->in_buf); d->ring = d->in_buf = NULL; snd_pcm_close(d->cap); d->cap = NULL; d->in_channels = 0; return 0; }
    snprintf(d->in_name, sizeof d->in_name, "%s", name);
    d->in_latency = d->frames + (int)buffer / PERIODS + d->frames;                           /* the capture period, the ring's block, and the card's own period */
    return 1;
}

static int own_inputs_wanted(const char *output) {          /* the output's own inputs: only on a card of its own, not through the sound server (that would open the microphone on every start) */
    return starts_with(output, "sysdefault:") || starts_with(output, "plughw:");
}

static int start(AudioDev *d, const char *output, const char *input, int frames) {
    int fmt = 0, ch = own_inputs_wanted(output) ? 0 : 2;                                   /* a card of its own: all its channels (the audio tracks are routed among them); through a sound server: two */
    unsigned rate = 48000;
    snd_pcm_uframes_t period = (snd_pcm_uframes_t)frames, buffer = 0;
    int r = open_pcm(&d->play, output, SND_PCM_STREAM_PLAYBACK, &ch, AUDIO_OUTPUTS, &rate, &period, &buffer, &fmt);
    if (r < 0 && ch != 2) { ch = 2; r = open_pcm(&d->play, output, SND_PCM_STREAM_PLAYBACK, &ch, AUDIO_OUTPUTS, &rate, &period, &buffer, &fmt); }       /* (a card that will not give all its channels gives two) */
    if (r < 0) { d->play = NULL; return 0; }
    if (ch < 2) { snd_pcm_close(d->play); d->play = NULL; return 0; }
    d->out_channels = ch;
    d->play_fmt = fmt;
    d->rate = (int)rate;
    d->frames = (int)period;
    d->buffer = (int)buffer;
    d->latency = d->buffer;                                                                  /* queued in the card before what is rendered now is heard */
    d->paced = strcmp(output, "null") == 0;
    d->engine = audio_engine_new(d->rate);
    if (!d->engine) { shut(d); return 0; }
    d->in_name[0] = 0;
    d->input_as_asked = 1;
    if (input && input[0]) { if (!open_capture(d, input, d->frames)) d->input_as_asked = 0; }
    else if (own_inputs_wanted(output)) open_capture(d, output, d->frames);
    audio_engine_set_inputs(d->engine, d->in_channels);
    audio_engine_set_outputs(d->engine, d->out_channels);
    atomic_store(&d->running, 1);
    if (d->in_channels > 0) {
        if (pthread_create(&d->cap_thread, NULL, capture_loop, d) != 0) { atomic_store(&d->running, 0); shut(d); audio_engine_free(d->engine); d->engine = NULL; return 0; }
        d->cap_started = 1;
    }
    if (pthread_create(&d->render_thread, NULL, render_loop, d) != 0) { atomic_store(&d->running, 0); shut(d); audio_engine_free(d->engine); d->engine = NULL; return 0; }
    d->render_started = 1;
    return 1;
}

AudioDev *audiodev_open(const char *output, const char *input, int frames) {
    AudioDev *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    atomic_init(&d->callbacks, 0);
    atomic_init(&d->running, 0);
    atomic_init(&d->ring_w, 0);
    atomic_init(&d->ring_r, 0);
    frames = power_of_two(frames);
    int named = output && output[0];
    const char *want = named ? output : "default";
    int ok = start(d, want, input, frames);
    if (!ok && named) { want = "default"; ok = start(d, want, input, frames); }
    if (!ok) { free(d); return NULL; }
    d->as_asked = !named || strcmp(want, output) == 0;
    snprintf(d->name, sizeof d->name, "%s", want);
    return d;
}

void audiodev_close(AudioDev *d) {
    if (!d) return;
    shut(d);
    audio_engine_free(d->engine);
    free(d);
}

AudioEngine *audiodev_engine(AudioDev *d) { return d->engine; }
const char *audiodev_name(const AudioDev *d) { return d->name; }
int audiodev_as_asked(const AudioDev *d) { return d->as_asked; }
int audiodev_input_as_asked(const AudioDev *d) { return d->input_as_asked; }
const char *audiodev_input_name_in_use(const AudioDev *d) { return d->in_name; }
int audiodev_rate(const AudioDev *d) { return d->rate; }
int audiodev_output_channels(const AudioDev *d) { return d->out_channels; }
int audiodev_input_channels(const AudioDev *d) { return d->in_channels; }
int audiodev_input_latency_frames(const AudioDev *d) { return d->in_latency; }
int audiodev_frames(const AudioDev *d) { return d->frames; }
int audiodev_latency_frames(const AudioDev *d) { return d->latency; }
unsigned long audiodev_callbacks(const AudioDev *d) { return atomic_load(&((AudioDev *)d)->callbacks); }
