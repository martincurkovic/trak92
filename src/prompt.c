/* A modal prompt: a line of text with OK and Cancel. Used to rename tracks and parts and to ask for a
 * channel or a count. Like the other dialogs it only records an answer; the app reads it. */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"          /* MOD_CMD, MOD_SHIFT */
#include "chrome.h"
#include "dialogs.h"
#include "menu.h"

#define WIDTH 340
#define HEIGHT 112
#define BUTTON_W 76
#define BUTTON_H 22
#define MAX_TEXT 63

typedef struct {
    char label[64];
    char text[MAX_TEXT + 1];
    int maxlen, numeric;
    int fresh;                       /* the text is as offered: typing replaces it */
    int result;                      /* 0 open, 1 OK, -1 cancelled */
    int pressed, inside;             /* 1 Cancel, 2 OK */
} Prompt;

enum { BTN_NONE = 0, BTN_CANCEL, BTN_OK };

static Rect field_rect(int w) { return rect_make(12, 34, w - 24, 18); }
static Rect ok_rect(int w, int h) { return rect_make(w - 12 - BUTTON_W, h - 12 - BUTTON_H, BUTTON_W, BUTTON_H); }
static Rect cancel_rect(int w, int h) { return rect_make(w - 12 - BUTTON_W - 18 - BUTTON_W, h - 12 - BUTTON_H, BUTTON_W, BUTTON_H); }

static int ok_enabled(const Prompt *pr) { return pr->text[0] != 0; }

static void draw(Panel *p, void *app, Pen *pen, Rect content) {
    (void)app;
    Prompt *pr = p->data;
    pen_fill(pen, 0, 0, content.w, content.h, FACE);
    pen_text(pen, 12, 14, pr->label, BLACK, 1);
    Rect f = field_rect(content.w);
    pen_fillr(pen, f, WHITE);
    pen_frame(pen, f, BLACK);
    char shown[MAX_TEXT + 2];
    snprintf(shown, sizeof shown, "%s_", pr->text);
    int fit = (f.w - 12) / FONT_ADVANCE;
    const char *text = (int)strlen(shown) > fit ? shown + strlen(shown) - fit : shown;     /* the end, where you are typing */
    if (pr->fresh && pr->text[0]) pen_fill(pen, f.x + 4, f.y + 3, text_width(text, 1) - FONT_ADVANCE + 3, 12, BLACK);
    pen_text(pen, f.x + 6, f.y + 6, text, pr->fresh && pr->text[0] ? WHITE : BLACK, 1);

    Rect cancel = cancel_rect(content.w, content.h), ok = ok_rect(content.w, content.h);
    cancel.x += pen->ox; cancel.y += pen->oy;
    ok.x += pen->ox; ok.y += pen->oy;
    chrome_button(pen->fb, cancel, "Cancel", 0, pr->pressed == BTN_CANCEL && pr->inside, 0);
    int enabled = ok_enabled(pr);
    chrome_button(pen->fb, ok, "OK", 1, pr->pressed == BTN_OK && pr->inside && enabled, !enabled);
}

static int button_at(const Panel *p, int x, int y) {
    Rect c = chrome_content(p->rect);
    if (rect_contains(cancel_rect(c.w, c.h), x, y)) return BTN_CANCEL;
    if (rect_contains(ok_rect(c.w, c.h), x, y)) return BTN_OK;
    return BTN_NONE;
}

static int mouse_down(Panel *p, void *app, int x, int y) {
    (void)app;
    Prompt *pr = p->data;
    int b = button_at(p, x, y);
    if (b == BTN_OK && !ok_enabled(pr)) return 1;
    pr->pressed = b;
    pr->inside = b != BTN_NONE;
    return b != BTN_NONE;
}

static void mouse_move(Panel *p, void *app, int x, int y) {
    (void)app;
    Prompt *pr = p->data;
    if (pr->pressed) pr->inside = button_at(p, x, y) == pr->pressed;
}

static void mouse_up(Panel *p, void *app, int x, int y) {
    (void)app;
    Prompt *pr = p->data;
    int was = pr->pressed;
    pr->pressed = BTN_NONE;
    if (!was || button_at(p, x, y) != was) return;
    if (was == BTN_CANCEL) pr->result = -1;
    else if (ok_enabled(pr)) pr->result = 1;
}

static int key_down(Panel *p, void *app, int key, int mods) {
    (void)app;
    Prompt *pr = p->data;
    size_t len = strlen(pr->text);
    if (mods & MOD_CMD) return 1;                           /* modal: no shortcuts */
    if (key == SDLK_ESCAPE) pr->result = -1;
    else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) { if (ok_enabled(pr)) pr->result = 1; }
    else if (key == SDLK_BACKSPACE || key == SDLK_DELETE) {
        if (pr->fresh) pr->text[0] = 0;                     /* the offered text goes in one go */
        else if (len) pr->text[len - 1] = 0;
        pr->fresh = 0;
    } else {
        int ch = dialog_typed_char(key, mods);
        if (pr->numeric && !(ch >= '0' && ch <= '9')) ch = 0;
        if (ch) {
            if (pr->fresh) { pr->text[0] = 0; len = 0; }
            pr->fresh = 0;
            if ((int)len < pr->maxlen && len < MAX_TEXT) { pr->text[len] = (char)ch; pr->text[len + 1] = 0; }
        }
    }
    return 1;
}

Panel *prompt_new(int canvas_w, int canvas_h, const char *title, const char *label, const char *initial,
                  int maxlen, int numeric) {
    Prompt *pr = calloc(1, sizeof *pr);
    if (!pr) return NULL;
    snprintf(pr->label, sizeof pr->label, "%s", label);
    snprintf(pr->text, sizeof pr->text, "%s", initial ? initial : "");
    pr->maxlen = maxlen > 0 && maxlen < MAX_TEXT ? maxlen : MAX_TEXT;
    pr->numeric = numeric;
    pr->fresh = pr->text[0] != 0;
    int w = WIDTH < canvas_w - 8 ? WIDTH : canvas_w - 8, h = HEIGHT + TITLE_H + 3;
    int y = (canvas_h - h) / 3;
    Rect rect = rect_make((canvas_w - w) / 2, y > MENU_BAR_H + 8 ? y : MENU_BAR_H + 8, w, h);
    Panel *p = panel_new(PANEL_PROMPT, title, rect, 0);
    if (!p) { free(pr); return NULL; }
    p->data = pr;
    p->modal = 1;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->mouse_move = mouse_move;
    p->mouse_up = mouse_up;
    p->key_down = key_down;
    return p;
}

int prompt_result(const Panel *p, char *out, size_t size) {
    if (!p) return 0;
    const Prompt *pr = p->data;
    if (pr->result == 1 && out && size) snprintf(out, size, "%s", pr->text);
    return pr->result;
}
