/* Key Edit: the piano roll for one part. Notes are the unit of editing, which is why the model keeps
 * them apart from raw events.
 *
 * Click empty grid to draw a note (it is made when you let go, so a drag can be a rubber band instead).
 * Click a note to select it, Shift-click to add or remove one, drag a band to pick several. Drag a
 * note to move it (all the selected ones move together); drag either end to change its length.
 * Arrows transpose and nudge the selection, Delete removes it. The view scrolls both ways. */
#include <SDL_keycode.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "arrange.h"
#include "chrome.h"
#include "core/bars.h"
#include "core/editing.h"
#include "core/lanes.h"
#include "core/scheduler.h"          /* clock_now, for double-click timing */
#include "editors.h"
#include "tip_text.h"

#define ROW_SHADE 0xFFE6E6E6u   /* the tint of a black key's rows in the grid: light, so notes and the dotted grid still read */
#define DRAG_SLOP 4
#define NOTE_EDGE_PX 4          /* how close to either end of a note counts as its edge */
#define EDGE_PX 12              /* a drag this close to an edge of the view scrolls it */
#define EDGE_MAX_OVER 40        /* the pointer further out than this does not scroll any faster (as in Arrange) */
#define EDGE_STEP 2             /* pixels of scrolling a step, plus half of how far out the pointer is */

static int imax(int a, int b) { return a > b ? a : b; }
static int imin(int a, int b) { return a < b ? a : b; }

/* The zoom steps, as Arrange's: a few fixed sizes, so nothing is drawn at a fraction of a pixel. */
static const double TIME_ZOOMS[] = {0.02, 0.04, 0.08, 0.16, 0.32, 0.64};
#define NTIME_ZOOMS ((int)(sizeof TIME_ZOOMS / sizeof *TIME_ZOOMS))
static const int ROW_HEIGHTS[] = {8, 11, 16, 24, 32};
#define NROW_HEIGHTS ((int)(sizeof ROW_HEIGHTS / sizeof *ROW_HEIGHTS))

static double ppt(const KeyEdit *k) { return k->px_per_tick > 0 ? k->px_per_tick : KEY_PX_PER_TICK; }
static int row_h(const KeyEdit *k) { return k->row_h > 0 ? k->row_h : KEY_ROW_H; }

static Part *part_of(App *app, const KeyEdit *k) {
    if (k->track < 0 || k->track >= app->song.ntracks) return NULL;
    Track *t = &app->song.tracks[k->track];
    if (k->part < 0 || k->part >= t->nparts) return NULL;
    return &t->parts[k->part];
}

static void content_size(const Panel *p, int *w, int *h) {
    Rect c = chrome_content(p->rect);
    *w = c.w;
    *h = c.h;
}

/* The velocity lane's height: KEY_LANE_H until it is dragged (0 in a fresh panel means that), within what the window leaves. */
#define LANE_MIN_H 28
static int lane_h(const KeyEdit *k) { return k->lane_h > 0 ? k->lane_h : KEY_LANE_H; }
static int rows_in(const KeyEdit *k, int h) { return imax(1, (h - KEY_TOP - lane_h(k) - KEY_SCROLL) / row_h(k)); }
static int ticks_in(const KeyEdit *k, int w) { return imax(1, (int)((w - KEY_W - KEY_SCROLL) / ppt(k))); }

/* The velocity lane: bars under the grid, one per note, at the note's start. */
static Rect lane_rect(const KeyEdit *k, int w, int h) { return rect_make(KEY_W, h - KEY_SCROLL - lane_h(k), w - KEY_W - KEY_SCROLL, lane_h(k)); }
/* The strip along the lane's top edge that is dragged to resize it. */
static int on_lane_grip(const KeyEdit *k, int w, int h, int x, int y) {
    return x >= 0 && x < w - KEY_SCROLL && y >= h - KEY_SCROLL - lane_h(k) - 1 && y < h - KEY_SCROLL - lane_h(k) + 3;
}
static int bar_px(const KeyEdit *k, int velocity) { return velocity * (lane_h(k) - 8) / 127; }
static int velocity_at(const KeyEdit *k, int h, int y) {                       /* the velocity a click at y stands for */
    int bottom = h - KEY_SCROLL - 2;
    int v = (int)lround((double)(bottom - y) * 127 / (lane_h(k) - 8));
    return v < 1 ? 1 : v > 127 ? 127 : v;
}

/* The other lanes: controller, bend and pressure events, a bar each at the event's tick. The scale is the lane's own (0 .. lane_max), and
 * a bend's bars hang from the middle of the lane, which is the centre. */
static int ctrl_px(const KeyEdit *k, int value) { return (int)((long)value * (lane_h(k) - 8) / lane_max(k->lane)); }
static int ctrl_at(const KeyEdit *k, int h, int y) {
    int bottom = h - KEY_SCROLL - 2, max = lane_max(k->lane);
    int v = (int)lround((double)(bottom - y) * max / (lane_h(k) - 8));
    v = v < 0 ? 0 : v > max ? max : v;
    if (k->lane.kind == LANE_BEND && abs(v - BEND_CENTER) * 100 < max * 4) v = BEND_CENTER;       /* near the middle it sticks there */
    return v;
}
static int ctrl_x(const KeyEdit *k, const Event *e) { return KEY_W + (int)floor((e->tick - k->first_tick) * ppt(k)); }
static int ctrl_lane(const KeyEdit *k) { return k->lane.kind != LANE_VELOCITY; }

/* -- the view ------------------------------------------------------------------ */

static int extent_ticks(const Part *part, int ppqn) {
    int end = part_pattern_len(part);
    for (int i = 0; i < part->nnotes; i++) end = imax(end, part->notes[i].tick + part->notes[i].length);
    return end + 2 * 4 * ppqn;                               /* two bars of room to keep drawing into */
}

static void clamp_view(KeyEdit *k, const Part *part, int ppqn, int w, int h) {
    int rows = rows_in(k, h);
    k->top_pitch = imax(imin(k->top_pitch, 127), imin(rows - 1, 127));
    int max_first = imax(0, extent_ticks(part, ppqn) - ticks_in(k, w)), min_first = 0;
    if (k->drag == KD_REGION_START) min_first = -part->start;                                          /* dragging the start flag back out: the view may go back before the start, as far as the song does */
    if (k->drag == KD_REGION_END) max_first = imax(max_first, k->region_target - ticks_in(k, w) / 2);   /* and the end flag on, past the end */
    k->first_tick = imax(min_first, imin(k->first_tick, max_first));
}

Rect keyedit_note_rect(const KeyEdit *k, const Note *n) {
    return rect_make(KEY_W + (int)floor((n->tick - k->first_tick) * ppt(k)),
                     KEY_TOP + (k->top_pitch - n->pitch) * row_h(k) + 1,
                     imax(3, (int)(n->length * ppt(k))), row_h(k) - 3);
}

static int tick_at(const KeyEdit *k, int x) {
    int t = k->first_tick + (int)floor((x - KEY_W) / ppt(k));
    return t < 0 ? 0 : t;
}
static int pitch_at(const KeyEdit *k, int y) {
    int row = y < KEY_TOP ? 0 : (y - KEY_TOP) / row_h(k);
    return editing_clamp_pitch(k->top_pitch - row);
}

/* -- zoom ------------------------------------------------------------------------- */

static int time_zoom_index(const KeyEdit *k) {
    int at = 0;
    for (int i = 0; i < NTIME_ZOOMS; i++) if (TIME_ZOOMS[i] <= ppt(k) * 1.001) at = i;
    return at;
}

static int row_height_index(const KeyEdit *k) {
    for (int i = 0; i < NROW_HEIGHTS; i++) if (ROW_HEIGHTS[i] == row_h(k)) return i;
    return 1;
}

int keyedit_can_zoom(const Panel *p, int delta, int rows) {
    if (!p || !p->data || delta == 0) return 0;
    const KeyEdit *k = p->data;
    int at = rows ? row_height_index(k) : time_zoom_index(k);
    return delta > 0 ? at < (rows ? NROW_HEIGHTS : NTIME_ZOOMS) - 1 : at > 0;
}

/* Zoom to step `at` (of the pitch rows if `rows`, else of time). What is under panel-local (ax, ay) stays under it: the tick along time, the pitch down the rows; a point outside the grid
 * (the menu and the sliders pass -1) keeps the middle of the view where it is. */
static int zoom_to(App *app, Panel *p, int at, int rows, int ax, int ay) {
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    if (!part) return 0;
    int w, h;
    content_size(p, &w, &h);
    if (rows) {
        if (at < 0) at = 0;
        if (at > NROW_HEIGHTS - 1) at = NROW_HEIGHTS - 1;
        if (ROW_HEIGHTS[at] == row_h(k)) return 0;
        if (ay >= KEY_TOP && ay < h - KEY_SCROLL - lane_h(k)) {
            double pitch = k->top_pitch - (double)(ay - KEY_TOP) / row_h(k);
            k->row_h = ROW_HEIGHTS[at];
            k->top_pitch = (int)lround(pitch + (double)(ay - KEY_TOP) / row_h(k));
        } else {
            int middle = k->top_pitch - (rows_in(k, h) - 1) / 2;      /* the middle pitch stays in the middle */
            k->row_h = ROW_HEIGHTS[at];
            k->top_pitch = middle + (rows_in(k, h) - 1) / 2;
        }
    } else {
        if (at < 0) at = 0;
        if (at > NTIME_ZOOMS - 1) at = NTIME_ZOOMS - 1;
        if (TIME_ZOOMS[at] == ppt(k)) return 0;
        if (ax >= KEY_W && ax < w - KEY_SCROLL) {
            double tick = k->first_tick + (ax - KEY_W) / ppt(k);
            k->px_per_tick = TIME_ZOOMS[at];
            k->first_tick = imax(0, (int)(tick - (ax - KEY_W) / ppt(k)));
        } else {
            double middle = k->first_tick + ticks_in(k, w) / 2.0;
            k->px_per_tick = TIME_ZOOMS[at];
            k->first_tick = imax(0, (int)(middle - ticks_in(k, w) / 2.0));
        }
    }
    clamp_view(k, part, app->song.ppqn, w, h);
    return 1;
}

int keyedit_zoom_at(App *app, Panel *p, int delta, int rows, int x, int y) {
    if (!p || !p->data || delta == 0) return 0;
    const KeyEdit *k = p->data;
    return zoom_to(app, p, (rows ? row_height_index(k) : time_zoom_index(k)) + (delta > 0 ? 1 : -1), rows, x, y);
}

int keyedit_zoom(App *app, Panel *p, int delta, int rows) { return keyedit_zoom_at(app, p, delta, rows, -1, -1); }

/* -- selection ------------------------------------------------------------------ */

static int flags_grow(unsigned char **flags, int *cap, int n) {
    if (*cap >= n) return 1;
    unsigned char *p = realloc(*flags, (size_t)n);
    if (!p) return 0;
    memset(p + *cap, 0, (size_t)(n - *cap));
    *flags = p;
    *cap = n;
    return 1;
}

static int is_selected(const KeyEdit *k, int i) { return i == k->selected || (i >= 0 && i < k->csel && k->sel[i]); }

static void set_selected(KeyEdit *k, int i, int on) {
    if (on) { if (flags_grow(&k->sel, &k->csel, i + 1)) k->sel[i] = 1; }
    else { if (i < k->csel) k->sel[i] = 0; if (k->selected == i) k->selected = -1; }
}

/* The selected controller events: lane_sel (the last one clicked) and the flagged ones. Indices into the part's events. */
static int ev_selected(const KeyEdit *k, int i) { return i == k->lane_sel || (i >= 0 && i < k->cev_sel && k->ev_sel[i]); }
static void ev_clear(KeyEdit *k) {
    if (k->ev_sel) memset(k->ev_sel, 0, (size_t)k->cev_sel);
    k->lane_sel = -1;
}
static void ev_set(KeyEdit *k, int i, int on) {
    if (on) { if (flags_grow(&k->ev_sel, &k->cev_sel, i + 1)) k->ev_sel[i] = 1; }
    else { if (i < k->cev_sel) k->ev_sel[i] = 0; if (k->lane_sel == i) k->lane_sel = -1; }
}
static int ev_count(const KeyEdit *k, const Part *part) {
    int n = 0;
    if (!ctrl_lane(k)) return 0;
    for (int i = 0; i < part->nevents; i++) n += ev_selected(k, i) && lane_matches(k->lane, &part->events[i]);
    return n;
}

static void clear_selection(KeyEdit *k) {
    if (k->sel) memset(k->sel, 0, (size_t)k->csel);
    k->selected = -1;
}

int keyedit_selection(const Panel *p, const Part *part, int *out, int max) {
    const KeyEdit *k = p->data;
    int n = 0;
    for (int i = 0; i < part->nnotes && n < max; i++) if (is_selected(k, i)) out[n++] = i;
    return n;
}

static int *selection_list(const Panel *p, const Part *part, int *n) {
    int *list = malloc((size_t)(part->nnotes > 0 ? part->nnotes : 1) * sizeof *list);
    *n = list ? keyedit_selection(p, part, list, part->nnotes) : 0;
    return list;
}

