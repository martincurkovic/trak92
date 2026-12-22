#include "audioengine.h"

#include <math.h>
#include <sched.h>
#include "atomic_compat.h"
#include <stdlib.h>
#include <string.h>

struct AudioEngine {
    int rate;
    _Atomic(AudioPlan *) plan;
    atomic_uint meter[AUDIO_METERS][2];    /* per song track, the peak since it was last read, in millionths (so that it can be kept with an atomic max) */
    struct {                               /* the recorders being fed */
        _Atomic(AudioRec *) rec;           /* NULL: the slot is free */
        atomic_int first, channels;
        atomic_llong from, to;             /* the song frames it takes: [from, to), to <= 0 for no end */
        atomic_llong start;                /* the song frame the first frame it was given was, -1 until it has been given one */
    } rec[AUDIO_REC_SLOTS];
    int rec_wrapped;                       /* (the callback's) the position has gone round a loop since the song began: the take is over */
    atomic_int inputs;                     /* the device's input channels */
    atomic_int outputs;                    /* ...and output channels (2 until it says) */
    atomic_uchar monitor_on[AUDIO_METERS]; /* per song track: its input is being sent to the output */
    atomic_uint in_peak[AUDIO_INPUTS];     /* per device input channel, as the meters */
    atomic_int busy;                       /* 1 while a callback is running (so a plan being replaced is not freed under it) */

    /* a request from the UI thread, in a seqlock: req_seq is odd while it is being written, and the callback takes the request only if it reads the same even
     * number before and after copying it (otherwise it waits for the next callback). Only the UI thread writes. */
    atomic_int req_seq;
    int applied_seq;                       /* (the callback's) the sequence number of the last request it took */
    int req_kind;                          /* 1 play, 2 stop */
    int64_t req_from, req_loop_start, req_loop_end;
    double req_time;
    int req_loop;

    /* the callback's own state */
    atomic_int playing;
    _Atomic int64_t cursor;
    int loop;
    int64_t loop_start, loop_end;
    double start_time;                     /* the instant the cursor's frame should sound (0: now) */
};

AudioEngine *audio_engine_new(int rate) {
    AudioEngine *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->rate = rate > 0 ? rate : 44100;
    atomic_init(&e->plan, NULL);
    atomic_init(&e->outputs, 2);
    return e;
}

int audio_engine_rate(const AudioEngine *e) { return e->rate; }

void audio_engine_set_plan(AudioEngine *e, AudioPlan *plan) {
    AudioPlan *old = atomic_exchange(&e->plan, plan);
    while (atomic_load(&e->busy)) sched_yield();       /* a callback that began before the swap may still hold the old plan: it is short */
    audioplan_free(old);
}

void audio_engine_free(AudioEngine *e) {
    if (!e) return;
    audio_engine_set_plan(e, NULL);
    free(e);
}

static void peak_max(atomic_uint *a, float v) {
    unsigned want = v >= 4000.0f ? 4000000000u : (unsigned)(v * 1e6f);
    unsigned have = atomic_load(a);
    while (want > have && !atomic_compare_exchange_weak(a, &have, want)) {}
}

int audio_engine_record_attach(AudioEngine *e, AudioRec *rec, int first_channel, int channels) {
    return audio_engine_record_attach_window(e, rec, first_channel, channels, 0, 0);
}

int audio_engine_record_attach_window(AudioEngine *e, AudioRec *rec, int first_channel, int channels, int64_t from, int64_t to) {
    for (int i = 0; i < AUDIO_REC_SLOTS; i++) {
        if (atomic_load(&e->rec[i].rec)) continue;
        atomic_store(&e->rec[i].first, first_channel < 0 ? 0 : first_channel);
        atomic_store(&e->rec[i].channels, channels);
        atomic_store(&e->rec[i].from, from < 0 ? 0 : from);
        atomic_store(&e->rec[i].to, to);
        atomic_store(&e->rec[i].start, -1);
        atomic_store(&e->rec[i].rec, rec);                                               /* (last: the callback takes a slot whole) */
        return i;
    }
    return -1;
}

void audio_engine_record_window(AudioEngine *e, int slot, int64_t from, int64_t to) {
    if (slot < 0 || slot >= AUDIO_REC_SLOTS) return;
    atomic_store(&e->rec[slot].from, from < 0 ? 0 : from);
    atomic_store(&e->rec[slot].to, to);
}

int64_t audio_engine_record_start(const AudioEngine *e, int slot) {
    return slot < 0 || slot >= AUDIO_REC_SLOTS ? -1 : atomic_load(&e->rec[slot].start);
}

void audio_engine_record_detach(AudioEngine *e) {
    for (int i = 0; i < AUDIO_REC_SLOTS; i++) atomic_store(&e->rec[i].rec, NULL);
    while (atomic_load(&e->busy)) sched_yield();                                         /* a callback that began before may still be pushing to them */
}

