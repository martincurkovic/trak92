/* A modal prompt: up to six fields with OK and Cancel. Used to rename tracks and parts, to ask for a
 * channel or a count, for the Edit Quantize values (two fields) and for the Metronome's channel, notes and
 * velocities (five). Like the other dialogs it only records an answer; the app reads it. Tab, Up and Down move
 * between the fields; more than two fields are laid out two to a row. */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"          /* MOD_CMD, MOD_SHIFT */
#include "chrome.h"
#include "dialogs.h"
#include "menu.h"

#define WIDTH 340
#define WIDE 480                     /* more than two fields need room for two columns */
#define HEIGHT 112
#define FIELD_STEP 40                /* the extra height of another row */
#define BUTTON_W 76
#define BUTTON_H 22
#define MAX_TEXT 63
#define FIELD_H 18

typedef struct {
    char label[64];
    char text[MAX_TEXT + 1];
    int maxlen;
    int fresh;                       /* the text is as offered: typing replaces it */
} Field;

typedef struct {
    Field field[PROMPT_MAX_FIELDS];
    int nfields, focus;
    int numeric;
    int result;                      /* 0 open, 1 OK, -1 cancelled */
    int pressed, inside;             /* 1 Cancel, 2 OK */
} Prompt;

enum { BTN_NONE = 0, BTN_CANCEL, BTN_OK };

static int columns(int nfields) { return nfields > 2 ? 2 : 1; }
static int rows(int nfields) { return (nfields + columns(nfields) - 1) / columns(nfields); }

static Rect field_rect(int w, int nfields, int index) {
    if (columns(nfields) == 1) return rect_make(12, 34 + index * FIELD_STEP, w - 24, FIELD_H);
    int colw = (w - 24 - 12) / 2;
    return rect_make(12 + (index % 2) * (colw + 12), 34 + (index / 2) * FIELD_STEP, colw, FIELD_H);
}
static Rect ok_rect(int w, int h) { return rect_make(w - 12 - BUTTON_W, h - 12 - BUTTON_H, BUTTON_W, BUTTON_H); }
static Rect cancel_rect(int w, int h) { return rect_make(w - 12 - BUTTON_W - 18 - BUTTON_W, h - 12 - BUTTON_H, BUTTON_W, BUTTON_H); }

static int ok_enabled(const Prompt *pr) {
    for (int i = 0; i < pr->nfields; i++) if (!pr->field[i].text[0]) return 0;
    return 1;
}

static void draw(Panel *p, void *app, Pen *pen, Rect content) {
    (void)app;
    Prompt *pr = p->data;
    pen_fill(pen, 0, 0, content.w, content.h, FACE);
    for (int i = 0; i < pr->nfields; i++) {
        const Field *fd = &pr->field[i];
        Rect f = field_rect(content.w, pr->nfields, i);
        if (text_width(fd->label, 1) <= f.w + 8) pen_text(pen, f.x, f.y - 15, fd->label, BLACK, 1);
        else {                                                                      /* too long for its column: the small face, and cut at the column if even that is too wide */
            char shown[160];
            snprintf(shown, sizeof shown, "%s", fd->label);
            for (size_t n = strlen(shown); n > 0 && text_width_small(shown) > f.w + 8; ) shown[--n] = 0;
            pen_text_small(pen, f.x, f.y - 12, shown, BLACK);
        }
        pen_fillr(pen, f, WHITE);
        pen_frame(pen, f, BLACK);
        if (i == pr->focus && pr->nfields > 1) pen_frame(pen, rect_inflate(f, -2, -2), BLACK);    /* which one is typed into */
        char shown[MAX_TEXT + 2];
        snprintf(shown, sizeof shown, "%s%s", fd->text, i == pr->focus ? "_" : "");
        const char *text = shown;
        while (text[0] && text_width(text, 1) > f.w - 12) text++;                                /* the end, where you are typing */
        int inverted = i == pr->focus && fd->fresh && fd->text[0];
        if (inverted) pen_fill(pen, f.x + 4, f.y + 2, text_width(fd->text, 1) + 4, FIELD_H - 4, BLACK);   /* the text, not the cursor */
        pen_text(pen, f.x + 6, f.y + 4, text, inverted ? WHITE : BLACK, 1);
    }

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
    Rect c = chrome_content(p->rect);
    for (int i = 0; i < pr->nfields; i++)
        if (rect_contains(field_rect(c.w, pr->nfields, i), x, y)) { pr->focus = i; return 1; }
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
    Field *fd = &pr->field[pr->focus];
    size_t len = strlen(fd->text);
    if (mods & MOD_CMD) return 1;                           /* modal: no shortcuts */
    if (key == SDLK_ESCAPE) pr->result = -1;
    else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) { if (ok_enabled(pr)) pr->result = 1; }
    else if (key == SDLK_TAB || key == SDLK_DOWN || key == SDLK_UP) {
        if (pr->nfields > 1) {
            int back = key == SDLK_UP || (key == SDLK_TAB && (mods & MOD_SHIFT));
            pr->focus = (pr->focus + (back ? pr->nfields - 1 : 1)) % pr->nfields;
        }
    } else if (key == SDLK_BACKSPACE || key == SDLK_DELETE) {
        if (fd->fresh) fd->text[0] = 0;                     /* the offered text goes in one go */
        else if (len) fd->text[len - 1] = 0;
        fd->fresh = 0;
    } else {
        int ch = dialog_typed_char(key, mods);
        if (pr->numeric && !((ch >= '0' && ch <= '9') || (pr->numeric == 2 && ch == '-' && (fd->fresh || len == 0)))) ch = 0;           /* (numeric 2: a number that may begin with a minus) */
        if (ch) {
            if (fd->fresh) { fd->text[0] = 0; len = 0; }
            fd->fresh = 0;
            if ((int)len < fd->maxlen && len < MAX_TEXT) { fd->text[len] = (char)ch; fd->text[len + 1] = 0; }
        }
    }
    return 1;
}

