#include <string.h>

#include "check.h"
#include "cursorart.h"

static int bit(const uint8_t *bits, int x, int y) { return (bits[y * (CURSOR_SIZE / 8) + x / 8] >> (7 - x % 8)) & 1; }

int main(void) {
    uint8_t data[CURSOR_BYTES], mask[CURSOR_BYTES];
    int hx = -1, hy = -1;

    CHECK(!cursor_art(0, data, mask, &hx, &hy));                    /* the arrow is the system's */
    CHECK(!cursor_art(99, data, mask, &hx, &hy) && !cursor_art(-1, data, mask, &hx, &hy));

    for (int kind = CURSOR_ART_TRIM; kind <= CURSOR_ART_BRUSH; kind++) {
        CHECK(cursor_art(kind, data, mask, &hx, &hy));
        CHECK(hx >= 0 && hx < CURSOR_SIZE && hy >= 0 && hy < CURSOR_SIZE);
        int black = 0, white = 0, subset = 1, x0 = CURSOR_SIZE, x1 = -1, y0 = CURSOR_SIZE, y1 = -1;
        for (int y = 0; y < CURSOR_SIZE; y++)
            for (int x = 0; x < CURSOR_SIZE; x++) {
                if (bit(data, x, y) && !bit(mask, x, y)) subset = 0;        /* black only where opaque */
                black += bit(data, x, y);
                if (bit(mask, x, y)) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
                white += bit(mask, x, y) && !bit(data, x, y);
            }
        CHECK(subset && black > 20 && white > black / 2);                   /* a shape, and an outline round it */
        CHECK(hx >= x0 && hx <= x1 && hy >= y0 && hy <= y1);                /* the hot spot is within the shape (a ring's is its middle) */
        for (int i = 0; i < CURSOR_SIZE; i++) {                             /* nothing is cut off by the edge of the bitmap */
            CHECK(!bit(mask, 0, i) && !bit(mask, CURSOR_SIZE - 1, i) && !bit(mask, i, 0) && !bit(mask, i, CURSOR_SIZE - 1));
        }
    }

    /* the trim cursor is symmetrical left to right, so it reads as a two-way arrow */
    cursor_art(CURSOR_ART_TRIM, data, mask, &hx, &hy);
    int symmetric = 1;
    for (int y = 0; y < CURSOR_SIZE; y++)
        for (int x = 0; x < CURSOR_SIZE; x++) if (bit(data, x, y) != bit(data, CURSOR_SIZE - 1 - x, y)) symmetric = 0;
    CHECK(symmetric);

    /* the vertical-resize cursor is symmetrical top to bottom */
    uint8_t other[CURSOR_BYTES], other_mask[CURSOR_BYTES];
    cursor_art(CURSOR_ART_VSIZE, other, other_mask, &hx, &hy);
    symmetric = 1;
    for (int y = 0; y < CURSOR_SIZE; y++)
        for (int x = 0; x < CURSOR_SIZE; x++) if (bit(other, x, y) != bit(other, x, CURSOR_SIZE - 1 - y)) symmetric = 0;
    CHECK(symmetric);
    CHECK(memcmp(data, other, CURSOR_BYTES) != 0);

    /* and the loop one is different from the trim one */
    cursor_art(CURSOR_ART_LOOP, other, other_mask, &hx, &hy);
    CHECK(memcmp(data, other, CURSOR_BYTES) != 0);
    return finish();
}
