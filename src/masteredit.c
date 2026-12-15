/* Master Track: the song's tempo changes and time signatures as one list in time order. Up and Down choose a row,
 * Return (or a double-click) edits it, Delete removes it (not the first of either kind, which the song always has);
 * Transport > Add Tempo Change / Add Signature Change add one at the song position. Every change is made by the app, as
 * one undo step, so the window only reports what was asked. */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "core/bars.h"
#include "core/scheduler.h"          /* clock_now, for double-click timing */
#include "editors.h"
#include "tip_text.h"

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

typedef struct { int kind, index, tick; } Row;

/* Every change in time order; at one position the signature comes first, as a bar's signature is there before its tempo. */
static int row_less(const Row *a, const Row *b) {
    if (a->tick != b->tick) return a->tick < b->tick;
    if (a->kind != b->kind) return a->kind == MASTER_SIGNATURE;
    return a->index < b->index;
}

static Row *build_rows(const Song *song, int *n) {
    int total = song->ntempos + song->nsigs;
    Row *rows = malloc((size_t)(total > 0 ? total : 1) * sizeof *rows);
    *n = 0;
    if (!rows) return NULL;
    for (int i = 0; i < song->ntempos; i++) rows[(*n)++] = (Row){MASTER_TEMPO, i, song->tempos[i].tick};
    for (int i = 0; i < song->nsigs; i++) rows[(*n)++] = (Row){MASTER_SIGNATURE, i, song_bar_start(song, song->sigs[i].bar)};
    for (int i = 1; i < *n; i++) {                                    /* insertion sort: the list is short and nearly in order */
        Row r = rows[i];
        int j = i - 1;
        while (j >= 0 && row_less(&r, &rows[j])) { rows[j + 1] = rows[j]; j--; }
        rows[j + 1] = r;
    }
    return rows;
}

static int visible_rows(int content_h) { return imax(1, (content_h - MASTER_HEADER_H) / MASTER_ROW_H); }

static int find_row(const Row *rows, int n, int kind, int index) {
    for (int i = 0; i < n; i++) if (rows[i].kind == kind && rows[i].index == index) return i;
    return -1;
}

int masteredit_selected(const Panel *p, const App *app, int *kind) {
    if (!p || p->kind != PANEL_MASTER) return -1;
    const MasterEdit *m = p->data;
    if (m->sel_index < 0) {                                          /* nothing chosen yet: the first row, as the window will show */
        if (kind) *kind = app->song.nsigs ? MASTER_SIGNATURE : MASTER_TEMPO;
        return 0;
    }
    int bound = m->sel_kind == MASTER_TEMPO ? app->song.ntempos : app->song.nsigs;
    if (m->sel_index < 0 || m->sel_index >= bound) return -1;
    if (kind) *kind = m->sel_kind;
    return m->sel_index;
}

/* The selection as a row number. When what was chosen has gone (a delete, an undo) it moves to the nearest change of the
 * same kind, or to the first row if there is none. */
static int selected_row(MasterEdit *m, const Row *rows, int n) {
    int at = m->sel_index < 0 ? -1 : find_row(rows, n, m->sel_kind, m->sel_index);
    if (at >= 0 || n == 0) return at;
    int last = -1;
    for (int i = 0; i < n; i++) if (rows[i].kind == m->sel_kind && rows[i].index > last) last = rows[i].index;
    at = last >= 0 && m->sel_index >= 0 ? find_row(rows, n, m->sel_kind, imin(m->sel_index, last)) : 0;     /* nothing chosen yet: the first */
    m->sel_kind = rows[at].kind;
    m->sel_index = rows[at].index;
    return at;
}

static void choose(MasterEdit *m, const Row *rows, int row) {
    m->sel_kind = rows[row].kind;
    m->sel_index = rows[row].index;
}

