/* A single-producer, single-consumer queue for incoming MIDI. The MIDI driver's
 * thread pushes; the UI thread pops. Nothing else crosses between them: the
 * driver thread never touches the song. Lock-free, fixed size; if the UI falls
 * a thousand messages behind, the newest are dropped rather than blocking. */
#ifndef CORE_INBOX_H
#define CORE_INBOX_H

#include <stdatomic.h>
#include <stdint.h>

#define INBOX_SIZE 1024          /* power of two */

typedef struct { double time; uint8_t len; uint8_t b[3]; } InMsg;   /* time: clock_now() seconds */

typedef struct {
    InMsg slot[INBOX_SIZE];
    atomic_uint head;            /* written by the producer */
    atomic_uint tail;            /* written by the consumer */
} Inbox;

void inbox_init(Inbox *q);
int  inbox_push(Inbox *q, double time, const uint8_t *msg, int len);   /* 0 if full or bad length */
int  inbox_pop(Inbox *q, InMsg *out);                                  /* 0 if empty */

#endif
