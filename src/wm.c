#include "wm.h"

#include "tip_text.h"

#include <stdlib.h>
#include <string.h>

Panel *panel_new(int kind, const char *title, Rect rect, int closable) {
    Panel *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->rect = rect;
    p->kind = kind;
    p->closable = closable;
    strncpy(p->title, title, sizeof p->title - 1);
    return p;
}

static void panel_destroy(Panel *p) {
    if (p->destroy) p->destroy(p);
    else free(p->data);
    free(p);
}

void wm_init(Wm *wm) { memset(wm, 0, sizeof *wm); }

void wm_free(Wm *wm) {
    for (int i = 0; i < wm->n; i++) panel_destroy(wm->panels[i]);
    memset(wm, 0, sizeof *wm);
}

Rect wm_grow_box(const Panel *p) {
    Rect c = chrome_content(p->rect);
    return rect_make(rect_right(c) - GROW_SIZE, rect_bottom(c) - GROW_SIZE, GROW_SIZE, GROW_SIZE);
}

static int imax(int a, int b) { return a > b ? a : b; }
static int imin(int a, int b) { return a < b ? a : b; }

static void keep_size(Wm *wm, const Panel *p) {
    if (p->resizable && p->kind >= 0 && p->kind < WM_KINDS) { wm->kept_w[p->kind] = p->rect.w; wm->kept_h[p->kind] = p->rect.h; }
}

Panel *wm_add(Wm *wm, Panel *p) {
    if (!p) return NULL;
    if (wm->n >= WM_MAX_PANELS) { panel_destroy(p); return NULL; }
    if (p->resizable && p->kind >= 0 && p->kind < WM_KINDS && wm->kept_w[p->kind] > 0) {
        p->rect.w = imax(p->min_w, wm->kept_w[p->kind]);
        p->rect.h = imax(p->min_h, wm->kept_h[p->kind]);
        if (wm->screen.w > 0) {                              /* it must still fit where it opens */
            p->rect.w = imax(p->min_w, imin(p->rect.w, wm->screen.w));
            p->rect.h = imax(p->min_h, imin(p->rect.h, wm->screen.h));
            p->rect.x = imax(wm->screen.x, imin(p->rect.x, rect_right(wm->screen) - p->rect.w));
            p->rect.y = imax(wm->screen.y, imin(p->rect.y, rect_bottom(wm->screen) - p->rect.h));
        }
    }
    wm->panels[wm->n++] = p;
    return p;
}

static int index_of(const Wm *wm, const Panel *p) {
    for (int i = 0; i < wm->n; i++) if (wm->panels[i] == p) return i;
    return -1;
}

void wm_remove(Wm *wm, Panel *p) {
    int at = index_of(wm, p);
    if (at < 0) return;
    if (wm->dragging == p) wm->dragging = NULL;
    if (wm->resizing == p) wm->resizing = NULL;
    keep_size(wm, p);
    for (int i = at; i + 1 < wm->n; i++) wm->panels[i] = wm->panels[i + 1];
    wm->n--;
    panel_destroy(p);
}

Panel *wm_top(const Wm *wm) { return wm->n ? wm->panels[wm->n - 1] : NULL; }

Panel *wm_find(const Wm *wm, int kind) {
    for (int i = 0; i < wm->n; i++) if (wm->panels[i]->kind == kind) return wm->panels[i];
    return NULL;
}

void wm_raise(Wm *wm, Panel *p) {
    int at = index_of(wm, p);
    if (at < 0) return;
    for (int i = at; i + 1 < wm->n; i++) wm->panels[i] = wm->panels[i + 1];
    wm->panels[wm->n - 1] = p;
}

void wm_prune(Wm *wm, const void *app) {
    for (int i = wm->n - 1; i >= 0; i--) {
        Panel *p = wm->panels[i];
        if (p->valid && !p->valid(p, app)) wm_remove(wm, p);
    }
}

/* The grow box: two squares, the small one inside the large, as on the Mac. */
static void draw_grow_box(Fb *fb, Rect b) {
    fb_fill(fb, b, FACE);
    fb_frame(fb, b, BLACK);
    fb_frame(fb, rect_make(b.x + 3, b.y + 3, 6, 6), BLACK);
    fb_fill(fb, rect_make(b.x + 6, b.y + 6, 6, 6), WHITE);
    fb_frame(fb, rect_make(b.x + 6, b.y + 6, 6, 6), BLACK);
}

void wm_draw(Wm *wm, void *app, Fb *fb, Rect screen) {
    wm->screen = screen;
    for (int i = 0; i < wm->n; i++) {
        Panel *p = wm->panels[i];

        /* Keep the title bar reachable: a window dragged off the edge, or left behind
         * when the screen shrank, would otherwise be lost for good. */
        int keep = 60;
        if (p->rect.x > rect_right(screen) - keep) p->rect.x = rect_right(screen) - keep;
        if (p->rect.x + p->rect.w < screen.x + keep) p->rect.x = screen.x + keep - p->rect.w;
        if (p->rect.y < screen.y) p->rect.y = screen.y;
        if (p->rect.y > rect_bottom(screen) - TITLE_H) p->rect.y = rect_bottom(screen) - TITLE_H;

        fb_reset_clip(fb);
        chrome_window(fb, p->rect, p->title, p == wm_top(wm), p->closable, 1);
        Rect content = chrome_content(p->rect);
        if (wm->tips) tips_block(wm->tips, rect_make(p->rect.x, p->rect.y, p->rect.w + 1, p->rect.h + 1));   /* nothing below shows through */
        if (p->draw) {
            fb_set_clip(fb, content);
            Pen pen = {fb, content.x, content.y, wm->tips};
            p->draw(p, app, &pen, rect_make(0, 0, content.w, content.h));
        }
        if (p->resizable) {
            fb_reset_clip(fb);
            draw_grow_box(fb, wm_grow_box(p));
            if (wm->tips) tips_add(wm->tips, wm_grow_box(p), tip_text(TIP_WIN_GROW));
        }
    }
    fb_reset_clip(fb);
}

