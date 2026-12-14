#include "recording.h"

#include <stdlib.h>
#include <string.h>

typedef struct { int start; uint8_t velocity; } Held;

/* The one builder. end_tick > 0 makes it a punched take: only what lies in [start_tick, end_tick] counts, and a note
 * still held at the end is closed there (not wherever the last message happened to fall). */
static int build(const Event *messages, int n, int start_tick, int loop_end, int end_tick, Take *out) {
    memset(out, 0, sizeof *out);
    if (n <= 0) return 1;

    Note *notes = malloc((size_t)n * sizeof *notes);        /* at most one note per message */
    Event *events = malloc((size_t)n * sizeof *events);
    if (!notes || !events) { free(notes); free(events); return 0; }
    int nn = 0, ne = 0;

    Held held[16][128];
    for (int c = 0; c < 16; c++)
        for (int p = 0; p < 128; p++) held[c][p].start = -1;
    int last_tick = start_tick;

#define CLOSE(channel, pitch, when) do { \
        Held *h_ = &held[(channel)][(pitch)]; \
        if (h_->start >= 0) { \
            int len_ = (when) - h_->start; \
            if (len_ < 1 && loop_end > start_tick && loop_end > h_->start) len_ = loop_end - h_->start; \
            notes[nn++] = (Note){h_->start - start_tick, len_ < 1 ? 1 : len_, (uint8_t)(pitch), \
                                 h_->velocity, (uint8_t)(channel)}; \
            h_->start = -1; \
        } \
    } while (0)

    for (int i = 0; i < n; i++) {
        const Event *m = &messages[i];
        if (m->len < 2) continue;
        if (end_tick > 0 && (m->tick < start_tick || m->tick > end_tick)) continue;
        last_tick = m->tick;
        int high = m->b[0] & 0xF0, channel = m->b[0] & 0x0F, pitch = m->b[1] & 0x7F;

        if (high == 0x90 && m->len >= 3 && m->b[2] > 0) {
            CLOSE(channel, pitch, m->tick);                  /* retrigger of a held note */
            held[channel][pitch].start = m->tick;
            held[channel][pitch].velocity = m->b[2];
        } else if (high == 0x80 || (high == 0x90 && m->len >= 3 && m->b[2] == 0)) {
            CLOSE(channel, pitch, m->tick);
        } else {
            Event e = *m;
            e.tick = m->tick > start_tick ? m->tick - start_tick : 0;
            events[ne++] = e;
        }
    }

    /* Anything still held when the transport stops ends there. */
    for (int c = 0; c < 16; c++)
        for (int p = 0; p < 128; p++) CLOSE(c, p, end_tick > 0 ? end_tick : last_tick);
#undef CLOSE

    out->notes = nn ? notes : (free(notes), NULL);
    out->nnotes = nn;
    out->events = ne ? events : (free(events), NULL);
    out->nevents = ne;
    return 1;
}

int recording_build_loop(const Event *messages, int n, int start_tick, int loop_end, Take *out) {
    return build(messages, n, start_tick, loop_end, 0, out);
}

int recording_build_range(const Event *messages, int n, int start_tick, int end_tick, Take *out) {
    return build(messages, n, start_tick, 0, end_tick > start_tick ? end_tick : start_tick + 1, out);
}

int recording_build(const Event *messages, int n, int start_tick, Take *out) {
    return recording_build_loop(messages, n, start_tick, 0, out);
}

void take_free(Take *t) {
    free(t->notes);
    free(t->events);
    memset(t, 0, sizeof *t);
}
