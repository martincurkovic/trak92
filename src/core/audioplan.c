#include "audioplan.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "duck.h"
#include "peaks.h"

struct AudioPlan {
    MixTrack *tracks;
    MixAuto *autos;
    MixRoute *routes;
    MixAutoPoint *apoints;
    int napoints;
    int *ids;
    MonitorSource *mons;
    int nmons;
    MixRegion *regions;
    int ntracks, nregions, rate;
    int64_t end;
    int64_t **ducks;                 /* the arrays of the ducks' triggers (start frames, then lengths), to free */
    int nducks;
};

/* Where a track's output goes: its Output choice is a pair for a stereo track (1 is the first two outputs, 2 the next two...) and one output for a mono track (1, 2, 3...); 0 is the first two, panned. */
static MixRoute route_of(const Track *tr) {
    if (tr->audio_out <= 0) return (MixRoute){0, 0};
    return tr->audio_mono ? (MixRoute){tr->audio_out - 1, 1} : (MixRoute){2 * (tr->audio_out - 1), 0};
}

float audio_gain_of(int tenths_db) {
    if (tenths_db <= -600) return 0.0f;
    if (tenths_db > 60) tenths_db = 60;
    return (float)pow(10.0, tenths_db / 200.0);
}

float audio_clip_gain_of(int tenths_db) {
    if (tenths_db <= CLIP_GAIN_MIN) return 0.0f;
    if (tenths_db > CLIP_GAIN_MAX) tenths_db = CLIP_GAIN_MAX;
    return (float)pow(10.0, tenths_db / 200.0);
}

int64_t audio_frame_at_tick(const Song *song, int rate, double tick) {
    return (int64_t)llround(song_seconds_at(song, tick) * (double)rate);
}

double audio_tick_at_frame(const Song *song, int rate, int64_t frame) {
    return song_tick_at(song, (double)frame / (double)rate);
}

int audio_part_max_length(const Song *song, AudioFiles *files, const Part *part) {
    return part_is_looped(part) ? INT_MAX : audio_part_file_ticks(song, files, part);
}

int audio_part_file_ticks(const Song *song, AudioFiles *files, const Part *part) {
    if (!part->file[0] || !files) return INT_MAX;
    const Wav *w = af_get(files, part->file);
    if (!w) return INT_MAX;
    double left = (double)wav_frames(w) / (double)wav_rate(w) - (double)part->file_offset_us / 1e6;
    if (left <= 0) return 1;
    double end = song_tick_at(song, song_seconds_at(song, part->start) + left);
    long len = (long)floor(end + 1e-6) - part->start;                  /* (whole ticks that fit: the file is not made to end late) */
    return len < 1 ? 1 : len > INT_MAX / 2 ? INT_MAX : (int)len;
}

/* When an audio track starts to sound loud: the ticks at which its regions rise past `thr_db` below full scale (their clip gain counted), looked at every 5 ms of the file from its peaks, and not again within 50 ms: what a
 * sidechain duck listens for. The regions' repeats (loops) are not looked at, only the first pass. 1 on success (*out is malloc'd, maybe NULL when nothing triggers). */
static int audio_triggers(const Song *song, AudioFiles *files, const Track *src, int thr_db, int **out, int *n) {
    *out = NULL;
    *n = 0;
    double thr = pow(10.0, -(double)(thr_db > 0 && thr_db <= 60 ? thr_db : 24) / 20.0);
    int cap = 64, k = 0;
    int *v = malloc((size_t)cap * sizeof *v);
    if (!v) return 0;
    for (int j = 0; j < src->nparts; j++) {
        const Part *part = &src->parts[j];
        if (!part->file[0] || part->length <= 0) continue;                  /* (a muted region still triggers: that is a sidechain, as with MIDI)  */
        const Wav *w = af_get(files, part->file);
        const Peaks *pk = w ? af_peaks(files, part->file) : NULL;
        if (!pk) continue;
        double secs = song_seconds_at(song, part_end(part)) - song_seconds_at(song, part->start), at = song_seconds_at(song, part->start);
        int cols = (int)(secs / 0.005) + 1;
        if (cols < 1 || cols > 4000000) continue;
        float *mn = malloc((size_t)cols * sizeof *mn), *mx = malloc((size_t)cols * sizeof *mx);
        if (!mn || !mx) { free(mn); free(mx); free(v); return 0; }
        double rate = (double)wav_rate(w), gain = audio_clip_gain_of(part->gain);
        peaks_columns(pk, w, (int64_t)llround((double)part->file_offset_us / 1e6 * rate), rate * 0.005, cols, mn, mx);
        int was_loud = 0, quiet_until = -1;
        for (int c = 0; c < cols; c++) {
            double level = (double)(fabsf(mn[c]) > fabsf(mx[c]) ? fabsf(mn[c]) : fabsf(mx[c])) * gain;
            int loud = level >= thr;
            if (loud && !was_loud && c > quiet_until) {
                int tick = (int)llround(song_tick_at(song, at + c * 0.005));
                if (k == cap) { cap *= 2; int *g = realloc(v, (size_t)cap * sizeof *v); if (!g) { free(mn); free(mx); free(v); return 0; } v = g; }
                v[k++] = tick;
                quiet_until = c + 10;                                    /* no new trigger for 50 ms */
            }
            was_loud = loud;
        }
        free(mn);
        free(mx);
    }
    for (int a = 1; a < k; a++) {                                        /* in time order (regions may overlap or be out of order) */
        int t = v[a], b = a - 1;
        while (b >= 0 && v[b] > t) { v[b + 1] = v[b]; b--; }
        v[b + 1] = t;
    }
    if (k == 0) { free(v); v = NULL; }
    *out = v;
    *n = k;
    return 1;
}

