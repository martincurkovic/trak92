#include "eventlist.h"

#include "bars.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { Row row; int seq; } Item;

static int cmp(const void *a, const void *b) {
    const Item *x = a, *y = b;
    if (x->row.tick != y->row.tick) return x->row.tick < y->row.tick ? -1 : 1;
    if (x->row.track != y->row.track) return x->row.track < y->row.track ? -1 : 1;
    return (x->seq > y->seq) - (x->seq < y->seq);                  /* stable */
}

int eventlist_class(const Song *song, const Row *row) {
    if (eventlist_note(song, row)) return LIST_NOTES;
    const Event *e = eventlist_event(song, row);
    if (!e) return 0;
    switch (e->b[0] & 0xF0) {
    case 0xB0: return LIST_CONTROLLERS;
    case 0xE0: return LIST_BEND;
    case 0xA0: case 0xD0: return LIST_PRESSURE;
    case 0xC0: return LIST_PROGRAM;
    default: return LIST_OTHER;
    }
}

int eventlist_build(const Song *song, Row **out, int *n) {
    *out = NULL;
    *n = 0;
    int total = 0;
    for (int t = 0; t < song->ntracks; t++)
        for (int p = 0; p < song->tracks[t].nparts; p++)
            total += song->tracks[t].parts[p].nnotes + song->tracks[t].parts[p].nevents;
    if (total == 0) return 1;
    Item *items = malloc((size_t)total * sizeof *items);
    if (!items) return 0;
    int k = 0;
    for (int t = 0; t < song->ntracks; t++)
        for (int p = 0; p < song->tracks[t].nparts; p++) {
            const Part *part = &song->tracks[t].parts[p];
            for (int i = 0; i < part->nnotes; i++, k++)
                items[k] = (Item){{t, p, ROW_NOTE, i, part->start + part->notes[i].tick}, k};
            for (int i = 0; i < part->nevents; i++, k++)
                items[k] = (Item){{t, p, ROW_EVENT, i, part->start + part->events[i].tick}, k};
        }
    qsort(items, (size_t)total, sizeof *items, cmp);
    Row *rows = malloc((size_t)total * sizeof *rows);
    if (!rows) { free(items); return 0; }
    for (int i = 0; i < total; i++) rows[i] = items[i].row;
    free(items);
    *out = rows;
    *n = total;
    return 1;
}

static const Part *part_of(const Song *s, const Row *r);

int eventlist_build_filtered(const Song *song, int hidden, Row **out, int *n) {
    if (!eventlist_build(song, out, n)) return 0;
    if (!(hidden & LIST_ALL_KINDS)) return 1;
    int kept = 0;
    for (int i = 0; i < *n; i++)
        if (!(eventlist_class(song, &(*out)[i]) & hidden)) (*out)[kept++] = (*out)[i];
    *n = kept;
    if (kept == 0) { free(*out); *out = NULL; }
    return 1;
}

static const Part *part_of(const Song *s, const Row *r) {
    if (r->track < 0 || r->track >= s->ntracks) return NULL;
    const Track *t = &s->tracks[r->track];
    if (r->part < 0 || r->part >= t->nparts) return NULL;
    return &t->parts[r->part];
}

const Note *eventlist_note(const Song *s, const Row *r) {
    const Part *p = part_of(s, r);
    if (!p || r->kind != ROW_NOTE || r->index < 0 || r->index >= p->nnotes) return NULL;
    return &p->notes[r->index];
}

const Event *eventlist_event(const Song *s, const Row *r) {
    const Part *p = part_of(s, r);
    if (!p || r->kind != ROW_EVENT || r->index < 0 || r->index >= p->nevents) return NULL;
    return &p->events[r->index];
}

void eventlist_note_name(int pitch, char *out, int size) {
    static const char *const names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    int octave = pitch / 12 - 1;
    snprintf(out, (size_t)size, "%s%d", names[((pitch % 12) + 12) % 12], octave);
}

void eventlist_position_text(const Song *song, int tick, char *out, int size) {
    song_pos_text(song, tick, out, size);
}

static void kind_text(const Event *e, char *out, int size) {
    int high = e->b[0] & 0xF0;
    switch (high) {
    case 0xB0: snprintf(out, (size_t)size, "CC %d", e->b[1]); break;
    case 0x80: snprintf(out, (size_t)size, "Off"); break;
    case 0x90: snprintf(out, (size_t)size, "On"); break;
    case 0xA0: snprintf(out, (size_t)size, "After"); break;
    case 0xC0: snprintf(out, (size_t)size, "Prog"); break;
    case 0xD0: snprintf(out, (size_t)size, "ChAt"); break;
    case 0xE0: snprintf(out, (size_t)size, "Bend"); break;
    default: snprintf(out, (size_t)size, "?"); break;
    }
}