static void set_field(Field *fd, const char *label, const char *initial, int maxlen) {
    snprintf(fd->label, sizeof fd->label, "%s", label);
    snprintf(fd->text, sizeof fd->text, "%s", initial ? initial : "");
    fd->maxlen = maxlen > 0 && maxlen < MAX_TEXT ? maxlen : MAX_TEXT;
    fd->fresh = fd->text[0] != 0;
}

static Panel *make(int canvas_w, int canvas_h, const char *title, int nfields, int numeric) {
    Prompt *pr = calloc(1, sizeof *pr);
    if (!pr) return NULL;
    pr->nfields = nfields;
    pr->numeric = numeric;
    int want_w = columns(nfields) == 1 ? WIDTH : WIDE;
    int w = want_w < canvas_w - 8 ? want_w : canvas_w - 8;
    int h = columns(nfields) == 1 ? HEIGHT + (nfields - 1) * FIELD_STEP + TITLE_H + 3
                                  : 34 + (rows(nfields) - 1) * FIELD_STEP + 18 + 12 + BUTTON_H + 12 + TITLE_H + 3;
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

Panel *prompt_new(int canvas_w, int canvas_h, const char *title, const char *label, const char *initial,
                  int maxlen, int numeric) {
    Panel *p = make(canvas_w, canvas_h, title, 1, numeric);
    if (p) set_field(&((Prompt *)p->data)->field[0], label, initial, maxlen);
    return p;
}

Panel *prompt2_new(int canvas_w, int canvas_h, const char *title, const char *label1, const char *initial1, int maxlen1,
                   const char *label2, const char *initial2, int maxlen2) {
    Panel *p = make(canvas_w, canvas_h, title, 2, 1);
    if (!p) return NULL;
    Prompt *pr = p->data;
    set_field(&pr->field[0], label1, initial1, maxlen1);
    set_field(&pr->field[1], label2, initial2, maxlen2);
    return p;
}

Panel *prompt_fields_new(int canvas_w, int canvas_h, const char *title, const PromptField *fields, int nfields,
                         int numeric) {
    if (!fields || nfields < 1 || nfields > PROMPT_MAX_FIELDS) return NULL;
    Panel *p = make(canvas_w, canvas_h, title, nfields, numeric);
    if (!p) return NULL;
    Prompt *pr = p->data;
    for (int i = 0; i < nfields; i++)
        set_field(&pr->field[i], fields[i].label, fields[i].initial, fields[i].maxlen);
    return p;
}

int prompt_field_result(const Panel *p, int index, char *out, size_t size) {
    if (!p) return 0;
    const Prompt *pr = p->data;
    if (index < 0 || index >= pr->nfields) return 0;
    if (pr->result == 1 && out && size) snprintf(out, size, "%s", pr->field[index].text);
    return pr->result;
}

int prompt_result(const Panel *p, char *out, size_t size) {
    return prompt_field_result(p, 0, out, size);
}

int prompt2_result(const Panel *p, char *out1, size_t size1, char *out2, size_t size2) {
    int result = prompt_field_result(p, 0, out1, size1);
    if (result == 1) prompt_field_result(p, 1, out2, size2);      /* a one-field prompt has nothing there */
    return result;
}
