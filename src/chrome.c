#include "chrome.h"

#include <stdlib.h>

static int imax(int a, int b) { return a > b ? a : b; }

Rect chrome_content(Rect w) {
    return rect_make(w.x + 1, w.y + TITLE_H + 2, imax(1, w.w - 2), imax(1, w.h - TITLE_H - 3));
}

Rect chrome_close_box(Rect w) {
    return rect_make(w.x + 4, w.y + (TITLE_H - CLOSE_SIZE) / 2 + 1, CLOSE_SIZE, CLOSE_SIZE);
}

int chrome_in_title(Rect w, int x, int y) {
    return rect_contains(w, x, y) && y < w.y + TITLE_H + 2;
}

void chrome_window(Fb *fb, Rect w, const char *title, int active, int closable, int shadow) {
    if (shadow) fb_fill(fb, rect_make(w.x + 1, w.y + 1, w.w, w.h), BLACK);
    fb_fill(fb, w, FACE);
    fb_frame(fb, w, BLACK);

    Rect bar = rect_make(w.x + 1, w.y + 1, w.w - 2, TITLE_H);
    fb_fill(fb, bar, WHITE);
    if (active)
        for (int y = bar.y + 3; y < rect_bottom(bar) - 2; y += 2)
            fb_hline(fb, bar.x + 1, y, bar.w - 2, BLACK);

    if (closable) {
        Rect box = chrome_close_box(w);
        fb_fill(fb, box, WHITE);
        fb_frame(fb, box, BLACK);
    }

    int tw = text_width(title, 1);
    int tx = bar.x + (bar.w - tw) / 2, ty = bar.y + (bar.h - FONT_CAP) / 2;
    if (active) fb_fill(fb, rect_make(tx - 6, bar.y + (bar.h - 13) / 2, tw + 12, 13), WHITE);
    fb_text(fb, tx, ty, title, BLACK, 1);
    fb_hline(fb, bar.x, rect_bottom(bar), bar.w, BLACK);
}

static void scroll_arrow(Fb *fb, Rect box, int dx, int dy) {
    int cx = box.x + box.w / 2, cy = box.y + box.h / 2;
    if (dx) fb_triangle(fb, cx - 2, cy - 4, 5, 9, dx, BLACK);
    else fb_triangle_v(fb, cx - 4, cy - 2, 9, 5, dy, BLACK);
}

/* Where the parts of a scroll bar are, along its axis: shared by drawing and hit-testing. */
ScrollGeom chrome_vscroll_geom(Rect r, double first, double visible) {
    ScrollGeom g;
    g.arrow = r.w - 2 < 11 ? r.w - 2 : 11;
    g.start = r.y + g.arrow + 2;
    g.length = r.h - 2 * g.arrow - 4;
    if (g.length < 1) { g.length = 0; g.thumb_pos = g.start; g.thumb_len = 0; return g; }
    g.thumb_len = (int)(g.length * visible);
    if (g.thumb_len < 14) g.thumb_len = 14;
    if (g.thumb_len > g.length) g.thumb_len = g.length;
    if (first < 0) first = 0;
    if (first > 1) first = 1;
    g.thumb_pos = g.start + (int)((g.length - g.thumb_len) * first);
    return g;
}

ScrollGeom chrome_hscroll_geom(Rect r, double first, double visible) {
    ScrollGeom g;
    g.arrow = r.h - 1;
    g.start = r.x + g.arrow;                                 /* just inside the left arrow box (which overlaps its frame) */
    g.length = r.w - 2 * g.arrow - 2;
    if (g.length < 1) { g.length = 0; g.thumb_pos = g.start; g.thumb_len = 0; return g; }
    g.thumb_len = (int)((g.length - 2) * visible);
    if (g.thumb_len < 14) g.thumb_len = 14;
    if (g.thumb_len > g.length - 2) g.thumb_len = g.length - 2;
    if (first < 0) first = 0;
    if (first > 1) first = 1;
    g.thumb_pos = g.start + 1 + (int)((g.length - 2 - g.thumb_len) * first);
    return g;
}

