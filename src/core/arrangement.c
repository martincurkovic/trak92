#include "arrangement.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* -- tracks --------------------------------------------------------------------------- */

int arr_ensure_tracks(Song *s, int n) {
    while (s->ntracks < n) {
        int index = s->ntracks;
        char name[NAME_MAX_LEN];
        snprintf(name, sizeof name, "Track %d", index + 1);
        int channel = index % 16;
        if (channel == 9) channel = 10;                              /* channel 10 is for drums */
        if (!song_add_track(s, name, channel)) return 0;
    }
    return 1;
}

/* A duck names the track that triggers it by its index, so every change of the track list rewrites those: `map[old] = new`, or -1 for a track
 * that is gone (its ducks are then off). n is the number of old indices. */
static void remap_ducks(Song *s, const int *map, int n) {
    for (int i = 0; i < s->ntracks; i++) {
        DuckSettings *d = &s->tracks[i].duck;
        if (d->source != DUCK_TRACK) continue;
        if (d->track >= 0 && d->track < n && map[d->track] >= 0) d->track = map[d->track];
        else d->source = DUCK_OFF;
    }
}

void arr_fix_ducks(Song *s) {
    for (int i = 0; i < s->ntracks; i++) {
        DuckSettings *d = &s->tracks[i].duck;
        if (d->source == DUCK_TRACK && (d->track < 0 || d->track >= s->ntracks || d->track == i)) d->source = DUCK_OFF;
    }
}

static void remove_one(Song *s, int track) {
    int *map = malloc((size_t)(s->ntracks > 0 ? s->ntracks : 1) * sizeof *map);
    if (map) {
        int n = s->ntracks;
        for (int i = 0; i < n; i++) map[i] = i < track ? i : i == track ? -1 : i - 1;
    }
    track_free(&s->tracks[track]);
    memmove(&s->tracks[track], &s->tracks[track + 1], (size_t)(s->ntracks - track - 1) * sizeof *s->tracks);
    s->ntracks--;
    memset(&s->tracks[s->ntracks], 0, sizeof *s->tracks);
    if (map) { remap_ducks(s, map, s->ntracks + 1); free(map); }
}

int arr_delete_track(Song *s, int track) {
    if (track < 0 || track >= s->ntracks) return 0;
    int end = s->tracks[track].folder ? arr_subtree_end(s, track) : track + 1;
    while (end-- > track) remove_one(s, track);
    return 1;
}

/* One track to index `to`, the others shifting: the primitive the block moves are made of. */
static void move_one(Song *s, int from, int to) {
    if (from == to) return;
    Track moving = s->tracks[from];
    if (from < to) memmove(&s->tracks[from], &s->tracks[from + 1], (size_t)(to - from) * sizeof *s->tracks);
    else memmove(&s->tracks[to + 1], &s->tracks[to], (size_t)(from - to) * sizeof *s->tracks);
    s->tracks[to] = moving;
    int *map = malloc((size_t)s->ntracks * sizeof *map);
    if (map) {
        for (int i = 0; i < s->ntracks; i++)
            map[i] = i == from ? to : from < to ? (i > from && i <= to ? i - 1 : i) : (i >= to && i < from ? i + 1 : i);
        remap_ducks(s, map, s->ntracks);
        free(map);
    }
}

int arr_move_track(Song *s, int from, int to) {
    if (from < 0 || from >= s->ntracks || to < 0 || to >= s->ntracks) return -1;
    if (from == to) return to;
    if (s->tracks[from].folder) {                              /* a folder moves with what is inside it, to end up starting at `to` as far as the list allows */
        int size = arr_subtree_end(s, from) - from;
        int start = to + size > s->ntracks ? s->ntracks - size : to;
        if (start < 0) start = 0;
        if (start == from) return from;
        return arr_move_block(s, from, start > from ? start + size : start, s->tracks[from].depth);
    }
    move_one(s, from, to);
    return to;
}

/* A copy of track `src` (named with "copy" or as it is) added at the end of the list. 1 on success. */
static int append_copy(Song *s, int src_index, int with_suffix) {
    char name[NAME_MAX_LEN];
    snprintf(name, sizeof name, with_suffix ? "%.*s copy" : "%.*s", NAME_MAX_LEN - 6, s->tracks[src_index].name);
    if (!song_add_track(s, name, s->tracks[src_index].channel)) return 0;
    Track *copy = &s->tracks[s->ntracks - 1], *src = &s->tracks[src_index];   /* the add may have moved the array */
    copy->mute = src->mute;
    copy->depth = src->depth;
    copy->folder = src->folder;
    copy->collapsed = src->collapsed;
    copy->drum = src->drum;                                  /* what makes it the same kind of track: the drum map, play parameters, output, swing and delay */
    copy->play = src->play;
    copy->swing = src->swing;
    copy->swing_grid = src->swing_grid;
    copy->latency_ms = src->latency_ms;
    copy->duck = src->duck; copy->duck_threshold = src->duck_threshold;                                  /* (a copy is triggered by what the original is) */
    copy->audio = src->audio; copy->audio_mono = src->audio_mono; copy->audio_invert = src->audio_invert; copy->volume = src->volume; copy->pan = src->pan;
    copy->auto_mode = src->auto_mode; copy->auto_smooth = src->auto_smooth; copy->audio_delay_ms = src->audio_delay_ms; copy->monitor = src->monitor; copy->audio_in = src->audio_in; copy->audio_out = src->audio_out;
    memcpy(copy->port, src->port, sizeof copy->port);
    memcpy(copy->input, src->input, sizeof copy->input);
    if (!track_auto_copy(copy, src)) { remove_one(s, s->ntracks - 1); return 0; }
    for (int i = 0; i < src->nparts; i++) {
        Part *p = track_add_part(copy, src->parts[i].start, src->parts[i].length, src->parts[i].name);
        Part clone;
        if (!p || !part_clone(&clone, &src->parts[i])) { remove_one(s, s->ntracks - 1); return 0; }
        *p = clone;
    }
    return 1;
}

int arr_duplicate_track(Song *s, int track) {
    if (track < 0 || track >= s->ntracks) return -1;
    int end = arr_subtree_end(s, track), n0 = s->ntracks, k = end - track;
    for (int i = track; i < end; i++)
        if (!append_copy(s, i, i == track)) {
            while (s->ntracks > n0) remove_one(s, s->ntracks - 1);
            return -1;
        }
    for (int j = 0; j < k; j++) move_one(s, n0 + j, end + j);      /* the copies, in order, right after what they copy */
    return end;
}

