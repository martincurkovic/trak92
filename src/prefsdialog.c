/* The Preferences dialog: five switches, the auto-save interval, and the audio (the metronome's beep and the audio tracks: an output device, an input device and a buffer size, drop-downs).
 * Like the other dialogs it only records an answer; the app reads it with prefsdialog_values and applies it. A checkbox is a small box
 * and its label, which is also a click target; Tab moves between the controls and Space flips a switch or opens a list. */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"          /* MOD_CMD, MOD_SHIFT */
#include "chrome.h"
#include "dialogs.h"
#include "menu.h"

#define WIDTH 420
#define HEIGHT 388                   /* tall enough for an open list to show under the last row */
#define BUTTON_W 76
#define BUTTON_H 22
#define BOX 11
#define FIELD_W 44
#define FIELD_H 18
#define SWITCHES 6
#define NUMBERS 2                    /* controls SWITCHES .. SWITCHES + NUMBERS - 1 are number fields */
#define DROPS 3                      /* then the three drop-downs: the audio output (SWITCHES + NUMBERS), the audio input and the buffer size */
enum { DROP_OUT = 0, DROP_IN, DROP_BUF };
#define LIST_ROW 16
#define LIST_ROWS 6

typedef struct {
    const char *label, *unit;
    int max_len;
} NumberSpec;

static const NumberSpec NUMBER[NUMBERS] = {
    {"Auto save every", "minutes (0 = off, 2-30)", 2},
    {"Recording offset", "ms (-500 to 500)", 4},
};

typedef struct {
    int on[SWITCHES];                /* hover help, remember zoom, reverse scroll, play from last start, play from selection, vsync */
    char buf[NUMBERS][8];            /* the number fields, as typed */
    int fresh[NUMBERS];              /* as offered: the first digit replaces it */
    int focus;                       /* 0-4 the switches, 5 minutes, 6 the recording offset, 7 the audio output, 8 the audio input, 9 the buffer size */
    int audio_available;
    int ndevices;
    char devices[PREFS_DEVICES_MAX + 1][128];   /* the names offered (and the one in the preferences, if it is not among them) */
    int device_choice;               /* 0: the system's default, else devices[choice - 1] */
    int ninputs;
    char inputs[PREFS_DEVICES_MAX + 1][128];
    int input_choice;                /* 0: the output's own inputs, else inputs[choice - 1] */
    int frame_choice;                /* into FRAMES */
    int open, first;                 /* the list showing (0 none, 1 device, 2 buffer size) and its first visible row */
    int result;                      /* 0 open, 1 OK, -1 cancelled */
    int pressed, inside;
} PrefsDialog;

enum { BTN_NONE = 0, BTN_CANCEL, BTN_OK };

static const char *const SWITCH_LABEL[SWITCHES] = {
    "Hover help", "Remember the Arrange zoom", "Reverse the scroll direction",
    "Play starts from the last start position", "Play starts from the selection", "Smooth screen updates (vsync)"};

static const int FRAMES[] = {32, 64, 128, 256, 512, 1024, 2048, 4096};
#define NFRAMES ((int)(sizeof FRAMES / sizeof *FRAMES))

