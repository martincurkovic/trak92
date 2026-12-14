/* A modal alert: a message and up to three buttons. Return answers the default
 * button, Esc the cancel button. */
#include <SDL_keycode.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"          /* MOD_SHIFT */
#include "chrome.h"
#include "dialogs.h"
#include "menu.h"

#define WIDTH 360
#define MARGIN 16
#define LINE_H 15
#define MAX_LINES 12
#define BUTTON_H 22
#define BUTTON_GAP 14
#define MIN_BUTTON_W 64

typedef struct {
    char lines[MAX_LINES][64];
    int nlines;
    char labels[ALERT_MAX_BUTTONS][24];
    int nbuttons, default_button, cancel_button;
    int pressed, inside;          /* a button held down, and whether the pointer is still on it */
    int result;                   /* -1 until answered */
} Alert;

static int imax(int a, int b) { return a > b ? a : b; }

/* Break on spaces so no line is wider than `max_px` pixels; a word longer than a line is cut. Anything beyond
 * MAX_LINES is dropped. (A line also holds at most 63 characters: the font has narrow letters.) */
static void wrap(Alert *a, const char *text, int max_px) {
    a->nlines = 0;
    size_t at = 0, len = strlen(text);
    while (at < len && a->nlines < MAX_LINES) {
        while (at < len && text[at] == ' ') at++;
        size_t fit = (size_t)text_fit(text + at, max_px);
        if (fit > sizeof a->lines[0] - 1) fit = sizeof a->lines[0] - 1;
        if (fit == 0) fit = 1;
        size_t end = at + fit;
        if (end >= len) end = len;
        else {
            size_t cut = end;
            while (cut > at && text[cut] != ' ') cut--;
            if (cut > at) end = cut;
        }
        size_t n = end - at;
        memcpy(a->lines[a->nlines], text + at, n);
        a->lines[a->nlines++][n] = 0;
        at = end;
    }
}

static int button_width(const Alert *a, int i) { return imax(MIN_BUTTON_W, text_width(a->labels[i], 1) + 28); }

/* Buttons are right-aligned in the content area. */
static Rect button_rect(const Alert *a, int content_w, int content_h, int i) {
    int x = content_w - MARGIN;
    for (int j = a->nbuttons - 1; j >= i; j--) x -= button_width(a, j) + (j == a->nbuttons - 1 ? 0 : BUTTON_GAP);
    return rect_make(x, content_h - MARGIN - BUTTON_H + 6, button_width(a, i), BUTTON_H);
}

static void draw(Panel *p, void *app, Pen *pen, Rect content) {
    (void)app;
    Alert *a = p->data;
    pen_fill(pen, 0, 0, content.w, content.h, FACE);
    for (int i = 0; i < a->nlines; i++) pen_text(pen, MARGIN, MARGIN + i * LINE_H, a->lines[i], BLACK, 1);
    for (int i = 0; i < a->nbuttons; i++) {
        Rect r = button_rect(a, content.w, content.h, i);
        r.x += pen->ox; r.y += pen->oy;
        chrome_button(pen->fb, r, a->labels[i], i == a->default_button,
                      a->pressed == i + 1 && a->inside, 0);
    }
}

static int which_button(const Alert *a, const Panel *p, int x, int y) {
    Rect c = chrome_content(p->rect);
    for (int i = 0; i < a->nbuttons; i++)
        if (rect_contains(button_rect(a, c.w, c.h, i), x, y)) return i;
    return -1;
}

static int mouse_down(Panel *p, void *app, int x, int y) {
    (void)app;
    Alert *a = p->data;
    int b = which_button(a, p, x, y);
    a->pressed = b + 1;
    a->inside = b >= 0;
    return b >= 0;
}

static void mouse_move(Panel *p, void *app, int x, int y) {
    (void)app;
    Alert *a = p->data;
    if (a->pressed) a->inside = which_button(a, p, x, y) == a->pressed - 1;
}

static void mouse_up(Panel *p, void *app, int x, int y) {
    (void)app;
    Alert *a = p->data;
    int was = a->pressed - 1;
    a->pressed = 0;
    if (was >= 0 && which_button(a, p, x, y) == was) a->result = was;
}

static int key_down(Panel *p, void *app, int key, int mods) {
    (void)app;
    Alert *a = p->data;
    /* Tab and the arrow keys move the highlighted button (the one Return presses); Space presses it too. */
    int back = key == SDLK_LEFT || key == SDLK_UP || (key == SDLK_TAB && (mods & MOD_SHIFT));
    int forward = key == SDLK_RIGHT || key == SDLK_DOWN || (key == SDLK_TAB && !(mods & MOD_SHIFT));
    if (a->nbuttons > 1 && (back || forward)) a->default_button = (a->default_button + (back ? a->nbuttons - 1 : 1)) % a->nbuttons;
    else if (key == SDLK_RETURN || key == SDLK_KP_ENTER || key == SDLK_SPACE) a->result = a->default_button;
    else if (key == SDLK_ESCAPE && a->cancel_button >= 0) a->result = a->cancel_button;
    return 1;                                            /* modal: nothing else gets keys */
}

Panel *alert_new(int canvas_w, int canvas_h, const char *title, const char *message,
                 int nbuttons, const char *const *labels, int default_button, int cancel_button) {
    if (nbuttons < 1 || nbuttons > ALERT_MAX_BUTTONS) return NULL;
    Alert *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->nbuttons = nbuttons;
    a->default_button = default_button;
    a->cancel_button = cancel_button;
    a->result = -1;
    for (int i = 0; i < nbuttons; i++) strncpy(a->labels[i], labels[i], sizeof a->labels[i] - 1);
    wrap(a, message, WIDTH - 2 * MARGIN);

    int content_h = MARGIN + a->nlines * LINE_H + 20 + BUTTON_H + MARGIN - 6;
    int w = WIDTH, h = content_h + TITLE_H + 3;
    if (w > canvas_w - 8) w = canvas_w - 8;
    Rect rect = rect_make((canvas_w - w) / 2, imax(MENU_BAR_H + 8, (canvas_h - h) / 3), w, h);

    Panel *p = panel_new(PANEL_ALERT, title, rect, 0);
    if (!p) { free(a); return NULL; }
    p->data = a;
    p->modal = 1;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->mouse_move = mouse_move;
    p->mouse_up = mouse_up;
    p->key_down = key_down;
    return p;
}

int alert_result(const Panel *p) { return p ? ((const Alert *)p->data)->result : -1; }

Rect alert_button_rect(const Panel *p, int index) {
    const Alert *a = p->data;
    Rect c = chrome_content(p->rect);
    Rect r = button_rect(a, c.w, c.h, index);
    return rect_make(c.x + r.x, c.y + r.y, r.w, r.h);
}
