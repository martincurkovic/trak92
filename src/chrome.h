/* System 7 window chrome shared by Arrange and the floating editor panels, plus
 * the Pen: drawing relative to a window's content origin, so a panel never needs
 * to know where on the screen it is. */
#ifndef CHROME_H
#define CHROME_H

#include "gfx.h"
#include "tips.h"

#define TITLE_H 20
#define CLOSE_SIZE 11

/* The area of a window inside its frame and title bar. */
Rect chrome_content(Rect window);
Rect chrome_close_box(Rect window);
/* True if (x, y) is on the title bar of `window` (the part you drag by). */
int  chrome_in_title(Rect window, int x, int y);
/* Frame, title bar and title. Active windows have the ruled bar and a white title
 * label; inactive ones are plain white with bare text, as in System 7. */
void chrome_window(Fb *fb, Rect window, const char *title, int active, int closable, int shadow);

/* Scroll bars. `first` is where the thumb starts (0..1 of the way along) and `visible` the fraction of
 * the content it spans; see chrome_scroll_fraction for a list of rows. */
typedef struct { int arrow, start, length, thumb_pos, thumb_len; } ScrollGeom;   /* along the bar's axis */
enum { SB_NONE, SB_BACK, SB_FORWARD, SB_PAGE_BACK, SB_PAGE_FORWARD, SB_THUMB };
ScrollGeom chrome_vscroll_geom(Rect r, double first, double visible);
ScrollGeom chrome_hscroll_geom(Rect r, double first, double visible);
/* Which part of the bar (x, y) is on: an SB_* value. */
int  chrome_scroll_hit(ScrollGeom g, Rect r, int vertical, int x, int y);
void chrome_vscrollbar(Fb *fb, Rect r, double first, double visible);
void chrome_hscrollbar(Fb *fb, Rect r, double first, double visible);

/* A zoom slider: a groove with a tick for each of `n` zoom steps and a thumb on step `at` (0 is the most zoomed out). A horizontal one has the larger steps to the right, a vertical one
 * above. chrome_zoom_hit gives the step nearest (x, y), for a click or a drag; the thumb jumps from step to step. */
void chrome_zoom_slider(Fb *fb, Rect r, int vertical, int n, int at);
int  chrome_zoom_hit(Rect r, int vertical, int n, int x, int y);

/* A drop-down's open list that holds more than it shows (`n` entries, `rows` visible, `first` at the top): a scroll bar down its right edge, so it is plain that more is
 * there, as in the Mac's own long pop-ups. `list` is the list's outer rectangle. The caller keeps its text clear of LIST_BAR_W pixels on the right. chrome_list_bar_hit says what a
 * click at (x, y) on the bar does: the new `first` (an arrow moves one entry, the trough a page), or -1 if (x, y) is not on the bar. Nothing is drawn or hit if everything shows. */
#define LIST_BAR_W 15
void chrome_list_bar(Fb *fb, Rect list, int first, int n, int rows);
int  chrome_list_bar_hit(Rect list, int first, int n, int rows, int x, int y);

/* A System 7 push button: rounded, white, black label. `is_default` gets the heavy
 * outline (it answers Return); `pressed` is the inverse look while the mouse is down. */
void chrome_button(Fb *fb, Rect r, const char *label, int is_default, int pressed, int disabled);

/* The scroll thumb position for a list of `n` rows with `rows` visible and `first`
 * at the top: what to pass as chrome_vscrollbar's `first` so the thumb reaches both ends. */
double chrome_scroll_fraction(int first, int n, int rows);

/* -- Pen ------------------------------------------------------------------ */

typedef struct { Fb *fb; int ox, oy; Tips *tips; } Pen;

/* Hover help for a region (window-local); nothing happens where there is no tip table. */
static inline void pen_tip(Pen *p, Rect r, const char *text) {
    if (p->tips) tips_add(p->tips, rect_make(p->ox + r.x, p->oy + r.y, r.w, r.h), text);
}
static inline void pen_fill(Pen *p, int x, int y, int w, int h, uint32_t c) {
    fb_fill(p->fb, rect_make(p->ox + x, p->oy + y, w, h), c);
}
static inline void pen_fillr(Pen *p, Rect r, uint32_t c) { pen_fill(p, r.x, r.y, r.w, r.h, c); }
static inline void pen_frame(Pen *p, Rect r, uint32_t c) {
    fb_frame(p->fb, rect_make(p->ox + r.x, p->oy + r.y, r.w, r.h), c);
}
static inline void pen_hline(Pen *p, int x, int y, int len, uint32_t c) { fb_hline(p->fb, p->ox + x, p->oy + y, len, c); }
static inline void pen_vline(Pen *p, int x, int y, int len, uint32_t c) { fb_vline(p->fb, p->ox + x, p->oy + y, len, c); }
static inline void pen_line(Pen *p, int x0, int y0, int x1, int y1, uint32_t c) {
    fb_line(p->fb, p->ox + x0, p->oy + y0, p->ox + x1, p->oy + y1, c);
}
static inline void pen_pixel(Pen *p, int x, int y, uint32_t c) { fb_pixel(p->fb, p->ox + x, p->oy + y, c); }
static inline void pen_text(Pen *p, int x, int y, const char *s, uint32_t c, int scale) {
    fb_text(p->fb, p->ox + x, p->oy + y, s, c, scale);
}
static inline void pen_text_small(Pen *p, int x, int y, const char *s, uint32_t c) {
    fb_text_small(p->fb, p->ox + x, p->oy + y, s, c);
}
static inline void pen_dither(Pen *p, Rect r) {
    fb_dither(p->fb, rect_make(p->ox + r.x, p->oy + r.y, r.w, r.h));
}

#endif
