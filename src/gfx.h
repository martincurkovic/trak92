/* A software framebuffer and the handful of primitives the UI needs.
 * 32-bit 0xAARRGGBB. Everything clips to fb->clip. No anti-aliasing, ever. */
#ifndef GFX_H
#define GFX_H

#include <stdint.h>

#define BLACK   0xFF000000u
#define WHITE   0xFFFFFFFFu
#define FACE    0xFFAAAAAAu
#define DESKTOP 0xFF686868u

typedef struct { int x, y, w, h; } Rect;
typedef struct { uint32_t *px; int w, h; Rect clip; } Fb;

static inline Rect rect_make(int x, int y, int w, int h) { Rect r = {x, y, w, h}; return r; }
static inline int rect_right(Rect r) { return r.x + r.w; }
static inline int rect_bottom(Rect r) { return r.y + r.h; }
static inline Rect rect_inflate(Rect r, int dx, int dy) {
    return rect_make(r.x - dx, r.y - dy, r.w + 2 * dx, r.h + 2 * dy);
}
int  rect_contains(Rect r, int x, int y);
Rect rect_clip(Rect a, Rect b);

int  fb_resize(Fb *f, int w, int h);   /* 1 on success */
void fb_free(Fb *f);
void fb_set_clip(Fb *f, Rect r);       /* intersected with the framebuffer */
void fb_reset_clip(Fb *f);

void fb_pixel(Fb *f, int x, int y, uint32_t c);
void fb_fill(Fb *f, Rect r, uint32_t c);
void fb_hline(Fb *f, int x, int y, int len, uint32_t c);
void fb_vline(Fb *f, int x, int y, int len, uint32_t c);
void fb_line(Fb *f, int x0, int y0, int x1, int y1, uint32_t c);
void fb_frame(Fb *f, Rect r, uint32_t c);          /* 1px outline */
void fb_dither(Fb *f, Rect r);                     /* 50% black/white checkerboard */
void fb_diamond(Fb *f, int cx, int cy, int r, int filled, uint32_t c);
void fb_circle_fill(Fb *f, int cx, int cy, int r, uint32_t c);
/* Triangle with a flat side: dir > 0 points right (base on the left), dir < 0 left. */
void fb_triangle(Fb *f, int x, int y, int w, int h, int dir, uint32_t c);
/* Up/down pointing: dir > 0 points down. */
void fb_triangle_v(Fb *f, int x, int y, int w, int h, int dir, uint32_t c);

/* The bitmap font (src/font.c: ChiKareGo2, a Chicago 12 look, drawn from a generated table). It is proportional:
 * layout asks text_width, never "characters times a constant". A glyph is FONT_ROWS pixel rows; the capitals are
 * FONT_CAP rows tall and descenders hang another three, so a line of text needs FONT_H rows. Text is placed by the
 * top of its capitals (anything above that, such as an accent or a bracket, reaches one pixel higher). */
#define FONT_ROWS 13
#define FONT_CAP 9
#define FONT_H 12
/* Width of the ink of `s`: what to centre or right-align on. */
int  text_width(const char *s, int scale);
void fb_text(Fb *f, int x, int y, const char *s, uint32_t c, int scale);
/* How many characters of `s` fit in `max_px` (from the start). */
int  text_fit(const char *s, int max_px);
/* Disabled text: `c` blended DIM_PERCENT of the way toward the background already on screen at (x, y), so it is a
 * solid grey that reads on white and on the window grey alike. */
#define DIM_PERCENT 38
void fb_text_dim(Fb *f, int x, int y, const char *s, uint32_t c);

/* The small face (font_small.c): the original 5x7 letters, for text that should stay small, such as part names, ruler
 * and cue numbers, and the piano's note names. It is placed like the main face, by the top of its capitals. */
#define SMALL_ADVANCE 6
#define SMALL_CAP 7
#define SMALL_H 9
int  text_width_small(const char *s);
int  text_fit_small(const char *s, int max_px);   /* how many characters of `s` fit in max_px in the small face */
int  text_fit_small(const char *s, int max_px);   /* how many characters of `s` fit in max_px in the small face */
void fb_text_small(Fb *f, int x, int y, const char *s, uint32_t c);

/* font_small.c */
const char *font_small_art(int ch);      /* 35 chars: 7 rows of 5 ('#' set, '.' clear), or NULL */
int  font_small_drops(int ch);           /* 1 if the glyph hangs 2 px below the baseline */

/* font.c */
int  font_has(int ch);                   /* 1 for the printable ASCII the font draws; anything else shows as '?' */
int  font_advance(int ch);               /* pixels from one glyph's left edge to the next */
int  font_ink(int ch);                   /* width of the glyph's own pixels (a space: its advance) */
const uint16_t *font_rows(int ch);       /* FONT_ROWS words, top row first, the leftmost column in bit 15 */

#endif
