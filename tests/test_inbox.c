#include <pthread.h>
#include <string.h>

#include "check.h"
#include "core/inbox.h"

static Inbox q;

#define TOTAL 200000

static void *producer(void *arg) {
    (void)arg;
    for (int i = 0; i < TOTAL; ) {
        uint8_t m[3] = {0x90, (uint8_t)(i & 0x7F), (uint8_t)((i >> 7) & 0x7F)};
        if (inbox_push(&q, (double)i, m, 3)) i++;          /* spin when full: lossless here */
    }
    return NULL;
}

int main(void) {
    inbox_init(&q);
    InMsg m;
    CHECK(!inbox_pop(&q, &m));

    /* bad lengths are refused */
    uint8_t b[4] = {0x90, 1, 2, 3};
    CHECK(!inbox_push(&q, 0, b, 1) && !inbox_push(&q, 0, b, 4) && !inbox_push(&q, 0, b, 0));

    /* fifo order, two- and three-byte messages */
    CHECK(inbox_push(&q, 1.5, b, 3) && inbox_push(&q, 2.5, b, 2));
    CHECK(inbox_pop(&q, &m) && m.time == 1.5 && m.len == 3 && m.b[0] == 0x90);
    CHECK(inbox_pop(&q, &m) && m.time == 2.5 && m.len == 2);
    CHECK(!inbox_pop(&q, &m));

    /* which input a message came from: 0 unless said, and what was said otherwise */
    CHECK(inbox_push(&q, 3.5, b, 3) && inbox_push_from(&q, 5, 4.5, b, 3) && inbox_push_from(&q, SRC_KEYBOARD, 5.5, b, 2));
    CHECK(inbox_pop(&q, &m) && m.src == 0);
    CHECK(inbox_pop(&q, &m) && m.src == 5);
    CHECK(inbox_pop(&q, &m) && m.src == SRC_KEYBOARD);

    /* full: the newest is dropped, nothing already queued is lost or blocked */
    int pushed = 0;
    for (int i = 0; i < INBOX_SIZE + 50; i++) pushed += inbox_push(&q, (double)i, b, 3);
    CHECK(pushed == INBOX_SIZE);
    for (int i = 0; i < INBOX_SIZE; i++) CHECK(inbox_pop(&q, &m) && m.time == (double)i);
    CHECK(!inbox_pop(&q, &m));

    /* two threads, 200k messages: all arrive, in order, intact */
    pthread_t th;
    pthread_create(&th, NULL, producer, NULL);
    int next = 0, bad = 0;
    while (next < TOTAL) {
        if (!inbox_pop(&q, &m)) continue;
        if (m.time != (double)next || m.b[1] != (next & 0x7F) || m.b[2] != ((next >> 7) & 0x7F)) bad++;
        next++;
    }
    pthread_join(th, NULL);
    CHECK(bad == 0 && next == TOTAL && !inbox_pop(&q, &m));
    return finish();
}
