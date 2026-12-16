/* A growing byte buffer and the big-endian writers the two file formats (.mtk and Standard MIDI Files) both use. If memory runs out `bad` is set and everything after is ignored, so a writer
 * checks it once at the end. */
#ifndef CORE_BYTEBUF_H
#define CORE_BYTEBUF_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint8_t *p; size_t n, cap; int bad; } Buf;

static inline void put(Buf *b, const void *src, size_t n) {
    if (b->bad) return;
    if (b->n + n > b->cap) {
        size_t cap = b->cap ? b->cap : 1024;
        while (cap < b->n + n) cap *= 2;
        uint8_t *p = realloc(b->p, cap);
        if (!p) { b->bad = 1; return; }
        b->p = p;
        b->cap = cap;
    }
    memcpy(b->p + b->n, src, n);
    b->n += n;
}

static inline void put8(Buf *b, int v) { uint8_t x = (uint8_t)v; put(b, &x, 1); }
static inline void put16(Buf *b, uint32_t v) { put8(b, (int)(v >> 8)); put8(b, (int)(v & 0xFF)); }
static inline void put32(Buf *b, uint32_t v) { put16(b, v >> 16); put16(b, v & 0xFFFF); }

#endif
