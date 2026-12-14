#include <string.h>
#include "check.h"
#include "gfx.h"

static uint32_t at(Fb *f, int x, int y) { return f->px[y * f->w + x]; }

int main(void) {
    /* every glyph is 7 rows of 5 columns of '.' and '#' */
    for (int ch = 32; ch <= 126; ch++) {
        const char *art = font_art(ch);
        CHECK(art != NULL);
        if (!art) continue;
        CHECK(strlen(art) == 35);
        int ok = 1;
        for (int i = 0; art[i]; i++) if (art[i] != '.' && art[i] != '#') ok = 0;
        CHECK(ok);
    }
    CHECK(font_art(31) == NULL && font_art(127) == NULL);

    Fb f = {0};
    CHECK(fb_resize(&f, 20, 10));
    fb_fill(&f, rect_make(0, 0, 20, 10), WHITE);

    /* clipping: nothing outside the clip rect or the buffer is touched */
    fb_set_clip(&f, rect_make(5, 5, 5, 3));
    fb_fill(&f, rect_make(0, 0, 20, 10), BLACK);
    CHECK(at(&f, 5, 5) == BLACK && at(&f, 9, 7) == BLACK);
    CHECK(at(&f, 4, 5) == WHITE && at(&f, 10, 5) == WHITE && at(&f, 5, 8) == WHITE);
    fb_reset_clip(&f);
    fb_fill(&f, rect_make(-5, -5, 100, 100), WHITE);   /* out-of-range fill must not crash */
    CHECK(at(&f, 0, 0) == WHITE);

    /* frame is a 1px outline; dither alternates */
    fb_frame(&f, rect_make(2, 2, 4, 4), BLACK);
    CHECK(at(&f, 2, 2) == BLACK && at(&f, 5, 5) == BLACK && at(&f, 3, 3) == WHITE);
    fb_dither(&f, rect_make(10, 0, 4, 2));
    CHECK(at(&f, 10, 0) == BLACK && at(&f, 11, 0) == WHITE && at(&f, 10, 1) == WHITE);

    /* text: width is 6 px per char minus the trailing gap; drawing a glyph sets pixels */
    CHECK(text_width("", 1) == 0 && text_width("ab", 1) == 11 && text_width("ab", 2) == 22);
    fb_fill(&f, rect_make(0, 0, 20, 10), WHITE);
    fb_text(&f, 0, 0, "I", BLACK, 1);          /* I: ".###." on the top row */
    CHECK(at(&f, 1, 0) == BLACK && at(&f, 0, 0) == WHITE);

    fb_free(&f);
    return finish();
}
