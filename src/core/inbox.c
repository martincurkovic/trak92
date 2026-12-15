#include "inbox.h"

#include <string.h>

void inbox_init(Inbox *q) {
    memset(q->slot, 0, sizeof q->slot);
    atomic_init(&q->head, 0);
    atomic_init(&q->tail, 0);
}

int inbox_push(Inbox *q, double time, const uint8_t *msg, int len) { return inbox_push_from(q, 0, time, msg, len); }

int inbox_push_from(Inbox *q, int src, double time, const uint8_t *msg, int len) {
    if (len < 2 || len > 3) return 0;
    unsigned head = atomic_load_explicit(&q->head, memory_order_relaxed);
    unsigned tail = atomic_load_explicit(&q->tail, memory_order_acquire);
    if (head - tail >= INBOX_SIZE) return 0;
    InMsg *m = &q->slot[head & (INBOX_SIZE - 1)];
    m->time = time;
    m->len = (uint8_t)len;
    m->src = (uint8_t)src;
    memcpy(m->b, msg, (size_t)len);
    atomic_store_explicit(&q->head, head + 1, memory_order_release);
    return 1;
}

int inbox_pop(Inbox *q, InMsg *out) {
    unsigned tail = atomic_load_explicit(&q->tail, memory_order_relaxed);
    unsigned head = atomic_load_explicit(&q->head, memory_order_acquire);
    if (tail == head) return 0;
    *out = q->slot[tail & (INBOX_SIZE - 1)];
    atomic_store_explicit(&q->tail, tail + 1, memory_order_release);
    return 1;
}
