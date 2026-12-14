#include <math.h>
#include <stdio.h>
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

/* The font: every printable character has a glyph that fits its advance, and the face keeps its Chicago-like build. */
static void test_font(void) {
    for (int ch = 32; ch <= 126; ch++) {
        CHECK(font_has(ch));
        int adv = font_advance(ch), ink = font_ink(ch);
        CHECK(adv >= 2 && adv <= 16 && ink >= 1 && ink <= adv);
        const uint16_t *rows = font_rows(ch);
        int widest = 0, any = 0;
        for (int r = 0; r < FONT_ROWS; r++)
            for (int c = 0; c < 16; c++)
                if (rows[r] & (0x8000 >> c)) { any = 1; if (c + 1 > widest) widest = c + 1; }
        CHECK(ch == ' ' ? !any : any);
        CHECK(widest <= ink || ch == ' ');                    /* the declared ink is where the pixels end */
    }
    /* what is not in the font is drawn as '?', never as nothing and never past the table */
    CHECK(!font_has(31) && !font_has(127) && !font_has(200) && !font_has(-1));
    CHECK(font_advance(200) == font_advance('?') && font_rows(200) == font_rows('?') && font_ink(0) == font_ink('?'));
    /* the capitals are FONT_CAP rows tall, starting on row 1; a descender reaches the last row */
    for (const char *p = "EHT"; *p; p++) {
        const uint16_t *rows = font_rows(*p);
        CHECK(rows[0] == 0 && rows[1] != 0 && rows[FONT_CAP] != 0 && rows[FONT_CAP + 1] == 0);
    }
    CHECK(font_rows('g')[FONT_ROWS - 1] != 0 && font_rows('y')[FONT_ROWS - 1] != 0);
    CHECK(font_rows('x')[FONT_ROWS - 1] == 0);
    /* strokes are two pixels thick, which is what lets it be read at 1x without any bold */
    const uint16_t *h = font_rows('H');
    CHECK((h[1] & 0xC000) == 0xC000 && (h[1] & 0x3000) == 0);
}

/* The small face is the original 5x7: every glyph is 7 rows of 5 columns of '.' and '#', 6 px to the character. */
static void test_small_font(void) {
    for (int ch = 32; ch <= 126; ch++) {
        const char *art = font_small_art(ch);
        CHECK(art != NULL);
        if (!art) continue;
        CHECK(strlen(art) == 35);
        int ok = 1;
        for (int i = 0; art[i]; i++) if (art[i] != '.' && art[i] != '#') ok = 0;
        CHECK(ok);
    }
    CHECK(font_small_art(31) == NULL && font_small_art(127) == NULL);
    CHECK(text_width_small("") == 0 && text_width_small("ab") == 11);
    Fb f = {0};
    CHECK(fb_resize(&f, 20, 12));
    fb_fill(&f, rect_make(0, 0, 20, 12), WHITE);
    fb_text_small(&f, 0, 0, "I", BLACK);                      /* I: ".###." on the top row */
    CHECK(at(&f, 1, 0) == BLACK && at(&f, 0, 0) == WHITE);
    fb_fill(&f, rect_make(0, 0, 20, 12), WHITE);
    fb_text_small(&f, 0, 0, "g", BLACK);                      /* a descender drops two pixels below the capitals' rows */
    int low = 0;
    for (int x = 0; x < 20; x++) low |= at(&f, x, SMALL_CAP + 1) == BLACK;
    CHECK(low);
    fb_text_small(&f, -30, -5, "clipped", BLACK);             /* off-screen origins are safe */
    fb_text_small(&f, 15, 10, "clipped", BLACK);
    fb_text_small(&f, 2, 2, "", BLACK);
    fb_free(&f);
}

int main(void) {
    test_font();
    test_small_font();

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

    /* text: proportional. The width is the advances of all but the last glyph plus the last one's ink, so that
     * centred text is centred on what can be seen */
    CHECK(text_width("", 1) == 0);
    CHECK(text_width("ab", 1) == font_advance('a') + font_ink('b') && text_width("ab", 2) == 2 * text_width("ab", 1));
    CHECK(text_width("i", 1) < text_width("m", 1) && text_width("iiii", 1) < text_width("mmmm", 1));      /* an i is narrower than an m */
    CHECK(text_width(" ", 1) == font_advance(' '));
    CHECK(text_fit("", 100) == 0 && text_fit("hello", 1000) == 5 && text_fit("hello", 0) == 0);
    int n = text_fit("hello world", 40);
    CHECK(n > 0 && n < 11 && text_width("hello world", 1) > 40);
    char fits[16];
    snprintf(fits, sizeof fits, "%.*s", n, "hello world");
    CHECK(text_width(fits, 1) <= 40);                       /* all of what fits does, and one more would not */
    snprintf(fits, sizeof fits, "%.*s", n + 1, "hello world");
    CHECK(text_width(fits, 1) > 40);
    /* drawing sets pixels: the top row of a capital lands on the row it is drawn at, the leftmost column at x */
    Fb g = {0};
    CHECK(fb_resize(&g, 40, 30));
    fb_fill(&g, rect_make(0, 0, 40, 30), WHITE);
    fb_text(&g, 5, 8, "H", BLACK, 1);
    CHECK(at(&g, 5, 8) == BLACK && at(&g, 6, 8) == BLACK && at(&g, 5, 7) == WHITE && at(&g, 4, 8) == WHITE);
    CHECK(at(&g, 5, 8 + FONT_CAP - 1) == BLACK && at(&g, 5, 8 + FONT_CAP) == WHITE);          /* nine rows tall */
    fb_fill(&g, rect_make(0, 0, 40, 30), WHITE);
    fb_text(&g, 5, 8, "g", BLACK, 1);                       /* a descender hangs below the capitals' rows */
    int below = 0;
    for (int x = 0; x < 40; x++) if (at(&g, x, 8 + FONT_CAP) == BLACK) below = 1;
    CHECK(below);
    fb_fill(&g, rect_make(0, 0, 40, 30), WHITE);
    fb_text(&g, 5, 8, "\x01\xC3", BLACK, 1);                  /* characters the font lacks show as '?', not as blanks */
    int ink = 0;
    for (int i = 0; i < 40 * 30; i++) ink += g.px[i] == BLACK;
    CHECK(ink > 10);
    fb_free(&g);

    fb_free(&f);
    test_dim_text();
    return finish();
}