static int row_y(int which) { return 22 + which * 22; }
static Rect box_rect(int which) { return rect_make(12, row_y(which) + 1, BOX, BOX); }
static Rect row_rect(int which) { return rect_make(12, row_y(which), 340, 15); }
static Rect number_rect(int n) { return rect_make(12 + text_width(NUMBER[n].label, 1) + 8, row_y(SWITCHES + n) - 2, FIELD_W, FIELD_H); }
static const char *const DROP_LABEL[DROPS] = {"Audio output", "Audio input", "Buffer size"};
static Rect drop_rect(int which) {                             /* the field of a drop-down: its label, then a box */
    int x = 12 + text_width("Audio output", 1) + 10;
    return rect_make(x, row_y(SWITCHES + NUMBERS + which) - 2, which == DROP_BUF ? 190 : 250, FIELD_H + 2);
}
static int *choice_of(PrefsDialog *pr, int which) { return which == DROP_OUT ? &pr->device_choice : which == DROP_IN ? &pr->input_choice : &pr->frame_choice; }
static int list_count(const PrefsDialog *pr, int which) { return which == DROP_OUT ? 1 + pr->ndevices : which == DROP_IN ? 1 + pr->ninputs : NFRAMES; }
static Rect list_rect(const PrefsDialog *pr, int which) {
    int n = list_count(pr, which), rows = n < LIST_ROWS ? n : LIST_ROWS;
    Rect f = drop_rect(which);
    return rect_make(f.x, f.y + f.h - 1, f.w, rows * LIST_ROW + 2);
}
static void list_text(const PrefsDialog *pr, int which, int i, char *out, size_t size) {
    if (which == DROP_OUT) snprintf(out, size, "%s", i == 0 ? "System Default" : pr->devices[i - 1]);
    else if (which == DROP_IN) snprintf(out, size, "%s", i == 0 ? "Same as Output" : pr->inputs[i - 1]);
    else snprintf(out, size, "%d frames (%.1f ms)", FRAMES[i], 1000.0 * FRAMES[i] / 44100.0);
}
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
    for (int d = 0; d < DROPS; d++) {
        const char *const *label = DROP_LABEL;
        int focused = pr->focus == SWITCHES + NUMBERS + d;
        Rect f = drop_rect(d);
        if (pr->audio_available) pen_text(pen, 12, f.y + 5, label[d], BLACK, 1);
        else fb_text_dim(pen->fb, pen->ox + 12, pen->oy + f.y + 5, label[d], BLACK);
        pen_fillr(pen, f, pr->audio_available ? WHITE : FACE);
        pen_frame(pen, f, BLACK);
        if (focused && pr->audio_available) pen_frame(pen, rect_inflate(f, -2, -2), BLACK);
        char text[160];
        if (pr->audio_available) list_text(pr, d, *choice_of(pr, d), text, sizeof text);
        else snprintf(text, sizeof text, "%s", d == 0 ? "No audio device" : "");
        int fit = text_fit(text, f.w - 24);
        text[fit] = 0;
        pen_text(pen, f.x + 6, f.y + 5, text, BLACK, 1);
        if (pr->audio_available) for (int i = 0; i < 5; i++) pen_fill(pen, f.x + f.w - 17 + i, f.y + 7 + i, 9 - 2 * i, 1, BLACK);
    }
    Rect cancel = cancel_rect(content.w, content.h), ok = ok_rect(content.w, content.h);
    cancel.x += pen->ox; cancel.y += pen->oy;
    ok.x += pen->ox; ok.y += pen->oy;
    chrome_button(pen->fb, cancel, "Cancel", 0, pr->pressed == BTN_CANCEL && pr->inside, 0);
    chrome_button(pen->fb, ok, "OK", 1, pr->pressed == BTN_OK && pr->inside, 0);
    if (pr->open) {                                                                 /* the list, over everything else */
        int which = pr->open - 1, n = list_count(pr, which), rows = n < LIST_ROWS ? n : LIST_ROWS;
        Rect lr = list_rect(pr, which);
        int chosen = *choice_of(pr, which);
        pen_fillr(pen, lr, WHITE);
        pen_frame(pen, lr, BLACK);
        int bar = n > rows ? LIST_BAR_W + 1 : 0;                                    /* a scroll bar says there are more entries than show */
        for (int row = 0; row < rows && pr->first + row < n; row++) {
            int i = pr->first + row, y = lr.y + 1 + row * LIST_ROW;
            char text[160];
            list_text(pr, which, i, text, sizeof text);
            text[text_fit(text, lr.w - 16 - bar)] = 0;
            if (i == chosen) pen_fill(pen, lr.x + 1, y, lr.w - 2 - bar, LIST_ROW, BLACK);
            pen_text(pen, lr.x + 8, y + 4, text, i == chosen ? WHITE : BLACK, 1);
        }
        chrome_list_bar(pen->fb, rect_make(pen->ox + lr.x, pen->oy + lr.y, lr.w, lr.h), pr->first, n, rows);
    }
}

