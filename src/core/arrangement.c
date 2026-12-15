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

int arr_delete_track(Song *s, int track) {
    if (track < 0 || track >= s->ntracks) return 0;
    track_free(&s->tracks[track]);
    memmove(&s->tracks[track], &s->tracks[track + 1], (size_t)(s->ntracks - track - 1) * sizeof *s->tracks);
    s->ntracks--;
    memset(&s->tracks[s->ntracks], 0, sizeof *s->tracks);
    return 1;
}

int arr_move_track(Song *s, int from, int to) {
    if (from < 0 || from >= s->ntracks || to < 0 || to >= s->ntracks) return -1;
    if (from == to) return to;
    Track moving = s->tracks[from];
    if (from < to) memmove(&s->tracks[from], &s->tracks[from + 1], (size_t)(to - from) * sizeof *s->tracks);
    else memmove(&s->tracks[to + 1], &s->tracks[to], (size_t)(from - to) * sizeof *s->tracks);
    s->tracks[to] = moving;
    return to;
}

int arr_duplicate_track(Song *s, int track) {
    if (track < 0 || track >= s->ntracks) return -1;
    char name[NAME_MAX_LEN];
    snprintf(name, sizeof name, "%.*s copy", NAME_MAX_LEN - 6, s->tracks[track].name);
    if (!song_add_track(s, name, s->tracks[track].channel)) return -1;
    Track *copy = &s->tracks[s->ntracks - 1], *src = &s->tracks[track];   /* the add may have moved the array */
    copy->mute = src->mute;
    copy->drum = src->drum;                                  /* what makes it the same kind of track: the drum map, play parameters, output, swing and delay */
    copy->play = src->play;
    copy->swing = src->swing;
    copy->latency_ms = src->latency_ms;
    memcpy(copy->port, src->port, sizeof copy->port);
    memcpy(copy->input, src->input, sizeof copy->input);
    for (int i = 0; i < src->nparts; i++) {
        Part *p = track_add_part(copy, src->parts[i].start, src->parts[i].length, src->parts[i].name);
        Part clone;
        if (!p || !part_clone(&clone, &src->parts[i])) { arr_delete_track(s, s->ntracks - 1); return -1; }
        *p = clone;
    }
    int last = s->ntracks - 1;
    return arr_move_track(s, last, track + 1);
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

int arr_delete_parts(Song *s, const PartRef *refs, int n) {
    int count;
    PartRef *list = valid_desc(s, refs, n, &count);
    if (!list) return 0;
    for (int i = 0; i < count; i++) remove_part(&s->tracks[list[i].track], list[i].part);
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
            if (adopt(to, &clone, scaled(clone.start, factor, 0)) < 0) goto fail;
        }
    }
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
    if (!arr_ensure_tracks(s, max_track + dtrack + 1)) { free(list); return 0; }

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
    if (!copy) arr_delete_parts(s, list, count);

    /* `list` is highest-first; report results in the caller's order by matching them back. */
    int placed = 0;
    PartRef *result = calloc((size_t)count, sizeof *result);
    for (int i = count - 1; i >= 0; i--) {                          /* original order within each track */
        int to = src_track[i] + dtrack;
        int index = adopt(&s->tracks[to], &clones[i], src_start[i] + dtick);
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

int arr_trim_parts(Song *s, const PartRef *refs, int n, int dstart) {
    int count, changed = 0;
    PartRef *list = valid_desc(s, refs, n, &count);
    if (!list) return 0;
    for (int i = 0; i < count; i++) {
        Part *p = &s->tracks[list[i].track].parts[list[i].part];
        long d = dstart;
        if (d < -p->start) d = -p->start;
        if (d > p->length - 1) d = p->length - 1;
        if (d == 0) continue;
        if (part_is_looped(p) && !part_flatten(p)) continue;
        if (!part_is_looped(p)) p->loop_len = 0;
        int cut = (int)d, k = 0;
        for (int j = 0; j < p->nnotes; j++) {
            Note nt = p->notes[j];
            if (cut > 0 && note_end(&nt) <= cut) continue;                        /* wholly before the new start */
            if (nt.tick < cut) { nt.length -= cut - nt.tick; nt.tick = 0; }       /* across it: what is left of it */
            else nt.tick -= cut;
            p->notes[k++] = nt;
        }
        p->nnotes = k;
        k = 0;
        for (int j = 0; j < p->nevents; j++) {
            Event e = p->events[j];
            if (e.tick < cut) continue;
            e.tick -= cut;
            p->events[k++] = e;
        }
        p->nevents = k;
        p->start += cut;
        p->length -= cut;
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
        for (int c = 1; c <= copies; c++) {
            Part clone;
            if (!part_clone(&clone, &t->parts[list[i].part])) goto done;
            if (adopt(t, &clone, start + c * length) < 0) goto done;     /* adopt frees the clone on failure */
            added++;
        }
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
        if (run >= 2) {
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

/* -- clipboard ------------------------------------------------------------------------------ */

void clip_free(Clip *c) {
    for (int i = 0; i < c->n; i++) part_free(&c->items[i].part);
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
        int index = adopt(&s->tracks[to], &clone, tick + c->items[i].part.start - c->min_start);
        if (out) out[i] = (PartRef){to, index};
        if (index >= 0) placed++;
    }
    return placed;
}
