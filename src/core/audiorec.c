#include "audiorec.h"

#include <pthread.h>
#include "atomic_compat.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "wav.h"

struct AudioRec {
    WavWriter *wav;
    int channels, rate;
    float *ring;                       /* cap frames of `channels` floats */
    int64_t cap;
    _Atomic int64_t head, tail;        /* frames written into / read out of the ring, counting up for ever (the slot is count % cap) */
    _Atomic int64_t accepted, dropped;
    atomic_int stop;
    pthread_t thread;
    int started;
    int write_failed;
};

static void sleep_ms(int ms) {
    struct timespec ts = {0, ms * 1000000L};
    nanosleep(&ts, NULL);
}

/* The writer: take what is in the ring, put it in the file, until told to stop and the ring is empty. */
static void *writer_main(void *arg) {
    AudioRec *r = arg;
    enum { CHUNK = 4096 };
    float *chunk = malloc((size_t)CHUNK * (size_t)r->channels * sizeof *chunk);
    if (!chunk) { r->write_failed = 1; }
    for (;;) {
        int64_t head = atomic_load(&r->head), tail = atomic_load(&r->tail);
        int64_t avail = head - tail;
        if (avail <= 0) {
            if (atomic_load(&r->stop)) break;
            sleep_ms(2);
            continue;
        }
        if (!chunk) { atomic_store(&r->tail, head); continue; }                  /* (no memory for a chunk: nothing can be written, but the ring must not stay full) */
        int n = avail > CHUNK ? CHUNK : (int)avail;
        for (int i = 0; i < n; i++) {
            int64_t slot = (tail + i) % r->cap;
            memcpy(chunk + (size_t)i * (size_t)r->channels, r->ring + (size_t)slot * (size_t)r->channels, (size_t)r->channels * sizeof *chunk);
        }
        if (!wavw_write(r->wav, chunk, n)) r->write_failed = 1;
        atomic_store(&r->tail, tail + n);
    }
    free(chunk);
    return NULL;
}

AudioRec *audiorec_open(const char *path, int channels, int rate, double ring_seconds, const char **err) {
    if (channels < 1 || channels > 2 || rate < 8000) { if (err) *err = "an unsupported recording format"; return NULL; }
    AudioRec *r = calloc(1, sizeof *r);
    if (!r) { if (err) *err = "out of memory"; return NULL; }
    r->channels = channels;
    r->rate = rate;
    if (ring_seconds < 0.25) ring_seconds = 0.25;
    r->cap = (int64_t)(ring_seconds * rate);
    r->ring = malloc((size_t)r->cap * (size_t)channels * sizeof *r->ring);
    r->wav = r->ring ? wavw_open(path, channels, rate, err) : NULL;
    if (!r->ring || !r->wav) { if (!r->ring && err) *err = "out of memory"; if (r->wav) wavw_close(r->wav); free(r->ring); free(r); return NULL; }
    atomic_init(&r->head, 0); atomic_init(&r->tail, 0); atomic_init(&r->accepted, 0); atomic_init(&r->dropped, 0); atomic_init(&r->stop, 0);
    if (pthread_create(&r->thread, NULL, writer_main, r) != 0) {
        if (err) *err = "the writer thread could not be started";
        wavw_close(r->wav);
        free(r->ring);
        free(r);
        return NULL;
    }
    r->started = 1;
    return r;
}

static void push_frames(AudioRec *r, const float *in, int frames) {              /* in == NULL: silence */
    int64_t head = atomic_load_explicit(&r->head, memory_order_relaxed), tail = atomic_load_explicit(&r->tail, memory_order_acquire);
    int64_t room = r->cap - (head - tail);
    int n = frames <= room ? frames : (int)(room > 0 ? room : 0);
    for (int i = 0; i < n; i++) {
        int64_t slot = (head + i) % r->cap;
        float *dst = r->ring + (size_t)slot * (size_t)r->channels;
        if (in) memcpy(dst, in + (size_t)i * (size_t)r->channels, (size_t)r->channels * sizeof *dst);
        else for (int c = 0; c < r->channels; c++) dst[c] = 0.0f;
    }
    atomic_store_explicit(&r->head, head + n, memory_order_release);
    atomic_fetch_add(&r->accepted, frames);
    if (n < frames) atomic_fetch_add(&r->dropped, frames - n);
}

void audiorec_push(AudioRec *r, const float *interleaved, int frames) { if (r && frames > 0) push_frames(r, interleaved, frames); }
void audiorec_push_silence(AudioRec *r, int frames) { if (r && frames > 0) push_frames(r, NULL, frames); }
int64_t audiorec_frames(const AudioRec *r) { return atomic_load(&r->accepted); }
int64_t audiorec_dropped(const AudioRec *r) { return atomic_load(&r->dropped); }
int audiorec_channels(const AudioRec *r) { return r->channels; }
int audiorec_rate(const AudioRec *r) { return r->rate; }

int audiorec_close(AudioRec *r, int64_t *frames_written) {
    if (!r) return 0;
    atomic_store(&r->stop, 1);
    if (r->started) pthread_join(r->thread, NULL);
    int64_t written = wavw_frames(r->wav);
    int ok = wavw_close(r->wav) && !r->write_failed;
    if (frames_written) *frames_written = written;
    free(r->ring);
    free(r);
    return ok;
}
