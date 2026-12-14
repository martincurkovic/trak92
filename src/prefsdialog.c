/* The Preferences dialog: five switches and the auto-save interval. Like the
 * other dialogs it only records an answer; the app reads it with prefsdialog_values and applies it. A checkbox is a small box
 * and its label, which is also a click target; Tab moves between the six controls and Space flips a switch. */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"          /* MOD_CMD, MOD_SHIFT */
#include "chrome.h"
#include "dialogs.h"
#include "menu.h"

#define WIDTH 420
#define HEIGHT 254
#define BUTTON_W 76
#define BUTTON_H 22
#define BOX 11
#define FIELD_W 44
#define FIELD_H 18
#define SWITCHES 5
#define NUMBERS 1                    /* controls SWITCHES .. SWITCHES + NUMBERS - 1 are number fields */

typedef struct {
    const char *label, *unit;
    int max_len;
} NumberSpec;

static const NumberSpec NUMBER[NUMBERS] = {
    {"Auto save every", "minutes (0 = off, 2-30)", 2},
};

typedef struct {
    int on[SWITCHES];                /* hover help, remember zoom, reverse scroll, play from last start, play from selection */
    char buf[NUMBERS][8];            /* the number fields, as typed */
    int fresh[NUMBERS];              /* as offered: the first digit replaces it */
    int focus;                       /* 0-4 the switches, 5 minutes */
    int result;                      /* 0 open, 1 OK, -1 cancelled */
    int pressed, inside;
} PrefsDialog;

enum { BTN_NONE = 0, BTN_CANCEL, BTN_OK };

static const char *const SWITCH_LABEL[SWITCHES] = {
    "Hover help", "Remember the Arrange zoom", "Reverse the scroll direction",
    "Play starts from the last start position", "Play starts from the selection"};

static int row_y(int which) { return 22 + which * 26; }
static Rect box_rect(int which) { return rect_make(12, row_y(which) + 1, BOX, BOX); }
static Rect row_rect(int which) { return rect_make(12, row_y(which), 340, 15); }
static Rect number_rect(int n) { return rect_make(12 + text_width(NUMBER[n].label, 1) + 8, row_y(SWITCHES + n) - 2, FIELD_W, FIELD_H); }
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
    for (int i = 0; i < SWITCHES; i++) checkbox(pen, i, SWITCH_LABEL[i], pr->on[i], pr->focus == i);
    for (int n = 0; n < NUMBERS; n++) {
        int y = row_y(SWITCHES + n), focused = pr->focus == SWITCHES + n;
        pen_text(pen, 12, y + 4, NUMBER[n].label, BLACK, 1);
        Rect f = number_rect(n);
        pen_fillr(pen, f, WHITE);
        pen_frame(pen, f, BLACK);
        if (focused) pen_frame(pen, rect_inflate(f, -2, -2), BLACK);
        char shown[16];
        snprintf(shown, sizeof shown, "%s%s", pr->buf[n], focused ? "_" : "");
        int inverted = focused && pr->fresh[n] && pr->buf[n][0];
        if (inverted) pen_fill(pen, f.x + 4, f.y + 2, text_width(pr->buf[n], 1) + 4, FIELD_H - 4, BLACK);
        pen_text(pen, f.x + 6, f.y + 4, shown, inverted ? WHITE : BLACK, 1);
        pen_text(pen, rect_right(f) + 8, y + 4, NUMBER[n].unit, BLACK, 1);
    }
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

static int mouse_down(Panel *p, void *app, int x, int y) {
    (void)app;
    PrefsDialog *pr = p->data;
    for (int i = 0; i < SWITCHES; i++) if (rect_contains(row_rect(i), x, y)) { pr->on[i] = !pr->on[i]; pr->focus = i; return 1; }
    for (int n = 0; n < NUMBERS; n++) if (rect_contains(number_rect(n), x, y)) { pr->focus = SWITCHES + n; return 1; }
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
    int controls = SWITCHES + NUMBERS;
    if (mods & MOD_CMD) return 1;                           /* modal: no shortcuts */
    if (key == SDLK_ESCAPE) pr->result = -1;
    else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) pr->result = 1;
    else if (key == SDLK_TAB || key == SDLK_DOWN || key == SDLK_UP) {
        int back = key == SDLK_UP || (key == SDLK_TAB && (mods & MOD_SHIFT));
        pr->focus = (pr->focus + (back ? controls - 1 : 1)) % controls;
    } else if (key == SDLK_SPACE && pr->focus < SWITCHES) {
        pr->on[pr->focus] = !pr->on[pr->focus];
    } else if (pr->focus >= SWITCHES) {
        int n = pr->focus - SWITCHES;
        char *buf = pr->buf[n];
        size_t len = strlen(buf);
        if (key == SDLK_BACKSPACE || key == SDLK_DELETE) {
            if (pr->fresh[n]) buf[0] = 0;
            else if (len) buf[len - 1] = 0;
            pr->fresh[n] = 0;
        } else {
            int digit = key >= SDLK_0 && key <= SDLK_9 ? key - SDLK_0
                      : key >= SDLK_KP_1 && key <= SDLK_KP_9 ? key - SDLK_KP_1 + 1
                      : key == SDLK_KP_0 ? 0 : -1;
            if (digit >= 0) {
                if (pr->fresh[n]) { buf[0] = 0; len = 0; }
                pr->fresh[n] = 0;
                if ((int)len < NUMBER[n].max_len) { buf[len] = (char)('0' + digit); buf[len + 1] = 0; }
            }
        }
    }
    return 1;
}

Panel *prefsdialog_new(int canvas_w, int canvas_h, const PrefsValues *v) {
    PrefsDialog *pr = calloc(1, sizeof *pr);
    if (!pr) return NULL;
    pr->on[0] = v->tips != 0;
    pr->on[1] = v->remember_zoom != 0;
    pr->on[2] = v->reverse_scroll != 0;
    pr->on[3] = v->play_last != 0;
    pr->on[4] = v->play_selection != 0;
    snprintf(pr->buf[0], sizeof pr->buf[0], "%d", v->autosave_minutes);
    pr->fresh[0] = 1;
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

void prefsdialog_values(const Panel *p, PrefsValues *out) {
    if (!p || !out) return;
    const PrefsDialog *pr = p->data;
    int minutes = atoi(pr->buf[0]);
    if (minutes < 0) minutes = 0;
    if (minutes == 1) minutes = 2;                           /* the book's smallest interval */
    if (minutes > 30) minutes = 30;
    out->tips = pr->on[0];
    out->remember_zoom = pr->on[1];
    out->reverse_scroll = pr->on[2];
    out->play_last = pr->on[3];
    out->play_selection = pr->on[4];
    out->autosave_minutes = minutes;
}