/* -- drags -------------------------------------------------------------------------- */

static void end_drag(KeyEdit *k) {
    free(k->orig); free(k->drag_idx); free(k->ctrl_orig);
    k->orig = NULL; k->drag_idx = NULL; k->ctrl_orig = NULL; k->nctrl_orig = 0;
    k->norig = k->ndrag = 0;
    k->drag = KD_NONE;
    k->drag_pushed = 0;
}

/* Remember the notes as they are, and which ones the drag acts on (the whole selection). */
static int begin_drag(const Panel *p, KeyEdit *k, const Part *part, KeyDrag mode, int grabbed) {
    end_drag(k);
    k->orig = malloc((size_t)(part->nnotes > 0 ? part->nnotes : 1) * sizeof *k->orig);
    int n;
    k->drag_idx = selection_list(p, part, &n);
    if (!k->orig || !k->drag_idx) { end_drag(k); return 0; }
    memcpy(k->orig, part->notes, (size_t)part->nnotes * sizeof *k->orig);
    k->norig = part->nnotes;
    k->ndrag = n;
    k->drag = mode;
    k->grab_note = grabbed;
    return 1;
}

static void drag_move(App *app, KeyEdit *k, int x, int y) {
    Part *part = part_of(app, k);
    if (!part || part->nnotes != k->norig) { end_drag(k); return; }
    const Note *g = &k->orig[k->grab_note];
    int snap = app_snap_for_zoom(app, ppt(k));
    int dtick = editing_snap(tick_at(k, x) - k->grab_tick, snap) - g->tick;
    int dpitch = pitch_at(k, y) - k->grab_pitch - g->pitch;
    int min_tick = k->orig[k->drag_idx[0]].tick, min_pitch = 127, max_pitch = 0;
    for (int i = 0; i < k->ndrag; i++) {
        const Note *o = &k->orig[k->drag_idx[i]];
        min_tick = imin(min_tick, o->tick);
        min_pitch = imin(min_pitch, o->pitch);
        max_pitch = imax(max_pitch, o->pitch);
    }
    if (dtick < -min_tick) dtick = -min_tick;                        /* the group moves as one: stop at the edge */
    if (dpitch < -min_pitch) dpitch = -min_pitch;
    if (dpitch > 127 - max_pitch) dpitch = 127 - max_pitch;
    int changed = 0;
    for (int i = 0; i < k->ndrag; i++) {
        const Note *o = &k->orig[k->drag_idx[i]], *n = &part->notes[k->drag_idx[i]];
        if (n->tick != o->tick + dtick || n->pitch != o->pitch + dpitch) changed = 1;
    }
    if (!changed) return;
    if (!k->drag_pushed) {
        /* The first real movement is the edit: snapshot what it was, so one drag is one undo. */
        if (!app_push_undo(app)) return;
        k->drag_pushed = 1;
        part = part_of(app, k);
        if (app->mods & MOD_ALT) {
            /* Option: drag a copy. The originals stay where they were; copies of them are added and the rest of the drag moves those. */
            Note *grown = realloc(k->orig, (size_t)(k->norig + k->ndrag) * sizeof *grown);
            if (!grown) { app_drop_undo(app); end_drag(k); return; }
            k->orig = grown;
            int grab_copy = k->norig, ok = 1;
            for (int i = 0; i < k->ndrag && ok; i++) {
                if (k->drag_idx[i] == k->grab_note) grab_copy = k->norig + i;
                ok = part_add_note(part, k->orig[k->drag_idx[i]]);
            }
            if (!ok) { app_drop_undo(app); end_drag(k); return; }
            clear_selection(k);
            for (int i = 0; i < k->ndrag; i++) {
                k->orig[k->norig + i] = k->orig[k->drag_idx[i]];
                k->drag_idx[i] = k->norig + i;
                set_selected(k, k->drag_idx[i], 1);
            }
            k->selected = grab_copy;
            k->grab_note = grab_copy;
            k->norig += k->ndrag;
        }
    }
    for (int i = 0; i < k->ndrag; i++) {
        const Note *o = &k->orig[k->drag_idx[i]];
        part->notes[k->drag_idx[i]].tick = o->tick + dtick;
        part->notes[k->drag_idx[i]].pitch = (uint8_t)(o->pitch + dpitch);
    }
}

/* Pulling a note's start: the end stays where it is, and the whole selection takes the same step. */
static void drag_trim_start(App *app, KeyEdit *k, int x) {
    Part *part = part_of(app, k);
    if (!part || part->nnotes != k->norig) { end_drag(k); return; }
    const Note *g = &k->orig[k->grab_note];
    int snap = app_snap_for_zoom(app, ppt(k));
    int dstart = editing_snap(tick_at(k, x), snap) - g->tick;
    int min_tick = g->tick, min_length = g->length;
    for (int i = 0; i < k->ndrag; i++) {
        const Note *o = &k->orig[k->drag_idx[i]];
        min_tick = imin(min_tick, o->tick);
        min_length = imin(min_length, o->length);
    }
    if (dstart < -min_tick) dstart = -min_tick;                       /* nothing starts before the part */
    int shortest = imin(snap, g->length);                             /* never shorter than a step, unless it began so */
    if (dstart > g->length - shortest) dstart = g->length - shortest;
    if (dstart > min_length - 1) dstart = min_length - 1;             /* and no note of the group shorter than a tick */
    int changed = 0;
    for (int i = 0; i < k->ndrag; i++) {
        const Note *o = &k->orig[k->drag_idx[i]], *n = &part->notes[k->drag_idx[i]];
        if (n->tick != o->tick + dstart || n->length != o->length - dstart) changed = 1;
    }
    if (!changed) return;
    if (!k->drag_pushed) {
        if (!app_push_undo(app)) return;
        k->drag_pushed = 1;
        part = part_of(app, k);
    }
    for (int i = 0; i < k->ndrag; i++) {
        const Note *o = &k->orig[k->drag_idx[i]];
        part->notes[k->drag_idx[i]].tick = o->tick + dstart;
        part->notes[k->drag_idx[i]].length = o->length - dstart;
    }
}

static void drag_resize(App *app, KeyEdit *k, int x) {
    Part *part = part_of(app, k);
    if (!part || part->nnotes != k->norig) { end_drag(k); return; }
    const Note *g = &k->orig[k->grab_note];
    int snap = app_snap_for_zoom(app, ppt(k));
    int length = editing_snap(tick_at(k, x), snap) - g->tick;
    int shortest = imin(snap, g->length);                            /* never shorter than a step, unless it began so */
    if (length < shortest) length = shortest;
    int dlen = length - g->length;
    int changed = 0;
    for (int i = 0; i < k->ndrag; i++) {
        int want = imax(1, k->orig[k->drag_idx[i]].length + dlen);
        if (part->notes[k->drag_idx[i]].length != want) changed = 1;
    }
    if (!changed) return;
    if (!k->drag_pushed) {
        if (!app_push_undo(app)) return;
        k->drag_pushed = 1;
        part = part_of(app, k);
    }
    for (int i = 0; i < k->ndrag; i++)
        part->notes[k->drag_idx[i]].length = imax(1, k->orig[k->drag_idx[i]].length + dlen);
}

/* Velocity lane drag: the grabbed note takes the velocity under the pointer, and the other notes being edited
 * change by the same amount, so a selection keeps its shape. */
static void drag_velocity(App *app, KeyEdit *k, int h, int y) {
    Part *part = part_of(app, k);
    if (!part || part->nnotes != k->norig) { end_drag(k); return; }
    int delta = velocity_at(k, h, y) - k->orig[k->grab_note].velocity;
    int changed = 0;
    for (int i = 0; i < k->ndrag; i++) {
        int want = imax(1, imin(127, k->orig[k->drag_idx[i]].velocity + delta));
        if (part->notes[k->drag_idx[i]].velocity != want) changed = 1;
    }
    if (!changed) return;
    if (!k->drag_pushed) {
        if (!app_push_undo(app)) return;
        k->drag_pushed = 1;
        part = part_of(app, k);
    }
    for (int i = 0; i < k->ndrag; i++)
        part->notes[k->drag_idx[i]].velocity = (uint8_t)imax(1, imin(127, k->orig[k->drag_idx[i]].velocity + delta));
}

/* The lane's two drawing tools, both on Alt: freehand (every bar the pointer crosses takes the height under it) and, with Shift as
 * well, a straight slope from where the button went down to the pointer (every bar between takes its place on the line). They act
 * on all the notes in reach, not only the selected ones, and a stroke is one undo step. */
static int bar_x(const KeyEdit *k, const Note *n) { return keyedit_note_rect(k, n).x + 1; }

static void set_velocities(App *app, KeyEdit *k, const int *want) {      /* want[i] for every note, or 0 to leave it */
    Part *part = part_of(app, k);
    if (!part || part->nnotes != k->norig) { end_drag(k); return; }
    int changed = 0;
    for (int i = 0; i < part->nnotes; i++) if (want[i] && part->notes[i].velocity != want[i]) changed = 1;
    if (!changed) return;
    if (!k->drag_pushed) {
        if (!app_push_undo(app)) return;
        k->drag_pushed = 1;
        part = part_of(app, k);
    }
    for (int i = 0; i < part->nnotes; i++) if (want[i]) part->notes[i].velocity = (uint8_t)want[i];
}

static void drag_pencil(App *app, KeyEdit *k, int h, int x, int y) {
    Part *part = part_of(app, k);
    if (!part || part->nnotes != k->norig) { end_drag(k); return; }
    int *want = calloc((size_t)(part->nnotes > 0 ? part->nnotes : 1), sizeof *want);
    if (!want) return;
    int x0 = k->pen_x, y0 = k->pen_y, lo = imin(x0, x), hi = imax(x0, x);
    for (int i = 0; i < part->nnotes; i++) {
        int bx = bar_x(k, &part->notes[i]);
        if (bx < KEY_W || bx < lo || bx > hi) continue;
        int at = x == x0 ? y : y0 + (int)lround((double)(bx - x0) * (y - y0) / (x - x0));
        want[i] = velocity_at(k, h, at);
    }
    set_velocities(app, k, want);
    free(want);
    k->pen_x = x;
    k->pen_y = y;
}

static void drag_slope(App *app, KeyEdit *k, int h, int x, int y) {
    Part *part = part_of(app, k);
    if (!part || part->nnotes != k->norig) { end_drag(k); return; }
    int *want = calloc((size_t)(part->nnotes > 0 ? part->nnotes : 1), sizeof *want);
    if (!want) return;
    int x0 = k->press_x, y0 = k->press_y, lo = imin(x0, x), hi = imax(x0, x);
    for (int i = 0; i < part->nnotes; i++) {
        int bx = bar_x(k, &part->notes[i]);
        if (bx < KEY_W || bx < lo || bx > hi) want[i] = k->orig[i].velocity;        /* out of reach: as it was */
        else want[i] = velocity_at(k, h, x == x0 ? y : y0 + (int)lround((double)(bx - x0) * (y - y0) / (x - x0)));
    }
    set_velocities(app, k, want);
    free(want);
}

/* -- controller lane editing ----------------------------------------------------------------------------------------------------- */

static int ctrl_channel(const App *app, const KeyEdit *k) { return app->song.tracks[k->track].channel; }

/* Set the lane to `vals[i]` at `ticks[i]`, as one undo step for the whole stroke (recorded when something really changes). */
static void ctrl_apply(App *app, KeyEdit *k, const int *ticks, const int *vals, int n) {
    Part *part = part_of(app, k);
    if (!part) return;
    int need = 0;
    for (int i = 0; i < n && !need; i++) {
        int at = lane_find(part, k->lane, ticks[i], 0);
        if (at < 0 || lane_value(&part->events[at]) != vals[i]) need = 1;
    }
    if (!need) return;
    if (!k->drag_pushed) {
        if (!app_push_undo(app)) return;
        k->drag_pushed = 1;
        part = part_of(app, k);
    }
    for (int i = 0; i < n; i++) lane_set(part, k->lane, ctrl_channel(app, k), ticks[i], vals[i]);
}

/* The selected events move together: the one grabbed follows the pointer in value, the others by the same amount, and along time by
 * whole steps. All from the events as they were at the press, so the drag can go back where it began. A move that would put any of them
 * outside the part or onto another event of the lane stays where it was. */
