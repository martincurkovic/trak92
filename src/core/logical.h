/* The Logical editor, in its simplest useful form (the handbook's chapter 13): pick the notes of a part that match a filter (a range of pitch, of velocity, of length), and do one thing to
 * all of them: delete them, transpose them, change their velocity or their length. Pure: no SDL, no UI. The app asks for the filter and the operation and applies it to the parts. */
#ifndef CORE_LOGICAL_H
#define CORE_LOGICAL_H

#include "model.h"

typedef struct {
    int pitch_lo, pitch_hi;         /* 0..127 */
    int vel_lo, vel_hi;             /* 1..127 */
    int len_lo, len_hi;             /* ticks; len_hi < 0: no upper limit */
} LogicalFilter;

typedef enum { LOP_DELETE, LOP_TRANSPOSE, LOP_VELOCITY_ADD, LOP_VELOCITY_SET, LOP_VELOCITY_SCALE, LOP_LENGTH_SCALE, LOP_LENGTH_SET, LOP_COUNT } LogicalOp;

const char *logical_op_name(int op);                 /* "Delete", "Transpose"... */
const char *logical_op_amount(int op);               /* what the number is, as a label ("Semitones (-96 to 96):"), or NULL if the operation has none */
int  logical_op_signed(int op);                      /* 1 if the number may be negative */
void logical_filter_all(LogicalFilter *f);           /* every note */
int  logical_matches(const LogicalFilter *f, const Note *n);

/* Do `op` (with `amount`) to the notes of `part` that match. Values are kept in range (pitch 0-127, velocity 1-127, length at least 1). Returns how many notes were changed or deleted. */
int  logical_apply(Part *part, const LogicalFilter *f, LogicalOp op, int amount);

#endif
