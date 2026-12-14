#include <string.h>

#include "check.h"
#include "tip_text.h"
#include "tips.h"

static void test_delay_and_hit(void) {
    Tips t;
    tips_init(&t);
    t.delay = 0.5;
    Rect r;
    tips_begin(&t);
    tips_add(&t, rect_make(10, 10, 50, 20), "Play\nSpace");
    CHECK(tips_current(&t, 0.0, &r) == NULL);                      /* no pointer yet */

    tips_pointer(&t, 20, 15, 1.0);
    CHECK(tips_current(&t, 1.1, &r) == NULL && tips_waiting(&t, 1.1));          /* not rested long enough */
    const char *text = tips_current(&t, 1.6, &r);
    CHECK(text && strcmp(text, "Play\nSpace") == 0 && r.x == 10 && r.w == 50);
    CHECK(!tips_waiting(&t, 1.6));                                  /* it is up: nothing to wait for */

    /* moving inside the region keeps it up; leaving hides it and the wait starts again on the next region */
    tips_pointer(&t, 40, 25, 2.0);
    CHECK(tips_current(&t, 2.0, &r) != NULL);
    tips_pointer(&t, 200, 200, 3.0);
    CHECK(tips_current(&t, 3.0, &r) == NULL && !tips_waiting(&t, 3.0));         /* over nothing */
    tips_pointer(&t, 12, 12, 4.0);
    CHECK(tips_current(&t, 4.2, &r) == NULL && tips_waiting(&t, 4.2));
    CHECK(tips_current(&t, 4.6, &r) != NULL);

    /* disabled: never */
    t.enabled = 0;
    CHECK(tips_current(&t, 9.0, &r) == NULL && !tips_waiting(&t, 9.0));
    t.enabled = 1;

    /* a pointer that has not moved at all does not restart the wait */
    tips_pointer(&t, 12, 12, 10.0);
    CHECK(tips_current(&t, 10.0, &r) != NULL);
}

static void test_stacking_and_blockers(void) {
    Tips t;
    tips_init(&t);
    t.delay = 0.0;
    Rect r;
    tips_begin(&t);
    tips_add(&t, rect_make(0, 0, 100, 100), "window");
    tips_add(&t, rect_make(10, 10, 30, 30), "button");              /* added later: on top */
    tips_pointer(&t, 20, 20, 0.0);
    CHECK(strcmp(tips_current(&t, 0.0, &r), "button") == 0 && r.w == 30);
    tips_pointer(&t, 60, 60, 0.0);
    CHECK(strcmp(tips_current(&t, 0.0, &r), "window") == 0);

    /* a blocker covers what is under it, and what is added after it still shows */
    tips_begin(&t);
    tips_add(&t, rect_make(0, 0, 100, 100), "behind");
    tips_block(&t, rect_make(20, 20, 50, 50));
    tips_add(&t, rect_make(30, 30, 10, 10), "in front");
    tips_pointer(&t, 25, 25, 1.0);
    CHECK(tips_current(&t, 5.0, &r) == NULL && !tips_waiting(&t, 5.0));          /* under the blocker: nothing */
    tips_pointer(&t, 35, 35, 6.0);
    CHECK(strcmp(tips_current(&t, 6.0, &r), "in front") == 0);
    tips_pointer(&t, 5, 5, 7.0);
    CHECK(strcmp(tips_current(&t, 7.0, &r), "behind") == 0);

    /* a new frame forgets the old regions: a tip that vanished is not shown any more */
    tips_begin(&t);
    CHECK(tips_current(&t, 8.0, &r) == NULL);

    /* degenerate regions and empty text are ignored; a full table does not overflow */
    tips_add(&t, rect_make(0, 0, 0, 10), "empty");
    tips_add(&t, rect_make(0, 0, 10, 10), NULL);
    CHECK(t.n == 0);
    for (int i = 0; i < TIPS_MAX + 20; i++) tips_add(&t, rect_make(0, 0, 10, 10), "x");
    CHECK(t.n == TIPS_MAX);
    for (int i = 0; i < 20; i++) tips_block(&t, rect_make(0, 0, 10, 10));
    CHECK(t.n == TIPS_MAX);
    char long_text[500];
    memset(long_text, 'w', sizeof long_text);
    long_text[sizeof long_text - 1] = 0;
    tips_begin(&t);
    tips_add(&t, rect_make(0, 0, 10, 10), long_text);
    CHECK(strlen(t.items[0].text) == TIP_TEXT - 1);                 /* cut, not overrun */
}

