/* Time Signature: Bar (when adding), Number of Beats, and Note Value, which is a list of the only values a beat can be (1, 2, 4, 8, 16, 32).
 * It records an answer and the app reads it (see dialogs.h). */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"          /* MOD_ */
#include "chrome.h"
#include "dialogs.h"
#include "menu.h"

#define WIDTH 300
#define ROW_H 28
#define ROW_Y 14
#define CTRL_X 140
#define CTRL_W 140
#define CTRL_H 22
#define LIST_ROW 16
#define BUTTON_W 80
#define BUTTON_H 22

enum { F_BAR, F_BEATS, F_NOTE, F_COUNT };
static const char *const LABEL[F_COUNT] = {"Bar:", "Number of Beats:", "Note Value:"};
static const int VALUES[] = {1, 2, 4, 8, 16, 32};
#define NVALUES ((int)(sizeof VALUES / sizeof *VALUES))

typedef struct {
    int with_bar;                       /* the Bar field is there (not for the song's opening signature) */
    char number[F_COUNT][6];
    int fresh;                          /* the focused number field has not been typed in: the first digit replaces what is there */
    int choice;                         /* index into VALUES */
    char ahead[4];                      /* digits typed in the Note Value field, to find an entry by its start */
    int focus, open, pressed, inside, result;
} SigDialog;

enum { BTN_NONE = 0, BTN_CANCEL, BTN_OK };

static int is_number(int f) { return f != F_NOTE; }
static int shown(const SigDialog *d, int f) { return f != F_BAR || d->with_bar; }
/* A field's row: the fields that are shown are stacked from the top, so Number of Beats is always directly above Note Value. */
static int row_of(const SigDialog *d, int f) { return f - (d->with_bar ? 0 : 1); }
static Rect ctrl_rect(const SigDialog *d, int f) { return rect_make(CTRL_X, ROW_Y + row_of(d, f) * ROW_H, CTRL_W, CTRL_H); }
static Rect list_rect(const SigDialog *d) { Rect c = ctrl_rect(d, F_NOTE); return rect_make(c.x, c.y + c.h - 1, c.w, NVALUES * LIST_ROW + 2); }
#define EXTRA_H (TITLE_H + 6)                                                  /* the window's title bar and edges, on top of the content */
static int height_of(const SigDialog *d) {                                     /* tall enough that the Note Value list, which drops over the buttons, is not cut off */
    int natural = ROW_Y + (d->with_bar ? 3 : 2) * ROW_H + 8 + BUTTON_H + 12;
    int with_list = ctrl_rect(d, F_NOTE).y + CTRL_H + NVALUES * LIST_ROW + 6;
    return EXTRA_H + (natural > with_list ? natural : with_list);
}
static Rect button_rect(int which, int w, int h) {
    int y = h - 12 - BUTTON_H;
    return which == BTN_OK ? rect_make(w - 12 - BUTTON_W, y, BUTTON_W, BUTTON_H) : rect_make(w - 12 - BUTTON_W - 18 - BUTTON_W, y, BUTTON_W, BUTTON_H);
}

static void focus_on(SigDialog *d, int f) { d->focus = f; d->fresh = 1; d->ahead[0] = 0; }