static int button_at(const Panel *p, int x, int y) {
    Rect c = chrome_content(p->rect);
    if (rect_contains(cancel_rect(c.w, c.h), x, y)) return BTN_CANCEL;
    if (rect_contains(ok_rect(c.w, c.h), x, y)) return BTN_OK;
    return BTN_NONE;
}

static void keep_in_view(PrefsDialog *pr) {
    int which = pr->open - 1, n = list_count(pr, which), chosen = *choice_of(pr, which);
    if (chosen < pr->first) pr->first = chosen;
    if (chosen >= pr->first + LIST_ROWS) pr->first = chosen - LIST_ROWS + 1;
    if (pr->first > n - LIST_ROWS) pr->first = n - LIST_ROWS;
    if (pr->first < 0) pr->first = 0;
}

static int mouse_down(Panel *p, void *app, int x, int y) {
    (void)app;
    PrefsDialog *pr = p->data;
    if (pr->open) {                                                                 /* the list takes the click, wherever it lands */
        int which = pr->open - 1, n = list_count(pr, which);
        Rect lr = list_rect(pr, which);
        int to = chrome_list_bar_hit(lr, pr->first, n, n < LIST_ROWS ? n : LIST_ROWS, x, y);
        if (to >= 0) { pr->first = to; return 1; }                                  /* the list's scroll bar: it stays open */
        pr->open = 0;
        if (rect_contains(lr, x, y)) {
            int i = pr->first + (y - lr.y - 1) / LIST_ROW;
            if (i >= 0 && i < list_count(pr, which)) *choice_of(pr, which) = i;
        }
        return 1;
    }
    if (pr->audio_available)
        for (int d = 0; d < DROPS; d++)
            if (rect_contains(drop_rect(d), x, y)) { pr->focus = SWITCHES + NUMBERS + d; pr->open = d + 1; pr->first = 0; keep_in_view(pr); return 1; }
    for (int i = 0; i < SWITCHES; i++) if (rect_contains(row_rect(i), x, y)) { pr->on[i] = !pr->on[i]; pr->focus = i; return 1; }
    for (int n = 0; n < NUMBERS; n++) if (rect_contains(number_rect(n), x, y)) { pr->focus = SWITCHES + n; return 1; }
    int b = button_at(p, x, y);
    pr->pressed = b;
    pr->inside = b != BTN_NONE;
    return b != BTN_NONE;
}