static void draw(Panel *p, void *vapp, Pen *pen, Rect content) {
    App *app = vapp;
    MasterEdit *m = p->data;
    const Song *song = &app->song;
    int w = content.w, h = content.h, n, visible = visible_rows(h);
    pen_fill(pen, 0, 0, w, h, WHITE);
    pen_tip(pen, rect_make(0, 0, w, h), tip_text(TIP_MASTER_PANEL));
    pen_fill(pen, 0, 0, w, MASTER_HEADER_H - 2, FACE);
    pen_text(pen, 8, 4, "POSITION", BLACK, 1);
    pen_text(pen, 130, 4, "CHANGE", BLACK, 1);
    pen_text(pen, 230, 4, "VALUE", BLACK, 1);
    pen_hline(pen, 0, MASTER_HEADER_H - 2, w, BLACK);
    pen_tip(pen, rect_make(0, MASTER_HEADER_H, w, h - MASTER_HEADER_H), tip_text(TIP_MASTER_ROWS));

    Row *rows = build_rows(song, &n);
    if (!rows) return;
    int sel = selected_row(m, rows, n);
    if (sel >= 0 && sel < m->first) m->first = sel;
    if (sel >= m->first + visible) m->first = sel - visible + 1;
    m->first = imax(0, imin(m->first, imax(0, n - visible)));

    for (int off = 0; off < visible; off++) {
        int row = m->first + off;
        if (row >= n) break;
        int y = MASTER_HEADER_H + off * MASTER_ROW_H, chosen = row == sel;
        if (chosen) pen_fill(pen, 0, y - 1, w - 15, MASTER_ROW_H, BLACK);
        uint32_t ink = chosen ? WHITE : BLACK;
        char pos[32], value[16];
        song_pos_text(song, rows[row].tick, pos, sizeof pos);
        if (rows[row].index == 0) snprintf(pos + strlen(pos), sizeof pos - strlen(pos), "  (start)");
        if (rows[row].kind == MASTER_TEMPO) snprintf(value, sizeof value, "%.2f%s", song->tempos[rows[row].index].bpm, song->tempos[rows[row].index].ramp && rows[row].index + 1 < song->ntempos ? " >" : "");
        else if (song->nsigs) snprintf(value, sizeof value, "%d/%d", song->sigs[rows[row].index].num, song->sigs[rows[row].index].den);
        else snprintf(value, sizeof value, "4/4");
        pen_text(pen, 8, y + 2, pos, ink, 1);
        pen_text(pen, 130, y + 2, rows[row].kind == MASTER_TEMPO ? "Tempo" : "Signature", ink, 1);
        pen_text(pen, 230, y + 2, value, ink, 1);
    }
    chrome_vscrollbar(pen->fb, rect_make(pen->ox + w - 15, pen->oy + MASTER_HEADER_H, 14, h - MASTER_HEADER_H - GROW_SIZE),
                      chrome_scroll_fraction(m->first, n, visible), n ? imin(1.0, (double)visible / n) : 1.0);
    free(rows);
}

/* What a double-click or Return does to the chosen change. */
static void edit_selected(App *app, int kind, int index) {
    if (kind == MASTER_TEMPO) app_tempo_prompt(app, index);
    else app_signature_prompt(app, index);
}

static int mouse_down(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    MasterEdit *m = p->data;
    (void)x;
    if (y < MASTER_HEADER_H) return 0;
    int n;
    Row *rows = build_rows(&app->song, &n);
    if (!rows) return 0;
    int row = m->first + (y - MASTER_HEADER_H) / MASTER_ROW_H;
    if (row >= n) { free(rows); return 0; }
    choose(m, rows, row);
    int kind = rows[row].kind, index = rows[row].index;
    free(rows);
    double now = clock_now();
    if (m->last_row == row + 1 && now - m->last_click < 0.4) {       /* twice: edit it */
        m->last_row = 0;
        edit_selected(app, kind, index);
    } else {
        m->last_row = row + 1;                                       /* +1: zero-initialised state must not mean "row 0" */
        m->last_click = now;
    }
    return 1;
}

static int key_down(Panel *p, void *vapp, int key, int mods) {
    App *app = vapp;
    MasterEdit *m = p->data;
    if (mods & MOD_CMD) return 0;
    int n;
    Row *rows = build_rows(&app->song, &n);
    if (!rows || n == 0) { free(rows); return 0; }
    int sel = selected_row(m, rows, n), visible = visible_rows(chrome_content(p->rect).h), handled = 1;
    int kind = rows[sel].kind, index = rows[sel].index;
    switch (key) {
    case SDLK_UP: choose(m, rows, imax(0, sel - 1)); break;
    case SDLK_DOWN: choose(m, rows, imin(n - 1, sel + 1)); break;
    case SDLK_PAGEUP: choose(m, rows, imax(0, sel - visible)); break;
    case SDLK_PAGEDOWN: choose(m, rows, imin(n - 1, sel + visible)); break;
    case SDLK_HOME: choose(m, rows, 0); break;
    case SDLK_END: choose(m, rows, n - 1); break;
    case SDLK_RETURN: case SDLK_KP_ENTER: free(rows); edit_selected(app, kind, index); return 1;
    case SDLK_DELETE: case SDLK_BACKSPACE:
        free(rows);
        if (kind == MASTER_TEMPO) app_delete_tempo(app, index);
        else app_delete_signature(app, index);
        return 1;
    default: handled = 0;
    }
    free(rows);
    return handled;
}

Panel *masteredit_new(Rect rect) {
    Panel *p = panel_new(PANEL_MASTER, "Master Track", rect, 1);
    MasterEdit *m = calloc(1, sizeof *m);
    if (!p || !m) { free(m); free(p); return NULL; }
    p->resizable = 1;
    p->min_w = 310;
    p->min_h = 100;
    m->sel_index = -1;                                               /* nothing chosen yet: the first row is */
    p->data = m;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->key_down = key_down;
    return p;
}