int chrome_scroll_hit(ScrollGeom g, Rect r, int vertical, int x, int y) {
    if (!rect_contains(r, x, y)) return SB_NONE;
    int pos = vertical ? y : x, lo = vertical ? r.y : r.x, hi = vertical ? rect_bottom(r) : rect_right(r);
    if (pos < lo + g.arrow + (vertical ? 1 : 0)) return SB_BACK;
    if (pos >= hi - g.arrow - (vertical ? 1 : 0)) return SB_FORWARD;
    if (pos < g.thumb_pos) return SB_PAGE_BACK;
    if (pos >= g.thumb_pos + g.thumb_len) return SB_PAGE_FORWARD;
    return SB_THUMB;
}

void chrome_vscrollbar(Fb *fb, Rect r, double first, double visible) {
    fb_fill(fb, r, FACE);
    fb_frame(fb, r, BLACK);
    ScrollGeom g = chrome_vscroll_geom(r, first, visible);
    Rect up = rect_make(r.x + 1, r.y + 1, r.w - 2, g.arrow);
    Rect down = rect_make(r.x + 1, rect_bottom(r) - g.arrow - 1, r.w - 2, g.arrow);
    fb_fill(fb, up, WHITE); fb_frame(fb, up, BLACK); scroll_arrow(fb, up, 0, -1);
    fb_fill(fb, down, WHITE); fb_frame(fb, down, BLACK); scroll_arrow(fb, down, 0, 1);
    if (g.length < 1) return;
    Rect thumb = rect_make(r.x + 2, g.thumb_pos, r.w - 4, g.thumb_len);
    fb_fill(fb, thumb, WHITE);
    fb_frame(fb, thumb, BLACK);
    for (int y = thumb.y + 3; y < rect_bottom(thumb) - 2; y += 2)
        fb_hline(fb, thumb.x + 3, y, thumb.w - 6, BLACK);
}

void chrome_hscrollbar(Fb *fb, Rect r, double first, double visible) {
    fb_fill(fb, r, WHITE);
    fb_hline(fb, r.x, r.y, r.w, BLACK);
    ScrollGeom g = chrome_hscroll_geom(r, first, visible);
    Rect left = rect_make(r.x, r.y, g.arrow + 1, r.h);
    Rect right = rect_make(rect_right(r) - g.arrow - 1, r.y, g.arrow + 1, r.h);
    fb_fill(fb, left, WHITE); fb_frame(fb, left, BLACK); scroll_arrow(fb, left, -1, 0);
    fb_fill(fb, right, WHITE); fb_frame(fb, right, BLACK); scroll_arrow(fb, right, 1, 0);

    Rect track = rect_make(rect_right(left) - 1, r.y + 1, right.x - rect_right(left) + 2, r.h - 2);
    fb_dither(fb, rect_inflate(track, -1, -1));
    if (g.length < 1) return;
    Rect thumb = rect_make(g.thumb_pos, r.y, g.thumb_len, r.h);
    fb_fill(fb, thumb, WHITE);
    fb_frame(fb, thumb, BLACK);
}

#define ZOOM_PAD 6                                  /* the first and last step's distance from the slider's end */

static int zoom_pos(Rect r, int vertical, int n, int i) {
    int len = (vertical ? r.h : r.w) - 2 * ZOOM_PAD - 1, k = n > 1 ? (vertical ? n - 1 - i : i) : 0;
    return (vertical ? r.y : r.x) + ZOOM_PAD + (n > 1 ? k * len / (n - 1) : len / 2);
}

void chrome_zoom_slider(Fb *fb, Rect r, int vertical, int n, int at) {
    fb_fill(fb, r, FACE);
    fb_frame(fb, r, BLACK);
    if (n < 1) return;
    if (at < 0) at = 0;
    if (at > n - 1) at = n - 1;
    int cx = r.x + r.w / 2, cy = r.y + r.h / 2;
    if (vertical) fb_vline(fb, cx, r.y + ZOOM_PAD, r.h - 2 * ZOOM_PAD, BLACK);
    else fb_hline(fb, r.x + ZOOM_PAD, cy, r.w - 2 * ZOOM_PAD, BLACK);
    for (int i = 0; i < n; i++) {                                    /* a tick for each step */
        int pos = zoom_pos(r, vertical, n, i);
        if (vertical) fb_hline(fb, cx - 3, pos, 7, BLACK);
        else fb_vline(fb, pos, cy - 3, 7, BLACK);
    }
    int pos = zoom_pos(r, vertical, n, at);
    Rect thumb = vertical ? rect_make(r.x + 2, pos - 3, r.w - 4, 7) : rect_make(pos - 3, r.y + 2, 7, r.h - 4);
    fb_fill(fb, thumb, WHITE);
    fb_frame(fb, thumb, BLACK);
    if (vertical) fb_hline(fb, thumb.x + 2, pos, thumb.w - 4, BLACK);   /* a line across its middle */
    else fb_vline(fb, pos, thumb.y + 2, thumb.h - 4, BLACK);
}

