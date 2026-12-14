/* The Preferences dialog: the five switches and the auto-save interval. Like the other dialogs it only
 * records an answer; the app reads it with prefsdialog_values and applies it. A checkbox is a small box
 * and its label, which is also a click target; Tab moves between the six controls and Space flips a
 * switch, as one would expect. */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"          /* MOD_CMD, MOD_SHIFT */
#include "chrome.h"
#include "dialogs.h"
#include "menu.h"

#define WIDTH 400
#define HEIGHT 254
#define BUTTON_W 76
#define BUTTON_H 22
#define BOX 11
#define FIELD_W 40
#define FIELD_H 18
#define AUTO_SAVE_LABEL "Auto save every"

typedef struct {
    int tips, remember, reverse, play_last, play_selection;
    char buf[8];                     /* the auto save field, as typed */
    int fresh;                       /* it is as offered: the first digit replaces it */
    int focus;                       /* 0 tips, 1 remember, 2 reverse scroll, 3 play from last start, 4 play from selection, 5 minutes */
    int result;                      /* 0 open, 1 OK, -1 cancelled */
    int pressed, inside;
} PrefsDialog;

enum { BTN_NONE = 0, BTN_CANCEL, BTN_OK };

static int row_y(int which) { return 22 + which * 26; }
static Rect box_rect(int which) { return rect_make(12, row_y(which) + 1, BOX, BOX); }
static Rect row_rect(int which) { return rect_make(12, row_y(which), 340, 15); }
static Rect minute_rect(void) { return rect_make(12 + text_width(AUTO_SAVE_LABEL, 1) + 8, row_y(5) - 2, FIELD_W, FIELD_H); }
static Rect ok_rect(int w, int h) { return rect_make(w - 12 - BUTTON_W, h - 12 - BUTTON_H, BUTTON_W, BUTTON_H); }
static Rect cancel_rect(int w, int h) { return rect_make(w - 12 - BUTTON_W - 18 - BUTTON_W, h - 12 - BUTTON_H, BUTTON_W, BUTTON_H); }

static void checkbox(Pen *pen, int which, const char *label, int on, int focus) {
    Rect box = box_rect(which), row = row_rect(which);
    pen_fillr(pen, box, WHITE);
    pen_frame(pen, box, BLACK);
    if (on) pen_fill(pen, box.x + 3, box.y + 3, BOX - 6, BOX - 6, BLACK);
    pen_text(pen, box.x + BOX + 6, box.y + 1, label, BLACK, 1);
    if (focus) pen_frame(pen, rect_make(row.x - 3, row.y - 1, box.w + BOX + 6 + text_width(label, 1) + 3, row.h), BLACK);
}

static void draw(Panel *p, void *app, Pen *pen, Rect content) {
    (void)app;
    PrefsDialog *pr = p->data;
    pen_fill(pen, 0, 0, content.w, content.h, FACE);

    checkbox(pen, 0, "Hover help", pr->tips, pr->focus == 0);
    checkbox(pen, 1, "Remember the Arrange zoom", pr->remember, pr->focus == 1);

    checkbox(pen, 2, "Reverse the scroll direction", pr->reverse, pr->focus == 2);
    checkbox(pen, 3, "Play starts from the last start position", pr->play_last, pr->focus == 3);
    checkbox(pen, 4, "Play starts from the selection", pr->play_selection, pr->focus == 4);
    int y = row_y(5);
    pen_text(pen, 12, y + 4, AUTO_SAVE_LABEL, BLACK, 1);
    Rect f = minute_rect();
    pen_fillr(pen, f, WHITE);
    pen_frame(pen, f, BLACK);
    if (pr->focus == 5) pen_frame(pen, rect_inflate(f, -2, -2), BLACK);
    char shown[16];
    snprintf(shown, sizeof shown, "%s%s", pr->buf, pr->focus == 5 ? "_" : "");
    int inverted = pr->focus == 5 && pr->fresh && pr->buf[0];
    if (inverted) pen_fill(pen, f.x + 4, f.y + 2, text_width(pr->buf, 1) + 4, FIELD_H - 4, BLACK);
    pen_text(pen, f.x + 6, f.y + 4, shown, inverted ? WHITE : BLACK, 1);
    pen_text(pen, rect_right(f) + 8, y + 4, "minutes (0 = off, 2-30)", BLACK, 1);

    Rect cancel = cancel_rect(content.w, content.h), ok = ok_rect(content.w, content.h);
    cancel.x += pen->ox; cancel.y += pen->oy;
    ok.x += pen->ox; ok.y += pen->oy;
    chrome_button(pen->fb, cancel, "Cancel", 0, pr->pressed == BTN_CANCEL && pr->inside, 0);
    chrome_button(pen->fb, ok, "OK", 1, pr->pressed == BTN_OK && pr->inside, 0);
}

static int button_at(const Panel *p, int x, int y) {
    Rect c = chrome_content(p->rect);
    if (rect_contains(cancel_rect(c.w, c.h), x, y)) return BTN_CANCEL;
    if (rect_contains(ok_rect(c.w, c.h), x, y)) return BTN_OK;
    return BTN_NONE;
}

