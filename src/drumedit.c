/* Drum Edit: one row per sound, one column per step. The same part Key Edit shows,
 * transposed: pitches down the side, time across, and a cell per step. Click a
 * cell to put a hit there, click again to take it away. */
#include <SDL_keycode.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "core/bars.h"
#include "core/drummap.h"
#include "core/drums.h"
#include "core/scheduler.h"          /* clock_now, for double-click timing */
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

static int is_drum_track(const Song *song, int track) { return track >= 0 && track < song->ntracks && song->tracks[track].drum; }

int drumedit_rows(const Song *song, int track, const Part *p, int out[128]) {
    char used[128] = {0}, placed[128] = {0};
    int n = 0, mapped = is_drum_track(song, track) && song->drum_map.n > 0;
    if (mapped)
        for (int i = 0; i < song->drum_map.n; i++) { out[n++] = song->drum_map.sound[i].in; placed[song->drum_map.sound[i].in] = 1; }
    for (int i = 0; i < p->nnotes; i++) used[p->notes[i].pitch & 127] = 1;
    if (!mapped) for (int i = 0; i < DRUMS_COUNT; i++) used[DRUMS_FIRST + i] = 1;
    for (int pitch = 0; pitch < 128; pitch++) if (used[pitch] && !placed[pitch]) out[n++] = pitch;
    return n;
}

const char *drumedit_sound_name(const Song *song, int track, int pitch, char *buf, int size) {
    if (is_drum_track(song, track)) {
        int i = drum_map_find(&song->drum_map, pitch);
        if (i >= 0 && song->drum_map.sound[i].name[0]) return song->drum_map.sound[i].name;
    }
    return drums_name_for(pitch, buf, size);
}

