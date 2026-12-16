/* Track Duck: the settings of a track's duck (see core/duck.h and DUCK_PLAN.md). It records an answer and the app reads it. */
#include <SDL_keycode.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"          /* MOD_ */
#include "chrome.h"
#include "core/duck.h"
#include "dialogs.h"
#include "menu.h"

#define WIDTH 380
#define HEIGHT 300
#define ROW_H 28
#define ROW_Y 12
#define CTRL_X 150
#define CTRL_W 214
#define CTRL_H 22
#define LIST_ROW 16
#define LIST_ROWS 8
#define BUTTON_W 80
#define BUTTON_H 22

enum { F_AMOUNT, F_FOLLOW, F_NOTE, F_SHAPE, F_RELEASE, F_CC, F_LEVEL, F_COUNT };
static const char *const LABEL[F_COUNT] = {"Amount (%)", "Follow", "Note (blank: any)", "Shape", "Release", "Controller", "Level (blank: usual)"};
static const char *const LABEL_THRESHOLD = "Threshold (-dB, blank: 24)";
static int is_number(int f) { return f == F_AMOUNT || f == F_NOTE || f == F_LEVEL; }

#define GRID_ENTRIES (1 + DUCK_GRIDS)                     /* Off, then the grids; the tracks come after */

typedef struct {
    char number[F_COUNT][4];                              /* the numeric fields' text */
    int choice[F_COUNT];                                  /* the drop-downs' choices (F_FOLLOW: an index into the follow list) */
    int focus;                                            /* the field with the keyboard */
    int open;                                             /* the drop-down whose list is showing, or -1 */
    int first;                                            /* the first row of that list that shows */
    int ntracks;
    int *track_of;                                        /* follow entry GRID_ENTRIES + i is song track track_of[i] */
    unsigned char *track_audio;                           /* ...and whether that one is an audio track (an audio track can be followed by an audio track: when it gets loud) */
    char (*track_label)[40];
    int pressed, inside, result;
    char title[NAME_MAX_LEN + 16];
    int fresh;                                            /* the focused number is as offered (shown highlighted): typing or Backspace replaces it all */
    int audio;                                            /* an audio track: it is ducked in the mixer, so there is no controller and no level to set */
} DuckDialog;

enum { BTN_NONE = 0, BTN_CANCEL, BTN_OK };

static int follow_count(const DuckDialog *d) { return GRID_ENTRIES + d->ntracks; }
static int follows_audio(const DuckDialog *d) { int f = d->choice[F_FOLLOW]; return f >= GRID_ENTRIES && d->track_audio[f - GRID_ENTRIES]; }

static int list_count(const DuckDialog *d, int f) {
    switch (f) {
    case F_FOLLOW: return follow_count(d);
    case F_SHAPE: return DUCK_SHAPES;
    case F_RELEASE: return DUCK_RELEASES;
    default: return 2;                                    /* F_CC: volume, expression */
    }
}

static const char *list_text(const DuckDialog *d, int f, int i, char *buf, size_t size) {
    switch (f) {
    case F_FOLLOW:
        if (i == 0) return "Off";
        if (i < GRID_ENTRIES) { snprintf(buf, size, "Grid, every %s note", duck_grid_name(i - 1)); return buf; }
        return d->track_label[i - GRID_ENTRIES];
    case F_SHAPE: return duck_shape_name(i);
    case F_RELEASE: snprintf(buf, size, "%s note", duck_release_name(i)); return buf;
    default: return i ? "Expression (CC 11)" : "Volume (CC 7)";
    }
}

/* A small picture of how a shape recovers: the level drops at the trigger (the left edge) and climbs back. The picture spans two release lengths, so a
 * slow shape is seen to take twice as long as the others, and a pump to have mostly recovered early. */
