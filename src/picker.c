/* The picker: a list of choices with OK and Cancel, for things like which MIDI output to use. Like the other dialogs it only
 * records an answer; the app reads it with picker_result / picker_selected and removes it. Click or the arrow keys choose, a
 * double-click or Return is OK, Esc cancels, and the list scrolls (wheel, arrows) when it is longer than the window. */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"          /* MOD_CMD */
#include "chrome.h"
#include "dialogs.h"
#include "menu.h"

#define WIDTH 380
#define MARGIN 14
#define ROW_H 16
#define VISIBLE 10
#define BUTTON_W 76
#define BUTTON_H 22
#define PICK_TEXT 128

typedef struct {
    char prompt[96];
    char (*item)[PICK_TEXT];
    int n, selected, first;
    int result;                       /* 0 open, 1 OK, -1 cancelled */
    int pressed, inside;              /* a button held */
    double last_click;                /* for the double-click */
    int last_row;
    int rows;                         /* how many rows the list shows */
} Picker;

enum { BTN_NONE = 0, BTN_CANCEL, BTN_OK };

static Rect list_rect(const Picker *pk, int w) { return rect_make(MARGIN, 30, w - 2 * MARGIN, pk->rows * ROW_H + 4); }
static Rect ok_rect(const Picker *pk, int w) { return rect_make(w - MARGIN - BUTTON_W, 30 + pk->rows * ROW_H + 4 + 14, BUTTON_W, BUTTON_H); }
static Rect cancel_rect(const Picker *pk, int w) { return rect_make(w - MARGIN - 2 * BUTTON_W - 16, ok_rect(pk, w).y, BUTTON_W, BUTTON_H); }

static void keep_visible(Picker *pk) {
    if (pk->selected < pk->first) pk->first = pk->selected;
    if (pk->selected >= pk->first + pk->rows) pk->first = pk->selected - pk->rows + 1;
    if (pk->first > pk->n - pk->rows) pk->first = pk->n - pk->rows;
    if (pk->first < 0) pk->first = 0;
}

static void draw(Panel *p, void *app, Pen *pen, Rect content) {
    (void)app;
    Picker *pk = p->data;
    pen_fill(pen, 0, 0, content.w, content.h, FACE);
    pen_text(pen, MARGIN, 8, pk->prompt, BLACK, 1);
    Rect l = list_rect(pk, content.w);
    pen_fillr(pen, l, WHITE);
    pen_frame(pen, l, BLACK);
    for (int r = 0; r < pk->rows; r++) {
        int i = pk->first + r;
        if (i >= pk->n) break;
        Rect row = rect_make(l.x + 2, l.y + 2 + r * ROW_H, l.w - 4 - (pk->n > pk->rows ? 10 : 0), ROW_H);
        int sel = i == pk->selected;
        if (sel) pen_fillr(pen, row, BLACK);
        char shown[PICK_TEXT];
        snprintf(shown, sizeof shown, "%s", pk->item[i]);
        while (shown[0] && text_width(shown, 1) > row.w - 10) shown[strlen(shown) - 1] = 0;     /* cut at the edge, never run past it */
        pen_text(pen, row.x + 5, row.y + 2, shown, sel ? WHITE : BLACK, 1);
    }
    if (pk->n > pk->rows) {                                            /* a slim scroll track: where the window of rows is in the list */
        int tx = l.x + l.w - 9, ty = l.y + 2, th = l.h - 4;
        pen_vline(pen, tx - 1, ty, th, BLACK);
        int bar = th * pk->rows / pk->n, at = ty + (th - bar) * pk->first / (pk->n - pk->rows);
        pen_fill(pen, tx, at, 7, bar < 6 ? 6 : bar, BLACK);
    }
    Rect cancel = cancel_rect(pk, content.w), ok = ok_rect(pk, content.w);
    cancel.x += pen->ox; cancel.y += pen->oy;
    ok.x += pen->ox; ok.y += pen->oy;
    chrome_button(pen->fb, cancel, "Cancel", 0, pk->pressed == BTN_CANCEL && pk->inside, 0);
    chrome_button(pen->fb, ok, "OK", 1, pk->pressed == BTN_OK && pk->inside, 0);
}

static int button_at(const Picker *pk, const Panel *p, int x, int y) {
    Rect c = chrome_content(p->rect);
    if (rect_contains(cancel_rect(pk, c.w), x, y)) return BTN_CANCEL;
    if (rect_contains(ok_rect(pk, c.w), x, y)) return BTN_OK;
    return BTN_NONE;
}

