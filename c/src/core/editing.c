#include "editing.h"

#include <math.h>

int editing_clamp_pitch(int pitch) { return pitch < 0 ? 0 : pitch > 127 ? 127 : pitch; }

int editing_snap(int tick, int grid) {
    if (grid <= 0) return tick;
    return (int)lrint((double)tick / (double)grid) * grid;      /* default rounding: half to even */
}

int editing_note_at(const Part *p, int tick, int pitch) {
    int found = -1;
    for (int i = 0; i < p->nnotes; i++) {
        const Note *n = &p->notes[i];
        if (n->pitch == pitch && n->tick <= tick && tick < note_end(n))
            if (found < 0 || n->tick > p->notes[found].tick) found = i;
    }
    return found;
}

int editing_insert_note(Part *p, int tick, int pitch, int length, int velocity, int channel) {
    Note n = {tick < 0 ? 0 : tick, length < 1 ? 1 : length, (uint8_t)editing_clamp_pitch(pitch),
              (uint8_t)velocity, (uint8_t)(channel & 15)};
    if (!part_add_note(p, n)) return -1;
    return p->nnotes - 1;
}

int editing_remove_note(Part *p, int index) {
    if (index < 0 || index >= p->nnotes) return 0;
    for (int i = index; i + 1 < p->nnotes; i++) p->notes[i] = p->notes[i + 1];
    p->nnotes--;
    return 1;
}

static int count(const Part *p, int n) { return n < 0 ? p->nnotes : n; }
static int pick(const int *indices, int i) { return indices ? indices[i] : i; }

int editing_transpose(Part *p, int semitones, const int *indices, int n) {
    int changed = 0;
    for (int i = 0, total = indices ? n : count(p, -1); i < total; i++) {
        int k = pick(indices, i);
        if (k < 0 || k >= p->nnotes) continue;
        int pitch = editing_clamp_pitch(p->notes[k].pitch + semitones);
        if (pitch != p->notes[k].pitch) { p->notes[k].pitch = (uint8_t)pitch; changed++; }
    }
    return changed;
}

int editing_nudge(Part *p, int ticks, const int *indices, int n) {
    int changed = 0;
    for (int i = 0, total = indices ? n : count(p, -1); i < total; i++) {
        int k = pick(indices, i);
        if (k < 0 || k >= p->nnotes) continue;
        int tick = p->notes[k].tick + ticks;
        if (tick < 0) tick = 0;
        if (tick != p->notes[k].tick) { p->notes[k].tick = tick; changed++; }
    }
    return changed;
}

int editing_quantize(Part *p, int grid, int lengths) {
    int changed = 0;
    for (int i = 0; i < p->nnotes; i++) {
        Note *n = &p->notes[i];
        int tick = editing_snap(n->tick, grid);
        if (tick != n->tick) { n->tick = tick; changed++; }
        if (lengths) {
            int length = editing_snap(n->length, grid);
            if (length < grid) length = grid;
            if (length != n->length) { n->length = length; changed++; }
        }
    }
    return changed;
}