static void drag_ctrl(App *app, KeyEdit *k, int h, int x, int y) {
    Part *part = part_of(app, k);
    if (!part || !k->ctrl_orig || part->nevents != k->nctrl_orig || k->ctrl_idx < 0 || k->ctrl_idx >= k->nctrl_orig) { end_drag(k); return; }
    const Event *o = k->ctrl_orig;
    int snap = imax(1, app_snap_for_zoom(app, ppt(k))), max = lane_max(k->lane);
    int dv = ctrl_at(k, h, y) - lane_value(&o[k->ctrl_idx]);
    int dt = editing_snap(tick_at(k, x) - tick_at(k, k->press_x), snap);
    for (int i = 0; i < k->nctrl_orig && dt; i++) {
        if (!lane_matches(k->lane, &o[i]) || !ev_selected(k, i)) continue;
        int t = o[i].tick + dt;
        if (t < 0 || t >= part->length) { dt = 0; break; }
        for (int j = 0; j < k->nctrl_orig; j++)
            if (j != i && lane_matches(k->lane, &o[j]) && !ev_selected(k, j) && o[j].tick == t) { dt = 0; break; }
    }
    int changed = 0;
    for (int i = 0; i < k->nctrl_orig; i++) {
        if (!lane_matches(k->lane, &o[i]) || !ev_selected(k, i)) continue;
        int v = lane_value(&o[i]) + dv;
        v = v < 0 ? 0 : v > max ? max : v;
        if (part->events[i].tick != o[i].tick + dt || lane_value(&part->events[i]) != v) changed = 1;
    }
    if (!changed) return;
    if (!k->drag_pushed) {
        if (!app_push_undo(app)) return;
        k->drag_pushed = 1;
        part = part_of(app, k);
    }
    for (int i = 0; i < k->nctrl_orig; i++) {
        if (!lane_matches(k->lane, &o[i]) || !ev_selected(k, i)) continue;
        int v = lane_value(&o[i]) + dv;
        part->events[i] = lane_event(k->lane, o[i].b[0] & 0x0F, o[i].tick + dt, v < 0 ? 0 : v > max ? max : v);
    }
}

/* Shift and drag over empty lane: the events from where the button went down to the pointer, in time, are selected. */
static void ctrl_band(KeyEdit *k, const Part *part, int x) {
    int lo = imin(k->press_x, x) - 2, hi = imax(k->press_x, x) + 2;
    ev_clear(k);
    for (int i = 0; i < part->nevents; i++) {
        if (!lane_matches(k->lane, &part->events[i])) continue;
        int ex = ctrl_x(k, &part->events[i]) + 1;
        if (ex >= lo && ex <= hi) ev_set(k, i, 1);
    }
}

/* Freehand: every snap step the pointer crossed since it last moved gets the value under the line it travelled. */
static void ctrl_pencil(App *app, KeyEdit *k, int h, int x, int y) {
    int snap = imax(1, app_grid_for_zoom(app, ppt(k)));
    int ta = tick_at(k, k->pen_x), tb = tick_at(k, x), lo = imin(ta, tb), hi = imax(ta, tb);
    int cap = (hi - lo) / snap + 2, n = 0;
    int *ticks = malloc((size_t)cap * sizeof *ticks), *vals = malloc((size_t)cap * sizeof *vals);
    if (!ticks || !vals) { free(ticks); free(vals); return; }
    if (x == k->pen_x) {                                                 /* the press: the step nearest the pointer */
        ticks[n] = imax(0, editing_snap(tb, snap));
        vals[n++] = ctrl_at(k, h, y);
    } else {
        for (int t = (lo + snap - 1) / snap * snap; t <= hi && n < cap; t += snap) {
            if (t < 0) continue;
            int at = tb == ta ? y : k->pen_y + (int)lround((double)(t - ta) * (y - k->pen_y) / (tb - ta));
            ticks[n] = t;
            vals[n++] = ctrl_at(k, h, at);
        }
    }
    ctrl_apply(app, k, ticks, vals, n);
    free(ticks);
    free(vals);
    k->pen_x = x;
    k->pen_y = y;
}

/* The slope: put the part's events back as they were, then lay a ramp from where the button went down to the pointer. */
static void ctrl_slope(App *app, KeyEdit *k, int h, int x, int y) {
    Part *part = part_of(app, k);
    if (!part) { end_drag(k); return; }
    part->nevents = 0;
    for (int i = 0; i < k->nctrl_orig; i++) part_add_event(part, k->ctrl_orig[i]);
    ev_clear(k);
    int snap = imax(1, app_grid_for_zoom(app, ppt(k)));
    int t0 = imax(0, editing_snap(tick_at(k, k->press_x), snap)), t1 = imax(0, editing_snap(tick_at(k, x), snap));
    lane_ramp(part, k->lane, ctrl_channel(app, k), t0, ctrl_at(k, h, k->press_y), t1, ctrl_at(k, h, y), snap);
}

static void ctrl_press(App *app, KeyEdit *k, int h, int x, int y) {
    Part *part = part_of(app, k);
    if (!part) return;
    int snap = imax(1, app_grid_for_zoom(app, ppt(k)));
    if (app->mods & MOD_ALT) {                                           /* Alt: the pencil; Alt and Shift: the slope */
        k->press_x = k->pen_x = x;
        k->press_y = k->pen_y = y;
        if (app->mods & MOD_SHIFT) {
            if (!app_push_undo(app)) return;
            part = part_of(app, k);
            k->ctrl_orig = malloc((size_t)(part->nevents > 0 ? part->nevents : 1) * sizeof *k->ctrl_orig);
            if (!k->ctrl_orig) { app_drop_undo(app); return; }
            memcpy(k->ctrl_orig, part->events, (size_t)part->nevents * sizeof *k->ctrl_orig);
            k->nctrl_orig = part->nevents;
            k->drag_pushed = 1;
            k->drag = KD_CTRL_SLOPE;
            ctrl_slope(app, k, h, x, y);
        } else {
            k->drag = KD_CTRL_PENCIL;
            ctrl_pencil(app, k, h, x, y);
        }
        return;
    }
    int best = -1, best_d = 4;                                           /* a bar within a few pixels is grabbed */
    for (int i = 0; i < part->nevents; i++) {
        if (!lane_matches(k->lane, &part->events[i])) continue;
        int d = abs(ctrl_x(k, &part->events[i]) + 1 - x);
        if (d < best_d) { best_d = d; best = i; }
    }
    int shift = (app->mods & MOD_SHIFT) != 0;
    if (best < 0) {
        if (shift) {                                                     /* Shift on empty lane: a time range to select */
            k->press_x = x;
            k->drag = KD_CTRL_BAND;
            ctrl_band(k, part, x);
            return;
        }
        int tick = imax(0, editing_snap(tick_at(k, x), snap));           /* empty: a new event at the nearest step */
        if (tick >= part->length || !app_push_undo(app)) return;
        k->drag_pushed = 1;
        part = part_of(app, k);
        lane_set(part, k->lane, ctrl_channel(app, k), tick, ctrl_at(k, h, y));
        best = lane_find(part, k->lane, tick, 0);
        ev_clear(k);
    } else if (shift) {                                                  /* Shift on a bar: add it to the selection or take it out */
        ev_set(k, best, !ev_selected(k, best));
        if (ev_selected(k, best)) k->lane_sel = best;
        return;
    } else if (!ev_selected(k, best)) ev_clear(k);                       /* a bar outside the selection becomes the selection; one inside drags them all */
    ev_set(k, best, 1);
    k->lane_sel = best;
    k->ctrl_idx = best;
    k->press_x = x;
    k->ctrl_orig = malloc((size_t)(part->nevents > 0 ? part->nevents : 1) * sizeof *k->ctrl_orig);
    if (!k->ctrl_orig) return;
    memcpy(k->ctrl_orig, part->events, (size_t)part->nevents * sizeof *k->ctrl_orig);
    k->nctrl_orig = part->nevents;
    int pushed = k->drag_pushed;
    k->drag = KD_CTRL;
    k->drag_pushed = pushed;
    drag_ctrl(app, k, h, x, y);                                          /* a click sets the height at once */
}

static void update_band(KeyEdit *k, const Part *part, int x, int y) {
    /* The corner where the press was is held in ticks and pitch, not pixels, so a view scrolling at the edge carries it along. */
    int ax = KEY_W + (int)lround((k->band_tick - k->first_tick) * ppt(k));
    int ay = KEY_TOP + (int)lround((k->top_pitch - k->band_pitch) * row_h(k));
    int x0 = imin(ax, x), y0 = imin(ay, y);
    k->band = rect_make(x0, y0, imax(1, abs(x - ax)), imax(1, abs(y - ay)));
    clear_selection(k);
    for (int i = 0; i < part->nnotes; i++) {
        Rect r = keyedit_note_rect(k, &part->notes[i]);
        Rect hit = rect_clip(r, k->band);
        int in_base = i < k->cbase && k->base && k->base[i];
        if ((hit.w > 0 && hit.h > 0) || in_base) set_selected(k, i, 1);
    }
}

/* -- scroll bars ------------------------------------------------------------------- */

/* The zoom sliders: the one for time fills the corner under the piano keys; the one for the pitch rows takes the foot of the vertical scroll bar's column when the window is tall enough. */
#define ZOOM_V_H 40
static int zoom_v_h(const KeyEdit *k, int h) { return h - KEY_TOP - lane_h(k) - KEY_SCROLL >= ZOOM_V_H + 60 ? ZOOM_V_H : 0; }

static Rect vbar_rect(const KeyEdit *k, int w, int h) { return rect_make(w - KEY_SCROLL, KEY_TOP, KEY_SCROLL, h - KEY_TOP - lane_h(k) - KEY_SCROLL - zoom_v_h(k, h)); }

static Rect zoomv_rect(const KeyEdit *k, int w, int h) {
    int zh = zoom_v_h(k, h);
    return rect_make(w - KEY_SCROLL, h - lane_h(k) - KEY_SCROLL - zh, KEY_SCROLL, zh);
}

static Rect zoomh_rect(int w, int h) { return rect_make(0, h - KEY_SCROLL, w > KEY_W ? KEY_W : 0, KEY_SCROLL); }

static Rect hbar_rect(int w, int h) { return rect_make(KEY_W, h - KEY_SCROLL, w - KEY_W - KEY_SCROLL, KEY_SCROLL); }

static double vbar_first(const KeyEdit *k, int rows) {
    int range = 127 - (rows - 1);
    return range > 0 ? (double)(127 - k->top_pitch) / range : 0.0;
}
static double hbar_first(const KeyEdit *k, int extent, int view) { return extent > view ? (double)k->first_tick / (extent - view) : 0.0; }

static void scroll_press(Panel *p, App *app, KeyEdit *k, const Part *part, int x, int y) {
    int w, h;
    content_size(p, &w, &h);
    int rows = rows_in(k, h), ppqn = app->song.ppqn, extent = extent_ticks(part, ppqn), view = ticks_in(k, w);
    Rect vb = vbar_rect(k, w, h), hb = hbar_rect(w, h);
    if (rect_contains(vb, x, y)) {
        ScrollGeom g = chrome_vscroll_geom(vb, vbar_first(k, rows), imin(1.0, (double)rows / 128));
        switch (chrome_scroll_hit(g, vb, 1, x, y)) {
        case SB_BACK: k->top_pitch += 1; break;
        case SB_FORWARD: k->top_pitch -= 1; break;
        case SB_PAGE_BACK: k->top_pitch += rows - 1; break;
        case SB_PAGE_FORWARD: k->top_pitch -= rows - 1; break;
        case SB_THUMB: k->drag = KD_VTHUMB; k->grab = y - g.thumb_pos; break;
        default: break;
        }
    } else {
        ScrollGeom g = chrome_hscroll_geom(hb, hbar_first(k, extent, view), (double)view / extent);
        switch (chrome_scroll_hit(g, hb, 0, x, y)) {
        case SB_BACK: k->first_tick -= ppqn; break;
        case SB_FORWARD: k->first_tick += ppqn; break;
        case SB_PAGE_BACK: k->first_tick -= view - ppqn; break;
        case SB_PAGE_FORWARD: k->first_tick += view - ppqn; break;
        case SB_THUMB: k->drag = KD_HTHUMB; k->grab = x - g.thumb_pos; break;
        default: break;
        }
    }
    clamp_view(k, part, ppqn, w, h);
}

/* A press or drag on a zoom slider: the zoom goes to the step nearest the pointer. */
static void zoom_slider(Panel *p, App *app, KeyEdit *k, int x, int y) {
    int w, h;
    content_size(p, &w, &h);
    if (k->drag == KD_HZOOM) zoom_to(app, p, chrome_zoom_hit(zoomh_rect(w, h), 0, NTIME_ZOOMS, x, y), 0, -1, -1);
    else zoom_to(app, p, chrome_zoom_hit(zoomv_rect(k, w, h), 1, NROW_HEIGHTS, x, y), 1, -1, -1);
}

static void thumb_drag(Panel *p, App *app, KeyEdit *k, const Part *part, int x, int y) {
    int w, h;
    content_size(p, &w, &h);
    int rows = rows_in(k, h), ppqn = app->song.ppqn, extent = extent_ticks(part, ppqn), view = ticks_in(k, w);
    if (k->drag == KD_VTHUMB) {
        Rect vb = vbar_rect(k, w, h);
        ScrollGeom g = chrome_vscroll_geom(vb, vbar_first(k, rows), imin(1.0, (double)rows / 128));
        int span = g.length - g.thumb_len, range = 127 - (rows - 1);
        double frac = span > 0 ? (double)(y - k->grab - g.start) / span : 0.0;
        k->top_pitch = 127 - (int)lround(frac * range);
    } else {
        Rect hb = hbar_rect(w, h);
        ScrollGeom g = chrome_hscroll_geom(hb, hbar_first(k, extent, view), (double)view / extent);
        int span = g.length - 2 - g.thumb_len;
        double frac = span > 0 ? (double)(x - k->grab - (g.start + 1)) / span : 0.0;
        k->first_tick = (int)lround(frac * imax(0, extent - view));
    }
    clamp_view(k, part, ppqn, w, h);
}