#define DIAGRAM_W 48
#define DIAGRAM_H 13
static void draw_shape(Pen *pen, int x, int y, int shape, uint32_t ink) {
    pen_frame(pen, rect_make(x, y, DIAGRAM_W, DIAGRAM_H), ink);
    int inner_w = DIAGRAM_W - 2, inner_h = DIAGRAM_H - 5, top = y + 2, last = -1;
    double release_units = shape == DUCK_SLOW ? 2.0 : 1.0;
    for (int px = 0; px < inner_w; px++) {
        double t = 2.0 * px / (inner_w - 1);                                   /* in release lengths of the others */
        double level = 1.0 - duck_envelope(shape, t / release_units);
        int row = top + (int)lround((1.0 - level) * inner_h);                   /* free level at the top, ducked at the bottom */
        int from = last < 0 ? top : (row < last ? row : last), to = last < 0 ? row : (row < last ? last : row);
        if (px == 0) { from = top; to = top + inner_h; }                        /* the drop at the trigger */
        pen_fill(pen, x + 1 + px, from, 1, to - from + 1, ink);
        last = row;
    }
}

static Rect ctrl_rect(int f) { return rect_make(CTRL_X, ROW_Y + f * ROW_H, CTRL_W, CTRL_H); }
static Rect list_rect(const DuckDialog *d, int f) {
    int rows = list_count(d, f) < LIST_ROWS ? list_count(d, f) : LIST_ROWS;
    Rect c = ctrl_rect(f);
    return rect_make(c.x, c.y + c.h - 1, c.w, rows * LIST_ROW + 2);
}
static Rect button_rect(int which, int w, int h) {
    int y = h - 12 - BUTTON_H;
    return which == BTN_OK ? rect_make(w - 12 - BUTTON_W, y, BUTTON_W, BUTTON_H) : rect_make(w - 12 - BUTTON_W - 18 - BUTTON_W, y, BUTTON_W, BUTTON_H);
}

/* A field that does nothing now: the note is for a track to follow. */
/* Give the focus to field f; a number that has text in it is highlighted, to be replaced by what is typed. */
static void focus_field(DuckDialog *d, int f);

static int field_off(const DuckDialog *d, int f) { return (f == F_NOTE && d->choice[F_FOLLOW] < GRID_ENTRIES) || (d->audio && (f == F_CC || f == F_LEVEL)); }

static void draw(Panel *p, void *app, Pen *pen, Rect content) {
    (void)app;
    DuckDialog *d = p->data;
    pen_fill(pen, 0, 0, content.w, content.h, FACE);
    for (int f = 0; f < F_COUNT; f++) {
        Rect r = ctrl_rect(f);
        int off = field_off(d, f);
        const char *label = f == F_NOTE && follows_audio(d) ? LABEL_THRESHOLD : LABEL[f];             /* (following an audio track, the note field is the level that makes it duck) */
        if (off) fb_text_dim(pen->fb, pen->ox + 12, pen->oy + r.y + 7, label, BLACK);
        else pen_text(pen, 12, r.y + 7, label, BLACK, 1);
        pen_fillr(pen, r, WHITE);
        pen_frame(pen, r, BLACK);
        if (d->focus == f && !off) pen_frame(pen, rect_inflate(r, -2, -2), BLACK);
        if (is_number(f)) {
            char shown[8];
            int highlighted = d->focus == f && !off && d->fresh && d->number[f][0];
            snprintf(shown, sizeof shown, "%s%s", d->number[f], d->focus == f && !off && !highlighted ? "|" : "");
            if (highlighted) pen_fill(pen, r.x + 4, r.y + 4, text_width(d->number[f], 1) + 4, r.h - 8, BLACK);
            if (!off) pen_text(pen, r.x + 6, r.y + 7, shown, highlighted ? WHITE : BLACK, 1);
        } else {
            char buf[48];
            const char *t = list_text(d, f, d->choice[f], buf, sizeof buf);
            pen_text(pen, r.x + 6, r.y + 7, t, BLACK, 1);
            if (f == F_SHAPE) draw_shape(pen, r.x + r.w - 17 - 8 - DIAGRAM_W, r.y + 4, d->choice[f], BLACK);
            for (int i = 0; i < 5; i++) pen_fill(pen, r.x + r.w - 17 + i, r.y + 8 + i, 9 - 2 * i, 1, BLACK);
        }
    }
    pen_text(pen, 12, ROW_Y + F_COUNT * ROW_H + 4, "Scales the track's own volume at each trigger", BLACK, 1);
    pen_text(pen, 12, ROW_Y + F_COUNT * ROW_H + 18, "(or Level, if it sets none), then recovers.", BLACK, 1);
    for (int b = BTN_CANCEL; b <= BTN_OK; b++) {
        Rect r = button_rect(b, content.w, content.h);
        r.x += pen->ox; r.y += pen->oy;
        chrome_button(pen->fb, r, b == BTN_OK ? "OK" : "Cancel", b == BTN_OK, d->pressed == b && d->inside, 0);
    }
    if (d->open >= 0) {                                                                     /* the list, over everything else */
        Rect lr = list_rect(d, d->open);
        int n = list_count(d, d->open), rows = n < LIST_ROWS ? n : LIST_ROWS;
        pen_fillr(pen, lr, WHITE);
        pen_frame(pen, lr, BLACK);
        int bar = n > rows ? LIST_BAR_W + 1 : 0;                                     /* a scroll bar says there are more entries than show */
        for (int row = 0; row < rows; row++) {
            int i = d->first + row;
            if (i >= n) break;
            int y = lr.y + 1 + row * LIST_ROW, chosen = i == d->choice[d->open];
            if (chosen) pen_fill(pen, lr.x + 1, y, lr.w - 2 - bar, LIST_ROW, BLACK);
            char buf[48];
            pen_text(pen, lr.x + 8, y + 4, list_text(d, d->open, i, buf, sizeof buf), chosen ? WHITE : BLACK, 1);
            if (d->open == F_SHAPE) draw_shape(pen, lr.x + lr.w - 8 - DIAGRAM_W - bar, y + 1, i, chosen ? WHITE : BLACK);
        }
        chrome_list_bar(pen->fb, rect_make(pen->ox + lr.x, pen->oy + lr.y, lr.w, lr.h), d->first, n, rows);
    }
}

