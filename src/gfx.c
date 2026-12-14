#include "gfx.h"

#include <stdlib.h>
#include <string.h>

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }
static int iabs(int a) { return a < 0 ? -a : a; }

int rect_contains(Rect r, int x, int y) {
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

Rect rect_clip(Rect a, Rect b) {
    int x0 = imax(a.x, b.x), y0 = imax(a.y, b.y);
    int x1 = imin(a.x + a.w, b.x + b.w), y1 = imin(a.y + a.h, b.y + b.h);
    return rect_make(x0, y0, imax(0, x1 - x0), imax(0, y1 - y0));
}

int fb_resize(Fb *f, int w, int h) {
    if (f->px && f->w == w && f->h == h) return 1;
    uint32_t *p = realloc(f->px, (size_t)w * (size_t)h * sizeof *p);
    if (!p) return 0;
    f->px = p;
    f->w = w;
    f->h = h;
    f->clip = rect_make(0, 0, w, h);
    return 1;
}

void fb_free(Fb *f) {
    free(f->px);
    memset(f, 0, sizeof *f);
}

void fb_set_clip(Fb *f, Rect r) { f->clip = rect_clip(r, rect_make(0, 0, f->w, f->h)); }
void fb_reset_clip(Fb *f) { f->clip = rect_make(0, 0, f->w, f->h); }

void fb_pixel(Fb *f, int x, int y, uint32_t c) {
    if (x >= f->clip.x && y >= f->clip.y && x < f->clip.x + f->clip.w && y < f->clip.y + f->clip.h)
        f->px[(size_t)y * f->w + x] = c;
}

void fb_fill(Fb *f, Rect r, uint32_t c) {
    r = rect_clip(r, f->clip);
    for (int y = r.y; y < r.y + r.h; y++) {
        uint32_t *row = f->px + (size_t)y * f->w;
        for (int x = r.x; x < r.x + r.w; x++) row[x] = c;
    }
}

void fb_hline(Fb *f, int x, int y, int len, uint32_t c) { fb_fill(f, rect_make(x, y, len, 1), c); }
void fb_vline(Fb *f, int x, int y, int len, uint32_t c) { fb_fill(f, rect_make(x, y, 1, len), c); }

void fb_line(Fb *f, int x0, int y0, int x1, int y1, uint32_t c) {
    int dx = iabs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -iabs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        fb_pixel(f, x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void fb_frame(Fb *f, Rect r, uint32_t c) {
    if (r.w <= 0 || r.h <= 0) return;
    fb_hline(f, r.x, r.y, r.w, c);
    fb_hline(f, r.x, r.y + r.h - 1, r.w, c);
    fb_vline(f, r.x, r.y, r.h, c);
    fb_vline(f, r.x + r.w - 1, r.y, r.h, c);
}

void fb_dither(Fb *f, Rect r) {
    r = rect_clip(r, f->clip);
    for (int y = r.y; y < r.y + r.h; y++)
        for (int x = r.x; x < r.x + r.w; x++)
            f->px[(size_t)y * f->w + x] = ((x + y) & 1) ? WHITE : BLACK;
}

void fb_diamond(Fb *f, int cx, int cy, int r, int filled, uint32_t c) {
    if (filled) {
        for (int dy = -r; dy <= r; dy++) {
            int half = r - iabs(dy);
            fb_hline(f, cx - half, cy + dy, 2 * half + 1, c);
        }
    } else {
        fb_line(f, cx, cy - r, cx + r, cy, c);
        fb_line(f, cx + r, cy, cx, cy + r, c);
        fb_line(f, cx, cy + r, cx - r, cy, c);
        fb_line(f, cx - r, cy, cx, cy - r, c);
    }
}

void fb_circle_fill(Fb *f, int cx, int cy, int r, uint32_t c) {
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++)
            if (dx * dx + dy * dy <= r * r + r / 2) fb_pixel(f, cx + dx, cy + dy, c);
}

void fb_triangle(Fb *f, int x, int y, int w, int h, int dir, uint32_t c) {
    for (int i = 0; i < w; i++) {
        int len = (h * (w - i) + w / 2) / w;       /* h at the base, ~0 at the tip */
        if (len < 1) len = 1;
        int col = dir > 0 ? x + i : x + w - 1 - i;
        fb_vline(f, col, y + (h - len) / 2, len, c);
    }
}

void fb_triangle_v(Fb *f, int x, int y, int w, int h, int dir, uint32_t c) {
    for (int i = 0; i < h; i++) {
        int len = (w * (h - i) + h / 2) / h;
        if (len < 1) len = 1;
        int row = dir < 0 ? y + h - 1 - i : y + i;   /* widest row first: base at the bottom if pointing up */
        fb_hline(f, x + (w - len) / 2, row, len, c);
    }
}

/* -- text ----------------------------------------------------------------- */

int text_width(const char *s, int scale) {
    int n = (int)strlen(s);
    return n > 0 ? (n * FONT_ADVANCE - 1) * scale : 0;
}

static void glyph(Fb *f, int x, int y, int ch, uint32_t c, int scale) {
    const char *art = font_art(ch);
    if (!art) return;
    int oy = font_drops(ch) ? 2 * scale : 0;
    for (int row = 0; row < 7; row++)
        for (int col = 0; col < 5; col++) {
            if (art[row * 5 + col] != '#') continue;
            int px = x + col * scale, py = y + oy + row * scale;
            if (scale == 1) fb_pixel(f, px, py, c);
            else fb_fill(f, rect_make(px, py, scale, scale), c);
        }
}

void fb_text(Fb *f, int x, int y, const char *s, uint32_t c, int scale) {
    for (; *s; s++, x += FONT_ADVANCE * scale) glyph(f, x, y, (unsigned char)*s, c, scale);
}

void fb_text_bold(Fb *f, int x, int y, const char *s, uint32_t c) {
    fb_text(f, x, y, s, c, 1);
    fb_text(f, x + 1, y, s, c, 1);
}

/* Ink moved part of the way toward the background: a solid mid-tone, which stays legible at this size.
 * (A checkerboard, the classic 1-bit "grey", leaves half of each 5x7 glyph's pixels out and cannot be read.) */
static uint32_t toward(uint32_t ink, uint32_t background, int percent) {
    uint32_t out = 0xFF000000u;
    for (int shift = 0; shift <= 16; shift += 8) {
        int a = (int)((ink >> shift) & 0xFF), b = (int)((background >> shift) & 0xFF);
        out |= (uint32_t)((a * (100 - percent) + b * percent) / 100) << shift;
    }
    return out;
}

void fb_text_dim(Fb *f, int x, int y, const char *s, uint32_t c) {
    uint32_t background = x >= 0 && y >= 0 && x < f->w && y < f->h ? f->px[y * f->w + x] : WHITE;
    uint32_t grey = toward(c, background, DIM_PERCENT);
    for (; *s; s++, x += FONT_ADVANCE) glyph(f, x, y, (unsigned char)*s, grey, 1);
}