static int mouse_down(Panel *p, void *app, int x, int y) {
    (void)app;
    Picker *pk = p->data;
    Rect c = chrome_content(p->rect), l = list_rect(pk, c.w);
    if (rect_contains(l, x, y)) {
        int row = pk->first + (y - l.y - 2) / ROW_H;
        if (row >= 0 && row < pk->n) {
            double now = clock_now();
            if (row == pk->last_row && now - pk->last_click < 0.4) pk->result = 1;             /* a double-click is OK */
            pk->last_row = row;
            pk->last_click = now;
            pk->selected = row;
        }
        return 1;
    }
    int b = button_at(pk, p, x, y);
    pk->pressed = b;
    pk->inside = b != BTN_NONE;
    return b != BTN_NONE;
}

static void mouse_move(Panel *p, void *app, int x, int y) {
    (void)app;
    Picker *pk = p->data;
    if (pk->pressed) pk->inside = button_at(pk, p, x, y) == pk->pressed;
}

static void mouse_up(Panel *p, void *app, int x, int y) {
    (void)app;
    Picker *pk = p->data;
    int was = pk->pressed;
    pk->pressed = BTN_NONE;
    if (!was || button_at(pk, p, x, y) != was) return;
    pk->result = was == BTN_CANCEL ? -1 : 1;
}

static void wheel(Panel *p, void *app, int x, int y, int dx, int dy) {
    (void)app; (void)x; (void)y; (void)dx;
    Picker *pk = p->data;
    pk->first -= dy;
    if (pk->first > pk->n - pk->rows) pk->first = pk->n - pk->rows;
    if (pk->first < 0) pk->first = 0;
}

static int key_down(Panel *p, void *app, int key, int mods) {
    (void)app;
    Picker *pk = p->data;
    if (mods & MOD_CMD) return 1;                               /* modal: no shortcuts */
    if (key == SDLK_ESCAPE) pk->result = -1;
    else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) pk->result = 1;
    else if (key == SDLK_UP && pk->selected > 0) { pk->selected--; keep_visible(pk); }
    else if (key == SDLK_DOWN && pk->selected < pk->n - 1) { pk->selected++; keep_visible(pk); }
    else if (key == SDLK_HOME) { pk->selected = 0; keep_visible(pk); }
    else if (key == SDLK_END) { pk->selected = pk->n - 1; keep_visible(pk); }
    return 1;
}

static void destroy(Panel *p) {
    Picker *pk = p->data;
    if (pk) free(pk->item);
    free(pk);
}

Panel *picker_new(int canvas_w, int canvas_h, const char *title, const char *prompt, const char *const *items, int n, int selected) {
    if (n < 1) return NULL;
    Picker *pk = calloc(1, sizeof *pk);
    if (!pk) return NULL;
    pk->item = calloc((size_t)n, sizeof *pk->item);
    if (!pk->item) { free(pk); return NULL; }
    for (int i = 0; i < n; i++) snprintf(pk->item[i], PICK_TEXT, "%s", items[i]);
    snprintf(pk->prompt, sizeof pk->prompt, "%s", prompt);
    pk->n = n;
    pk->selected = selected >= 0 && selected < n ? selected : 0;
    pk->rows = n < VISIBLE ? (n < 3 ? 3 : n) : VISIBLE;
    keep_visible(pk);
    int h = 30 + pk->rows * ROW_H + 4 + 14 + BUTTON_H + MARGIN + TITLE_H + 3, w = WIDTH < canvas_w - 8 ? WIDTH : canvas_w - 8;
    if (h > canvas_h - 8) { pk->rows = 3; h = 30 + pk->rows * ROW_H + 4 + 14 + BUTTON_H + MARGIN + TITLE_H + 3; }
    int y = (canvas_h - h) / 3;
    Rect rect = rect_make((canvas_w - w) / 2, y > MENU_BAR_H + 8 ? y : MENU_BAR_H + 8, w, h);
    Panel *p = panel_new(PANEL_PICKER, title, rect, 0);
    if (!p) { free(pk->item); free(pk); return NULL; }
    p->data = pk;
    p->destroy = destroy;
    p->modal = 1;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->mouse_move = mouse_move;
    p->mouse_up = mouse_up;
    p->wheel = wheel;
    p->key_down = key_down;
    return p;
}

int picker_result(const Panel *p) { return p ? ((const Picker *)p->data)->result : 0; }
int picker_selected(const Panel *p) { return p ? ((const Picker *)p->data)->selected : -1; }