static void test_dismiss(void) {
    Tips t;
    tips_init(&t);
    t.delay = 0.0;
    Rect r;
    tips_begin(&t);
    tips_add(&t, rect_make(0, 0, 100, 100), "tip");
    tips_pointer(&t, 10, 10, 0.0);
    CHECK(tips_current(&t, 0.0, &r) != NULL);
    tips_dismiss(&t);                                               /* a click or a key */
    CHECK(tips_current(&t, 5.0, &r) == NULL && !tips_waiting(&t, 5.0));
    tips_pointer(&t, 10, 10, 6.0);                                  /* the pointer did not move: still hidden */
    CHECK(tips_current(&t, 7.0, &r) == NULL);
    tips_pointer(&t, 11, 10, 8.0);                                  /* it moved: back */
    CHECK(tips_current(&t, 8.0, &r) != NULL);
}

/* The box around everything drawn over the background: x0, y0, x1, y1 (exclusive), or x0 == -1 if nothing. */
static void drawn_bounds(const Fb *fb, uint32_t background, int *x0, int *y0, int *x1, int *y1) {
    *x0 = *y0 = -1;
    *x1 = *y1 = 0;
    for (int y = 0; y < fb->h; y++)
        for (int x = 0; x < fb->w; x++)
            if (fb->px[y * fb->w + x] != background) {
                if (*x0 < 0 || x < *x0) *x0 = x;
                if (*y0 < 0 || y < *y0) *y0 = y;
                if (x + 1 > *x1) *x1 = x + 1;
                if (y + 1 > *y1) *y1 = y + 1;
            }
}

static void test_draw(void) {
    const uint32_t bg = 0xFF808080u;
    Fb fb = {0};
    CHECK(fb_resize(&fb, 200, 100));
    Rect screen = rect_make(0, 0, 200, 100);
    Tips t;
    tips_init(&t);
    t.delay = 0.0;
    tips_begin(&t);
    tips_add(&t, rect_make(0, 0, 200, 100), "Play, or stop\nSpace");
    int x0, y0, x1, y1;

    /* below and to the right of the pointer: a framed white box and a one-pixel shadow */
    fb_fill(&fb, screen, bg);
    tips_pointer(&t, 20, 20, 0.0);
    tips_draw(&t, &fb, 0.0, screen);
    drawn_bounds(&fb, bg, &x0, &y0, &x1, &y1);
    CHECK(x0 == 32 && y0 == 38);                                    /* 12 right and 18 below the pointer */
    CHECK(x1 - x0 == text_width_small("Play, or stop") + 10 + 1 && y1 - y0 == 2 * 11 + 4 + 1);    /* the box and its shadow */
    CHECK(fb.px[y0 * fb.w + x0] == BLACK && fb.px[(y0 + 1) * fb.w + x0 + 1] == WHITE);          /* frame, then white inside */
    CHECK(fb.px[(y1 - 1) * fb.w + x1 - 1] == BLACK);                                           /* the shadow's corner */

    /* off the right and bottom edges it flips to the other side of the pointer, and stays on screen */
    fb_fill(&fb, screen, bg);
    tips_pointer(&t, 195, 95, 1.0);
    tips_draw(&t, &fb, 1.0, screen);
    drawn_bounds(&fb, bg, &x0, &y0, &x1, &y1);
    CHECK(x0 >= 0 && y0 >= 0 && x1 <= 200 && y1 <= 100 && x1 <= 196 + 1 && y1 <= 96 + 1);     /* left of and above the pointer */

    /* in the top-left corner nothing goes off the screen either */
    fb_fill(&fb, screen, bg);
    tips_pointer(&t, 0, 0, 2.0);
    tips_draw(&t, &fb, 2.0, screen);
    drawn_bounds(&fb, bg, &x0, &y0, &x1, &y1);
    CHECK(x0 >= 0 && y0 >= 0 && x1 <= 200 && y1 <= 100);

    /* nothing is drawn while no tip is due */
    Tips later;
    tips_init(&later);
    later.delay = 5.0;
    tips_begin(&later);
    tips_add(&later, rect_make(0, 0, 200, 100), "late");
    tips_pointer(&later, 50, 50, 0.0);
    fb_fill(&fb, screen, bg);
    tips_draw(&later, &fb, 1.0, screen);
    drawn_bounds(&fb, bg, &x0, &y0, &x1, &y1);
    CHECK(x0 == -1);

    /* long text is cut to the screen, in a screen smaller than the box, without touching memory outside */
    Tips big;
    tips_init(&big);
    big.delay = 0.0;
    char long_text[TIP_TEXT];
    memset(long_text, 'M', sizeof long_text);
    long_text[sizeof long_text - 1] = 0;
    tips_begin(&big);
    tips_add(&big, rect_make(0, 0, 200, 100), long_text);
    tips_pointer(&big, 100, 50, 0.0);
    fb_fill(&fb, screen, bg);
    tips_draw(&big, &fb, 0.0, screen);
    drawn_bounds(&fb, bg, &x0, &y0, &x1, &y1);
    CHECK(x0 >= 0 && x1 <= 200);
    tips_draw(&big, &fb, 0.0, rect_make(0, 0, 30, 20));
    fb_free(&fb);
}