/* -- folders ---------------------------------------------------------------------------------- */

int arr_parent(const Song *s, int track) {
    if (track < 0 || track >= s->ntracks) return -1;
    int d = s->tracks[track].depth;
    if (d == 0) return -1;
    for (int i = track - 1; i >= 0; i--) if (s->tracks[i].depth < d) return i;
    return -1;
}

int arr_subtree_end(const Song *s, int track) {
    if (track < 0 || track >= s->ntracks) return track;
    int d = s->tracks[track].depth, i = track + 1;
    if (!s->tracks[track].folder) return track + 1;
    while (i < s->ntracks && s->tracks[i].depth > d) i++;
    return i;
}

int arr_visible(const Song *s, int track) {
    if (track < 0 || track >= s->ntracks) return 0;
    int d = s->tracks[track].depth;
    for (int i = track - 1; i >= 0 && d > 0; i--) {
        if (s->tracks[i].depth >= d) continue;
        d = s->tracks[i].depth;
        if (s->tracks[i].collapsed) return 0;
    }
    return 1;
}

int arr_depth_below(const Song *s, int above) {
    if (above < 0 || above >= s->ntracks) return 0;
    const Track *t = &s->tracks[above];
    return t->folder && !t->collapsed ? t->depth + 1 : t->depth;
}

static int depth_allowed_after(const Song *s, int above) {      /* by the list alone, whether the folder is open or not */
    if (above < 0) return 0;
    return s->tracks[above].folder ? s->tracks[above].depth + 1 : s->tracks[above].depth;
}

void arr_fix_depths(Song *s) {
    for (int i = 0; i < s->ntracks; i++) {
        int allowed = depth_allowed_after(s, i - 1);
        if (s->tracks[i].depth < 0) s->tracks[i].depth = 0;
        if (s->tracks[i].depth > allowed) s->tracks[i].depth = allowed;
    }
}

int arr_new_folder(Song *s, int at) {
    if (at < 0 || at > s->ntracks) return -1;
    int depth = at < s->ntracks ? s->tracks[at].depth : 0, end = at < s->ntracks ? arr_subtree_end(s, at) : at;
    if (!song_add_track(s, "Folder", 0)) return -1;
    move_one(s, s->ntracks - 1, at);
    Track *f = &s->tracks[at];
    f->folder = 1;
    f->depth = depth;
    for (int i = at + 1; i <= end; i++) s->tracks[i].depth++;           /* what was at `at` (and inside it) is now inside the folder */
    return at;
}

int arr_shift_depth(Song *s, int track, int delta) {
    if (track < 0 || track >= s->ntracks || (delta != 1 && delta != -1)) return 0;
    int end = arr_subtree_end(s, track), top = s->tracks[track].depth + delta;
    if (top < 0 || top > depth_allowed_after(s, track - 1)) return 0;
    for (int i = track; i < end; i++) s->tracks[i].depth += delta;
    if (end < s->ntracks && s->tracks[end].depth > depth_allowed_after(s, end - 1)) {         /* the track after would hang from nothing */
        for (int i = track; i < end; i++) s->tracks[i].depth -= delta;
        return 0;
    }
    return 1;
}

int arr_ungroup_folder(Song *s, int folder) {
    if (folder < 0 || folder >= s->ntracks || !s->tracks[folder].folder) return 0;
    int end = arr_subtree_end(s, folder);
    for (int i = folder + 1; i < end; i++) s->tracks[i].depth--;
    remove_one(s, folder);
    return 1;
}

int arr_move_block(Song *s, int from, int to, int depth) {
    if (from < 0 || from >= s->ntracks || to < 0 || to > s->ntracks) return -1;
    int k = arr_subtree_end(s, from) - from;
    if (to > from && to < from + k) return from;                      /* into itself */
    int shift = depth - s->tracks[from].depth;
    Track *block = malloc((size_t)k * sizeof *block);
    if (!block) return -1;
    memcpy(block, &s->tracks[from], (size_t)k * sizeof *block);
    int start;
    if (to <= from) {
        memmove(&s->tracks[to + k], &s->tracks[to], (size_t)(from - to) * sizeof *s->tracks);
        start = to;
    } else {
        memmove(&s->tracks[from], &s->tracks[from + k], (size_t)(to - from - k) * sizeof *s->tracks);
        start = to - k;
    }
    memcpy(&s->tracks[start], block, (size_t)k * sizeof *block);
    free(block);
    int *map = malloc((size_t)s->ntracks * sizeof *map);
    if (map) {
        for (int i = 0; i < s->ntracks; i++) {
            if (i >= from && i < from + k) map[i] = start + (i - from);
            else if (to <= from && i >= to && i < from) map[i] = i + k;
            else if (to > from && i >= from + k && i < to) map[i] = i - k;
            else map[i] = i;
        }
        remap_ducks(s, map, s->ntracks);
        free(map);
    }
    for (int i = start; i < start + k; i++) {
        s->tracks[i].depth += shift;
        if (s->tracks[i].depth < 0) s->tracks[i].depth = 0;
    }
    arr_fix_depths(s);
    return start;
}

void arr_set_track_channel(Track *t, int channel) {
    channel &= 15;
    t->channel = channel;
    for (int i = 0; i < t->nparts; i++) {
        Part *p = &t->parts[i];
        for (int j = 0; j < p->nnotes; j++) p->notes[j].channel = (uint8_t)channel;
        for (int j = 0; j < p->nevents; j++) {
            uint8_t status = p->events[j].b[0] & 0xF0;
            if (status >= 0x80 && status <= 0xE0) p->events[j].b[0] = (uint8_t)(status | channel);
        }
    }
}

/* -- parts ------------------------------------------------------------------------------ */

int arr_new_part(Track *t, int start, int length, const char *name) {
    if (!track_add_part(t, start < 0 ? 0 : start, length < 1 ? 1 : length, name)) return -1;
    return t->nparts - 1;
}

static int by_ref_desc(const void *a, const void *b) {
    const PartRef *x = a, *y = b;
    if (x->track != y->track) return y->track - x->track;
    return y->part - x->part;
}

/* A sorted, de-duplicated, valid copy of the references, highest first (so removing them in order
 * never shifts one still to come). */