static int button_at(const Panel *p, int x, int y) {
    Rect c = chrome_content(p->rect);
    for (int b = BTN_CANCEL; b <= BTN_OK; b++) if (rect_contains(button_rect(b, c.w, c.h), x, y)) return b;
    return BTN_NONE;
}

static void keep_in_view(DuckDialog *d) {
    int n = list_count(d, d->open);
    if (d->choice[d->open] < d->first) d->first = d->choice[d->open];
    if (d->choice[d->open] >= d->first + LIST_ROWS) d->first = d->choice[d->open] - LIST_ROWS + 1;
    if (d->first > n - LIST_ROWS) d->first = n - LIST_ROWS;
    if (d->first < 0) d->first = 0;
}

static int mouse_down(Panel *p, void *app, int x, int y) {
    (void)app;
    DuckDialog *d = p->data;
    if (d->open >= 0) {                                                                      /* the list takes the click, wherever it lands */
        Rect lr = list_rect(d, d->open);
        int f = d->open, count = list_count(d, f);
        int to = chrome_list_bar_hit(lr, d->first, count, count < LIST_ROWS ? count : LIST_ROWS, x, y);
        if (to >= 0) { d->first = to; return 1; }                                    /* the list's scroll bar: it stays open */
        d->open = -1;
        if (rect_contains(lr, x, y)) {
            int i = d->first + (y - lr.y - 1) / LIST_ROW;
            if (i >= 0 && i < list_count(d, f)) d->choice[f] = i;
        }
        return 1;
    }
    for (int f = 0; f < F_COUNT; f++)
        if (rect_contains(ctrl_rect(f), x, y) && !field_off(d, f)) {
            focus_field(d, f);
            if (!is_number(f)) { d->open = f; d->first = 0; keep_in_view(d); }
            return 1;
        }
    int b = button_at(p, x, y);
    d->pressed = b;
    d->inside = b != BTN_NONE;
    return 1;
}

static void mouse_move(Panel *p, void *app, int x, int y) {
    (void)app;
    DuckDialog *d = p->data;
    if (d->pressed) d->inside = button_at(p, x, y) == d->pressed;
}

static void mouse_up(Panel *p, void *app, int x, int y) {
    (void)app;
    DuckDialog *d = p->data;
    int was = d->pressed;
    d->pressed = BTN_NONE;
    if (!was || button_at(p, x, y) != was) return;
    d->result = was == BTN_OK ? 1 : -1;
}