static void local(const Panel *p, int x, int y, int *lx, int *ly) {
    Rect c = chrome_content(p->rect);
    *lx = x - c.x;
    *ly = y - c.y;
}

int wm_modal(const Wm *wm) {
    Panel *top = wm_top(wm);
    return top && top->modal;
}

Panel *wm_panel_at(const Wm *wm, int x, int y) {
    for (int i = wm->n - 1; i >= 0; i--) if (rect_contains(wm->panels[i]->rect, x, y)) return wm->panels[i];
    return NULL;
}

int wm_covers(const Wm *wm, int x, int y) { return wm_panel_at(wm, x, y) != NULL; }

int wm_mouse_down(Wm *wm, void *app, int x, int y) {
    if (wm_modal(wm) && !rect_contains(wm_top(wm)->rect, x, y)) return 1;   /* swallowed: it must be answered first */
    for (int i = wm->n - 1; i >= 0; i--) {
        Panel *p = wm->panels[i];
        if (!rect_contains(p->rect, x, y)) continue;
        wm_raise(wm, p);
        if (p->closable && rect_contains(chrome_close_box(p->rect), x, y)) {
            wm_remove(wm, p);
            return 1;
        }
        if (chrome_in_title(p->rect, x, y)) {
            wm->dragging = p;
            wm->drag_dx = x - p->rect.x;
            wm->drag_dy = y - p->rect.y;
            return 1;
        }
        if (p->resizable && rect_contains(wm_grow_box(p), x, y)) {
            Rect c = chrome_content(p->rect);
            wm->resizing = p;
            wm->drag_dx = rect_right(c) - x;
            wm->drag_dy = rect_bottom(c) - y;
            return 1;
        }
        if (p->mouse_down) {
            int lx, ly;
            local(p, x, y, &lx, &ly);
            p->mouse_down(p, app, lx, ly);
        }
        return 1;                       /* a click inside a window never reaches what is behind it */
    }
    return 0;
}

void wm_mouse_move(Wm *wm, void *app, int x, int y) {
    if (wm->resizing) {                                      /* the corner follows the pointer, within the screen and above the minimum */
        Panel *p = wm->resizing;
        int right = x + wm->drag_dx + 1, bottom = y + wm->drag_dy + 1;     /* the window's own edges: the content is inside the frame */
        if (wm->screen.w > 0) { right = imin(right, rect_right(wm->screen)); bottom = imin(bottom, rect_bottom(wm->screen)); }
        p->rect.w = imax(p->min_w, right - p->rect.x);
        p->rect.h = imax(p->min_h, bottom - p->rect.y);
        return;
    }
    if (wm->dragging) {
        wm->dragging->rect.x = x - wm->drag_dx;
        wm->dragging->rect.y = y - wm->drag_dy;
        return;
    }
    Panel *p = wm_top(wm);
    if (p && p->mouse_move) {
        int lx, ly;
        local(p, x, y, &lx, &ly);
        p->mouse_move(p, app, lx, ly);
    }
}

void wm_mouse_up(Wm *wm, void *app, int x, int y) {
    if (wm->resizing) { keep_size(wm, wm->resizing); wm->resizing = NULL; return; }
    if (wm->dragging) { wm->dragging = NULL; return; }
    Panel *p = wm_top(wm);
    if (p && p->mouse_up) {
        int lx, ly;
        local(p, x, y, &lx, &ly);
        p->mouse_up(p, app, lx, ly);
    }
}

int wm_key_down(Wm *wm, void *app, int key, int mods) {
    Panel *p = wm_top(wm);
    return p && p->key_down && p->key_down(p, app, key, mods);
}

int wm_autoscroll(Wm *wm, void *app, int x, int y) {
    Panel *p = wm_top(wm);
    if (!p || !p->autoscroll) return 0;
    int lx, ly;
    local(p, x, y, &lx, &ly);
    return p->autoscroll(p, app, lx, ly);
}

int wm_wheel(Wm *wm, void *app, int x, int y, int dx, int dy) {
    for (int i = wm->n - 1; i >= 0; i--) {
        Panel *p = wm->panels[i];
        if (!rect_contains(p->rect, x, y)) continue;
        if (wm_modal(wm) && p != wm_top(wm)) return 1;
        if (p->wheel) {
            int lx, ly;
            local(p, x, y, &lx, &ly);
            p->wheel(p, app, lx, ly, dx, dy);
        }
        return 1;
    }
    return wm_modal(wm);
}

void wm_song_replaced(Wm *wm) {
    for (int i = 0; i < wm->n; i++)
        if (wm->panels[i]->song_replaced) wm->panels[i]->song_replaced(wm->panels[i]);
}