AudioPlan *audioplan_build(const Song *song, AudioFiles *files, int rate) {
    AudioPlan *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->rate = rate;
    int audio_tracks = 0, parts = 0;
    for (int t = 0; t < song->ntracks; t++)
        if (song->tracks[t].audio) { audio_tracks++; parts += song->tracks[t].nparts; }
    p->tracks = calloc((size_t)(audio_tracks ? audio_tracks : 1), sizeof *p->tracks);
    p->regions = calloc((size_t)(parts ? parts : 1), sizeof *p->regions);
    p->ids = calloc((size_t)(audio_tracks ? audio_tracks : 1), sizeof *p->ids);
    p->autos = calloc((size_t)(audio_tracks ? audio_tracks : 1), sizeof *p->autos);
    p->routes = calloc((size_t)(audio_tracks ? audio_tracks : 1), sizeof *p->routes);
    int apoints = 0;
    for (int t = 0; t < song->ntracks; t++) if (song->tracks[t].audio) apoints += song->tracks[t].nautom[AUTO_VOLUME] + song->tracks[t].nautom[AUTO_PAN];
    p->apoints = calloc((size_t)(apoints ? apoints : 1), sizeof *p->apoints);
    p->mons = calloc((size_t)(audio_tracks ? audio_tracks : 1), sizeof *p->mons);
    if (!p->tracks || !p->regions || !p->ids || !p->mons || !p->autos || !p->routes || !p->apoints) { audioplan_free(p); return NULL; }
    int fade = rate * AUDIO_FADE_MS / 1000;
    for (int t = 0; t < song->ntracks; t++) {
        const Track *tr = &song->tracks[t];
        if (!tr->audio || !track_audible(song, t) || strcmp(tr->port, PORT_NONE) == 0) continue;           /* (no output: it plays nowhere) */
        if (strcmp(tr->input, PORT_NONE) != 0) {                                    /* where it would listen: a mono track to one input channel, a stereo one to a pair */
            int pick = tr->audio_in > 0 && tr->audio_in < 255 ? tr->audio_in - 1 : 0;
            MonitorSource *m = &p->mons[p->nmons++];
            m->track = t;
            m->channels = tr->audio_mono ? 1 : 2;
            m->channel = tr->audio_mono ? pick : 2 * pick;
            m->gain = audio_gain_of(tr->volume) * (tr->audio_invert ? -1.0f : 1.0f);
            m->pan = (float)(tr->pan < -100 ? -100 : tr->pan > 100 ? 100 : tr->pan) / 100.0f;
            m->route = route_of(tr);
            if (m->route.single) m->pan = 0.0f;                                     /* one output: no pan */
        }
        p->ids[p->ntracks] = t;
        p->routes[p->ntracks] = route_of(tr);
        MixAuto *au = &p->autos[p->ntracks];
        for (int k = 0; k < AUTO_PARAMS; k++) {                                     /* the automation, in frames */
            MixLane *lane = k == AUTO_VOLUME ? &au->volume : &au->pan;
            if (!tr->nautom[k] || (tr->auto_live & (1 << k))) continue;                  /* (a lane being written is ignored: the control's own value stands until the pass is merged) */
            lane->points = &p->apoints[p->napoints];
            for (int i = 0; i < tr->nautom[k]; i++) p->apoints[p->napoints++] = (MixAutoPoint){audio_frame_at_tick(song, rate, tr->autom[k][i].tick), (float)tr->autom[k][i].value};
            lane->n = tr->nautom[k];
            lane->smooth = tr->auto_smooth;
        }
        if (duck_active(song, t)) {                                                    /* the duck: its triggers and the length of each dip, in frames (from a grid, a MIDI track's notes, or when an audio track gets loud) */
            int *trig = NULL, n = 0;
            int64_t *block = NULL;
            int got = tr->duck.source == DUCK_TRACK && song->tracks[tr->duck.track].audio ? audio_triggers(song, files, &song->tracks[tr->duck.track], tr->duck_threshold, &trig, &n) : duck_triggers(song, t, &trig, &n);
            if (got && n > 0) block = malloc((size_t)n * 2 * sizeof *block);
            if (block) {
                int release = duck_release_ticks(song, &tr->duck);
                int64_t longest = 1;
                for (int i = 0; i < n; i++) {
                    int64_t s = audio_frame_at_tick(song, rate, trig[i]), e = audio_frame_at_tick(song, rate, (double)trig[i] + release);
                    block[i] = s;
                    block[n + i] = e - s < 1 ? 1 : e - s;
                    if (block[n + i] > longest) longest = block[n + i];
                }
                int64_t **grown = realloc(p->ducks, (size_t)(p->nducks + 1) * sizeof *p->ducks);
                if (grown) {
                    p->ducks = grown;
                    p->ducks[p->nducks++] = block;
                    au->duck = (MixDuck){block, block + n, n, longest, (float)(tr->duck.amount < 0 ? 0 : tr->duck.amount > 100 ? 100 : tr->duck.amount) / 100.0f, tr->duck.shape};
                } else free(block);
            }
            free(trig);
        }
        MixTrack *mt = &p->tracks[p->ntracks++];
        mt->invert = tr->audio_invert;
        mt->regions = &p->regions[p->nregions];
        mt->gain = audio_gain_of(tr->volume);
        mt->mono = tr->audio_mono;
        mt->pan = (float)(tr->pan < -100 ? -100 : tr->pan > 100 ? 100 : tr->pan) / 100.0f;
        for (int j = 0; j < tr->nparts; j++) {
            const Part *part = &tr->parts[j];
            if (part->mute || !part->file[0] || part->length <= 0) continue;
            const Wav *w = af_get(files, part->file);
            if (!w) continue;                                          /* a missing file plays nothing, and the song still plays */
            MixRegion *r = &p->regions[p->nregions];
            int64_t first = audio_frame_at_tick(song, rate, part->start), last = audio_frame_at_tick(song, rate, part_end(part));
            int64_t shift = (int64_t)tr->audio_delay_ms * rate / 1000;                   /* the track's own delay: later if positive, earlier if not (a region that now begins before the song is cut at it by the mixer) */
            first += shift;
            last += shift;
            r->wav = w;
            r->start = first;
            r->length = last - first;
            r->offset = (int64_t)llround((double)part->file_offset_us / 1e6 * (double)wav_rate(w));
            r->loop = part_is_looped(part);
            r->content = 0;
            if (r->loop) {                                              /* the pattern repeats: loop_len ticks of the file, from where it begins */
                double secs = song_seconds_at(song, part->start + part->loop_len) - song_seconds_at(song, part->start);
                r->content = (int64_t)llround(secs * (double)wav_rate(w));
                if (r->content < 1) r->loop = 0;
            }
            r->gain = audio_clip_gain_of(part->gain);
            r->fade = fade;
            {                                                              /* the region's own fades, from time to frames, never longer than the region (the two together not past each other) */
                int64_t fi = (int64_t)llround((double)part->fade_in_us / 1e6 * (double)rate), fo = (int64_t)llround((double)part->fade_out_us / 1e6 * (double)rate), len = last - first;
                if (fi > len) fi = len;
                if (fo > len) fo = len;
                r->fade_in = (int)fi;
                r->fade_out = (int)fo;
                r->curve_in = part->fade_in_curve >= 0 && part->fade_in_curve < FADE_CURVES ? part->fade_in_curve : FADE_LINEAR;
                r->curve_out = part->fade_out_curve >= 0 && part->fade_out_curve < FADE_CURVES ? part->fade_out_curve : FADE_LINEAR;
            }
            if (r->length <= 0) continue;
            if (first + r->length > p->end) p->end = first + r->length;
            mt->nregions++;
            p->nregions++;
        }
        if (mt->nregions == 0) p->ntracks--;                           /* nothing to play on it */
    }
    return p;
}

void audioplan_free(AudioPlan *p) {
    if (!p) return;
    free(p->tracks);
    free(p->ids);
    free(p->autos);
    free(p->routes);
    free(p->apoints);
    for (int i = 0; i < p->nducks; i++) free(p->ducks[i]);
    free(p->ducks);
    free(p->mons);
    free(p->regions);
    free(p);
}

const MixTrack *audioplan_tracks(const AudioPlan *p, int *n) { *n = p->ntracks; return p->tracks; }
const int *audioplan_ids(const AudioPlan *p) { return p->ids; }
const MixAuto *audioplan_autos(const AudioPlan *p) { return p->autos; }
const MixRoute *audioplan_routes(const AudioPlan *p) { return p->routes; }
const MonitorSource *audioplan_monitors(const AudioPlan *p, int *n) { *n = p->nmons; return p->mons; }
int audioplan_rate(const AudioPlan *p) { return p->rate; }
int64_t audioplan_end(const AudioPlan *p) { return p->end; }
int audioplan_regions(const AudioPlan *p) { return p->nregions; }