static void wheel(Panel *p, void *vapp, int x, int y, int dx, int dy) {
    (void)x; (void)y;
    App *app = vapp;
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    if (!part) return;
    int w, h;
    content_size(p, &w, &h);
    k->top_pitch += 2 * dy;
    k->first_tick -= dx * app->song.ppqn;
    clamp_view(k, part, app->song.ppqn, w, h);
}

/* -- drawing ------------------------------------------------------------------------ */

static void pitch_name(int pitch, char *out, size_t size) {
    static const char *const names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    snprintf(out, size, "%s%d", names[pitch % 12], pitch / 12 - 1);
}

/* Hover help for the typeable fields: [0] with notes selected, [1] with none (only the velocity field is shown then). */
static const TipId FIELD_TIPS[KF_COUNT][2] = {
    {TIP_KEY_LENGTH, TIP_NONE},
    {TIP_KEY_PITCH, TIP_NONE},
    {TIP_KEY_VELOCITY, TIP_KEY_NEWVEL}};

static void draw_info(App *app, KeyEdit *k, const Part *part, Pen *pen, int w) {
    pen_fill(pen, 0, 0, w, KEY_INFO_H, FACE);
    pen_hline(pen, 0, KEY_INFO_H - 1, w, BLACK);
    int chosen = 0, first = -1;
    for (int i = 0; i < part->nnotes; i++) if (is_selected(k, i)) { chosen++; if (first < 0 || i == k->selected) first = i; }
    for (int f = 0; f < KF_COUNT; f++) k->field[f] = rect_make(0, 0, 0, 0);

    /* Draw one "Label value" field at x; the value is typeable and is shown inverted while it is. */
    int x = 6;
#define FIELD(id, label, value) do { \
        char text_[40]; \
        snprintf(text_, sizeof text_, "%s %s", (label), (value)); \
        int width_ = text_width(text_, 1); \
        Rect box_ = rect_make(x - 3, 1, width_ + 6, KEY_INFO_H - 3); \
        k->field[id] = box_; \
        pen_tip(pen, box_, tip_text(FIELD_TIPS[(id)][chosen >= 1 ? 0 : 1])); \
        if (k->edit_field == (id)) { \
            snprintf(text_, sizeof text_, "%s %s_", (label), k->edit_buf); \
            box_.w = text_width(text_, 1) + 6; \
            pen_fillr(pen, box_, BLACK); \
            pen_text(pen, x, 4, text_, WHITE, 1); \
        } else pen_text(pen, x, 4, text_, BLACK, 1); \
        x += box_.w + 8; \
    } while (0)

    char value[24];
    if (chosen >= 1) {
        const Note *n = &part->notes[first];
        char line[48], name[8], pos[24];
        pitch_name(n->pitch, name, sizeof name);
        song_pos_text(&app->song, part->start + n->tick, pos, sizeof pos);
        if (chosen == 1) snprintf(line, sizeof line, "Pos %s", pos);
        else snprintf(line, sizeof line, "%d notes", chosen);
        pen_text(pen, x, 4, line, BLACK, 1);
        x += text_width(line, 1) + 14;
        snprintf(value, sizeof value, "%d", n->length);
        FIELD(KF_LENGTH, "Len", value);
        snprintf(value, sizeof value, "%s (%d)", name, n->pitch);
        if (chosen == 1) FIELD(KF_PITCH, "Pitch", value);
        snprintf(value, sizeof value, "%d", n->velocity);
        FIELD(KF_VELOCITY, "Vel", value);
    } else {
        char line[80];
        snprintf(line, sizeof line, "%s   %d note%s", part->name, part->nnotes, part->nnotes == 1 ? "" : "s");
        pen_text(pen, x, 4, line, BLACK, 1);
        x += text_width(line, 1) + 18;
        snprintf(value, sizeof value, "%d", app->new_velocity);
        FIELD(KF_VELOCITY, "New Vel", value);                      /* with nothing selected it sets what new notes get */
    }
#undef FIELD
    {                                                          /* the Brush button beside it */
        int on = k->brush || app->arrange.tool == TOOL_BRUSH;                 /* (the small face: the strip is too short for the big one, which looked squashed) */
        int bw = text_width_small("Brush") + 10;
        k->brush_box = rect_make(w - KEY_SCROLL - (text_width_small("Loop") + 10) - 4 - bw - 6, 2, bw, KEY_INFO_H - 5);
        pen_fillr(pen, k->brush_box, on ? BLACK : WHITE);
        pen_frame(pen, k->brush_box, BLACK);
        pen_text_small(pen, k->brush_box.x + 5, k->brush_box.y + (k->brush_box.h - 7) / 2, "Brush", on ? WHITE : BLACK);
        pen_tip(pen, k->brush_box, tip_text(TIP_KEY_BRUSH));
    }
    {                                                          /* the Loop button at the right end: Play loops this part, to hear it while editing */
        int bw = text_width_small("Loop") + 10;
        k->loop_box = rect_make(w - KEY_SCROLL - bw - 4, 2, bw, KEY_INFO_H - 5);
        pen_fillr(pen, k->loop_box, k->loop ? BLACK : WHITE);
        pen_frame(pen, k->loop_box, BLACK);
        pen_text_small(pen, k->loop_box.x + 5, k->loop_box.y + (k->loop_box.h - 7) / 2, "Loop", k->loop ? WHITE : BLACK);
        pen_tip(pen, k->loop_box, tip_text(TIP_KEY_LOOP));
    }
}

/* The velocity lane: a bar per note at its start, the height its velocity. Selected notes are grey in an outline. */
static void draw_lane(App *app, KeyEdit *k, const Part *part, Pen *pen, int w, int h) {
    Rect lane = lane_rect(k, w, h);
    pen_fill(pen, 0, lane.y, w - KEY_SCROLL, lane.h, WHITE);
    pen_hline(pen, 0, lane.y, w - KEY_SCROLL, BLACK);
    pen_fill(pen, 0, lane.y + 1, KEY_W, lane.h - 1, FACE);
    pen_vline(pen, KEY_W, lane.y, lane.h, BLACK);
    char label[16];
    lane_name(k->lane, label, sizeof label);
    pen_text_small(pen, 4, lane.y + 4, label, BLACK);
    for (int d = 0; d < 3; d++) pen_hline(pen, KEY_W - 11 + d, lane.y + 5 + d, 5 - 2 * d, BLACK);    /* a small arrow: this opens a menu */
    pen_text_small(pen, 4, lane.y + 14, k->lane.kind == LANE_BEND ? "+" : "127", BLACK);
    if (k->lane.kind == LANE_BEND) pen_text_small(pen, 4, lane.y + lane.h - 12, "-", BLACK);
    static const int guides[] = {64, 127};                     /* dotted lines at half and full velocity (for a bend: at the centre) */
    for (int g = 0; g < 2; g++) {
        if (k->lane.kind == LANE_BEND && g == 0) {
            for (int x = KEY_W + 2; x < w - KEY_SCROLL; x += 6) pen_pixel(pen, x, lane.y + lane.h - 2 - ctrl_px(k, BEND_CENTER), BLACK);
            continue;
        }
        if (k->lane.kind == LANE_BEND) continue;
        for (int x = KEY_W + 2; x < w - KEY_SCROLL; x += 6)
            pen_pixel(pen, x, lane.y + lane.h - 2 - (ctrl_lane(k) ? ctrl_px(k, guides[g]) : bar_px(k, guides[g])), BLACK);
    }
    if (ctrl_lane(k)) {
        for (int i = 0; i < part->nevents; i++) {
            const Event *e = &part->events[i];
            if (!lane_matches(k->lane, e)) continue;
            int x = ctrl_x(k, e);
            if (x < KEY_W || x + 3 >= w - KEY_SCROLL) continue;
            int base = lane.y + lane.h - 2, top = base - ctrl_px(k, lane_value(e)), y0 = top, y1 = base;
            if (k->lane.kind == LANE_BEND) { int mid = base - ctrl_px(k, BEND_CENTER); y0 = imin(top, mid); y1 = imax(top, mid); }
            int bh = imax(1, y1 - y0);
            if (ev_selected(k, i)) {
                pen_fill(pen, x, y0, 3, bh, FACE);
                pen_frame(pen, rect_make(x, y0, 3, bh), BLACK);
            } else pen_fill(pen, x, y0, 3, bh, BLACK);
        }
    }
    for (int i = 0; i < part->nnotes && !ctrl_lane(k); i++) {
        Rect r = keyedit_note_rect(k, &part->notes[i]);
        if (r.x < KEY_W || r.x + 3 >= w - KEY_SCROLL) continue;
        int bh = imax(1, bar_px(k, part->notes[i].velocity)), by = lane.y + lane.h - 2 - bh;
        if (is_selected(k, i)) {
            pen_fill(pen, r.x, by, 3, bh, FACE);
            pen_frame(pen, rect_make(r.x, by, 3, bh), BLACK);
        } else {
            pen_fill(pen, r.x, by, 3, bh, BLACK);
        }
    }

    /* The grip on the lane's top edge shows while the pointer is over it, or being dragged. */
    int over = on_lane_grip(k, w, h, app->mouse_x - pen->ox, app->mouse_y - pen->oy) && !wm_modal(&app->wm);
    if (over || k->drag == KD_LANE_SIZE) {
        int gx = (KEY_W + w - KEY_SCROLL) / 2 - 12;
        pen_fill(pen, gx - 3, lane.y - 3, 30, 7, WHITE);
        pen_frame(pen, rect_make(gx - 3, lane.y - 3, 30, 7), BLACK);
        for (int line = 0; line < 3; line++) pen_hline(pen, gx, lane.y - 2 + line * 2, 24, BLACK);
    }

    if (k->drag == KD_CTRL_BAND) {                                     /* the time range being selected */
        int x0 = imax(KEY_W + 1, imin(k->press_x, k->last_x)), x1 = imin(w - KEY_SCROLL - 1, imax(k->press_x, k->last_x));
        if (x1 > x0) pen_frame(pen, rect_make(x0, lane.y + 2, x1 - x0, lane.h - 4), BLACK);
    }

    /* The slope being drawn (Alt+Shift): where it began, where it ends, and a dotted line between, so the ramp can be seen. */
    if (k->drag == KD_SLOPE) {
        int x0 = k->press_x, y0 = k->press_y, x1 = k->last_x, y1 = k->last_y;
        int n = imax(abs(x1 - x0), abs(y1 - y0));
        for (int i = 0; i <= n; i += 3) {
            int x = x0 + (n ? (int)lround((double)(x1 - x0) * i / n) : 0), y = y0 + (n ? (int)lround((double)(y1 - y0) * i / n) : 0);
            if (x >= KEY_W && x < w - KEY_SCROLL && y > lane.y && y < lane.y + lane.h) pen_fill(pen, x, y, 2, 2, BLACK);
        }
        for (int e = 0; e < 2; e++) {                                  /* the two ends: a black square in a white frame */
            int x = e ? x1 : x0, y = e ? y1 : y0;
            int cy = imax(lane.y + 3, imin(lane.y + lane.h - 3, y));
            pen_fill(pen, x - 3, cy - 3, 7, 7, WHITE);
            pen_fill(pen, x - 2, cy - 2, 5, 5, BLACK);
        }
    }
}

/* The time ruler. Bar numbers are the song's (the part's own time starts wherever the part does), the white stretch is
 * the region that plays, and the grey beyond it is outside the part (or, for a looped part, past the pattern the
 * editor shows). Flags mark the region's start and end; a repeat sign marks where a loop starts over. */
static int tick_x(const KeyEdit *k, int tick) { return KEY_W + (int)floor((tick - k->first_tick) * ppt(k)); }

/* The region's flags in the ruler can be dragged: the start (a trim: what is before it is cut) and the end (its length). */
#define FLAG_GRAB 5
static int region_flag_at(const KeyEdit *k, const Part *part, int x, int y) {         /* KD_REGION_START, KD_REGION_END or KD_NONE */
    if (y < KEY_INFO_H || y >= KEY_TOP) return KD_NONE;
    int sx = tick_x(k, 0), ex = tick_x(k, part->length);
    if (x >= sx - 2 && x <= sx + FLAG_GRAB + 2 && sx >= KEY_W) return KD_REGION_START;
    if (x >= ex - FLAG_GRAB - 2 && x <= ex + 2 && ex > KEY_W) return KD_REGION_END;
    return KD_NONE;
}

