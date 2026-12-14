#include "drummap.h"

#include <stdlib.h>
#include <string.h>

#include "drums.h"

static void copy_name(char *dst, const char *src) {
    size_t n = src ? strlen(src) : 0;
    if (n >= DRUM_NAME_MAX) n = DRUM_NAME_MAX - 1;
    if (n) memcpy(dst, src, n);
    dst[n] = 0;
}

static int note_ok(int v) { return v >= 0 && v <= 127; }
static int channel_ok(int c) { return c >= -1 && c <= 15; }

int drum_map_find(const DrumMap *m, int in) {
    for (int i = 0; i < m->n; i++) if (m->sound[i].in == in) return i;
    return -1;
}

int drum_map_add(DrumMap *m, int in, int out, int channel, const char *name) {
    if (m->n >= DRUM_MAP_MAX || !note_ok(in) || !note_ok(out) || !channel_ok(channel) || drum_map_find(m, in) >= 0) return -1;
    DrumSound *s = &m->sound[m->n];
    s->in = (uint8_t)in;
    s->out = (uint8_t)out;
    s->channel = (int8_t)channel;
    copy_name(s->name, name);
    return m->n++;
}

void drum_map_name(DrumMap *m, int index, const char *name) {
    if (index >= 0 && index < m->n) copy_name(m->sound[index].name, name);
}

int drum_map_aim(DrumMap *m, int index, int out, int channel) {
    if (index < 0 || index >= m->n || !note_ok(out) || !channel_ok(channel)) return 0;
    m->sound[index].out = (uint8_t)out;
    m->sound[index].channel = (int8_t)channel;
    return 1;
}

void drum_map_standard(DrumMap *m) {
    memset(m, 0, sizeof *m);
    for (int i = 0; i < DRUMS_COUNT; i++) {
        char buf[16];
        drum_map_add(m, DRUMS_FIRST + i, DRUMS_FIRST + i, -1, drums_name_for(DRUMS_FIRST + i, buf, sizeof buf));
    }
}

/* Note off, note on and polyphonic aftertouch name a note in their first data byte. */
static int names_a_note(const Event *e) {
    int high = e->b[0] & 0xF0;
    return e->len == 3 && (high == 0x80 || high == 0x90 || high == 0xA0);
}

int drum_map_apply(const DrumMap *m, Event *e) {
    if (!names_a_note(e)) return 0;
    int i = drum_map_find(m, e->b[1]);
    if (i < 0) return 0;
    const DrumSound *s = &m->sound[i];
    e->b[1] = s->out;
    if (s->channel >= 0) e->b[0] = (uint8_t)((e->b[0] & 0xF0) | s->channel);
    return 1;
}

static void each_drum_part(Song *s, void (*fn)(Part *, void *), void *ud) {
    for (int t = 0; t < s->ntracks; t++)
        if (s->tracks[t].drum)
            for (int p = 0; p < s->tracks[t].nparts; p++) fn(&s->tracks[t].parts[p], ud);
}

static void move_pitch(Part *p, void *ud) {
    const int *pair = ud;
    for (int i = 0; i < p->nnotes; i++) if (p->notes[i].pitch == pair[0]) p->notes[i].pitch = (uint8_t)pair[1];
    for (int i = 0; i < p->nevents; i++) {
        Event *e = &p->events[i];
        if (names_a_note(e) && e->b[1] == pair[0]) e->b[1] = (uint8_t)pair[1];
    }
}

int drum_retarget_input(Song *s, int index, int new_in) {
    DrumMap *m = &s->drum_map;
    if (index < 0 || index >= m->n || !note_ok(new_in)) return 0;
    int old_in = m->sound[index].in;
    if (new_in == old_in) return 1;
    if (drum_map_find(m, new_in) >= 0) return 0;
    int pair[2] = {old_in, new_in};
    each_drum_part(s, move_pitch, pair);
    m->sound[index].in = (uint8_t)new_in;
    return 1;
}

int drum_track_to_midi(Song *s, int track, int use_output) {
    if (track < 0 || track >= s->ntracks) return 0;
    Track *t = &s->tracks[track];
    if (use_output) {
        /* Flatten first, on copies: a loop becomes real notes, and a failure leaves every part as it was. */
        Part *flat = calloc((size_t)(t->nparts ? t->nparts : 1), sizeof *flat);
        if (!flat) return 0;
        for (int p = 0; p < t->nparts; p++) {
            if (!part_clone(&flat[p], &t->parts[p]) || !part_flatten(&flat[p])) {
                for (int k = 0; k <= p; k++) part_free(&flat[k]);
                free(flat);
                return 0;
            }
        }
        for (int p = 0; p < t->nparts; p++) {
            Part *part = &flat[p];
            for (int i = 0; i < part->nnotes; i++) {
                Note *n = &part->notes[i];
                int k = drum_map_find(&s->drum_map, n->pitch);
                if (k < 0) continue;
                n->pitch = s->drum_map.sound[k].out;
                if (s->drum_map.sound[k].channel >= 0) n->channel = (uint8_t)s->drum_map.sound[k].channel;
            }
            for (int i = 0; i < part->nevents; i++) drum_map_apply(&s->drum_map, &part->events[i]);
            part_free(&t->parts[p]);
            t->parts[p] = *part;
        }
        free(flat);
    }
    t->drum = 0;
    return 1;
}
