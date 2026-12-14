/* Key Edit: the piano roll for one part. Notes are the unit of editing, which is why the model keeps
 * them apart from raw events.
 *
 * Click empty grid to draw a note (it is made when you let go, so a drag can be a rubber band instead).
 * Click a note to select it, Shift-click to add or remove one, drag a band to pick several. Drag a
 * note to move it (all the selected ones move together); drag its right edge to change its length.
 * Arrows transpose and nudge the selection, Delete removes it. The view scrolls both ways. */
#include <SDL_keycode.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "chrome.h"
#include "core/editing.h"
#include "editors.h"

#define DRAG_SLOP 4
#define EDGE_PX 4               /* how close to a note's right end counts as its edge */

static int imax(int a, int b) { return a > b ? a : b; }
static int imin(int a, int b) { return a < b ? a : b; }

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

static int rows_in(int h) { return imax(1, (h - KEY_INFO_H - KEY_SCROLL) / KEY_ROW_H); }
static int ticks_in(int w) { return imax(1, (int)((w - KEY_W - KEY_SCROLL) / KEY_PX_PER_TICK)); }

/* -- the view ------------------------------------------------------------------ */

static int extent_ticks(const Part *part, int ppqn) {
    int end = part->length;
    for (int i = 0; i < part->nnotes; i++) end = imax(end, part->notes[i].tick + part->notes[i].length);
    return end + 2 * 4 * ppqn;                               /* two bars of room to keep drawing into */
}

static void clamp_view(KeyEdit *k, const Part *part, int ppqn, int w, int h) {
    int rows = rows_in(h);
    k->top_pitch = imax(imin(k->top_pitch, 127), imin(rows - 1, 127));
    int max_first = imax(0, extent_ticks(part, ppqn) - ticks_in(w));
    k->first_tick = imax(0, imin(k->first_tick, max_first));
}

Rect keyedit_note_rect(const KeyEdit *k, const Note *n) {
    return rect_make(KEY_W + (int)floor((n->tick - k->first_tick) * KEY_PX_PER_TICK),
                     KEY_INFO_H + (k->top_pitch - n->pitch) * KEY_ROW_H + 1,
                     imax(3, (int)(n->length * KEY_PX_PER_TICK)), KEY_ROW_H - 3);
}

static int tick_at(const KeyEdit *k, int x) {
    int t = k->first_tick + (int)floor((x - KEY_W) / KEY_PX_PER_TICK);
    return t < 0 ? 0 : t;
}
static int pitch_at(const KeyEdit *k, int y) {
    int row = y < KEY_INFO_H ? 0 : (y - KEY_INFO_H) / KEY_ROW_H;
    return editing_clamp_pitch(k->top_pitch - row);
}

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
    free(k->orig); free(k->drag_idx);
    k->orig = NULL; k->drag_idx = NULL;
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
    int snap = app_snap_ticks(app);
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
    }
    for (int i = 0; i < k->ndrag; i++) {
        const Note *o = &k->orig[k->drag_idx[i]];
        part->notes[k->drag_idx[i]].tick = o->tick + dtick;
        part->notes[k->drag_idx[i]].pitch = (uint8_t)(o->pitch + dpitch);
    }
}