void audio_engine_set_inputs(AudioEngine *e, int n) { atomic_store(&e->inputs, n < 0 ? 0 : n > AUDIO_INPUTS ? AUDIO_INPUTS : n); }
int audio_engine_inputs(const AudioEngine *e) { return atomic_load(&e->inputs); }
void audio_engine_set_outputs(AudioEngine *e, int n) { atomic_store(&e->outputs, n < 2 ? 2 : n > AUDIO_OUTPUTS ? AUDIO_OUTPUTS : n); }
int audio_engine_outputs(const AudioEngine *e) { return atomic_load(&e->outputs); }
void audio_engine_set_monitor(AudioEngine *e, int track, int on) { if (track >= 0 && track < AUDIO_METERS) atomic_store(&e->monitor_on[track], on ? 1 : 0); }
void audio_engine_input_peak(AudioEngine *e, int channel, float *peak) {
    *peak = 0;
    if (channel >= 0 && channel < AUDIO_INPUTS) *peak = (float)atomic_exchange(&e->in_peak[channel], 0) / 1e6f;
}

void audio_engine_meter(AudioEngine *e, int track, float *left, float *right) {
    *left = *right = 0;
    if (track < 0 || track >= AUDIO_METERS) return;
    *left = (float)atomic_exchange(&e->meter[track][0], 0) / 1e6f;
    *right = (float)atomic_exchange(&e->meter[track][1], 0) / 1e6f;
}

void audio_engine_play(AudioEngine *e, int64_t from, double at_time, int loop, int64_t loop_start, int64_t loop_end) {
    atomic_fetch_add(&e->req_seq, 1);                                                    /* odd: being written */
    e->req_kind = 1;
    e->req_from = from < 0 ? 0 : from;
    e->req_time = at_time;
    e->req_loop = loop && loop_end > loop_start;
    e->req_loop_start = loop_start;
    e->req_loop_end = loop_end;
    atomic_fetch_add(&e->req_seq, 1);
}

void audio_engine_stop(AudioEngine *e) {
    atomic_fetch_add(&e->req_seq, 1);
    e->req_kind = 2;
    atomic_fetch_add(&e->req_seq, 1);
}

int audio_engine_playing(const AudioEngine *e) { return atomic_load(&e->playing); }
int64_t audio_engine_position(const AudioEngine *e) { return atomic_load(&e->cursor); }

/* The input channels of the tracks that are being monitored, through their volume and pan, added to the output; and the raw level of every input channel. */
#define MON_BLOCK 512
static void monitor_inputs(AudioEngine *e, const AudioPlan *plan, float *out, int oc, const float *in, int in_channels, int frames) {
    if (!in || in_channels <= 0) return;
    for (int c = 0; c < in_channels && c < AUDIO_INPUTS; c++) {
        float pk = 0;
        for (int i = 0; i < frames; i++) { float v = fabsf(in[(size_t)i * in_channels + c]); if (v > pk) pk = v; }
        peak_max(&e->in_peak[c], pk);
    }
    if (!plan) return;
    int n;
    const MonitorSource *mons = audioplan_monitors(plan, &n);
    for (int k = 0; k < n; k++) {
        const MonitorSource *m = &mons[k];
        if (m->track < 0 || m->track >= AUDIO_METERS || !atomic_load(&e->monitor_on[m->track])) continue;
        if (m->channel < 0 || m->channel + m->channels > in_channels) continue;                  /* (an input the device does not have) */
        float src[MON_BLOCK * 2], own[MON_BLOCK * 2], pl = 0, pr = 0;
        for (int off = 0; off < frames; off += MON_BLOCK) {
            int count = frames - off < MON_BLOCK ? frames - off : MON_BLOCK;
            for (int i = 0; i < count; i++)
                for (int c = 0; c < m->channels; c++) src[i * m->channels + c] = in[(size_t)(off + i) * in_channels + m->channel + c];
            memset(own, 0, (size_t)count * 2 * sizeof *own);
            mix_monitor(src, m->channels, count, m->gain, m->pan, own);
            int first = m->route.first, single = m->route.single;
            if (first < 0 || first + (single ? 1 : 2) > oc) { first = 0; single = 0; }
            for (int i = 0; i < count; i++) {
                float l = own[2 * i], r = own[2 * i + 1];
                float *dst = &out[(size_t)(off + i) * (size_t)oc + (size_t)first];
                if (single) dst[0] += (l + r) * 0.70710678f;
                else { dst[0] += l; dst[1] += r; }
                if (fabsf(l) > pl) pl = fabsf(l);
                if (fabsf(r) > pr) pr = fabsf(r);
            }
        }
        peak_max(&e->meter[m->track][0], pl);
        peak_max(&e->meter[m->track][1], pr);
    }
}

void audio_engine_render(AudioEngine *e, float *out, int frames, double buffer_time) {
    audio_engine_render_in(e, out, NULL, 0, frames, buffer_time);
}

