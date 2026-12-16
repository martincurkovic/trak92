/* The Logical editor's core: filters and operations on a part's notes. */
#include <string.h>

#include "check.h"
#include "core/logical.h"

static Part make(void) {
    Part p;
    memset(&p, 0, sizeof p);
    part_add_note(&p, (Note){0, 100, 36, 100, 0});       /* a kick */
    part_add_note(&p, (Note){120, 20, 42, 60, 0});       /* a short, quiet hat */
    part_add_note(&p, (Note){240, 400, 60, 90, 0});      /* a long middle note */
    part_add_note(&p, (Note){480, 100, 72, 127, 0});
    return p;
}

int main(void) {
    LogicalFilter all;
    logical_filter_all(&all);
    CHECK(logical_matches(&all, &(Note){0, 1, 0, 1, 0}) && logical_matches(&all, &(Note){0, 99999, 127, 127, 0}));
    LogicalFilter low = all;
    low.pitch_hi = 50;
    CHECK(logical_matches(&low, &(Note){0, 10, 36, 80, 0}) && !logical_matches(&low, &(Note){0, 10, 51, 80, 0}));
    LogicalFilter shortq = all;
    shortq.len_hi = 50; shortq.vel_hi = 70;
    CHECK(logical_matches(&shortq, &(Note){0, 50, 40, 70, 0}) && !logical_matches(&shortq, &(Note){0, 51, 40, 70, 0}) && !logical_matches(&shortq, &(Note){0, 50, 40, 71, 0}));

    Part p = make();
    CHECK(logical_apply(&p, &low, LOP_TRANSPOSE, 12) == 2 && p.notes[0].pitch == 48 && p.notes[1].pitch == 54 && p.notes[2].pitch == 60);        /* only the two low ones */
    CHECK(logical_apply(&p, &all, LOP_TRANSPOSE, 100) == 4 && p.notes[0].pitch == 127 && p.notes[3].pitch == 127);       /* held at the top */
    CHECK(logical_apply(&p, &all, LOP_TRANSPOSE, 5) == 0);                                                              /* already there: nothing changed */
    part_free(&p);

    p = make();
    CHECK(logical_apply(&p, &shortq, LOP_DELETE, 0) == 1 && p.nnotes == 3 && p.notes[0].pitch == 36 && p.notes[1].pitch == 60 && p.notes[2].pitch == 72);   /* the quiet short hat */
    CHECK(logical_apply(&p, &all, LOP_VELOCITY_ADD, -200) == 3 && p.notes[0].velocity == 1 && p.notes[2].velocity == 1);   /* held at 1 */
    CHECK(logical_apply(&p, &all, LOP_VELOCITY_SET, 64) == 3 && p.notes[0].velocity == 64);
    CHECK(logical_apply(&p, &all, LOP_VELOCITY_SET, 64) == 0);                                                            /* nothing to change */
    CHECK(logical_apply(&p, &all, LOP_VELOCITY_SCALE, 200) == 3 && p.notes[0].velocity == 127);                           /* held at 127 */
    CHECK(logical_apply(&p, &all, LOP_LENGTH_SCALE, 50) == 3 && p.notes[0].length == 50 && p.notes[1].length == 200);
    CHECK(logical_apply(&p, &all, LOP_LENGTH_SET, 30) == 3 && p.notes[1].length == 30);
    CHECK(logical_apply(&p, &all, LOP_LENGTH_SET, 0) == 3 && p.notes[0].length == 1);                                     /* never less than one */
    CHECK(logical_apply(&p, &all, LOP_DELETE, 0) == 3 && p.nnotes == 0);
    CHECK(logical_apply(&p, &all, LOP_DELETE, 0) == 0);
    part_free(&p);

    CHECK(logical_op_amount(LOP_DELETE) == NULL && logical_op_amount(LOP_TRANSPOSE) != NULL && logical_op_signed(LOP_TRANSPOSE) && !logical_op_signed(LOP_LENGTH_SET));
    CHECK(logical_op_name(LOP_VELOCITY_SCALE)[0] != 0 && logical_op_name(99)[0] == 0);
    return finish();
}
