#include "logical.h"

#include <limits.h>

static const char *const NAMES[LOP_COUNT] = {"Delete", "Transpose", "Add to Velocity", "Set Velocity", "Scale Velocity", "Scale Length", "Set Length"};
static const char *const AMOUNTS[LOP_COUNT] = {NULL, "Semitones (-96 to 96):", "Add (-126 to 126):", "Velocity (1-127):", "Percent (1-400):", "Percent (1-400):", "Ticks (1 or more):"};

const char *logical_op_name(int op) { return op >= 0 && op < LOP_COUNT ? NAMES[op] : ""; }
const char *logical_op_amount(int op) { return op >= 0 && op < LOP_COUNT ? AMOUNTS[op] : NULL; }
int logical_op_signed(int op) { return op == LOP_TRANSPOSE || op == LOP_VELOCITY_ADD; }

void logical_filter_all(LogicalFilter *f) {
    f->pitch_lo = 0; f->pitch_hi = 127;
    f->vel_lo = 1; f->vel_hi = 127;
    f->len_lo = 0; f->len_hi = -1;
}

int logical_matches(const LogicalFilter *f, const Note *n) {
    return n->pitch >= f->pitch_lo && n->pitch <= f->pitch_hi && n->velocity >= f->vel_lo && n->velocity <= f->vel_hi &&
           n->length >= f->len_lo && (f->len_hi < 0 || n->length <= f->len_hi);
}

static int clampi(long v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : (int)v; }

int logical_apply(Part *part, const LogicalFilter *f, LogicalOp op, int amount) {
    int changed = 0, keep = 0;
    for (int i = 0; i < part->nnotes; i++) {
        Note n = part->notes[i];
        if (!logical_matches(f, &n)) { part->notes[keep++] = n; continue; }
        Note was = n;
        switch (op) {
        case LOP_DELETE: changed++; continue;                                    /* (not kept) */
        case LOP_TRANSPOSE: n.pitch = clampi((long)n.pitch + amount, 0, 127); break;
        case LOP_VELOCITY_ADD: n.velocity = clampi((long)n.velocity + amount, 1, 127); break;
        case LOP_VELOCITY_SET: n.velocity = clampi(amount, 1, 127); break;
        case LOP_VELOCITY_SCALE: n.velocity = clampi(((long)n.velocity * clampi(amount, 1, 400) + 50) / 100, 1, 127); break;
        case LOP_LENGTH_SCALE: n.length = clampi(((long)n.length * clampi(amount, 1, 400) + 50) / 100, 1, INT_MAX / 2); break;
        case LOP_LENGTH_SET: n.length = clampi(amount, 1, INT_MAX / 2); break;
        default: break;
        }
        if (n.pitch != was.pitch || n.velocity != was.velocity || n.length != was.length) changed++;
        part->notes[keep++] = n;
    }
    part->nnotes = keep;
    return changed;
}