static void draw(Panel *p, void *app, Pen *pen, Rect content) {
    (void)app;
    SigDialog *d = p->data;
    pen_fill(pen, 0, 0, content.w, content.h, FACE);
    for (int f = 0; f < F_COUNT; f++) {
        if (!shown(d, f)) continue;
        Rect r = ctrl_rect(d, f);
        pen_text(pen, 12, r.y + 7, LABEL[f], BLACK, 1);
        pen_fillr(pen, r, WHITE);
        pen_frame(pen, r, BLACK);
        if (d->focus == f) pen_frame(pen, rect_inflate(r, -2, -2), BLACK);
        if (is_number(f)) {
            char text[10];
            snprintf(text, sizeof text, "%s%s", d->number[f], d->focus == f ? "|" : "");
            pen_text(pen, r.x + 6, r.y + 7, text, BLACK, 1);
        } else {
            char text[8];
            snprintf(text, sizeof text, "%d", VALUES[d->choice]);
            pen_text(pen, r.x + 6, r.y + 7, text, BLACK, 1);
            for (int i = 0; i < 5; i++) pen_fill(pen, r.x + r.w - 17 + i, r.y + 8 + i, 9 - 2 * i, 1, BLACK);
        }
    }
    for (int b = BTN_CANCEL; b <= BTN_OK; b++) {
        Rect r = button_rect(b, content.w, content.h);
        r.x += pen->ox; r.y += pen->oy;
        chrome_button(pen->fb, r, b == BTN_OK ? "OK" : "Cancel", b == BTN_OK, d->pressed == b && d->inside, 0);
    }
    if (d->open) {                                                             /* the list, over everything else */
        Rect lr = list_rect(d);
        pen_fillr(pen, lr, WHITE);
        pen_frame(pen, lr, BLACK);
        for (int i = 0; i < NVALUES; i++) {
            int y = lr.y + 1 + i * LIST_ROW, chosen = i == d->choice;
            if (chosen) pen_fill(pen, lr.x + 1, y, lr.w - 2, LIST_ROW, BLACK);
            char text[8];
            snprintf(text, sizeof text, "%d", VALUES[i]);
            pen_text(pen, lr.x + 8, y + 4, text, chosen ? WHITE : BLACK, 1);
        }
    }
}

static int button_at(const Panel *p, int x, int y) {
    Rect c = chrome_content(p->rect);
    for (int b = BTN_CANCEL; b <= BTN_OK; b++) if (rect_contains(button_rect(b, c.w, c.h), x, y)) return b;
    return BTN_NONE;
}

static int mouse_down(Panel *p, void *app, int x, int y) {
    (void)app;
    SigDialog *d = p->data;
    if (d->open) {                                                             /* the list takes the click, wherever it lands */
        Rect lr = list_rect(d);
        d->open = 0;
        if (rect_contains(lr, x, y)) {
            int i = (y - lr.y - 1) / LIST_ROW;
            if (i >= 0 && i < NVALUES) d->choice = i;
        }
        return 1;
    }
    for (int f = 0; f < F_COUNT; f++)
        if (shown(d, f) && rect_contains(ctrl_rect(d, f), x, y)) {
            focus_on(d, f);
            if (f == F_NOTE) d->open = 1;
            return 1;
        }
    int b = button_at(p, x, y);
    d->pressed = b;
    d->inside = b != BTN_NONE;
    return 1;
}

static void mouse_move(Panel *p, void *app, int x, int y) {
    (void)app;
    SigDialog *d = p->data;
    if (d->pressed) d->inside = button_at(p, x, y) == d->pressed;
}

static void mouse_up(Panel *p, void *app, int x, int y) {
    (void)app;
    SigDialog *d = p->data;
    int was = d->pressed;
    d->pressed = BTN_NONE;
    if (!was || button_at(p, x, y) != was) return;
    d->result = was == BTN_OK ? 1 : -1;
}

static void next_field(SigDialog *d, int delta) {
    int f = d->focus;
    do f = (f + delta + F_COUNT) % F_COUNT; while (!shown(d, f));
    focus_on(d, f);
}

