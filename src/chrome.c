#include "chrome.h"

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

void chrome_vscrollbar(Fb *fb, Rect r, double first, double visible) {
    fb_fill(fb, r, FACE);
    fb_frame(fb, r, BLACK);
    int arrow = r.w - 2 < 11 ? r.w - 2 : 11;
    Rect up = rect_make(r.x + 1, r.y + 1, r.w - 2, arrow);
    Rect down = rect_make(r.x + 1, rect_bottom(r) - arrow - 1, r.w - 2, arrow);
    fb_fill(fb, up, WHITE); fb_frame(fb, up, BLACK); scroll_arrow(fb, up, 0, -1);
    fb_fill(fb, down, WHITE); fb_frame(fb, down, BLACK); scroll_arrow(fb, down, 0, 1);

    int top = r.y + arrow + 2, span = r.h - 2 * arrow - 4;
    if (span < 1) return;
    int th = (int)(span * visible);
    if (th < 14) th = 14;
    if (th > span) th = span;
    if (first < 0) first = 0;
    if (first > 1) first = 1;
    int ty = top + (int)((span - th) * first);
    Rect thumb = rect_make(r.x + 2, ty, r.w - 4, th);
    fb_fill(fb, thumb, WHITE);
    fb_frame(fb, thumb, BLACK);
    for (int y = thumb.y + 3; y < rect_bottom(thumb) - 2; y += 2)
        fb_hline(fb, thumb.x + 3, y, thumb.w - 6, BLACK);
}

void chrome_hscrollbar(Fb *fb, Rect r, double first, double visible) {
    fb_fill(fb, r, WHITE);
    fb_hline(fb, r.x, r.y, r.w, BLACK);
    int arrow = r.h - 1;
    Rect left = rect_make(r.x, r.y, arrow + 1, r.h);
    Rect right = rect_make(rect_right(r) - arrow - 1, r.y, arrow + 1, r.h);
    fb_fill(fb, left, WHITE); fb_frame(fb, left, BLACK); scroll_arrow(fb, left, -1, 0);
    fb_fill(fb, right, WHITE); fb_frame(fb, right, BLACK); scroll_arrow(fb, right, 1, 0);

    Rect track = rect_make(rect_right(left) - 1, r.y + 1, right.x - rect_right(left) + 2, r.h - 2);
    fb_dither(fb, rect_inflate(track, -1, -1));
    int tw = (int)((track.w - 2) * visible);
    if (tw < 14) tw = 14;
    if (tw > track.w - 2) tw = track.w - 2;
    if (first < 0) first = 0;
    if (first > 1) first = 1;
    int tx = track.x + 1 + (int)((track.w - 2 - tw) * first);
    Rect thumb = rect_make(tx, r.y, tw, r.h);
    fb_fill(fb, thumb, WHITE);
    fb_frame(fb, thumb, BLACK);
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