int drumedit_selected_pitch(const App *app, const Panel *p) {
    if (!p || p->kind != PANEL_DRUM) return -1;
    const DrumEdit *d = p->data;
    const Part *part = part_of((App *)app, d);
    if (!part) return -1;
    int rows[128], n = drumedit_rows(&app->song, d->track, part, rows);
    return d->sel_row >= 0 && d->sel_row < n ? rows[d->sel_row] : -1;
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

static int find_hit(const Part *part, int pitch, int tick) {
    for (int i = 0; i < part->nnotes; i++)
        if (part->notes[i].pitch == pitch && part->notes[i].tick == tick) return i;
    return -1;
}

/* -- the selection of hits ------------------------------------------------------------------------------------------------ */

#define DRAG_SLOP 4

static int is_sel(const DrumEdit *d, int i) { return i >= 0 && i < d->csel && d->sel[i]; }
static void clear_sel(DrumEdit *d) { if (d->sel) memset(d->sel, 0, (size_t)d->csel); }
static void set_sel(DrumEdit *d, int i, int on) {
    if (on && i >= d->csel) {
        unsigned char *grown = realloc(d->sel, (size_t)i + 1);
        if (!grown) return;
        memset(grown + d->csel, 0, (size_t)i + 1 - (size_t)d->csel);
        d->sel = grown;
        d->csel = i + 1;
    }
    if (i < d->csel) d->sel[i] = on != 0;
}
static int count_sel(const DrumEdit *d, const Part *part) {
    int n = 0;
    for (int i = 0; i < part->nnotes; i++) n += is_sel(d, i);
    return n;
}

void drumedit_select_all(App *app, Panel *p) {
    DrumEdit *d = p->data;
    Part *part = part_of(app, d);
    if (!part) return;
    clear_sel(d);
    for (int i = 0; i < part->nnotes; i++) set_sel(d, i, 1);
}

static void song_replaced(Panel *p) {                                  /* undo or redo: the note indices mean nothing now */
    DrumEdit *d = p->data;
    clear_sel(d);
    d->band = 0;
}

static void destroy(Panel *p) {
    DrumEdit *d = p->data;
    if (!d) return;
    free(d->sel);
    free(d->base);
    free(d);
    p->data = NULL;
}

/* The hits whose cells the band touches (plus what a Shift band began with) are the selection. */
static void band_select(App *app, Panel *p, DrumEdit *d, Part *part) {
    Rect content = chrome_content(p->rect);
    int rows[128], nrows = drumedit_rows(&app->song, d->track, part, rows), visible = visible_rows(content.h);
    Rect band = rect_make(imin(d->press_x, d->cur_x), imin(d->press_y, d->cur_y), abs(d->cur_x - d->press_x) + 1, abs(d->cur_y - d->press_y) + 1);
    clear_sel(d);
    for (int i = 0; i < part->nnotes; i++) {
        if (i < d->cbase && d->base && d->base[i]) { set_sel(d, i, 1); continue; }
        int row = -1;
        for (int r = 0; r < nrows; r++) if (rows[r] == part->notes[i].pitch) { row = r; break; }
        if (row < 0 || row < d->first_row || row >= d->first_row + visible) continue;
        Rect cell = drumedit_cell(d, part, content.w, row, part->notes[i].tick / d->step_ticks);
        Rect hit = rect_clip(cell, band);
        if (hit.w > 0 && hit.h > 0) set_sel(d, i, 1);
    }
}

/* The song position at x in the column heads, to a column. */
static void scrub_to(App *app, const DrumEdit *d, const Part *part, int x, const Panel *p) {
    Rect content = chrome_content(p->rect);
    int steps = steps_of(d, part), sw = step_width(d, part, content.w);
    int step = (x - DRUM_LABEL_W) / sw;
    if (x < DRUM_LABEL_W) step = 0;
    step = imax(0, imin(step, steps - 1));
    app_seek(app, (double)(part->start + step * d->step_ticks));
}

static void brush_paint(const Panel *p, App *app, DrumEdit *d, int x, int y);
static void erase_stroke(const Panel *p, App *app, DrumEdit *d, int x, int y);

static void mouse_move(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    DrumEdit *d = p->data;
    Part *part = part_of(app, d);
    if (part && d->scrub) { scrub_to(app, d, part, x, p); return; }
    if (part && d->band == 3) { brush_paint(p, app, d, x, y); return; }
    if (part && d->band == 4) { erase_stroke(p, app, d, x, y); return; }
    if (!part || !d->band) return;
    d->cur_x = x;
    d->cur_y = y;
    if (d->band == 1) {
        if (abs(x - d->press_x) < DRAG_SLOP && abs(y - d->press_y) < DRAG_SLOP) return;
        d->band = 2;                                                    /* it was a drag, not a click */
        free(d->base);
        d->base = NULL;
        d->cbase = 0;
        if ((app->mods & MOD_SHIFT) && d->csel > 0) {                   /* a Shift band keeps what was selected */
            d->base = malloc((size_t)d->csel);
            if (d->base) { memcpy(d->base, d->sel, (size_t)d->csel); d->cbase = d->csel; }
        }
    }
    band_select(app, p, d, part);
}

static int valid(const Panel *p, const void *vapp) { return part_of((App *)vapp, p->data) != NULL; }

/* The columns follow the Snap value, kept between an eighth of a beat and two beats so the
 * grid stays usable: a 64th would make a bar 64 columns wide. */
static void follow_snap(const App *app, DrumEdit *d) {
    int ppqn = app->song.ppqn, step = app_snap_ticks(app);
    int lo = ppqn / 8 > 0 ? ppqn / 8 : 1, hi = ppqn * 2;
    d->step_ticks = step < lo ? lo : step > hi ? hi : step;
}

/* The info line: the sound at the cursor, where in the song, and the velocity of the hit there. With no hit the
 * velocity is the one a new hit will get; either way a click on it asks for a number. */
static void draw_info(App *app, DrumEdit *d, const Part *part, Pen *pen, int w, const int *rows, int nrows) {
    pen_fill(pen, 0, 0, w, DRUM_INFO_H, FACE);
    pen_hline(pen, 0, DRUM_INFO_H - 1, w, BLACK);
    d->vel_field = rect_make(0, 0, 0, 0);
    {                                                                   /* the Brush button, at the right end */
        int on = d->brush || d->tool == TOOL_BRUSH || d->tool == TOOL_PENCIL;       /* (the Pencil paints hits too: a drum hit is a cell, so its length is the step's) */
        int bw = text_width_small("Brush") + 10;
        d->brush_box = rect_make(w - bw - 6, 2, bw, DRUM_INFO_H - 5);
        pen_fillr(pen, d->brush_box, on ? BLACK : WHITE);
        pen_frame(pen, d->brush_box, BLACK);
        pen_text_small(pen, d->brush_box.x + 5, d->brush_box.y + (d->brush_box.h - 7) / 2, "Brush", on ? WHITE : BLACK);
        pen_tip(pen, d->brush_box, tip_text(TIP_DRUM_BRUSH));
    }
    if (d->sel_row < 0 || d->sel_row >= nrows) return;
    int pitch = rows[d->sel_row], tick = d->sel_step * d->step_ticks;
    int hit = find_hit(part, pitch, tick), at = part->start + tick;
    char buf[16], line[96], pos[24];
    song_pos_text(&app->song, at, pos, sizeof pos);
    snprintf(line, sizeof line, "%d  %s    Pos %s", pitch, drumedit_sound_name(&app->song, d->track, pitch, buf, sizeof buf), pos);
    pen_text(pen, 6, 4, line, BLACK, 1);
    char value[24];
    snprintf(value, sizeof value, "%s %d", hit >= 0 ? "Vel" : "New Vel", hit >= 0 ? part->notes[hit].velocity : app->new_velocity);
    int x = 6 + text_width(line, 1) + 18;
    d->vel_field = rect_make(x - 3, 1, text_width(value, 1) + 6, DRUM_INFO_H - 3);
    pen_tip(pen, d->vel_field, tip_text(hit >= 0 ? TIP_DRUM_VELOCITY : TIP_DRUM_NEWVEL));
    pen_text(pen, x, 4, value, BLACK, 1);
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
    int nrows = drumedit_rows(&app->song, d->track, part, rows);
    int visible = visible_rows(h);
    if (d->sel_row >= nrows) d->sel_row = nrows - 1;
    if (d->sel_row < d->first_row) d->first_row = d->sel_row;
    if (d->sel_row >= d->first_row + visible) d->first_row = d->sel_row - visible + 1;
    d->first_row = imax(0, imin(d->first_row, imax(0, nrows - visible)));

    pen_fill(pen, 0, DRUM_INFO_H, w, DRUM_HEADER_H - DRUM_INFO_H, FACE);
    pen_text(pen, 6, DRUM_INFO_H + 4, "SOUND", BLACK, 1);
    pen_hline(pen, 0, DRUM_HEADER_H - 1, w, BLACK);
    for (int step = 0; step < steps; step++) {                   /* a bar number where a bar of the song starts (and at the start) */
        int lo = part->start + step * d->step_ticks, bar_start = song_bar_floor(&app->song, lo + d->step_ticks - 1);
        if (step > 0 && bar_start < lo) continue;
        BarPos bp;
        song_bar_at(&app->song, step == 0 ? lo : bar_start, &bp);
        char n[8];
        snprintf(n, sizeof n, "%d", bp.bar + 1);
        pen_text_small(pen, DRUM_LABEL_W + step * sw + 2, DRUM_INFO_H + 5, n, BLACK);
    }
    draw_info(app, d, part, pen, w, rows, nrows);
    pen_vline(pen, DRUM_LABEL_W, DRUM_INFO_H, h - DRUM_INFO_H, BLACK);           /* below the info line, not through its text */

    for (int pos = 0; pos < visible; pos++) {
        int y = DRUM_HEADER_H + pos * DRUM_ROW_H;
        pen_hline(pen, 0, y + DRUM_ROW_H - 1, w, BLACK);
        int index = d->first_row + pos;
        if (index >= nrows) continue;
        if (d->held_row == index + 1 && app->preview_on) pen_fill(pen, 0, y, DRUM_LABEL_W, DRUM_ROW_H - 1, FACE);      /* the sound being held: grey, its name still readable */
        char buf[16], label[48];
        snprintf(label, sizeof label, "%d  %s", rows[index], drumedit_sound_name(&app->song, d->track, rows[index], buf, sizeof buf));
        pen_text(pen, 6, y + 4, label, BLACK, 1);
        int si = is_drum_track(&app->song, d->track) ? drum_map_find(&app->song.drum_map, rows[index]) : -1;
        if (si >= 0) {                                                /* where the sound is sent, when that is not where it was recorded */
            const DrumSound *snd = &app->song.drum_map.sound[si];
            if (snd->out != snd->in || snd->channel >= 0) {
                char out[16];
                if (snd->channel >= 0) snprintf(out, sizeof out, ">%d ch%d", snd->out, snd->channel + 1);
                else snprintf(out, sizeof out, ">%d", snd->out);
                pen_text_small(pen, DRUM_LABEL_W - 4 - text_width_small(out), y + 6, out, BLACK);
            }
        }
    }

    for (int step = 0; step <= steps; step++) {                 /* every step, heavier where a beat of the song starts in it */
        int x = DRUM_LABEL_W + step * sw;
        if (x >= w) break;
        int lo = part->start + step * d->step_ticks;
        BarPos bp;
        song_bar_at(&app->song, lo + d->step_ticks - 1, &bp);
        int beat_start = bp.bar_start + bp.beat * bp.beat_ticks;
        if (step == 0 || bp.bar_start >= lo) {                            /* a bar: black, and two pixels wide */
            pen_vline(pen, x, DRUM_HEADER_H, h - DRUM_HEADER_H, BLACK);
            if (step > 0) pen_vline(pen, x + 1, DRUM_HEADER_H, h - DRUM_HEADER_H, BLACK);
        } else if (beat_start >= lo) {                                    /* a beat: black, one pixel */
            pen_vline(pen, x, DRUM_HEADER_H, h - DRUM_HEADER_H, BLACK);
        } else {                                                          /* a step inside a beat: grey, so that it is there but does not shout */
            pen_vline(pen, x, DRUM_HEADER_H, h - DRUM_HEADER_H, FACE);
        }
    }

    for (int i = 0; i < part->nnotes; i++) {
        int row = -1;
        for (int r = 0; r < nrows; r++) if (rows[r] == part->notes[i].pitch) { row = r; break; }
        if (row < 0 || row < d->first_row || row >= d->first_row + visible) continue;
        Rect cell = drumedit_cell(d, part, w, row, part->notes[i].tick / d->step_ticks);
        if (rect_right(cell) < DRUM_LABEL_W || cell.y > h) continue;
        Rect hit = rect_inflate(cell, -3, -3);                          /* the harder the hit, the taller the block */
        int tall = 2 + part->notes[i].velocity * (hit.h - 2) / 127;
        Rect block = rect_make(hit.x, rect_bottom(hit) - tall, hit.w, tall);
        if (is_sel(d, i)) {                                             /* selected: grey in a black outline, as the notes of Key Edit are */
            pen_fillr(pen, block, FACE);
            pen_frame(pen, block, BLACK);
            pen_frame(pen, rect_inflate(cell, -1, -1), BLACK);
        } else pen_fillr(pen, block, BLACK);
    }

    if (d->sel_row >= d->first_row && d->sel_row < d->first_row + visible && d->sel_step < steps) {
        Rect cell = rect_inflate(drumedit_cell(d, part, w, d->sel_row, d->sel_step), -1, -1);
        pen_frame(pen, cell, BLACK);
        pen_frame(pen, rect_inflate(cell, -1, -1), BLACK);
    }

    if (d->band == 2) {                                                 /* the rubber band */
        Rect band = rect_make(imin(d->press_x, d->cur_x), imin(d->press_y, d->cur_y), abs(d->cur_x - d->press_x) + 1, abs(d->cur_y - d->press_y) + 1);
        pen_frame(pen, band, BLACK);
    }

    int current = ((int)app->player.playhead - part->start) / d->step_ticks;       /* (the part's own time) */
    if ((int)app->player.playhead >= part->start && current < steps) {
        int x = DRUM_LABEL_W + current * sw;
        for (int y = DRUM_HEADER_H; y < h; y += 2) { pen_pixel(pen, x, y, BLACK); pen_pixel(pen, x + 1, y, BLACK); }
    }
}

/* The brush at panel-local (x, y): a hit in the cell under it, and in every step between it and the last one painted (a quick drag leaves no gaps), in the sound row under the pointer, unless the hit is there already. */
static void brush_paint(const Panel *p, App *app, DrumEdit *d, int x, int y) {
    Part *part = part_of(app, d);
    if (!part) return;
    Rect content = chrome_content(p->rect);
    int steps = steps_of(d, part), sw = step_width(d, part, content.w);
    int rows[128], nrows = drumedit_rows(&app->song, d->track, part, rows);
    if (nrows <= 0 || steps <= 0 || sw <= 0) return;
    int step = x < DRUM_LABEL_W ? 0 : (x - DRUM_LABEL_W) / sw, row = y < DRUM_HEADER_H ? d->first_row : d->first_row + (y - DRUM_HEADER_H) / DRUM_ROW_H;
    step = imax(0, imin(step, steps - 1));
    row = imax(0, imin(row, nrows - 1));
    int from = d->brush_row < 0 ? step : d->brush_step, dir = step >= from ? 1 : -1;
    for (int s = from;; s += dir) {
        int tick = s * d->step_ticks;
        if (find_hit(part, rows[row], tick) < 0 && editing_insert_note(part, tick, rows[row], d->step_ticks, app->new_velocity, channel_of(part)) >= 0) d->brush_count++;
        if (s == step) break;
    }
    d->brush_row = row;
    d->brush_step = step;
    d->sel_row = row;
    d->sel_step = step;
}

/* The Eraser held down: every hit in the cells the pointer passes (a few pixels apart, so a quick stroke misses none) is deleted; the stroke is one undo step (d->cur_x, cur_y: where it was last). */
static void erase_stroke(const Panel *p, App *app, DrumEdit *d, int x, int y) {
    Part *part = part_of(app, d);
    if (!part) return;
    Rect content = chrome_content(p->rect);
    int steps = steps_of(d, part), sw = step_width(d, part, content.w);
    int rows[128], nrows = drumedit_rows(&app->song, d->track, part, rows);
    if (nrows <= 0 || steps <= 0 || sw <= 0) return;
    int n = imax(abs(x - d->cur_x), abs(y - d->cur_y)) / 3 + 1;
    for (int k = 1; k <= n; k++) {
        int px = d->cur_x + (x - d->cur_x) * k / n, py = d->cur_y + (y - d->cur_y) * k / n;
        if (px < DRUM_LABEL_W || py < DRUM_HEADER_H) continue;
        int step = (px - DRUM_LABEL_W) / sw, row = d->first_row + (py - DRUM_HEADER_H) / DRUM_ROW_H;
        if (step >= steps || row >= nrows) continue;
        int hit = find_hit(part, rows[row], step * d->step_ticks);
        if (hit >= 0) { clear_sel(d); editing_remove_note(part, hit); d->brush_count++; }
    }
    d->cur_x = x;
    d->cur_y = y;
}

static void toggle(App *app, DrumEdit *d) {
    Part *part = part_of(app, d);
    if (!part) return;
    int rows[128];
    int nrows = drumedit_rows(&app->song, d->track, part, rows);
    if (d->sel_row < 0 || d->sel_row >= nrows) return;
    int pitch = rows[d->sel_row], tick = d->sel_step * d->step_ticks;
    int existing = find_hit(part, pitch, tick);

    if (!app_push_undo(app)) return;
    clear_sel(d);                                                           /* (indices move when a hit goes) */
    if (existing >= 0) editing_remove_note(part, existing);
    else if (editing_insert_note(part, tick, pitch, d->step_ticks, app->new_velocity, channel_of(part)) < 0) app_drop_undo(app);
}

/* The pointer's shape over Drum Edit: the tool's over the grid. */
int drumedit_cursor(const Panel *p, const App *app, int x, int y) {
    (void)app;
    const DrumEdit *d = p->data;
    int tool = d->tool;
    if (d->band == 4) return ARR_CURSOR_ERASER;
    if (d->band == 3) return d->tool == TOOL_PENCIL ? ARR_CURSOR_PENCIL : ARR_CURSOR_BRUSH;
    Rect c = chrome_content(p->rect);
    int lx = x - c.x, ly = y - c.y;
    if (lx < DRUM_LABEL_W || ly < DRUM_HEADER_H) return ARR_CURSOR_ARROW;
    if (tool == TOOL_ERASER) return ARR_CURSOR_ERASER;
    if (tool == TOOL_PENCIL) return ARR_CURSOR_PENCIL;
    if (tool == TOOL_BRUSH || d->brush) return ARR_CURSOR_BRUSH;
    return ARR_CURSOR_ARROW;
}

static void mouse_up(Panel *p, void *vapp, int x, int y) {
    (void)x; (void)y;
    DrumEdit *dd = p->data;
    if ((dd->band == 3 || dd->band == 4) && dd->brush_count == 0) app_drop_undo(vapp);    /* a brush or Eraser stroke that did nothing is no edit */
    dd->band = 0;
    dd->scrub = 0;
    free(dd->base);
    dd->base = NULL;
    dd->cbase = 0;
    dd->held_row = 0;
    app_preview_stop(vapp);
}

static int mouse_down(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    DrumEdit *d = p->data;
    follow_snap(app, d);
    Part *part = part_of(app, d);
    if (!part) return 0;
    if (y < DRUM_INFO_H && d->brush_box.w > 0 && rect_contains(d->brush_box, x, y)) { d->brush = !d->brush; return 1; }
    if (y < DRUM_INFO_H) {                                  /* the velocity in the info line is typed into a box */
        if (rect_contains(d->vel_field, x, y) && d->vel_field.w > 0) {
            int rows[128], n = drumedit_rows(&app->song, d->track, part, rows);
            if (d->sel_row >= 0 && d->sel_row < n)
                app_drum_velocity_prompt(app, d->track, d->part, rows[d->sel_row], d->sel_step * d->step_ticks);
        }
        return 1;
    }
    if (y < DRUM_HEADER_H) {                                /* the column heads: a press moves the song position there, and dragging goes on moving it */
        if (x < DRUM_LABEL_W) return 0;
        d->scrub = 1;
        scrub_to(app, d, part, x, p);
        return 1;
    }
    Rect content = chrome_content(p->rect);
    int steps = steps_of(d, part), sw = step_width(d, part, content.w);
    int rows[128];
    int nrows = drumedit_rows(&app->song, d->track, part, rows);
    if (x < DRUM_LABEL_W) {                                 /* a sound's name: select it; twice, to edit the sound */
        int row = d->first_row + (y - DRUM_HEADER_H) / DRUM_ROW_H;
        if (row >= nrows) return 0;
        d->sel_row = row;
        app_preview_note(app, d->track, d->part, rows[row]);        /* hear the sound while the name is held */
        d->held_row = row + 1;
        double now = clock_now();
        if (d->last_label_row == row + 1 && now - d->last_label_time < 0.4) {
            d->last_label_row = 0;
            app_drum_sound_prompt(app, d->track, rows[row]);
        } else {
            d->last_label_row = row + 1;                    /* +1: zero-initialised state must not mean "row 0" */
            d->last_label_time = now;
        }
        return 1;
    }
    int step = (x - DRUM_LABEL_W) / sw, row = d->first_row + (y - DRUM_HEADER_H) / DRUM_ROW_H;
    if (step >= steps || row >= nrows) return 0;
    if (d->tool == TOOL_ERASER) {                 /* the Tools palette's Eraser: a stroke deletes the hit in each cell it crosses, as one undo step */
        if (!app_push_undo(app)) return 1;
        clear_sel(d);
        d->band = 4;
        d->brush_count = 0;
        d->cur_x = x;
        d->cur_y = y;
        erase_stroke(p, app, d, x, y);
        return 1;
    }
    if (d->brush || d->tool == TOOL_BRUSH || d->tool == TOOL_PENCIL) {   /* the brush (or the palette's Brush or Pencil): a stroke paints a hit in each cell it crosses, as one undo step */
        if (!app_push_undo(app)) return 1;
        clear_sel(d);
        d->band = 3;
        d->brush_row = -1;
        d->brush_count = 0;
        brush_paint(p, app, d, x, y);
        return 1;
    }
    d->sel_row = row;
    d->sel_step = step;
    int under = find_hit(part, rows[row], step * d->step_ticks);            /* a click on a hit selects it (Shift: adds or takes it out) */
    if (app->mods & MOD_SHIFT) { if (under >= 0) set_sel(d, under, !is_sel(d, under)); }
    else { clear_sel(d); if (under >= 0) set_sel(d, under, 1); }
    d->band = 1;                                                            /* and from here a drag is a rubber band */
    d->press_x = d->cur_x = x;
    d->press_y = d->cur_y = y;
    /* A click moves the cursor to the cell; a double-click on it adds or removes the hit, as in Key Edit. */
    double now = clock_now();
    if (d->last_cell_row == row + 1 && d->last_cell_step == step && now - d->last_cell_time < 0.4) {
        d->last_cell_row = 0;
        toggle(app, d);
    } else {
        d->last_cell_row = row + 1;                         /* +1: zero-initialised state must not mean "row 0" */
        d->last_cell_step = step;
        d->last_cell_time = now;
    }
    return 1;
}

static int key_down(Panel *p, void *vapp, int key, int mods) {
    App *app = vapp;
    DrumEdit *d = p->data;
    follow_snap(app, d);
    Part *part = part_of(app, d);
    if (!part || (mods & MOD_CMD)) return 0;
    int rows[128];
    int nrows = drumedit_rows(&app->song, d->track, part, rows), steps = steps_of(d, part);

    if ((key == SDLK_DELETE || key == SDLK_BACKSPACE) && count_sel(d, part) > 0) {          /* the selected hits go, in one step */
        if (app_push_undo(app)) {
            part = part_of(app, d);
            for (int i = part->nnotes - 1; i >= 0; i--) if (is_sel(d, i)) editing_remove_note(part, i);
            clear_sel(d);
        }
        return 1;
    }
    if (key == SDLK_b) { d->brush = !d->brush; return 1; }                          /* B: the brush on or off */
    if (key == SDLK_ESCAPE && count_sel(d, part) > 0) { clear_sel(d); return 1; }
    switch (key) {
    case SDLK_UP: d->sel_row = imax(0, d->sel_row - 1); return 1;
    case SDLK_DOWN: d->sel_row = imin(nrows - 1, d->sel_row + 1); return 1;
    case SDLK_LEFT: d->sel_step = imax(0, d->sel_step - 1); return 1;
    case SDLK_RIGHT: d->sel_step = imin(steps - 1, d->sel_step + 1); return 1;
    case SDLK_RETURN: case SDLK_KP_ENTER: toggle(app, d); return 1;                /* (Space is left to the transport, as in Key Edit) */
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
    p->mouse_up = mouse_up;
    p->mouse_move = mouse_move;
    p->key_down = key_down;
    p->valid = valid;
    p->song_replaced = song_replaced;
    p->destroy = destroy;
    return p;
}