static PartRef *valid_desc(const Song *s, const PartRef *refs, int n, int *count) {
    PartRef *list = malloc((size_t)(n > 0 ? n : 1) * sizeof *list);
    if (!list) return NULL;
    int m = 0;
    for (int i = 0; i < n; i++)
        if (refs[i].track >= 0 && refs[i].track < s->ntracks && refs[i].part >= 0 &&
            refs[i].part < s->tracks[refs[i].track].nparts)
            list[m++] = refs[i];
    qsort(list, (size_t)m, sizeof *list, by_ref_desc);
    int k = 0;
    for (int i = 0; i < m; i++)
        if (k == 0 || list[k - 1].track != list[i].track || list[k - 1].part != list[i].part) list[k++] = list[i];
    *count = k;
    return list;
}

static void remove_part(Track *t, int index) {
    part_free(&t->parts[index]);
    memmove(&t->parts[index], &t->parts[index + 1], (size_t)(t->nparts - index - 1) * sizeof *t->parts);
    t->nparts--;
    memset(&t->parts[t->nparts], 0, sizeof *t->parts);
}

int arr_clear_audio_range(Song *s, int track, int from, int to) {
    if (track < 0 || track >= s->ntracks || !s->tracks[track].audio || to <= from) return 0;
    int changed = 0;
    for (int pass = 0; pass < 2; pass++) {                           /* cut at `from`, then at `to` */
        int tick = pass == 0 ? from : to;
        const Track *t = &s->tracks[track];
        PartRef *cuts = malloc((size_t)(t->nparts + 1) * sizeof *cuts);
        if (!cuts) return changed;
        int n = 0;
        for (int i = 0; i < t->nparts; i++)
            if (t->parts[i].start < tick && part_end(&t->parts[i]) > tick) cuts[n++] = (PartRef){track, i};
        if (n > 0) changed += arr_split_parts(s, cuts, n, tick);
        free(cuts);
    }
    const Track *t = &s->tracks[track];
    PartRef *gone = malloc((size_t)(t->nparts + 1) * sizeof *gone);
    if (!gone) return changed;
    int n = 0;
    for (int i = 0; i < t->nparts; i++)
        if (t->parts[i].start >= from && part_end(&t->parts[i]) <= to) gone[n++] = (PartRef){track, i};
    if (n > 0) changed += arr_delete_parts(s, gone, n);
    free(gone);
    return changed;
}

/* -- the automation under an audio region goes with it ------------------------------------------------------------------------------------ */

static void autoslice_free(AutoSlice *a) {
    for (int k = 0; k < AUTO_PARAMS; k++) { free(a->p[k]); a->p[k] = NULL; a->n[k] = 0; }
}

/* A copy of the points of `t` from tick t0 up to (not including) t1. */
static int autoslice_copy(const Track *t, int t0, int t1, AutoSlice *out) {
    memset(out, 0, sizeof *out);
    for (int k = 0; k < AUTO_PARAMS; k++) {
        int n = 0;
        for (int i = 0; i < t->nautom[k]; i++) if (t->autom[k][i].tick >= t0 && t->autom[k][i].tick < t1) n++;
        if (n == 0) continue;
        out->p[k] = malloc((size_t)n * sizeof *out->p[k]);
        if (!out->p[k]) { autoslice_free(out); return 0; }
        for (int i = 0; i < t->nautom[k]; i++) if (t->autom[k][i].tick >= t0 && t->autom[k][i].tick < t1) out->p[k][out->n[k]++] = t->autom[k][i];
    }
    return 1;
}

/* Take the points from tick t0 up to t1 out of `t`. */
static void autoslice_remove(Track *t, int t0, int t1) {
    for (int k = 0; k < AUTO_PARAMS; k++)
        for (int i = t->nautom[k] - 1; i >= 0; i--) if (t->autom[k][i].tick >= t0 && t->autom[k][i].tick < t1) track_auto_remove(t, k, i);
}

/* Put a slice in `t`, `shift` ticks along: what the track has in the span it covers (t0 + shift up to t1 + shift) goes first. */
static void autoslice_put(Track *t, int t0, int t1, const AutoSlice *a, int shift) {
    autoslice_remove(t, t0 + shift, t1 + shift);
    for (int k = 0; k < AUTO_PARAMS; k++)
        for (int i = 0; i < a->n[k]; i++) {
            int tick = a->p[k][i].tick + shift;
            if (tick >= 0) track_auto_set(t, k, tick, a->p[k][i].value);
        }
}

int arr_delete_parts(Song *s, const PartRef *refs, int n) {
    int count;
    PartRef *list = valid_desc(s, refs, n, &count);
    if (!list) return 0;
    for (int i = 0; i < count; i++) {
        Track *t = &s->tracks[list[i].track];
        if (t->audio) autoslice_remove(t, t->parts[list[i].part].start, part_end(&t->parts[list[i].part]));          /* an audio region's automation goes with it */
        remove_part(t, list[i].part);
    }
    free(list);
    return count;
}

/* Append a finished clone to a track; takes ownership of `clone`. Returns its index or -1. */
static int adopt(Track *t, Part *clone, int start) {
    Part *slot = track_add_part(t, start, clone->length, clone->name);
    if (!slot) { part_free(clone); return -1; }
    clone->start = start;
    *slot = *clone;
    return t->nparts - 1;
}

static int scaled(int value, double factor, int least) {
    long v = lround(value * factor);
    return v < least ? least : v > 1000000000L ? 1000000000 : (int)v;
}

/* The ticks that `secs` seconds from tick `start` of `song` span (at least 1). */
static int ticks_for_seconds(const Song *song, int start, double secs) {
    int len = (int)llround(song_tick_at(song, song_seconds_at(song, start) + secs)) - start;
    return len < 1 ? 1 : len;
}

