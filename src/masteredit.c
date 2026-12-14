/* Master Track: the song's tempo changes as a list, one row for each. Up and Down choose one, Return (or a
 * double-click) edits it, Delete removes it; Transport > Add Tempo Change adds one at the song position. Every
 * change is made by the app, as one undo step, so the window only reports what was asked. */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>

#include "app.h"
#include "core/scheduler.h"          /* clock_now, for double-click timing */
#include "editors.h"
#include "tip_text.h"

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

static int visible_rows(int content_h) { return imax(1, (content_h - MASTER_HEADER_H) / MASTER_ROW_H); }

int masteredit_selected(const Panel *p, const App *app) {
    if (!p || p->kind != PANEL_MASTER) return -1;
    const MasterEdit *m = p->data;
    return m->selected >= 0 && m->selected < app->song.ntempos ? m->selected : -1;
}

static void draw(Panel *p, void *vapp, Pen *pen, Rect content) {
    App *app = vapp;
    MasterEdit *m = p->data;
    const Song *song = &app->song;
    int w = content.w, h = content.h, n = song->ntempos, visible = visible_rows(h);
    pen_fill(pen, 0, 0, w, h, WHITE);
    pen_tip(pen, rect_make(0, 0, w, h), tip_text(TIP_MASTER_PANEL));

    m->selected = n ? imax(0, imin(m->selected, n - 1)) : 0;
    if (m->selected < m->first) m->first = m->selected;
    if (m->selected >= m->first + visible) m->first = m->selected - visible + 1;
    m->first = imax(0, imin(m->first, imax(0, n - visible)));

    pen_fill(pen, 0, 0, w, MASTER_HEADER_H - 2, FACE);
    pen_text(pen, 8, 4, "POSITION", BLACK, 1);
    pen_text(pen, 130, 4, "TEMPO", BLACK, 1);
    pen_hline(pen, 0, MASTER_HEADER_H - 2, w, BLACK);
    pen_tip(pen, rect_make(0, MASTER_HEADER_H, w, h - MASTER_HEADER_H), tip_text(TIP_MASTER_ROWS));

    int bar = song->ppqn * 4;
    for (int off = 0; off < visible; off++) {
        int index = m->first + off;
        if (index >= n) break;
        int tick = song->tempos[index].tick, y = MASTER_HEADER_H + off * MASTER_ROW_H;
        int chosen = index == m->selected;
        if (chosen) pen_fill(pen, 0, y - 1, w - 15, MASTER_ROW_H, BLACK);
        uint32_t ink = chosen ? WHITE : BLACK;
        char pos[32], bpm[16];
        snprintf(pos, sizeof pos, "%d.%d.%d%s", tick / bar + 1, tick % bar / song->ppqn + 1, tick % song->ppqn, index == 0 ? "  (start)" : "");
        snprintf(bpm, sizeof bpm, "%.1f", song->tempos[index].bpm);
        pen_text(pen, 8, y + 2, pos, ink, 1);
        pen_text(pen, 130, y + 2, bpm, ink, 1);
    }
    chrome_vscrollbar(pen->fb, rect_make(pen->ox + w - 15, pen->oy + MASTER_HEADER_H, 14, h - MASTER_HEADER_H - GROW_SIZE),
                      chrome_scroll_fraction(m->first, n, visible), n ? imin(1.0, (double)visible / n) : 1.0);
}

static int mouse_down(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    MasterEdit *m = p->data;
    (void)x;
    if (y < MASTER_HEADER_H) return 0;
    int row = m->first + (y - MASTER_HEADER_H) / MASTER_ROW_H;
    if (row >= app->song.ntempos) return 0;
    m->selected = row;
    double now = clock_now();
    if (m->last_row == row + 1 && now - m->last_click < 0.4) {       /* twice: edit it */
        m->last_row = 0;
        app_tempo_prompt(app, row);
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
    int n = app->song.ntempos, visible = visible_rows(chrome_content(p->rect).h);
    if (n == 0) return 0;
    m->selected = imax(0, imin(m->selected, n - 1));
    switch (key) {
    case SDLK_UP: m->selected = imax(0, m->selected - 1); return 1;
    case SDLK_DOWN: m->selected = imin(n - 1, m->selected + 1); return 1;
    case SDLK_PAGEUP: m->selected = imax(0, m->selected - visible); return 1;
    case SDLK_PAGEDOWN: m->selected = imin(n - 1, m->selected + visible); return 1;
    case SDLK_HOME: m->selected = 0; return 1;
    case SDLK_END: m->selected = n - 1; return 1;
    case SDLK_RETURN: case SDLK_KP_ENTER: app_tempo_prompt(app, m->selected); return 1;
    case SDLK_DELETE: case SDLK_BACKSPACE: app_delete_tempo(app, m->selected); return 1;
    default: return 0;
    }
}

Panel *masteredit_new(Rect rect) {
    Panel *p = panel_new(PANEL_MASTER, "Master Track", rect, 1);
    MasterEdit *m = calloc(1, sizeof *m);
    if (!p || !m) { free(m); free(p); return NULL; }
    p->resizable = 1;
    p->min_w = 250;
    p->min_h = 100;
    p->data = m;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->key_down = key_down;
    return p;
}