static void wheel(Panel *p, void *app, int x, int y, int dx, int dy) {
    (void)app; (void)x; (void)y; (void)dx;
    PrefsDialog *pr = p->data;
    if (!pr->open) return;
    int n = list_count(pr, pr->open - 1), most = n - LIST_ROWS;
    pr->first -= dy;
    if (pr->first > most) pr->first = most;
    if (pr->first < 0) pr->first = 0;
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
    int controls = SWITCHES + NUMBERS + (pr->audio_available ? DROPS : 0);
    if (mods & MOD_CMD) return 1;                           /* modal: no shortcuts */
    int drop = pr->focus >= SWITCHES + NUMBERS ? pr->focus - SWITCHES - NUMBERS : -1;
    if (pr->open) {                                          /* a list is showing: it has the keys */
        int which = pr->open - 1, n = list_count(pr, which);
        int *choice = choice_of(pr, which);
        if (key == SDLK_ESCAPE || key == SDLK_RETURN || key == SDLK_KP_ENTER) pr->open = 0;
        else if (key == SDLK_UP && *choice > 0) { (*choice)--; keep_in_view(pr); }
        else if (key == SDLK_DOWN && *choice < n - 1) { (*choice)++; keep_in_view(pr); }
        return 1;
    }
    if (drop >= 0 && (key == SDLK_UP || key == SDLK_DOWN)) {            /* on a drop-down, the arrows change the choice (Tab moves on) */
        int *choice = choice_of(pr, drop), n = list_count(pr, drop), c = *choice + (key == SDLK_UP ? -1 : 1);
        if (c >= 0 && c < n) *choice = c;
        return 1;
    }
    if (drop >= 0 && key == SDLK_SPACE) { pr->open = drop + 1; pr->first = 0; keep_in_view(pr); return 1; }
    if (key == SDLK_ESCAPE) pr->result = -1;
    else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) pr->result = 1;
    else if (key == SDLK_TAB || key == SDLK_DOWN || key == SDLK_UP) {
        int back = key == SDLK_UP || (key == SDLK_TAB && (mods & MOD_SHIFT));
        pr->focus = (pr->focus + (back ? controls - 1 : 1)) % controls;
    } else if (key == SDLK_SPACE && pr->focus < SWITCHES) {
        pr->on[pr->focus] = !pr->on[pr->focus];
    } else if (pr->focus >= SWITCHES && pr->focus < SWITCHES + NUMBERS) {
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
            if (n == 1 && (key == SDLK_MINUS || key == SDLK_KP_MINUS)) {                   /* the offset may be negative: a sign, as the first character */
                if (pr->fresh[n]) { buf[0] = 0; len = 0; }
                pr->fresh[n] = 0;
                if (len == 0) { buf[0] = '-'; buf[1] = 0; }
            }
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
    pr->on[5] = v->vsync != 0;
    snprintf(pr->buf[0], sizeof pr->buf[0], "%d", v->autosave_minutes);
    pr->fresh[0] = 1;
    snprintf(pr->buf[1], sizeof pr->buf[1], "%d", v->rec_offset_ms);
    pr->fresh[1] = 1;
    pr->focus = 0;
    pr->audio_available = v->audio_available != 0;
    pr->ndevices = v->ndevices < 0 ? 0 : v->ndevices > PREFS_DEVICES_MAX ? PREFS_DEVICES_MAX : v->ndevices;
    for (int i = 0; i < pr->ndevices; i++) snprintf(pr->devices[i], sizeof pr->devices[i], "%s", v->devices[i]);
    pr->device_choice = 0;
    if (v->audio_device[0]) {
        for (int i = 0; i < pr->ndevices; i++) if (strcmp(pr->devices[i], v->audio_device) == 0) pr->device_choice = i + 1;
        if (!pr->device_choice) {                                     /* the one in the preferences is not connected: it stays in the list, to be kept or changed */
            snprintf(pr->devices[pr->ndevices], sizeof pr->devices[0], "%s", v->audio_device);
            pr->device_choice = ++pr->ndevices;
        }
    }
    pr->ninputs = v->ninputs < 0 ? 0 : v->ninputs > PREFS_DEVICES_MAX ? PREFS_DEVICES_MAX : v->ninputs;
    for (int i = 0; i < pr->ninputs; i++) snprintf(pr->inputs[i], sizeof pr->inputs[i], "%s", v->inputs[i]);
    if (v->audio_input[0]) {
        for (int i = 0; i < pr->ninputs; i++) if (strcmp(pr->inputs[i], v->audio_input) == 0) pr->input_choice = i + 1;
        if (!pr->input_choice) {                                      /* not connected now: kept in the list, like the output */
            snprintf(pr->inputs[pr->ninputs], sizeof pr->inputs[0], "%s", v->audio_input);
            pr->input_choice = ++pr->ninputs;
        }
    }
    pr->frame_choice = 3;                                             /* 256, the usual */
    for (int i = 0; i < NFRAMES; i++) if (FRAMES[i] == v->audio_frames) pr->frame_choice = i;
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
    p->wheel = wheel;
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
    out->vsync = pr->on[5];
    out->autosave_minutes = minutes;
    int offset = atoi(pr->buf[1]);
    out->rec_offset_ms = offset < -500 ? -500 : offset > 500 ? 500 : offset;
    out->audio_available = pr->audio_available;
    out->audio_device[0] = 0;
    if (pr->device_choice > 0) snprintf(out->audio_device, sizeof out->audio_device, "%s", pr->devices[pr->device_choice - 1]);
    out->audio_input[0] = 0;
    if (pr->input_choice > 0) snprintf(out->audio_input, sizeof out->audio_input, "%s", pr->inputs[pr->input_choice - 1]);
    out->audio_frames = FRAMES[pr->frame_choice] == 256 ? 0 : FRAMES[pr->frame_choice];
}
