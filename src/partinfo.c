/* The Part Info dialog (the handbook's 4.2.8): which kinds of MIDI data a part does not send when it plays. Five switches
 * for the kinds and four small fields for individual controller numbers. Like the other dialogs it only records an answer; the
 * app reads it with partinfo_filter and applies it. Tab (or Up and Down) moves between the nine controls, Space flips a switch. */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"          /* MOD_CMD, MOD_SHIFT */
#include "chrome.h"
#include "dialogs.h"
#include "menu.h"

#define WIDTH 380
#define BUTTON_W 76
#define BUTTON_H 22
#define BOX 11
#define ROW_H 20
#define KINDS 5
#define SLOTS 4
#define FIELD_W 38
#define FIELD_H 18

static const char *const LABELS[KINDS] = {"Poly aftertouch", "Channel pressure", "Pitch bend", "Program change", "All controllers"};
static const int BITS[KINDS] = {PF_POLY, PF_CHANNEL, PF_BEND, PF_PROGRAM, PF_CONTROL};

typedef struct {
    char name[NAME_MAX_LEN];
    int kinds;
    int input;                       /* the input filter, not a part's */
    char buf[SLOTS][4];              /* the controller numbers as typed; empty: none */
    int fresh;                       /* the field in focus is as offered: the first digit replaces it */
    int focus;                       /* 0-4 the switches, 5-8 the controller fields */
    int result;                      /* 0 open, 1 OK, -1 cancelled */
    int pressed, inside;
} PartInfo;

enum { BTN_NONE = 0, BTN_CANCEL, BTN_OK };

static int row_y(int which) { return 30 + which * ROW_H; }
static Rect box_rect(int which) { return rect_make(14, row_y(which) + 1, BOX, BOX); }
static Rect row_rect(int which) { return rect_make(14, row_y(which), 250, 15); }
static int fields_y(void) { return row_y(KINDS) + 12; }
static Rect field_rect(int slot) { return rect_make(14 + slot * (FIELD_W + 8), fields_y() + 16, FIELD_W, FIELD_H); }
static Rect ok_rect(int w, int h) { return rect_make(w - 12 - BUTTON_W, h - 12 - BUTTON_H, BUTTON_W, BUTTON_H); }
static Rect cancel_rect(int w, int h) { return rect_make(w - 12 - BUTTON_W - 18 - BUTTON_W, h - 12 - BUTTON_H, BUTTON_W, BUTTON_H); }

static void draw(Panel *p, void *app, Pen *pen, Rect content) {
    (void)app;
    PartInfo *pi = p->data;
    pen_fill(pen, 0, 0, content.w, content.h, FACE);
    if (pi->input) {
        pen_text(pen, 14, 8, "Drop on the way in, from the input:", BLACK, 1);
    } else {
        pen_text(pen, 14, 8, "Do not play, from the part:", BLACK, 1);
        char shown[NAME_MAX_LEN + 8];
        snprintf(shown, sizeof shown, "\"%s\"", pi->name);
        pen_text(pen, 14 + text_width("Do not play, from the part: ", 1), 8, shown, BLACK, 1);
    }

    for (int i = 0; i < KINDS; i++) {
        Rect box = box_rect(i), row = row_rect(i);
        pen_fillr(pen, box, WHITE);
        pen_frame(pen, box, BLACK);
        if (pi->kinds & BITS[i]) pen_fill(pen, box.x + 3, box.y + 3, BOX - 6, BOX - 6, BLACK);
        pen_text(pen, box.x + BOX + 6, box.y + 1, LABELS[i], BLACK, 1);
        if (pi->focus == i) pen_frame(pen, rect_make(row.x - 3, row.y - 1, box.w + BOX + 6 + text_width(LABELS[i], 1) + 3, row.h), BLACK);
    }
    pen_text(pen, 14, fields_y(), "And these controllers (numbers 0-127):", BLACK, 1);
    for (int i = 0; i < SLOTS; i++) {
        Rect f = field_rect(i);
        int focus = pi->focus == KINDS + i;
        pen_fillr(pen, f, WHITE);
        pen_frame(pen, f, BLACK);
        if (focus) pen_frame(pen, rect_inflate(f, -2, -2), BLACK);
        char text[8];
        snprintf(text, sizeof text, "%s%s", pi->buf[i], focus ? "_" : "");
        int inverted = focus && pi->fresh && pi->buf[i][0];
        if (inverted) pen_fill(pen, f.x + 4, f.y + 2, text_width(pi->buf[i], 1) + 4, FIELD_H - 4, BLACK);
        pen_text(pen, f.x + 6, f.y + 4, text, inverted ? WHITE : BLACK, 1);
    }

    Rect cancel = cancel_rect(content.w, content.h), ok = ok_rect(content.w, content.h);
    cancel.x += pen->ox; cancel.y += pen->oy;
    ok.x += pen->ox; ok.y += pen->oy;
    chrome_button(pen->fb, cancel, "Cancel", 0, pi->pressed == BTN_CANCEL && pi->inside, 0);
    chrome_button(pen->fb, ok, "OK", 1, pi->pressed == BTN_OK && pi->inside, 0);
}

