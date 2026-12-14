/* List Edit: every note and event in the song, as rows you can change.
 * Arrows move, digits start editing a value, Enter commits, Delete removes,
 * minus/plus nudge the position by one grid step. */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "core/editing.h"
#include "core/eventlist.h"
#include "editors.h"
#include "tip_text.h"

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

typedef struct { const char *heading; int width; int field; } Column;
static const Column COLUMNS[] = {
    {"POS", 92, FIELD_NONE}, {"TRK", 32, FIELD_NONE}, {"KIND", 96, FIELD_NONE},
    {"CH", 28, FIELD_CHANNEL}, {"D1", 88, FIELD_DATA1}, {"D2", 64, FIELD_DATA2},
    {"LEN", 64, FIELD_LENGTH},
};
#define NCOLUMNS ((int)(sizeof COLUMNS / sizeof *COLUMNS))

static int visible_rows(int content_h) { return imax(1, (content_h - LIST_HEADER_H) / LIST_ROW_H); }

static void follow(App *app, ListEdit *l, const Row *row);

/* The Show pop-up (a hidden menu of the app's), dropping from where it was asked for. */
static void show_menu(App *app, const Panel *p, int x, int y) {
    Rect c = chrome_content(p->rect);
    menubar_popup(&app->menubar, menubar_find(&app->menubar, "List Show"), c.x + x, c.y + y);
}

static void insert_menu(App *app, const Panel *p, int x, int y) {
    Rect c = chrome_content(p->rect);
    menubar_popup(&app->menubar, menubar_find(&app->menubar, "List Insert"), c.x + x, c.y + y);
}

int listedit_hidden(const Panel *p) { return p && p->kind == PANEL_LIST ? ((const ListEdit *)p->data)->hidden : 0; }

void listedit_toggle_kind(Panel *p, int kind) {
    if (!p || p->kind != PANEL_LIST) return;
    ListEdit *l = p->data;
    l->hidden ^= kind & LIST_ALL_KINDS;
    l->hidden &= LIST_ALL_KINDS;
    l->selected = 0;                                          /* the rows moved under it: start from the top again */
    l->first = 0;
    l->editing = 0;
    l->scrolled = 0;
}

int listedit_insert(App *app, Panel *p, int kind) {
    if (!p || p->kind != PANEL_LIST) return 0;
    ListEdit *l = p->data;
    Row *rows;
    int n, track = -1, part = -1, tick = 0;
    if (!eventlist_build_filtered(&app->song, l->hidden, &rows, &n)) return 0;
    if (n > 0) {
        Row at = rows[imax(0, imin(l->selected, n - 1))];
        track = at.track; part = at.part; tick = at.tick;
    }
    free(rows);
    if (track < 0) {                                          /* an empty list: the selected track's first part */
        track = app->arrange.selected;
        if (track < 0 || track >= app->song.ntracks || app->song.tracks[track].nparts == 0) return 0;
        part = 0;
        tick = app->song.tracks[track].parts[0].start;
    }
    if (!app_push_undo(app)) return 0;
    int index = eventlist_insert(&app->song, track, part, tick, kind);
    if (index < 0) { app_drop_undo(app); return 0; }
    l->hidden &= ~kind;                                       /* it would vanish at once if its kind were hidden */
    follow(app, l, &(Row){track, part, ROW_EVENT, index, tick});
    l->column = 4;                                            /* ready to type its value */
    l->editing = 0;
    l->scrolled = 0;
    return 1;
}

