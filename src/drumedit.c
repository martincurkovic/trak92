/* Drum Edit: one row per sound, one column per step. The same part Key Edit shows,
 * transposed: pitches down the side, time across, and a cell per step. Click a
 * cell to put a hit there, click again to take it away. */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "core/drums.h"
#include "core/editing.h"
#include "editors.h"
#include "tip_text.h"

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

static Part *part_of(App *app, const DrumEdit *d) {
    if (d->track < 0 || d->track >= app->song.ntracks) return NULL;
    Track *t = &app->song.tracks[d->track];
    if (d->part < 0 || d->part >= t->nparts) return NULL;
    return &t->parts[d->part];
}

int drumedit_rows(const Part *p, int out[128]) {
    char used[128] = {0};
    for (int i = 0; i < p->nnotes; i++) used[p->notes[i].pitch & 127] = 1;
    for (int i = 0; i < DRUMS_COUNT; i++) used[DRUMS_FIRST + i] = 1;
    int n = 0;
    for (int pitch = 0; pitch < 128; pitch++) if (used[pitch]) out[n++] = pitch;
    return n;
}

static int channel_of(const Part *p) { return p->nnotes ? p->notes[0].channel : 9; }

static int steps_of(const DrumEdit *d, const Part *p) {
    return imax(1, (part_pattern_len(p) + d->step_ticks - 1) / d->step_ticks);
}

static int step_width(const DrumEdit *d, const Part *p, int content_w) {
    int grid = imax(1, content_w - DRUM_LABEL_W - 14);
    return imax(6, imin(22, grid / steps_of(d, p)));
}

static int visible_rows(int content_h) { return imax(1, (content_h - DRUM_HEADER_H) / DRUM_ROW_H); }

Rect drumedit_cell(const DrumEdit *d, const Part *p, int content_w, int row, int step) {
    int sw = step_width(d, p, content_w);
    return rect_make(DRUM_LABEL_W + step * sw, DRUM_HEADER_H + (row - d->first_row) * DRUM_ROW_H, sw, DRUM_ROW_H);
}

static int valid(const Panel *p, const void *vapp) { return part_of((App *)vapp, p->data) != NULL; }

/* The columns follow the Snap value, kept between an eighth of a beat and two beats so the
 * grid stays usable: a 64th would make a bar 64 columns wide. */
static void follow_snap(const App *app, DrumEdit *d) {
    int ppqn = app->song.ppqn, step = app_snap_ticks(app);
    int lo = ppqn / 8 > 0 ? ppqn / 8 : 1, hi = ppqn * 2;
    d->step_ticks = step < lo ? lo : step > hi ? hi : step;
}

static void draw(Panel *p, void *vapp, Pen *pen, Rect content) {
    App *app = vapp;
    DrumEdit *d = p->data;
    follow_snap(app, d);
    Part *part = part_of(app, d);
    pen_fill(pen, 0, 0, content.w, content.h, WHITE);
    if (!part) return;
    int w = content.w, h = content.h;
    int steps = steps_of(d, part), sw = step_width(d, part, w);
    pen_tip(pen, rect_make(0, 0, w, h), tip_text(TIP_DRUM_PANEL));
    pen_tip(pen, rect_make(DRUM_LABEL_W, DRUM_HEADER_H, w - DRUM_LABEL_W, h - DRUM_HEADER_H),
            tip_text(TIP_DRUM_GRID));
    pen_tip(pen, rect_make(0, DRUM_HEADER_H, DRUM_LABEL_W, h - DRUM_HEADER_H), tip_text(TIP_DRUM_LABELS));

    int rows[128];
    int nrows = drumedit_rows(part, rows);
    int visible = visible_rows(h);
    if (d->sel_row >= nrows) d->sel_row = nrows - 1;
    if (d->sel_row < d->first_row) d->first_row = d->sel_row;
    if (d->sel_row >= d->first_row + visible) d->first_row = d->sel_row - visible + 1;
    d->first_row = imax(0, imin(d->first_row, imax(0, nrows - visible)));

    pen_fill(pen, 0, 0, w, DRUM_HEADER_H, FACE);
    pen_text(pen, 6, 5, "SOUND", BLACK, 1);
    pen_hline(pen, 0, DRUM_HEADER_H - 1, w, BLACK);
    for (int step = 0; step < steps; step += 16) {               /* bar numbers, one per sixteen steps */
        char n[8];
        snprintf(n, sizeof n, "%d", step / 16 + 1);
        pen_text_small(pen, DRUM_LABEL_W + step * sw + 2, 5, n, BLACK);
    }
    pen_vline(pen, DRUM_LABEL_W, 0, h, BLACK);

    for (int pos = 0; pos < visible; pos++) {
        int y = DRUM_HEADER_H + pos * DRUM_ROW_H;
        pen_hline(pen, 0, y + DRUM_ROW_H - 1, w, BLACK);
        int index = d->first_row + pos;
        if (index >= nrows) continue;
        char buf[16], label[40];
        snprintf(label, sizeof label, "%d  %s", rows[index], drums_name_for(rows[index], buf, sizeof buf));
        pen_text(pen, 6, y + 5, label, BLACK, 1);
    }

    for (int step = 0; step <= steps; step++) {                 /* every step, heavier every beat */
        int x = DRUM_LABEL_W + step * sw;
        if (x >= w) break;
        if (step % 4 == 0) pen_vline(pen, x, DRUM_HEADER_H, h - DRUM_HEADER_H, BLACK);
        else pen_vline(pen, x, DRUM_HEADER_H + 2, h - DRUM_HEADER_H - 4, BLACK);
    }

    for (int i = 0; i < part->nnotes; i++) {
        int row = -1;
        for (int r = 0; r < nrows; r++) if (rows[r] == part->notes[i].pitch) { row = r; break; }
        if (row < 0 || row < d->first_row || row >= d->first_row + visible) continue;
        Rect cell = drumedit_cell(d, part, w, row, part->notes[i].tick / d->step_ticks);
        if (rect_right(cell) < DRUM_LABEL_W || cell.y > h) continue;
        pen_fillr(pen, rect_inflate(cell, -3, -3), BLACK);
    }

    if (d->sel_row >= d->first_row && d->sel_row < d->first_row + visible && d->sel_step < steps) {
        Rect cell = rect_inflate(drumedit_cell(d, part, w, d->sel_row, d->sel_step), -1, -1);
        pen_frame(pen, cell, BLACK);
        pen_frame(pen, rect_inflate(cell, -1, -1), BLACK);
    }

    int current = (int)app->player.playhead / d->step_ticks;
    if (current < steps) {
        int x = DRUM_LABEL_W + current * sw;
        for (int y = DRUM_HEADER_H; y < h; y += 2) pen_pixel(pen, x, y, BLACK);
    }
}