static void draw_ruler(const App *app, const KeyEdit *k, const Part *part, Pen *pen, int w) {
    const int top = KEY_INFO_H, base = KEY_TOP - 1, grid_w = w - KEY_SCROLL;
    pen_fill(pen, 0, top, w, KEY_RULER_H, FACE);
    int x0 = tick_x(k, 0), x1 = tick_x(k, part_pattern_len(part));
    if (x0 < KEY_W) x0 = KEY_W;
    if (x1 > grid_w) x1 = grid_w;
    if (x1 > x0) pen_fill(pen, x0, top, x1 - x0, KEY_RULER_H - 1, WHITE);
    pen_hline(pen, 0, base, w, BLACK);
    pen_vline(pen, KEY_W, top, KEY_RULER_H, BLACK);

    BarPos first;
    song_bar_at(&app->song, part->start + k->first_tick, &first);
    for (int bar = first.bar; ; bar++) {
        int abs = song_bar_start(&app->song, bar), x = tick_x(k, abs - part->start);
        if (x >= grid_w) break;
        BarPos bp;
        song_bar_at(&app->song, abs, &bp);
        if (x >= KEY_W) {
            if (x > KEY_W) pen_vline(pen, x, top + 1, KEY_RULER_H - 2, BLACK);       /* at the left edge the keyboard's rule is the line */
            char n[12];
            snprintf(n, sizeof n, "%d", bar + 1);
            pen_text_small(pen, x + (x == tick_x(k, 0) ? 10 : 3), top + 4, n, BLACK);     /* clear of the start flag */
        }
        double beat_px = bp.beat_ticks * ppt(k);
        if (beat_px < 5) continue;
        for (int b = 1; b < bp.num; b++) {
            int bx = tick_x(k, abs + b * bp.beat_ticks - part->start);
            if (bx >= grid_w) break;
            if (bx <= KEY_W) continue;
            pen_vline(pen, bx, base - 3, 3, BLACK);
            if (beat_px >= 26) {                                  /* room for "bar.beat" */
                char n[16];
                snprintf(n, sizeof n, "%d.%d", bar + 1, b + 1);
                pen_text_small(pen, bx + 3, top + 4, n, BLACK);
            }
        }
    }

    Pen *pp = pen;
    int start_x = tick_x(k, 0);                                    /* the region's start: a flag pointing in */
    if (start_x >= KEY_W && start_x < grid_w) {
        pen_vline(pen, start_x, top + 1, KEY_RULER_H - 2, BLACK);
        pen_vline(pen, start_x + 1, top + 1, KEY_RULER_H - 2, BLACK);
        fb_triangle(pp->fb, pp->ox + start_x + 2, pp->oy + top + 1, 5, 7, 1, BLACK);
    }
    if (part_is_looped(part)) {                                    /* where the pattern starts over: a repeat sign */
        for (int rep = 1; (long)rep * part->loop_len < part->length; rep++) {
            int x = tick_x(k, rep * part->loop_len);
            if (x >= grid_w) break;
            if (x <= KEY_W) continue;
            pen_vline(pen, x, top + 1, KEY_RULER_H - 2, BLACK);
            pen_vline(pen, x - 2, top + 1, KEY_RULER_H - 2, BLACK);
            pen_fill(pen, x - 5, top + 4, 2, 2, BLACK);
            pen_fill(pen, x - 5, top + 9, 2, 2, BLACK);
        }
    }
    int end_x = tick_x(k, part->length);                           /* the region's end: a flag pointing back */
    if (end_x > KEY_W && end_x < grid_w) {
        pen_vline(pen, end_x, top + 1, KEY_RULER_H - 2, BLACK);
        pen_vline(pen, end_x - 1, top + 1, KEY_RULER_H - 2, BLACK);
        fb_triangle(pp->fb, pp->ox + end_x - 7, pp->oy + top + 1, 5, 7, -1, BLACK);
    }
    int play_x = tick_x(k, (int)app->player.playhead - part->start);       /* the song position, continued up through the ruler */
    if (play_x > KEY_W && play_x < grid_w) for (int y = top; y < base; y += 2) pen_pixel(pen, play_x, y, BLACK);
}

static void draw(Panel *p, void *vapp, Pen *pen, Rect content) {
    App *app = vapp;
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    pen_fill(pen, 0, 0, content.w, content.h, WHITE);
    if (!part) return;
    if (k->lane_h > 0) k->lane_h = imax(LANE_MIN_H, imin(k->lane_h, content.h - KEY_TOP - KEY_SCROLL - 3 * row_h(k)));   /* the window shrank under it */
    int w = content.w, h = content.h, rows = rows_in(k, h), view = ticks_in(k, w);

    if (!k->placed) {                                        /* first time: show the notes, whatever their pitch */
        k->placed = 1;
        if (part->nnotes) {
            int lo = 127, hi = 0;
            for (int i = 0; i < part->nnotes; i++) { lo = imin(lo, part->notes[i].pitch); hi = imax(hi, part->notes[i].pitch); }
            if (hi > k->top_pitch || lo < k->top_pitch - rows + 1) k->top_pitch = (hi + lo) / 2 + rows / 2;
        }
    }
    if (app->player.playing && k->drag == KD_NONE) {         /* follow the song */
        int at = (int)app->player.playhead - part->start;
        if (at >= 0 && (at < k->first_tick || at >= k->first_tick + view)) k->first_tick = imax(0, song_bar_floor(&app->song, part->start + at) - part->start);
    }
    clamp_view(k, part, app->song.ppqn, w, h);

    int grid_h = h - KEY_SCROLL - lane_h(k);
    for (int row = 0; row < rows + 1; row++) {
        int pitch = k->top_pitch - row;
        if (pitch < 0) break;
        int y = KEY_TOP + row * row_h(k), pc = pitch % 12;
        if (y + row_h(k) > grid_h + 1) break;
        int pressed = k->drag == KD_PREVIEW && pitch == k->preview_pitch;      /* the key being held goes grey, so it can be seen sounding */
        int black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
        if (black) pen_fill(pen, KEY_W + 1, y, w - KEY_SCROLL - KEY_W - 1, row_h(k) - 1, ROW_SHADE);   /* the rows of the black keys are tinted, as on a piano roll */
        if (black) {
            pen_fill(pen, 0, y, KEY_W - 14, row_h(k) - 1, pressed ? FACE : BLACK);
            if (pressed) pen_frame(pen, rect_make(0, y, KEY_W - 14, row_h(k) - 1), BLACK);
        } else if (pressed) {
            pen_fill(pen, 0, y, KEY_W, row_h(k) - 1, FACE);
        }
        pen_hline(pen, 0, y + row_h(k) - 1, w - KEY_SCROLL, BLACK);
        if (pc == 0) {
            char label[8];
            snprintf(label, sizeof label, "C%d", pitch / 12 - 1);
            pen_text_small(pen, KEY_W - 13, y + 2, label, BLACK);           /* still readable on the grey */
        }
    }
    pen_vline(pen, KEY_W, KEY_TOP, grid_h - KEY_TOP, BLACK);

    int grid_w = w - KEY_SCROLL, snap_ticks = app_grid_for_zoom(app, ppt(k));
    if ((int)(snap_ticks * ppt(k)) >= 4)                     /* the snap grid, dotted, when it is wide enough to read */
        for (int tick = k->first_tick / snap_ticks * snap_ticks;; tick += snap_ticks) {
            int x = KEY_W + (int)floor((tick - k->first_tick) * ppt(k));
            if (x >= grid_w) break;
            if (x > KEY_W) for (int y = KEY_TOP; y < grid_h; y += 4) pen_pixel(pen, x, y, BLACK);
        }
    BarPos first_bar;                                        /* beat lines, the beats of each bar of the song */
    song_bar_at(&app->song, part->start + k->first_tick, &first_bar);
    for (int bar = first_bar.bar;; bar++) {
        int abs = song_bar_start(&app->song, bar);
        if (KEY_W + (int)floor((abs - part->start - k->first_tick) * ppt(k)) >= grid_w) break;
        BarPos bp;
        song_bar_at(&app->song, abs, &bp);
        for (int b = 0; b < bp.num; b++) {
            int x = KEY_W + (int)floor((abs + b * bp.beat_ticks - part->start - k->first_tick) * ppt(k));
            if (x >= grid_w) break;
            if (x > KEY_W) pen_vline(pen, x, KEY_TOP, grid_h - KEY_TOP, BLACK);
        }
    }

    for (int i = 0; i < part->nnotes; i++) {
        Rect r = keyedit_note_rect(k, &part->notes[i]);
        if (rect_right(r) < KEY_W || r.x >= grid_w || r.y < KEY_TOP || r.y + r.h > grid_h) continue;
        if (r.x < KEY_W) { r.w -= KEY_W - r.x; r.x = KEY_W; }
        if (rect_right(r) > grid_w) r.w = grid_w - r.x;
        if (r.w > 2) r.w -= 1;                       /* a pixel of the grid between notes that touch, so each can be told from the next */
        if (is_selected(k, i)) {                     /* selected: grey in a black outline, so it reads against the black ones */
            pen_fillr(pen, r, FACE);
            pen_frame(pen, r, BLACK);
        } else {
            pen_fillr(pen, r, BLACK);
        }
    }

    if (k->drag == KD_REGION_START || k->drag == KD_REGION_END) {   /* where the flag would land: a dotted line down through the grid */
        int gx = tick_x(k, k->region_target);
        if (gx >= KEY_W && gx < grid_w) for (int y = KEY_INFO_H; y < grid_h; y += 2) pen_pixel(pen, gx, y, BLACK);
    }
    if (k->drag == KD_BAND) {                                       /* drawn only where the grid is, though it may start outside it */
        Rect shown = rect_clip(k->band, rect_make(KEY_W, KEY_TOP, grid_w - KEY_W, grid_h - KEY_TOP));
        if (shown.w > 0 && shown.h > 0) {
            pen_hline(pen, shown.x, shown.y, shown.w, BLACK);
            pen_hline(pen, shown.x, rect_bottom(shown) - 1, shown.w, BLACK);
            pen_vline(pen, shown.x, shown.y, shown.h, BLACK);
            pen_vline(pen, rect_right(shown) - 1, shown.y, shown.h, BLACK);
        }
    }

    /* A dotted column reads on top of both black notes and the white grid. */
    int x = KEY_W + (int)floor(((int)app->player.playhead - part->start - k->first_tick) * ppt(k));
    if (x >= KEY_W && x < grid_w)
        for (int y = KEY_TOP; y < grid_h; y += 2) { pen_pixel(pen, x, y, BLACK); pen_pixel(pen, x + 1, y, BLACK); }       /* two wide, so it is not lost among the dotted grid lines */

    if (pen->tips) {                                           /* hover help: the general regions first, the fields on top */
        pen_tip(pen, rect_make(KEY_W, KEY_TOP, grid_w - KEY_W, grid_h - KEY_TOP),
                tip_text(TIP_KEY_GRID));
        pen_tip(pen, rect_make(0, KEY_TOP, KEY_W, grid_h - KEY_TOP), tip_text(TIP_KEY_KEYBOARD));
        pen_tip(pen, rect_make(0, KEY_INFO_H, w, KEY_RULER_H), tip_text(TIP_KEY_RULER));
        pen_tip(pen, lane_rect(k, w, h), tip_text(TIP_KEY_LANE));
        pen_tip(pen, vbar_rect(k, w, h), tip_text(TIP_KEY_VSCROLL));
        pen_tip(pen, hbar_rect(w, h), tip_text(TIP_KEY_HSCROLL));
        pen_tip(pen, zoomh_rect(w, h), tip_text(TIP_KEY_ZOOM_H));
        pen_tip(pen, zoomv_rect(k, w, h), tip_text(TIP_KEY_ZOOM_V));
    }
    draw_lane(app, k, part, pen, w, h);
    draw_ruler(app, k, part, pen, w);
    draw_info(app, k, part, pen, w);
    int extent = extent_ticks(part, app->song.ppqn);
    Rect vb = vbar_rect(k, w, h), hb = hbar_rect(w, h);
    chrome_vscrollbar(pen->fb, rect_make(pen->ox + vb.x, pen->oy + vb.y, vb.w, vb.h), vbar_first(k, rows), imin(1.0, (double)rows / 128));
    chrome_hscrollbar(pen->fb, rect_make(pen->ox + hb.x, pen->oy + hb.y, hb.w, hb.h), hbar_first(k, extent, view), (double)view / extent);
    pen_fill(pen, w - KEY_SCROLL, h - KEY_SCROLL - lane_h(k), KEY_SCROLL, lane_h(k), FACE);     /* under the scroll bar, beside the lane */
    pen_fill(pen, 0, h - KEY_SCROLL, KEY_W, KEY_SCROLL, FACE);
    pen_hline(pen, 0, h - KEY_SCROLL, KEY_W, BLACK);
    {
        Rect zh = zoomh_rect(w, h), zv = zoomv_rect(k, w, h);
        if (zh.w > 0) chrome_zoom_slider(pen->fb, rect_make(pen->ox + zh.x, pen->oy + zh.y, zh.w, zh.h), 0, NTIME_ZOOMS, time_zoom_index(k));
        if (zv.h > 0) chrome_zoom_slider(pen->fb, rect_make(pen->ox + zv.x, pen->oy + zv.y, zv.w, zv.h), 1, NROW_HEIGHTS, row_height_index(k));
    }
    pen_fill(pen, w - KEY_SCROLL, h - KEY_SCROLL, KEY_SCROLL, KEY_SCROLL, FACE);
    pen_frame(pen, rect_make(w - KEY_SCROLL, h - KEY_SCROLL, KEY_SCROLL, KEY_SCROLL), BLACK);
}

