#include "tips.h"

#include <stdio.h>
#include <string.h>

void tips_init(Tips *t) {
    memset(t, 0, sizeof *t);
    t->delay = TIP_DELAY;
    t->enabled = 1;
}

void tips_begin(Tips *t) { t->n = 0; }

void tips_add(Tips *t, Rect r, const char *text) {
    if (t->n >= TIPS_MAX || r.w <= 0 || r.h <= 0 || !text) return;
    Tip *tip = &t->items[t->n++];
    tip->r = r;
    tip->blocker = 0;
    snprintf(tip->text, sizeof tip->text, "%s", text);
}

void tips_block(Tips *t, Rect r) {
    if (t->n >= TIPS_MAX || r.w <= 0 || r.h <= 0) return;
    Tip *tip = &t->items[t->n++];
    tip->r = r;
    tip->blocker = 1;
    tip->text[0] = 0;
}

/* The topmost region under the pointer: the last one added that contains it. */
static const Tip *under_pointer(const Tips *t) {
    if (!t->have_pointer) return NULL;
    for (int i = t->n - 1; i >= 0; i--)
        if (rect_contains(t->items[i].r, t->mx, t->my)) return &t->items[i];
    return NULL;
}

void tips_pointer(Tips *t, int x, int y, double now) {
    if (t->have_pointer && x == t->mx && y == t->my) return;
    t->mx = x;
    t->my = y;
    t->have_pointer = 1;
    t->dismissed = 0;
    if (t->showing && rect_contains(t->shown_rect, x, y)) return;      /* moving about inside the region: it stays */
    t->showing = 0;
    t->moved_at = now;
}

void tips_dismiss(Tips *t) {
    t->showing = 0;
    t->dismissed = 1;
}

const char *tips_current(Tips *t, double now, Rect *region) {
    if (!t->enabled || t->dismissed) return NULL;
    const Tip *tip = under_pointer(t);
    if (!tip || tip->blocker) { t->showing = 0; return NULL; }
    if (!t->showing && now - t->moved_at < t->delay) return NULL;
    t->showing = 1;
    t->shown_rect = tip->r;
    if (region) *region = tip->r;
    return tip->text;
}

int tips_waiting(const Tips *t, double now) {
    if (!t->enabled || t->dismissed || t->showing) return 0;
    const Tip *tip = under_pointer(t);
    return tip && !tip->blocker && now - t->moved_at < t->delay;
}

#define TIP_LINE_H 11                  /* a line of the small font and a little air: tips use it, as help text should not shout */

void tips_draw(Tips *t, Fb *fb, double now, Rect screen) {
    Rect region;
    const char *text = tips_current(t, now, &region);
    if (!text) return;
    char lines[2][TIP_TEXT];
    const char *nl = strchr(text, '\n');
    int count = nl ? 2 : 1, widest = 0;
    if (nl) {
        snprintf(lines[0], sizeof lines[0], "%.*s", (int)(nl - text), text);
        snprintf(lines[1], sizeof lines[1], "%s", nl + 1);
    } else {
        snprintf(lines[0], sizeof lines[0], "%s", text);
    }
    for (int i = 0; i < count; i++) { int w = text_width_small(lines[i]); if (w > widest) widest = w; }
    int w = widest + 10, h = count * TIP_LINE_H + 4;
    if (w > screen.w - 4) w = screen.w - 4;
    /* Below and to the right of the pointer; flipped to the other side if that would leave the screen. */
    int x = t->mx + 12, y = t->my + 18;
    if (x + w + 1 > rect_right(screen)) x = t->mx - w - 6;
    if (y + h + 1 > rect_bottom(screen)) y = t->my - h - 6;
    if (x < screen.x) x = screen.x;
    if (y < screen.y) y = screen.y;
    Rect box = rect_make(x, y, w, h);
    fb_fill(fb, rect_make(x + 1, y + 1, w, h), BLACK);                  /* the System 7 drop shadow */
    fb_fill(fb, box, WHITE);
    fb_frame(fb, box, BLACK);
    fb_set_clip(fb, rect_inflate(box, -1, -1));
    for (int i = 0; i < count; i++) fb_text_small(fb, x + 5, y + 3 + i * TIP_LINE_H, lines[i], BLACK);
    fb_reset_clip(fb);
}
