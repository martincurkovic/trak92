#include "overdub.h"

#include <string.h>

int overdub_take_length(const Note *notes, int nnotes, const Event *events, int nevents) {
    int end = 0;
    for (int i = 0; i < nnotes; i++) if (note_end(&notes[i]) > end) end = note_end(&notes[i]);
    for (int i = 0; i < nevents; i++) if (events[i].tick + 1 > end) end = events[i].tick + 1;
    return end < 1 ? 1 : end;
}

Part *overdub_containing_part(Track *track, int tick) {
    Part *best = NULL;
    for (int i = 0; i < track->nparts; i++) {
        Part *p = &track->parts[i];
        if (p->start <= tick && tick < part_end(p) && (!best || p->start > best->start)) best = p;
    }
    return best;
}

static int add_take(Part *part, const Take *take, int offset) {
    for (int i = 0; i < take->nnotes; i++) {
        Note n = take->notes[i];
        n.tick += offset;
        if (!part_add_note(part, n)) return 0;
    }
    for (int i = 0; i < take->nevents; i++) {
        Event e = take->events[i];
        e.tick += offset;
        if (!part_add_event(part, e)) return 0;
    }
    return 1;
}

Part *overdub_apply(Track *track, int start_tick, const Take *take, int mode, int end_tick,
                    const char *name, int *oom) {
    int dummy;
    if (!oom) oom = &dummy;
    *oom = 0;
    int length = overdub_take_length(take->notes, take->nnotes, take->events, take->nevents);
    if (end_tick <= start_tick) end_tick = start_tick + length;
    if (end_tick < start_tick + 1) end_tick = start_tick + 1;

    if (mode == OD_NEW) {
        Part *part = track_add_part(track, start_tick, length, name);
        if (!part || !add_take(part, take, 0)) { *oom = 1; return NULL; }
        return part;
    }

    Part *part = overdub_containing_part(track, start_tick);
    if (!part) {
        if (take->nnotes == 0 && take->nevents == 0) return NULL;
        part = track_add_part(track, start_tick, length, name);
        if (!part) { *oom = 1; return NULL; }
    }
    int offset = start_tick - part->start;

    if (mode == OD_REPLACE) {            /* erase what starts inside the recorded range */
        int keep = 0;
        for (int i = 0; i < part->nnotes; i++) {
            int at = part->start + part->notes[i].tick;
            if (!(start_tick <= at && at < end_tick)) part->notes[keep++] = part->notes[i];
        }
        part->nnotes = keep;
    }
    if (!add_take(part, take, offset)) { *oom = 1; return NULL; }
    if (offset + length > part->length) part->length = offset + length;
    return part;
}