/* Give the recorder `count` frames of the input starting at frame `at` of this buffer. */
static void record_frames(AudioEngine *e, int slot, AudioRec *rec, const float *in, int in_channels, int at, int count) {
    int first = atomic_load(&e->rec[slot].first), want = atomic_load(&e->rec[slot].channels);
    if (want != audiorec_channels(rec)) return;
    if (!in || first + want > in_channels) { audiorec_push_silence(rec, count); return; }
    float block[MON_BLOCK * 2];
    for (int off = 0; off < count; off += MON_BLOCK) {
        int n = count - off < MON_BLOCK ? count - off : MON_BLOCK;
        for (int i = 0; i < n; i++)
            for (int c = 0; c < want; c++) block[i * want + c] = in[(size_t)(at + off + i) * in_channels + first + c];
        audiorec_push(rec, block, n);
    }
}

void audio_engine_render_in(AudioEngine *e, float *out, const float *in, int in_channels, int frames, double buffer_time) {
    audio_engine_render_out(e, out, 2, in, in_channels, frames, buffer_time);
}

void audio_engine_render_out(AudioEngine *e, float *out, int oc, const float *in, int in_channels, int frames, double buffer_time) {
    if (oc < 2) oc = 2;
    memset(out, 0, (size_t)frames * (size_t)oc * sizeof *out);
    atomic_store(&e->busy, 1);
    AudioPlan *plan = atomic_load(&e->plan);
    int seq = atomic_load(&e->req_seq);
    if (seq != e->applied_seq && !(seq & 1)) {                                           /* a new request from the UI thread, not half written */
        int kind = e->req_kind, loop = e->req_loop;
        int64_t from = e->req_from, ls = e->req_loop_start, le = e->req_loop_end;
        double at = e->req_time;
        if (atomic_load(&e->req_seq) == seq) {                                           /* and not changed while it was read */
            e->applied_seq = seq;
            if (kind == 1) {
                atomic_store(&e->cursor, from);
                e->start_time = at;
                e->loop = loop;
                e->loop_start = ls;
                e->loop_end = le;
                e->rec_wrapped = 0;
                atomic_store(&e->playing, 1);
            } else atomic_store(&e->playing, 0);
        }
    }
    if (atomic_load(&e->playing)) {
        int lead = 0;                                                                     /* frames of silence before the start's instant */
        if (e->start_time > 0) {
            double ahead = (e->start_time - buffer_time) * (double)e->rate;
            if (ahead >= frames) lead = frames;
            else if (ahead > 0) lead = (int)llround(ahead);
            else {                                                                        /* already late: skip over what has passed */
                atomic_store(&e->cursor, atomic_load(&e->cursor) + (int64_t)llround(-ahead));
            }
            if (lead < frames) e->start_time = 0;                                        /* started */
        }
        int n = frames - lead, done = lead;
        int64_t cursor = atomic_load(&e->cursor);
        int ntracks = 0;
        const MixTrack *tracks = plan ? audioplan_tracks(plan, &ntracks) : NULL;
        const int *ids = plan ? audioplan_ids(plan) : NULL;
        const MixAuto *autos = plan ? audioplan_autos(plan) : NULL;
        const MixRoute *routes = plan ? audioplan_routes(plan) : NULL;
        float peaks[2 * AUDIO_METERS];
        while (n > 0) {
            int chunk = n;
            if (e->loop && cursor >= e->loop_end) { cursor = e->loop_start; e->rec_wrapped = 1; }       /* (a start past the loop end goes round at once) */
            if (e->loop && cursor + chunk > e->loop_end) chunk = (int)(e->loop_end - cursor);
            if (ntracks > 0) {
                int metered = ntracks <= AUDIO_METERS;
                mix_tracks_route(tracks, autos, routes, ntracks, e->rate, cursor, chunk, out + (size_t)done * (size_t)oc, oc, metered ? peaks : NULL);
                for (int i = 0; metered && i < ntracks; i++)
                    if (ids[i] >= 0 && ids[i] < AUDIO_METERS) { peak_max(&e->meter[ids[i]][0], peaks[2 * i]); peak_max(&e->meter[ids[i]][1], peaks[2 * i + 1]); }
            }
            if (!e->rec_wrapped)
                for (int s = 0; s < AUDIO_REC_SLOTS; s++) {
                    AudioRec *rec = atomic_load(&e->rec[s].rec);
                    if (!rec) continue;
                    int64_t from = atomic_load(&e->rec[s].from), to = atomic_load(&e->rec[s].to);
                    int64_t lo = cursor > from ? cursor : from, hi = to > 0 && to < cursor + chunk ? to : cursor + chunk;
                    if (hi <= lo) continue;                                              /* this stretch of the song is not in its window */
                    if (atomic_load(&e->rec[s].start) < 0) atomic_store(&e->rec[s].start, lo);
                    record_frames(e, s, rec, in, in_channels, done + (int)(lo - cursor), (int)(hi - lo));
                }
            cursor += chunk;
            done += chunk;
            n -= chunk;
            if (e->loop && cursor >= e->loop_end) { cursor = e->loop_start; e->rec_wrapped = 1; }
        }
        if (lead < frames) atomic_store(&e->cursor, cursor);
    }
    monitor_inputs(e, plan, out, oc, in, in_channels, frames);
    atomic_store(&e->busy, 0);
}