/* -- mouse ----------------------------------------------------------------------------- */

static int note_under(const KeyEdit *k, const Part *part, int x, int y) {
    return editing_note_at(part, tick_at(k, x), pitch_at(k, y));
}

/* Is (x, y) on the end of a note a drag would change the length of? 1 the right end, 2 the start, 0 neither. A note too short
 * to have two ends of its own has none. */
static int edge_at(const KeyEdit *k, const Part *part, int hit, int x) {
    Rect r = keyedit_note_rect(k, &part->notes[hit]);
    if (r.w < 8) return 0;
    if (rect_right(r) - x <= NOTE_EDGE_PX) return 1;
    if (x - r.x <= NOTE_EDGE_PX) return 2;
    return 0;
}

int keyedit_cursor(const Panel *p, const App *app, int x, int y) {
    const KeyEdit *k = p->data;
    if (k->drag == KD_LANE_SIZE) return ARR_CURSOR_VSIZE;
    if (k->drag == KD_BRUSH) return ARR_CURSOR_BRUSH;
    if (k->drag == KD_TOOL_PENCIL) return ARR_CURSOR_PENCIL;
    if (k->drag == KD_TOOL_ERASE) return ARR_CURSOR_ERASER;
    if (k->drag == KD_TOOL_GLUE) return ARR_CURSOR_GLUE;
    if (k->drag == KD_REGION_START || k->drag == KD_REGION_END) return ARR_CURSOR_TRIM;
    if (k->drag == KD_RESIZE || k->drag == KD_TRIMSTART) return ARR_CURSOR_TRIM;
    if (k->drag != KD_NONE) return ARR_CURSOR_ARROW;
    const Part *part = part_of((App *)app, k);
    if (!part) return ARR_CURSOR_ARROW;
    Rect c = chrome_content(p->rect);
    int lx = x - c.x, ly = y - c.y;
    if (on_lane_grip(k, c.w, c.h, lx, ly)) return ARR_CURSOR_VSIZE;
    if (region_flag_at(k, part, lx, ly) != KD_NONE) return ARR_CURSOR_TRIM;
    if (lx < KEY_W || ly < KEY_TOP || lx >= c.w - KEY_SCROLL || ly >= c.h - KEY_SCROLL - lane_h(k)) return ARR_CURSOR_ARROW;
    if (k->brush || app->arrange.tool == TOOL_BRUSH) return ARR_CURSOR_BRUSH;
    switch (app->arrange.tool) {
    case TOOL_PENCIL: return ARR_CURSOR_PENCIL;
    case TOOL_ERASER: return ARR_CURSOR_ERASER;
    case TOOL_SCISSORS: return ARR_CURSOR_SCISSORS;
    case TOOL_GLUE: return ARR_CURSOR_GLUE;
    case TOOL_ZOOM: return ARR_CURSOR_ZOOM;
    default: break;
    }
    int hit = note_under(k, part, lx, ly);
    return hit >= 0 && edge_at(k, part, hit, lx) ? ARR_CURSOR_TRIM : ARR_CURSOR_ARROW;
}

/* The song position under x in the ruler, to a sixteenth. */
static void scrub_to(App *app, const KeyEdit *k, const Part *part, int x) {
    int q = imax(1, app->song.ppqn / 4);
    int tick = (int)floor((double)tick_at(k, x) / q) * q;
    app_seek(app, (double)imax(0, part->start + tick));
}

/* The brush at (x, y): a note a grid step long, at the pitch under the pointer, in every step from the last one painted to this one (so a quick drag leaves no gaps), unless that note is there already. */
static void brush_paint(App *app, KeyEdit *k, int x, int y) {
    Part *part = part_of(app, k);
    if (!part) return;
    int snap = app_grid_for_zoom(app, ppt(k));
    if (snap < 1) snap = 1;
    int tick = tick_at(k, x), step = tick < 0 ? -1 : tick / snap, pitch = pitch_at(k, y);
    if (pitch < 0) pitch = 0;
    if (pitch > 127) pitch = 127;
    int from = k->brush_step == INT_MIN ? step : k->brush_step, dir = step >= from ? 1 : -1;
    for (int s = from;; s += dir) {
        int at = s * snap;
        if (at >= 0 && at < part_pattern_len(part) && editing_note_at(part, at, pitch) < 0 && editing_insert_note(part, at, pitch, snap, app->new_velocity, 0) >= 0) k->brush_count++;
        if (s == step) break;
    }
    k->brush_step = step;
}

/* Where the region flag being dragged would land for a pointer at x (to the Snap setting; the start no earlier than the song's, the end no earlier than a step). */
static void region_target_at(App *app, KeyEdit *k, const Part *part, int x) {
    int snap = app_snap_for_zoom(app, ppt(k));
    int t = k->first_tick + (int)floor((x - KEY_W) / ppt(k)), steps = (int)floor((double)t / snap + 0.5);
    t = steps * snap;
    if (k->drag == KD_REGION_START) k->region_target = imax(-part->start, imin(t, part->length - imin(snap, part->length)));
    else k->region_target = imax(imin(snap, part->length), t);
}

/* The Tools palette's tool in hand, used on the notes. Pencil: a press makes a note, and dragging along makes it as long as the drag. Eraser: deletes the notes it is dragged over. Scissors: cut the
 * note clicked at the pointer. Glue: joins the notes it is dragged over (of one pitch) into one, or a click joins a note to the next of its pitch. Zoom: zooms in on the point (Alt: out). The Brush is
 * the Brush button's; the other tools act as the Pointer. Each is one undo step. */
static int tool_snap(const App *app, const KeyEdit *k) {
    int snap = app_grid_for_zoom(app, ppt(k));
    return snap < 1 ? 1 : snap;
}

/* The points a pointer passed between (x0, y0) and (x1, y1), a few pixels apart, so that a quick stroke misses no note. `fn` is called on each (and on the end). */
static void along(KeyEdit *k, App *app, int x0, int y0, int x1, int y1, void (*fn)(App *, KeyEdit *, int, int)) {
    int steps = imax(abs(x1 - x0), abs(y1 - y0)) / 3 + 1;
    for (int i = 1; i <= steps; i++) fn(app, k, x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps);
}

static void erase_here(App *app, KeyEdit *k, int x, int y) {
    Part *part = part_of(app, k);
    if (!part) return;
    int hit = note_under(k, part, x, y);
    if (hit < 0) return;
    editing_remove_note(part, hit);
    clear_selection(k);
    k->selected = -1;
    k->tool_count++;
}

static void glue_collect(App *app, KeyEdit *k, int x, int y) {
    Part *part = part_of(app, k);
    if (!part || !k->drag_idx) return;
    int hit = note_under(k, part, x, y);
    if (hit < 0) return;
    for (int i = 0; i < k->ndrag; i++) if (k->drag_idx[i] == hit) return;
    if (k->ndrag < part->nnotes) k->drag_idx[k->ndrag++] = hit;
}

/* The Glue let go: with one note touched, it joins the next note of its pitch; with several, the ones of each pitch (and channel) become one note from the first's start to the last's end. */
static void glue_finish(App *app, KeyEdit *k) {
    Part *part = part_of(app, k);
    int n = k->ndrag;
    if (!part || n == 0) return;
    int *hits = malloc((size_t)n * sizeof *hits);
    char *gone = calloc((size_t)(part->nnotes > 0 ? part->nnotes : 1), 1);
    if (!hits || !gone) { free(hits); free(gone); return; }
    memcpy(hits, k->drag_idx, (size_t)n * sizeof *hits);
    int changed = 0;
    if (!app_push_undo(app)) { free(hits); free(gone); return; }
    part = part_of(app, k);
    if (n == 1) {
        int h = hits[0], next = -1;
        Note a = part->notes[h];
        for (int i = 0; i < part->nnotes; i++)
            if (i != h && part->notes[i].pitch == a.pitch && part->notes[i].channel == a.channel && part->notes[i].tick >= a.tick && (next < 0 || part->notes[i].tick < part->notes[next].tick)) next = i;
        if (next >= 0) {
            int end = part->notes[next].tick + part->notes[next].length;
            if (end < a.tick + a.length) end = a.tick + a.length;
            part->notes[h].length = end - a.tick;
            gone[next] = 1;
            changed = 1;
        }
    } else {
        for (int a = 0; a < n; a++) {
            if (gone[hits[a]]) continue;
            int first = hits[a], end = part->notes[first].tick + part->notes[first].length, group = 0;
            for (int b = 0; b < n; b++) {
                int j = hits[b];
                if (j == first || gone[j] || part->notes[j].pitch != part->notes[first].pitch || part->notes[j].channel != part->notes[first].channel) continue;
                group++;
                if (part->notes[j].tick < part->notes[first].tick) first = j;
            }
            if (!group) continue;
            for (int b = 0; b < n; b++) {                                                  /* the group: from the earliest start to the latest end */
                int j = hits[b];
                if (part->notes[j].pitch != part->notes[first].pitch || part->notes[j].channel != part->notes[first].channel) continue;
                int e = part->notes[j].tick + part->notes[j].length;
                if (e > end) end = e;
                if (j != first) gone[j] = 1;
            }
            part->notes[first].length = end - part->notes[first].tick;
            changed = 1;
        }
    }
    for (int i = part->nnotes - 1; i >= 0; i--) if (gone[i]) editing_remove_note(part, i);        /* highest first */
    if (!changed) app_drop_undo(app);
    clear_selection(k);
    k->selected = -1;
    free(hits);
    free(gone);
}

static int tool_press(Panel *p, App *app, KeyEdit *k, int x, int y) {
    Part *part = part_of(app, k);
    int tool = app->arrange.tool;
    if (!part || tool == TOOL_POINTER || tool == TOOL_BRUSH) return 0;
    int hit = note_under(k, part, x, y), snap = tool_snap(app, k);
    k->tool_x = x;
    k->tool_y = y;
    if (tool == TOOL_ZOOM) {
        keyedit_zoom_at(app, p, (app->mods & MOD_ALT) ? -1 : 1, 0, x, y);
        return 1;
    }
    if (tool == TOOL_PENCIL) {
        if (hit >= 0) return 0;                                 /* on a note: the Pointer's (move, trim) */
        int tick = editing_snap(tick_at(k, x), snap), pitch = pitch_at(k, y);
        if (tick >= part_pattern_len(part) || !app_push_undo(app)) return 1;
        part = part_of(app, k);
        int i = editing_insert_note(part, tick, pitch, snap, app->new_velocity, 0);
        if (i < 0) { app_drop_undo(app); return 1; }
        clear_selection(k);
        k->selected = i;
        end_drag(k);
        k->drag = KD_TOOL_PENCIL;                                /* dragging on lengthens it */
        k->tool_tick = tick;
        k->tool_note = i;
        k->drag_pushed = 1;
        return 1;
    }
    if (tool == TOOL_ERASER) {
        if (!app_push_undo(app)) return 1;
        end_drag(k);
        k->drag = KD_TOOL_ERASE;
        k->tool_count = 0;
        k->drag_pushed = 1;
        erase_here(app, k, x, y);
        return 1;
    }
    if (tool == TOOL_GLUE) {
        end_drag(k);
        k->drag_idx = malloc((size_t)(part->nnotes > 0 ? part->nnotes : 1) * sizeof *k->drag_idx);
        if (!k->drag_idx) return 1;
        k->ndrag = 0;
        k->drag = KD_TOOL_GLUE;
        glue_collect(app, k, x, y);
        return 1;
    }
    if (tool == TOOL_SCISSORS) {
        if (hit < 0) return 1;
        Note n = part->notes[hit];
        int at = editing_snap(tick_at(k, x), snap);
        if (at <= n.tick || at >= n.tick + n.length || !app_push_undo(app)) return 1;           /* the cut has to be inside it */
        part = part_of(app, k);
        part->notes[hit].length = at - n.tick;
        if (editing_insert_note(part, at, n.pitch, n.tick + n.length - at, n.velocity, n.channel) < 0) app_drop_undo(app);
        clear_selection(k);
        k->selected = -1;
        return 1;
    }
    return 0;
}

/* The pointer moves with the tool held down. */
static void tool_drag(App *app, KeyEdit *k, int x, int y) {
    Part *part = part_of(app, k);
    if (!part) return;
    if (k->drag == KD_TOOL_PENCIL) {
        if (k->tool_note < 0 || k->tool_note >= part->nnotes) return;
        int snap = tool_snap(app, k), end = editing_snap(tick_at(k, x), snap);
        part->notes[k->tool_note].length = imax(snap, end - k->tool_tick);
    } else if (k->drag == KD_TOOL_ERASE) {
        along(k, app, k->tool_x, k->tool_y, x, y, erase_here);
    } else if (k->drag == KD_TOOL_GLUE) {
        along(k, app, k->tool_x, k->tool_y, x, y, glue_collect);
    }
    k->tool_x = x;
    k->tool_y = y;
}