int chrome_zoom_hit(Rect r, int vertical, int n, int x, int y) {
    int best = 0, away = 1 << 30, here = vertical ? y : x;
    for (int i = 0; i < n; i++) {
        int d = abs(zoom_pos(r, vertical, n, i) - here);
        if (d < away) { away = d; best = i; }
    }
    return best;
}

double chrome_scroll_fraction(int first, int n, int rows) {
    return n > rows ? (double)first / (n - rows) : 0.0;
}

void chrome_button(Fb *fb, Rect r, const char *label, int is_default, int pressed, int disabled) {
    if (is_default && !disabled) {                       /* the ring sits outside the button */
        Rect ring = rect_inflate(r, 3, 3);
        fb_frame(fb, ring, BLACK);
        fb_frame(fb, rect_inflate(r, 2, 2), BLACK);
        fb_pixel(fb, ring.x, ring.y, FACE);
        fb_pixel(fb, rect_right(ring) - 1, ring.y, FACE);
        fb_pixel(fb, ring.x, rect_bottom(ring) - 1, FACE);
        fb_pixel(fb, rect_right(ring) - 1, rect_bottom(ring) - 1, FACE);
    }
    fb_fill(fb, r, pressed ? BLACK : WHITE);
    fb_frame(fb, r, BLACK);
    uint32_t ink = pressed ? WHITE : BLACK;
    fb_pixel(fb, r.x, r.y, FACE);                         /* round the corners */
    fb_pixel(fb, rect_right(r) - 1, r.y, FACE);
    fb_pixel(fb, r.x, rect_bottom(r) - 1, FACE);
    fb_pixel(fb, rect_right(r) - 1, rect_bottom(r) - 1, FACE);
    fb_pixel(fb, r.x + 1, r.y + 1, BLACK);
    fb_pixel(fb, rect_right(r) - 2, r.y + 1, BLACK);
    fb_pixel(fb, r.x + 1, rect_bottom(r) - 2, BLACK);
    fb_pixel(fb, rect_right(r) - 2, rect_bottom(r) - 2, BLACK);
    int tx = r.x + (r.w - text_width(label, 1)) / 2, ty = r.y + (r.h - FONT_CAP) / 2;
    if (disabled) fb_text_dim(fb, tx, ty, label, BLACK);
    else fb_text(fb, tx, ty, label, ink, 1);
}

static Rect list_bar_rect(Rect list) { return rect_make(list.x + list.w - LIST_BAR_W - 1, list.y + 1, LIST_BAR_W, list.h - 2); }

void chrome_list_bar(Fb *fb, Rect list, int first, int n, int rows) {
    if (n <= rows) return;
    Rect bar = list_bar_rect(list);
    fb_vline(fb, bar.x - 1, bar.y, bar.h, BLACK);                                   /* a rule between the entries and the bar */
    chrome_vscrollbar(fb, bar, chrome_scroll_fraction(first, n, rows), (double)rows / n);
}

int chrome_list_bar_hit(Rect list, int first, int n, int rows, int x, int y) {
    if (n <= rows) return -1;
    Rect bar = list_bar_rect(list);
    if (!rect_contains(bar, x, y)) return -1;
    ScrollGeom g = chrome_vscroll_geom(bar, chrome_scroll_fraction(first, n, rows), (double)rows / n);
    int part = chrome_scroll_hit(g, bar, 1, x, y), to = first;
    if (part == SB_BACK) to = first - 1;
    else if (part == SB_FORWARD) to = first + 1;
    else if (part == SB_PAGE_BACK) to = first - rows;
    else if (part == SB_PAGE_FORWARD) to = first + rows;
    return to < 0 ? 0 : to > n - rows ? n - rows : to;
}

