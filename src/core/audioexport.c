#include "audioexport.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "audioplan.h"
#include "mixer.h"
#include "wav.h"

#define BLOCK 4096

int audio_export(const Song *song, AudioFiles *files, int rate, int from_tick, int to_tick, double gain, const char *path, AudioExportResult *result, const char **err,
                 int (*progress)(void *ud, double fraction), void *ud) {
    const char *dummy;
    if (!err) err = &dummy;
    AudioExportResult none = {0, 0, 0.0f, 0};
    if (result) *result = none;
    AudioPlan *plan = audioplan_build(song, files, rate);
    if (!plan) { *err = "out of memory"; return 0; }
    int ntracks;
    const MixTrack *tracks = audioplan_tracks(plan, &ntracks);
    int regions = 0;
    int64_t from = from_tick > 0 ? audio_frame_at_tick(song, rate, from_tick) : 0;
    int64_t to = to_tick > from_tick ? audio_frame_at_tick(song, rate, to_tick) : audioplan_end(plan);
    for (int t = 0; t < ntracks; t++)                                                 /* the regions that are in this stretch */
        for (int i = 0; i < tracks[t].nregions; i++) {
            const MixRegion *rg = &tracks[t].regions[i];
            if (rg->start < to && rg->start + rg->length > from) regions++;
        }
    if (regions == 0 || to <= from) { audioplan_free(plan); *err = "there is no audio to export (no audio region is heard in that stretch)"; return 0; }

    WavWriter *w = path ? wavw_open(path, 2, rate, err) : NULL;
    float *out = malloc((size_t)BLOCK * 2 * sizeof *out);
    if ((path && !w) || !out) {
        if (w) { wavw_close(w); remove(path); }
        free(out);
        audioplan_free(plan);
        if (path && !w) return 0;
        *err = "out of memory";
        return 0;
    }
    float g = (float)gain;
    AudioExportResult r = none;
    r.regions = regions;
    int ok = 1, cancelled = 0;
    for (int64_t at = from; at < to && ok; at += BLOCK) {
        int n = to - at < BLOCK ? (int)(to - at) : BLOCK;
        for (int i = 0; i < n * 2; i++) out[i] = 0.0f;
        mix_tracks_auto(tracks, audioplan_autos(plan), ntracks, rate, at, n, out, NULL);
        for (int i = 0; i < n * 2; i++) {
            out[i] *= g;
            float a = fabsf(out[i]);
            if (a > r.peak) r.peak = a;
            if (a > 1.0f) r.clipped++;
        }
        if (w) { ok = wavw_write(w, out, n); if (!ok) *err = "the file could not be written (is the disk full?)"; }
        else r.frames += n;
        if (ok && progress && !progress(ud, (double)(at + n - from) / (double)(to - from))) { ok = 0; cancelled = 1; *err = "cancelled"; }
    }
    if (w) r.frames = wavw_frames(w);
    int closed = w ? wavw_close(w) : 1;
    free(out);
    audioplan_free(plan);
    if (!ok || !closed) {
        if (path) remove(path);
        if (ok && !closed) *err = "the file could not be finished";
        (void)cancelled;
        return 0;
    }
    if (result) *result = r;
    return 1;
}