int arr_merge_song(Song *dst, const Song *src) {
    if (dst == src) {                                            /* the arrays being read would be grown under us */
        Song copy;
        if (!song_clone(&copy, src)) return -1;
        int added = arr_merge_song(dst, &copy);
        song_free(&copy);
        return added;
    }
    double factor = src->ppqn > 0 ? (double)dst->ppqn / src->ppqn : 1.0;
    int first = dst->ntracks;
    for (int t = 0; t < src->ntracks; t++) {
        const Track *from = &src->tracks[t];
        Track *to = song_add_track(dst, from->name, from->channel);
        if (!to) goto fail;
        to->mute = from->mute;
        to->depth = from->depth;
        to->folder = from->folder;
        to->collapsed = from->collapsed;
        to->duck = from->duck; to->duck_threshold = from->duck_threshold;
        to->audio = from->audio; to->audio_mono = from->audio_mono; to->audio_invert = from->audio_invert; to->volume = from->volume; to->pan = from->pan;
        to->auto_smooth = from->auto_smooth; to->audio_delay_ms = from->audio_delay_ms; to->monitor = from->monitor; to->audio_in = from->audio_in; to->audio_out = from->audio_out;
        to->swing = from->swing;
        to->swing_grid = from->swing_grid;
        if (!track_auto_copy(to, from)) goto fail;
        for (int k = 0; k < AUTO_PARAMS; k++) for (int i = 0; i < to->nautom[k]; i++) to->autom[k][i].tick = scaled(to->autom[k][i].tick, factor, 0);       /* (another song's resolution) */
        if (to->duck.source == DUCK_TRACK) to->duck.track += first;          /* the merged tracks are appended in order, so a source stays the same track */
        for (int p = 0; p < from->nparts; p++) {
            Part clone;
            if (!part_clone(&clone, &from->parts[p])) goto fail;
            for (int i = 0; i < clone.nnotes; i++) {
                clone.notes[i].tick = scaled(clone.notes[i].tick, factor, 0);
                clone.notes[i].length = scaled(clone.notes[i].length, factor, 1);
            }
            for (int i = 0; i < clone.nevents; i++) clone.events[i].tick = scaled(clone.events[i].tick, factor, 0);
            clone.length = scaled(clone.length, factor, 1);
            if (clone.loop_len) clone.loop_len = scaled(clone.loop_len, factor, 1);
            int start = scaled(clone.start, factor, 0);
            if (from->audio) {                                       /* a region plays its file at the file's speed: it begins at the same place in the bar but lasts as long in seconds, under this song's tempo */
                const Part *was = &from->parts[p];
                clone.length = ticks_for_seconds(dst, start, song_seconds_at(src, was->start + was->length) - song_seconds_at(src, was->start));
                if (was->loop_len) clone.loop_len = ticks_for_seconds(dst, start, song_seconds_at(src, was->start + was->loop_len) - song_seconds_at(src, was->start));
            }
            if (adopt(to, &clone, start) < 0) goto fail;
        }
    }
    arr_fix_depths(dst);                                         /* (what was inside a folder in src is inside it still; the first track starts a level) */
    arr_fix_ducks(dst);
    return dst->ntracks - first;
fail:
    while (dst->ntracks > first) arr_delete_track(dst, dst->ntracks - 1);
    return -1;
}


int arr_move_parts(Song *s, const PartRef *refs, int n, int dtick, int dtrack, int copy, PartRef *out) {
    int count;
    PartRef *list = valid_desc(s, refs, n, &count);
    if (!list) return 0;
    if (count == 0) { free(list); return 0; }

    int min_start = s->tracks[list[0].track].parts[list[0].part].start, min_track = list[0].track, max_track = min_track;
    for (int i = 0; i < count; i++) {
        int start = s->tracks[list[i].track].parts[list[i].part].start;
        if (start < min_start) min_start = start;
        if (list[i].track < min_track) min_track = list[i].track;
        if (list[i].track > max_track) max_track = list[i].track;
    }
    if (min_start + dtick < 0) dtick = -min_start;                  /* nothing before tick 0 */
    if (min_track + dtrack < 0) dtrack = -min_track;                /* nor above the first track */
    int need = 0;                                                    /* a part dropped on a folder's row goes to the first track below it that is not one */
    for (int i = 0; i < count; i++) {
        int to = list[i].track + dtrack;
        while (to < s->ntracks && s->tracks[to].folder) to++;
        if (to + 1 > need) need = to + 1;
    }
    (void)max_track;
    for (int i = 0; i < count; i++) {                                /* audio regions stay on audio tracks, and notes on the others (a track that would be made is a MIDI one) */
        int to = list[i].track + dtrack;
        while (to < s->ntracks && s->tracks[to].folder) to++;
        if (s->tracks[list[i].track].audio != (to < s->ntracks && s->tracks[to].audio)) { free(list); return 0; }
    }
    if (!arr_ensure_tracks(s, need)) { free(list); return 0; }

    /* Clone first, so a failure leaves the song as it was; then drop the originals; then place. */
    Part *clones = calloc((size_t)count, sizeof *clones);
    if (!clones) { free(list); return 0; }
    for (int i = 0; i < count; i++)
        if (!part_clone(&clones[i], &s->tracks[list[i].track].parts[list[i].part])) {
            for (int j = 0; j < i; j++) part_free(&clones[j]);
            free(clones);
            free(list);
            return 0;
        }
    int src_track[count], src_start[count];
    for (int i = 0; i < count; i++) { src_track[i] = list[i].track; src_start[i] = clones[i].start; }
    AutoSlice *slices = calloc((size_t)count, sizeof *slices);                    /* an audio region takes the automation under it along (a copy leaves the original's) */
    if (!slices) { for (int i = 0; i < count; i++) part_free(&clones[i]); free(clones); free(list); return 0; }
    for (int i = 0; i < count; i++)
        if (s->tracks[src_track[i]].audio) {
            const Track *st = &s->tracks[src_track[i]];
            if (!autoslice_copy(st, src_start[i], src_start[i] + clones[i].length, &slices[i])) memset(&slices[i], 0, sizeof slices[i]);
        }
    if (!copy) arr_delete_parts(s, list, count);                                 /* (which takes the originals' automation out) */

    /* `list` is highest-first; report results in the caller's order by matching them back. */
    int placed = 0;
    PartRef *result = calloc((size_t)count, sizeof *result);
    for (int i = count - 1; i >= 0; i--) {                          /* original order within each track */
        int to = src_track[i] + dtrack;
        while (to < s->ntracks - 1 && s->tracks[to].folder) to++;
        int length = clones[i].length;
        int index = adopt(&s->tracks[to], &clones[i], src_start[i] + dtick);
        if (index >= 0 && s->tracks[to].audio) autoslice_put(&s->tracks[to], src_start[i], src_start[i] + length, &slices[i], dtick);
        if (result) result[i] = (PartRef){to, index};
        if (index >= 0) placed++;
    }
    if (out && result)
        for (int i = 0; i < n; i++) {
            out[i] = (PartRef){-1, -1};
            for (int j = 0; j < count; j++)
                if (list[j].track == refs[i].track && list[j].part == refs[i].part) out[i] = result[j];
        }
    free(result);
    for (int i = 0; i < count; i++) autoslice_free(&slices[i]);
    free(slices);
    free(clones);
    free(list);
    return placed;
}

