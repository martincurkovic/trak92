/* Region Fades: the length and curve of the fade in and the fade out of the selected audio regions. It records an answer and the app reads it. */
#include <SDL_keycode.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"          /* MOD_ */
#include "chrome.h"
#include "core/mixer.h"
#include "dialogs.h"
#include "menu.h"

#define WIDTH 330
#define HEIGHT 190
#define ROW_H 28
#define ROW_Y 12
#define CTRL_X 110
#define CTRL_W 204
#define CTRL_H 22
#define LIST_ROW 16
#define BUTTON_W 80
#define BUTTON_H 22
#define DIGITS 6                                       /* up to 600000 ms, the longest a fade may be */

enum { F_IN_MS, F_IN_CURVE, F_OUT_MS, F_OUT_CURVE, F_COUNT };
static const char *const LABEL[F_COUNT] = {"Fade in (ms)", "Curve", "Fade out (ms)", "Curve"};
static int is_number(int f) { return f == F_IN_MS || f == F_OUT_MS; }

typedef struct {
    char number[F_COUNT][DIGITS + 1];
    int choice[F_COUNT];                               /* the curves' choices */
    int focus, open, fresh, pressed, inside, result;
} FadeDialog;

enum { BTN_NONE = 0, BTN_CANCEL, BTN_OK };

static Rect ctrl_rect(int f) { return rect_make(CTRL_X, ROW_Y + f * ROW_H, CTRL_W, CTRL_H); }
static Rect list_rect(int f) {
    Rect c = ctrl_rect(f);
    return rect_make(c.x, c.y + c.h - 1, c.w, FADE_CURVES * LIST_ROW + 2);
}
static Rect button_rect(int which, int w, int h) {
    int y = h - 12 - BUTTON_H;
    return which == BTN_OK ? rect_make(w - 12 - BUTTON_W, y, BUTTON_W, BUTTON_H) : rect_make(w - 12 - BUTTON_W - 18 - BUTTON_W, y, BUTTON_W, BUTTON_H);
}

/* A little picture of a curve as a fade in: the level climbs from the bottom left to the top right. */
#define DIAGRAM_W 36
#define DIAGRAM_H 13
static void draw_curve(Pen *pen, int x, int y, int curve, uint32_t ink) {
    pen_frame(pen, rect_make(x, y, DIAGRAM_W, DIAGRAM_H), ink);
    int inner_w = DIAGRAM_W - 4, inner_h = DIAGRAM_H - 5;
    for (int px = 0; px < inner_w; px++) {
        double level = mix_fade_shape(curve, (float)px / (float)(inner_w - 1));
        pen_fill(pen, x + 2 + px, y + 2 + (int)lround((1.0 - level) * inner_h), 1, 1, ink);
    }
}

static void focus_field(FadeDialog *d, int f) {
    d->focus = f;
    d->fresh = is_number(f) && d->number[f][0] != 0;
}

