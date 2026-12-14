#include "playparams.h"

#include <stdlib.h>
#include <string.h>

static const char *const NAMES[PP_COUNT] = {"Transpose", "Velocity", "Compression", "Length", "Delay"};

const char *playparam_name(int which) { return which >= 0 && which < PP_COUNT ? NAMES[which] : ""; }

int playparam_get(const PlayParams *p, int which) {
    switch (which) {
    case PP_TRANSPOSE: return p->transpose;
    case PP_VELOCITY: return p->velocity;
    case PP_COMPRESSION: return p->compression;
    case PP_LENGTH: return p->length;
    case PP_DELAY: return p->delay;
    default: return 0;
    }
}

int playparam_clamp(int which, int value, int ppqn) {
    int lo, hi;
    switch (which) {
    case PP_TRANSPOSE: lo = -96; hi = 96; break;
    case PP_VELOCITY: lo = -127; hi = 127; break;
    case PP_COMPRESSION: case PP_LENGTH: lo = 0; hi = 400; break;
    case PP_DELAY: lo = -ppqn * 16; hi = ppqn * 16; break;
    default: return 0;
    }
    return value < lo ? lo : value > hi ? hi : value;
}

int playparam_set(PlayParams *p, int which, int value, int ppqn) {
    int v = playparam_clamp(which, value, ppqn);
    int *field = which == PP_TRANSPOSE ? &p->transpose : which == PP_VELOCITY ? &p->velocity
               : which == PP_COMPRESSION ? &p->compression : which == PP_LENGTH ? &p->length
               : which == PP_DELAY ? &p->delay : NULL;
    if (!field || *field == v) return 0;
    *field = v;
    return 1;
}

int playparams_neutral(const PlayParams *p) {
    return !p->transpose && !p->velocity && !p->compression && !p->length && !p->delay;
}

static int effect_neutral(const PlayEffect *fx) {
    return !fx->transpose && !fx->velocity && fx->compression == 100 && fx->length == 100 && !fx->delay;
}

int playparams_freeze(Song *s, int track, const int *parts, int nparts) {
    if (track < 0 || track >= s->ntracks) return 0;
    Track *t = &s->tracks[track];
    int count = parts ? nparts : t->nparts;
    int *chosen = calloc((size_t)(t->nparts > 0 ? t->nparts : 1), sizeof *chosen);     /* a flag per part: asked for once */
    Part *baked = calloc((size_t)(t->nparts > 0 ? t->nparts : 1), sizeof *baked);
    if (!chosen || !baked) { free(chosen); free(baked); return -1; }
    int nchosen = 0;
    for (int i = 0; i < count; i++) {
        int index = parts ? parts[i] : i;
        if (index < 0 || index >= t->nparts || chosen[index]) continue;
        chosen[index] = 1;
        nchosen++;
    }

    /* The track's own set can only be turned off when every part is frozen. Freezing some, the parts take their own parameters
     * and the track's stay in force for all of them: baking the track's in as well would apply them twice. */
    int all = nchosen == t->nparts;

    /* Bake into copies first, so that running out of memory half way leaves nothing half done. */
    for (int i = 0; i < t->nparts; i++) {
        if (!chosen[i]) continue;
        PlayEffect fx;
        play_effect(all ? &t->play : NULL, &t->parts[i].play, &fx);
        if (!part_clone(&baked[i], &t->parts[i]) || !part_bake(&baked[i], &fx)) {
            for (int k = 0; k <= i; k++) part_free(&baked[k]);
            free(chosen);
            free(baked);
            return -1;
        }
    }
    int changed = 0;
    for (int i = 0; i < t->nparts; i++) {
        if (!chosen[i]) continue;
        PlayEffect fx;
        play_effect(all ? &t->play : NULL, &t->parts[i].play, &fx);
        int had_looping = part_is_looped(&t->parts[i]);
        if (!effect_neutral(&fx) || !playparams_neutral(&t->parts[i].play) || had_looping) changed++;
        Part old = t->parts[i];
        baked[i].play = (PlayParams){0};
        t->parts[i] = baked[i];
        part_free(&old);
    }
    if (all && !playparams_neutral(&t->play)) { t->play = (PlayParams){0}; changed++; }
    free(chosen);
    free(baked);
    return changed;
}