static int button_at(const Panel *p, int x, int y) {
    Rect c = chrome_content(p->rect);
    if (rect_contains(cancel_rect(c.w, c.h), x, y)) return BTN_CANCEL;
    if (rect_contains(ok_rect(c.w, c.h), x, y)) return BTN_OK;
    return BTN_NONE;
}

static void focus_on(PartInfo *pi, int which) {
    pi->focus = which;
    pi->fresh = 1;
}

static int mouse_down(Panel *p, void *app, int x, int y) {
    (void)app;
    PartInfo *pi = p->data;
    for (int i = 0; i < KINDS; i++)
        if (rect_contains(row_rect(i), x, y)) { pi->kinds ^= BITS[i]; focus_on(pi, i); return 1; }
    for (int i = 0; i < SLOTS; i++) if (rect_contains(field_rect(i), x, y)) { focus_on(pi, KINDS + i); return 1; }
    int b = button_at(p, x, y);
    pi->pressed = b;
    pi->inside = b != BTN_NONE;
    return b != BTN_NONE;
}

static void mouse_move(Panel *p, void *app, int x, int y) {
    (void)app;
    PartInfo *pi = p->data;
    if (pi->pressed) pi->inside = button_at(p, x, y) == pi->pressed;
}

static void mouse_up(Panel *p, void *app, int x, int y) {
    (void)app;
    PartInfo *pi = p->data;
    int was = pi->pressed;
    pi->pressed = BTN_NONE;
    if (!was || button_at(p, x, y) != was) return;
    pi->result = was == BTN_CANCEL ? -1 : 1;
}

static int key_down(Panel *p, void *app, int key, int mods) {
    (void)app;
    PartInfo *pi = p->data;
    if (mods & MOD_CMD) return 1;                           /* modal: no shortcuts */
    if (key == SDLK_ESCAPE) pi->result = -1;
    else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) pi->result = 1;
    else if (key == SDLK_TAB || key == SDLK_DOWN || key == SDLK_UP) {
        int back = key == SDLK_UP || (key == SDLK_TAB && (mods & MOD_SHIFT));
        focus_on(pi, (pi->focus + (back ? KINDS + SLOTS - 1 : 1)) % (KINDS + SLOTS));
    } else if (key == SDLK_SPACE && pi->focus < KINDS) {
        pi->kinds ^= BITS[pi->focus];
    } else if (pi->focus >= KINDS) {
        char *buf = pi->buf[pi->focus - KINDS];
        size_t len = strlen(buf);
        if (key == SDLK_BACKSPACE || key == SDLK_DELETE) {
            if (pi->fresh) buf[0] = 0;
            else if (len) buf[len - 1] = 0;
            pi->fresh = 0;
        } else {
            int digit = key >= SDLK_0 && key <= SDLK_9 ? key - SDLK_0
                      : key >= SDLK_KP_1 && key <= SDLK_KP_9 ? key - SDLK_KP_1 + 1
                      : key == SDLK_KP_0 ? 0 : -1;
            if (digit >= 0) {
                if (pi->fresh) { buf[0] = 0; len = 0; }
                pi->fresh = 0;
                if (len < 3) { buf[len] = (char)('0' + digit); buf[len + 1] = 0; }
            }
        }
    }
    return 1;
}

Panel *partinfo_new(int canvas_w, int canvas_h, const char *part_name, const PartFilter *filter) {
    PartInfo *pi = calloc(1, sizeof *pi);
    if (!pi) return NULL;
    snprintf(pi->name, sizeof pi->name, "%s", part_name ? part_name : "");
    pi->input = part_name == NULL;
    pi->kinds = filter->kinds & PF_ALL;
    for (int i = 0; i < SLOTS; i++)
        if (filter->ctl[i]) snprintf(pi->buf[i], sizeof pi->buf[i], "%d", filter->ctl[i] - 1);
    pi->fresh = 1;
    int w = WIDTH < canvas_w - 8 ? WIDTH : canvas_w - 8, h = fields_y() + 16 + FIELD_H + 18 + BUTTON_H + 12;
    int y = (canvas_h - h) / 3;
    Rect rect = rect_make((canvas_w - w) / 2, y > MENU_BAR_H + 8 ? y : MENU_BAR_H + 8, w, h);
    Panel *p = panel_new(PANEL_PARTINFO, pi->input ? "Input Filter" : "Part Info", rect, 0);
    if (!p) { free(pi); return NULL; }
    p->data = pi;
    p->modal = 1;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->mouse_move = mouse_move;
    p->mouse_up = mouse_up;
    p->key_down = key_down;
    return p;
}

int partinfo_result(const Panel *p) { return p ? ((const PartInfo *)p->data)->result : 0; }

void partinfo_filter(const Panel *p, PartFilter *out) {
    memset(out, 0, sizeof *out);
    if (!p) return;
    const PartInfo *pi = p->data;
    out->kinds = (unsigned char)pi->kinds;
    for (int i = 0; i < SLOTS; i++) {
        if (!pi->buf[i][0]) continue;
        int n = atoi(pi->buf[i]);
        out->ctl[i] = (unsigned char)((n > 127 ? 127 : n) + 1);
    }
}