static int mouse_down(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    if (!part) return 0;
    k->last_x = x;
    k->last_y = y;
    int w, h;
    content_size(p, &w, &h);
    end_drag(k);
    if (x < KEY_W && y >= KEY_TOP && y < h - KEY_SCROLL - lane_h(k)) {   /* a piano key: hear it for as long as it is held */
        k->drag = KD_PREVIEW;
        k->preview_pitch = pitch_at(k, y);
        app_preview_note(app, k->track, k->part, k->preview_pitch);
        return 1;
    }
    if (y < KEY_INFO_H && k->brush_box.w > 0 && rect_contains(k->brush_box, x, y)) { k->brush = !k->brush; k->edit_field = -1; return 1; }
    if (y < KEY_INFO_H && k->loop_box.w > 0 && rect_contains(k->loop_box, x, y)) {          /* the Loop button */
        k->loop = !k->loop;
        k->edit_field = -1;
        app_edit_loop_changed(app);
        return 1;
    }
    if (y < KEY_INFO_H) {                                      /* the info strip: a click on a field starts typing into it */
        int was = k->edit_field;
        k->edit_field = -1;
        for (int f = 0; f < KF_COUNT; f++)
            if (k->field[f].w > 0 && rect_contains(k->field[f], x, y) && f != was) {
                k->edit_field = f;
                k->edit_buf[0] = 0;
                k->edit_fresh = 1;
                int idx[1], n = keyedit_selection(p, part, idx, 1);
                int first = n ? idx[0] : -1;
                if (k->selected >= 0 && k->selected < part->nnotes) first = k->selected;
                if (first >= 0 && f == KF_LENGTH) snprintf(k->edit_buf, sizeof k->edit_buf, "%d", part->notes[first].length);
                else if (first >= 0 && f == KF_PITCH) snprintf(k->edit_buf, sizeof k->edit_buf, "%d", part->notes[first].pitch);
                else if (f == KF_VELOCITY) snprintf(k->edit_buf, sizeof k->edit_buf, "%d", first >= 0 ? part->notes[first].velocity : app->new_velocity);
            }
        return 1;
    }
    k->edit_field = -1;                                        /* a click anywhere else abandons what was being typed */
    if (!ctrl_lane(k) || !rect_contains(lane_rect(k, w, h), x, y)) ev_clear(k);   /* a press elsewhere lets go of the events (one in the lane decides for itself) */
    KeyDrag flag = (KeyDrag)region_flag_at(k, part, x, y);
    if (flag != KD_NONE) {                                      /* a flag in the ruler: drag it to move the region's start or end */
        k->drag = flag;
        k->region_target = flag == KD_REGION_START ? 0 : part->length;
        return 1;
    }
    if (y < KEY_TOP) {                                         /* the ruler: a press moves the song position there, and dragging carries on moving it */
        if (x >= KEY_W && x < w - KEY_SCROLL) { k->drag = KD_PLAYHEAD; scrub_to(app, k, part, x); }
        return 1;
    }
    if (rect_contains(zoomh_rect(w, h), x, y)) { k->drag = KD_HZOOM; zoom_slider(p, app, k, x, y); return 1; }
    if (rect_contains(zoomv_rect(k, w, h), x, y)) { k->drag = KD_VZOOM; zoom_slider(p, app, k, x, y); return 1; }
    if (rect_contains(vbar_rect(k, w, h), x, y) || rect_contains(hbar_rect(w, h), x, y)) { scroll_press(p, app, k, part, x, y); return 1; }
    if (on_lane_grip(k, w, h, x, y)) {                        /* the lane's top edge: drag it to resize */
        k->drag = KD_LANE_SIZE;
        return 1;
    }
    if (x >= 0 && x < KEY_W && y > h - KEY_SCROLL - lane_h(k) && y < h - KEY_SCROLL) {   /* the lane's label: choose what it shows */
        Rect c = chrome_content(p->rect);
        menubar_popup(&app->menubar, menubar_find(&app->menubar, "Lane"), c.x + KEY_W, c.y + h - KEY_SCROLL - lane_h(k));
        return 1;
    }
    if (ctrl_lane(k) && rect_contains(lane_rect(k, w, h), x, y)) { ctrl_press(app, k, h, x, y); return 1; }
    if ((app->mods & MOD_ALT) && rect_contains(lane_rect(k, w, h), x, y)) {      /* Alt: the pencil; Alt and Shift: the slope */
        if (!begin_drag(p, k, part, (app->mods & MOD_SHIFT) ? KD_SLOPE : KD_PENCIL, -1)) return 1;
        k->press_x = k->pen_x = x;
        k->press_y = k->pen_y = y;
        if (k->drag == KD_PENCIL) drag_pencil(app, k, h, x, y);
        else drag_slope(app, k, h, x, y);
        return 1;
    }
    if (rect_contains(lane_rect(k, w, h), x, y)) {                /* the velocity lane: grab the bar(s) under the pointer */
        int *hits = malloc((size_t)(part->nnotes > 0 ? part->nnotes : 1) * sizeof *hits), nh = 0;
        if (!hits) return 1;
        for (int i = 0; i < part->nnotes; i++) {
            Rect r = keyedit_note_rect(k, &part->notes[i]);
            if (r.x >= KEY_W && abs(r.x + 1 - x) <= 3) hits[nh++] = i;
        }
        if (nh > 0) {
            int in_selection = 0;
            for (int i = 0; i < nh; i++) if (is_selected(k, hits[i])) in_selection = 1;
            if (!in_selection) {                               /* not part of the selection: it becomes the selection */
                clear_selection(k);
                for (int i = 0; i < nh; i++) set_selected(k, hits[i], 1);
                k->selected = hits[0];
            }
            int grabbed = in_selection ? -1 : hits[0];
            if (in_selection) for (int i = 0; i < nh && grabbed < 0; i++) if (is_selected(k, hits[i])) grabbed = hits[i];
            if (begin_drag(p, k, part, KD_VELOCITY, grabbed)) {
                drag_velocity(app, k, h, y);                   /* a click sets the height at once */
            }
        }
        free(hits);
        return 1;
    }
    if (x < KEY_W || x >= w - KEY_SCROLL || y >= h - KEY_SCROLL - lane_h(k)) return 0;
    if (tool_press(p, app, k, x, y)) return 1;                 /* the Tools palette's Pencil, Eraser, Scissors, Glue or Zoom */
    if (k->brush || app->arrange.tool == TOOL_BRUSH) {         /* the brush (its button, or the Tools palette's): a stroke paints a note at each grid step it crosses, as one undo step */
        if (!app_push_undo(app)) return 1;
        k->drag = KD_BRUSH;
        k->brush_step = INT_MIN;
        k->brush_count = 0;
        brush_paint(app, k, x, y);
        return 1;
    }

    /* Was this press the second of a double-click: close to the last plain click, soon after it, and on the same note (or both on
     * empty grid)? The first click chose or cleared the selection; the second draws a note, or deletes the one it is on. */
    double now = clock_now();
    int near = k->click_time > 0 && now - k->click_time < 0.4 && abs(x - k->click_x) <= DRAG_SLOP && abs(y - k->click_y) <= DRAG_SLOP;
    int previous_note = k->click_note;
    k->click_time = 0;
    k->double_click = 0;
    int hit = note_under(k, part, x, y), shift = (app->mods & MOD_SHIFT) != 0;
    if (hit >= 0) {
        k->shift_unselect = 0;
        if (shift) {                                          /* add to the selection, and drag it (freely: Shift is held); one that was already in is taken out when let go, if it was only clicked */
            if (is_selected(k, hit)) k->shift_unselect = hit + 1;
            else set_selected(k, hit, 1);
        } else if (!is_selected(k, hit)) clear_selection(k);  /* a plain click on one of several keeps them, to drag */
        if (k->selected != hit && k->selected >= 0 && is_selected(k, hit)) set_selected(k, k->selected, 1);   /* the old primary joins the flags */
        k->selected = hit;
        int edge = edge_at(k, part, hit, x);
        k->double_click = near && previous_note == hit;                 /* on an end too: a drag there moves, a second click deletes */
        k->grab_tick = tick_at(k, x) - part->notes[hit].tick;
        k->grab_pitch = pitch_at(k, y) - part->notes[hit].pitch;
        begin_drag(p, k, part, edge == 1 ? KD_RESIZE : edge == 2 ? KD_TRIMSTART : KD_MOVE, hit);
        return 1;
    }
    /* Empty grid: a double-click makes a note when released; dragging makes a rubber band instead. */
    k->double_click = near && previous_note == -1;
    k->drag = KD_PENDING;
    k->press_x = x;
    k->press_y = y;
    k->band_tick = k->first_tick + (x - KEY_W) / ppt(k);
    k->band_pitch = k->top_pitch - (double)(y - KEY_TOP) / row_h(k);
    k->base_selected = shift;
    if (shift) {
        if (flags_grow(&k->base, &k->cbase, part->nnotes))
            for (int i = 0; i < part->nnotes; i++) k->base[i] = (unsigned char)is_selected(k, i);
    } else {
        clear_selection(k);
        if (k->base) memset(k->base, 0, (size_t)k->cbase);
    }
    return 1;
}

static void mouse_move(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    if (!part) { end_drag(k); return; }
    k->last_x = x;
    k->last_y = y;
    switch (k->drag) {
    case KD_MOVE: drag_move(app, k, x, y); break;
    case KD_PLAYHEAD: scrub_to(app, k, part, x); break;
    case KD_RESIZE: drag_resize(app, k, x); break;
    case KD_TRIMSTART: drag_trim_start(app, k, x); break;
    case KD_PENCIL: { int w, h; content_size(p, &w, &h); drag_pencil(app, k, h, x, y); break; }
    case KD_SLOPE: { int w, h; content_size(p, &w, &h); drag_slope(app, k, h, x, y); break; }
    case KD_REGION_START: case KD_REGION_END: region_target_at(app, k, part, x); break;
    case KD_LANE_SIZE: {
        int w, h;
        content_size(p, &w, &h);
        k->lane_h = imax(LANE_MIN_H, imin(h - KEY_SCROLL - y, h - KEY_TOP - KEY_SCROLL - 3 * row_h(k)));
        break;
    }
    case KD_PREVIEW: {                                         /* sliding over the keys plays each one */
        int pitch = imax(0, imin(127, pitch_at(k, y)));
        if (pitch != k->preview_pitch) { k->preview_pitch = pitch; app_preview_note(app, k->track, k->part, pitch); }
        break;
    }
    case KD_VELOCITY: { int w, h; content_size(p, &w, &h); drag_velocity(app, k, h, y); break; }
    case KD_CTRL: { int w, h; content_size(p, &w, &h); drag_ctrl(app, k, h, x, y); break; }
    case KD_CTRL_PENCIL: { int w, h; content_size(p, &w, &h); ctrl_pencil(app, k, h, x, y); break; }
    case KD_CTRL_SLOPE: { int w, h; content_size(p, &w, &h); ctrl_slope(app, k, h, x, y); break; }
    case KD_CTRL_BAND: ctrl_band(k, part, x); break;
    case KD_PENDING:
        if (abs(x - k->press_x) < DRAG_SLOP && abs(y - k->press_y) < DRAG_SLOP) break;
        k->drag = KD_BAND;
        update_band(k, part, x, y);
        break;
    case KD_BAND: update_band(k, part, x, y); break;
    case KD_VTHUMB: case KD_HTHUMB: thumb_drag(p, app, k, part, x, y); break;
    case KD_HZOOM: case KD_VZOOM: zoom_slider(p, app, k, x, y); break;
    case KD_BRUSH: brush_paint(app, k, x, y); break;
    case KD_TOOL_PENCIL: case KD_TOOL_ERASE: case KD_TOOL_GLUE: tool_drag(app, k, x, y); break;
    default: break;
    }
}