int arr_resize_parts(Song *s, const PartRef *refs, int n, int dlength) {
    int count, changed = 0;
    PartRef *list = valid_desc(s, refs, n, &count);
    if (!list) return 0;
    for (int i = 0; i < count; i++) {
        Part *p = &s->tracks[list[i].track].parts[list[i].part];
        if (!part_is_looped(p)) p->loop_len = 0;                    /* a loop left over from an earlier shortening is gone */
        long length = (long)p->length + dlength;
        if (length < 1) length = 1;
        if (length > INT_MAX / 2) length = INT_MAX / 2;
        if ((int)length != p->length) { p->length = (int)length; changed++; }
    }
    free(list);
    return changed;
}

/* What is before a part's new start is not thrown away: it moves to the part's head (ticks before the start, negative), and dragging the start back out brings it again.
 * `cut` ticks later (positive) or earlier (negative). 0 on out-of-memory, the part untouched. */
static int note_end_of(const Note *n) { return n->tick + n->length; }

static int trim_content(Part *p, int cut) {
    if (cut > 0) {
        /* Build the new head and content first, then swap, so that running out of memory leaves the part as it was. */
        Note *notes = malloc((size_t)(p->nnotes > 0 ? p->nnotes : 1) * sizeof *notes);
        Event *events = malloc((size_t)(p->nevents > 0 ? p->nevents : 1) * sizeof *events);
        Part grown = *p;                                                          /* (its head arrays are copied up front, then added to) */
        grown.head_notes = grown.nhead_notes ? malloc((size_t)p->nhead_notes * sizeof *grown.head_notes) : NULL;
        grown.head_events = grown.nhead_events ? malloc((size_t)p->nhead_events * sizeof *grown.head_events) : NULL;
        if (!notes || !events || (p->nhead_notes && !grown.head_notes) || (p->nhead_events && !grown.head_events)) goto fail;
        if (p->nhead_notes) memcpy(grown.head_notes, p->head_notes, (size_t)p->nhead_notes * sizeof *grown.head_notes);
        if (p->nhead_events) memcpy(grown.head_events, p->head_events, (size_t)p->nhead_events * sizeof *grown.head_events);
        grown.chead_notes = grown.nhead_notes; grown.chead_events = grown.nhead_events;
        for (int j = 0; j < grown.nhead_notes; j++) grown.head_notes[j].tick -= cut;           /* what was cut before is further back now */
        for (int j = 0; j < grown.nhead_events; j++) grown.head_events[j].tick -= cut;
        int k = 0;
        for (int j = 0; j < p->nnotes; j++) {
            Note nt = p->notes[j];
            if (note_end_of(&nt) <= cut) {                                        /* wholly before the new start: kept at the head */
                nt.tick -= cut;
                if (!part_add_head_note(&grown, nt)) goto fail;
                continue;
            }
            if (nt.tick < cut) {                                                  /* across it: what is left of it stays, and the whole of it is kept at the head, to be put back */
                Note whole = nt;
                whole.tick -= cut;
                whole.channel |= HEAD_SPLIT;
                int known = 0;                                                    /* (already kept whole from an earlier cut: this was only its tail) */
                for (int m = 0; m < grown.nhead_notes && !known; m++) {
                    const Note *h = &grown.head_notes[m];
                    known = (h->channel & HEAD_SPLIT) && h->pitch == whole.pitch && (h->channel & 0x0F) == (whole.channel & 0x0F) && h->tick + h->length == whole.tick + whole.length && h->tick <= whole.tick;
                }
                if (!known && !part_add_head_note(&grown, whole)) goto fail;
                nt.length -= cut - nt.tick;
                nt.tick = 0;
            } else nt.tick -= cut;
            notes[k++] = nt;
        }
        int ke = 0;
        for (int j = 0; j < p->nevents; j++) {
            Event e = p->events[j];
            if (e.tick < cut) { e.tick -= cut; if (!part_add_head_event(&grown, e)) goto fail; continue; }
            e.tick -= cut;
            events[ke++] = e;
        }
        free(p->notes); free(p->events); free(p->head_notes); free(p->head_events);
        p->cnotes = p->nnotes > 0 ? p->nnotes : 1;                                  /* (the room they were made with) */
        p->cevents = p->nevents > 0 ? p->nevents : 1;
        p->notes = notes; p->nnotes = k;
        p->events = events; p->nevents = ke;
        p->head_notes = grown.head_notes; p->nhead_notes = grown.nhead_notes; p->chead_notes = grown.chead_notes;
        p->head_events = grown.head_events; p->nhead_events = grown.nhead_events; p->chead_events = grown.chead_events;
        return 1;
    fail:
        free(notes); free(events); free(grown.head_notes); free(grown.head_events);
        return 0;
    }
    /* Earlier: what is held shifts later, and the head comes back into view as far as the new start reaches. */
    int e = -cut;
    for (int j = 0; j < p->nnotes; j++) p->notes[j].tick += e;
    for (int j = 0; j < p->nevents; j++) p->events[j].tick += e;
    int keep = 0;
    for (int j = 0; j < p->nhead_notes; j++) {
        Note h = p->head_notes[j];
        h.tick += e;                                                              /* where it is in the part now */
        int split = (h.channel & HEAD_SPLIT) != 0;
        h.channel &= 0x0F;
        int tail = -1;                                                            /* the visible rest of a note that was cut across: same end, same pitch and channel, starting after it */
        if (split)
            for (int m = 0; m < p->nnotes; m++) {
                const Note *v = &p->notes[m];
                if (v->pitch == h.pitch && v->channel == h.channel && note_end_of(v) == note_end_of(&h) && v->tick > h.tick) { tail = m; break; }
            }
        if (h.tick >= 0) {                                                        /* the whole of it is back in view */
            if (tail >= 0) {                                                      /* put the original back where its tail was (keeping the velocity it has now) */
                Note put = h;
                put.velocity = p->notes[tail].velocity;
                p->notes[tail] = put;
            } else {
                Note put = h;
                if (split && note_end_of(&h) > e) put.length = e - put.tick;       /* its tail was changed or is gone: only what was before the old start comes back */
                if (put.length > 0 && !part_add_note(p, put)) return 0;
            }
            continue;
        }
        if (note_end_of(&h) > 0) {                                                /* across the new start: the part of it in view */
            if (tail >= 0) {
                p->notes[tail].length = note_end_of(&p->notes[tail]);
                p->notes[tail].tick = 0;
            } else if (!part_add_note(p, (Note){0, note_end_of(&h), h.pitch, h.velocity, h.channel})) return 0;
            h.channel |= HEAD_SPLIT;                                              /* and the whole of it stays at the head */
            p->head_notes[keep++] = h;
            continue;
        }
        p->head_notes[keep++] = h;                                                /* still wholly before the start */
    }
    p->nhead_notes = keep;
    keep = 0;
    for (int j = 0; j < p->nhead_events; j++) {
        Event ev = p->head_events[j];
        ev.tick += e;
        if (ev.tick >= 0) { if (!part_add_event(p, ev)) return 0; continue; }
        p->head_events[keep++] = ev;
    }
    p->nhead_events = keep;
    return 1;
}