static void wheel(Panel *p, void *app, int x, int y, int dx, int dy) {
    (void)app; (void)x; (void)y; (void)dx;
    DuckDialog *d = p->data;
    if (d->open < 0) return;
    d->first -= dy;
    int most = list_count(d, d->open) - LIST_ROWS;
    if (d->first > most) d->first = most;
    if (d->first < 0) d->first = 0;
}

static void focus_field(DuckDialog *d, int f) {
    d->focus = f;
    d->fresh = is_number(f) && d->number[f][0] != 0;
}

static void next_field(DuckDialog *d, int delta) {
    for (int i = 0; i < F_COUNT; i++) {
        focus_field(d, (d->focus + delta + F_COUNT) % F_COUNT);
        if (!field_off(d, d->focus)) return;
    }
}

static int key_down(Panel *p, void *app, int key, int mods) {
    (void)app;
    DuckDialog *d = p->data;
    if (mods & MOD_CMD) return 1;                                                            /* modal: no shortcuts */
    if (d->open >= 0) {
        int f = d->open, n = list_count(d, f);
        if (key == SDLK_ESCAPE || key == SDLK_RETURN || key == SDLK_KP_ENTER) d->open = -1;
        else if (key == SDLK_UP && d->choice[f] > 0) { d->choice[f]--; keep_in_view(d); }
        else if (key == SDLK_DOWN && d->choice[f] < n - 1) { d->choice[f]++; keep_in_view(d); }
        return 1;
    }
    switch (key) {
    case SDLK_ESCAPE: d->result = -1; return 1;
    case SDLK_RETURN: case SDLK_KP_ENTER: d->result = 1; return 1;
    case SDLK_TAB: next_field(d, (mods & MOD_SHIFT) ? -1 : 1); return 1;
    case SDLK_UP: case SDLK_DOWN:
        if (is_number(d->focus)) next_field(d, key == SDLK_UP ? -1 : 1);
        else {
            int n = list_count(d, d->focus), c = d->choice[d->focus] + (key == SDLK_UP ? -1 : 1);
            if (c >= 0 && c < n) d->choice[d->focus] = c;
        }
        return 1;
    case SDLK_SPACE: if (!is_number(d->focus)) { d->open = d->focus; keep_in_view(d); return 1; } break;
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
            if (n < 3) { t[n] = (char)('0' + digit); t[n + 1] = 0; }
        }
    }
    return 1;
}

static void destroy(Panel *p) {
    DuckDialog *d = p->data;
    if (!d) return;
    free(d->track_of);
    free(d->track_label);
    free(d->track_audio);
    free(d);
    p->data = NULL;
}