static void mouse_up(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    if (k->drag == KD_TOOL_ERASE && k->tool_count == 0) app_drop_undo(app);                  /* an Eraser stroke that touched nothing is no edit */
    if (k->drag == KD_TOOL_GLUE) { glue_finish(app, k); end_drag(k); return; }
    if (k->drag == KD_TOOL_PENCIL || k->drag == KD_TOOL_ERASE) { end_drag(k); return; }
    if (k->drag == KD_BRUSH && k->brush_count == 0) app_drop_undo(app);                   /* a stroke that painted nothing (all there already) is no edit */
    if (k->drag == KD_PENDING && part) {                      /* an ordinary click on empty grid */
        if (k->double_click) {                                /* the second of two: draw a note */
            int snap = app_grid_for_zoom(app, ppt(k));
            int tick = editing_snap(tick_at(k, x), snap), pitch = pitch_at(k, y);
            if (app_push_undo(app)) {
                part = part_of(app, k);
                int i = editing_insert_note(part, tick, pitch, snap, app->new_velocity, 0);
                if (i < 0) app_drop_undo(app);
                else { clear_selection(k); k->selected = i; }
            }
        } else {                                              /* the first: it only deselected (at the press); remember it */
            k->click_time = clock_now(); k->click_x = x; k->click_y = y; k->click_note = -1;
        }
    } else if ((k->drag == KD_MOVE || k->drag == KD_RESIZE || k->drag == KD_TRIMSTART) && !k->drag_pushed && part && k->shift_unselect > 0) {
        set_selected(k, k->shift_unselect - 1, 0);            /* a Shift-click on a selected note: it was only clicked, so it comes out of the selection */
        k->shift_unselect = 0;
    } else if ((k->drag == KD_MOVE || k->drag == KD_RESIZE || k->drag == KD_TRIMSTART) && !k->drag_pushed && part) {   /* a click on a note that changed nothing */
        if (k->double_click && k->grab_note >= 0 && k->grab_note < part->nnotes) {   /* the second of two: delete it */
            if (app_push_undo(app)) {
                part = part_of(app, k);
                editing_remove_note(part, k->grab_note);
                clear_selection(k);
                k->selected = -1;
            }
        } else {
            k->click_time = clock_now(); k->click_x = x; k->click_y = y; k->click_note = k->grab_note;
        }
    }
    if (k->drag == KD_REGION_START || k->drag == KD_REGION_END) {
        int start = k->drag == KD_REGION_START, target = k->region_target, track = k->track, which = k->part;
        end_drag(k);
        if (part && app_edit_region(app, track, which, start ? target : 0, start ? 0 : target - part->length)) {
            clear_selection(k);
            if (start) k->first_tick = imax(0, k->first_tick - target);      /* the notes keep their place on the screen */
        }
        return;
    }
    if (k->drag == KD_PREVIEW) app_preview_stop(app);
    if (k->drag == KD_CTRL_SLOPE && part && k->drag_pushed && part->nevents == k->nctrl_orig &&
        (k->nctrl_orig == 0 || memcmp(part->events, k->ctrl_orig, (size_t)k->nctrl_orig * sizeof *part->events) == 0))
        app_drop_undo(app);                                              /* a slope that came to nothing is no undo step */
    end_drag(k);
}

/* A drag held near an edge scrolls the view; the notes follow the pointer, which has not moved, so they keep
 * being dragged onto the rows and ticks that come into view. Called by the app while the button is down. */
static int autoscroll(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    if (!part) return 0;
    if (k->drag != KD_MOVE && k->drag != KD_RESIZE && k->drag != KD_TRIMSTART && k->drag != KD_BAND && k->drag != KD_PLAYHEAD && k->drag != KD_REGION_START && k->drag != KD_REGION_END) return 0;
    int w, h;
    content_size(p, &w, &h);
    int left = KEY_W, right = w - KEY_SCROLL, top = KEY_TOP, bottom = h - KEY_SCROLL - lane_h(k);
    int moved = 0;
    int step = imax(1, (int)(EDGE_STEP / ppt(k)));                      /* the same sum as Arrange's edge scroll: a step, plus half the distance out (to a limit) */
    if (x < left + EDGE_PX) {
        int over = imin(left + EDGE_PX - x, EDGE_MAX_OVER);
        k->first_tick -= step + (int)((over / 2) / ppt(k));
        moved = 1;
    } else if (x > right - EDGE_PX) {
        int over = imin(x - (right - EDGE_PX), EDGE_MAX_OVER);
        k->first_tick += step + (int)((over / 2) / ppt(k));
        moved = 1;
    }
    if (k->drag != KD_RESIZE && k->drag != KD_TRIMSTART && k->drag != KD_PLAYHEAD && k->drag != KD_REGION_START && k->drag != KD_REGION_END) {    /* trimming, scrubbing and the region flags only have a horizontal meaning */
        if (y < top + EDGE_PX) { k->top_pitch += 1; moved = 1; }
        else if (y > bottom - EDGE_PX) { k->top_pitch -= 1; moved = 1; }
    }
    if (!moved) return 0;
    clamp_view(k, part, app->song.ppqn, w, h);
    switch (k->drag) {
    case KD_MOVE: drag_move(app, k, k->last_x, k->last_y); break;
    case KD_RESIZE: drag_resize(app, k, k->last_x); break;
    case KD_TRIMSTART: drag_trim_start(app, k, k->last_x); break;
    case KD_PLAYHEAD: scrub_to(app, k, part, k->last_x); break;
    case KD_REGION_START: case KD_REGION_END: region_target_at(app, k, part, k->last_x); break;
    case KD_BAND: update_band(k, part, k->last_x, k->last_y); break;
    default: break;
    }
    return 1;
}

/* Run an edit as one undo step; if it changed nothing, leave no step behind. */
#define EDIT(app, expr) do { if (app_push_undo(app)) { if (!(expr)) app_drop_undo(app); } } while (0)

static void remove_notes(Part *part, const int *idx, int n) {
    for (int i = n - 1; i >= 0; i--) editing_remove_note(part, idx[i]);     /* highest first: the rest keep their place */
}

/* Typing into an info field: digits, Backspace, Return to apply, Esc to give up. */
static void commit_field(App *app, KeyEdit *k, int field, int value, const int *idx, int n) {
    if (n == 0) {                                              /* nothing selected: the one field that means something */
        if (field == KF_VELOCITY) app->new_velocity = imax(1, imin(127, value));
        return;
    }
    if (field == KF_PITCH && n != 1) return;
    if (!app_push_undo(app)) return;
    Part *part = part_of(app, k);
    int changed = 0;
    for (int i = 0; part && i < n; i++) {
        Note *note = &part->notes[idx[i]];
        if (field == KF_VELOCITY) { int v = imax(1, imin(127, value)); changed |= note->velocity != v; note->velocity = (uint8_t)v; }
        else if (field == KF_LENGTH) { int l = imax(1, value); changed |= note->length != l; note->length = l; }
        else if (field == KF_PITCH) { int q = editing_clamp_pitch(value); changed |= note->pitch != q; note->pitch = (uint8_t)q; }
    }
    if (!changed) app_drop_undo(app);
}

static int edit_key(App *app, KeyEdit *k, const Part *part, int key, const int *idx, int n) {
    int digit = (key >= SDLK_0 && key <= SDLK_9) ? key - SDLK_0
              : (key >= SDLK_KP_1 && key <= SDLK_KP_9) ? key - SDLK_KP_1 + 1 : key == SDLK_KP_0 ? 0 : -1;
    size_t len = strlen(k->edit_buf);
    (void)part;
    if (key == SDLK_ESCAPE) k->edit_field = -1;
    else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
        if (k->edit_buf[0]) commit_field(app, k, k->edit_field, atoi(k->edit_buf), idx, n);
        k->edit_field = -1;
    } else if (key == SDLK_BACKSPACE || key == SDLK_DELETE) {
        if (k->edit_fresh) k->edit_buf[0] = 0;
        else if (len) k->edit_buf[len - 1] = 0;
        k->edit_fresh = 0;
    } else if (digit >= 0) {
        if (k->edit_fresh) { k->edit_buf[0] = 0; len = 0; }
        k->edit_fresh = 0;
        if (len + 1 < 7) { k->edit_buf[len] = (char)('0' + digit); k->edit_buf[len + 1] = 0; }
    }
    return 1;                                                  /* while typing, every key is ours */
}

static int key_down(Panel *p, void *vapp, int key, int mods) {
    App *app = vapp;
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    if (!part || (mods & MOD_CMD)) return 0;
    if (k->edit_field >= 0) {
        int count;
        int *selected = selection_list(p, part, &count);
        int handled = edit_key(app, k, part, key, selected, selected ? count : 0);
        free(selected);
        return handled;
    }
    if (key == SDLK_b) { k->brush = !k->brush; return 1; }                            /* B: the brush on or off */
    if (key == SDLK_ESCAPE && ev_count(k, part) > 0) { ev_clear(k); return 1; }
    if ((key == SDLK_DELETE || key == SDLK_BACKSPACE) && ev_count(k, part) > 0) {     /* the selected controller events */
        if (app_push_undo(app)) {
            part = part_of(app, k);
            for (int i = part->nevents - 1; i >= 0; i--)                  /* from the end, so the indices still to come do not move */
                if (ev_selected(k, i) && lane_matches(k->lane, &part->events[i])) lane_remove(part, i);
            ev_clear(k);
        }
        return 1;
    }
    int n;
    int *idx = selection_list(p, part, &n);
    if (!idx) return 0;
    if (n == 0) {
        free(idx);
        return 0;
    }
    int handled = 1;
    switch (key) {
    case SDLK_DELETE:
    case SDLK_BACKSPACE:
        if (app_push_undo(app)) {
            part = part_of(app, k);
            remove_notes(part, idx, n);
            clear_selection(k);
        }
        break;
    case SDLK_UP:
    case SDLK_DOWN:
        EDIT(app, editing_transpose(part_of(app, k), (key == SDLK_UP ? 1 : -1) * ((mods & MOD_SHIFT) ? 12 : 1), idx, n));
        break;
    case SDLK_LEFT:
    case SDLK_RIGHT:
        EDIT(app, editing_nudge(part_of(app, k), key == SDLK_RIGHT ? app_grid_for_zoom(app, ppt(k)) : -app_grid_for_zoom(app, ppt(k)), idx, n));
        break;
    case SDLK_ESCAPE:
        clear_selection(k);
        break;
    default:
        handled = 0;
    }
    free(idx);
    return handled;
}

/* -- the note clipboard, called from the app's Edit commands ----------------------------------------- */

void keyedit_copy(App *app, Panel *p, int cut) {
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    if (!part) return;
    int n;
    int *idx = selection_list(p, part, &n);
    if (!idx || n == 0) { free(idx); return; }
    Note *clip = malloc((size_t)n * sizeof *clip);
    if (clip) {
        int first = part->notes[idx[0]].tick;
        for (int i = 0; i < n; i++) first = imin(first, part->notes[idx[i]].tick);
        for (int i = 0; i < n; i++) { clip[i] = part->notes[idx[i]]; clip[i].tick -= first; }
        free(app->note_clip);
        app->note_clip = clip;
        app->nnote_clip = n;
        if (cut && !app->recording && app_push_undo(app)) {
            remove_notes(part_of(app, k), idx, n);
            clear_selection(k);
        }
    }
    free(idx);
}

void keyedit_paste(App *app, Panel *p) {
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    if (!part || app->nnote_clip == 0 || app->recording || !app_push_undo(app)) return;
    part = part_of(app, k);
    int at = (int)app->player.playhead - part->start;
    if (at < 0) at = 0;
    int first = part->nnotes, ok = 1;
    for (int i = 0; i < app->nnote_clip && ok; i++) {
        Note note = app->note_clip[i];
        ok = editing_insert_note(part, at + note.tick, note.pitch, note.length, note.velocity, note.channel) >= 0;
    }
    if (!ok || part->nnotes == first) { app_drop_undo(app); return; }
    clear_selection(k);
    for (int i = first; i < part->nnotes; i++) set_selected(k, i, 1);
}

void keyedit_select_all(App *app, Panel *p) {
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    if (!part) return;
    clear_selection(k);
    for (int i = 0; i < part->nnotes; i++) set_selected(k, i, 1);
}

/* -- panel plumbing ------------------------------------------------------------------------------ */

static int valid(const Panel *p, const void *vapp) {
    App *app = (App *)vapp;
    return part_of(app, p->data) != NULL;
}

static void song_replaced(Panel *p) {
    KeyEdit *k = p->data;
    clear_selection(k);                      /* indices into the old song mean nothing now */
    ev_clear(k);
    end_drag(k);
}

Lane keyedit_lane(const Panel *p) { return p && p->kind == PANEL_KEY ? ((const KeyEdit *)p->data)->lane : (Lane){LANE_VELOCITY, 0}; }

void keyedit_set_lane(Panel *p, Lane lane) {
    if (!p || p->kind != PANEL_KEY) return;
    KeyEdit *k = p->data;
    end_drag(k);
    k->lane = lane;
    ev_clear(k);
}

static void destroy(Panel *p) {
    KeyEdit *k = p->data;
    if (!k) return;
    end_drag(k);
    free(k->sel);
    free(k->ev_sel);
    free(k->base);
    free(k);
}

int editor_edits(const Panel *p, int track, int part) {
    if (p->kind == PANEL_KEY) { const KeyEdit *k = p->data; return k->track == track && k->part == part; }
    if (p->kind == PANEL_DRUM) { const DrumEdit *d = p->data; return d->track == track && d->part == part; }
    return 0;
}

Panel *keyedit_new(Rect rect, int track, int part) {
    Panel *p = panel_new(PANEL_KEY, "Key Edit", rect, 1);
    KeyEdit *k = calloc(1, sizeof *k);
    if (!p || !k) { free(k); free(p); return NULL; }
    k->track = track; k->part = part; k->selected = -1;
    k->lane_sel = -1;
    k->ctrl_idx = -1;
    k->edit_field = -1;
    k->top_pitch = 80;
    k->row_h = KEY_ROW_H;
    k->px_per_tick = KEY_PX_PER_TICK;
    p->resizable = 1;
    p->min_w = 380;
    p->min_h = 240;
    p->data = k;
    p->destroy = destroy;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->mouse_move = mouse_move;
    p->mouse_up = mouse_up;
    p->wheel = wheel;
    p->autoscroll = autoscroll;
    p->key_down = key_down;
    p->valid = valid;
    p->song_replaced = song_replaced;
    return p;
}