int arr_trim_parts(Song *s, const PartRef *refs, int n, int dstart) {
    int count, changed = 0;
    PartRef *list = valid_desc(s, refs, n, &count);
    if (!list) return 0;
    for (int i = 0; i < count; i++) {
        Part *p = &s->tracks[list[i].track].parts[list[i].part];
        long d = dstart;
        if (d < -p->start) d = -p->start;
        int looped = part_is_looped(p);
        if (d > (looped ? p->loop_len : p->length) - 1) d = (looped ? p->loop_len : p->length) - 1;      /* a loop's pattern keeps at least a tick */
        if (s->tracks[list[i].track].audio) {                          /* an audio region: its start moves through the file, and cannot go before the file's own start; a loop's start is the pattern's, which shortens or grows with it */
            double base = song_seconds_at(s, p->start);
            if (p->file_offset_us + (song_seconds_at(s, p->start + (int)d) - base) * 1e6 < 0) {
                long lowest = (long)ceil(song_tick_at(s, base - (double)p->file_offset_us / 1e6) - 1e-9);
                if (d < lowest - p->start) d = lowest - p->start;
            }
            if (d == 0) continue;
            double us = (double)p->file_offset_us + (song_seconds_at(s, p->start + (int)d) - base) * 1e6;
            p->file_offset_us = us < 0 ? 0 : (int64_t)llround(us);
            p->start += (int)d;
            p->length -= (int)d;
            if (looped) p->loop_len -= (int)d;
            changed++;
            continue;
        }
        if (d == 0) continue;
        if (!looped) p->loop_len = 0;                                           /* (a looped part keeps its loop: the pattern is trimmed with its start) */
        int cut = (int)d;
        if (!trim_content(p, cut)) continue;                                      /* (out of memory: the part is as it was) */
        p->start += cut;
        p->length -= cut;
        if (looped) p->loop_len -= cut;
        changed++;
    }
    free(list);
    return changed;
}

int arr_set_loop_len(Song *s, const PartRef *refs, int n, int dloop) {
    int count, changed = 0;
    PartRef *list = valid_desc(s, refs, n, &count);
    if (!list) return 0;
    for (int i = 0; i < count; i++) {
        Part *p = &s->tracks[list[i].track].parts[list[i].part];
        if (!part_is_looped(p)) continue;                                      /* only a loop has a seam */
        long loop = (long)p->loop_len + dloop;
        if (loop < 1) loop = 1;
        if (loop > INT_MAX / 4) loop = INT_MAX / 4;
        if (loop == p->loop_len) continue;
        p->loop_len = (int)loop;
        if (p->length <= loop) p->length = (int)loop + 1;                      /* pushed past the end, the end goes on with it: it is still a loop */
        changed++;
    }
    free(list);
    return changed;
}

int arr_loop_parts(Song *s, const PartRef *refs, int n, int dlength) {
    int count, changed = 0;
    PartRef *list = valid_desc(s, refs, n, &count);
    if (!list) return 0;
    for (int i = 0; i < count; i++) {
        Part *p = &s->tracks[list[i].track].parts[list[i].part];
        long length = (long)p->length + dlength;
        long least = part_is_looped(p) ? p->loop_len : p->length;                 /* the loop handle never cuts into the pattern */
        if (length < least) length = least;
        if (length > INT_MAX / 2) length = INT_MAX / 2;
        if (length > p->length && !part_is_looped(p)) p->loop_len = p->length;      /* what it was is what repeats */
        else if (length <= p->length && !part_is_looped(p)) p->loop_len = 0;
        if ((int)length != p->length) { p->length = (int)length; changed++; }
    }
    free(list);
    return changed;
}

int arr_unloop_parts(Song *s, const PartRef *refs, int n) {
    int count, done = 0;
    PartRef *list = valid_desc(s, refs, n, &count);
    if (!list) return 0;
    for (int i = 0; i < count; i++) {
        Part *p = &s->tracks[list[i].track].parts[list[i].part];
        if (!part_is_looped(p)) continue;
        if (!part_flatten(p)) { free(list); return -1; }
        done++;
    }
    free(list);
    return done;
}

int arr_mute_parts(Song *s, const PartRef *refs, int n, int mode) {
    int count, changed = 0;
    PartRef *list = valid_desc(s, refs, n, &count);
    if (!list) return 0;
    if (mode < 0) {
        mode = 0;
        for (int i = 0; i < count; i++) if (!s->tracks[list[i].track].parts[list[i].part].mute) mode = 1;
    }
    for (int i = 0; i < count; i++) {
        Part *p = &s->tracks[list[i].track].parts[list[i].part];
        if ((p->mute != 0) != (mode != 0)) { p->mute = mode != 0; changed++; }
    }
    free(list);
    return changed;
}

int arr_repeat_parts(Song *s, const PartRef *refs, int n, int copies) {
    int count, added = 0;
    if (copies < 1) return 0;
    PartRef *list = valid_desc(s, refs, n, &count);
    if (!list) return 0;
    for (int i = 0; i < count; i++) {
        Track *t = &s->tracks[list[i].track];
        int start = t->parts[list[i].part].start, length = t->parts[list[i].part].length;
        AutoSlice slice;
        memset(&slice, 0, sizeof slice);
        if (t->audio && !autoslice_copy(t, start, start + length, &slice)) memset(&slice, 0, sizeof slice);
        for (int c = 1; c <= copies; c++) {
            Part clone;
            if (!part_clone(&clone, &t->parts[list[i].part])) { autoslice_free(&slice); goto done; }
            if (adopt(t, &clone, start + c * length) < 0) { autoslice_free(&slice); goto done; }     /* adopt frees the clone on failure */
            if (t->audio) autoslice_put(t, start, start + length, &slice, c * length);
            added++;
        }
        autoslice_free(&slice);
    }
done:
    free(list);
    return added;
}

