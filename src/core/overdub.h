/* Where a recorded take goes. The user picks the mode; this module owns what each
 * mode means. Pure, so the rules are tested without a transport or a window.
 *
 *   NEW      always a fresh part, leaving everything else alone
 *   MERGE    add the take to the part under the playhead (overdub)
 *   REPLACE  remove notes starting inside the recorded range, then add the take */
#ifndef CORE_OVERDUB_H
#define CORE_OVERDUB_H

#include "model.h"
#include "recording.h"

enum { OD_NEW, OD_MERGE, OD_REPLACE };

int  overdub_take_length(const Note *notes, int nnotes, const Event *events, int nevents);
/* The innermost part covering `tick`, so nested parts record into the right one. NULL if none. */
Part *overdub_containing_part(Track *track, int tick);
/* Place a take on `track`. Returns the part it went into, or NULL if nothing was
 * placed (a silent take over empty space leaves no empty part behind). The
 * pointer is valid until the track's parts are next added to. *oom is set on
 * out-of-memory. end_tick <= start_tick means "just after the take". */
Part *overdub_apply(Track *track, int start_tick, const Take *take, int mode, int end_tick,
                    const char *name, int *oom);

#endif
