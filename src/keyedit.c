/* Key Edit: the piano roll for one part. Notes are the unit of editing, which is
 * why the model keeps them apart from raw events. Click empty grid to draw a note,
 * drag to move, arrow keys to transpose and nudge, Q to quantise. */
#include <SDL_keycode.h>
#include <stdio.h>
#include <stdlib.h>

#include "app.h"
#include "core/editing.h"
#include "editors.h"

static int imax(int a, int b) { return a > b ? a : b; }

static Part *part_of(App *app, const KeyEdit *k) {
    if (k->track < 0 || k->track >= app->song.ntracks) return NULL;
    Track *t = &app->song.tracks[k->track];
    if (k->part < 0 || k->part >= t->nparts) return NULL;
    return &t->parts[k->part];
}

static int selected_ok(App *app, KeyEdit *k) {
    Part *p = part_of(app, k);
    if (!p || k->selected < 0 || k->selected >= p->nnotes) { k->selected = -1; return 0; }
    return 1;
}

Rect keyedit_note_rect(const Note *n) {
    int row = KEY_TOP_PITCH - n->pitch;
    return rect_make(KEY_W + (int)(n->tick * KEY_PX_PER_TICK), row * KEY_ROW_H + 1,
                     imax(3, (int)(n->length * KEY_PX_PER_TICK)), KEY_ROW_H - 3);
}

static int tick_at(int x) { int t = (int)((x - KEY_W) / KEY_PX_PER_TICK); return t < 0 ? 0 : t; }
static int pitch_at(int y) { return editing_clamp_pitch(KEY_TOP_PITCH - y / KEY_ROW_H); }

static int valid(const Panel *p, const void *vapp) {
    App *app = (App *)vapp;
    return part_of(app, p->data) != NULL;
}

static void song_replaced(Panel *p) {
    KeyEdit *k = p->data;
    k->selected = k->dragging = -1;          /* indices into the old song mean nothing now */
}

static void draw(Panel *p, void *vapp, Pen *pen, Rect content) {
    App *app = vapp;
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    pen_fill(pen, 0, 0, content.w, content.h, WHITE);
    if (!part) return;
    int w = content.w, h = content.h;

    for (int row = 0; row < h / KEY_ROW_H + 1; row++) {
        int pitch = KEY_TOP_PITCH - row;
        if (pitch < 0) break;
        int y = row * KEY_ROW_H, pc = pitch % 12;
        if (pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10)
            pen_fill(pen, 0, y, KEY_W - 14, KEY_ROW_H - 1, BLACK);
        pen_hline(pen, 0, y + KEY_ROW_H - 1, w, BLACK);
        if (pc == 0) {
            char label[8];
            snprintf(label, sizeof label, "C%d", pitch / 12 - 1);
            pen_text(pen, KEY_W - 13, y + 2, label, BLACK, 1);
        }
    }
    pen_vline(pen, KEY_W, 0, h, BLACK);

    int snap_ticks = app_snap_ticks(app);
    if ((int)(snap_ticks * KEY_PX_PER_TICK) >= 4)            /* the snap grid, dotted, when it is wide enough to read */
        for (int tick = 0;; tick += snap_ticks) {
            int x = KEY_W + (int)(tick * KEY_PX_PER_TICK);
            if (x >= w) break;
            for (int y = 0; y < h; y += 4) pen_pixel(pen, x, y, BLACK);
        }
    for (int tick = 0;; tick += app->song.ppqn) {            /* beat lines */
        int x = KEY_W + (int)(tick * KEY_PX_PER_TICK);
        if (x >= w) break;
        pen_vline(pen, x, 0, h, BLACK);
    }

    selected_ok(app, k);
    for (int i = 0; i < part->nnotes; i++) {
        Rect r = keyedit_note_rect(&part->notes[i]);
        if (rect_right(r) < KEY_W || r.x > w) continue;
        if (i == k->selected) {
            pen_fillr(pen, r, WHITE);
            pen_frame(pen, r, BLACK);
            pen_frame(pen, rect_inflate(r, -2, -2), BLACK);
        } else {
            pen_fillr(pen, r, BLACK);
        }
    }

    /* A dotted column reads on top of both black notes and the white grid. */
    int x = KEY_W + (int)(app->player.playhead * KEY_PX_PER_TICK);
    if (x >= KEY_W && x < w)
        for (int y = 0; y < h; y += 2) pen_pixel(pen, x, y, BLACK);
}