int arr_split_parts(Song *s, const PartRef *refs, int n, int tick) {
    int count, split = 0;
    PartRef *list = valid_desc(s, refs, n, &count);
    if (!list) return 0;
    for (int i = 0; i < count; i++) {
        Track *t = &s->tracks[list[i].track];
        Part *left = &t->parts[list[i].part];
        int cut = tick - left->start;
        if (cut <= 0 || cut >= left->length) continue;
        if (t->audio) {                                              /* an audio region: the right half begins further into the same file */
            if (part_is_looped(left)) continue;
            Part right;
            memset(&right, 0, sizeof right);
            right.start = tick;
            right.length = left->length - cut;
            right.mute = left->mute;
            memcpy(right.name, left->name, sizeof right.name);
            memcpy(right.file, left->file, sizeof right.file);
            right.gain = left->gain;
            right.fade_out_us = left->fade_out_us; right.fade_out_curve = left->fade_out_curve;        /* the end keeps its fade-out, and the cut ends the left one with no fade-out (the little click guard stays) */
            right.file_offset_us = left->file_offset_us + (int64_t)llround((song_seconds_at(s, tick) - song_seconds_at(s, left->start)) * 1e6);
            right.play = left->play;
            if (adopt(t, &right, tick) < 0) break;
            left = &t->parts[list[i].part];
            left->length = cut;
            left->fade_out_us = 0; left->fade_out_curve = 0;
            split++;
            continue;
        }
        if (part_is_looped(left) && !part_flatten(left)) break;      /* a loop is cut into real notes first */
        Part right;
        memset(&right, 0, sizeof right);
        right.start = tick;
        right.length = left->length - cut;
        right.mute = left->mute;
        memcpy(right.name, left->name, sizeof right.name);
        /* Build the right part first, touching nothing in the left: if memory runs out, the part is as it was. */
        int ok = 1;
        for (int j = 0; j < left->nnotes && ok; j++)
            if (left->notes[j].tick >= cut) {
                Note note = left->notes[j];
                note.tick -= cut;
                ok = part_add_note(&right, note);
            }
        for (int j = 0; j < left->nevents && ok; j++)
            if (left->events[j].tick >= cut) {
                Event e = left->events[j];
                e.tick -= cut;
                ok = part_add_event(&right, e);
            }
        if (!ok) { part_free(&right); break; }
        if (adopt(t, &right, tick) < 0) break;                       /* the right part exists before the left is touched... */
        left = &t->parts[list[i].part];                              /* ...and adding may have moved the array */
        int keep = 0;
        for (int j = 0; j < left->nnotes; j++) if (left->notes[j].tick < cut) left->notes[keep++] = left->notes[j];
        left->nnotes = keep;
        keep = 0;
        for (int j = 0; j < left->nevents; j++) if (left->events[j].tick < cut) left->events[keep++] = left->events[j];
        left->nevents = keep;
        left->length = cut;
        split++;
    }
    free(list);
    return split;
}

int arr_glue_parts(Song *s, const PartRef *refs, int n) {
    int count, absorbed = 0;
    PartRef *list = valid_desc(s, refs, n, &count);
    if (!list) return 0;
    /* `list` is sorted by track, highest first; handle one track's run at a time. */
    for (int i = 0; i < count;) {
        int j = i;
        while (j < count && list[j].track == list[i].track) j++;
        int run = j - i;
        Track *t = &s->tracks[list[i].track];
        if (run >= 2 && !t->audio) {                                  /* (audio regions are not glued) */
            int base = list[i].part;                                  /* the earliest-starting becomes the result */
            for (int k = i; k < j; k++)
                if (t->parts[list[k].part].start < t->parts[base].start) base = list[k].part;
            Part *b = &t->parts[base];
            for (int k = i; k < j; k++)                               /* joined parts keep only what they played, loops made real */
                if (!part_flatten(&t->parts[list[k].part])) goto done;
            int end = b->start + b->length;
            for (int k = i; k < j; k++) {
                if (list[k].part == base) continue;
                Part *o = &t->parts[list[k].part];
                int offset = o->start - b->start;
                for (int m = 0; m < o->nnotes; m++) {
                    Note note = o->notes[m];
                    note.tick += offset;
                    if (!part_add_note(b, note)) goto done;
                }
                for (int m = 0; m < o->nevents; m++) {
                    Event e = o->events[m];
                    e.tick += offset;
                    if (!part_add_event(b, e)) goto done;
                }
                if (o->start + o->length > end) end = o->start + o->length;
                absorbed++;
            }
            b->length = end - b->start;
            int all_muted = 1;                                        /* the result is muted only if everything in it was */
            for (int k = i; k < j; k++) if (!t->parts[list[k].part].mute) all_muted = 0;
            b->mute = all_muted;
            for (int k = i; k < j; k++)                               /* highest first: indices stay valid */
                if (list[k].part != base) remove_part(t, list[k].part);
        }
        i = j;
    }
done:
    free(list);
    return absorbed;
}

int arr_crossfade_touching(Song *s, const PartRef *refs, int n, int us, double (*file_seconds)(void *ud, const char *name), void *ud) {
    if (us < 1000) us = 1000;
    if (us > 1000000) us = 1000000;
    int count, done = 0;
    PartRef *list = valid_desc(s, refs, n, &count);                      /* highest track first, and within a track highest index first */
    if (!list) return 0;
    for (int i = 0; i < count;) {
        int j = i;
        while (j < count && list[j].track == list[i].track) j++;
        Track *t = &s->tracks[list[i].track];
        if (t->audio) {
            int idx[256], m = 0;                                          /* (a track's selected regions: more than this are not looked at) */
            for (int k = i; k < j && m < 256; k++) {
                const Part *q = &t->parts[list[k].part];
                if (q->file[0] && !part_is_looped(q)) idx[m++] = list[k].part;
            }
            for (int a = 1; a < m; a++) {                                  /* in time order */
                int v = idx[a], b = a - 1;
                while (b >= 0 && t->parts[idx[b]].start > t->parts[v].start) { idx[b + 1] = idx[b]; b--; }
                idx[b + 1] = v;
            }
            for (int k = 0; k + 1 < m; k++) {
                Part *first = &t->parts[idx[k]], *next = &t->parts[idx[k + 1]];
                if (part_end(first) != next->start) continue;               /* they do not touch */
                double first_us = (song_seconds_at(s, part_end(first)) - song_seconds_at(s, first->start)) * 1e6;
                double next_us = (song_seconds_at(s, part_end(next)) - song_seconds_at(s, next->start)) * 1e6;
                double have = file_seconds ? file_seconds(ud, first->file) * 1e6 : 0.0;
                double spare = have - ((double)first->file_offset_us + first_us);          /* the file's material past where the first region ends */
                double overlap = (double)us;
                if (overlap > spare) overlap = spare;
                if (overlap > next_us) overlap = next_us;
                if (overlap >= 1000.0) {
                    int end = (int)llround(song_tick_at(s, song_seconds_at(s, part_end(first)) + overlap / 1e6));
                    if (end > part_end(first)) first->length = end - first->start;
                    first->fade_out_us = next->fade_in_us = (int)overlap;
                    first->fade_out_curve = next->fade_in_curve = FADE_EQUAL_POWER;
                } else {                                                   /* nothing to run on into: a short fade out and in, to dip through rather than click */
                    double f = (double)us < first_us ? (double)us : first_us;
                    if (f > next_us) f = next_us;
                    first->fade_out_us = next->fade_in_us = (int)f;
                    first->fade_out_curve = next->fade_in_curve = FADE_LINEAR;
                }
                done++;
            }
        }
        i = j;
    }
    free(list);
    return done;
}