static void toggle(PrefsDialog *pr, int which) {
    if (which == 0) pr->tips = !pr->tips;
    else if (which == 1) pr->remember = !pr->remember;
    else if (which == 2) pr->reverse = !pr->reverse;
    else if (which == 3) pr->play_last = !pr->play_last;
    else if (which == 4) pr->play_selection = !pr->play_selection;
    pr->focus = which;
}

static int mouse_down(Panel *p, void *app, int x, int y) {
    (void)app;
    PrefsDialog *pr = p->data;
    for (int i = 0; i < 5; i++) if (rect_contains(row_rect(i), x, y)) { toggle(pr, i); return 1; }
    if (rect_contains(minute_rect(), x, y)) { pr->focus = 5; return 1; }
    int b = button_at(p, x, y);
    pr->pressed = b;
    pr->inside = b != BTN_NONE;
    return b != BTN_NONE;
}

static void mouse_move(Panel *p, void *app, int x, int y) {
    (void)app;
    PrefsDialog *pr = p->data;
    if (pr->pressed) pr->inside = button_at(p, x, y) == pr->pressed;
}

static void mouse_up(Panel *p, void *app, int x, int y) {
    (void)app;
    PrefsDialog *pr = p->data;
    int was = pr->pressed;
    pr->pressed = BTN_NONE;
    if (!was || button_at(p, x, y) != was) return;
    pr->result = was == BTN_CANCEL ? -1 : 1;
}

static int key_down(Panel *p, void *app, int key, int mods) {
    (void)app;
    PrefsDialog *pr = p->data;
    if (mods & MOD_CMD) return 1;                           /* modal: no shortcuts */
    if (key == SDLK_ESCAPE) pr->result = -1;
    else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) pr->result = 1;
    else if (key == SDLK_TAB || key == SDLK_DOWN || key == SDLK_UP) {
        int back = key == SDLK_UP || (key == SDLK_TAB && (mods & MOD_SHIFT));
        pr->focus = (pr->focus + (back ? 5 : 1)) % 6;
    } else if (key == SDLK_SPACE && pr->focus < 5) {
        toggle(pr, pr->focus);
    } else if (pr->focus == 5) {
        size_t len = strlen(pr->buf);
        if (key == SDLK_BACKSPACE || key == SDLK_DELETE) {
            if (pr->fresh) pr->buf[0] = 0;
            else if (len) pr->buf[len - 1] = 0;
            pr->fresh = 0;
        } else {
            int digit = key >= SDLK_0 && key <= SDLK_9 ? key - SDLK_0
                      : key >= SDLK_KP_1 && key <= SDLK_KP_9 ? key - SDLK_KP_1 + 1
                      : key == SDLK_KP_0 ? 0 : -1;
            if (digit >= 0) {
                if (pr->fresh) { pr->buf[0] = 0; len = 0; }
                pr->fresh = 0;
                if (len < 2) { pr->buf[len] = (char)('0' + digit); pr->buf[len + 1] = 0; }
            }
        }
    }
    return 1;
}

Panel *prefsdialog_new(int canvas_w, int canvas_h, int tips, int remember_zoom, int reverse_scroll, int play_last, int play_selection,
                       int autosave_minutes) {
    PrefsDialog *pr = calloc(1, sizeof *pr);
    if (!pr) return NULL;
    pr->tips = tips != 0;
    pr->remember = remember_zoom != 0;
    pr->reverse = reverse_scroll != 0;
    pr->play_last = play_last != 0;
    pr->play_selection = play_selection != 0;
    snprintf(pr->buf, sizeof pr->buf, "%d", autosave_minutes);
    pr->fresh = 1;
    pr->focus = 0;
    int w = WIDTH < canvas_w - 8 ? WIDTH : canvas_w - 8, h = HEIGHT;
    int y = (canvas_h - h) / 3;
    Rect rect = rect_make((canvas_w - w) / 2, y > MENU_BAR_H + 8 ? y : MENU_BAR_H + 8, w, h);
    Panel *p = panel_new(PANEL_PREFS, "Preferences", rect, 0);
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

int prefsdialog_result(const Panel *p) {
    if (!p) return 0;
    return ((const PrefsDialog *)p->data)->result;
}

void prefsdialog_values(const Panel *p, int *tips, int *remember_zoom, int *reverse_scroll, int *play_last, int *play_selection,
                        int *autosave_minutes) {
    if (!p) return;
    const PrefsDialog *pr = p->data;
    int minutes = atoi(pr->buf);
    if (minutes < 0) minutes = 0;
    if (minutes == 1) minutes = 2;                           /* the book's smallest interval */
    if (minutes > 30) minutes = 30;
    if (tips) *tips = pr->tips;
    if (remember_zoom) *remember_zoom = pr->remember;
    if (reverse_scroll) *reverse_scroll = pr->reverse;
    if (play_last) *play_last = pr->play_last;
    if (play_selection) *play_selection = pr->play_selection;
    if (autosave_minutes) *autosave_minutes = minutes;
}