static void draw(Panel *p, void *app, Pen *pen, Rect content) {
    (void)app;
    FadeDialog *d = p->data;
    pen_fill(pen, 0, 0, content.w, content.h, FACE);
    for (int f = 0; f < F_COUNT; f++) {
        Rect r = ctrl_rect(f);
        pen_text(pen, 12, r.y + 7, LABEL[f], BLACK, 1);
        pen_fillr(pen, r, WHITE);
        pen_frame(pen, r, BLACK);
        if (d->focus == f) pen_frame(pen, rect_inflate(r, -2, -2), BLACK);
        if (is_number(f)) {
            char shown[DIGITS + 2];
            int highlighted = d->focus == f && d->fresh && d->number[f][0];
            snprintf(shown, sizeof shown, "%s%s", d->number[f], d->focus == f && !highlighted ? "|" : "");
            if (highlighted) pen_fill(pen, r.x + 4, r.y + 4, text_width(d->number[f], 1) + 4, r.h - 8, BLACK);
            pen_text(pen, r.x + 6, r.y + 7, shown, highlighted ? WHITE : BLACK, 1);
        } else {
            pen_text(pen, r.x + 6, r.y + 7, fade_curve_name(d->choice[f]), BLACK, 1);
            draw_curve(pen, r.x + r.w - 17 - 8 - DIAGRAM_W, r.y + 4, d->choice[f], BLACK);
            for (int i = 0; i < 5; i++) pen_fill(pen, r.x + r.w - 17 + i, r.y + 8 + i, 9 - 2 * i, 1, BLACK);
        }
    }
    for (int b = BTN_CANCEL; b <= BTN_OK; b++) {
        Rect r = button_rect(b, content.w, content.h);
        r.x += pen->ox; r.y += pen->oy;
        chrome_button(pen->fb, r, b == BTN_OK ? "OK" : "Cancel", b == BTN_OK, d->pressed == b && d->inside, 0);
    }
    if (d->open >= 0) {                                                                     /* the list, over everything else */
        Rect lr = list_rect(d->open);
        pen_fillr(pen, lr, WHITE);
        pen_frame(pen, lr, BLACK);
        for (int i = 0; i < FADE_CURVES; i++) {
            int y = lr.y + 1 + i * LIST_ROW, chosen = i == d->choice[d->open];
            if (chosen) pen_fill(pen, lr.x + 1, y, lr.w - 2, LIST_ROW, BLACK);
            pen_text(pen, lr.x + 8, y + 4, fade_curve_name(i), chosen ? WHITE : BLACK, 1);
            draw_curve(pen, lr.x + lr.w - 8 - DIAGRAM_W, y + 1, i, chosen ? WHITE : BLACK);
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
    FadeDialog *d = p->data;
    if (d->open >= 0) {                                                                      /* the list takes the click, wherever it lands */
        Rect lr = list_rect(d->open);
        int f = d->open;
        d->open = -1;
        if (rect_contains(lr, x, y)) {
            int i = (y - lr.y - 1) / LIST_ROW;
            if (i >= 0 && i < FADE_CURVES) d->choice[f] = i;
        }
        return 1;
    }
    for (int f = 0; f < F_COUNT; f++)
        if (rect_contains(ctrl_rect(f), x, y)) {
            focus_field(d, f);
            if (!is_number(f)) d->open = f;
            return 1;
        }
    int b = button_at(p, x, y);
    d->pressed = b;
    d->inside = b != BTN_NONE;
    return 1;
}

static void mouse_move(Panel *p, void *app, int x, int y) {
    (void)app;
    FadeDialog *d = p->data;
    if (d->pressed) d->inside = button_at(p, x, y) == d->pressed;
}

static void mouse_up(Panel *p, void *app, int x, int y) {
    (void)app;
    FadeDialog *d = p->data;
    int was = d->pressed;
    d->pressed = BTN_NONE;
    if (!was || button_at(p, x, y) != was) return;
    d->result = was == BTN_OK ? 1 : -1;
}

static int key_down(Panel *p, void *app, int key, int mods) {
    (void)app;
    FadeDialog *d = p->data;
    if (mods & MOD_CMD) return 1;                                                            /* modal: no shortcuts */
    if (d->open >= 0) {
        int f = d->open;
        if (key == SDLK_ESCAPE || key == SDLK_RETURN || key == SDLK_KP_ENTER) d->open = -1;
        else if (key == SDLK_UP && d->choice[f] > 0) d->choice[f]--;
        else if (key == SDLK_DOWN && d->choice[f] < FADE_CURVES - 1) d->choice[f]++;
        return 1;
    }
    switch (key) {
    case SDLK_ESCAPE: d->result = -1; return 1;
    case SDLK_RETURN: case SDLK_KP_ENTER: d->result = 1; return 1;
    case SDLK_TAB: focus_field(d, (d->focus + ((mods & MOD_SHIFT) ? F_COUNT - 1 : 1)) % F_COUNT); return 1;
    case SDLK_UP: case SDLK_DOWN:
        if (is_number(d->focus)) focus_field(d, (d->focus + (key == SDLK_UP ? F_COUNT - 1 : 1)) % F_COUNT);
        else {
            int c = d->choice[d->focus] + (key == SDLK_UP ? -1 : 1);
            if (c >= 0 && c < FADE_CURVES) d->choice[d->focus] = c;
        }
        return 1;
    case SDLK_SPACE: if (!is_number(d->focus)) { d->open = d->focus; return 1; } break;
    default: break;
    }
    if (is_number(d->focus)) {
        char *t = d->number[d->focus];
        size_t n = strlen(t);
        int digit = key >= SDLK_0 && key <= SDLK_9 ? key - SDLK_0 : key >= SDLK_KP_1 && key <= SDLK_KP_9 ? key - SDLK_KP_1 + 1 : key == SDLK_KP_0 ? 0 : -1;
        if (key == SDLK_BACKSPACE || key == SDLK_DELETE) {
            if (d->fresh) t[0] = 0;
            else if (n) t[n - 1] = 0;
            d->fresh = 0;
        } else if (digit >= 0) {
            if (d->fresh) { t[0] = 0; n = 0; }
            d->fresh = 0;
            if (n < DIGITS) { t[n] = (char)('0' + digit); t[n + 1] = 0; }
        }
    }
    return 1;
}

static void destroy(Panel *p) {
    free(p->data);
    p->data = NULL;
}

Panel *fadedialog_new(int canvas_w, int canvas_h, const FadeValues *start) {
    FadeDialog *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    snprintf(d->number[F_IN_MS], sizeof d->number[0], "%d", start->in_us / 1000);
    snprintf(d->number[F_OUT_MS], sizeof d->number[0], "%d", start->out_us / 1000);
    d->choice[F_IN_CURVE] = start->in_curve >= 0 && start->in_curve < FADE_CURVES ? start->in_curve : 0;
    d->choice[F_OUT_CURVE] = start->out_curve >= 0 && start->out_curve < FADE_CURVES ? start->out_curve : 0;
    d->open = -1;
    focus_field(d, F_IN_MS);
    int w = WIDTH < canvas_w - 8 ? WIDTH : canvas_w - 8, h = HEIGHT < canvas_h - 40 ? HEIGHT : canvas_h - 40;
    int y = (canvas_h - h) / 3;
    Panel *p = panel_new(PANEL_FADES, "Region Fades", rect_make((canvas_w - w) / 2, y > MENU_BAR_H + 8 ? y : MENU_BAR_H + 8, w, h), 0);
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

int fadedialog_result(const Panel *p) { return p ? ((const FadeDialog *)p->data)->result : 0; }

void fadedialog_values(const Panel *p, FadeValues *out) {
    if (!p || !out) return;
    const FadeDialog *d = p->data;
    long in_ms = atol(d->number[F_IN_MS]), out_ms = atol(d->number[F_OUT_MS]);
    out->in_us = (int)(in_ms * 1000 > FADE_MAX_US ? FADE_MAX_US : in_ms * 1000);
    out->out_us = (int)(out_ms * 1000 > FADE_MAX_US ? FADE_MAX_US : out_ms * 1000);
    out->in_curve = d->choice[F_IN_CURVE];
    out->out_curve = d->choice[F_OUT_CURVE];
}