static int mouse_down(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    if (x < KEY_W || !part) return 0;

    int snap = app_snap_ticks(app);
    int tick = editing_snap(tick_at(x), snap), pitch = pitch_at(y);
    int hit = editing_note_at(part, tick, pitch);
    if (hit >= 0) {
        k->selected = hit;
        k->dragging = hit;
        k->grab_tick = tick - part->notes[hit].tick;
        k->grab_pitch = pitch - part->notes[hit].pitch;
        k->drag_pushed = 0;
        return 1;
    }
    if (!app_push_undo(app)) return 0;
    part = part_of(app, k);                                  /* the snapshot did not move it, but be safe */
    int i = editing_insert_note(part, tick, pitch, snap, 100, 0);
    if (i < 0) { app_drop_undo(app); return 0; }
    k->selected = i;
    return 1;
}

static void mouse_move(Panel *p, void *vapp, int x, int y) {
    App *app = vapp;
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    if (k->dragging < 0 || !part || k->dragging >= part->nnotes) { k->dragging = -1; return; }
    Note *n = &part->notes[k->dragging];
    int tick = editing_snap(tick_at(x) - k->grab_tick, app_snap_ticks(app));
    if (tick < 0) tick = 0;
    int pitch = editing_clamp_pitch(pitch_at(y) - k->grab_pitch);
    if (tick == n->tick && pitch == n->pitch) return;
    if (!k->drag_pushed) {
        /* The first real movement is the edit: snapshot what it was, so one drag is one undo.
         * (Snapshot after reading n, since pushing does not move the part.) */
        if (!app_push_undo(app)) return;
        k->drag_pushed = 1;
        part = part_of(app, k);
        n = &part->notes[k->dragging];
    }
    n->tick = tick;
    n->pitch = (uint8_t)pitch;
}

static void mouse_up(Panel *p, void *vapp, int x, int y) {
    (void)vapp; (void)x; (void)y;
    KeyEdit *k = p->data;
    k->dragging = -1;
}

/* Run an edit as one undo step; if it changed nothing, leave no step behind. */
#define EDIT(app, expr) do { if (app_push_undo(app)) { if (!(expr)) app_drop_undo(app); } } while (0)

static int key_down(Panel *p, void *vapp, int key, int mods) {
    App *app = vapp;
    KeyEdit *k = p->data;
    Part *part = part_of(app, k);
    if (!part || (mods & MOD_CMD)) return 0;
    int have = selected_ok(app, k);

    switch (key) {
    case SDLK_DELETE:
    case SDLK_BACKSPACE:
        if (!have) return 0;
        if (app_push_undo(app)) {
            editing_remove_note(part, k->selected);
            k->selected = -1;
        }
        return 1;
    case SDLK_UP:
    case SDLK_DOWN: {
        if (!have) return 0;
        int idx = k->selected;
        EDIT(app, editing_transpose(part, key == SDLK_UP ? 1 : -1, &idx, 1));
        return 1;
    }
    case SDLK_LEFT:
    case SDLK_RIGHT: {
        if (!have) return 0;
        int idx = k->selected;
        EDIT(app, editing_nudge(part, key == SDLK_RIGHT ? app_snap_ticks(app) : -app_snap_ticks(app), &idx, 1));
        return 1;
    }
    default:
        return 0;
    }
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
    k->track = track; k->part = part; k->selected = k->dragging = -1;
    p->data = k;
    p->draw = draw;
    p->mouse_down = mouse_down;
    p->mouse_move = mouse_move;
    p->mouse_up = mouse_up;
    p->key_down = key_down;
    p->valid = valid;
    p->song_replaced = song_replaced;
    return p;
}