static void draw(Panel *p, void *vapp, Pen *pen, Rect content) {
    App *app = vapp;
    ListEdit *l = p->data;
    int w = content.w, h = content.h;
    pen_fill(pen, 0, 0, w, h, WHITE);
    pen_tip(pen, rect_make(0, 0, w, h), tip_text(TIP_LIST_PANEL));
    pen_tip(pen, rect_make(0, LIST_HEADER_H, w, h - LIST_HEADER_H), tip_text(TIP_LIST_ROWS));

    Row *rows;
    int n;
    if (!eventlist_build_filtered(&app->song, l->hidden, &rows, &n)) return;
    int visible = visible_rows(h);
    l->selected = n ? imax(0, imin(l->selected, n - 1)) : 0;
    if (!l->scrolled) {                                       /* the selection stays in view, unless the wheel has taken the list elsewhere */
        if (l->selected < l->first) l->first = l->selected;
        if (l->selected >= l->first + visible) l->first = l->selected - visible + 1;
    }
    l->first = imax(0, imin(l->first, imax(0, n - visible)));

    pen_fill(pen, 0, 0, w, LIST_HEADER_H - 2, FACE);
    int x = 4;
    for (int c = 0; c < NCOLUMNS; c++) { pen_text(pen, x, 5, COLUMNS[c].heading, BLACK, 1); x += COLUMNS[c].width; }
    pen_hline(pen, 0, LIST_HEADER_H - 2, w, BLACK);

    for (int off = 0; off < visible; off++) {
        int index = l->first + off;
        if (index >= n) break;
        char cells[DESCRIBE_COLUMNS][DESCRIBE_WIDTH];
        eventlist_describe(&app->song, &rows[index], cells);
        int y = LIST_HEADER_H + off * LIST_ROW_H, chosen = index == l->selected;
        if (chosen) pen_fill(pen, 0, y - 1, w, LIST_ROW_H, BLACK);
        uint32_t ink = chosen ? WHITE : BLACK;
        x = 4;
        for (int c = 0; c < NCOLUMNS; c++) {
            char typed[16];
            const char *text = cells[c];
            if (chosen && c == l->column && l->editing) {
                snprintf(typed, sizeof typed, "%s_", l->buffer);
                text = typed;
            }
            pen_text(pen, x, y + 2, text, ink, 1);
            x += COLUMNS[c].width;
        }
    }
    if (n) {
        Pen *pp = pen;
        chrome_vscrollbar(pp->fb, rect_make(pp->ox + w - 15, pp->oy + LIST_HEADER_H, 14, h - LIST_HEADER_H - GROW_SIZE),
                          chrome_scroll_fraction(l->first, n, visible), (double)visible / n);
    }
    free(rows);
}

static int mouse_down(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    ListEdit *l = p->data;
    if (y < LIST_HEADER_H) {                                  /* the KIND heading: choose which kinds of row to show */
        int cursor = 4;
        for (int c = 0; c < NCOLUMNS; c++) {
            if (c == 2 && x >= cursor && x < cursor + COLUMNS[c].width) { show_menu(app, p, x, y); return 1; }
            cursor += COLUMNS[c].width;
        }
        return 0;
    }
    l->scrolled = 0;
    Row *rows;
    int n;
    if (!eventlist_build_filtered(&app->song, l->hidden, &rows, &n)) return 0;
    free(rows);
    int index = l->first + (y - LIST_HEADER_H) / LIST_ROW_H;
    if (index >= n) return 0;
    l->selected = index;
    l->editing = 0;
    int cursor = 4;
    for (int c = 0; c < NCOLUMNS; c++) {
        if (x >= cursor && x < cursor + COLUMNS[c].width) { l->column = c; break; }
        cursor += COLUMNS[c].width;
    }
    return 1;
}

/* After an edit that can move a row in the time order, keep the selection on the
 * same note or event rather than on whatever now sits at that position. */
static void follow(App *app, ListEdit *l, const Row *row) {
    Row *rows;
    int n;
    if (!eventlist_build_filtered(&app->song, l->hidden, &rows, &n)) return;
    for (int i = 0; i < n; i++)
        if (rows[i].track == row->track && rows[i].part == row->part &&
            rows[i].kind == row->kind && rows[i].index == row->index) { l->selected = i; break; }
    free(rows);
}

static void commit(App *app, ListEdit *l, const Row *row) {
    int field = COLUMNS[l->column].field;
    l->editing = 0;
    if (field == FIELD_NONE || !l->buffer[0]) return;
    int value = atoi(l->buffer);
    if (!app_push_undo(app)) return;
    if (!eventlist_apply_value(&app->song, row, field, value)) app_drop_undo(app);
}