int arr_merge_target(const Song *s, PartRef src, int track, int dtick) {
    if (src.track < 0 || src.track >= s->ntracks || src.part < 0 || src.part >= s->tracks[src.track].nparts) return -1;
    if (track < 0 || track >= s->ntracks || s->tracks[track].audio || s->tracks[track].folder || s->tracks[src.track].audio) return -1;
    const Part *p = &s->tracks[src.track].parts[src.part];
    long middle = (long)p->start + dtick + p->length / 2;
    const Track *t = &s->tracks[track];
    for (int j = t->nparts - 1; j >= 0; j--) {                     /* the later one, if two overlap: it is drawn on top */
        if (track == src.track && j == src.part) continue;
        if (middle >= t->parts[j].start && middle < part_end(&t->parts[j])) return j;
    }
    return -1;
}

int arr_merge_part(Song *s, PartRef src, int dst_track, int dst_part, int dtick, int replace) {
    if (src.track < 0 || src.track >= s->ntracks || src.part < 0 || src.part >= s->tracks[src.track].nparts) return 0;
    if (dst_track < 0 || dst_track >= s->ntracks || dst_part < 0 || dst_part >= s->tracks[dst_track].nparts) return 0;
    if (s->tracks[src.track].audio || s->tracks[dst_track].audio || s->tracks[dst_track].folder) return 0;
    if (src.track == dst_track && src.part == dst_part) return 0;
    Part from;
    if (!part_clone(&from, &s->tracks[src.track].parts[src.part])) return 0;
    Part *to = &s->tracks[dst_track].parts[dst_part];
    if (!part_flatten(&from) || !part_flatten(to)) { part_free(&from); return 0; }
    int start = from.start + dtick;
    if (start < 0) start = 0;
    if (start < to->start) {                                         /* it begins before the target: the target grows to the left, its own content staying where it is in time */
        int grow = to->start - start;
        for (int i = 0; i < to->nnotes; i++) to->notes[i].tick += grow;
        for (int i = 0; i < to->nevents; i++) to->events[i].tick += grow;
        to->length += grow;
        to->start = start;
    }
    int end = start + from.length;
    if (end > part_end(to)) to->length = end - to->start;
    int offset = start - to->start;
    if (replace) {                                                   /* what the target has where the source lands goes first */
        int k = 0;
        for (int i = 0; i < to->nnotes; i++) if (to->notes[i].tick < offset || to->notes[i].tick >= offset + from.length) to->notes[k++] = to->notes[i];
        to->nnotes = k;
        k = 0;
        for (int i = 0; i < to->nevents; i++) if (to->events[i].tick < offset || to->events[i].tick >= offset + from.length) to->events[k++] = to->events[i];
        to->nevents = k;
    }
    int ok = 1;
    for (int i = 0; i < from.nnotes && ok; i++) { Note n = from.notes[i]; n.tick += offset; ok = part_add_note(to, n); }
    for (int i = 0; i < from.nevents && ok; i++) { Event e = from.events[i]; e.tick += offset; ok = part_add_event(to, e); }
    part_free(&from);
    return ok;
}

/* -- clipboard ------------------------------------------------------------------------------ */

void clip_free(Clip *c) {
    for (int i = 0; i < c->n; i++) { part_free(&c->items[i].part); autoslice_free(&c->items[i].autom); }
    free(c->items);
    memset(c, 0, sizeof *c);
}

int clip_copy(Clip *c, const Song *s, const PartRef *refs, int n) {
    int count;
    PartRef *list = valid_desc(s, refs, n, &count);
    if (!list) return 0;
    Clip next;
    memset(&next, 0, sizeof next);
    next.items = calloc((size_t)(count > 0 ? count : 1), sizeof *next.items);
    if (!next.items) { free(list); return 0; }
    for (int i = count - 1; i >= 0; i--) {                            /* ascending: the order they sit in */
        ClipItem *item = &next.items[next.n];
        if (!part_clone(&item->part, &s->tracks[list[i].track].parts[list[i].part])) { clip_free(&next); free(list); return 0; }
        item->track = list[i].track;
        if (s->tracks[item->track].audio && !autoslice_copy(&s->tracks[item->track], item->part.start, part_end(&item->part), &item->autom)) { part_free(&item->part); clip_free(&next); free(list); return 0; }
        if (next.n == 0 || item->track < next.min_track) next.min_track = item->track;
        if (next.n == 0 || item->part.start < next.min_start) next.min_start = item->part.start;
        next.n++;
    }
    free(list);
    clip_free(c);
    *c = next;
    return 1;
}

int clip_paste(const Clip *c, Song *s, int tick, int track, PartRef *out) {
    if (c->n == 0 || track < 0) return 0;
    int top = track;
    for (int i = 0; i < c->n; i++) if (track + c->items[i].track - c->min_track > top) top = track + c->items[i].track - c->min_track;
    if (!arr_ensure_tracks(s, top + 1)) return 0;
    int placed = 0;
    for (int i = 0; i < c->n; i++) {
        Part clone;
        if (!part_clone(&clone, &c->items[i].part)) break;
        int to = track + c->items[i].track - c->min_track;
        int shift = tick - c->min_start;
        int index = adopt(&s->tracks[to], &clone, tick + c->items[i].part.start - c->min_start);
        if (index >= 0 && s->tracks[to].audio) autoslice_put(&s->tracks[to], c->items[i].part.start, part_end(&c->items[i].part), &c->items[i].autom, shift);
        if (out) out[i] = (PartRef){to, index};
        if (index >= 0) placed++;
    }
    return placed;
}