/* The text file is data, so check it as data: anything a reviewer could break by editing it. */
static void test_tip_texts(void) {
    CHECK(strcmp(tip_text(TIP_NONE), "") == 0 && strcmp(tip_text((TipId)-1), "") == 0 && strcmp(tip_text(TIP_COUNT), "") == 0);
    CHECK(tip_text(TIP_NONE) != NULL && tip_text(TIP_COUNT + 50) != NULL);
    int ids = 0;
    for (int id = TIP_NONE + 1; id < TIP_COUNT; id++) {
        const char *text = tip_text((TipId)id);
        ids++;
        size_t len = strlen(text);
        CHECK(len > 0);                                           /* every id has text */
        CHECK(len < TIP_TEXT);                                    /* and it fits the table's buffer without being cut */
        CHECK(text[0] != ' ' && text[len - 1] != ' ' && text[len - 1] != '\n');
        int lines = 1;
        size_t line_len = 0;
        for (size_t i = 0; i <= len; i++) {
            if (text[i] == '\n' || text[i] == 0) {
                CHECK(line_len > 0 && line_len <= 80);              /* no empty lines; none too wide for a small window */
                line_len = 0;
                if (text[i] == '\n') lines++;
            } else {
                line_len++;
                CHECK((unsigned char)text[i] >= 32 && (unsigned char)text[i] < 127);   /* the font has ASCII only */
            }
        }
        CHECK(lines <= 2);
    }
    CHECK(ids >= 30);
    /* the transport buttons' tips stay in the buttons' order: Arrange finds them by offset */
    CHECK(TIP_BTN_REWIND == TIP_BTN_ZERO + 1 && TIP_BTN_FORWARD == TIP_BTN_ZERO + 2 && TIP_BTN_STOP == TIP_BTN_ZERO + 3 &&
          TIP_BTN_PLAY == TIP_BTN_ZERO + 4 && TIP_BTN_RECORD == TIP_BTN_ZERO + 5 && TIP_BTN_CLICK == TIP_BTN_ZERO + 6 &&
          TIP_BTN_CYCLE == TIP_BTN_ZERO + 7);
    /* no two ids share a text, which would usually be a paste mistake */
    for (int a = TIP_NONE + 1; a < TIP_COUNT; a++)
        for (int b = a + 1; b < TIP_COUNT; b++) CHECK(strcmp(tip_text((TipId)a), tip_text((TipId)b)) != 0);
}

int main(void) {
    test_delay_and_hit();
    test_stacking_and_blockers();
    test_dismiss();
    test_draw();
    test_tip_texts();
    return finish();
}