static int key_down(Panel *p, void *vapp, int key, int mods) {
    App *app = vapp;
    ListEdit *l = p->data;
    if (mods & MOD_CMD) return 0;
    l->scrolled = 0;
    Row *rows;
    int n;
    if (!eventlist_build_filtered(&app->song, l->hidden, &rows, &n)) return 0;
    if (!l->editing && (key == SDLK_f || key == SDLK_n)) {             /* F: which kinds to show; N: a new event */
        free(rows);
        Rect c = chrome_content(p->rect);
        if (key == SDLK_f) show_menu(app, p, 120, LIST_HEADER_H);
        else insert_menu(app, p, 120, imin(c.h - 90, LIST_HEADER_H));
        return 1;
    }
    if (n == 0) { free(rows); return 0; }
    l->selected = imax(0, imin(l->selected, n - 1));
    Row row = rows[l->selected];
    free(rows);
    int visible = visible_rows(chrome_content(p->rect).h);
    int digit = (key >= SDLK_0 && key <= SDLK_9) ? key - SDLK_0
              : (key >= SDLK_KP_1 && key <= SDLK_KP_9) ? key - SDLK_KP_1 + 1
              : key == SDLK_KP_0 ? 0 : -1;

    if (l->editing) {                                    /* typing a value: everything is ours */
        size_t len = strlen(l->buffer);
        if (key == SDLK_ESCAPE) l->editing = 0;
        else if (key == SDLK_BACKSPACE) { if (len) l->buffer[len - 1] = 0; }
        else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) commit(app, l, &row);
        else if (digit >= 0 && len + 1 < sizeof l->buffer) { l->buffer[len] = (char)('0' + digit); l->buffer[len + 1] = 0; }
        return 1;
    }

    switch (key) {
    case SDLK_UP: l->selected = imax(0, l->selected - 1); return 1;
    case SDLK_DOWN: l->selected = imin(n - 1, l->selected + 1); return 1;
    case SDLK_PAGEUP: l->selected = imax(0, l->selected - visible); return 1;
    case SDLK_PAGEDOWN: l->selected = imin(n - 1, l->selected + visible); return 1;
    case SDLK_LEFT: l->column = (l->column + NCOLUMNS - 1) % NCOLUMNS; return 1;
    case SDLK_RIGHT: l->column = (l->column + 1) % NCOLUMNS; return 1;
    case SDLK_DELETE:
    case SDLK_BACKSPACE:
        if (app_push_undo(app) && !eventlist_delete(&app->song, &row)) app_drop_undo(app);
        return 1;
    case SDLK_MINUS: case SDLK_KP_MINUS:
        if (app_push_undo(app) && !eventlist_nudge(&app->song, &row, -app_snap_ticks(app))) app_drop_undo(app);
        follow(app, l, &row);
        return 1;
    case SDLK_EQUALS: case SDLK_PLUS: case SDLK_KP_PLUS:
        if (app_push_undo(app) && !eventlist_nudge(&app->song, &row, app_snap_ticks(app))) app_drop_undo(app);
        follow(app, l, &row);
        return 1;
    default:
        if (digit >= 0 && COLUMNS[l->column].field != FIELD_NONE) {
            l->editing = 1;
            l->buffer[0] = (char)('0' + digit);
            l->buffer[1] = 0;
            return 1;
        }
        return 0;
    }
}

static void wheel(Panel *p, void *vapp, int x, int y, int dx, int dy) {
    (void)x; (void)y; (void)dx;
    App *app = vapp;
    ListEdit *l = p->data;
    Row *rows;
    int n;
    if (!eventlist_build_filtered(&app->song, l->hidden, &rows, &n)) return;
    free(rows);
    Rect c = chrome_content(p->rect);
    int visible = visible_rows(c.h);
    l->first = imax(0, imin(l->first - dy * 3, imax(0, n - visible)));      /* three rows a notch */
    l->scrolled = 1;
}

static void song_replaced(Panel *p) {
    ListEdit *l = p->data;
    l->editing = 0;                  /* the row being typed into may no longer exist */
}

Panel *listedit_new(Rect rect) {
    Panel *p = panel_new(PANEL_LIST, "List Edit", rect, 1);
    ListEdit *l = calloc(1, sizeof *l);
    if (!p || !l) { free(l); free(p); return NULL; }
    p->resizable = 1;
    p->min_w = 440;
    p->min_h = 180;
    p->data = l;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->key_down = key_down;
    p->wheel = wheel;
    p->song_replaced = song_replaced;
    return p;
}