static void drag_resize(App *app, KeyEdit *k, int x) {
    Part *part = part_of(app, k);
    if (!part || part->nnotes != k->norig) { end_drag(k); return; }
    const Note *g = &k->orig[k->grab_note];
    int snap = app_snap_ticks(app);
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

static void update_band(KeyEdit *k, const Part *part, int x, int y) {
    int x0 = imin(k->press_x, x), y0 = imin(k->press_y, y);
    k->band = rect_make(x0, y0, imax(1, abs(x - k->press_x)), imax(1, abs(y - k->press_y)));
    clear_selection(k);
    for (int i = 0; i < part->nnotes; i++) {
        Rect r = keyedit_note_rect(k, &part->notes[i]);
        Rect hit = rect_clip(r, k->band);
        int in_base = i < k->cbase && k->base && k->base[i];
        if ((hit.w > 0 && hit.h > 0) || in_base) set_selected(k, i, 1);
    }
}

/* -- scroll bars ------------------------------------------------------------------- */

static Rect vbar_rect(int w, int h) { return rect_make(w - KEY_SCROLL, KEY_INFO_H, KEY_SCROLL, h - KEY_INFO_H - KEY_SCROLL); }
static Rect hbar_rect(int w, int h) { return rect_make(KEY_W, h - KEY_SCROLL, w - KEY_W - KEY_SCROLL, KEY_SCROLL); }

static double vbar_first(const KeyEdit *k, int rows) {
    int range = 127 - (rows - 1);
    return range > 0 ? (double)(127 - k->top_pitch) / range : 0.0;
}
static double hbar_first(const KeyEdit *k, int extent, int view) { return extent > view ? (double)k->first_tick / (extent - view) : 0.0; }

static void scroll_press(Panel *p, App *app, KeyEdit *k, const Part *part, int x, int y) {
    int w, h;
    content_size(p, &w, &h);
    int rows = rows_in(h), ppqn = app->song.ppqn, extent = extent_ticks(part, ppqn), view = ticks_in(w);
    Rect vb = vbar_rect(w, h), hb = hbar_rect(w, h);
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

static void thumb_drag(Panel *p, App *app, KeyEdit *k, const Part *part, int x, int y) {
    int w, h;
    content_size(p, &w, &h);
    int rows = rows_in(h), ppqn = app->song.ppqn, extent = extent_ticks(part, ppqn), view = ticks_in(w);
    if (k->drag == KD_VTHUMB) {
        Rect vb = vbar_rect(w, h);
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

static void draw_info(App *app, KeyEdit *k, const Part *part, Pen *pen, int w) {
    pen_fill(pen, 0, 0, w, KEY_INFO_H, FACE);
    pen_hline(pen, 0, KEY_INFO_H - 1, w, BLACK);
    char line[96];
    int chosen = 0, first = -1;
    for (int i = 0; i < part->nnotes; i++) if (is_selected(k, i)) { chosen++; if (first < 0 || i == k->selected) first = i; }
    if (chosen == 1) {
        const Note *n = &part->notes[first];
        int bar = app->song.ppqn * 4, at = part->start + n->tick;
        char name[8];
        pitch_name(n->pitch, name, sizeof name);
        snprintf(line, sizeof line, "Pos %d.%d.%d   Len %d   Pitch %s (%d)   Vel %d", at / bar + 1, at % bar / app->song.ppqn + 1,
                 at % app->song.ppqn, n->length, name, n->pitch, n->velocity);
    } else if (chosen > 1) {
        snprintf(line, sizeof line, "%d notes selected", chosen);
    } else {
        snprintf(line, sizeof line, "%s   %d note%s", part->name, part->nnotes, part->nnotes == 1 ? "" : "s");
    }
    pen_text(pen, 6, 4, line, BLACK, 1);
}

static void draw(Panel *p, void *vapp, Pen *pen, Rect content) {
    App *app = vapp;
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    pen_fill(pen, 0, 0, content.w, content.h, WHITE);
    if (!part) return;
    int w = content.w, h = content.h, rows = rows_in(h), view = ticks_in(w);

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
        if (at >= 0 && (at < k->first_tick || at >= k->first_tick + view)) k->first_tick = at / (app->song.ppqn * 4) * (app->song.ppqn * 4);
    }
    clamp_view(k, part, app->song.ppqn, w, h);

    int grid_h = h - KEY_SCROLL;
    for (int row = 0; row < rows + 1; row++) {
        int pitch = k->top_pitch - row;
        if (pitch < 0) break;
        int y = KEY_INFO_H + row * KEY_ROW_H, pc = pitch % 12;
        if (y + KEY_ROW_H > grid_h + 1) break;
        if (pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10)
            pen_fill(pen, 0, y, KEY_W - 14, KEY_ROW_H - 1, BLACK);
        pen_hline(pen, 0, y + KEY_ROW_H - 1, w - KEY_SCROLL, BLACK);
        if (pc == 0) {
            char label[8];
            snprintf(label, sizeof label, "C%d", pitch / 12 - 1);
            pen_text(pen, KEY_W - 13, y + 2, label, BLACK, 1);
        }
    }
    pen_vline(pen, KEY_W, KEY_INFO_H, grid_h - KEY_INFO_H, BLACK);

    int grid_w = w - KEY_SCROLL, snap_ticks = app_snap_ticks(app);
    if ((int)(snap_ticks * KEY_PX_PER_TICK) >= 4)            /* the snap grid, dotted, when it is wide enough to read */
        for (int tick = k->first_tick / snap_ticks * snap_ticks;; tick += snap_ticks) {
            int x = KEY_W + (int)floor((tick - k->first_tick) * KEY_PX_PER_TICK);
            if (x >= grid_w) break;
            if (x > KEY_W) for (int y = KEY_INFO_H; y < grid_h; y += 4) pen_pixel(pen, x, y, BLACK);
        }
    for (int tick = k->first_tick / app->song.ppqn * app->song.ppqn;; tick += app->song.ppqn) {      /* beat lines */
        int x = KEY_W + (int)floor((tick - k->first_tick) * KEY_PX_PER_TICK);
        if (x >= grid_w) break;
        if (x > KEY_W) pen_vline(pen, x, KEY_INFO_H, grid_h - KEY_INFO_H, BLACK);
    }

    for (int i = 0; i < part->nnotes; i++) {
        Rect r = keyedit_note_rect(k, &part->notes[i]);
        if (rect_right(r) < KEY_W || r.x >= grid_w || r.y < KEY_INFO_H || r.y + r.h > grid_h) continue;
        if (r.x < KEY_W) { r.w -= KEY_W - r.x; r.x = KEY_W; }
        if (rect_right(r) > grid_w) r.w = grid_w - r.x;
        if (is_selected(k, i)) {
            pen_fillr(pen, r, WHITE);
            pen_frame(pen, r, BLACK);
            pen_frame(pen, rect_inflate(r, -2, -2), BLACK);
        } else {
            pen_fillr(pen, r, BLACK);
        }
    }

    if (k->drag == KD_BAND) pen_frame(pen, k->band, BLACK);

    /* A dotted column reads on top of both black notes and the white grid. */
    int x = KEY_W + (int)floor(((int)app->player.playhead - part->start - k->first_tick) * KEY_PX_PER_TICK);
    if (x >= KEY_W && x < grid_w)
        for (int y = KEY_INFO_H; y < grid_h; y += 2) pen_pixel(pen, x, y, BLACK);

    draw_info(app, k, part, pen, w);
    int extent = extent_ticks(part, app->song.ppqn);
    Rect vb = vbar_rect(w, h), hb = hbar_rect(w, h);
    chrome_vscrollbar(pen->fb, rect_make(pen->ox + vb.x, pen->oy + vb.y, vb.w, vb.h), vbar_first(k, rows), imin(1.0, (double)rows / 128));
    chrome_hscrollbar(pen->fb, rect_make(pen->ox + hb.x, pen->oy + hb.y, hb.w, hb.h), hbar_first(k, extent, view), (double)view / extent);
    pen_fill(pen, 0, h - KEY_SCROLL, KEY_W, KEY_SCROLL, FACE);
    pen_hline(pen, 0, h - KEY_SCROLL, KEY_W, BLACK);
    pen_fill(pen, w - KEY_SCROLL, h - KEY_SCROLL, KEY_SCROLL, KEY_SCROLL, FACE);
    pen_frame(pen, rect_make(w - KEY_SCROLL, h - KEY_SCROLL, KEY_SCROLL, KEY_SCROLL), BLACK);
}

/* -- mouse ----------------------------------------------------------------------------- */

static int note_under(const KeyEdit *k, const Part *part, int x, int y) {
    return editing_note_at(part, tick_at(k, x), pitch_at(k, y));
}

static int mouse_down(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    if (!part) return 0;
    int w, h;
    content_size(p, &w, &h);
    end_drag(k);
    if (rect_contains(vbar_rect(w, h), x, y) || rect_contains(hbar_rect(w, h), x, y)) { scroll_press(p, app, k, part, x, y); return 1; }
    if (y < KEY_INFO_H) return 1;
    if (x < KEY_W || x >= w - KEY_SCROLL || y >= h - KEY_SCROLL) return 0;

    int hit = note_under(k, part, x, y), shift = (app->mods & MOD_SHIFT) != 0;
    if (hit >= 0) {
        if (shift) {                                          /* add to / take from the selection */
            if (is_selected(k, hit)) set_selected(k, hit, 0);
            else set_selected(k, hit, 1);
            return 1;
        }
        if (!is_selected(k, hit)) clear_selection(k);         /* a plain click on one of several keeps them, to drag */
        else if (k->selected != hit && k->selected >= 0) set_selected(k, k->selected, 1);   /* the old primary joins the flags */
        k->selected = hit;
        Rect r = keyedit_note_rect(k, &part->notes[hit]);
        int resize = r.w >= 8 && rect_right(r) - x <= EDGE_PX;
        k->grab_tick = tick_at(k, x) - part->notes[hit].tick;
        k->grab_pitch = pitch_at(k, y) - part->notes[hit].pitch;
        begin_drag(p, k, part, resize ? KD_RESIZE : KD_MOVE, hit);
        return 1;
    }
    /* Empty grid: a click makes a note when released; dragging makes a rubber band instead. */
    k->drag = KD_PENDING;
    k->press_x = x;
    k->press_y = y;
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
    switch (k->drag) {
    case KD_MOVE: drag_move(app, k, x, y); break;
    case KD_RESIZE: drag_resize(app, k, x); break;
    case KD_PENDING:
        if (abs(x - k->press_x) < DRAG_SLOP && abs(y - k->press_y) < DRAG_SLOP) break;
        k->drag = KD_BAND;
        update_band(k, part, x, y);
        break;
    case KD_BAND: update_band(k, part, x, y); break;
    case KD_VTHUMB: case KD_HTHUMB: thumb_drag(p, app, k, part, x, y); break;
    default: break;
    }
}

static void mouse_up(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    if (k->drag == KD_PENDING && part) {                      /* an ordinary click on empty grid: draw a note */
        int snap = app_snap_ticks(app);
        int tick = editing_snap(tick_at(k, x), snap), pitch = pitch_at(k, y);
        if (app_push_undo(app)) {
            part = part_of(app, k);
            int i = editing_insert_note(part, tick, pitch, snap, 100, 0);
            if (i < 0) app_drop_undo(app);
            else { clear_selection(k); k->selected = i; }
        }
    }
    end_drag(k);
}

/* -- keys --------------------------------------------------------------------------------- */

/* Run an edit as one undo step; if it changed nothing, leave no step behind. */
#define EDIT(app, expr) do { if (app_push_undo(app)) { if (!(expr)) app_drop_undo(app); } } while (0)

static void remove_notes(Part *part, const int *idx, int n) {
    for (int i = n - 1; i >= 0; i--) editing_remove_note(part, idx[i]);     /* highest first: the rest keep their place */
}

static int key_down(Panel *p, void *vapp, int key, int mods) {
    App *app = vapp;
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    if (!part || (mods & MOD_CMD)) return 0;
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
        EDIT(app, editing_nudge(part_of(app, k), key == SDLK_RIGHT ? app_snap_ticks(app) : -app_snap_ticks(app), idx, n));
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
    end_drag(k);
}

static void destroy(Panel *p) {
    KeyEdit *k = p->data;
    if (!k) return;
    end_drag(k);
    free(k->sel);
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
    k->top_pitch = 80;
    p->data = k;
    p->destroy = destroy;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->mouse_move = mouse_move;
    p->mouse_up = mouse_up;
    p->wheel = wheel;
    p->key_down = key_down;
    p->valid = valid;
    p->song_replaced = song_replaced;
    return p;
}