void eventlist_describe(const Song *song, const Row *row, char out[DESCRIBE_COLUMNS][DESCRIBE_WIDTH]) {
    for (int i = 0; i < DESCRIBE_COLUMNS; i++) out[i][0] = 0;
    const Note *n = eventlist_note(song, row);
    const Event *e = eventlist_event(song, row);
    if (!n && !e) { snprintf(out[0], DESCRIBE_WIDTH, "?"); return; }

    eventlist_position_text(song, row->tick, out[0], DESCRIBE_WIDTH);
    snprintf(out[1], DESCRIBE_WIDTH, "%d", row->track + 1);
    if (n) {
        snprintf(out[2], DESCRIBE_WIDTH, "Note");
        snprintf(out[3], DESCRIBE_WIDTH, "%d", n->channel + 1);
        eventlist_note_name(n->pitch, out[4], DESCRIBE_WIDTH);
        snprintf(out[5], DESCRIBE_WIDTH, "%d", n->velocity);
        snprintf(out[6], DESCRIBE_WIDTH, "%d", n->length);
        return;
    }
    kind_text(e, out[2], DESCRIBE_WIDTH);
    snprintf(out[3], DESCRIBE_WIDTH, "%d", (e->b[0] & 0x0F) + 1);
    if ((e->b[0] & 0xF0) == 0xE0 && e->len == 3)                        /* a bend is one 14-bit number (8192 is the centre) */
        snprintf(out[4], DESCRIBE_WIDTH, "%d", ((e->b[2] & 0x7F) << 7) | (e->b[1] & 0x7F));
    else {
        if (e->len > 1) snprintf(out[4], DESCRIBE_WIDTH, "%d", e->b[1]);
        if (e->len > 2) snprintf(out[5], DESCRIBE_WIDTH, "%d", e->b[2]);
    }
}

static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

int eventlist_apply_value(Song *song, const Row *row, int field, int value) {
    Note *n = (Note *)eventlist_note(song, row);
    Event *e = (Event *)eventlist_event(song, row);
    if (n) {
        switch (field) {
        case FIELD_CHANNEL: n->channel = (uint8_t)clamp(value - 1, 0, 15); return 1;
        case FIELD_DATA1: n->pitch = (uint8_t)clamp(value, 0, 127); return 1;
        case FIELD_DATA2: n->velocity = (uint8_t)clamp(value, 1, 127); return 1;
        case FIELD_LENGTH: n->length = value < 1 ? 1 : value; return 1;
        default: return 0;
        }
    }
    if (!e) return 0;
    switch (field) {
    case FIELD_CHANNEL: e->b[0] = (uint8_t)((e->b[0] & 0xF0) | clamp(value - 1, 0, 15)); return 1;
    case FIELD_DATA1:
        if (e->len < 2) return 0;
        if ((e->b[0] & 0xF0) == 0xE0 && e->len == 3) {                  /* a bend's 14 bits */
            int v = clamp(value, 0, 16383);
            e->b[1] = (uint8_t)(v & 0x7F);
            e->b[2] = (uint8_t)(v >> 7);
            return 1;
        }
        e->b[1] = (uint8_t)clamp(value, 0, 127);
        return 1;
    case FIELD_DATA2: if (e->len < 3 || (e->b[0] & 0xF0) == 0xE0) return 0; e->b[2] = (uint8_t)clamp(value, 0, 127); return 1;   /* a bend has no second value */
    default: return 0;
    }
}

int eventlist_nudge(Song *song, const Row *row, int ticks) {
    Note *n = (Note *)eventlist_note(song, row);
    Event *e = (Event *)eventlist_event(song, row);
    int *tick = n ? &n->tick : e ? &e->tick : NULL;
    if (!tick) return 0;
    *tick = *tick + ticks < 0 ? 0 : *tick + ticks;
    return 1;
}

int eventlist_delete(Song *song, const Row *row) {
    if (!part_of(song, row)) return 0;
    Part *p = &song->tracks[row->track].parts[row->part];
    if (row->kind == ROW_NOTE) {
        if (row->index < 0 || row->index >= p->nnotes) return 0;
        memmove(&p->notes[row->index], &p->notes[row->index + 1], (size_t)(p->nnotes - row->index - 1) * sizeof *p->notes);
        p->nnotes--;
        return 1;
    }
    if (row->index < 0 || row->index >= p->nevents) return 0;
    memmove(&p->events[row->index], &p->events[row->index + 1], (size_t)(p->nevents - row->index - 1) * sizeof *p->events);
    p->nevents--;
    return 1;
}

int eventlist_insert(Song *song, int track, int part, int tick, int kind) {
    if (track < 0 || track >= song->ntracks) return -1;
    Track *t = &song->tracks[track];
    if (part < 0 || part >= t->nparts) return -1;
    Part *p = &t->parts[part];
    int rel = tick - p->start < 0 ? 0 : tick - p->start, ch = t->channel & 15;
    Event e = {rel, 3, {0, 0, 0}};
    switch (kind) {
    case LIST_CONTROLLERS: e.b[0] = (uint8_t)(0xB0 | ch); e.b[1] = 1; break;
    case LIST_BEND: e.b[0] = (uint8_t)(0xE0 | ch); e.b[2] = 0x40; break;
    case LIST_PRESSURE: e.len = 2; e.b[0] = (uint8_t)(0xD0 | ch); break;
    case LIST_PROGRAM: e.len = 2; e.b[0] = (uint8_t)(0xC0 | ch); break;
    default: return -1;
    }
    if (!part_add_event(p, e)) return -1;
    return p->nevents - 1;
}