static void toggle(App *app, DrumEdit *d) {
    Part *part = part_of(app, d);
    if (!part) return;
    int rows[128];
    int nrows = drumedit_rows(part, rows);
    if (d->sel_row < 0 || d->sel_row >= nrows) return;
    int pitch = rows[d->sel_row], tick = d->sel_step * d->step_ticks;
    int existing = -1;
    for (int i = 0; i < part->nnotes; i++)
        if (part->notes[i].pitch == pitch && part->notes[i].tick == tick) { existing = i; break; }

    if (!app_push_undo(app)) return;
    if (existing >= 0) editing_remove_note(part, existing);
    else if (editing_insert_note(part, tick, pitch, d->step_ticks, 100, channel_of(part)) < 0) app_drop_undo(app);
}

static int mouse_down(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    DrumEdit *d = p->data;
    follow_snap(app, d);
    Part *part = part_of(app, d);
    if (!part || x < DRUM_LABEL_W || y < DRUM_HEADER_H) return 0;
    Rect content = chrome_content(p->rect);
    int steps = steps_of(d, part), sw = step_width(d, part, content.w);
    int rows[128];
    int nrows = drumedit_rows(part, rows);
    int step = (x - DRUM_LABEL_W) / sw, row = d->first_row + (y - DRUM_HEADER_H) / DRUM_ROW_H;
    if (step >= steps || row >= nrows) return 0;
    d->sel_row = row;
    d->sel_step = step;
    toggle(app, d);
    return 1;
}

static int key_down(Panel *p, void *vapp, int key, int mods) {
    App *app = vapp;
    DrumEdit *d = p->data;
    follow_snap(app, d);
    Part *part = part_of(app, d);
    if (!part || (mods & MOD_CMD)) return 0;
    int rows[128];
    int nrows = drumedit_rows(part, rows), steps = steps_of(d, part);

    switch (key) {
    case SDLK_UP: d->sel_row = imax(0, d->sel_row - 1); return 1;
    case SDLK_DOWN: d->sel_row = imin(nrows - 1, d->sel_row + 1); return 1;
    case SDLK_LEFT: d->sel_step = imax(0, d->sel_step - 1); return 1;
    case SDLK_RIGHT: d->sel_step = imin(steps - 1, d->sel_step + 1); return 1;
    case SDLK_SPACE: case SDLK_RETURN: case SDLK_KP_ENTER: toggle(app, d); return 1;
    default: return 0;
    }
}

Panel *drumedit_new(Rect rect, int track, int part) {
    Panel *p = panel_new(PANEL_DRUM, "Drum Edit", rect, 1);
    DrumEdit *d = calloc(1, sizeof *d);
    if (!p || !d) { free(d); free(p); return NULL; }
    d->track = track; d->part = part; d->step_ticks = 120;
    p->resizable = 1;
    p->min_w = DRUM_LABEL_W + 120;
    p->min_h = 160;
    p->data = d;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->key_down = key_down;
    p->valid = valid;
    return p;
}