Panel *duckdialog_new(int canvas_w, int canvas_h, const Song *song, int track) {
    if (track < 0 || track >= song->ntracks) return NULL;
    DuckDialog *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->track_of = calloc((size_t)(song->ntracks > 0 ? song->ntracks : 1), sizeof *d->track_of);
    d->track_label = calloc((size_t)(song->ntracks > 0 ? song->ntracks : 1), sizeof *d->track_label);
    d->track_audio = calloc((size_t)(song->ntracks > 0 ? song->ntracks : 1), sizeof *d->track_audio);
    if (!d->track_of || !d->track_label || !d->track_audio) { free(d->track_of); free(d->track_label); free(d->track_audio); free(d); return NULL; }
    d->audio = song->tracks[track].audio != 0;
    for (int t = 0; t < song->ntracks; t++) {
        if (t == track || song->tracks[t].folder) continue;                           /* not itself, and a folder plays nothing */
        if (song->tracks[t].audio && !d->audio) continue;                             /* a MIDI track cannot listen to audio: only an audio track can follow one */
        snprintf(d->track_label[d->ntracks], sizeof d->track_label[0], song->tracks[t].audio ? "Audio %d: %.26s" : "Track %d: %.26s", t + 1, song->tracks[t].name);
        d->track_audio[d->ntracks] = song->tracks[t].audio != 0;
        d->track_of[d->ntracks++] = t;
    }
    const DuckSettings *s = &song->tracks[track].duck;
    snprintf(d->number[F_AMOUNT], sizeof d->number[0], "%d", s->amount < 0 ? 0 : s->amount > 100 ? 100 : s->amount);
    if (s->source == DUCK_TRACK && s->track >= 0 && s->track < song->ntracks && song->tracks[s->track].audio) {
        int thr = song->tracks[track].duck_threshold;
        if (thr > 0 && thr <= 60) snprintf(d->number[F_NOTE], sizeof d->number[0], "%d", thr);                                 /* following audio: the threshold */
    } else if (s->pitch > 0 && s->pitch <= 128) snprintf(d->number[F_NOTE], sizeof d->number[0], "%d", s->pitch - 1);
    if (s->base > 0 && s->base <= 127) snprintf(d->number[F_LEVEL], sizeof d->number[0], "%d", s->base);
    d->choice[F_FOLLOW] = 0;
    if (s->source == DUCK_GRID) d->choice[F_FOLLOW] = 1 + (s->grid >= 0 && s->grid < DUCK_GRIDS ? s->grid : 0);
    else if (s->source == DUCK_TRACK)
        for (int i = 0; i < d->ntracks; i++) if (d->track_of[i] == s->track) d->choice[F_FOLLOW] = GRID_ENTRIES + i;
    d->choice[F_SHAPE] = s->shape >= 0 && s->shape < DUCK_SHAPES ? s->shape : 0;
    d->choice[F_RELEASE] = s->release >= 0 && s->release < DUCK_RELEASES ? s->release : 0;
    d->choice[F_CC] = s->cc11 ? 1 : 0;
    d->open = -1;
    focus_field(d, 0);                                    /* the amount, highlighted */
    snprintf(d->title, sizeof d->title, "Duck: %.*s", NAME_MAX_LEN - 1, song->tracks[track].name);
    int w = WIDTH < canvas_w - 8 ? WIDTH : canvas_w - 8, h = HEIGHT < canvas_h - 40 ? HEIGHT : canvas_h - 40;
    int y = (canvas_h - h) / 3;
    Panel *p = panel_new(PANEL_DUCK, d->title, rect_make((canvas_w - w) / 2, y > MENU_BAR_H + 8 ? y : MENU_BAR_H + 8, w, h), 0);
    if (!p) { destroy(&(Panel){.data = d}); return NULL; }
    p->data = d;
    p->modal = 1;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->mouse_move = mouse_move;
    p->mouse_up = mouse_up;
    p->wheel = wheel;
    p->key_down = key_down;
    p->destroy = destroy;
    return p;
}

int duckdialog_result(const Panel *p) { return p ? ((const DuckDialog *)p->data)->result : 0; }

int duckdialog_threshold(const Panel *p) {
    if (!p) return 0;
    const DuckDialog *d = p->data;
    if (!follows_audio(d) || !d->number[F_NOTE][0]) return 0;
    int n = atoi(d->number[F_NOTE]);
    return n < 1 ? 0 : n > 60 ? 60 : n;
}

void duckdialog_values(const Panel *p, DuckSettings *out) {
    if (!p || !out) return;
    const DuckDialog *d = p->data;
    int amount = atoi(d->number[F_AMOUNT]);
    out->amount = amount > 100 ? 100 : amount;
    int f = d->choice[F_FOLLOW];
    out->source = f == 0 ? DUCK_OFF : f < GRID_ENTRIES ? DUCK_GRID : DUCK_TRACK;
    out->grid = f >= 1 && f < GRID_ENTRIES ? f - 1 : 0;
    out->track = f >= GRID_ENTRIES ? d->track_of[f - GRID_ENTRIES] : 0;
    out->pitch = 0;
    if (d->number[F_NOTE][0] && !follows_audio(d)) { int n = atoi(d->number[F_NOTE]); out->pitch = (n > 127 ? 127 : n) + 1; }      /* the note, for a MIDI source (an audio one has a threshold instead: see duckdialog_threshold) */
    out->shape = d->choice[F_SHAPE];
    out->release = d->choice[F_RELEASE];
    out->cc11 = d->choice[F_CC] == 1;
    int level = atoi(d->number[F_LEVEL]);
    out->base = d->number[F_LEVEL][0] ? (level < 1 ? 1 : level > 127 ? 127 : level) : 0;
}
