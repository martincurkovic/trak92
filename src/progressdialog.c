/* A progress window for a job that takes a while (rendering an audio mix): what it is doing, a bar, and Cancel. Modal; it only records that Cancel (or Esc) was asked for, and the job reads it. */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"          /* MOD_ */
#include "chrome.h"
#include "dialogs.h"
#include "menu.h"

#define WIDTH 320
#define HEIGHT 112
#define MARGIN 16
#define BAR_H 14
#define BUTTON_W 80
#define BUTTON_H 22

typedef struct {
    char label[64];
    double fraction;
    int pressed, inside, cancelled;
} Progress;

static Rect button_rect(int w, int h) { return rect_make(w - MARGIN - BUTTON_W, h - 12 - BUTTON_H, BUTTON_W, BUTTON_H); }

static void draw(Panel *p, void *app, Pen *pen, Rect content) {
    (void)app;
    Progress *d = p->data;
    pen_fill(pen, 0, 0, content.w, content.h, FACE);
    pen_text(pen, MARGIN, 14, d->label, BLACK, 1);
    Rect bar = rect_make(MARGIN, 34, content.w - 2 * MARGIN, BAR_H);
    pen_fillr(pen, bar, WHITE);
    int fill = (int)((bar.w - 4) * (d->fraction < 0 ? 0 : d->fraction > 1 ? 1 : d->fraction));
    pen_fill(pen, bar.x + 2, bar.y + 2, fill, bar.h - 4, BLACK);
    pen_frame(pen, bar, BLACK);
    Rect r = button_rect(content.w, content.h);
    r.x += pen->ox; r.y += pen->oy;
    chrome_button(pen->fb, r, d->cancelled ? "Stopping..." : "Cancel", 1, d->pressed && d->inside, d->cancelled);
}

static int mouse_down(Panel *p, void *app, int x, int y) {
    (void)app;
    Progress *d = p->data;
    Rect c = chrome_content(p->rect);
    d->pressed = rect_contains(button_rect(c.w, c.h), x, y);
    d->inside = d->pressed;
    return 1;
}

static void mouse_move(Panel *p, void *app, int x, int y) {
    (void)app;
    Progress *d = p->data;
    Rect c = chrome_content(p->rect);
    if (d->pressed) d->inside = rect_contains(button_rect(c.w, c.h), x, y);
}

static void mouse_up(Panel *p, void *app, int x, int y) {
    (void)app;
    Progress *d = p->data;
    Rect c = chrome_content(p->rect);
    if (d->pressed && rect_contains(button_rect(c.w, c.h), x, y)) d->cancelled = 1;
    d->pressed = 0;
}

static int key_down(Panel *p, void *app, int key, int mods) {
    (void)app; (void)mods;
    Progress *d = p->data;
    if (key == SDLK_ESCAPE) d->cancelled = 1;
    return 1;                                                                                /* modal: nothing else is heard */
}

static void destroy(Panel *p) {
    free(p->data);
    p->data = NULL;
}

Panel *progressdialog_new(int canvas_w, int canvas_h, const char *title) {
    Progress *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    int y = (canvas_h - HEIGHT) / 3;
    Panel *p = panel_new(PANEL_PROGRESS, title, rect_make((canvas_w - WIDTH) / 2, y > MENU_BAR_H + 8 ? y : MENU_BAR_H + 8, WIDTH, HEIGHT), 0);
    if (!p) { free(d); return NULL; }
    p->data = d;
    p->modal = 1;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->mouse_move = mouse_move;
    p->mouse_up = mouse_up;
    p->key_down = key_down;
    p->destroy = destroy;
    return p;
}

void progressdialog_set(Panel *p, const char *label, double fraction) {
    if (!p || !p->data) return;
    Progress *d = p->data;
    snprintf(d->label, sizeof d->label, "%s", label ? label : "");
    d->fraction = fraction;
}

int progressdialog_cancelled(const Panel *p) { return p && p->data && ((const Progress *)p->data)->cancelled; }