static int key_down(Panel *p, void *app, int key, int mods) {
    (void)app;
    SigDialog *d = p->data;
    if (mods & MOD_CMD) return 1;                                              /* modal: no shortcuts */
    if (d->open) {
        if (key == SDLK_ESCAPE || key == SDLK_RETURN || key == SDLK_KP_ENTER) d->open = 0;
        else if (key == SDLK_UP && d->choice > 0) d->choice--;
        else if (key == SDLK_DOWN && d->choice < NVALUES - 1) d->choice++;
        return 1;
    }
    switch (key) {
    case SDLK_ESCAPE: d->result = -1; return 1;
    case SDLK_RETURN: case SDLK_KP_ENTER: d->result = 1; return 1;
    case SDLK_TAB: next_field(d, (mods & MOD_SHIFT) ? -1 : 1); return 1;
    case SDLK_UP: case SDLK_DOWN:
        if (d->focus == F_NOTE) {
            int c = d->choice + (key == SDLK_UP ? -1 : 1);
            if (c >= 0 && c < NVALUES) d->choice = c;
        } else next_field(d, key == SDLK_UP ? -1 : 1);
        return 1;
    case SDLK_SPACE: if (d->focus == F_NOTE) { d->open = 1; return 1; } break;
    default: break;
    }
    int digit = key >= SDLK_0 && key <= SDLK_9 ? key - SDLK_0 : key >= SDLK_KP_1 && key <= SDLK_KP_9 ? key - SDLK_KP_1 + 1 : key == SDLK_KP_0 ? 0 : -1;
    if (d->focus == F_NOTE) {                                                  /* type a value to find it in the list (1, then 6, is 16) */
        if (digit < 0) return 1;
        size_t n = strlen(d->ahead);
        if (n >= sizeof d->ahead - 1) n = 0;
        d->ahead[n] = (char)('0' + digit);
        d->ahead[n + 1] = 0;
        for (int i = 0; i < NVALUES; i++) {
            char text[8];
            snprintf(text, sizeof text, "%d", VALUES[i]);
            if (strncmp(text, d->ahead, strlen(d->ahead)) == 0) { d->choice = i; return 1; }
        }
        d->ahead[0] = (char)('0' + digit);                                     /* nothing starts so: start over with this digit */
        d->ahead[1] = 0;
        for (int i = 0; i < NVALUES; i++) {
            char text[8];
            snprintf(text, sizeof text, "%d", VALUES[i]);
            if (text[0] == d->ahead[0]) { d->choice = i; break; }
        }
        return 1;
    }
    char *t = d->number[d->focus];
    size_t n = strlen(t), limit = d->focus == F_BAR ? 5 : 2;
    if (digit >= 0) {
        if (d->fresh) { t[0] = 0; n = 0; d->fresh = 0; }
        if (n < limit) { t[n] = (char)('0' + digit); t[n + 1] = 0; }
    } else if ((key == SDLK_BACKSPACE || key == SDLK_DELETE) && n) { t[n - 1] = 0; d->fresh = 0; }
    return 1;
}

Panel *sigdialog_new(int canvas_w, int canvas_h, const char *title, int with_bar, int bar, int num, int den) {
    SigDialog *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->with_bar = with_bar;
    snprintf(d->number[F_BAR], sizeof d->number[0], "%d", bar < 1 ? 1 : bar > 99999 ? 99999 : bar);
    snprintf(d->number[F_BEATS], sizeof d->number[0], "%d", num < 1 ? 1 : num > 32 ? 32 : num);
    for (int i = 0; i < NVALUES; i++) if (VALUES[i] == den) d->choice = i;
    if (den != VALUES[d->choice]) d->choice = 2;                               /* not a note value: a quarter */
    focus_on(d, with_bar ? F_BAR : F_BEATS);
    int w = WIDTH < canvas_w - 8 ? WIDTH : canvas_w - 8, h = height_of(d) < canvas_h - 40 ? height_of(d) : canvas_h - 40;
    int y = (canvas_h - h) / 3;
    Panel *p = panel_new(PANEL_SIG, title, rect_make((canvas_w - w) / 2, y > MENU_BAR_H + 8 ? y : MENU_BAR_H + 8, w, h), 0);
    if (!p) { free(d); return NULL; }
    p->data = d;
    p->modal = 1;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->mouse_move = mouse_move;
    p->mouse_up = mouse_up;
    p->key_down = key_down;
    return p;
}

int sigdialog_result(const Panel *p) { return p ? ((const SigDialog *)p->data)->result : 0; }

void sigdialog_values(const Panel *p, int *bar, int *num, int *den) {
    if (!p) return;
    const SigDialog *d = p->data;
    if (bar) *bar = d->with_bar ? atoi(d->number[F_BAR]) : 1;
    if (num) *num = atoi(d->number[F_BEATS]);
    if (den) *den = VALUES[d->choice];
}
