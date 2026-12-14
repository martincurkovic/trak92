/* System 7 window chrome shared by Arrange and the floating editor panels, plus
 * the Pen: drawing relative to a window's content origin, so a panel never needs
 * to know where on the screen it is. */
#ifndef CHROME_H
#define CHROME_H

#include "gfx.h"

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

void chrome_vscrollbar(Fb *fb, Rect r, double first, double visible);
void chrome_hscrollbar(Fb *fb, Rect r, double first, double visible);

/* A System 7 push button: rounded, white, black label. `is_default` gets the heavy
 * outline (it answers Return); `pressed` is the inverse look while the mouse is down. */
void chrome_button(Fb *fb, Rect r, const char *label, int is_default, int pressed, int disabled);

/* The scroll thumb position for a list of `n` rows with `rows` visible and `first`
 * at the top: what to pass as chrome_vscrollbar's `first` so the thumb reaches both ends. */
double chrome_scroll_fraction(int first, int n, int rows);

/* -- Pen ------------------------------------------------------------------ */

typedef struct { Fb *fb; int ox, oy; } Pen;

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
static inline void pen_dither(Pen *p, Rect r) {
    fb_dither(p->fb, rect_make(p->ox + r.x, p->oy + r.y, r.w, r.h));
}

#endif
