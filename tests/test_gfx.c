#include <math.h>
#include <string.h>
#include "check.h"
#include "gfx.h"

static uint32_t at(Fb *f, int x, int y) { return f->px[y * f->w + x]; }

/* Relative luminance of an 0xAARRGGBB colour, for contrast checks (WCAG's formula). */
static double luminance(uint32_t c) {
    double v[3];
    for (int i = 0; i < 3; i++) {
        double x = ((c >> (16 - 8 * i)) & 0xFF) / 255.0;
        v[i] = x <= 0.03928 ? x / 12.92 : pow((x + 0.055) / 1.055, 2.4);
    }
    return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2];
}
static double contrast(uint32_t a, uint32_t b) {
    double la = luminance(a), lb = luminance(b);
    return (la > lb ? la + 0.05 : lb + 0.05) / (la > lb ? lb + 0.05 : la + 0.05);
}

static void test_dim_text(void) {
    /* disabled text is a solid grey with the same shape as the normal text: nothing is left out of the glyphs */
    uint32_t backgrounds[] = {WHITE, FACE};
    for (int b = 0; b < 2; b++) {
        Fb normal = {0}, dim = {0};
        CHECK(fb_resize(&normal, 120, 20) && fb_resize(&dim, 120, 20));
        fb_fill(&normal, rect_make(0, 0, 120, 20), backgrounds[b]);
        fb_fill(&dim, rect_make(0, 0, 120, 20), backgrounds[b]);
        fb_text(&normal, 4, 5, "Rename Part... Cmd K", BLACK, 1);
        fb_text_dim(&dim, 4, 5, "Rename Part... Cmd K", BLACK);
        int ink = 0, grey = 0, other = 0, same_shape = 1;
        uint32_t grey_colour = 0;
        for (int i = 0; i < 120 * 20; i++) {
            if ((normal.px[i] == BLACK) != (dim.px[i] != backgrounds[b])) same_shape = 0;
            if (normal.px[i] == BLACK) ink++;
            if (dim.px[i] != backgrounds[b]) {
                if (!grey_colour) grey_colour = dim.px[i];
                if (dim.px[i] == grey_colour) grey++; else other++;
            }
        }
        CHECK(ink > 100 && same_shape && grey == ink && other == 0);       /* every glyph pixel, all one colour */
        CHECK(grey_colour != BLACK && grey_colour != backgrounds[b]);
        CHECK(contrast(grey_colour, backgrounds[b]) >= 3.5);                /* readable... */
        CHECK(contrast(grey_colour, backgrounds[b]) < contrast(BLACK, backgrounds[b]) - 1.0);   /* ...but clearly lighter than enabled */
        CHECK(((grey_colour >> 16) & 0xFF) > 0x30);                          /* a visibly lighter grey than black */
        fb_free(&normal);
        fb_free(&dim);
    }
    /* the ink colour matters (a dimmed white label on black stays on the dark side), and off-screen origins are safe */
    Fb f = {0};
    CHECK(fb_resize(&f, 40, 20));
    fb_fill(&f, rect_make(0, 0, 40, 20), BLACK);
    fb_text_dim(&f, 2, 4, "On", WHITE);
    int lighter = 0;
    for (int i = 0; i < 40 * 20; i++) if (f.px[i] != BLACK) { lighter++; CHECK(f.px[i] != WHITE); }
    CHECK(lighter > 5);
    fb_text_dim(&f, -30, -5, "clipped", BLACK);
    fb_text_dim(&f, 35, 15, "clipped", BLACK);
    fb_text_dim(&f, 2, 4, "", BLACK);
    fb_free(&f);
}

static void test_bold_text(void) {
    Fb normal = {0}, bold = {0};
    CHECK(fb_resize(&normal, 100, 20) && fb_resize(&bold, 100, 20));
    fb_fill(&normal, rect_make(0, 0, 100, 20), WHITE);
    fb_fill(&bold, rect_make(0, 0, 100, 20), WHITE);
    fb_text(&normal, 4, 5, "Rename Part", BLACK, 1);
    fb_text_bold(&bold, 4, 5, "Rename Part", BLACK);
    int plain = 0, heavy = 0, superset = 1, only_black = 1;
    for (int i = 0; i < 100 * 20; i++) {
        if (normal.px[i] == BLACK) { plain++; if (bold.px[i] != BLACK) superset = 0; }
        if (bold.px[i] == BLACK) heavy++;
        if (bold.px[i] != BLACK && bold.px[i] != WHITE) only_black = 0;
    }
    CHECK(superset && only_black);                                 /* every ordinary pixel is still set, nothing greyed */
    CHECK(heavy > plain * 14 / 10 && heavy < plain * 2);           /* clearly heavier, but not a blob */
    /* nothing lands more than one pixel to the right of where the ordinary text ends */
    int last_plain = 0, last_bold = 0;
    for (int y = 0; y < 20; y++) for (int x = 0; x < 100; x++) {
        if (normal.px[y * 100 + x] == BLACK && x > last_plain) last_plain = x;
        if (bold.px[y * 100 + x] == BLACK && x > last_bold) last_bold = x;
    }
    CHECK(last_bold == last_plain + 1);
    fb_text_bold(&bold, -20, -4, "clipped", BLACK);
    fb_text_bold(&bold, 95, 15, "clipped", BLACK);
    fb_text_bold(&bold, 4, 5, "", BLACK);
    fb_free(&normal);
    fb_free(&bold);
}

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
    test_dim_text();
    test_bold_text();
    return finish();
}
